#include "sema/declarations.h"

#include <algorithm>

#include "sema/analyzer.h"

namespace j73 {

Declarations::Declarations(Analyzer& analyzer) : a(analyzer), m(analyzer.machine), f(analyzer.formulas) {}

Declarations::Ctx Declarations::Ctx::inBlock(BlockShape* b, bool type) const {
    Ctx c;
    c.block = b;
    c.external = external;
    c.inBlockType = inBlockType || type;
    return c;
}

Declarations::Ctx Declarations::Ctx::withExternal(const std::string& which) const {
    Ctx c = *this;
    c.external = which;
    return c;
}

// Declares a name in a scope; reports a name declared twice in one scope (1.3.2) and a function
// name declared in its own body (3.2).
bool Declarations::declareName(Symbol* sym, const Name* n, Scope* s) {
    Symbol* old = s->local(sym->key());
    if (old != nullptr) {
        a.error(n->span, n->text + " is already declared in this scope as " + article(old->kind()) + " (1.3.2)");
        return false;
    }
    if (s->kind == Scope::Kind::SUBROUTINE && s->owner != nullptr && s->owner->function
            && sym->key() == s->owner->key()) {
        a.error(n->span, "the function name " + n->text + " is not declarable within the function body (3.2)");
        return false;
    }
    s->add(sym);
    return true;
}

std::string Declarations::article(const std::string& kind) {
    return (std::string("aeiou").find(kind[0]) != std::string::npos ? "an " : "a ") + kind;
}

Role Declarations::role(const Name* n, const Ctx& ctx, Scope* s) {
    if (ctx.formals == nullptr || ctx.formals->count(n->key()) == 0) {
        return Role::NONE;
    }
    SubroutineSymbol* sub = s->owner;
    if (sub != nullptr) {
        for (auto* p : sub->outputs) {
            if (p->name->key() == n->key()) {
                return Role::OUTPUT;
            }
        }
    }
    return Role::INPUT;
}

// Records the symbol of a formal parameter in its subroutine.
void Declarations::bindParam(Symbol* sym, Scope* s) {
    SubroutineSymbol* sub = s->owner;
    if (sub == nullptr) {
        return;
    }
    for (auto* p : sub->inputs) {
        if (p->name->key() == sym->key() && p->symbol == nullptr) {
            p->symbol = sym;
        }
    }
    for (auto* p : sub->outputs) {
        if (p->name->key() == sym->key() && p->symbol == nullptr) {
            p->symbol = sym;
        }
    }
}

Alloc Declarations::alloc(Scope* s, const Ctx& ctx, bool explicitStatic, bool constant) {
    if (constant || !ctx.external.empty()) {
        return Alloc::STATIC;
    }
    if (ctx.block != nullptr) {
        return ctx.block->alloc;
    }
    if (s->kind == Scope::Kind::SUBROUTINE && !explicitStatic) {
        return Alloc::AUTOMATIC;
    }
    return Alloc::STATIC;
}

// ================================================================== declarations

void Declarations::declare(const std::vector<const Decl*>& decls, Scope* s, const Ctx& ctx) {
    for (const Decl* d : decls) {
        declaration(d, s, ctx);
    }
}

namespace {
bool isDataDeclaration(const Decl* d) {
    return d->is<decl::Item>() || d->is<decl::Table>() || d->is<decl::Block>() || d->is<decl::StatementNames>()
            || d->is<decl::SubroutineDeclaration>() || d->is<decl::ItemType>() || d->is<decl::TableType>()
            || d->is<decl::BlockType>();
}
}  // namespace

void Declarations::declaration(const Decl* d, Scope* s, const Ctx& ctx) {
    a.atDeclaration(d, s);
    if (auto* i = d->as<decl::Item>()) {
        item(i, s, ctx);
    } else if (auto* t = d->as<decl::Table>()) {
        table(t, s, ctx);
    } else if (auto* b = d->as<decl::Block>()) {
        block(b, s, ctx);
    } else if (auto* it = d->as<decl::ItemType>()) {
        itemTypeDeclaration(it, s, ctx);
    } else if (auto* tt = d->as<decl::TableType>()) {
        tableTypeDeclaration(tt, s, ctx);
    } else if (auto* bt = d->as<decl::BlockType>()) {
        blockTypeDeclaration(bt, s, ctx);
    } else if (auto* sn = d->as<decl::StatementNames>()) {
        statementNames(sn, s, ctx);
    } else if (auto* x = d->as<decl::Define>()) {
        define(x, s);
    } else if (auto* e = d->as<decl::External>()) {
        external(e, s, ctx);
    } else if (auto* bi = d->as<decl::BlockInstance>()) {
        blockInstance(bi, s, ctx);
    } else if (auto* o = d->as<decl::Overlay>()) {
        a.overlays.overlay(o, s, ctx);
    } else if (auto* in = d->as<decl::Inline>()) {
        a.deferInline(in, s);
    } else if (auto* sd = d->as<decl::SubroutineDeclaration>()) {
        a.subroutineDeclaration(sd, s, ctx);
    } else if (auto* g = d->as<decl::Group>()) {
        declare(g->declarations, s, ctx);
    }
    // a subroutine definition is handled with the body that contains it
    if (ctx.subroutineDeclaration && isDataDeclaration(d)) {
        for (const Name* n : declaredNames(d)) {
            if (ctx.formals == nullptr || ctx.formals->count(n->key()) == 0) {
                a.error(n->span, "a subroutine-declaration contains only declarations of its formal parameters; "
                        + n->text + " is no formal parameter (3.1, 3.2)");
            }
        }
    }
}

NameList Declarations::declaredNames(const Decl* d) {
    if (auto* i = d->as<decl::Item>()) return {i->name};
    if (auto* t = d->as<decl::Table>()) return {t->name};
    if (auto* b = d->as<decl::Block>()) return {b->name};
    if (auto* it = d->as<decl::ItemType>()) return {it->name};
    if (auto* tt = d->as<decl::TableType>()) return {tt->name};
    if (auto* bt = d->as<decl::BlockType>()) return {bt->name};
    if (auto* sn = d->as<decl::StatementNames>()) return sn->names;
    if (auto* sd = d->as<decl::SubroutineDeclaration>()) return {sd->heading->name};
    if (auto* g = d->as<decl::Group>()) {
        NameList out;
        for (const Decl* x : g->declarations) {
            NameList inner = declaredNames(x);
            out.insert(out.end(), inner.begin(), inner.end());
        }
        return out;
    }
    return {};
}

// ================================================================== defines (2.4)

namespace {
bool reaches(const std::string& from, const std::string& target,
        const std::map<std::string, std::set<std::string>>& calls, std::set<std::string>& seen) {
    auto it = calls.find(from);
    if (it == calls.end()) {
        return false;
    }
    for (const std::string& c : it->second) {
        if (c == target) {
            return true;
        }
        if (seen.insert(c).second && reaches(c, target, calls, seen)) {
            return true;
        }
    }
    return false;
}

// The names in a define-string outside character literals and comments (8.1, 8.2.1).
std::set<std::string> wordsOf(const std::string& body) {
    std::set<std::string> words;
    size_t i = 0;
    while (i < body.size()) {
        char c = body[i];
        if (c == '\'' || c == '"' || c == '%') {
            size_t end = body.find(c, i + 1);
            i = end == std::string::npos ? body.size() : end + 1;
            continue;
        }
        if (c == '!' && i + 1 < body.size()) {
            i += 2;
            continue;
        }
        if (names::isLetter(c) || c == '$') {
            size_t j = i + 1;
            while (j < body.size() && names::isNamePart(body[j])) {
                j++;
            }
            if (j - i >= 2) {
                words.insert(names::key(body.substr(i, j - i)));
            }
            i = j;
            continue;
        }
        if (names::isDigit(c)) {
            size_t j = i + 1;
            while (j < body.size() && names::isNamePart(body[j])) {
                j++;
            }
            i = j;
            continue;
        }
        i++;
    }
    return words;
}
}  // namespace

void Declarations::define(const decl::Define* x, Scope* s) {
    auto* sym = new DefineSymbol(x->name->text, x->name);
    declareName(sym, x->name, s);
    auto& calls = defineCalls_[s];
    calls[sym->key()] = wordsOf(x->body);
    // a define-string that calls itself, directly or through definitions of the same scope, is
    // circular in every call of the definition (2.4)
    std::set<std::string> seen;
    if (reaches(sym->key(), sym->key(), calls, seen)) {
        a.error(x->name->span, "the define-declaration of " + x->name->text + " is circular: its define-string"
                               " calls " + x->name->text + " (2.4)");
    }
}

// ================================================================== items (2.1.1, 2.1.3)

void Declarations::item(const decl::Item* d, Scope* s, const Ctx& ctx) {
    auto* sym = new ItemSymbol(d->name->text, d->name);
    sym->node = d;
    sym->constant = d->constant;
    sym->explicitStatic = d->isStatic;
    sym->preset = d->preset != nullptr;
    sym->block = ctx.block;
    sym->role = role(d->name, ctx, s);
    sym->alloc = alloc(s, ctx, d->isStatic, d->constant);
    sym->def = ctx.external == "DEF";
    sym->ref = ctx.external == "REF";
    std::optional<TypeInfo> t = itemType(d->type, s);
    if (t) {
        sym->type = t->type;
        sym->rounding = t->rounding;
        sym->typeName = t->typeName;
    }
    dataChecks(sym, d->name, d->isStatic, d->preset != nullptr, s, ctx, "item", "2.1.1");
    if (ctx.block != nullptr) {
        ctx.block->components.push_back(sym);
    }
    if (declareName(sym, d->name, s)) {
        bindParam(sym, s);
        a.checkExternalAgreement(sym, d->name, s);
    }
    if (sym->type.isStatus()) {
        s->addStatusType(sym->type);
    }
    if (d->preset != nullptr) {
        const BFormula* b = presetValue(d->preset, sym->type, sym->rounding, s);
        sym->presetValue = b;
        if (sym->constant && !sym->type.isPointer() && b->value) {
            sym->value = b->value;
            if (sym->type.k == Type::K::Fixed && b->value.isNumber()) {
                // a value of another fixed type may have more fraction bits than the constant (2.1.1.3)
                BigDec v = Machine::roundFixed(b->value.asNumber(), f.fixedFraction(sym->type), sym->rounding);
                sym->value = Value::Real(v);
            }
        }
    }
}

// The constraints common to item, table and block declarations: allocation specifiers and presets
// of formal parameters, blocks, automatic data and external declarations.
void Declarations::dataChecks(DataSymbol* sym, const Name* n, bool explicitStatic, bool preset, Scope*,
        const Ctx& ctx, const std::string& what, const std::string& section) {
    if (ctx.block != nullptr && explicitStatic) {
        a.error(n->span, "a declaration within a block must not contain STATIC (" + section + ", 2.1.4)");
    }
    if (sym->formal()) {
        if (explicitStatic || preset) {
            a.error(n->span, "the declaration of the formal parameter " + n->text + " must not contain "
                    + (explicitStatic ? "STATIC" : "a preset") + " (" + section + ", 3.3)");
        }
        if (sym->constant) {
            a.error(n->span, "a formal parameter cannot be declared CONSTANT (3.3)");
        }
        if (!ctx.external.empty()) {
            a.error(n->span, "a formal parameter cannot be declared external (2.5, 3.3)");
        }
    } else if (preset && sym->alloc == Alloc::AUTOMATIC) {
        if (ctx.block != nullptr) {
            a.error(n->span, "only blocks with STATIC allocation may contain declarations with presets (2.1.4)");
        } else {
            a.error(n->span, "only " + what + "s with STATIC allocation may contain a preset; " + n->text
                    + " is automatic (" + section + ", 2.1.5)");
        }
    }
    if (sym->constant && ctx.block == nullptr) {
        if (ctx.external == "DEF") {
            a.error(n->span, "the data-declaration in a DEF specification cannot be a constant-declaration (2.5.1)");
        } else if (ctx.external == "REF") {
            a.error(n->span, "the data-declaration in a REF specification cannot be a constant-declaration (2.5.2)");
        }
    }
    if (ctx.external == "REF" && preset && ctx.block == nullptr && !sym->is<BlockSymbol>()) {
        a.error(n->span, "presets are illegal in the item and table declarations of a REF specification (2.5.2)");
    }
    if (ctx.inBlockType) {
        if (preset) {
            a.error(n->span, "a type declaration must not contain a preset (2.2)");
        }
        if (sym->constant) {
            a.error(n->span, "the body of a block type cannot contain constant-declarations (2.2)");
        }
    }
}

// The bound value of an item-preset: a compile-time formula or a LOC function (2.1.6).
const BFormula* Declarations::presetValue(const Formula* value, const Type& type, char rounding, Scope* s) {
    auto* i = value->as<formula::Intrinsic>();
    if (i != nullptr && i->function == TokenKind::LOC) {
        const BFormula* b = f.bind(value, s);
        if (b->is(BFormula::K::Intrinsic) && !b->arguments.empty()) {
            checkLocPreset(b->arguments.front(), value->span);
        }
        return f.coerce(b, type, rounding, Formulas::Site::PRESET, s);
    }
    const BFormula* b = f.coerce(f.bind(value, s), type, rounding, Formulas::Site::PRESET, s);
    f.requireCompileTime(b, "a preset value");
    return b;
}

void Declarations::checkLocPreset(const BFormula* arg, const Span& span) {
    DataSymbol* data = nullptr;
    switch (arg->k) {
        case BFormula::K::ItemRef: data = arg->item(); break;
        case BFormula::K::TableRef: data = arg->table(); break;
        case BFormula::K::TableItemRef: data = arg->tableItem()->table; break;
        case BFormula::K::BlockRef: data = arg->block(); break;
        default: break;
    }
    if (data != nullptr && data->alloc == Alloc::AUTOMATIC) {
        a.error(span, "the argument of a LOC function used as a preset must not have automatic allocation (2.1.6)");
    }
    if ((arg->is(BFormula::K::TableRef) || arg->is(BFormula::K::TableItemRef)) && arg->subscript.present
            && std::any_of(arg->subscript.begin(), arg->subscript.end(), [](const BFormula* x) { return !x->value; })) {
        a.error(span, "the indices of a LOC function used as a preset must be constant indices (2.1.6)");
    }
}

// ================================================================== item types (2.1.1.x)

// Resolves an item-type-description (2.1.1); nothing after an error.
std::optional<Declarations::TypeInfo> Declarations::itemType(const TypeDesc* d, Scope* s) {
    if (auto* t = d->as<typedesc::IntegerType>()) {
        int size = m.intPrecision;
        if (t->size != nullptr) {
            std::optional<int> v = f.compileTimeInt(t->size, s, "the integer-size");
            if (!v) {
                return std::nullopt;
            }
            if (*v <= 0) {
                a.error(t->size->span, "the integer-size must be greater than zero (2.1.1.1)");
                return std::nullopt;
            }
            if (*v > m.maxIntSize) {
                a.error(t->size->span, "the integer-size " + std::to_string(*v) + " exceeds MAXINTSIZE = "
                        + std::to_string(m.maxIntSize) + " (2.1.1.1)");
                return std::nullopt;
            }
            size = *v;
        }
        return TypeInfo{Type::Int(t->signed_, size), t->rounding, nullptr};
    }
    if (auto* t = d->as<typedesc::FloatingType>()) {
        int p = m.floatPrecision;
        if (t->precision != nullptr) {
            std::optional<int> v = f.compileTimeInt(t->precision, s, "the precision");
            if (!v) {
                return std::nullopt;
            }
            if (*v <= 0) {
                a.error(t->precision->span, "the precision must be greater than zero (2.1.1.2)");
                return std::nullopt;
            }
            if (*v > m.maxFloatPrecision) {
                a.error(t->precision->span, "the precision " + std::to_string(*v) + " exceeds MAXFLOATPRECISION = "
                        + std::to_string(m.maxFloatPrecision) + " (2.1.1.2)");
                return std::nullopt;
            }
            p = *v;
        }
        return TypeInfo{Type::Float(p), t->rounding, nullptr};
    }
    if (auto* t = d->as<typedesc::FixedType>()) {
        std::optional<int> scale = f.compileTimeInt(t->scale, s, "the scale-specifier");
        if (!scale) {
            return std::nullopt;
        }
        if (*scale < -127 || *scale > 127) {
            a.error(t->scale->span, "the scale-specifier must lie in the range -127 through +127 (2.1.1.3)");
            return std::nullopt;
        }
        int fraction = m.fixedPrecision - *scale;
        if (t->fraction != nullptr) {
            std::optional<int> v = f.compileTimeInt(t->fraction, s, "the fraction-specifier");
            if (!v) {
                return std::nullopt;
            }
            fraction = *v;
        }
        if (*scale + fraction <= 0 || *scale + fraction > m.maxFixedPrecision) {
            a.error(t->span, "the sum of scale and fraction (" + std::to_string(*scale + fraction)
                    + ") must be greater than zero and not exceed MAXFIXEDPRECISION = "
                    + std::to_string(m.maxFixedPrecision) + " (2.1.1.3)");
            return std::nullopt;
        }
        return TypeInfo{Type::Fixed(*scale, fraction), t->rounding, nullptr};
    }
    if (auto* t = d->as<typedesc::BitType>()) {
        int size = 1;
        if (t->size != nullptr) {
            std::optional<int> v = f.compileTimeInt(t->size, s, "the bit-size");
            if (!v) {
                return std::nullopt;
            }
            if (*v < 1 || *v > m.maxBits) {
                a.error(t->size->span, "the bit-size must be at least one and at most MAXBITS = "
                        + std::to_string(m.maxBits) + " (2.1.1.4)");
                return std::nullopt;
            }
            size = *v;
        }
        return TypeInfo{Type::Bit(size), ' ', nullptr};
    }
    if (auto* t = d->as<typedesc::CharacterType>()) {
        int size = 1;
        if (t->size != nullptr) {
            std::optional<int> v = f.compileTimeInt(t->size, s, "the character-size");
            if (!v) {
                return std::nullopt;
            }
            if (*v < 1 || *v > m.maxBytes) {
                a.error(t->size->span, "the character-size must be at least one and at most MAXBYTES = "
                        + std::to_string(m.maxBytes) + " (2.1.1.5)");
                return std::nullopt;
            }
            size = *v;
        }
        return TypeInfo{Type::Char(size), ' ', nullptr};
    }
    if (auto* t = d->as<typedesc::StatusType>()) {
        std::optional<Type> st = statusType(t, s);
        if (!st) {
            return std::nullopt;
        }
        return TypeInfo{*st, ' ', nullptr};
    }
    if (auto* t = d->as<typedesc::PointerType>()) {
        return TypeInfo{Type::Pointer(t->typeName == nullptr ? nullptr : new PointerTarget(t->typeName, s)), ' ',
                nullptr};
    }
    auto* t = d->as<typedesc::TypeName>();
    Symbol* sym = s->lookup(t->name->key());
    if (sym == nullptr) {
        a.error(t->span, t->name->text + " is not declared (2.0)");
        return std::nullopt;
    }
    auto* tn = sym->as<TypeNameSymbol>();
    if (tn == nullptr || tn->typeKind != TypeNameSymbol::Kind::ITEM) {
        a.error(t->span, t->name->text + " is " + article(sym->kind()) + ", not an item type name (2.1.1, 2.2)");
        return std::nullopt;
    }
    return TypeInfo{tn->itemType, tn->rounding, tn};
}

// The type of `(* type *)`: an item type, or a table type name (7.0).
std::optional<Declarations::TypeInfo> Declarations::conversionType(const TypeDesc* d, Scope* s) {
    if (auto* t = d->as<typedesc::TypeName>()) {
        if (auto* tn = symAs<TypeNameSymbol>(s->lookup(t->name->key()))) {
            switch (tn->typeKind) {
                case TypeNameSymbol::Kind::ITEM: return TypeInfo{tn->itemType, tn->rounding, tn};
                case TypeNameSymbol::Kind::TABLE: return TypeInfo{Type::Table(tn->table), ' ', tn};
                default:
                    a.error(t->span, "a block type cannot be the target of a conversion (7.0)");
                    return std::nullopt;
            }
        }
    }
    return itemType(d, s);
}

// A status-item-description (2.1.1.6).
std::optional<Type> Declarations::statusType(const typedesc::StatusType* t, Scope* s) {
    auto* list = new StatusList();
    bool ok = true;
    for (const typedesc::StatusSublist* sub : t->sublists) {
        long long next = 0;
        if (sub->index != nullptr) {
            list->defaultRepresentation = false;
            std::optional<BigInt> v = f.compileTimeInteger(sub->index, s, "the status-list-index");
            if (!v) {
                return std::nullopt;
            }
            next = v->toLong();
        }
        for (const formula::StatusConstant* c : sub->constants) {
            if (list->contains(c->status)) {
                a.error(c->span, "the status constant V(" + c->status + ") occurs twice in the status list"
                                                                        " (2.1.1.6)");
                ok = false;
            }
            if (std::find(list->reps.begin(), list->reps.end(), next) != list->reps.end()) {
                a.error(c->span, "V(" + c->status + ") receives the representation " + std::to_string(next)
                        + ", which another status constant of the list already has (2.1.1.6)");
                ok = false;
            }
            list->constants.push_back(c->status);
            list->reps.push_back(next);
            next++;
        }
    }
    if (!ok) {
        return std::nullopt;
    }
    long long limitMax = Machine::maxInt(m.bitsInWord - 1).toLong();
    long long limitMin = Machine::minInt(m.bitsInWord - 1).toLong();
    if (list->maxRep() > limitMax || list->minRep() < limitMin) {
        a.error(t->span, "a status representation lies outside MININT(BITSINWORD-1) .. MAXINT(BITSINWORD-1) ("
                + std::to_string(limitMin) + " .. " + std::to_string(limitMax) + ") (2.1.1.6)");
        return std::nullopt;
    }
    int min = std::max(1, std::max(Machine::minSize(BigInt(list->maxRep())), Machine::minSize(BigInt(list->minRep()))));
    int size = min;
    if (t->size != nullptr) {
        std::optional<int> v = f.compileTimeInt(t->size, s, "the status-size");
        if (!v) {
            return std::nullopt;
        }
        if (*v < min || *v > m.maxIntSize) {
            a.error(t->size->span, "the status-size must be at least " + std::to_string(min) + " (the minimum for the"
                    " representations) and at most MAXINTSIZE = " + std::to_string(m.maxIntSize) + " (2.1.1.6)");
            return std::nullopt;
        }
        size = *v;
    }
    return Type::Status(list, size);
}

// ================================================================== tables (2.1.2)

void Declarations::table(const decl::Table* d, Scope* s, const Ctx& ctx) {
    auto* sym = new TableSymbol(d->name->text, d->name);
    auto* shape = new TableShape(d->name->text, false);
    sym->shape = shape;
    sym->node = d;
    sym->constant = d->constant;
    sym->explicitStatic = d->isStatic;
    sym->block = ctx.block;
    sym->role = role(d->name, ctx, s);
    sym->alloc = alloc(s, ctx, d->isStatic, d->constant);
    sym->def = ctx.external == "DEF";
    sym->ref = ctx.external == "REF";
    dimensions(d->dimensions, shape, s, sym->formal());
    bool declared = declareName(sym, d->name, s);
    if (declared) {
        bindParam(sym, s);
    }
    if (ctx.block != nullptr) {
        ctx.block->components.push_back(sym);
    }
    const Preset* entryPreset = description(d->description, shape, s, ctx, sym, false);
    if (declared) {
        // only now is the entry known, which the agreement of DEF and REF compares (2.5.1)
        a.checkExternalAgreement(sym, d->name, s);
    }
    bool hasPreset = entryPreset != nullptr || std::any_of(shape->items.begin(), shape->items.end(),
            [](const TableItemSymbol* i) { return i->node != nullptr && i->node->preset != nullptr; });
    sym->preset = hasPreset;
    dataChecks(sym, d->name, d->isStatic, hasPreset, s, ctx, "table", "2.1.2");
    a.layout.table(shape, d->span);
    if (entryPreset != nullptr) {
        sym->presetValue = tablePreset(entryPreset, shape, s);
        if (ctx.block == nullptr) {
            a.presetOverlaps.data(sym);
        }
    }
    for (TableItemSymbol* item : shape->items) {
        if (item->table == sym && item->node != nullptr && item->node->preset != nullptr) {
            item->presetValue = itemPreset(item, shape, s);
        }
    }
    checkSpecifiedPresetOverlap(shape, entryPreset != nullptr);
}

// A dimension-list (2.1.2.1).
void Declarations::dimensions(const std::vector<const decl::Dimension*>& ds, TableShape* shape, Scope* s,
        bool formal) {
    if (ds.size() > 7) {
        a.error(ds[7]->span, "a table has at most seven dimensions (2.1.2.1)");
    }
    auto star = [](const decl::Dimension* d) { return d->upper == nullptr; };
    bool anyStar = std::any_of(ds.begin(), ds.end(), star);
    if (anyStar && formal && !std::all_of(ds.begin(), ds.end(), star)) {
        a.error(ds.front()->span, "if any dimension of a formal table parameter is *, all must be * (2.1.2.1)");
    }
    for (const decl::Dimension* d : ds) {
        if (d->upper == nullptr) {
            if (!formal) {
                a.error(d->span, "a * dimension may appear only in the declaration of a formal table parameter"
                                 " (2.1.2.1)");
            }
            Type t = a.types.signedOfSize(Machine::minSize(BigInt(m.maxTableSize)));
            shape->dims.push_back(Dim{Value::Int(BigInt(0)), Value(), t, true});
            continue;
        }
        std::optional<Dim> dim = dimension(d, s);
        shape->dims.push_back(dim ? *dim : Dim{Value::Int(BigInt(0)), Value::Int(BigInt(0)), Type::error(), false});
    }
}

std::optional<Dim> Declarations::dimension(const decl::Dimension* d, Scope* s) {
    const BFormula* up = f.bind(d->upper, s);
    const BFormula* lo = d->lower == nullptr ? nullptr : f.bind(d->lower, s);
    // status constants take the type of the other bound if that is determined independently (7.0 (8))
    if (lo != nullptr && Formulas::ambiguousStatus(lo) && Formulas::ambiguousStatus(up)) {
        const BFormula* ls = trySettle(lo, s);
        const BFormula* us = trySettle(up, s);
        if (ls == nullptr && us == nullptr) {
            a.error(d->span, "both bounds are status constants that belong to more than one status type; one must"
                             " be disambiguated with a status conversion (2.1.2.1)");
            return std::nullopt;
        }
        if (ls != nullptr) {
            lo = ls;
            up = f.coerce(up, lo->type, ' ', Formulas::Site::BOUND, s);
        } else {
            up = us;
            lo = f.coerce(lo, up->type, ' ', Formulas::Site::BOUND, s);
        }
    } else if (lo != nullptr && Formulas::ambiguousStatus(lo) && up->type.isStatus()) {
        lo = f.coerce(lo, up->type, ' ', Formulas::Site::BOUND, s);
    } else if (lo != nullptr && Formulas::ambiguousStatus(up) && lo->type.isStatus()) {
        up = f.coerce(up, lo->type, ' ', Formulas::Site::BOUND, s);
    }
    up = f.settle(up, s);
    if (lo != nullptr) {
        lo = f.settle(lo, s);
    }
    if (up->type.isError() || (lo != nullptr && lo->type.isError())) {
        return std::nullopt;
    }
    if (up->type.isInt()) {
        if (lo != nullptr && !lo->type.isInt()) {
            a.error(d->span, "the bounds must both be integer formulas or both status formulas of the same type"
                             " (2.1.2.1)");
            return std::nullopt;
        }
        if (!f.requireCompileTime(up, "a bound") || (lo != nullptr && !f.requireCompileTime(lo, "a bound"))) {
            return std::nullopt;
        }
        BigInt u = up->value.i;
        BigInt l = lo == nullptr ? BigInt(0) : lo->value.i;
        if (l > u) {
            a.error(d->span, "the lower bound " + l.str() + " is greater than the upper bound " + u.str()
                    + " (2.1.2.1)");
            return std::nullopt;
        }
        BigInt maxbound = BigInt::max(u.abs(), l.abs());
        Type t = a.types.signedOfSize(Machine::minSize(u.abs() >= l.abs() ? u : l));
        if (maxbound.bitLength() > 62) {
            a.error(d->span, "the bound is too large");
            return std::nullopt;
        }
        return Dim{Value::Int(l), Value::Int(u), t, false};
    }
    if (up->type.isStatus()) {
        const Type& st = up->type;
        if (!st.list->defaultRepresentation) {
            a.error(d->span, "only status types with default representation may be used in dimensions (2.1.2.1)");
            return std::nullopt;
        }
        if (lo != nullptr && !(lo->type.isStatus() && a.types.equivalent(lo->type, st))) {
            a.error(d->span, "the bounds must both be status formulas of the same type or both integer formulas"
                             " (2.1.2.1)");
            return std::nullopt;
        }
        if (!f.requireCompileTime(up, "a bound") || (lo != nullptr && !f.requireCompileTime(lo, "a bound"))) {
            return std::nullopt;
        }
        Value l = lo == nullptr ? Value::Status(st.list->first(), st.list->rep(st.list->first())) : lo->value;
        if (Dim::ordinal(l) > Dim::ordinal(up->value)) {
            a.error(d->span, "the lower bound " + l.str() + " is greater than the upper bound " + up->value.str()
                    + " (2.1.2.1)");
            return std::nullopt;
        }
        return Dim{l, up->value, st, false};
    }
    a.error(d->upper->span, "a bound is a compile-time integer or status formula; this one has type " + up->type.str()
            + " (2.1.2.1)");
    return std::nullopt;
}

const BFormula* Declarations::trySettle(const BFormula* b, Scope* s) {
    std::vector<Type> c = s->statusTypesWith(b->type.constant);
    return c.size() == 1 ? f.coerce(b, c.front(), ' ', Formulas::Site::BOUND, s) : nullptr;
}

namespace {
bool hasTableItem(const std::vector<const Decl*>& body) {
    return std::any_of(body.begin(), body.end(), [](const Decl* x) { return x->is<decl::TableItem>(); });
}

bool hasItemPreset(const std::vector<const Decl*>& body) {
    return std::any_of(body.begin(), body.end(), [](const Decl* x) {
        auto* t = x->as<decl::TableItem>();
        return t != nullptr && t->preset != nullptr;
    });
}

bool hasAnyPreset(const Preset* preset, const OptList<const Decl*>& body) {
    return preset != nullptr || (body.present && hasItemPreset(body));
}
}  // namespace

// A table-description or table-type-specifier after the dimension list. Declares the items of the
// entry and returns the entry preset, if any.
const Preset* Declarations::description(const decl::TableDescription* desc, TableShape* shape, Scope* s, const Ctx&,
        TableSymbol* table, bool typeDecl) {
    if (desc->structure != nullptr) {
        const decl::Structure* st = desc->structure;
        if (st->parallel) {
            shape->structure = TableShape::Structure::PARALLEL;
        } else {
            shape->structure = TableShape::Structure::TIGHT;
            if (st->bitsPerEntry != nullptr) {
                auto* c = st->bitsPerEntry->as<formula::Conversion>();
                if (c != nullptr && ((c->type == nullptr && (c->letter == 'S' || c->letter == 'U'))
                                            || (c->type != nullptr && c->type->is<typedesc::IntegerType>()))) {
                    a.error(st->bitsPerEntry->span, "the bits-per-entry must not be an integer conversion"
                                                    " (2.1.2.2)");
                } else {
                    std::optional<int> v = f.compileTimeInt(st->bitsPerEntry, s, "the bits-per-entry");
                    if (v) {
                        shape->bitsPerEntry = *v;
                        shape->explicitBitsPerEntry = true;
                    }
                }
            }
        }
    }
    if (desc->like != nullptr) {
        Symbol* sym = s->lookup(desc->like->key());
        auto* tn = symAs<TypeNameSymbol>(sym);
        if (tn != nullptr && tn->typeKind == TypeNameSymbol::Kind::TABLE) {
            shape->like = tn->table;
            auto& items = tn->table->entryItems();
            shape->items.insert(shape->items.end(), items.begin(), items.end());
            if (shape->dimensioned() && tn->table->dimensioned()) {
                a.error(desc->span, "a table type specifier must not both contain a dimension list and reference a"
                                    " dimensioned table type (2.2)");
            } else if (!shape->dimensioned()) {
                shape->dims.insert(shape->dims.end(), tn->table->dims.begin(), tn->table->dims.end());
            }
        } else {
            a.error(desc->like->span, desc->like->text + (sym == nullptr ? " is not declared" : " is not a table"
                                                                                                " type name") + " (2.2)");
        }
    }
    const Preset* preset = nullptr;
    if (auto* e = desc->entry->as<decl::OrdinaryEntry>()) {
        shape->packing = e->packing;
        preset = e->preset;
        auto* tn = !e->body.present && e->type != nullptr ? e->type->as<typedesc::TypeName>() : nullptr;
        auto* type = tn != nullptr ? symAs<TypeNameSymbol>(s->lookup(tn->name->key())) : nullptr;
        if (type != nullptr && type->typeKind == TypeNameSymbol::Kind::TABLE) {
            describedByType(shape, type, desc, table, typeDecl, e);
        } else if (!e->body.present) {
            std::optional<TypeInfo> t = itemType(e->type, s);
            shape->hasEntryType = true;
            if (t) {
                shape->entryType = t->type;
                shape->entryRounding = t->rounding;
                if (t->type.isStatus()) {
                    s->addStatusType(t->type);
                }
            } else {
                shape->entryType = Type::error();
            }
        } else {
            for (const Decl* item : e->body) {
                if (auto* ti = item->as<decl::TableItem>()) {
                    tableItem(ti, shape, table, s, false);
                    if (e->preset != nullptr && ti->preset != nullptr) {
                        a.error(ti->span, "a table preset precedes the table body, so the table item"
                                          " declarations cannot contain presets (2.1.2.3)");
                    }
                }
            }
            if (!hasTableItem(e->body)) {
                a.error(e->span, "an ordinary table body must contain at least one table item declaration"
                                 " (2.1.2.3)");
            }
        }
        if (typeDecl && hasAnyPreset(e->preset, e->body)) {
            a.error(e->span, "an entry specifier in a table type declaration must not contain a table preset"
                             " (2.1.2.3, 2.2)");
        }
    } else if (auto* e = desc->entry->as<decl::SpecifiedEntry>()) {
        shape->specified = true;
        shape->variable = e->variable;
        preset = e->preset;
        if (e->variable) {
            if (!e->body.present || e->preset != nullptr || desc->structure != nullptr || hasItemPreset(e->body)) {
                a.error(e->span, "a variable-length-entry specified table must contain a specified table body"
                                 " and cannot contain table presets or structure specifiers (2.1.2.4)");
            }
        } else if (shape->tight()) {
            if (e->wordsPerEntry != nullptr) {
                a.error(e->wordsPerEntry->span, "the entry-size must be omitted on tightly structured tables"
                                                " (2.1.2.4)");
            }
        } else if (e->wordsPerEntry == nullptr) {
            a.error(e->span, "the entry-size must be present in a specified table that is not tightly structured"
                             " (2.1.2.4)");
        } else {
            std::optional<int> v = f.compileTimeInt(e->wordsPerEntry, s, "the entry-size");
            if (v) {
                if (*v <= 0 || *v > m.maxBits / m.bitsInWord) {
                    a.error(e->wordsPerEntry->span, "the entry-size must be greater than zero and at most"
                            " MAXBITS/BITSINWORD = " + std::to_string(m.maxBits / m.bitsInWord) + " (2.1.2.4)");
                } else {
                    shape->entrySize = *v;
                }
            }
        }
        if (!e->body.present) {
            std::optional<TypeInfo> t = itemType(e->type, s);
            shape->hasEntryType = true;
            shape->entryType = t ? t->type : Type::error();
            shape->entryRounding = t ? t->rounding : ' ';
            if (e->location != nullptr) {
                std::pair<int, int> loc = location(e->location, s);
                shape->entryStarBit = e->location->startingBit == nullptr;
                shape->entryBit = loc.first;
                shape->entryWord = loc.second;
            }
        } else {
            for (const Decl* item : e->body) {
                if (auto* ti = item->as<decl::TableItem>()) {
                    tableItem(ti, shape, table, s, true);
                    if (e->preset != nullptr && ti->preset != nullptr) {
                        a.error(ti->span, "a table preset precedes the table body, so the table item"
                                          " declarations cannot contain presets (2.1.2.4)");
                    }
                }
            }
            if (!hasTableItem(e->body)) {
                a.error(e->span, "a specified table body must contain at least one table item declaration"
                                 " (2.1.2.4)");
            }
        }
        if (typeDecl && hasAnyPreset(e->preset, e->body)) {
            a.error(e->span, "an entry specifier in a table type declaration must not contain a table preset"
                             " (2.1.2.4, 2.2)");
        }
    }
    if (desc->structure != nullptr && !shape->dimensioned()) {
        a.error(desc->structure->span, "a structure specifier in an undimensioned table is prohibited (2.1.2)");
        shape->structure = TableShape::Structure::SERIAL;
    }
    auto* o = desc->entry->as<decl::OrdinaryEntry>();
    shape->order = a.directives.orderIn(desc->entry->span,
            o != nullptr && o->body.present ? static_cast<const std::vector<const Decl*>&>(o->body)
                                            : std::vector<const Decl*>());
    return preset;
}

void Declarations::describedByType(TableShape* shape, TypeNameSymbol* type, const decl::TableDescription* desc,
        TableSymbol* table, bool typeDecl, const decl::OrdinaryEntry* e) {
    TableShape* t = type->table;
    shape->describedBy = t;
    if (table != nullptr) {
        table->typeName = type;
    }
    if (shape->dimensioned() && t->dimensioned()) {
        if (typeDecl) {
            a.error(desc->span, "a table type specifier must not both contain a dimension list and reference a"
                                " dimensioned table type (2.2)");
        } else {
            a.error(desc->span, "the table has a dimension list, so its table type " + type->name + " must not be"
                                                                                                    " dimensioned (2.1.2)");
        }
    }
    if (!shape->dimensioned() && t->dimensioned()) {
        shape->dims.insert(shape->dims.end(), t->dims.begin(), t->dims.end());
        shape->structure = t->structure;
        shape->bitsPerEntry = t->bitsPerEntry;
    }
    if (e->packing != ' ') {
        a.error(e->span, "a packing specifier cannot precede a table type name (2.1.2)");
    }
}

// `POS ( starting-bit , starting-word )` as {bit, word}; bit -1 for `*`.
std::pair<int, int> Declarations::location(const decl::Location* loc, Scope* s) {
    int bit = -1;
    if (loc->startingBit != nullptr) {
        bit = f.compileTimeInt(loc->startingBit, s, "the starting-bit").value_or(0);
    }
    int word = f.compileTimeInt(loc->startingWord, s, "the starting-word").value_or(0);
    return {bit, word};
}

TableItemSymbol* Declarations::tableItem(const decl::TableItem* d, TableShape* owner, TableSymbol* table, Scope* s,
        bool specified) {
    auto* sym = new TableItemSymbol(d->name->text, d->name);
    sym->node = d;
    sym->owner = owner;
    sym->table = table;
    sym->packing = d->packing;
    std::optional<TypeInfo> t = itemType(d->type, s);
    if (t) {
        sym->type = t->type;
        sym->rounding = t->rounding;
        sym->typeName = t->typeName;
    }
    if (specified && d->location != nullptr) {
        std::pair<int, int> loc = location(d->location, s);
        sym->starBit = d->location->startingBit == nullptr;
        sym->bit = loc.first;
        sym->word = loc.second;
    }
    owner->items.push_back(sym);
    if (declareName(sym, d->name, s) && sym->type.isStatus()) {
        s->addStatusType(sym->type);
    }
    return sym;
}

// ================================================================== presets (2.1.6)

namespace {
BPreset::Option omitted() { return BPreset::Option(); }

BPreset::Option itemOption(const BFormula* value) {
    BPreset::Option o;
    o.k = BPreset::Option::K::Item;
    o.value = value;
    return o;
}

BPreset::Option nestedOption(std::vector<BPreset::Option> options) {
    BPreset::Option o;
    o.k = BPreset::Option::K::Nested;
    o.options = std::move(options);
    return o;
}

// The text with every run of white space replaced by one blank.
std::string collapseSpace(const std::string& text) {
    std::string out;
    bool space = false;
    for (char c : text) {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') {
            space = true;
        } else {
            if (space) {
                out += ' ';
                space = false;
            }
            out += c;
        }
    }
    if (space) {
        out += ' ';
    }
    return out;
}
}  // namespace

