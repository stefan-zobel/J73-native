#include "sema/directives.h"

#include <algorithm>
#include <climits>

#include "sema/analyzer.h"

namespace j73 {

bool Directives::Region::contains(const Span& s) const {
    Span r = s.root();
    return r.source->name() == source && r.start >= start && r.start < end;
}

Directives::Region Directives::Region::of(const Span& s) {
    Span r = s.root();
    return Region{r.source->name(), r.start, r.end};
}

Directives::Region Directives::Region::between(const Span& from, const Span& to) {
    Span f = from.root();
    Span t = to.root();
    return Region{f.source->name(), f.end, t.start};
}

void Directives::statements(const Span& first, const Span& body) {
    Span f = first.root();
    Span b = body.root();
    statementRegions_.push_back(Region{f.source->name(), f.start, b.end});
}

Directives::Heading* Directives::heading(const Span& heading, const Span& body, SubroutineSymbol* sub,
        bool declaration) {
    Heading* h = new Heading{Region::between(heading, body), sub, declaration};
    headings_.push_back(h);
    return h;
}

void Directives::pair(Heading* declaration, Heading* definition) {
    if (declaration != nullptr && definition != nullptr) {
        pairs_.emplace_back(declaration, definition);
    }
}

bool Directives::orderIn(const Span& container, const std::vector<const Decl*>& body) {
    if (body.empty()) {
        return false;
    }
    Region c = Region::of(container);
    int firstDecl = body.front()->span.root().start;
    for (const Directive* d : all_) {
        if (d->word == "ORDER" && claimed_.count(d) == 0 && c.contains(d->span) && d->span.root().start < firstDecl
                && d->after != nullptr && d->after->is(TokenKind::BEGIN)) {
            claimed_.insert(d);
            return true;
        }
    }
    return false;
}

// Marks the STATIC data objects declared from an initialize-directive to the end of the current
// namescope, nested namescopes included, as preset to all zero bits (9.10).
void Directives::initialize(const Directive* d) {
    const Region* innermost = nullptr;
    for (const ScopeRegion& sr : scopes_) {
        const Region& r = sr.region;
        if (r.contains(d->span) && (innermost == nullptr || r.end - r.start < innermost->end - innermost->start)) {
            innermost = &r;
        }
    }
    if (innermost == nullptr) {
        return;
    }
    Span at = d->span.root();
    Region effect{innermost->source, at.start, innermost->end};
    for (const ScopeRegion& sr : scopes_) {
        for (Symbol* sym : sr.scope->symbols()) {
            auto* x = sym->as<DataSymbol>();
            if (x != nullptr && x->alloc == Alloc::STATIC && !x->formal() && !x->constant && sym->declaration != nullptr
                    && sym->scope == sr.scope && effect.contains(sym->declaration->span)) {
                x->zeroed = true;
            }
        }
    }
}

void Directives::check() {
    for (const Directive* d : all_) {
        const std::string& w = d->word;
        if (w == "ORDER") {
            if (claimed_.count(d) == 0) {
                a.error(d->span, "!ORDER must immediately follow the BEGIN of a block body or ordinary table"
                                 " body (9.11)");
            }
        } else if (w == "LINKAGE" || w == "REDUCIBLE") {
            headingDirective(d);
        } else if (w == "INITIALIZE") {
            if (afterStatement(d)) {
                a.error(d->span, "!INITIALIZE must not follow a statement (9.10)");
            } else if (std::any_of(noInitialize_.begin(), noInitialize_.end(),
                               [d](const Region& r) { return r.contains(d->span); })) {
                a.error(d->span, "!INITIALIZE may not appear in a table body, a block body or a"
                                 " subroutine-declaration (9.10)");
            } else {
                initialize(d);
            }
        } else if (w == "INTERFERENCE") {
            if (afterStatement(d)) {
                a.error(d->span, "!INTERFERENCE must not follow a statement (9.5)");
            }
            dataNames(d, d->names, "9.5");
            Scope* s = scopeAt(d);
            if (s != nullptr) {
                Symbol* left = s->lookup(d->names.front()->key());
                for (size_t i = 1; i < d->names.size(); i++) {
                    a.overlays.interference(left, s->lookup(d->names[i]->key()));
                }
            }
        } else if (w == "LISTINV" || w == "LISTEXP" || w == "LISTBOTH") {
            if (afterStatement(d)) {
                a.error(d->span, "!" + w + " must not follow a statement (9.7.2)");
            }
        } else if (w == "TRACE") {
            trace(d);
        } else if (w == "BASE" || w == "ISBASE") {
            dataNames(d, d->names, "9.8");
        }
    }
    for (auto& [decl, def] : pairs_) {
        if (decl->linkage != def->linkage) {
            a.error(def->subroutine->declaration->span, "every declaration and definition of " + def->subroutine->name
                    + " must contain an equivalent !LINKAGE directive if one does (9.3)");
        }
        if (decl->reducible && !def->reducible) {
            a.error(def->subroutine->declaration->span, "the function-declaration of " + def->subroutine->name
                    + " contains !REDUCIBLE, so its definition must contain it too (9.6)");
        }
    }
}

void Directives::headingDirective(const Directive* d) {
    bool linkage = d->word == "LINKAGE";
    for (Heading* h : headings_) {
        if (h->region.contains(d->span)) {
            if (linkage) {
                h->linkage = true;
                h->subroutine->linkage = true;
            } else if (!h->subroutine->function) {
                a.error(d->span, "!REDUCIBLE may only occur in a function-declaration or function-definition (9.6)");
            } else {
                h->reducible = true;
                h->subroutine->reducible = true;
            }
            return;
        }
    }
    if (linkage) {
        a.error(d->span, "!LINKAGE must occur in a subroutine declaration or definition between the heading and the"
                         " declaration or body (9.3)");
    } else {
        a.error(d->span, "!REDUCIBLE must occur in a function declaration or definition between the heading and"
                         " the declaration or body (9.6)");
    }
}

bool Directives::afterStatement(const Directive* d) const {
    auto contains = [d](const Region& r) { return r.contains(d->span); };
    return std::any_of(statementRegions_.begin(), statementRegions_.end(), contains)
            && std::none_of(excluded_.begin(), excluded_.end(), contains);
}

// The innermost scope whose text contains the directive.
Scope* Directives::scopeAt(const Directive* d) const {
    Scope* best = nullptr;
    int bestLength = INT_MAX;
    for (const ScopeRegion& r : scopes_) {
        if (r.region.contains(d->span) && r.region.end - r.region.start < bestLength) {
            best = r.scope;
            bestLength = r.region.end - r.region.start;
        }
    }
    return best;
}

namespace {
// Whether a name's declaration precedes the directive.
bool declaredBefore(const Symbol* sym, const Directive* d) {
    if (sym->declaration == nullptr) {
        return true;
    }
    Span decl = sym->declaration->span.root();
    Span at = d->span.root();
    return decl.source->name() != at.source->name() || decl.start < at.start;
}
}  // namespace

void Directives::dataNames(const Directive* d, const NameList& names, const std::string& section) {
    Scope* s = scopeAt(d);
    if (s == nullptr) {
        return;
    }
    for (const Name* n : names) {
        Symbol* sym = s->lookup(n->key());
        if (sym == nullptr || !declaredBefore(sym, d)) {
            a.error(n->span, n->text + " must be declared before the directive (" + section + ")");
        } else if (!sym->is<DataSymbol>()) {
            a.error(n->span, n->text + " is " + Declarations::article(sym->kind()) + ", not a data name (" + section + ")");
        }
    }
}

void Directives::trace(const Directive* d) {
    Scope* s = scopeAt(d);
    if (s == nullptr) {
        return;
    }
    for (const Name* n : d->names) {
        Symbol* sym = s->lookup(n->key());
        if (sym != nullptr && (sym->is<LabelSymbol>() || sym->is<SubroutineSymbol>())) {
            continue;
        }
        if (sym == nullptr || !declaredBefore(sym, d)) {
            a.error(n->span, n->text + " must be declared before the !TRACE directive (9.4)");
        }
    }
    if (d->control != nullptr) {
        a.statements.condition(d->control, s, "trace control", "9.4");
    }
}

}  // namespace j73
