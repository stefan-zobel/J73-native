#include "sema/overlays.h"

#include <algorithm>

#include "sema/analyzer.h"

namespace j73 {

void Overlays::overlay(const decl::Overlay* d, Scope* s, const Declarations::Ctx& ctx) {
    BlockShape* block = ctx.block;
    if (block != nullptr && d->address != nullptr) {
        a.error(d->address->span, "an overlay-declaration within a block must not include an absolute address"
                                  " (2.6)");
    }
    if (block != nullptr && block->order) {
        a.error(d->span, "a block affected by an !ORDER directive cannot contain an overlay-declaration (2.6, 9.11)");
    }
    std::optional<BigInt> address;
    if (d->address != nullptr) {
        address = a.formulas.compileTimeInteger(d->address, s, "the overlay-address");
    }
    NameList names;
    elements(d->expression, names, s);
    std::vector<Symbol*> members;
    if (block != nullptr) {
        block->overlayDecls.push_back(d);
        block->scope = s;
    } else {
        s->overlays.push_back(d);
        a.presetOverlaps.overlay(d, s);
    }
    if (block != nullptr) {
        long long w = words(d->expression, s);
        block->overlayWords.push_back(w >= 0 ? w : -1);
        for (const Name* n : names) {
            auto* data = symAs<DataSymbol>(s->local(n->key()));
            if (data != nullptr && data->block == block) {
                block->overlaid.insert(data);
            }
        }
    }
    std::set<std::string> seen;
    bool haveAlloc = false;
    Alloc alloc = Alloc::STATIC;
    for (const Name* n : names) {
        Symbol* sym = s->local(n->key());
        if (sym == nullptr) {
            Symbol* outer = s->lookup(n->key());
            a.error(n->span, n->text + (outer == nullptr ? " is not declared" : " is not declared in the scope of the"
                                                                                " overlay-declaration")
                    + "; the declarations of all data names in an overlay-declaration"
                      " must precede it in the same scope (2.6)");
            continue;
        }
        auto* data = sym->as<DataSymbol>();
        if (data == nullptr || ((sym->is<ItemSymbol>() || sym->is<TableSymbol>()) && data->constant)) {
            a.error(n->span, n->text + " is " + Declarations::article(sym->kind()) + "; an overlay-declaration names"
                                                                                    " items, tables and blocks, not constants (2.6)");
            continue;
        }
        if (data->formal()) {
            a.error(n->span, "the formal parameter " + n->text + " cannot be used in an overlay-declaration (2.6,"
                                                                 " 3.3)");
            continue;
        }
        if (block != nullptr && data->block != block) {
            a.error(n->span, "an overlay-declaration within a block must not reference data names declared outside"
                             " the block or within nested blocks (2.6)");
        } else if (block == nullptr && data->block != nullptr) {
            a.error(n->span, "an overlay-declaration outside a block must not reference data names declared within"
                             " a block (2.6)");
        }
        bool freshName = seen.insert(n->key()).second;
        if (!freshName || !placed_.insert(sym).second) {
            a.error(n->span, "overlay-declarations specify more than one physical location for " + n->text + " (2.6)");
        }
        if (!haveAlloc) {
            alloc = data->alloc;
            haveAlloc = true;
        } else if (alloc != data->alloc) {
            a.error(n->span, "all data objects of an overlay-declaration must have the same allocation permanence"
                             " (2.6)");
        }
        if (d->address != nullptr && data->alloc != Alloc::STATIC) {
            a.error(n->span, "with an overlay-address, all data names must have STATIC allocation (2.6)");
        }
        if (d->address != nullptr && data->ref) {
            a.error(n->span, n->text + " is declared by a REF specification; this implementation places at an"
                    " absolute address only data that the module itself allocates, so the overlay-declaration"
                    " belongs with the DEF specification of " + n->text + " (2.6)");
        }
        members.push_back(sym);
    }
    if (address && block == nullptr) {
        absolute(d, s, *address, members);
    }
}

// Checks an overlay-address against the rules of this implementation, which takes it as the value
// of LOC for the first word of the overlay (2.6: "The meaning of an overlay-address is
// implementation-dependent and machine dependent"), and records it.
void Overlays::absolute(const decl::Overlay* d, Scope* s, const BigInt& address, const std::vector<Symbol*>& members) {
    const Machine& m = a.machine;
    BigInt locs(m.locsInWord);
    if (address.signum() <= 0 || address.mod(locs).signum() != 0) {
        a.error(d->address->span, "the overlay-address " + address.str() + " must be a positive multiple of LOCSINWORD ("
                + std::to_string(m.locsInWord) + "): this implementation takes it as the value of LOC for the first"
                " word of the overlay, and 0 is NULL (2.6, 6.3.1)");
        return;
    }
    long long total = m.storageWords();
    BigInt first = address / locs;
    long long w = std::max(0LL, words(d->expression, s));
    if (first + BigInt(w) > BigInt(total)) {
        a.error(d->address->span, "the overlay at address " + address.str() + " lies beyond the storage of this"
                " implementation, which has " + std::to_string(total) + " words (2.6)");
        return;
    }
    long long start = first.toLong();
    long long half = total / 2;
    if (start < half && start + w > half) {
        a.error(d->address->span, "the overlay at address " + address.str() + " must not extend across word "
                + std::to_string(half) + ", where this implementation divides the static data from the stack (2.6)");
        return;
    }
    s->overlayAddresses[d] = address.toLong();
    absolutes_.push_back(Absolute{d, start, w, members});
}

void Overlays::interference(Symbol* left, Symbol* right) {
    if (left != nullptr && right != nullptr) {
        interferences_.emplace(left, right);
        interferences_.emplace(right, left);
    }
}

void Overlays::checkOverlaps() {
    auto name = [](const Absolute& x) { return x.members.empty() ? std::string("an overlay") : x.members.front()->name; };
    for (size_t i = 0; i < absolutes_.size(); i++) {
        const Absolute& x = absolutes_[i];
        for (size_t j = i + 1; j < absolutes_.size(); j++) {
            const Absolute& y = absolutes_[j];
            if (x.first >= y.first + y.words || y.first >= x.first + x.words || stated(x, y)) {
                continue;
            }
            a.warning(y.decl->span, "the overlays at the absolute addresses of " + name(x) + " and " + name(y)
                    + " overlap; 9.5 requires an !INTERFERENCE directive to state this");
        }
    }
    absolutes_.clear();
    interferences_.clear();
}

bool Overlays::stated(const Absolute& x, const Absolute& y) const {
    for (Symbol* p : x.members) {
        for (Symbol* q : y.members) {
            if (interferences_.count({p, q}) > 0) {
                return true;
            }
        }
    }
    return false;
}

// The words an overlay expression occupies: the strings overlay one another, and the elements of
// a string follow one another (2.6). -1 if a size is unknown.
long long Overlays::words(const decl::OverlayExpression& expr, Scope* s) {
    long long max = 0;
    for (const auto& string : expr) {
        long long sum = 0;
        for (const decl::OverlayElement* e : string) {
            long long w;
            if (auto* n = e->as<decl::OverlayName>()) {
                Symbol* sym = s->local(n->name->key());
                w = sym != nullptr ? a.layout.words(sym) : -1;
            } else if (auto* sp = e->as<decl::Spacer>()) {
                const Value& v = a.formulas.bindSettled(sp->words, s)->value;
                w = v.isInt() ? v.i.toLong() : -1;
            } else {
                w = words(e->as<decl::OverlayGroup>()->expression, s);
            }
            if (w < 0) {
                return -1;
            }
            sum += w;
        }
        max = std::max(max, sum);
    }
    return max;
}

void Overlays::elements(const decl::OverlayExpression& expr, NameList& names, Scope* s) {
    for (const auto& string : expr) {
        for (const decl::OverlayElement* e : string) {
            if (auto* n = e->as<decl::OverlayName>()) {
                names.push_back(n->name);
            } else if (auto* sp = e->as<decl::Spacer>()) {
                std::optional<BigInt> w = a.formulas.compileTimeInteger(sp->words, s, "the spacer");
                if (w) {
                    s->spacers[sp] = w->toLong();
                }
            } else {
                elements(e->as<decl::OverlayGroup>()->expression, names, s);
            }
        }
    }
}

}  // namespace j73