/// Walks a table preset, giving each value the type of the item it initializes.
struct Declarations::PresetWalk {
    Declarations& d;
    const std::vector<Type>& slots;
    const std::vector<char>& roundings;
    const std::vector<long long>& widths;
    TableShape* shape;
    Scope* s;
    long long position = 0;
    long long maxPosition = 0;
    std::set<long long> positioned;

    BPreset::Option option(const PresetOption* o) {
        Analyzer& a = d.a;
        Formulas& f = d.f;
        if (auto* x = o->as<preset::Omitted>()) {
            advance(x->span);
            return omitted();
        }
        if (auto* v = o->as<preset::Value>()) {
            size_t slot = slots.empty() ? 0 : static_cast<size_t>(position % static_cast<long long>(slots.size()));
            Type t = slots.empty() ? Type::error() : slots[slot];
            const BFormula* b = d.presetValue(v->value, t, slots.empty() ? ' ' : roundings[slot], s);
            if (t.isFixed() && b->value && b->value.isNumber()) {
                // a preset is an assignment (4.1, note): the value must fit the field once it is rounded to it
                try {
                    ValueOps::fieldValue(t, b->value.asNumber(), static_cast<int>(widths[slot]), roundings[slot]);
                } catch (const Violation& x) {
                    a.error(b->span, x.message);
                }
            }
            advance(v->span);
            return itemOption(b);
        }
        if (auto* r = o->as<preset::Repetition>()) {
            std::optional<BigInt> count = f.compileTimeInteger(r->count, s, "the repetition-count");
            long long n = count ? count->toLong() : 0;
            if (count && count->signum() < 0) {
                a.error(r->count->span, "the repetition-count must not be negative (2.1.6)");
                n = 0;
            }
            BPreset::Option out;
            out.k = BPreset::Option::K::Repetition;
            long long start = position;
            for (const PresetOption* x : r->options) {
                out.options.push_back(option(x));
            }
            long long per = position - start;
            position = start + per * n;
            maxPosition = std::max(maxPosition, position);
            out.count = n;
            return out;
        }
        if (auto* pos = o->as<preset::Positioned>()) {
            BPreset::Option out;
            out.k = BPreset::Option::K::Positioned;
            if (pos->indexes.size() != shape->dims.size()) {
                a.error(pos->span, "the preset index specifier has " + std::to_string(pos->indexes.size())
                        + " constant indices, but the table has " + std::to_string(shape->dims.size())
                        + " dimensions (2.1.6)");
                out.options.push_back(option(pos->option));
                return out;
            }
            long long entry = 0;
            for (size_t i = 0; i < pos->indexes.size(); i++) {
                const Dim& dim = shape->dims[i];
                const BFormula* b = f.coerce(f.bind(pos->indexes[i], s), dim.type, ' ', Formulas::Site::PRESET, s);
                if (!f.requireCompileTime(b, "a constant index")) {
                    out.indexes.push_back(Value::Int(BigInt(0)));
                    continue;
                }
                if (!dim.contains(b->value)) {
                    a.error(b->span, "the preset index " + b->value.str() + " is outside the bounds " + dim.str()
                            + " (2.1.6)");
                }
                out.indexes.push_back(b->value);
                long long c = std::max(dim.count(), 1LL);
                entry = entry * c + (Dim::ordinal(b->value) - Dim::ordinal(dim.lower));
            }
            position = entry * std::max<long long>(static_cast<long long>(slots.size()), 1);
            out.options.push_back(option(pos->option));
            return out;
        }
        a.error(o->span, "a parenthesized preset list belongs to a block preset (2.1.6)");
        return omitted();
    }

