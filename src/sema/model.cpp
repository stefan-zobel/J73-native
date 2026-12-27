#include "sema/model.h"

#include <algorithm>

namespace j73 {

// ---------------------------------------------------------------- status lists

int StatusList::indexOf(const std::string& constant) const {
    auto it = std::find(constants.begin(), constants.end(), constant);
    return it == constants.end() ? -1 : static_cast<int>(it - constants.begin());
}

const std::string& StatusList::first() const {
    size_t best = 0;
    for (size_t i = 1; i < reps.size(); i++) {
        if (reps[i] < reps[best]) {
            best = i;
        }
    }
    return constants[best];
}

const std::string& StatusList::last() const {
    size_t best = 0;
    for (size_t i = 1; i < reps.size(); i++) {
        if (reps[i] > reps[best]) {
            best = i;
        }
    }
    return constants[best];
}

long long StatusList::minRep() const { return reps.empty() ? 0 : *std::min_element(reps.begin(), reps.end()); }
long long StatusList::maxRep() const { return reps.empty() ? 0 : *std::max_element(reps.begin(), reps.end()); }

const std::string* StatusList::constantWithRep(long long rep) const {
    for (size_t i = 0; i < reps.size(); i++) {
        if (reps[i] == rep) {
            return &constants[i];
        }
    }
    return nullptr;
}

bool StatusList::equivalent(const StatusList& other) const {
    if (defaultRepresentation != other.defaultRepresentation || constants.size() != other.constants.size()) {
        return false;
    }
    if (defaultRepresentation) {
        return constants == other.constants;
    }
    for (size_t i = 0; i < constants.size(); i++) {
        int j = other.indexOf(constants[i]);
        if (j < 0 || other.reps[j] != reps[i]) {
            return false;
        }
    }
    return true;
}

std::string StatusList::str() const {
    std::string sb = "(";
    for (size_t i = 0; i < constants.size(); i++) {
        if (i > 0) {
            sb += ", ";
        }
        if (!defaultRepresentation) {
            sb += std::to_string(reps[i]) + " ";
        }
        sb += "V(" + constants[i] + ")";
    }
    return sb + ")";
}

// ---------------------------------------------------------------- types

Type Type::of(K k) {
    Type t;
    t.k = k;
    return t;
}
Type Type::Int(bool isSigned, int size) {
    Type t = of(K::Int);
    t.sign = isSigned;
    t.n = size;
    return t;
}
Type Type::Float(int precision) {
    Type t = of(K::Float);
    t.n = precision;
    return t;
}
Type Type::Fixed(int scale, int fraction) {
    Type t = of(K::Fixed);
    t.n = scale;
    t.f = fraction;
    return t;
}
Type Type::Bit(int size) {
    Type t = of(K::Bit);
    t.n = size;
    return t;
}
Type Type::Char(int size) {
    Type t = of(K::Char);
    t.n = size;
    return t;
}
Type Type::Status(const StatusList* list, int size) {
    Type t = of(K::Status);
    t.list = list;
    t.n = size;
    return t;
}
Type Type::Pointer(PointerTarget* target) {
    Type t = of(K::Pointer);
    t.target = target;
    return t;
}
Type Type::Table(TableShape* shape) {
    Type t = of(K::Table);
    t.table = shape;
    return t;
}
Type Type::Block(BlockShape* shape) {
    Type t = of(K::Block);
    t.block = shape;
    return t;
}
Type Type::StatusConstant(const std::string& constant) {
    Type t = of(K::StatusConstant);
    t.constant = constant;
    return t;
}

bool Type::operator==(const Type& o) const {
    if (k != o.k) {
        return false;
    }
    switch (k) {
        case K::Int: return sign == o.sign && n == o.n;
        case K::Float:
        case K::Bit:
        case K::Char: return n == o.n;
        case K::Fixed: return n == o.n && f == o.f;
        case K::Status: return n == o.n && *list == *o.list;
        case K::Pointer: return target == o.target;
        case K::Table: return table == o.table;
        case K::Block: return block == o.block;
        case K::StatusConstant: return constant == o.constant;
        default: return true;
    }
}

std::string Type::className() const {
    switch (k) {
        case K::Int: return "integer";
        case K::Float: return "floating";
        case K::Fixed: return "fixed";
        case K::Bit: return "bit";
        case K::Char: return "character";
        case K::Status: return "status";
        case K::Pointer: return "pointer";
        case K::NullPointer: return "pointer";
        case K::Table: return "table";
        case K::Block: return "block";
        case K::RealLiteral: return "real literal";
        case K::StatusConstant: return "status";
        case K::FixedQuotient: return "fixed";
        default: return "?";
    }
}

std::string Type::str() const {
    switch (k) {
        case K::Int: return (sign ? "S " : "U ") + std::to_string(n);
        case K::Float: return "F " + std::to_string(n);
        case K::Fixed: return "A " + std::to_string(n) + "," + std::to_string(f);
        case K::Bit: return "B " + std::to_string(n);
        case K::Char: return "C " + std::to_string(n);
        case K::Status: return "STATUS " + std::to_string(n) + " " + list->str();
        case K::Pointer: return target == nullptr ? "P" : "P " + target->name();
        case K::Table: return "TABLE " + table->describe();
        case K::Block: return "BLOCK " + block->name;
        case K::RealLiteral: return "real literal";
        case K::StatusConstant: return "status constant V(" + constant + ")";
        case K::NullPointer: return "P";
        case K::FixedQuotient: return "fixed quotient";
        default: return "?";
    }
}

// ---------------------------------------------------------------- values

Value Value::Int(BigInt v) {
    Value x;
    x.k = K::Int;
    x.i = std::move(v);
    return x;
}
Value Value::Real(BigDec v) {
    Value x;
    x.k = K::Real;
    x.r = std::move(v);
    return x;
}
Value Value::Bits(BigInt bits, int size) {
    Value x;
    x.k = K::Bits;
    if (bits.signum() < 0 || bits.bitLength() > size) {
        bits = bits & (BigInt(1).shiftLeft(size) - BigInt(1));
    }
    x.i = std::move(bits);
    x.size = size;
    return x;
}
Value Value::Chars(std::string v) {
    Value x;
    x.k = K::Chars;
    x.s = std::move(v);
    return x;
}
Value Value::Status(std::string constant, long long rep) {
    Value x;
    x.k = K::Status;
    x.s = std::move(constant);
    x.rep = rep;
    return x;
}
Value Value::Null() {
    Value x;
    x.k = K::Null;
    return x;
}
Value Value::Pointer(long long address) {
    Value x;
    x.k = K::Pointer;
    x.rep = address;
    return x;
}

bool Value::operator==(const Value& o) const {
    if (k != o.k) {
        return false;
    }
    switch (k) {
        case K::Int: return i == o.i;
        case K::Real: return r.scale() == o.r.scale() && r.unscaled() == o.r.unscaled();
        case K::Bits: return size == o.size && i == o.i;
        case K::Chars: return s == o.s;
        case K::Status: return s == o.s && rep == o.rep;
        case K::Pointer: return rep == o.rep;
        default: return true;
    }
}

std::string Value::str() const {
    switch (k) {
        case K::Int: return i.str();
        case K::Real: {
            BigDec v = r.stripTrailingZeros();
            return v.scale() <= 0 ? v.setScale(1).plain() : v.plain();
        }
        case K::Bits: {
            std::string sb = "1B'";
            for (int n = 0; n < size; n++) {
                sb += bit(n) ? '1' : '0';
            }
            return sb + "'";
        }
        case K::Chars: return "'" + latin1ToUtf8(replaceAll(s, "'", "''")) + "'";
        case K::Status: return "V(" + s + ")";
        case K::Null: return "NULL";
        case K::Pointer: return rep == 0 ? "NULL" : "LOC(" + std::to_string(rep) + ")";
        default: return "null";
    }
}

// ---------------------------------------------------------------- dimensions

long long Dim::count() const {
    if (star || !lower || !upper) {
        return -1;
    }
    return ordinal(upper) - ordinal(lower) + 1;
}

long long Dim::ordinal(const Value& v) {
    if (v.isInt()) {
        return v.i.toLong();
    }
    if (v.isStatus()) {
        return v.rep;
    }
    return 0;
}

bool Dim::contains(const Value& index) const {
    if (star || !lower || !upper) {
        return true;
    }
    long long i = ordinal(index);
    return i >= ordinal(lower) && i <= ordinal(upper);
}

std::string Dim::str() const { return star ? "*" : lower.str() + ":" + upper.str(); }

Dim Dim::integer(long long lower, long long upper, const Type& type) {
    return Dim{Value::Int(BigInt(lower)), Value::Int(BigInt(upper)), type, false};
}

// ---------------------------------------------------------------- shapes

TypeNameSymbol* PointerTarget::type() {
    if (!tried) {
        tried = true;
        Symbol* s = scope->lookup(nameNode->key());
        if (s != nullptr) {
            resolved = s->as<TypeNameSymbol>();
        }
    }
    return resolved;
}

TableShape* TableShape::entryShape() {
    TableShape* s = this;
    while (s->describedBy != nullptr) {
        s = s->describedBy;
    }
    return s;
}

bool TableShape::hasItem(const TableItemSymbol* item) {
    auto& items = entryItems();
    return std::find(items.begin(), items.end(), item) != items.end();
}

long long TableShape::entries() const {
    long long n = 1;
    for (const Dim& d : dims) {
        if (d.count() < 0) {
            return -1;
        }
        n *= d.count();
    }
    return n;
}

bool TableShape::starDimensions() const {
    return std::any_of(dims.begin(), dims.end(), [](const Dim& d) { return d.star; });
}

TableShape* TableShape::entry() {
    TableShape* e = new TableShape(name, false);
    e->describedBy = entryShape();
    e->structure = Structure::SERIAL;
    e->specified = entryShape()->specified;
    e->wordsPerEntry = wordsPerEntry;
    e->entryBits = entryBits;
    e->laidOut = laidOut;
    if (tight()) {
        e->structure = Structure::TIGHT;
        e->bitsPerEntry = bitsPerEntry;
    }
    return e;
}

std::string TableShape::describe() const {
    std::string sb = name;
    if (!dims.empty()) {
        sb += "[";
        for (size_t i = 0; i < dims.size(); i++) {
            sb += (i > 0 ? ", " : "") + dims[i].str();
        }
        sb += "]";
    }
    return sb;
}

BlockShape* BlockShape::contents() {
    BlockShape* s = this;
    while (s->describedBy != nullptr) {
        s = s->describedBy;
    }
    return s;
}

bool BlockShape::inType() const {
    for (const BlockShape* b = this; b != nullptr; b = b->enclosing) {
        if (b->isType) {
            return true;
        }
    }
    return false;
}

BlockShape* BlockShape::outerType() {
    BlockShape* found = nullptr;
    for (BlockShape* b = this; b != nullptr; b = b->enclosing) {
        if (b->isType) {
            found = b;
        }
    }
    return found;
}

// ---------------------------------------------------------------- scopes

Symbol* Scope::lookup(const std::string& key) const {
    for (const Scope* s = this; s != nullptr; s = s->parent) {
        if (Symbol* sym = s->local(key)) {
            return sym;
        }
    }
    return nullptr;
}

Symbol* Scope::local(const std::string& key) const {
    auto it = index_.find(key);
    return it == index_.end() ? nullptr : order_[it->second];
}

void Scope::put(Symbol* sym) {
    auto [it, fresh] = index_.emplace(sym->key(), order_.size());
    if (fresh) {
        order_.push_back(sym);
    } else {
        order_[it->second] = sym;
    }
}

void Scope::add(Symbol* sym) {
    sym->scope = this;
    put(sym);
}

void Scope::addImported(Symbol* sym) { put(sym); }

void Scope::addCompools(std::vector<Scope*>& out) {
    for (Scope* s = this; s != nullptr; s = s->parent) {
        if (s->kind != Kind::COMPOOL) {
            continue;
        }
        for (Symbol* sym : s->order_) {
            Scope* home = sym->scope;
            if (home != nullptr && home->kind == Kind::MODULE && std::find(out.begin(), out.end(), home) == out.end()) {
                out.push_back(home);
                home->addCompools(out);
            }
        }
    }
}

void Scope::addStatusType(const Type& t) {
    for (const Type& s : statusTypes_) {
        if (s.list->equivalent(*t.list)) {
            return;
        }
    }
    statusTypes_.push_back(t);
}

std::vector<Type> Scope::statusTypesWith(const std::string& constant) const {
    std::vector<Type> found;
    for (const Scope* s = this; s != nullptr; s = s->parent) {
        for (const Type& t : s->statusTypes_) {
            if (t.list->contains(constant) && std::none_of(found.begin(), found.end(), [&t](const Type& f) {
                    return f.list->equivalent(*t.list);
                })) {
                found.push_back(t);
            }
        }
    }
    return found;
}

Scope* Scope::routine() {
    for (Scope* s = this; s != nullptr; s = s->parent) {
        if (s->kind == Kind::SUBROUTINE || s->kind == Kind::BODY) {
            return s;
        }
    }
    return nullptr;
}

SubroutineSymbol* Scope::subroutine() {
    for (Scope* s = this; s != nullptr; s = s->parent) {
        if (s->kind == Kind::SUBROUTINE) {
            return s->owner;
        }
    }
    return nullptr;
}

// ---------------------------------------------------------------- bound formulas

namespace {
BFormula* make(BFormula::K k, Type type, Span span) {
    BFormula* f = new BFormula();
    f->k = k;
    f->type = std::move(type);
    f->span = span;
    return f;
}
}  // namespace

const BFormula* BFormula::literal(Value value, Type type, Span span) {
    BFormula* f = make(K::Literal, std::move(type), span);
    f->value = std::move(value);
    return f;
}
const BFormula* BFormula::itemRef(ItemSymbol* item, const BFormula* pointer, Type type, Value value, Span span) {
    BFormula* f = make(K::ItemRef, std::move(type), span);
    f->symbol = item;
    f->pointer = pointer;
    f->value = std::move(value);
    return f;
}
const BFormula* BFormula::tableRef(TableSymbol* table, OptList<const BFormula*> subscript, const BFormula* pointer,
        Type type, Span span) {
    BFormula* f = make(K::TableRef, std::move(type), span);
    f->symbol = table;
    f->subscript = std::move(subscript);
    f->pointer = pointer;
    return f;
}
const BFormula* BFormula::tableItemRef(TableItemSymbol* item, OptList<const BFormula*> subscript,
        const BFormula* pointer, Type type, Span span) {
    BFormula* f = make(K::TableItemRef, std::move(type), span);
    f->symbol = item;
    f->subscript = std::move(subscript);
    f->pointer = pointer;
    return f;
}
const BFormula* BFormula::blockRef(BlockSymbol* block, const BFormula* pointer, Type type, Span span) {
    BFormula* f = make(K::BlockRef, std::move(type), span);
    f->symbol = block;
    f->pointer = pointer;
    return f;
}
const BFormula* BFormula::deref(const BFormula* pointer, OptList<const BFormula*> subscript, Type type, Span span) {
    BFormula* f = make(K::Deref, std::move(type), span);
    f->pointer = pointer;
    f->subscript = std::move(subscript);
    return f;
}
const BFormula* BFormula::letterRef(ControlLetter* letter, Type type, Span span) {
    BFormula* f = make(K::LetterRef, std::move(type), span);
    f->letter = letter;
    return f;
}
const BFormula* BFormula::functionResult(SubroutineSymbol* function, Type type, Span span) {
    BFormula* f = make(K::FunctionResult, std::move(type), span);
    f->symbol = function;
    return f;
}
const BFormula* BFormula::call(SubroutineSymbol* function, std::vector<const BFormula*> inputs,
        std::vector<const BFormula*> outputs, Type type, Span span) {
    BFormula* f = make(K::Call, std::move(type), span);
    f->symbol = function;
    f->arguments = std::move(inputs);
    f->outputs = std::move(outputs);
    return f;
}
const BFormula* BFormula::intrinsic(TokenKind function, std::vector<const BFormula*> arguments, Type type,
        Value value, Span span) {
    BFormula* f = make(K::Intrinsic, std::move(type), span);
    f->op = function;
    f->arguments = std::move(arguments);
    f->value = std::move(value);
    return f;
}
const BFormula* BFormula::machineParameter(std::string name, std::vector<const BFormula*> arguments, Type type,
        Value value, Span span) {
    BFormula* f = make(K::MachineParameter, std::move(type), span);
    f->name = std::move(name);
    f->arguments = std::move(arguments);
    f->value = std::move(value);
    return f;
}
const BFormula* BFormula::unary(TokenKind op, const BFormula* operand, Type type, Value value, Span span) {
    BFormula* f = make(K::Unary, std::move(type), span);
    f->op = op;
    f->operand = operand;
    f->value = std::move(value);
    return f;
}
const BFormula* BFormula::binary(TokenKind op, const BFormula* left, const BFormula* right, Type type, Value value,
        Span span) {
    BFormula* f = make(K::Binary, std::move(type), span);
    f->op = op;
    f->left = left;
    f->right = right;
    f->value = std::move(value);
    return f;
}
const BFormula* BFormula::convert(Type target, char rounding, const BFormula* operand, Type type, Value value,
        Span span) {
    BFormula* f = make(K::Convert, std::move(type), span);
    f->target = std::move(target);
    f->rounding = rounding;
    f->operand = operand;
    f->value = std::move(value);
    return f;
}
const BFormula* BFormula::rep(const BFormula* operand, Type type, Span span) {
    BFormula* f = make(K::Rep, std::move(type), span);
    f->operand = operand;
    return f;
}
const BFormula* BFormula::implicit(const BFormula* operand, Type type, Value value, Span span) {
    BFormula* f = make(K::Implicit, std::move(type), span);
    f->operand = operand;
    f->value = std::move(value);
    return f;
}
const BFormula* BFormula::nameArg(Symbol* symbol, Type type, Span span) {
    BFormula* f = make(K::NameArg, std::move(type), span);
    f->symbol = symbol;
    return f;
}
const BFormula* BFormula::invalid(Span span) { return make(K::Invalid, Type::error(), span); }

bool Analysis::hasErrors() const {
    return std::any_of(diagnostics.begin(), diagnostics.end(),
            [](const Diagnostic& d) { return d.severity == Severity::Error; });
}

// ---------------------------------------------------------------- the printer

namespace {

std::string list(const std::vector<const BFormula*>& fs) {
    std::string out;
    for (size_t i = 0; i < fs.size(); i++) {
        out += (i > 0 ? ", " : "") + printBound(fs[i]);
    }
    return out;
}

std::string subscript(const OptList<const BFormula*>& sub) { return sub.present ? "(" + list(sub) + ")" : ""; }

std::string opText(TokenKind k) { return replaceAll(kindDisplay(k), "'", ""); }

std::string params(const std::vector<SubroutineSymbol::Param*>& ps) {
    std::string out = "[";
    for (size_t i = 0; i < ps.size(); i++) {
        out += (i > 0 ? ", " : "") + ps[i]->name->text;
    }
    return out + "]";
}

const char* allocName(Alloc a) { return a == Alloc::STATIC ? "STATIC" : "AUTOMATIC"; }

std::string symbolLine(Symbol* sym) {
    std::string extra;
    if (auto* i = sym->as<ItemSymbol>()) {
        extra = i->type.str() + " " + allocName(i->alloc) + (i->value ? " = " + i->value.str() : "");
    } else if (auto* t = sym->as<TableSymbol>()) {
        extra = Type::Table(t->shape).str() + " " + allocName(t->alloc) + " words/entry "
                + std::to_string(t->shape->wordsPerEntry);
    } else if (auto* ti = sym->as<TableItemSymbol>()) {
        extra = ti->type.str() + " word " + std::to_string(ti->word) + " bit " + std::to_string(ti->bit) + " bits "
                + std::to_string(ti->bits);
    } else if (auto* b = sym->as<BlockSymbol>()) {
        extra = std::string(allocName(b->alloc)) + " words " + std::to_string(b->shape->contents()->words);
    } else if (auto* tn = sym->as<TypeNameSymbol>()) {
        extra = tn->typeKind == TypeNameSymbol::Kind::ITEM ? tn->itemType.str() : "";
    } else if (auto* s = sym->as<SubroutineSymbol>()) {
        extra = (s->function ? s->result.str() + " " : "") + "(" + params(s->inputs) + " : " + params(s->outputs) + ")";
    }
    return sym->kind() + " " + sym->name + (extra.empty() ? "" : " " + extra);
}

struct Printer {
    std::string sb;

