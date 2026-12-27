#include "parse/front_end.h"

#include <algorithm>

namespace j73 {

namespace {
bool equalsIgnoreCase(const std::string& a, const std::string& b) { return upper(a) == upper(b); }

void collectDefines(const decl::DeclList& decls, std::vector<const decl::Define*>& out) {
    for (const Decl* d : decls) {
        if (auto* def = d->as<decl::Define>()) {
            out.push_back(def);
        } else if (auto* g = d->as<decl::Group>()) {
            collectDefines(g->declarations, out);
        }
    }
}
}  // namespace

FrontEnd::FrontEnd(std::vector<SourceUnit> units) : units_(std::move(units)) {}

ParseResult FrontEnd::parse(StartSymbol start) {
    const SourceUnit& unit = units_.front();
    DefineScope firstScope;
    Diagnostics firstDiags;
    ParseResult first = parse(SourceText::make(unit.name, unit.text), start, firstScope, firstDiags);
    if (start != StartSymbol::MODULE) {
        return first;
    }
    ParseResult all = first;
    std::set<size_t> tried;
    while (true) {
        // the first unit after the first that no directive names and that was not tried yet
        size_t u = 0;
        for (size_t i = 1; i < units_.size() && u == 0; i++) {
            if (named_.count(i) == 0 && tried.count(i) == 0) {
                u = i;
            }
        }
        if (u == 0) {
            break;
        }
        tried.insert(u);
        std::set<size_t> before = named_;
        DefineScope scope;
        Diagnostics diags;
        ParseResult r = parse(SourceText::make(units_[u].name, units_[u].text), start, scope, diags);
        // a unit with syntax errors and no other kind of module is linked, so its errors show
        bool procedures = (!r.nodes.empty() || r.hasErrors())
                && std::all_of(r.nodes.begin(), r.nodes.end(), [](const Node* n) { return n->is<module::Procedures>(); });
        if (procedures) {
            named_.insert(u);
            all.nodes.insert(all.nodes.end(), r.nodes.begin(), r.nodes.end());
            all.directives.insert(all.directives.end(), r.directives.begin(), r.directives.end());
            all.diagnostics.insert(all.diagnostics.end(), r.diagnostics.begin(), r.diagnostics.end());
        } else {
            // not part of the program: the files it named are reported as unused, too
            std::set<size_t> kept;
            for (size_t i : named_) {
                if (before.count(i) > 0) {
                    kept.insert(i);
                }
            }
            named_ = kept;
        }
    }
    return all;
}

ParseResult FrontEnd::parse(const SourceText* text, StartSymbol start, DefineScope& defines, Diagnostics& diags) {
    // The token stream has diagnostics of its own: when the parser makes it read symbols again, it
    // withdraws what it reported about them, but not what the parser reported.
    Diagnostics scanning;
    TokenStream stream(text, scanning, defines, [this](const std::string& name) { return file(name); });
    Parser parser(stream, diags, &defines, [this, &defines, &diags](const Directive* d) { compool(d, defines, diags); });
    ParseResult r = parser.parse(start);
    std::vector<Diagnostic> all = scanning.all();
    all.insert(all.end(), r.diagnostics.begin(), r.diagnostics.end());
    std::stable_sort(all.begin(), all.end(), [](const Diagnostic& a, const Diagnostic& b) {
        Span x = a.span.root();
        Span y = b.span.root();
        if (x.source->name() != y.source->name()) {
            return x.source->name() < y.source->name();
        }
        return x.start < y.start;
    });
    for (const Diagnostic& d : scanning.all()) {
        diags.add(d);
    }
    r.diagnostics = all;
    return r;
}

// Unit names are compared exactly, then without regard to case, then without the extension of the
// unit's name and without regard to case (the unit `limits.jov` for `!COMPOOL ('LIMITS')`); a name
// that no unit has is looked up in the system library.
std::optional<std::string> FrontEnd::file(const std::string& name) {
    for (size_t i = 0; i < units_.size(); i++) {
        if (units_[i].name == name) {
            named_.insert(i);
            return units_[i].text;
        }
    }
    for (size_t i = 0; i < units_.size(); i++) {
        if (equalsIgnoreCase(units_[i].name, name)) {
            named_.insert(i);
            return units_[i].text;
        }
    }
    for (size_t i = 0; i < units_.size(); i++) {
        size_t dot = units_[i].name.rfind('.');
        if (dot != std::string::npos && dot > 0 && equalsIgnoreCase(units_[i].name.substr(0, dot), name)) {
            named_.insert(i);
            return units_[i].text;
        }
    }
    return system_library::text(name);
}

std::vector<const SourceUnit*> FrontEnd::unnamedUnits() const {
    std::vector<const SourceUnit*> out;
    for (size_t i = 1; i < units_.size(); i++) {
        if (named_.count(i) == 0) {
            out.push_back(&units_[i]);
        }
    }
    return out;
}

// Makes the define-names of the designated compool known (9.1, 1.3.2): they affect the scanning
// of the module. The other names of the compool are a matter of semantic analysis.
void FrontEnd::compool(const Directive* d, DefineScope& defines, Diagnostics& diags) {
    // Without the compool its define-names are unknown, which matters only if the module calls
    // one of them; whether the compool-declared names exist is a semantic question.
    if (!d->fileName) {
        diags.warning(d->span, "this implementation has no implicit unnamed compool; its define-names"
                               " are not known (9.1)");
        return;
    }
    std::optional<std::string> text = file(*d->fileName);
    if (!text) {
        diags.warning(d->span, "compool file '" + *d->fileName + "' not found; its define-names are not"
                                                                " known (9.1)");
        return;
    }
    DefineScope compoolScope;
    Diagnostics compoolDiags;
    ParseResult r = parse(SourceText::make(*d->fileName, *text), StartSymbol::MODULE, compoolScope, compoolDiags);
    std::vector<const decl::Define*> found;
    for (const Node* n : r.nodes) {
        if (auto* c = n->as<module::Compool>()) {
            collectDefines(c->declarations, found);
        } else {
            diags.error(d->span, "'" + *d->fileName + "' is not a compool module (9.1)");
            return;
        }
    }
    if (compoolDiags.hasErrors()) {
        diags.error(d->span, "the compool '" + *d->fileName + "' has errors: " + compoolDiags.all().front().str());
    }
    std::vector<std::string> wanted;
    for (const Name* n : d->names) {
        wanted.push_back(n->key());
    }
    for (const decl::Define* def : found) {
        if (d->allNames || std::find(wanted.begin(), wanted.end(), names::key(def->name->text)) != wanted.end()) {
            std::vector<char> params;
            for (const Name* p : def->parameters) {
                params.push_back(upperChar(p->text[0]));
            }
            // a formal define parameter list has at least one parameter (2.4)
            defines.define(new Definition{def->name->text, params, !params.empty(), def->body, def->span});
        }
    }
}

std::optional<ParseResult> FrontEnd::parseUnit(const std::string& name, StartSymbol start) {
    std::optional<std::string> text = file(name);
    if (!text) {
        return std::nullopt;
    }
    DefineScope scope;
    Diagnostics diags;
    return parse(SourceText::make(name, *text), start, scope, diags);
}

}  // namespace j73