    void advance(const Span& span) {
        if (!positioned.insert(position).second && shape->dimensioned()) {
            d.a.error(span, "this preset value initializes an item that an earlier value of the preset already"
                            " initializes (2.1.6)");
        }
        position++;
        maxPosition = std::max(maxPosition, position);
    }
};

// The preset of a table entry: values for the items of each entry in turn.
const BPreset* Declarations::tablePreset(const Preset* p, TableShape* shape, Scope* s) {
    std::vector<Type> slots;
    std::vector<char> roundings;
    std::vector<long long> widths;
    TableShape* e = shape->entryShape();
    if (e->hasEntryType) {
        slots.push_back(e->entryType);
        roundings.push_back(e->entryRounding);
        widths.push_back(a.types.entryWidth(shape));
    } else {
        for (TableItemSymbol* i : e->items) {
            slots.push_back(i->type);
            roundings.push_back(i->rounding);
            widths.push_back(a.types.itemWidth(i));
        }
    }
    return presetList(p, slots, roundings, widths, shape, s);
}

// The preset of one item of a table: a value for the item in each entry.
const BPreset* Declarations::itemPreset(TableItemSymbol* item, TableShape* shape, Scope* s) {
    return presetList(item->node->preset, {item->type}, {item->rounding}, {a.types.itemWidth(item)}, shape, s);
}