    void line(int indent, const std::string& text) {
        sb.append(2 * indent, ' ');
        sb += text;
        sb += '\n';
    }

    void scope(int indent, Scope* s) {
        for (Symbol* sym : s->symbols()) {
            if (sym->scope != s) {
                continue;
            }
            line(indent, symbolLine(sym));
        }
    }

    void routine(int indent, const std::string& title, const BRoutine* r) {
        line(indent, title);
        scope(indent + 1, r->scope);
        for (const BStmt* st : r->statements) {
            statement(indent + 1, st);
        }
        for (const BRoutine* n : r->nested) {
            routine(indent + 1, "SUBROUTINE " + n->subroutine->name, n);
        }
    }

    void statement(int indent, const BStmt* st) {
        std::string labels;
        for (LabelSymbol* l : st->labels) {
            labels += l->name + ": ";
        }
        using K = BStmt::K;
        switch (st->k) {
            case K::Assign:
                line(indent, labels + list(st->targets) + " = " + printBound(st->formula));
                break;
            case K::While:
                line(indent, labels + "WHILE " + printBound(st->formula));
                statement(indent + 1, st->body);
                break;
            case K::For: {
                std::string control = st->letter != nullptr
                        ? std::string(1, st->letter->letter) + ":" + st->letter->type.str()
                        : printBound(st->variable);
                line(indent, labels + "FOR " + control + " = " + printBound(st->initial)
                        + (st->by != nullptr ? " BY " + printBound(st->by) : "")
                        + (st->then != nullptr ? " THEN " + printBound(st->then) : "")
                        + (st->whilePhrase != nullptr ? " WHILE " + printBound(st->whilePhrase) : ""));
                statement(indent + 1, st->body);
                break;
            }
            case K::If:
                line(indent, labels + "IF " + printBound(st->formula));
                statement(indent + 1, st->body);
                if (st->otherwise != nullptr) {
                    line(indent, "ELSE");
                    statement(indent + 1, st->otherwise);
                }
                break;
            case K::Case:
                line(indent, labels + "CASE " + printBound(st->formula));
                for (const BStmt::Alternative& alt : st->alternatives) {
                    std::string head;
                    if (alt.isDefault) {
                        head = "(DEFAULT)";
                    } else {
                        head = "(";
                        for (size_t i = 0; i < alt.ranges.size(); i++) {
                            const BStmt::CaseRange& r = alt.ranges[i];
                            head += (i > 0 ? ", " : "")
                                    + (r.lower == r.upper ? r.lower.str() : r.lower.str() + ":" + r.upper.str());
                        }
                        head += ")";
                        head += alt.fallthru ? " FALLTHRU" : "";
                    }
                    line(indent + 1, head);
                    statement(indent + 2, alt.body);
                }
                break;
            case K::Call:
                line(indent, labels + "CALL " + st->procedure->name + "(" + list(st->targets) + " : " + list(st->outputs)
                        + ")" + (st->label != nullptr ? " ABORT " + st->label->name : ""));
                break;
            case K::Return:
                line(indent, labels + "RETURN");
                break;
            case K::Goto:
                line(indent, labels + "GOTO " + (st->label == nullptr ? "?" : st->label->name));
                break;
            case K::Exit:
                line(indent, labels + "EXIT");
                break;
            case K::Stop:
                line(indent, labels + "STOP" + (st->formula != nullptr ? " " + printBound(st->formula) : ""));
                break;
            case K::Abort:
                line(indent, labels + "ABORT");
                break;
            case K::Null:
                line(indent, labels + ";");
                break;
            case K::Compound:
                line(indent, labels + "BEGIN");
                for (const BStmt* x : st->statements) {
                    statement(indent + 1, x);
                }
                line(indent, "END");
                break;
        }
    }
};

}  // namespace

std::string printBound(const BFormula* f) {
    if (f == nullptr) {
        return "-";
    }
    using K = BFormula::K;
    std::string body;
    switch (f->k) {
        case K::Literal:
            body = f->value.str();
            break;
        case K::ItemRef:
            body = f->symbol->name + (f->pointer != nullptr ? " @ " + printBound(f->pointer) : "");
            break;
        case K::TableRef:
        case K::TableItemRef:
            body = f->symbol->name + subscript(f->subscript) + (f->pointer != nullptr ? " @ " + printBound(f->pointer) : "");
            break;
        case K::BlockRef:
            body = f->symbol->name;
            break;
        case K::Deref:
            body = "@(" + printBound(f->pointer) + ")" + subscript(f->subscript);
            break;
        case K::LetterRef:
            body = std::string(1, f->letter->letter);
            break;
        case K::FunctionResult:
            body = f->symbol->name;
            break;
        case K::Call:
            body = f->symbol->name + "(" + list(f->arguments) + (f->outputs.empty() ? "" : " : " + list(f->outputs)) + ")";
            break;
        case K::Intrinsic:
            body = std::string(kindName(f->op)) + "(" + list(f->arguments) + ")";
            break;
        case K::MachineParameter:
            body = f->name + (f->arguments.empty() ? "" : "(" + list(f->arguments) + ")");
            break;
        case K::Unary:
            body = opText(f->op) + " " + printBound(f->operand);
            break;
        case K::Binary:
            body = "(" + printBound(f->left) + " " + opText(f->op) + " " + printBound(f->right) + ")";
            break;
        case K::Convert:
            body = "(*" + f->target.str() + "*)(" + printBound(f->operand) + ")";
            break;
        case K::Rep:
            body = "REP(" + printBound(f->operand) + ")";
            break;
        case K::Implicit:
            body = "implicit(" + printBound(f->operand) + ")";
            break;
        case K::NameArg:
            body = f->symbol->name;
            break;
        case K::Invalid:
            body = "?";
            break;
    }
    std::string value = f->value && !f->is(K::Literal) ? " =" + f->value.str() : "";
    return body + ":" + f->type.str() + value;
}

std::string printBound(const Analysis& a) {
    Printer p;
    for (const BModule* m : a.modules) {
        p.line(0, std::string("MODULE ") + m->module->nodeName());
        p.scope(1, m->scope);
        if (m->body != nullptr) {
            p.routine(1, "PROGRAM-BODY", m->body);
        }
        for (const BRoutine* r : m->subroutines) {
            p.routine(1, "SUBROUTINE " + r->subroutine->name, r);
        }
    }
    if (a.fragment != nullptr) {
        p.routine(0, "FRAGMENT", a.fragment);
    }
    if (a.formula != nullptr) {
        p.line(0, "FORMULA " + printBound(a.formula));
    }
    return p.sb;
}

}  // namespace j73
