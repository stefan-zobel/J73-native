#include "sema/formulas.h"

#include <algorithm>
#include <cmath>

#include "sema/analyzer.h"

namespace j73 {

namespace {
const char* sectionOf(Formulas::Site site) {
    switch (site) {
        case Formulas::Site::ASSIGNMENT: return "4.1";
        case Formulas::Site::PRESET: return "2.1.6";
        case Formulas::Site::PARAMETER: return "3.3";
        case Formulas::Site::LOOP: return "4.2";
        case Formulas::Site::CASE: return "4.4";
        case Formulas::Site::INDEX: return "6.1";
        case Formulas::Site::BOUND: return "2.1.2.1";
        case Formulas::Site::RELATION: return "5.2.1";
        case Formulas::Site::CONVERSION: return "7.0";
        default: return "6.2";
    }
}

std::string strip(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n\f\v");
    size_t b = s.find_last_not_of(" \t\r\n\f\v");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
}  // namespace

Formulas::Formulas(Analyzer& analyzer)
    : a(analyzer), m(analyzer.machine), types(analyzer.types), ops(analyzer.machine, analyzer.types) {}

// ================================================================== errors

const BFormula* Formulas::invalid(const Span& span, const std::string& message) {
    a.error(span, message);
    return BFormula::invalid(span);
}

// ================================================================== entry points

// Binds a formula; real literals and ambiguous status constants keep provisional types.
const BFormula* Formulas::bind(const Formula* f, Scope* s) {
    if (auto* l = f->as<formula::IntegerLiteral>()) {
        return integerLiteral(l);
    }
    if (auto* l = f->as<formula::RealLiteral>()) {
        return BFormula::literal(Value::Real(m.realLiteral(l->text)), Type::realLiteral(), l->span);
    }
    if (auto* l = f->as<formula::BitLiteral>()) {
        return bitLiteral(l);
    }
    if (auto* l = f->as<formula::BooleanLiteral>()) {
        return BFormula::literal(Value::Bits(BigInt(l->value ? 1 : 0), 1), Type::boolean(), l->span);
    }
    if (auto* l = f->as<formula::CharacterLiteral>()) {
        std::string chars = toLatin1(l->value);
        return BFormula::literal(Value::Chars(chars), Type::Char(static_cast<int>(chars.size())), l->span);
    }
    if (auto* l = f->as<formula::NullLiteral>()) {
        return BFormula::literal(Value::Null(), Type::nullPointer(), l->span);
    }
    if (auto* c = f->as<formula::StatusConstant>()) {
        return BFormula::literal(Value::Status(c->status, 0), Type::StatusConstant(c->status), c->span);
    }
    if (auto* r = f->as<formula::Ref>()) {
        return ref(r, s, false);
    }
    if (auto* l = f->as<formula::Letter>()) {
        return letter(l);
    }
    if (auto* d = f->as<formula::Dereference>()) {
        return dereference(d, s);
    }
    if (auto* p = f->as<formula::Parenthesized>()) {
        return bind(p->inner, s);
    }
    if (auto* u = f->as<formula::Unary>()) {
        return unary(u, s);
    }
    if (auto* b = f->as<formula::Binary>()) {
        return binary(b, s);
    }
    if (auto* c = f->as<formula::Conversion>()) {
        return conversion(c, s);
    }
    return intrinsic(f->as<formula::Intrinsic>(), s);
}

// Binds a formula and gives it a definite type where no context determines one (8.3.1, 7.0).
const BFormula* Formulas::bindSettled(const Formula* f, Scope* s) { return settle(bind(f, s), s); }

// Gives a formula with a provisional type its context-free type: a real literal is floating with
// default precision (8.3.1); a status constant takes the one status type it belongs to.
const BFormula* Formulas::settle(const BFormula* b, Scope* s) {
    switch (b->type.k) {
        case Type::K::RealLiteral:
            return literalTo(b, Type::Float(m.floatPrecision), ' ', Site::CONVERSION);
        case Type::K::StatusConstant: {
            const std::string& constant = b->type.constant;
            std::vector<Type> candidates = s->statusTypesWith(constant);
            if (candidates.size() == 1) {
                return coerce(b, candidates.front(), ' ', Site::CONVERSION, s);
            }
            if (candidates.empty()) {
                return invalid(b->span, "V(" + constant + ") is not a status constant of any status type"
                                                           " (2.1.1.6)");
            }
            return invalid(b->span, "V(" + constant + ") belongs to more than one status type; a status"
                                                       " conversion must give its type (7.0)");
        }
        case Type::K::FixedQuotient:
            return invalid(b->span, "a quotient with a fixed divisor must be explicitly converted"
                                    " to a fixed type (5.1.3)");
        default:
            return b;
    }
}

bool Formulas::ambiguousStatus(const BFormula* b) { return b->type.k == Type::K::StatusConstant; }

// Converts a formula implicitly to the type a context requires (7.0, 8.3.1); `rounding` is the
// round-or-truncate attribute of the target.
const BFormula* Formulas::coerce(const BFormula* b, const Type& target, char rounding, Site site, Scope* s) {
    const Type& from = b->type;
    if (from.isError() || target.isError()) {
        return b;
    }
    if (from.k == Type::K::RealLiteral) {
        return literalTo(b, target, rounding, site);
    }
    if (from.k == Type::K::StatusConstant) {
        if (target.isStatus() && target.list->contains(from.constant)) {
            return BFormula::literal(Value::Status(from.constant, target.list->rep(from.constant)), target, b->span);
        }
        return invalid(b->span, "V(" + from.constant + ") is not a status constant of " + target.str() + " ("
                + sectionOf(site) + ", 7.0)");
    }
    if (from.k == Type::K::FixedQuotient) {
        return settle(b, s);
    }
    if (types.equivalent(from, target)) {
        return b;
    }
    if (!types.implicitlyConvertible(from, target, false)) {
        return invalid(b->span, notConvertible(from, target, site));
    }
    Value v;
    if (b->value) {
        v = convertValue(b->value, from, target, rounding, b->span, true);
        if (!v) {
            return BFormula::invalid(b->span);
        }
    }
    return BFormula::implicit(b, target, v, b->span);
}

std::string Formulas::notConvertible(const Type& from, const Type& to, Site site) {
    std::string why;
    if (to.isFloat() && from.isFloat()) {
        why = "; floating types are implicitly converted only to the same or greater precision";
    } else if (to.isFixed() && from.isFixed()) {
        why = "; the scale and fraction of the target must be at least as large";
    } else if (to.isPointer() && from.isPointer()) {
        why = "; an untyped pointer must be explicitly converted to a typed pointer";
    } else if (from.className() != to.className()) {
        why = "; " + from.className() + " values are not implicitly converted to " + to.className();
    }
    return "a value of type " + from.str() + " is not implicitly convertible to " + to.str() + why + " ("
            + sectionOf(site) + ", 7.0)";
}

// Converts a real literal to a fixed or floating type (8.3.1).
const BFormula* Formulas::literalTo(const BFormula* b, const Type& target, char rounding, Site) {
    BigDec v = b->value.asNumber();
    if (target.isFloat()) {
        int digits = std::max(m.implFloat(target.precision()), target.precision());
        BigDec r = Machine::roundFloat(v, digits, rounding == ' ' ? 'N' : rounding);
        if (r.abs() > m.maxFloat(target.precision())) {
            return invalid(b->span, "the floating literal exceeds MAXFLOAT(" + std::to_string(target.precision())
                    + ") (8.3.1)");
        }
        return BFormula::literal(Value::Real(r), target, b->span);
    }
    if (target.isFixed()) {
        BigDec r = Machine::roundFixed(v, fixedFraction(target), rounding);
        if (r > Machine::maxFixed(target.scale(), target.fraction())
                || r < Machine::minFixed(target.scale(), target.fraction())) {
            return invalid(b->span, "the fixed literal " + strip(b->span.text()) + " exceeds MAXFIXED("
                    + std::to_string(target.scale()) + "," + std::to_string(target.fraction()) + ") (8.3.1)");
        }
        return BFormula::literal(Value::Real(r), target, b->span);
    }
    if (target.isError()) {
        return b;
    }
    return invalid(b->span, "a real literal is implicitly converted only to a fixed or floating type, not"
                            " to " + target.str() + " (8.3.1)");
}

// ================================================================== compile-time formulas

// Binds a formula that must be known at compile time (5.0) and be an integer; reports an error
// and returns nothing otherwise.
std::optional<BigInt> Formulas::compileTimeInteger(const Formula* f, Scope* s, const std::string& what) {
    const BFormula* b = bindSettled(f, s);
    if (b->type.isError()) {
        return std::nullopt;
    }
    if (!b->type.isInt()) {
        a.error(f->span, what + " is a compile-time-integer-formula; this formula has type " + b->type.str()
                + " (5.1.1)");
        return std::nullopt;
    }
    if (!b->value) {
        a.error(f->span, what + " must be known at compile time (5.1.1, 5.0)");
        return std::nullopt;
    }
    return b->value.i;
}

// A compile-time integer that fits an int, if there is one.
std::optional<int> Formulas::compileTimeInt(const Formula* f, Scope* s, const std::string& what) {
    std::optional<BigInt> v = compileTimeInteger(f, s, what);
    if (!v) {
        return std::nullopt;
    }
    if (v->bitLength() > 31) {
        a.error(f->span, what + " is out of range: " + v->str());
        return std::nullopt;
    }
    return v->toInt();
}

// Requires that a bound formula be known at compile time (5.0), citing the constraint of its type
// class.
bool Formulas::requireCompileTime(const BFormula* b, const std::string& what) {
    if (b->type.isError()) {
        return false;
    }
    if (b->value) {
        return true;
    }
    const char* section;
    switch (b->type.k) {
        case Type::K::Int: section = "5.1.1"; break;
        case Type::K::Float: section = "5.1.2"; break;
        case Type::K::Fixed: section = "5.1.3"; break;
        case Type::K::Bit: section = "5.2"; break;
        case Type::K::Char: section = "5.3"; break;
        case Type::K::Status: section = "5.4"; break;
        case Type::K::Pointer: section = "5.5"; break;
        default: section = "5.0";
    }
    a.error(b->span, what + " must be known at compile time (" + section + ", 5.0)");
    return false;
}

// ================================================================== literals

const BFormula* Formulas::integerLiteral(const formula::IntegerLiteral* l) {
    BigInt v = BigInt::parse(l->digits);
    int size = Machine::minSize(v);
    if (m.implInt(size) < 0) {
        return invalid(l->span, "the integer literal " + v.str() + " exceeds the largest integer size MAXINTSIZE = "
                + std::to_string(m.maxIntSize) + " (8.3.1)");
    }
    return BFormula::literal(Value::Int(v), m.literalType(v), l->span);
}

const BFormula* Formulas::bitLiteral(const formula::BitLiteral* l) {
    BigInt bits;
    for (char ch : l->beads) {
        char c = upperChar(ch);
        int d = names::isDigit(c) ? c - '0' : c - 'A' + 10;
        bits = bits.shiftLeft(l->beadSize) | BigInt(d);
    }
    int size = l->beadSize * static_cast<int>(l->beads.size());
    return BFormula::literal(Value::Bits(bits, size), Type::Bit(size), l->span);
}

const BFormula* Formulas::letter(const formula::Letter* l) {
    ControlLetter* cl = a.controlLetter(l->letter);
    if (cl == nullptr) {
        return invalid(l->span, std::string("the letter ") + l->letter
                + " is not the control letter of an enclosing loop statement (6.2, 4.2)");
    }
    return BFormula::letterRef(cl, cl->type, l->span);
}

// ================================================================== names (6.1, 6.2, 6.3)

// A name with optional parenthesized list and dereference; `target`: whether it is the target of
// an assignment or an actual output parameter.
const BFormula* Formulas::ref(const formula::Ref* r, Scope* s, bool target) {
    Symbol* sym = s->lookup(r->name->key());
    if (sym == nullptr) {
        if (isMachineParameter(r->name->key())) {
            return machineParameter(r, s);
        }
        return invalid(r->name->span, r->name->text + " is not declared (2.0)");
    }
    if (auto* item = sym->as<ItemSymbol>()) {
        return itemRef(r, item, s);
    }
    if (auto* table = sym->as<TableSymbol>()) {
        return tableRef(r, table, s);
    }
    if (auto* item = sym->as<TableItemSymbol>()) {
        return tableItemRef(r, item, s);
    }
    if (auto* block = sym->as<BlockSymbol>()) {
        if (r->inputs.present) {
            return invalid(r->span, block->name + " is a block; it cannot be subscripted (6.1)");
        }
        const BFormula* ptr = blockPointer(r, block->block, block->name, s, "6.1");
        return BFormula::blockRef(block, ptr, Type::Block(block->shape), r->span);
    }
    if (auto* sub = sym->as<SubroutineSymbol>()) {
        return subroutineRef(r, sub, s, target);
    }
    if (auto* t = sym->as<TypeNameSymbol>()) {
        return typeNameConversion(r, t, s);
    }
    if (sym->is<LabelSymbol>()) {
        return invalid(r->span, sym->name + " is a statement name; it is not a formula (4.0)");
    }
    if (sym->is<DefineSymbol>()) {
        return invalid(r->span, sym->name + " is a define-name (2.4)");
    }
    return invalid(r->span, sym->name + " is the name of a module or compool (1.3.2)");
}

const BFormula* Formulas::itemRef(const formula::Ref* r, ItemSymbol* item, Scope* s) {
    if (r->inputs.present) {
        return invalid(r->span, item->name + " is an item; it has no subscript and is not a function (6.1)");
    }
    const BFormula* ptr = blockPointer(r, item->block, item->name, s, "6.1");
    if (ptr != nullptr && ptr->is(BFormula::K::Invalid)) {
        return ptr;
    }
    Value v = item->constant && !item->type.isPointer() ? item->value : Value();
    return BFormula::itemRef(item, ptr, item->type, v, r->span);
}

// The block dereference of a component of a block: required if the block is declared in a block
// type (6.1), not allowed otherwise. Null if there is none.
const BFormula* Formulas::blockPointer(const formula::Ref* r, BlockShape* block, const std::string& name, Scope* s,
        const std::string&) {
    bool inType = block != nullptr && block->inType();
    if (r->dereference == nullptr) {
        if (inType) {
            return invalid(r->span, name + " is declared in the block type " + block->outerType()->name
                    + "; it is reached only with a block dereference '@ pointer' (6.1, 2.1.4)");
        }
        return nullptr;
    }
    if (!inType) {
        return invalid(r->dereference->span, name + " is not a component of a block type or table type; it"
                                                    " takes no dereference (6.1)");
    }
    const BFormula* p = pointerOperand(r->dereference, s);
    if (p->is(BFormula::K::Invalid)) {
        return p;
    }
    TypeNameSymbol* t = p->type.target->type();
    if (t == nullptr || t->block == nullptr || t->block->contents() != block->outerType()->contents()) {
        return invalid(r->dereference->span, "the pointer " + p->type.str() + " does not point to the block type "
                + block->outerType()->name + " (6.1)");
    }
    return p;
}

// The pointer of a dereference: a typed pointer (2.1.1.7, 6.1).
const BFormula* Formulas::pointerOperand(const Formula* f, Scope* s) {
    auto* paren = f->as<formula::Parenthesized>();
    const Formula* inner = paren != nullptr ? paren->inner : f;
    const BFormula* p = bindSettled(inner, s);
    if (p->type.isError()) {
        return BFormula::invalid(f->span);
    }
    if (!p->type.isPointer()) {
        if (p->type.k == Type::K::NullPointer) {
            return invalid(f->span, "NULL cannot be dereferenced (6.1)");
        }
        return invalid(f->span, "a dereference needs a pointer; this formula has type " + p->type.str() + " (6.1)");
    }
    if (p->type.untyped()) {
        return invalid(f->span, "an untyped pointer must be converted to a typed pointer before it is"
                                " dereferenced (2.1.1.7, 6.1)");
    }
    if (p->type.target->unresolved()) {
        return invalid(f->span, "the type name " + p->type.target->name() + " of the pointer is not declared"
                                                                            " (2.1.1.7)");
    }
    return p;
}

namespace {
// The type of an entry of a dimensioned table (6.1).
Type entryType(TableShape* shape) {
    TableShape* e = shape->entryShape();
    if (e->hasEntryType) {
        return e->entryType;
    }
    return Type::Table(shape->entry());
}

bool isInvalid(const BFormula* b) { return b != nullptr && b->is(BFormula::K::Invalid); }
}  // namespace

const BFormula* Formulas::tableRef(const formula::Ref* r, TableSymbol* table, Scope* s) {
    if (r->outputs.present) {
        return invalid(r->span, table->name + " is a table, not a function (6.1)");
    }
    const BFormula* ptr = blockPointer(r, table->block, table->name, s, "6.1");
    if (isInvalid(ptr)) {
        return ptr;
    }
    TableShape* shape = table->shape;
    if (!r->inputs.present) {
        return BFormula::tableRef(table, {}, ptr, Type::Table(shape), r->span);
    }
    if (!shape->dimensioned()) {
        return invalid(r->span, table->name + " is not dimensioned; it takes no subscript (6.1)");
    }
    auto sub = subscript(r->inputs, shape, table->name, r->span, s, table->constant);
    if (!sub) {
        return BFormula::invalid(r->span);
    }
    return BFormula::tableRef(table, OptList<const BFormula*>(*sub), ptr, entryType(shape), r->span);
}

// A subscript: as many indices as dimensions, each convertible to the type of its dimension and
// within its bounds if known (6.1, 6.2).
std::optional<std::vector<const BFormula*>> Formulas::subscript(const std::vector<const Formula*>& indices,
        TableShape* shape, const std::string& name, const Span& span, Scope* s, bool constantTable) {
    std::string section = constantTable ? "6.2" : "6.1";
    if (indices.size() != shape->dims.size()) {
        a.error(span, "the subscript of " + name + " has " + std::to_string(indices.size()) + " ind"
                + (indices.size() == 1 ? "ex" : "ices") + ", but the table has " + std::to_string(shape->dims.size())
                + " dimension" + (shape->dims.size() == 1 ? "" : "s") + " (" + section + ")");
        return std::nullopt;
    }
    std::vector<const BFormula*> out;
    bool ok = true;
    for (size_t i = 0; i < indices.size(); i++) {
        const Dim& d = shape->dims[i];
        const BFormula* b = bind(indices[i], s);
        if (d.star) {
            b = settle(b, s);
            if (!b->type.isInt() && !b->type.isError()) {
                a.error(b->span, "an index of a * dimension is an integer formula (6.1)");
                ok = false;
            }
        } else if (constantTable) {
            // the index of a constant table must have the type of its dimension (6.2)
            b = coerce(b, d.type, ' ', Site::CONSTANT_INDEX, s);
            if (b->is(BFormula::K::Implicit) && !types.equivalent(b->operand->type, d.type)) {
                a.error(b->span, "an index of the constant table " + name + " must have the type " + d.type.str()
                        + " of its dimension; this one has type " + b->operand->type.str() + " (6.2)");
                ok = false;
            }
            if (b->value && !d.contains(b->value)) {
                a.error(b->span, "the index " + b->value.str() + " is outside the bounds " + d.str() + " of dimension "
                        + std::to_string(i) + " of " + name + " (6.2)");
                ok = false;
            }
        } else {
            b = coerce(b, d.type, ' ', Site::INDEX, s);
            if (b->value && !d.contains(b->value)) {
                a.error(b->span, "the index " + b->value.str() + " is outside the bounds " + d.str() + " of dimension "
                        + std::to_string(i) + " of " + name + " (6.1)");
                ok = false;
            }
        }
        if (b->type.isError()) {
            ok = false;
        }
        out.push_back(b);
    }
    if (!ok) {
        return std::nullopt;
    }
    return out;
}

const BFormula* Formulas::tableItemRef(const formula::Ref* r, TableItemSymbol* item, Scope* s) {
    if (r->outputs.present) {
        return invalid(r->span, item->name + " is a table item, not a function (6.1)");
    }
    TableShape* dimsOf;
    const BFormula* ptr = nullptr;
    bool inTableType = item->owner->isType;
    BlockShape* block = item->table != nullptr ? item->table->block : nullptr;
    bool inBlockType = block != nullptr && block->inType();
    bool constant = item->table != nullptr && item->table->constant;
    if (inTableType) {
        if (r->dereference == nullptr) {
            return invalid(r->span, item->name + " is declared in the table type " + item->owner->name
                    + "; it is reached only with a table dereference '@ pointer' (6.1, 2.1.2)");
        }
        ptr = pointerOperand(r->dereference, s);
        if (isInvalid(ptr)) {
            return ptr;
        }
        TypeNameSymbol* t = ptr->type.target->type();
        if (t->table == nullptr || !t->table->hasItem(item)) {
            return invalid(r->dereference->span, "the pointer " + ptr->type.str() + " does not point to a table whose"
                    " entry contains " + item->name + " (6.1)");
        }
        if (!t->table->dimensioned() && (t->table->parallel() || t->table->tight())) {
            return invalid(r->dereference->span, "a pointer to an undimensioned parallel or tight table type"
                                                 " cannot be dereferenced (6.1)");
        }
        dimsOf = t->table;
    } else if (inBlockType) {
        ptr = blockPointer(r, block, item->name, s, "6.1");
        if (isInvalid(ptr)) {
            return ptr;
        }
        dimsOf = item->table->shape;
    } else {
        if (r->dereference != nullptr) {
            return invalid(r->dereference->span, item->name + " belongs to the table " + item->table->name
                    + ", not to a table type; it takes no dereference (6.1)");
        }
        dimsOf = item->table->shape;
    }
    OptList<const BFormula*> sub;
    if (dimsOf->dimensioned()) {
        if (!r->inputs.present) {
            return invalid(r->span, "the table of " + item->name + " is dimensioned; " + item->name
                    + " needs a subscript (" + (constant ? "6.2" : "6.1") + ")");
        }
        auto bound = subscript(r->inputs, dimsOf, item->name, r->span, s, constant);
        if (!bound) {
            return BFormula::invalid(r->span);
        }
        sub = OptList<const BFormula*>(*bound);
    } else if (r->inputs.present) {
        return invalid(r->span, "the table of " + item->name + " is not dimensioned; " + item->name
                + " takes no subscript (6.1)");
    }
    return BFormula::tableItemRef(item, sub, ptr, item->type, r->span);
}

const BFormula* Formulas::subroutineRef(const formula::Ref* r, SubroutineSymbol* sub, Scope* s, bool target) {
    if (sub->machineSpecific) {
        return machineSpecificCall(r, sub, s);
    }
    a.ensureSignature(sub);
    if (target && !r->inputs.present && r->dereference == nullptr) {
        if (sub->function && isWithin(s, sub)) {
            return BFormula::functionResult(sub, sub->result, r->span);
        }
        return invalid(r->span, sub->name + " is a " + sub->kind() + "; a function name is a variable only within"
                                                                    " the body of that function (6.1, 3.2)");
    }
    if (!sub->function) {
        return invalid(r->span, sub->name + " is a procedure; only functions are called in formulas (6.3, 4.5)");
    }
    if (r->dereference != nullptr) {
        return invalid(r->dereference->span, "a function call takes no dereference (6.3)");
    }
    if (isWithin(s, sub) && !sub->recursive()) {
        a.warning(r->span, "this call of " + sub->name + " within its own body is a recursive invocation, but "
                + sub->name + " is not declared REC (3.2)");
    }
    std::optional<Parameters::Bound> args = a.parameters.bind(sub, r->inputs, r->outputs, r->span, s);
    a.noteCall(s, sub);
    if (!args) {
        return BFormula::invalid(r->span);
    }
    return BFormula::call(sub, args->inputs, args->outputs, sub->result, r->span);
}

// A call of a machine-specific function (3.5): floating arguments of any precision; the result
// has the type of the argument (both arguments of ARCTAN2 are converted to the greater
// precision), or S MAXINTSIZE for FLOOR and CEILING.
const BFormula* Formulas::machineSpecificCall(const formula::Ref* r, SubroutineSymbol* sub, Scope* s) {
    size_t arity = sub->name == "ARCTAN2" ? 2 : 1;
    if (r->dereference != nullptr || r->outputs.present || r->inputs.size() != arity) {
        return invalid(r->span, sub->name + " is a machine-specific function of " + std::to_string(arity)
                + " floating argument" + (arity == 1 ? "" : "s") + " (3.5)");
    }
    std::vector<const BFormula*> args;
    int precision = 0;
    for (const Formula* f : r->inputs) {
        const BFormula* b = bindSettled(f, s);
        if (b->type.isError()) {
            return BFormula::invalid(r->span);
        }
        if (!b->type.isFloat()) {
            return invalid(b->span, "the argument of " + sub->name + " is a floating formula; this one has type "
                    + b->type.str() + " (3.5)");
        }
        precision = std::max(precision, b->type.precision());
        args.push_back(b);
    }
    Type common = Type::Float(precision);
    for (const BFormula*& arg : args) {
        arg = coerce(arg, common, ' ', Site::PARAMETER, s);
    }
    Type result = sub->name == "FLOOR" || sub->name == "CEILING" ? Type::Int(true, m.maxIntSize) : common;
    return BFormula::call(sub, args, {}, result, r->span);
}

// Whether scope `s` lies within the body of subroutine `sub`.
bool Formulas::isWithin(Scope* s, SubroutineSymbol* sub) {
    for (Scope* x = s; x != nullptr; x = x->parent) {
        if (x->kind == Scope::Kind::SUBROUTINE && x->owner == sub) {
            return true;
        }
    }
    return false;
}

// `type-name ( formula )`: a conversion by a type name (7.0).
const BFormula* Formulas::typeNameConversion(const formula::Ref* r, TypeNameSymbol* t, Scope* s) {
    if (!r->inputs.present || r->inputs.size() != 1 || r->outputs.present || r->dereference != nullptr) {
        return invalid(r->span, t->name + " is a " + t->kind() + "; it is used in a formula only as a conversion"
                                " '" + t->name + "(formula)' (7.0)");
    }
    if (t->typeKind == TypeNameSymbol::Kind::BLOCK) {
        return invalid(r->span, "a block cannot be the target of a conversion (7.0)");
    }
    Type target = t->typeKind == TypeNameSymbol::Kind::ITEM ? t->itemType : Type::Table(t->table);
    return explicitConversion(target, t->rounding, r->inputs.front(), r->span, s);
}

// ================================================================== dereference

const BFormula* Formulas::dereference(const formula::Dereference* d, Scope* s) {
    const BFormula* p = pointerOperand(d->pointer, s);
    if (p->is(BFormula::K::Invalid)) {
        return p;
    }
    TypeNameSymbol* t = p->type.target->type();
    switch (t->typeKind) {
        case TypeNameSymbol::Kind::ITEM:
            if (d->subscript.present) {
                return invalid(d->span, "the pointer points to an item of type " + t->name + "; it takes no"
                                                                                             " subscript (6.1)");
            }
            return BFormula::deref(p, {}, t->itemType, d->span);
        case TypeNameSymbol::Kind::BLOCK:
            if (d->subscript.present) {
                return invalid(d->span, "a block takes no subscript (6.1)");
            }
            return BFormula::deref(p, {}, Type::Block(t->block), d->span);
        default: {
            TableShape* shape = t->table;
            if (!shape->dimensioned() && (shape->parallel() || shape->tight())) {
                return invalid(d->span, "a pointer to an undimensioned parallel or tight table type cannot be"
                                        " dereferenced (6.1)");
            }
            if (!d->subscript.present) {
                return BFormula::deref(p, {}, Type::Table(shape), d->span);
            }
            if (!shape->dimensioned()) {
                return invalid(d->span, "the table type " + t->name + " is not dimensioned; it takes no subscript"
                                                                      " (6.1)");
            }
            auto sub = subscript(d->subscript, shape, t->name, d->span, s, false);
            if (!sub) {
                return BFormula::invalid(d->span);
            }
            return BFormula::deref(p, OptList<const BFormula*>(*sub), entryType(shape), d->span);
        }
    }
}

// ================================================================== operators (5.1, 5.2)

const BFormula* Formulas::unary(const formula::Unary* u, Scope* s) {
    const BFormula* x = bind(u->operand, s);
    Type t = x->type;
    if (t.isError()) {
        return x;
    }
    if (u->operator_ == TokenKind::NOT) {
        x = settle(x, s);
        if (!x->type.isBit()) {
            return invalid(u->span, "NOT applies to a bit formula; this operand has type " + x->type.str() + " (5.2)");
        }
        Value v = x->value.isBits() ? Value::Bits(~x->value.i, x->type.size()) : Value();
        return BFormula::unary(TokenKind::NOT, x, x->type, v, u->span);
    }
    const Value& xv = x->value;
    bool minus = u->operator_ == TokenKind::MINUS;
    switch (t.k) {
        case Type::K::RealLiteral:
            return BFormula::literal(Value::Real(minus ? -xv.asNumber() : xv.asNumber()), Type::realLiteral(), u->span);
        case Type::K::Int: {
            Type rt = types.signedOfSize(t.size());
            Value v = !xv ? Value() : Value::Int(minus ? -xv.i : xv.i);
            return checkedInteger(BFormula::unary(u->operator_, x, rt, v, u->span));
        }
        case Type::K::Float: {
            Value v = !xv ? Value() : Value::Real(minus ? -xv.asNumber() : xv.asNumber());
            return BFormula::unary(u->operator_, x, t, v, u->span);
        }
        case Type::K::Fixed: {
            Value v = !xv ? Value() : Value::Real(minus ? -xv.asNumber() : xv.asNumber());
            return checkedFixed(BFormula::unary(u->operator_, x, t, v, u->span), false);
        }
        default:
            return invalid(u->span, "a sign applies to a numeric formula; this operand has type " + t.str() + " (5.1)");
    }
}

const BFormula* Formulas::binary(const formula::Binary* f, Scope* s) {
    TokenKind op = f->operator_;
    bool inConversion = a.inFixedConversion;
    a.inFixedConversion = false;
    const BFormula* l = bind(f->left, s);
    const BFormula* r = bind(f->right, s);
    a.inFixedConversion = inConversion;
    if (l->type.isError() || r->type.isError()) {
        return BFormula::invalid(f->span);
    }
    switch (op) {
        case TokenKind::PLUS: case TokenKind::MINUS: case TokenKind::STAR: case TokenKind::SLASH: case TokenKind::MOD:
        case TokenKind::POWER:
            return arithmetic(op, l, r, f, s, inConversion);
        case TokenKind::EQ: case TokenKind::NE: case TokenKind::LT: case TokenKind::GT: case TokenKind::LE:
        case TokenKind::GE:
            return relational(op, l, r, f, s);
        case TokenKind::AND: case TokenKind::OR: case TokenKind::XOR: case TokenKind::EQV:
            return logical(op, l, r, f, s);
        default:
            return invalid(f->span, std::string("unknown operator ") + kindName(op));
    }
}

// Gives real-literal operands the type of the other operand (8.3.1).
void Formulas::resolveLiterals(const BFormula*& l, const BFormula*& r, Scope* s) {
    bool lr = l->type.k == Type::K::RealLiteral;
    bool rr = r->type.k == Type::K::RealLiteral;
    if (lr && rr) {
        l = settle(l, s);
        r = settle(r, s);
    } else if (lr) {
        l = literalTo(l, r->type, roundingOf(r), Site::CONVERSION);
    } else if (rr) {
        r = literalTo(r, l->type, roundingOf(l), Site::CONVERSION);
    }
}

// The round-or-truncate attribute of a variable or constant, if the formula is one.
char Formulas::roundingOf(const BFormula* b) {
    if (b->is(BFormula::K::ItemRef)) {
        return b->item()->rounding;
    }
    if (b->is(BFormula::K::TableItemRef)) {
        return b->tableItem()->rounding;
    }
    return ' ';
}

const BFormula* Formulas::arithmetic(TokenKind op, const BFormula* l, const BFormula* r, const formula::Binary* f,
        Scope* s, bool inConversion) {
    resolveLiterals(l, r, s);
    if (l->type.isError() || r->type.isError()) {
        return BFormula::invalid(f->span);
    }
    const Type& lt = l->type;
    const Type& rt = r->type;
    std::string sym = op == TokenKind::STAR ? "*" : op == TokenKind::SLASH ? "/" : op == TokenKind::POWER ? "**"
            : op == TokenKind::MOD ? "MOD" : op == TokenKind::PLUS ? "+" : "-";
    // integer operands
    if (lt.isInt() && rt.isInt()) {
        Type t = types.integerResult(lt, rt);
        Value v;
        if (l->value && r->value) {
            try {
                v = ops.integer(op, l->value.i, r->value.i);
            } catch (const Violation& e) {
                a.error(f->span, e.message);
            }
            if (!v) {
                return BFormula::invalid(f->span);
            }
        }
        return checkedInteger(BFormula::binary(op, l, r, t, v, f->span));
    }
    if (op == TokenKind::MOD) {
        return invalid(f->span, "MOD is defined for integer operands only; the operands have types " + lt.str()
                + " and " + rt.str() + " (5.1.1, 5.1.3)");
    }
    // floating operands
    if (lt.isFloat() && rt.isFloat()) {
        if (op == TokenKind::POWER && l->value && l->value.asNumber().signum() < 0) {
            return invalid(f->span, "the base of a floating exponentiation with a floating power must not be"
                                    " negative (5.1.2)");
        }
        Type t = Type::Float(std::max(lt.precision(), rt.precision()));
        Value v = floatValue(op, l, r, t, f->span);
        return checkedFloat(BFormula::binary(op, l, r, t, v, f->span));
    }
    if (lt.isFloat() && rt.isInt() && op == TokenKind::POWER) {
        Value v = floatValue(op, l, r, lt, f->span);
        return checkedFloat(BFormula::binary(op, l, r, lt, v, f->span));
    }
    if (lt.isInt() && rt.isFloat() && op == TokenKind::POWER) {
        return invalid(f->span, "an integer base cannot be raised to a floating power; convert the base to floating"
                                " or the power to integer (5.1.2)");
    }
    // fixed operands
    bool lfx = lt.isFixed();
    bool rfx = rt.isFixed();
    if ((lfx || rfx) && op == TokenKind::POWER) {
        return invalid(f->span, "** is not defined for fixed operands (5.1.3)");
    }
    if (lfx && rfx) {
        if (op == TokenKind::PLUS || op == TokenKind::MINUS) {
            if (lt.scale() != rt.scale()) {
                return invalid(f->span, "the operands of fixed " + sym + " must have identical scales; they"
                        " have types " + lt.str() + " and " + rt.str() + " (5.1.3)");
            }
            Type t = Type::Fixed(lt.scale(), std::max(lt.fraction(), rt.fraction()));
            Value v = fixedValue(op, l, r, t);
            return checkedFixed(BFormula::binary(op, l, r, t, v, f->span), inConversion);
        }
        if (op == TokenKind::STAR) {
            Type t = Type::Fixed(lt.scale() + rt.scale(), lt.fraction() + rt.fraction());
            Value v = fixedValue(op, l, r, t);
            const BFormula* b = BFormula::binary(op, l, r, t, v, f->span);
            if (!inConversion && !validFixed(t)) {
                return invalid(f->span, "the product has type " + t.str() + ", which is no valid fixed type; it must"
                                                                            " be explicitly converted (5.1.3)");
            }
            return inConversion ? b : checkedFixed(b, false);
        }
        return fixedQuotient(l, r, f, inConversion);
    }
    if (lfx && rt.isInt() && (op == TokenKind::STAR || op == TokenKind::SLASH)) {
        Value v = fixedValue(op, l, r, lt);
        return checkedFixed(BFormula::binary(op, l, r, lt, v, f->span), inConversion);
    }
    if (lt.isInt() && rfx) {
        if (op == TokenKind::STAR) {
            Value v = fixedValue(op, l, r, rt);
            return checkedFixed(BFormula::binary(op, l, r, rt, v, f->span), inConversion);
        }
        if (op == TokenKind::SLASH) {
            return fixedQuotient(l, r, f, inConversion);
        }
    }
    if (!lt.isNumeric() || !rt.isNumeric()) {
        const Type& bad = lt.isNumeric() ? rt : lt;
        return invalid(f->span, "the operands of " + sym + " are numeric; this one has type " + bad.str() + " (5.1)");
    }
    return invalid(f->span, lt.className() + " and " + rt.className() + " operands cannot be combined by " + sym
            + "; one must be explicitly converted (5.1, 7.0)");
}

// A fixed quotient with a fixed divisor, legal only as the operand of a fixed conversion (5.1.3).
const BFormula* Formulas::fixedQuotient(const BFormula* l, const BFormula* r, const formula::Binary* f,
        bool inConversion) {
    if (!inConversion) {
        return invalid(f->span, "a quotient with a fixed divisor is exact and must be explicitly converted to a"
                                " fixed type (5.1.3)");
    }
    Value v;
    if (l->value && r->value) {
        if (r->value.asNumber().signum() == 0) {
            return invalid(f->span, "the divisor must be non-zero (5.1.3)");
        }
        v = ops.fixedQuotient(l->value.asNumber(), r->value.asNumber());
    }
    return BFormula::binary(TokenKind::SLASH, l, r, Type::fixedQuotient(), v, f->span);
}

// Whether a fixed type is valid: precision in 1..MAXFIXEDPRECISION, scale in -127..127 (2.1.1.3).
bool Formulas::validFixed(const Type& t) const {
    return t.precision() > 0 && t.precision() <= m.maxFixedPrecision && t.scale() >= -127 && t.scale() <= 127;
}

// Reports an integer compile-time value outside the range of its type (5.1.1).
const BFormula* Formulas::checkedInteger(const BFormula* b) {
    if (b->value.isInt() && b->type.isInt() && !Machine::inRange(b->type, b->value.i)) {
        return invalid(b->span, "the value " + b->value.str() + " is outside the range of " + b->type.str()
                + " (5.1.1)");
    }
    return b;
}

Value Formulas::floatValue(TokenKind op, const BFormula* l, const BFormula* r, const Type& t, const Span& span) {
    if (!l->value || !r->value) {
        return Value();
    }
    try {
        return ops.floating(op, l->value.asNumber(), r->value.asNumber(), r->type.isInt(), t);
    } catch (const Violation& e) {
        a.error(span, e.message);
        return Value();
    }
}

// Reports a floating compile-time value outside the value set of its precision (5.1.2).
const BFormula* Formulas::checkedFloat(const BFormula* b) {
    if (b->value.isReal() && b->type.isFloat() && !m.inFloatRange(b->value.r, b->type.precision())) {
        return invalid(b->span, "the value " + b->value.str() + " is outside the range of " + b->type.str()
                + " (5.1.2)");
    }
    return b;
}

Value Formulas::fixedValue(TokenKind op, const BFormula* l, const BFormula* r, const Type& t) {
    if (!l->value || !r->value) {
        return Value();
    }
    try {
        return ops.fixed(op, l->value.asNumber(), r->value.asNumber(), t);
    } catch (const Violation& e) {
        a.error(r->span, e.message);
        return Value();
    }
}

// Reports a fixed compile-time value outside the range of its implemented precision (5.1.3).
const BFormula* Formulas::checkedFixed(const BFormula* b, bool operandOfConversion) {
    if (!operandOfConversion && b->value.isReal() && b->type.isFixed()) {
        const Type& t = b->type;
        int pp = std::max(m.implFixed(t.scale(), t.fraction()), t.precision());
        int ff = pp - t.scale();
        if (b->value.r > Machine::maxFixed(t.scale(), ff) || b->value.r < Machine::minFixed(t.scale(), ff)) {
            return invalid(b->span, "the value " + b->value.str() + " is outside the range of " + t.str() + " (5.1.3)");
        }
    }
    return b;
}

const BFormula* Formulas::relational(TokenKind op, const BFormula* l, const BFormula* r, const formula::Binary* f,
        Scope* s) {
    // status constants take the type of the other operand if it is determined (7.0 (6))
    bool la = ambiguousStatus(l);
    bool ra = ambiguousStatus(r);
    if (la && ra) {
        const BFormula* ls = trySettleStatus(l, s);
        const BFormula* rs = trySettleStatus(r, s);
        if (ls == nullptr && rs == nullptr) {
            return invalid(f->span, "when both operands are status constants, at least one must belong to a single"
                                    " status type (5.2.1)");
        }
        if (ls != nullptr) {
            l = ls;
            r = coerce(r, l->type, ' ', Site::RELATION, s);
        } else {
            r = rs;
            l = coerce(l, r->type, ' ', Site::RELATION, s);
        }
    } else if (la) {
        l = r->type.isStatus() ? coerce(l, r->type, ' ', Site::RELATION, s) : settle(l, s);
    } else if (ra) {
        r = l->type.isStatus() ? coerce(r, l->type, ' ', Site::RELATION, s) : settle(r, s);
    }
    resolveLiterals(l, r, s);
    if (l->type.isError() || r->type.isError()) {
        return BFormula::invalid(f->span);
    }
    const Type& lt = l->type;
    const Type& rt = r->type;
    bool ok;
    std::string problem;
    switch (lt.k) {
        case Type::K::Int:
            ok = rt.isInt();
            break;
        case Type::K::Float:
            ok = rt.isFloat();
            break;
        case Type::K::Fixed:
            ok = rt.isFixed();
            if (ok) {
                Type common = Type::Fixed(std::max(lt.scale(), rt.scale()), std::max(lt.fraction(), rt.fraction()));
                if (!validFixed(common)) {
                    return invalid(f->span, "no fixed type exists to which both " + lt.str() + " and " + rt.str()
                            + " are implicitly convertible (5.2.1)");
                }
            }
            break;
        case Type::K::Char:
            ok = rt.isChar();
            break;
        case Type::K::Bit:
            ok = rt.isBit();
            if (ok && op != TokenKind::EQ && op != TokenKind::NE) {
                return invalid(f->span, "bit strings are compared only with = and <> (5.2.1)");
            }
            break;
        case Type::K::Status:
            ok = rt.isStatus();
            if (ok && !types.equivalent(lt, rt)) {
                return invalid(f->span, "the status operands have different types " + lt.str() + " and " + rt.str()
                        + " (5.2.1)");
            }
            break;
        case Type::K::Pointer:
            ok = rt.isPointer() || rt.k == Type::K::NullPointer;
            if (rt.isPointer() && !lt.untyped() && !rt.untyped() && !types.equivalent(lt, rt)) {
                return invalid(f->span, "the pointer operands have different types " + lt.str() + " and " + rt.str()
                        + "; one must be untyped (5.2.1)");
            }
            break;
        case Type::K::NullPointer:
            ok = rt.isPointer() || rt.k == Type::K::NullPointer;
            break;
        default:
            ok = false;
            problem = "a " + lt.className() + " formula cannot be an operand of a relational expression (5.2.1)";
    }
    if (!ok) {
        return invalid(f->span, !problem.empty() ? problem : "the operands of the relational expression have types "
                + lt.str() + " and " + rt.str() + "; they must be of the same type class (5.2.1, 7.0)");
    }
    Value v;
    if (l->value && r->value) {
        std::optional<int> c = compare(l->value, r->value);
        if (c) {
            v = Value::Bits(BigInt(ValueOps::relation(op, *c) ? 1 : 0), 1);
        }
    }
    return BFormula::binary(op, l, r, Type::boolean(), v, f->span);
}

const BFormula* Formulas::trySettleStatus(const BFormula* b, Scope* s) {
    std::vector<Type> c = s->statusTypesWith(b->type.constant);
    return c.size() == 1 ? coerce(b, c.front(), ' ', Site::RELATION, s) : nullptr;
}

std::optional<int> Formulas::compare(const Value& x, const Value& y) { return ValueOps::compare(x, y); }

const BFormula* Formulas::logical(TokenKind op, const BFormula* l0, const BFormula* r0, const formula::Binary* f,
        Scope* s) {
    const BFormula* l = settle(l0, s);
    const BFormula* r = settle(r0, s);
    if (!l->type.isBit() || !r->type.isBit()) {
        if (l->type.isError() || r->type.isError()) {
            return BFormula::invalid(f->span);
        }
        const Type& bad = l->type.isBit() ? r->type : l->type;
        return invalid(f->span, std::string("the operands of ") + kindName(op) + " are bit formulas; this one has type "
                + bad.str() + " (5.2)");
    }
    Type t = Type::Bit(std::max(l->type.size(), r->type.size()));
    Value v;
    if (l->value.isBits() && r->value.isBits()) {
        v = ValueOps::logical(op, l->value, r->value, t.size());
    }
    return BFormula::binary(op, l, r, t, v, f->span);
}

// ================================================================== conversions (7.0)

const BFormula* Formulas::conversion(const formula::Conversion* c, Scope* s) {
    if (c->letter == 'R') {
        return rep(c, s);
    }
    Type target;
    char rounding = ' ';
    if (c->type == nullptr) {
        switch (c->letter) {
            case 'S': target = Type::Int(true, m.intPrecision); break;
            case 'U': target = Type::Int(false, m.intPrecision); break;
            case 'F': target = Type::Float(m.floatPrecision); break;
            case 'B': target = Type::Bit(1); break;
            case 'C': target = Type::Char(1); break;
            default: target = Type::Pointer(nullptr);
        }
    } else {
        if (c->type->is<typedesc::StatusType>()) {
            return invalid(c->type->span, "a status conversion names a status type: (* status-type-name *) (7.0)");
        }
        std::optional<Declarations::TypeInfo> info = a.declarations.conversionType(c->type, s);
        if (!info) {
            return BFormula::invalid(c->span);
        }
        target = info->type;
        rounding = info->rounding;
    }
    return explicitConversion(target, rounding, c->argument, c->span, s);
}

// An explicit conversion of a formula to `target` (7.0).
const BFormula* Formulas::explicitConversion(const Type& target, char rounding, const Formula* argument,
        const Span& span, Scope* s) {
    bool fixedTarget = target.isFixed();
    bool saved = a.inFixedConversion;
    a.inFixedConversion = fixedTarget;
    const Formula* arg = argument;
    while (fixedTarget && arg->is<formula::Parenthesized>()) {
        arg = arg->as<formula::Parenthesized>()->inner;
    }
    const BFormula* x = bind(arg, s);
    a.inFixedConversion = saved;
    if (x->type.isError() || target.isError()) {
        return BFormula::invalid(span);
    }
    Type from = x->type;
    // a real literal is converted to an integer, fixed or floating type (8.3.1)
    if (from.k == Type::K::RealLiteral) {
        if (target.isInt()) {
            BigInt v = Machine::roundInteger(x->value.asNumber(), rounding);
            if (!Machine::inRange(target, v)) {
                return invalid(span, "the converted value " + v.str() + " is outside the range of " + target.str()
                        + " (7.0)");
            }
            return BFormula::convert(target, rounding, x, target, Value::Int(v), span);
        }
        if (target.isFloat() || target.isFixed()) {
            const BFormula* lit = literalTo(x, target, rounding, Site::CONVERSION);
            if (lit->is(BFormula::K::Invalid)) {
                return lit;
            }
            return BFormula::convert(target, rounding, x, target, lit->value, span);
        }
        x = settle(x, s);
        from = x->type;
    }
    if (from.k == Type::K::StatusConstant) {
        if (target.isStatus()) {
            if (!target.list->contains(from.constant)) {
                return invalid(span, "V(" + from.constant + ") is not a status constant of " + target.str() + " (7.0)");
            }
            Value v = Value::Status(from.constant, target.list->rep(from.constant));
            return BFormula::convert(target, rounding, x, target, v, span);
        }
        x = settle(x, s);
        from = x->type;
        if (from.isError()) {
            return BFormula::invalid(span);
        }
    }
    if (from.k == Type::K::FixedQuotient) {
        if (!fixedTarget) {
            return settle(x, s);
        }
        Value v;
        if (x->value) {
            v = Value::Real(Machine::roundFixed(x->value.asNumber(), fixedFraction(target), rounding));
            if (!ValueOps::inFixedRange(target, v.asNumber())) {
                return invalid(span, "the converted value " + v.str() + " is outside the range of " + target.str()
                        + " (7.0)");
            }
        }
        return BFormula::convert(target, rounding, x, target, v, span);
    }
    std::optional<std::string> problem = explicitProblem(from, target);
    if (problem) {
        return invalid(span, *problem);
    }
    Value v;
    if (x->value) {
        v = convertValue(x->value, from, target, rounding, span, false);
        if (!v && !target.isPointer() && !target.isTable()) {
            return BFormula::invalid(span);
        }
    }
    return BFormula::convert(target, rounding, x, target, v, span);
}

// Why an explicit conversion is illegal (7.0), if it is.
std::optional<std::string> Formulas::explicitProblem(const Type& from, const Type& to) {
    std::string cls = from.className();
    long long bits = from.isBit() ? from.size() : -1;
    auto sizeProblem = [&]() -> std::optional<std::string> {
        return "a bit string of " + std::to_string(bits) + " bits converts to " + to.str()
                + " only if its size equals BITSIZE of the type (" + std::to_string(types.bitSize(to)) + ") (7.0)";
    };
    auto bitsFit = [&]() -> std::optional<std::string> {
        if (bits == types.bitSize(to)) {
            return std::nullopt;
        }
        return sizeProblem();
    };
    bool numeric = from.isInt() || from.isFixed() || from.isFloat();
    bool pointer = from.isPointer() || from.k == Type::K::NullPointer;
    switch (to.k) {
        case Type::K::Bit:
            if (from.isBlock()) {
                return "a block cannot be converted to a bit string (7.0)";
            }
            return std::nullopt;
        case Type::K::Int:
            if (from.isBit()) {
                if (bits <= types.bitSize(to)) {
                    return std::nullopt;
                }
                return "a bit string of " + std::to_string(bits) + " bits is longer than BITSIZE of " + to.str() + " ("
                        + std::to_string(types.bitSize(to)) + "), so it cannot be converted (7.0)";
            }
            if (numeric || pointer) {
                return std::nullopt;
            }
            return "a " + cls + " value cannot be converted to an integer type (7.0)";
        case Type::K::Float:
            if (from.isBit()) {
                return bitsFit();
            }
            if (numeric) {
                return std::nullopt;
            }
            return "a " + cls + " value cannot be converted to a floating type (7.0)";
        case Type::K::Fixed:
            if (from.isBit()) {
                return bitsFit();
            }
            if (numeric) {
                return std::nullopt;
            }
            return "a " + cls + " value cannot be converted to a fixed type (7.0)";
        case Type::K::Char:
            if (from.isBit()) {
                return bitsFit();
            }
            if (from.isChar()) {
                return std::nullopt;
            }
            return "a " + cls + " value cannot be converted to a character type (7.0)";
        case Type::K::Status:
            if (from.isBit()) {
                return bitsFit();
            }
            if (from.isStatus()) {
                if (from.list->equivalent(*to.list)) {
                    return std::nullopt;
                }
                return "a status value cannot be converted to a different status"
                       " type without first converting it to a bit string (7.0)";
            }
            return "a " + cls + " value cannot be converted to a status type (7.0)";
        case Type::K::Pointer:
            if (from.isBit()) {
                return bitsFit();
            }
            if (from.isInt() || pointer) {
                return std::nullopt;
            }
            return "a " + cls + " value cannot be converted to a pointer type (7.0)";
        case Type::K::Table:
            if (from.isBit()) {
                long long tb = types.tableBits(to.table);
                if (tb < 0 || bits == tb) {
                    return std::nullopt;
                }
                return sizeProblem();
            }
            if (from.isTable()) {
                if (types.equivalent(from, to)) {
                    return std::nullopt;
                }
                return "a table cannot be converted to a different table type"
                       " without first converting it to a bit string (7.0)";
            }
            return "a " + cls + " value cannot be converted to a table type (7.0)";
        default:
            return "invalid conversion (7.0)";
    }
}

// The value of a compile-time value converted to another type (7.0); unknown if the value is not
// known (or an error was reported).
Value Formulas::convertValue(const Value& v, const Type& from, const Type& to, char rounding, const Span& span,
        bool implicit) {
    try {
        return ops.convert(v, from, to, rounding, implicit);
    } catch (const Violation& e) {
        a.error(span, e.message);
        return Value();
    }
}

// `REP ( named-variable )` (7.0).
const BFormula* Formulas::rep(const formula::Conversion* c, Scope* s) {
    const BFormula* x = bind(c->argument, s);
    if (x->type.isError()) {
        return x;
    }
    using K = BFormula::K;
    if (!(x->is(K::ItemRef) || x->is(K::TableRef) || x->is(K::TableItemRef) || x->is(K::BlockRef) || x->is(K::Deref))) {
        return invalid(c->span, "REP applies to a named variable (7.0)");
    }
    if (x->is(K::TableRef) && x->table()->shape->starDimensions()) {
        return invalid(c->span, "REP cannot be applied to a table with * dimensions (7.0)");
    }
    if ((x->is(K::TableRef) && x->subscript.present && x->table()->shape->parallel())
            || (x->is(K::Deref) && x->subscript.present && x->pointer->type.target->type()->table->parallel())) {
        return invalid(c->span, "REP cannot be applied to an entry of a parallel table (7.0)");
    }
    long long bits = a.layout.occupiedBits(x);
    if (bits > m.maxBits) {
        return invalid(c->span, "REP cannot be applied to an object of more than MAXBITS bits (7.0)");
    }
    return BFormula::rep(x, Type::Bit(static_cast<int>(std::max(bits, 1LL))), c->span);
}

// ================================================================== intrinsic functions (6.3)

const BFormula* Formulas::intrinsic(const formula::Intrinsic* f, Scope* s) {
    TokenKind fn = f->function;
    size_t arity;
    switch (fn) {
        case TokenKind::NEXT: case TokenKind::SHIFTL: case TokenKind::SHIFTR: case TokenKind::LBOUND:
        case TokenKind::UBOUND:
            arity = 2;
            break;
        case TokenKind::BIT: case TokenKind::BYTE:
            arity = 3;
            break;
        default:
            arity = 1;
    }
    if (f->arguments.size() != arity) {
        return BFormula::invalid(f->span);  // reported by the parser
    }
    switch (fn) {
        case TokenKind::LOC: return loc(f, s);
        case TokenKind::NEXT: return next(f, s);
        case TokenKind::BIT: return substring(f, s, true);
        case TokenKind::BYTE: return substring(f, s, false);
        case TokenKind::SHIFTL: case TokenKind::SHIFTR: return shift(f, s);
        case TokenKind::ABS: return abs(f, s);
        case TokenKind::SGN: return sgn(f, s);
        case TokenKind::BITSIZE: case TokenKind::BYTESIZE: case TokenKind::WORDSIZE: return size(f, s);
        case TokenKind::LBOUND: case TokenKind::UBOUND: return bounds(f, s);
        case TokenKind::NWDSEN: return nwdsen(f, s);
        case TokenKind::FIRST: case TokenKind::LAST: return statusInverse(f, s);
        case TokenKind::NENT: return nent(f, s);
        default: return invalid(f->span, std::string("unknown function ") + kindName(fn));
    }
}

namespace {
// The type of LOC of an entry of a table (6.3.1): typed if the declaration of the data table or
// of its table type includes a dimension-list followed by a type-name.
TypeNameSymbol* entryPointerType(TableSymbol* table) {
    TableShape* type = table->shape->describedBy;
    if (type == nullptr) {
        return nullptr;
    }
    if (table->node != nullptr && !table->node->dimensions.empty()) {
        return table->typeName;
    }
    // the dimensions come from the table type: TYPE tt TABLE (dims) type-name
    if (type->describedBy != nullptr && !type->dims.empty() && type->like == nullptr) {
        return type->describedBy->typeSymbol;
    }
    return nullptr;
}
}  // namespace

const BFormula* Formulas::loc(const formula::Intrinsic* f, Scope* s) {
    const Formula* arg = f->arguments.front();
    auto* r = arg->as<formula::Ref>();
    if (r != nullptr && !r->inputs.present && r->dereference == nullptr) {
        Symbol* sym = s->lookup(r->name->key());
        if (sym != nullptr && (sym->is<LabelSymbol>() || sym->is<SubroutineSymbol>())) {
            if (auto* sub = sym->as<SubroutineSymbol>()) {
                a.ensureSignature(sub);
            }
            const BFormula* x = BFormula::nameArg(sym, Type::error(), r->span);
            return BFormula::intrinsic(TokenKind::LOC, {x}, Type::Pointer(nullptr), Value(), f->span);
        }
    }
    const BFormula* x = bind(arg, s);
    if (x->type.isError()) {
        return BFormula::invalid(f->span);
    }
    using K = BFormula::K;
    TypeNameSymbol* t = nullptr;
    switch (x->k) {
        case K::ItemRef:
            t = x->item()->typeName;
            break;
        case K::TableItemRef:
            t = x->tableItem()->typeName;
            break;
        case K::TableRef: {
            TableSymbol* table = x->table();
            if (!x->subscript.present) {
                t = table->node != nullptr && table->node->dimensions.empty() && table->shape->describedBy != nullptr
                        ? table->typeName : nullptr;
            } else {
                t = entryPointerType(table);
            }
            break;
        }
        case K::Deref: {
            TypeNameSymbol* pt = x->pointer->type.target->type();
            if (!x->subscript.present) {
                t = pt;
            } else {
                t = pt->table != nullptr && pt->table->describedBy != nullptr ? pt->table->describedBy->typeSymbol
                                                                              : nullptr;
            }
            break;
        }
        case K::BlockRef:
            break;
        default:
            a.error(arg->span, "the argument of LOC is a named variable, statement name, subroutine name or block"
                               " reference (6.3.1)");
            return BFormula::invalid(f->span);
    }
    Type ptr = Type::Pointer(t == nullptr ? nullptr : new PointerTarget(t));
    return BFormula::intrinsic(TokenKind::LOC, {x}, ptr, Value(), f->span);
}

const BFormula* Formulas::next(const formula::Intrinsic* f, Scope* s) {
    const BFormula* x = bind(f->arguments[0], s);
    if (ambiguousStatus(x)) {
        std::vector<Type> c = s->statusTypesWith(x->type.constant);
        if (c.size() != 1) {
            return invalid(x->span, "the argument of NEXT cannot be a status constant that belongs to more than one"
                                    " status type (6.3.2)");
        }
        x = coerce(x, c.front(), ' ', Site::CONVERSION, s);
    }
    const BFormula* n = bindSettled(f->arguments[1], s);
    if (x->type.isError() || n->type.isError()) {
        return BFormula::invalid(f->span);
    }
    if (!n->type.isInt()) {
        return invalid(n->span, "the increment of NEXT is an integer formula (6.3.2)");
    }
    if (x->type.k == Type::K::NullPointer) {
        return invalid(x->span, "the argument of NEXT cannot be NULL (6.3.2)");
    }
    if (x->type.isPointer()) {
        return BFormula::intrinsic(TokenKind::NEXT, {x, n}, x->type, Value(), f->span);
    }
    if (x->type.isStatus()) {
        const StatusList& list = *x->type.list;
        if (!list.defaultRepresentation) {
            return invalid(x->span, "NEXT applies only to status types with default representation (6.3.2)");
        }
        Value v;
        if (x->value.isStatus() && n->value) {
            long long idx = list.indexOf(x->value.s) + n->value.i.toLong();
            if (idx < 0 || idx >= static_cast<long long>(list.constants.size())) {
                return invalid(f->span, "NEXT returns a value outside the status list (6.3.2)");
            }
            const std::string& c = list.constants[static_cast<size_t>(idx)];
            v = Value::Status(c, list.rep(c));
        }
        return BFormula::intrinsic(TokenKind::NEXT, {x, n}, x->type, v, f->span);
    }
    return invalid(x->span, "the argument of NEXT is a pointer or status formula (6.3.2)");
}

// BIT and BYTE (6.3.3, 6.3.4), as functions; substringVariable binds them as variables.
const BFormula* Formulas::substring(const formula::Intrinsic* f, Scope* s, bool bit) {
    const BFormula* x = bindSettled(f->arguments[0], s);
    return substringTail(f, x, s, bit, false);
}

// BIT or BYTE as the target of an assignment (6.1).
const BFormula* Formulas::substringVariable(const formula::Intrinsic* f, Scope* s) {
    bool bit = f->function == TokenKind::BIT;
    const BFormula* x = a.statements.target(f->arguments.front(), s);
    return substringTail(f, x, s, bit, true);
}

const BFormula* Formulas::substringTail(const formula::Intrinsic* f, const BFormula* x, Scope* s, bool bit,
        bool variable) {
    const BFormula* first = bindSettled(f->arguments[1], s);
    const BFormula* count = bindSettled(f->arguments[2], s);
    if (x->type.isError() || first->type.isError() || count->type.isError()) {
        return BFormula::invalid(f->span);
    }
    std::string section = variable ? "6.1" : bit ? "6.3.3" : "6.3.4";
    if (bit && !x->type.isBit()) {
        return invalid(x->span, "the first argument of BIT is a bit formula (" + section + ")");
    }
    if (!bit && !x->type.isChar()) {
        return invalid(x->span, "the first argument of BYTE is a character formula (" + section + ")");
    }
    int size = x->type.size();
    if (!first->type.isInt() || !count->type.isInt()) {
        return invalid(f->span, std::string("the position and length of ") + (bit ? "BIT" : "BYTE")
                + " are integer formulas (" + section + ")");
    }
    bool haveFirst = first->value.known();
    bool haveCount = count->value.known();
    const BigInt& fv = first->value.i;
    const BigInt& nv = count->value.i;
    if (haveCount && nv.signum() <= 0) {
        return invalid(count->span, "the length of the substring must be greater than zero (" + section + ")");
    }
    if ((haveFirst && (fv.signum() < 0 || fv >= BigInt(size))) || (haveFirst && haveCount && fv + nv > BigInt(size))) {
        return invalid(f->span, "the substring lies beyond the bounds of the " + std::to_string(size) + "-"
                + (bit ? "bit" : "byte") + " string (" + section + ")");
    }
    Value v;
    if (!variable && x->value && haveFirst && haveCount) {
        int fi = fv.toInt();
        int ni = nv.toInt();
        if (x->value.isBits()) {
            BigInt sub = x->value.i.shiftRight(size - fi - ni) & (BigInt(1).shiftLeft(ni) - BigInt(1));
            v = Value::Bits(sub, size);
        } else if (x->value.isChars()) {
            v = Value::Chars(x->value.s.substr(static_cast<size_t>(fi), static_cast<size_t>(ni))
                    + std::string(static_cast<size_t>(size - ni), ' '));
        }
    }
    return BFormula::intrinsic(bit ? TokenKind::BIT : TokenKind::BYTE, {x, first, count}, x->type, v, f->span);
}

const BFormula* Formulas::shift(const formula::Intrinsic* f, Scope* s) {
    const BFormula* x = bindSettled(f->arguments[0], s);
    const BFormula* n = bindSettled(f->arguments[1], s);
    if (x->type.isError() || n->type.isError()) {
        return BFormula::invalid(f->span);
    }
    if (!x->type.isBit()) {
        return invalid(x->span, std::string("the first argument of ") + kindName(f->function)
                + " is a bit formula (6.3.5)");
    }
    if (!n->type.isInt()) {
        return invalid(n->span, "the shift count is an integer formula (6.3.5)");
    }
    if (n->value && (n->value.i.signum() < 0 || n->value.i > BigInt(m.maxBits))) {
        return invalid(n->span, "the shift count must be non-negative and at most MAXBITS (6.3.5)");
    }
    Value v;
    if (x->value.isBits() && n->value) {
        int k = n->value.i.toInt();
        BigInt r = f->function == TokenKind::SHIFTL ? x->value.i.shiftLeft(k) : x->value.i.shiftRight(k);
        v = Value::Bits(r, x->type.size());
    }
    return BFormula::intrinsic(f->function, {x, n}, x->type, v, f->span);
}

const BFormula* Formulas::abs(const formula::Intrinsic* f, Scope* s) {
    const BFormula* x = bind(f->arguments.front(), s);
    if (x->type.isError()) {
        return x;
    }
    if (!x->type.isNumeric()) {
        return invalid(x->span, "the argument of ABS is a numeric formula (6.3.6)");
    }
    if (x->type.k == Type::K::RealLiteral) {
        return BFormula::literal(Value::Real(x->value.asNumber().abs()), Type::realLiteral(), f->span);
    }
    // the result is that of -x or +x (6.3.6)
    Type t = x->type.isInt() ? types.signedOfSize(x->type.size()) : x->type;
    Value v;
    if (x->value.isInt()) {
        v = Value::Int(x->value.i.abs());
    } else if (x->value.isReal()) {
        v = Value::Real(x->value.r.abs());
    }
    const BFormula* b = BFormula::intrinsic(TokenKind::ABS, {x}, t, v, f->span);
    return t.isInt() ? checkedInteger(b) : checkedFixed(b, false);
}

const BFormula* Formulas::sgn(const formula::Intrinsic* f, Scope* s) {
    const BFormula* x = bindSettled(f->arguments.front(), s);
    if (x->type.isError()) {
        return x;
    }
    if (!x->type.isNumeric()) {
        return invalid(x->span, "the argument of SGN is a numeric formula (6.3.7)");
    }
    Value v = !x->value ? Value() : Value::Int(BigInt(x->value.asNumber().signum()));
    return BFormula::intrinsic(TokenKind::SGN, {x}, Type::Int(true, 1), v, f->span);
}

// A name used as the argument of a size, bounds, NWDSEN, NENT or status inverse function.
Symbol* Formulas::nameArgument(const Formula* f, Scope* s) {
    auto* r = f->as<formula::Ref>();
    if (r != nullptr && !r->inputs.present && r->dereference == nullptr) {
        return s->lookup(r->name->key());
    }
    return nullptr;
}

const BFormula* Formulas::size(const formula::Intrinsic* f, Scope* s) {
    const Formula* arg = f->arguments.front();
    Symbol* sym = nameArgument(arg, s);
    long long bits;
    bool known = true;
    const BFormula* x;
    if (auto* t = symAs<TypeNameSymbol>(sym)) {
        Type tt = t->typeKind == TypeNameSymbol::Kind::ITEM ? t->itemType
                : t->typeKind == TypeNameSymbol::Kind::TABLE ? Type::Table(t->table) : Type::Block(t->block);
        bits = types.bitSize(tt);
        x = BFormula::nameArg(t, tt, arg->span);
    } else if (auto* b = symAs<BlockSymbol>(sym)) {
        bits = types.bitSize(Type::Block(b->shape));
        known = false;  // the arguments of a compile-time size function are not blocks (5.0)
        x = BFormula::blockRef(b, nullptr, Type::Block(b->shape), arg->span);
    } else {
        x = bindSettled(arg, s);
        if (x->type.isError()) {
            return x;
        }
        bits = types.bitSize(x->type);
        if (x->is(BFormula::K::TableRef) && x->table()->shape->starDimensions()) {
            known = false;
        }
    }
    Type t = Type::Int(true, m.maxIntSize);
    if (bits < 0) {
        return BFormula::intrinsic(f->function, {x}, t, Value(), f->span);
    }
    long long words = types.words(bits);
    long long maxInt = Machine::maxInt(m.maxIntSize).toLong();
    if (f->function == TokenKind::BITSIZE && words > maxInt / m.bitsInWord) {
        return invalid(f->span, "BITSIZE is applied to an object of more than MAXINT(MAXINTSIZE)/BITSINWORD words"
                                " (6.3.8)");
    }
    if (f->function == TokenKind::BYTESIZE && words > maxInt / m.bytesInWord) {
        return invalid(f->span, "BYTESIZE is applied to an object of more than MAXINT(MAXINTSIZE)/BYTESINWORD words"
                                " (6.3.8)");
    }
    long long value = f->function == TokenKind::BITSIZE ? bits
            : f->function == TokenKind::BYTESIZE ? (bits + m.bitsInByte - 1) / m.bitsInByte : words;
    return BFormula::intrinsic(f->function, {x}, t, known ? Value::Int(BigInt(value)) : Value(), f->span);
}

// The table shape a bounds, NWDSEN or NENT argument designates: a table name or table type name.
TableShape* Formulas::tableArgument(const Formula* arg, Scope* s, const std::string& fn, const std::string& section) {
    Symbol* sym = nameArgument(arg, s);
    if (auto* t = symAs<TableSymbol>(sym)) {
        return t->shape;
    }
    auto* tn = symAs<TypeNameSymbol>(sym);
    if (tn != nullptr && tn->typeKind == TypeNameSymbol::Kind::TABLE) {
        return tn->table;
    }
    auto* r = arg->as<formula::Ref>();
    if (sym == nullptr && r != nullptr && !r->inputs.present) {
        a.error(arg->span, r->name->text + " is not declared (2.0)");
        return nullptr;
    }
    a.error(arg->span, "the argument of " + fn + " is a table name or table type name (" + section + ")");
    return nullptr;
}

const BFormula* Formulas::bounds(const formula::Intrinsic* f, Scope* s) {
    TableShape* shape = tableArgument(f->arguments[0], s, kindName(f->function), "6.3.9");
    std::optional<int> n = compileTimeInt(f->arguments[1], s, "the dimension-number");
    if (shape == nullptr || !n) {
        return BFormula::invalid(f->span);
    }
    if (*n < 0 || *n >= static_cast<int>(shape->dims.size())) {
        return invalid(f->arguments[1]->span, "the dimension-number must be at least 0 and less than the number"
                " of dimensions (" + std::to_string(shape->dims.size()) + ") of the table (6.3.9)");
    }
    const Dim& d = shape->dims[static_cast<size_t>(*n)];
    Value v;
    if (d.star) {
        v = f->function == TokenKind::LBOUND ? Value::Int(BigInt(0)) : Value();
    } else {
        v = f->function == TokenKind::LBOUND ? d.lower : d.upper;
    }
    const BFormula* dim = BFormula::literal(Value::Int(BigInt(*n)), m.literalType(BigInt(*n)), f->arguments[1]->span);
    const BFormula* table = !v ? starTable(f->arguments[0], s) : nullptr;
    std::vector<const BFormula*> args;
    if (table != nullptr) {
        args.push_back(table);
    }
    args.push_back(dim);
    return BFormula::intrinsic(f->function, args, d.type, v, f->span);
}

const BFormula* Formulas::nwdsen(const formula::Intrinsic* f, Scope* s) {
    TableShape* shape = tableArgument(f->arguments.front(), s, "NWDSEN", "6.3.10");
    if (shape == nullptr) {
        return BFormula::invalid(f->span);
    }
    Value v;
    if (shape->laidOut || shape->entryShape()->laidOut) {
        v = Value::Int(BigInt(shape->wordsPerEntry > 0 ? shape->wordsPerEntry : shape->entryShape()->wordsPerEntry));
    }
    return BFormula::intrinsic(TokenKind::NWDSEN, {}, Type::Int(true, m.intPrecision), v, f->span);
}

const BFormula* Formulas::nent(const formula::Intrinsic* f, Scope* s) {
    TableShape* shape = tableArgument(f->arguments.front(), s, "NENT", "6.3.12");
    if (shape == nullptr) {
        return BFormula::invalid(f->span);
    }
    long long n = shape->entries();
    Type t = types.signedOfSize(Machine::minSize(BigInt(n < 0 ? m.maxTableSize : n)));
    const BFormula* table = n < 0 ? starTable(f->arguments.front(), s) : nullptr;
    std::vector<const BFormula*> args;
    if (table != nullptr) {
        args.push_back(table);
    }
    return BFormula::intrinsic(TokenKind::NENT, args, t, n < 0 ? Value() : Value::Int(BigInt(n)), f->span);
}

// The reference to a formal table with * dimensions, for a bounds or NENT function whose value is
// known only at run time from the actual table (6.3.9, 6.3.12); null for any other argument.
const BFormula* Formulas::starTable(const Formula* arg, Scope* s) {
    if (symAs<TableSymbol>(nameArgument(arg, s)) != nullptr) {
        const BFormula* x = bindSettled(arg, s);
        return x->is(BFormula::K::TableRef) ? x : nullptr;
    }
    return nullptr;
}

const BFormula* Formulas::statusInverse(const formula::Intrinsic* f, Scope* s) {
    const Formula* arg = f->arguments.front();
    auto* t = symAs<TypeNameSymbol>(nameArgument(arg, s));
    std::string message = std::string("the argument of ") + kindName(f->function)
            + " is a status formula or status type name (6.3.11)";
    Type st;
    if (t != nullptr && t->typeKind == TypeNameSymbol::Kind::ITEM) {
        if (!t->itemType.isStatus()) {
            return invalid(arg->span, message);
        }
        st = t->itemType;
    } else {
        const BFormula* x = bindSettled(arg, s);
        if (x->type.isError()) {
            return x;
        }
        if (!x->type.isStatus()) {
            return invalid(arg->span, message);
        }
        st = x->type;
    }
    const std::string& c = f->function == TokenKind::FIRST ? st.list->first() : st.list->last();
    return BFormula::intrinsic(f->function, {}, st, Value::Status(c, st.list->rep(c)), f->span);
}

// ================================================================== machine parameters (1.4)

// The implementation parameters (1.4). They are system-defined names that the programmer may
// redeclare (1.3.2); a name is a machine parameter only if no declaration of it is visible.

namespace {
const char* const SCALARS[] = {"BITSINBYTE", "BITSINWORD", "LOCSINWORD", "BYTESINWORD", "BITSINPOINTER",
        "INTPRECISION", "FLOATPRECISION", "FIXEDPRECISION", "FLOATRADIX", "MAXFLOATPRECISION", "MAXFIXEDPRECISION",
        "MAXINTSIZE", "MAXBYTES", "MAXBITS", "MAXTABLESIZE", "MAXSTOP", "MINSTOP", "MAXSIGDIGITS"};

// Parameters with arguments, and the number of arguments.
const std::pair<const char*, size_t> FUNCTIONS[] = {{"BYTEPOS", 1}, {"IMPLFLOATPRECISION", 1},
        {"IMPLFIXEDPRECISION", 2}, {"IMPLINTSIZE", 1}, {"MAXINT", 1}, {"MININT", 1}, {"MINSIZE", 1},
        {"MINFRACTION", 1}, {"MINSCALE", 1}, {"MINRELPRECISION", 1}, {"MAXFLOAT", 1}, {"MINFLOAT", 1},
        {"FLOATRELPRECISION", 1}, {"FLOATUNDERFLOW", 1}, {"MAXFIXED", 2}, {"MINFIXED", 2}};

bool isScalar(const std::string& key) {
    return std::any_of(std::begin(SCALARS), std::end(SCALARS), [&key](const char* n) { return key == n; });
}

size_t functionArity(const std::string& key) {
    for (auto& [name, arity] : FUNCTIONS) {
        if (key == name) {
            return arity;
        }
    }
    return 0;
}
}  // namespace

bool Formulas::isMachineParameter(const std::string& key) { return isScalar(key) || functionArity(key) > 0; }

const BFormula* Formulas::machineParameter(const formula::Ref* r, Scope* s) {
    std::string name = r->name->key();
    // an integer machine parameter: the type of an integer literal with that value (1.4)
    auto integer = [&](std::vector<const BFormula*> args, const BigInt& v) {
        return BFormula::machineParameter(name, std::move(args), m.literalType(v), Value::Int(v), r->span);
    };
    if (r->dereference != nullptr || r->outputs.present) {
        return invalid(r->span, name + " is an implementation parameter (1.4)");
    }
    if (isScalar(name)) {
        if (r->inputs.present) {
            return invalid(r->span, name + " is an implementation parameter without arguments (1.4)");
        }
        long long v = name == "BITSINBYTE" ? m.bitsInByte
                : name == "BITSINWORD" ? m.bitsInWord
                : name == "LOCSINWORD" ? m.locsInWord
                : name == "BYTESINWORD" ? m.bytesInWord
                : name == "BITSINPOINTER" ? m.bitsInPointer
                : name == "INTPRECISION" ? m.intPrecision
                : name == "FLOATPRECISION" ? m.floatPrecision
                : name == "FIXEDPRECISION" ? m.fixedPrecision
                : name == "FLOATRADIX" ? m.floatRadix
                : name == "MAXFLOATPRECISION" ? m.maxFloatPrecision
                : name == "MAXFIXEDPRECISION" ? m.maxFixedPrecision
                : name == "MAXINTSIZE" ? m.maxIntSize
                : name == "MAXBYTES" ? m.maxBytes
                : name == "MAXBITS" ? m.maxBits
                : name == "MAXTABLESIZE" ? m.maxTableSize
                : name == "MAXSTOP" ? m.maxStop
                : name == "MINSTOP" ? m.minStop
                : m.maxSigDigits;
        return integer({}, BigInt(v));
    }
    size_t arity = functionArity(name);
    if (!r->inputs.present || r->inputs.size() != arity) {
        return invalid(r->span, name + " takes " + std::to_string(arity) + " argument" + (arity == 1 ? "" : "s")
                + " (1.4)");
    }
    if (name == "MINFRACTION" || name == "MINSCALE" || name == "MINRELPRECISION") {
        const BFormula* x = bindSettled(r->inputs.front(), s);
        if (x->type.isError()) {
            return BFormula::invalid(r->span);
        }
        if (!x->type.isFloat() || !x->value) {
            return invalid(r->span, "the argument of " + name + " is a compile-time floating formula (1.4)");
        }
        BigDec v = x->value.asNumber();
        if (v.signum() <= 0) {
            return invalid(r->span, "the argument of " + name + " must be greater than zero (1.4)");
        }
        int result;
        if (name == "MINFRACTION") {
            result = Machine::minFraction(v);
        } else if (name == "MINSCALE") {
            result = Machine::minScale(v);
        } else {
            if (v < m.floatRelPrecision(m.maxFloatPrecision)) {
                a.error(r->span, "the argument of MINRELPRECISION must be at least"
                                 " FLOATRELPRECISION(MAXFLOATPRECISION) (1.4)");
            }
            result = m.minRelPrecision(v);
        }
        return integer({x}, BigInt(result));
    }
    if (name == "MINSIZE") {
        std::optional<BigInt> v = compileTimeInteger(r->inputs.front(), s, "the argument of MINSIZE");
        if (!v) {
            return BFormula::invalid(r->span);
        }
        return integer({}, BigInt(Machine::minSize(*v)));
    }
    std::vector<int> ints;
    for (const Formula* f : r->inputs) {
        std::optional<int> v = compileTimeInt(f, s, "the argument of " + name);
        if (!v) {
            return BFormula::invalid(r->span);
        }
        ints.push_back(*v);
    }
    int x = ints.front();
    if (name == "BYTEPOS") {
        if (x < 0 || x >= m.bytesInWord) {
            return invalid(r->span, "the argument of BYTEPOS is between 0 and BYTESINWORD-1 (1.4)");
        }
        return integer({}, BigInt(m.bytePos[static_cast<size_t>(x)]));
    }
    if (name == "IMPLFLOATPRECISION" || name == "IMPLINTSIZE" || name == "IMPLFIXEDPRECISION") {
        int v = name == "IMPLFLOATPRECISION" ? m.implFloat(x) : name == "IMPLINTSIZE" ? m.implInt(x)
                                                                                      : m.implFixed(x, ints[1]);
        if (v < 0) {
            return invalid(r->span, "the argument of " + name + " exceeds what the implementation supports (1.4)");
        }
        return integer({}, BigInt(v));
    }
    if (name == "MAXINT") {
        return integer({}, Machine::maxInt(x));
    }
    if (name == "MININT") {
        return integer({}, Machine::minInt(x));
    }
    if (name == "MAXFLOAT" || name == "MINFLOAT" || name == "FLOATRELPRECISION" || name == "FLOATUNDERFLOW") {
        if (x <= 0 || x > m.maxFloatPrecision) {
            return invalid(r->span, "the precision of " + name + " must be greater than zero and not exceed"
                                                                 " MAXFLOATPRECISION (1.4)");
        }
        BigDec v = name == "MAXFLOAT" ? m.maxFloat(x) : name == "MINFLOAT" ? m.minFloat(x)
                : name == "FLOATRELPRECISION" ? m.floatRelPrecision(x) : m.floatUnderflow(x);
        return BFormula::machineParameter(name, {}, Type::Float(x), Value::Real(v), r->span);
    }
    Type t = Type::Fixed(x, ints[1]);
    if (!validFixed(t)) {
        return invalid(r->span, t.str() + " is not a valid fixed type (2.1.1.3)");
    }
    BigDec v = name == "MAXFIXED" ? Machine::maxFixed(x, ints[1]) : Machine::minFixed(x, ints[1]);
    return BFormula::machineParameter(name, {}, t, Value::Real(v), r->span);
}

}  // namespace j73