const BPreset* Declarations::presetList(const Preset* p, const std::vector<Type>& slots,
        const std::vector<char>& roundings, const std::vector<long long>& widths, TableShape* shape, Scope* s) {
    PresetWalk w{*this, slots, roundings, widths, shape, s, 0, 0, {}};
    auto* out = new BPreset();
    for (const PresetOption* o : p->options) {
        out->options.push_back(w.option(o));
    }
    long long entries = shape->entries();
    if (entries >= 0 && !slots.empty() && w.maxPosition > entries * static_cast<long long>(slots.size())) {
        a.error(p->span, std::string("the table preset has more values than the table has ")
                + (slots.size() == 1 ? "entries" : "items in its entries") + " (2.1.6)");
    }
    return out;
}

// In a specified table body, of overlapping items only one may be preset (2.1.2.4).
void Declarations::checkSpecifiedPresetOverlap(TableShape* shape, bool entryPreset) {
    if (!shape->specified || entryPreset) {
        return;
    }
    std::vector<TableItemSymbol*> preset;
    for (TableItemSymbol* i : shape->items) {
        if (i->node != nullptr && i->node->preset != nullptr) {
            preset.push_back(i);
        }
    }
    for (size_t i = 0; i < preset.size(); i++) {
        for (size_t j = i + 1; j < preset.size(); j++) {
            if (a.layout.overlap(preset[i], preset[j])) {
                a.error(preset[j]->declaration->span, preset[j]->name + " overlaps " + preset[i]->name
                        + "; only one of overlapping items can be preset (2.1.2.4)");
            }
        }
    }
}

// ================================================================== blocks (2.1.4)

namespace {
bool hasPreset(const Decl* d) {
    if (auto* i = d->as<decl::Item>()) {
        return i->preset != nullptr;
    }
    if (auto* t = d->as<decl::Table>()) {
        if (auto* o = t->description->entry->as<decl::OrdinaryEntry>()) {
            return hasAnyPreset(o->preset, o->body);
        }
        auto* e = t->description->entry->as<decl::SpecifiedEntry>();
        return e != nullptr && hasAnyPreset(e->preset, e->body);
    }
    if (auto* b = d->as<decl::Block>()) {
        return b->preset != nullptr || (b->body.present && std::any_of(b->body.begin(), b->body.end(), hasPreset));
    }
    return false;
}
}  // namespace

void Declarations::block(const decl::Block* d, Scope* s, const Ctx& ctx) {
    auto* sym = new BlockSymbol(d->name->text, d->name);
    auto* shape = new BlockShape(d->name->text, false);
    shape->enclosing = ctx.block;
    sym->shape = shape;
    shape->symbol = sym;
    sym->node = d;
    sym->explicitStatic = d->isStatic;
    sym->block = ctx.block;
    sym->role = role(d->name, ctx, s);
    sym->alloc = alloc(s, ctx, d->isStatic, false);
    shape->alloc = sym->alloc;
    sym->def = ctx.external == "DEF";
    sym->ref = ctx.external == "REF";
    bool declared = declareName(sym, d->name, s);
    if (declared) {
        bindParam(sym, s);
    }
    if (ctx.block != nullptr) {
        ctx.block->components.push_back(sym);
    }
    if (d->typeName != nullptr) {
        Symbol* t = s->lookup(d->typeName->key());
        auto* tn = symAs<TypeNameSymbol>(t);
        if (tn != nullptr && tn->typeKind == TypeNameSymbol::Kind::BLOCK) {
            shape->describedBy = tn->block;
            sym->typeName = tn;
        } else {
            a.error(d->typeName->span, d->typeName->text + (t == nullptr ? " is not declared" : " is not a block"
                                                                                                " type name") + " (2.2)");
        }
    } else {
        shape->order = a.directives.orderIn(d->span, d->body);
        Ctx inner = ctx.inBlock(shape, false);
        for (const Decl* x : d->body) {
            declaration(x, s, inner);
            if (x->is<decl::Overlay>()) {
                shape->hasOverlay = true;
                shape->overlays.push_back(collapseSpace(x->span.text()));
            }
        }
    }
    if (declared) {
        // only now are the components known, which the agreement of DEF and REF compares (2.5.1)
        a.checkExternalAgreement(sym, d->name, s);
    }
    bool preset = d->preset != nullptr;
    bool componentPresets = d->body.present && std::any_of(d->body.begin(), d->body.end(), hasPreset);
    if (sym->formal() && (d->isStatic || preset || componentPresets)) {
        a.error(d->name->span, "a formal block parameter must not contain STATIC, a block preset or data with"
                               " presets (2.1.4)");
    } else if (sym->alloc == Alloc::AUTOMATIC && (preset || componentPresets)) {
        a.error(d->name->span, "only blocks with STATIC allocation may contain presets (2.1.4)");
    }
    if (d->body.present && sym->alloc == Alloc::AUTOMATIC && std::any_of(d->body.begin(), d->body.end(), [](const Decl* x) {
            auto* i = x->as<decl::Item>();
            auto* t = x->as<decl::Table>();
            return (i != nullptr && i->constant) || (t != nullptr && t->constant);
        })) {
        a.error(d->name->span, "a block containing a constant declaration must have STATIC allocation (2.1.4)");
    }
    if (ctx.block != nullptr && d->isStatic) {
        a.error(d->name->span, "a declaration within a block must not contain STATIC (2.1.4)");
    }
    if (ctx.inBlockType && preset) {
        a.error(d->name->span, "a type declaration must not contain a preset (2.2)");
    }
    if (sym->formal() && !ctx.external.empty()) {
        a.error(d->name->span, "a formal parameter cannot be declared external (2.5, 3.3)");
    }
    a.layout.block(shape);
    if (preset) {
        if (shape->describedBy == nullptr) {
            a.error(d->preset->span, "a block preset is used only for a block declared with a block type name"
                                     " (2.1.6)");
        } else {
            sym->presetValue = blockPreset(d->preset->options, shape->contents(), s);
        }
    }
    if (ctx.block == nullptr) {
        a.presetOverlaps.data(sym);
    }
}

// A block preset: values for the components in the order of their declaration (2.1.6).
const BPreset* Declarations::blockPreset(const std::vector<const PresetOption*>& options, BlockShape* shape,
        Scope* s) {
    auto* out = new BPreset();
    const std::vector<Symbol*>& comps = shape->components;
    for (size_t i = 0; i < options.size(); i++) {
        const PresetOption* o = options[i];
        if (i >= comps.size()) {
            a.error(o->span, "the block preset has more values than the block has components (2.1.6)");
            break;
        }
        Symbol* c = comps[i];
        auto* v = o->as<preset::Value>();
        auto* n = o->as<preset::Nested>();
        auto* item = c->as<ItemSymbol>();
        auto* t = c->as<TableSymbol>();
        auto* b = c->as<BlockSymbol>();
        if (o->is<preset::Omitted>()) {
            out->options.push_back(omitted());
        } else if (v != nullptr && item != nullptr) {
            out->options.push_back(itemOption(presetValue(v->value, item->type, item->rounding, s)));
        } else if (n != nullptr && t != nullptr) {
            out->options.push_back(nestedOption(tablePreset(new Preset(n->options, n->span), t->shape, s)->options));
        } else if (n != nullptr && b != nullptr) {
            out->options.push_back(nestedOption(blockPreset(n->options, b->shape->contents(), s)->options));
        } else {
            a.error(o->span, "the preset value does not fit the component " + c->name + " of the block; a"
                             " table or block is preset with a parenthesized list (2.1.6)");
            out->options.push_back(omitted());
        }
    }
    return out;
}

// ================================================================== type declarations (2.2)

void Declarations::itemTypeDeclaration(const decl::ItemType* d, Scope* s, const Ctx& ctx) {
    auto* sym = new TypeNameSymbol(d->name->text, d->name, TypeNameSymbol::Kind::ITEM);
    if (ctx.formals != nullptr && ctx.formals->count(d->name->key()) > 0) {
        a.error(d->name->span, "a formal parameter cannot be declared in a type declaration (3.3)");
    }
    // the type name is known while its description is analyzed, for P TT within it
    declareName(sym, d->name, s);
    std::optional<TypeInfo> t = itemType(d->type, s);
    if (t) {
        sym->itemType = t->type;
        sym->rounding = t->rounding;
        if (t->type.isStatus()) {
            s->addStatusType(t->type);
        }
    }
}

void Declarations::tableTypeDeclaration(const decl::TableType* d, Scope* s, const Ctx& ctx) {
    auto* sym = new TypeNameSymbol(d->name->text, d->name, TypeNameSymbol::Kind::TABLE);
    auto* shape = new TableShape(d->name->text, true);
    shape->typeSymbol = sym;
    sym->table = shape;
    if (ctx.formals != nullptr && ctx.formals->count(d->name->key()) > 0) {
        a.error(d->name->span, "a formal parameter cannot be declared in a type declaration (3.3)");
    }
    declareName(sym, d->name, s);
    dimensions(d->dimensions, shape, s, false);
    description(d->description, shape, s, ctx, nullptr, true);
    TableShape* like = shape->like;
    if (like != nullptr) {
        bool same = like->structure == shape->structure && like->specified == shape->specified
                && like->variable == shape->variable;
        if (!same) {
            a.error(d->description->like->span, "the table type " + like->name + " of the like-option is not"
                    " characterized in the same way (parallel, serial, tight, ordinary, specified,"
                    " variable-length-entry) as " + d->name->text + " (2.2)");
        }
    }
    a.layout.table(shape, d->span);
    if (like != nullptr && like->laidOut) {
        if (shape->specified && shape->entrySize >= 0 && shape->entrySize < like->wordsPerEntry) {
            a.error(d->description->span, "the words-per-entry " + std::to_string(shape->entrySize)
                    + " is less than that of the like-option's type " + like->name + " ("
                    + std::to_string(like->wordsPerEntry) + ") (2.2)");
        }
        if (shape->tight() && shape->bitsPerEntry < like->entryBits) {
            a.error(d->description->span, "the bits per entry " + std::to_string(shape->bitsPerEntry)
                    + " are fewer than those of an entry of " + like->name + " (" + std::to_string(like->entryBits)
                    + ") (2.2)");
        }
    }
}

void Declarations::blockTypeDeclaration(const decl::BlockType* d, Scope* s, const Ctx& ctx) {
    auto* sym = new TypeNameSymbol(d->name->text, d->name, TypeNameSymbol::Kind::BLOCK);
    auto* shape = new BlockShape(d->name->text, true);
    shape->typeSymbol = sym;
    sym->block = shape;
    if (ctx.formals != nullptr && ctx.formals->count(d->name->key()) > 0) {
        a.error(d->name->span, "a formal parameter cannot be declared in a type declaration (3.3)");
    }
    declareName(sym, d->name, s);
    shape->order = a.directives.orderIn(d->span, d->body);
    Ctx inner = ctx.inBlock(shape, true);
    for (const Decl* x : d->body) {
        declaration(x, s, inner);
        if (x->is<decl::Overlay>()) {
            shape->hasOverlay = true;
            shape->overlays.push_back(collapseSpace(x->span.text()));
        }
    }
    a.layout.block(shape);
}

// ================================================================== statement names, externals

void Declarations::statementNames(const decl::StatementNames* d, Scope* s, const Ctx& ctx) {
    for (const Name* n : d->names) {
        auto* l = new LabelSymbol(n->text, n);
        l->declared = true;
        l->ref = ctx.external == "REF";
        l->def = ctx.external == "DEF";
        l->role = role(n, ctx, s);
        if (l->role != Role::NONE && !ctx.external.empty()) {
            a.error(n->span, "a formal parameter cannot be declared external (2.5, 3.3)");
        }
        if (declareName(l, n, s)) {
            bindParam(l, s);
            a.deferStatementName(l, s);
        }
    }
}

void Declarations::external(const decl::External* e, Scope* s, const Ctx& ctx) {
    Ctx inner = ctx.withExternal(e->def ? "DEF" : "REF");
    for (const Decl* d : e->choices) {
        declaration(d, s, inner);
    }
}

void Declarations::blockInstance(const decl::BlockInstance* d, Scope* s, const Ctx&) {
    auto* b = symAs<BlockSymbol>(s->lookup(d->name->key()));
    if (b == nullptr || !b->ref) {
        a.error(d->name->span, "a block instance needs a REF specification of a block " + d->name->text
                + " in this module or a compool it accesses (2.5.1)");
        return;
    }
    b->def = true;
}

// ================================================================== subroutine signatures

namespace {
// The parameter binding of a heading as written, for the comparison of headings (3.0, 3.3).
std::string bindingText(const std::optional<std::string>& binding) {
    return !binding || binding->empty() ? "no parameter binding" : "the binding " + *binding;
}
}  // namespace

// How the signatures of two subroutines differ (3.0: identical attributes; parameters that agree
// in number, type and order; identical result types), if they do.
std::optional<std::string> Declarations::signatureDifference(SubroutineSymbol* x, SubroutineSymbol* y) {
    if (x->function != y->function) {
        return "one is a function, the other a procedure";
    }
    if (x->attribute != y->attribute) {
        return "the subroutine attributes " + x->attribute.value_or("(none)") + " and "
                + y->attribute.value_or("(none)") + " differ";
    }
    if (x->function && !a.types.equivalent(x->result, y->result)) {
        return "the result types " + x->result.str() + " and " + y->result.str() + " differ";
    }
    if (x->inputs.size() != y->inputs.size() || x->outputs.size() != y->outputs.size()) {
        return "the numbers of parameters differ";
    }
    for (size_t i = 0; i < x->inputs.size() + x->outputs.size(); i++) {
        SubroutineSymbol::Param* p = i < x->inputs.size() ? x->inputs[i] : x->outputs[i - x->inputs.size()];
        SubroutineSymbol::Param* q = i < y->inputs.size() ? y->inputs[i] : y->outputs[i - y->inputs.size()];
        if (p->symbol == nullptr || q->symbol == nullptr) {
            continue;
        }
        Type tp;
        Type tq;
        bool hasP = Types::typeOf(p->symbol, tp);
        bool hasQ = Types::typeOf(q->symbol, tq);
        std::string number = std::to_string(i + 1);
        if (hasP && hasQ && !a.types.equivalent(tp, tq)) {
            return "parameter " + number + " has type " + tp.str() + " in one and " + tq.str() + " in the other";
        }
        if (hasP != hasQ || typeid(*p->symbol) != typeid(*q->symbol)) {
            return "parameter " + number + " is " + article(p->symbol->kind()) + " in one and "
                    + article(q->symbol->kind()) + " in the other";
        }
        if (bindingText(p->binding) != bindingText(q->binding)) {
            return "parameter " + number + " has " + bindingText(p->binding) + " in one and "
                    + bindingText(q->binding) + " in the other";
        }
    }
    return std::nullopt;
}

}  // namespace j73
