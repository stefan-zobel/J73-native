#include "sema/statements.h"

#include <algorithm>

#include "sema/analyzer.h"

namespace j73 {

Statements::Statements(Analyzer& analyzer) : a(analyzer), f(analyzer.formulas) {}

// ================================================================== labels

// Declares the statement names of the labels in a routine (4.0): labels throughout a scope must
// be unique (4.3), and their spelling must not be that of another name in the scope (1.3.2).
void Statements::collectLabels(const std::vector<const Stmt*>& statements, const NameList& endLabels, Scope* s) {
    std::vector<const Stmt*> chain;
    for (const Stmt* st : statements) {
        collect(st, chain, s);
    }
    for (const Name* n : endLabels) {
        label(n, chain, s);
    }
}

void Statements::collect(const Stmt* st, std::vector<const Stmt*>& chain, Scope* s) {
    for (const Name* n : st->labels) {
        label(n, chain, s);
    }
    if (auto* c = st->as<stmt::Compound>()) {
        for (const Stmt* x : c->statements) {
            collect(x, chain, s);
        }
        for (const Name* n : c->endLabels) {
            label(n, chain, s);
        }
    } else if (auto* n = st->as<stmt::Null>()) {
        for (const Name* x : n->endLabels) {
            label(x, chain, s);
        }
    } else if (auto* i = st->as<stmt::If>()) {
        collect(i->then, chain, s);
        if (i->otherwise != nullptr) {
            collect(i->otherwise, chain, s);
        }
    } else if (auto* w = st->as<stmt::While>()) {
        chain.push_back(w);
        collect(w->body, chain, s);
        chain.pop_back();
    } else if (auto* fo = st->as<stmt::For>()) {
        chain.push_back(fo);
        collect(fo->body, chain, s);
        chain.pop_back();
    } else if (auto* cs = st->as<stmt::Case>()) {
        for (const stmt::Alternative* alt : cs->alternatives) {
            collect(alt->body, chain, s);
        }
        for (const Name* x : cs->endLabels) {
            label(x, chain, s);
        }
    }
}

void Statements::label(const Name* n, const std::vector<const Stmt*>& chain, Scope* s) {
    auto* old = symAs<LabelSymbol>(s->local(n->key()));
    if (old != nullptr && !old->defined && old->role == Role::NONE) {
        old->defined = true;
        old->loops = chain;
        return;
    }
    if (old != nullptr) {
        a.error(n->span, "the label " + n->text + " occurs twice in this scope; labels throughout a scope must be"
                                                  " unique (4.3)");
        return;
    }
    auto* l = new LabelSymbol(n->text, n);
    l->defined = true;
    l->loops = chain;
    a.declarations.declareName(l, n, s);
}

// ================================================================== statements

std::vector<const BStmt*> Statements::statements(const std::vector<const Stmt*>& statements, Scope* s) {
    std::vector<const BStmt*> out;
    for (const Stmt* st : statements) {
        out.push_back(statement(st, s));
    }
    return out;
}

std::vector<LabelSymbol*> Statements::labels(const NameList& names, Scope* s) {
    std::vector<LabelSymbol*> out;
    for (const Name* n : names) {
        if (auto* l = symAs<LabelSymbol>(s->local(n->key()))) {
            out.push_back(l);
        }
    }
    return out;
}

const BStmt* Statements::statement(const Stmt* st, Scope* s) {
    std::vector<LabelSymbol*> ls = labels(st->labels, s);
    if (auto* x = st->as<stmt::Assignment>()) {
        return assignment(x, ls, s);
    }
    if (auto* x = st->as<stmt::While>()) {
        const BFormula* c = condition(x->condition, s, "WHILE clause", "4.2");
        loops_.push_back(x);
        const BStmt* body = statement(x->body, s);
        loops_.pop_back();
        auto* b = new BStmt(BStmt::K::While, ls, x->span);
        b->formula = c;
        b->body = body;
        return b;
    }
    if (auto* x = st->as<stmt::For>()) {
        return forLoop(x, ls, s);
    }
    if (auto* x = st->as<stmt::If>()) {
        auto* b = new BStmt(BStmt::K::If, ls, x->span);
        b->formula = condition(x->condition, s, "IF statement", "4.3");
        b->body = statement(x->then, s);
        b->otherwise = x->otherwise == nullptr ? nullptr : statement(x->otherwise, s);
        return b;
    }
    if (auto* x = st->as<stmt::Case>()) {
        return caseStatement(x, ls, s);
    }
    if (auto* x = st->as<stmt::Call>()) {
        return call(x, ls, s);
    }
    if (auto* x = st->as<stmt::Return>()) {
        if (s->subroutine() == nullptr) {
            a.error(x->span, "a RETURN statement can appear only within the body of a subroutine (4.6)");
        }
        return new BStmt(BStmt::K::Return, ls, x->span);
    }
    if (auto* x = st->as<stmt::Goto>()) {
        auto* b = new BStmt(BStmt::K::Goto, ls, x->span);
        b->label = jumpTarget(x->target, s, "a GOTO statement");
        return b;
    }
    if (auto* x = st->as<stmt::Exit>()) {
        if (loops_.empty()) {
            a.error(x->span, "an EXIT statement can appear only in a controlled statement (4.8)");
        }
        return new BStmt(BStmt::K::Exit, ls, x->span);
    }
    if (auto* x = st->as<stmt::Stop>()) {
        auto* b = new BStmt(BStmt::K::Stop, ls, x->span);
        if (x->code != nullptr) {
            const BFormula* code = f.bindSettled(x->code, s);
            if (!code->type.isError() && !code->type.isInt()) {
                a.error(x->code->span, "the formula of a STOP statement is an integer formula (4.9)");
            } else if (code->value) {
                const BigInt& v = code->value.i;
                if (v < BigInt(a.machine.minStop) || v > BigInt(a.machine.maxStop)) {
                    a.error(x->code->span, "the value " + v.str() + " of the STOP statement is outside MINSTOP .."
                            " MAXSTOP (" + std::to_string(a.machine.minStop) + " .. " + std::to_string(a.machine.maxStop)
                            + ") (4.9)");
                }
            }
            b->formula = code;
        }
        return b;
    }
    if (auto* x = st->as<stmt::Abort>()) {
        return new BStmt(BStmt::K::Abort, ls, x->span);
    }
    if (auto* x = st->as<stmt::Null>()) {
        auto* b = new BStmt(BStmt::K::Null, ls, x->span);
        b->endLabels = labels(x->endLabels, s);
        return b;
    }
    auto* x = st->as<stmt::Compound>();
    auto* b = new BStmt(BStmt::K::Compound, ls, x->span);
    b->statements = statements(x->statements, s);
    b->endLabels = labels(x->endLabels, s);
    return b;
}

// A boolean-formula of an IF statement or WHILE clause or phrase (5.2.2).
const BFormula* Statements::condition(const Formula* c, Scope* s, const std::string& where,
        const std::string& section) {
    const BFormula* b = f.bindSettled(c, s);
    if (b->type.isError()) {
        return b;
    }
    if (!b->type.isBit() || b->type.size() != 1) {
        a.error(c->span, "the condition of the " + where + " is a boolean formula of one bit; this formula has type "
                + b->type.str() + ", which is not implicitly converted (" + section + ", 5.2.2)");
        return BFormula::invalid(c->span);
    }
    return b;
}

// ================================================================== assignment (4.1)

const BStmt* Statements::assignment(const stmt::Assignment* x, const std::vector<LabelSymbol*>& ls, Scope* s) {
    std::vector<const BFormula*> targets;
    for (const Formula* t : x->targets) {
        targets.push_back(target(t, s));
    }
    const BFormula* value = f.bind(x->value, s);
    std::string cls;
    for (const BFormula* t : targets) {
        if (t->type.isError()) {
            continue;
        }
        if (cls.empty()) {
            cls = t->type.className();
        } else if (cls != t->type.className()) {
            a.error(t->span, "all variables of an assignment must be of the same type class; this one is "
                    + t->type.className() + ", the first " + cls + " (4.1)");
        }
    }
    const BFormula* source = value;
    for (size_t i = 0; i < targets.size(); i++) {
        const BFormula* t = targets[i];
        if (t->type.isError()) {
            continue;
        }
        const BFormula* c = f.coerce(value, t->type, Formulas::roundingOf(t), Formulas::Site::ASSIGNMENT, s);
        if (i == 0) {
            source = c;
        }
        if (c->type.isError()) {
            break;
        }
    }
    if (source->type.k == Type::K::RealLiteral || source->type.k == Type::K::StatusConstant) {
        source = f.settle(source, s);
    }
    auto* b = new BStmt(BStmt::K::Assign, ls, x->span);
    b->targets = targets;
    b->formula = source;
    return b;
}

namespace {
std::optional<std::string> inputParameter(const DataSymbol* d) {
    if (d->role == Role::INPUT) {
        return "the formal input parameter " + d->name + " cannot be changed (3.3, 4.1)";
    }
    return std::nullopt;
}
}  // namespace

// A variable as the target of an assignment or an actual output parameter (6.1): it must be a
// variable whose value can be changed.
const BFormula* Statements::target(const Formula* t, Scope* s) {
    const BFormula* b;
    auto* intrinsic = t->as<formula::Intrinsic>();
    auto* conversion = t->as<formula::Conversion>();
    if (auto* r = t->as<formula::Ref>()) {
        b = f.ref(r, s, true);
    } else if (t->is<formula::Dereference>()) {
        b = f.bind(t, s);
    } else if (intrinsic != nullptr && (intrinsic->function == TokenKind::BIT || intrinsic->function == TokenKind::BYTE)) {
        b = f.substringVariable(intrinsic, s);
    } else if (conversion != nullptr && conversion->letter == 'R') {
        const BFormula* inner = target(conversion->argument, s);
        b = inner->type.isError() ? inner
                                  : BFormula::rep(inner,
                                            Type::Bit(static_cast<int>(std::max(1LL, a.layout.occupiedBits(inner)))),
                                            conversion->span);
    } else if (auto* l = t->as<formula::Letter>()) {
        a.error(t->span, std::string("the control letter ") + l->letter + " cannot be used where its value can be altered"
                                                                          " (4.2)");
        b = BFormula::invalid(t->span);
    } else if (auto* p = t->as<formula::Parenthesized>()) {
        b = target(p->inner, s);
    } else {
        a.error(t->span, "a variable is expected here (6.1)");
        b = BFormula::invalid(t->span);
    }
    if (b->type.isError()) {
        return b;
    }
    using K = BFormula::K;
    std::optional<std::string> problem;
    switch (b->k) {
        case K::ItemRef:
            if (b->item()->constant) {
                problem = "the constant item " + b->item()->name + " cannot be changed (2.1.3)";
            } else {
                problem = inputParameter(b->item());
            }
            break;
        case K::TableRef:
            if (b->table()->constant) {
                problem = "the constant table " + b->table()->name + " cannot be changed (2.1.3)";
            } else if (!b->subscript.present || b->subscript.empty()) {
                problem = inputParameter(b->table());
            }
            break;
        case K::TableItemRef:
            if (b->tableItem()->table != nullptr && b->tableItem()->table->constant) {
                problem = "an item of the constant table " + b->tableItem()->table->name + " cannot be changed (2.1.3)";
            }
            break;
        case K::Deref:
            if (b->type.isBlock()) {
                problem = "a block is not a variable (6.1)";
            }
            break;
        case K::FunctionResult:
        case K::Intrinsic:
        case K::Rep:
        case K::BlockRef:
            break;
        case K::LetterRef:
            problem = std::string("the control letter ") + b->letter->letter
                    + " cannot be used where its value can be altered (4.2)";
            break;
        default:
            problem = "this formula is not a variable (6.1)";
    }
    if (problem) {
        a.error(t->span, *problem);
        return BFormula::invalid(t->span);
    }
    DataSymbol* inputTable = nullptr;
    if (b->is(K::TableItemRef) && b->tableItem()->table != nullptr && b->tableItem()->table->role == Role::INPUT) {
        inputTable = b->tableItem()->table;
    } else if (b->is(K::TableRef) && b->subscript.present && !b->subscript.empty() && b->table()->role == Role::INPUT) {
        inputTable = b->table();
    }
    if (inputTable != nullptr) {
        // 3.3 forbids altering a formal input parameter, but its Notes say that the components of a
        // formal parameter are not formal parameters themselves; the rule is therefore not applied
        // as an error to the entries and items of an input table.
        a.warning(t->span, "a component of the formal input table " + inputTable->name + " is changed;"
                           " 3.3 does not say whether this is allowed, an output parameter is portable (3.3)");
    }
    if (b->is(K::ItemRef)
            && std::find(controlVariables_.begin(), controlVariables_.end(), b->item()) != controlVariables_.end()) {
        a.warning(t->span, "assignment to the control variable " + b->item()->name + " of an enclosing loop"
                                                                                    " (4.2)");
    }
    return b;
}

// ================================================================== loops (4.2)

const BStmt* Statements::forLoop(const stmt::For* x, const std::vector<LabelSymbol*>& ls, Scope* s) {
    const Name* control = x->control;
    ControlLetter* letter = nullptr;
    const BFormula* variable = nullptr;
    Type type;
    char rounding = ' ';
    const BFormula* initial = f.bind(x->initial, s);
    if (control->text.size() == 1) {
        char c = upperChar(control->text[0]);
        if (a.controlLetter(c) != nullptr) {
            a.error(control->span, std::string("the control letter ") + c
                    + " is already the control letter of an enclosing loop statement (4.2)");
        }
        if (Formulas::ambiguousStatus(initial) && s->statusTypesWith(initial->type.constant).size() != 1) {
            a.error(x->initial->span, "the initial value of a control letter cannot be a status constant that"
                                      " belongs to more than one status type (4.2)");
            initial = BFormula::invalid(x->initial->span);
        }
        initial = f.settle(initial, s);
        type = initial->type;
        letter = new ControlLetter{c, type, x};
    } else {
        variable = target(new formula::Ref(control, {}, {}, nullptr, control->span), s);
        if (!variable->type.isError() && !variable->is(BFormula::K::ItemRef)) {
            a.error(control->span, "the control variable of a loop is an item name (4.2)");
            variable = BFormula::invalid(control->span);
        }
        type = variable->type;
        rounding = Formulas::roundingOf(variable);
        initial = f.coerce(initial, type, rounding, Formulas::Site::LOOP, s);
    }
    if (type.isTable()) {
        a.error(x->initial->span, "the initial value cannot be of type table (4.2)");
        type = Type::error();
    }
    if (letter != nullptr) {
        a.pushLetter(letter);
    }
    bool isItem = variable != nullptr && variable->is(BFormula::K::ItemRef);
    if (isItem) {
        controlVariables_.push_back(variable->item());
    }
    const BFormula* by = x->by == nullptr ? nullptr : byFormula(x->by, type, s);
    const BFormula* then = nullptr;
    if (x->then != nullptr) {
        then = f.coerce(f.bind(x->then, s), type, rounding, Formulas::Site::LOOP, s);
    }
    const BFormula* whilePhrase = x->whilePhrase == nullptr ? nullptr
                                                            : condition(x->whilePhrase, s, "WHILE phrase", "4.2");
    loops_.push_back(x);
    const BStmt* body = statement(x->body, s);
    loops_.pop_back();
    if (letter != nullptr) {
        a.popLetter();
    }
    if (isItem) {
        controlVariables_.pop_back();
    }
    auto* b = new BStmt(BStmt::K::For, ls, x->span);
    b->letter = letter;
    b->variable = variable;
    b->initial = initial;
    b->by = by;
    b->then = then;
    b->whilePhrase = whilePhrase;
    b->body = body;
    return b;
}

// The by-formula: it must be legally addable to the control item, and the sum must be convertible
// to the control item's type (4.2).
const BFormula* Statements::byFormula(const Formula* by, const Type& control, Scope* s) {
    const BFormula* b = f.bind(by, s);
    if (b->type.k == Type::K::RealLiteral && (control.isFloat() || control.isFixed())) {
        b = f.coerce(b, control, ' ', Formulas::Site::LOOP, s);
    } else {
        b = f.settle(b, s);
    }
    const Type& t = b->type;
    if (t.isError() || control.isError()) {
        return b;
    }
    bool addable = false;
    bool convertible = false;
    if (control.isInt()) {
        addable = t.isInt();
        convertible = true;
    } else if (control.isFloat()) {
        addable = t.isFloat();
        convertible = addable && t.precision() <= control.precision();
    } else if (control.isFixed()) {
        addable = t.isFixed() && t.scale() == control.scale();
        convertible = addable && t.fraction() <= control.fraction();
    }
    if (!addable) {
        a.error(by->span, "the by-formula of type " + t.str() + " cannot be added to the control item of type "
                + control.str() + " (4.2, 5.1)");
        return BFormula::invalid(by->span);
    }
    if (!convertible) {
        a.error(by->span, "the sum of the by-formula and the control item is not implicitly convertible to the type"
                          " " + control.str() + " of the control item (4.2)");
        return BFormula::invalid(by->span);
    }
    return b;
}

// ================================================================== case (4.4)

namespace {
bool covered(const Value& v, const std::vector<BStmt::Alternative>& alts) {
    for (const BStmt::Alternative& alt : alts) {
        for (const BStmt::CaseRange& r : alt.ranges) {
            std::optional<int> lo = Formulas::compare(v, r.lower);
            std::optional<int> hi = Formulas::compare(v, r.upper);
            if (lo && hi && *lo >= 0 && *hi <= 0) {
                return true;
            }
        }
    }
    return false;
}
}  // namespace

const BStmt* Statements::caseStatement(const stmt::Case* x, const std::vector<LabelSymbol*>& ls, Scope* s) {
    const BFormula* sel = f.bindSettled(x->selector, s);
    Type st = sel->type;
    if (!st.isError() && !(st.isInt() || st.isBit() || st.isChar() || st.isStatus())) {
        a.error(x->selector->span, "the case selector is an integer, bit, character or status formula; this one"
                                   " has type " + st.str() + " (4.4)");
        st = Type::error();
    }
    auto* b = new BStmt(BStmt::K::Case, ls, x->span);
    std::vector<std::pair<long long, long long>> ranges;
    std::vector<Value> singles;
    int defaults = 0;
    for (const stmt::Alternative* alt : x->alternatives) {
        std::vector<BStmt::CaseRange> rs;
        bool isDefault = alt->indexes.empty();
        if (isDefault && ++defaults == 2) {
            a.error(alt->span, "a case statement has at most one default option (4.4)");
        }
        for (const stmt::CaseIndex* ci : alt->indexes) {
            std::optional<BStmt::CaseRange> r = caseIndex(ci, st, s, ranges, singles);
            if (r) {
                rs.push_back(*r);
            }
        }
        const BStmt* body = statement(alt->body, s);
        b->alternatives.push_back(BStmt::Alternative{rs, isDefault, body, alt->fallthru});
    }
    if (defaults == 0 && sel->value && !covered(sel->value, b->alternatives)) {
        a.error(x->selector->span, "the case selector has the value " + sel->value.str() + ", which no case index"
                                   " represents, and there is no default option (4.4)");
    }
    b->formula = sel;
    b->endLabels = labels(x->endLabels, s);
    return b;
}

std::optional<BStmt::CaseRange> Statements::caseIndex(const stmt::CaseIndex* ci, const Type& st, Scope* s,
        std::vector<std::pair<long long, long long>>& ranges, std::vector<Value>& singles) {
    const BFormula* lo = f.coerce(f.bind(ci->lower, s), st, ' ', Formulas::Site::CASE, s);
    const BFormula* hi = ci->upper == nullptr ? nullptr
                                              : f.coerce(f.bind(ci->upper, s), st, ' ', Formulas::Site::CASE, s);
    if (lo->type.isError() || (hi != nullptr && hi->type.isError())) {
        return std::nullopt;
    }
    if (!f.requireCompileTime(lo, "a case index") || (hi != nullptr && !f.requireCompileTime(hi, "a case index"))) {
        return std::nullopt;
    }
    if (hi != nullptr) {
        if (!st.isInt() && !st.isStatus()) {
            a.error(ci->span, "a case index range is allowed only for integer and status selectors (4.4)");
            return std::nullopt;
        }
        if (st.isStatus() && !st.list->defaultRepresentation) {
            a.error(ci->span, "a case index range is legal only if the status type has the default representation"
                              " (4.4)");
            return std::nullopt;
        }
    }
    Value lv = lo->value;
    Value hv = hi == nullptr ? lv : hi->value;
    if (st.isInt() || st.isStatus()) {
        long long l = Dim::ordinal(lv);
        long long h = Dim::ordinal(hv);
        if (h < l) {
            a.error(ci->span, "the upper bound of the case index is less than its lower bound (4.4)");
            return std::nullopt;
        }
        for (auto& r : ranges) {
            if (l <= r.second && r.first <= h) {
                a.error(ci->span, "this case index designates values that another case index of the case statement"
                                  " also designates (4.4)");
                return std::nullopt;
            }
        }
        ranges.emplace_back(l, h);
    } else {
        for (const Value& v : singles) {
            std::optional<int> c = Formulas::compare(v, lv);
            if (c && *c == 0) {
                a.error(ci->span, "the case index value " + lv.str() + " occurs twice in the case statement (4.4)");
                return std::nullopt;
            }
        }
        singles.push_back(lv);
    }
    return BStmt::CaseRange{lv, hv};
}

// ================================================================== calls and jumps (4.5, 4.7)

const BStmt* Statements::call(const stmt::Call* x, const std::vector<LabelSymbol*>& ls, Scope* s) {
    Symbol* sym = s->lookup(x->procedure->key());
    if (sym == nullptr) {
        a.error(x->procedure->span, x->procedure->text + " is not declared (2.0)");
        return new BStmt(BStmt::K::Null, ls, x->span);
    }
    auto* sub = sym->as<SubroutineSymbol>();
    if (sub == nullptr) {
        a.error(x->procedure->span, x->procedure->text + " is " + Declarations::article(sym->kind())
                + ", not a procedure (4.5)");
        return new BStmt(BStmt::K::Null, ls, x->span);
    }
    a.ensureSignature(sub);
    if (sub->function) {
        a.error(x->procedure->span, sub->name + " is a function; a procedure call statement names a procedure"
                                                " (4.5)");
        return new BStmt(BStmt::K::Null, ls, x->span);
    }
    if (Formulas::isWithin(s, sub) && !sub->recursive()) {
        a.warning(x->procedure->span, "this call of " + sub->name + " within its own body is a recursive"
                " invocation, but " + sub->name + " is not declared REC (3.1)");
    }
    std::optional<Parameters::Bound> args = a.parameters.bind(sub, x->inputs, x->outputs, x->span, s);
    a.noteCall(s, sub);
    LabelSymbol* abort = nullptr;
    if (x->abortLabel != nullptr) {
        abort = jumpTarget(x->abortLabel, s, "an abort phrase");
    }
    auto* b = new BStmt(BStmt::K::Call, ls, x->span);
    b->procedure = sub;
    if (args) {
        b->targets = args->inputs;
        b->outputs = args->outputs;
    }
    b->label = abort;
    return b;
}

// The statement name of a GOTO statement or abort phrase (4.7).
LabelSymbol* Statements::jumpTarget(const Name* n, Scope* s, const std::string& what) {
    Symbol* sym = s->lookup(n->key());
    auto* l = symAs<LabelSymbol>(sym);
    if (l == nullptr) {
        a.error(n->span, n->text + (sym == nullptr ? " is not known in this scope" : " is not a statement name")
                + " (4.7)");
        return nullptr;
    }
    checkJumpTarget(l, n, s, what, what.find("abort") != std::string::npos ? "4.5, 4.7" : "4.7");
    return l;
}

// The constraints on the statement name of a GOTO statement, also for abort phrases and actual
// parameters (4.7, 4.5, 4.2).
void Statements::checkJumpTarget(LabelSymbol* l, const Name* n, Scope* s, const std::string& what,
        const std::string& sections) {
    Scope* here = s->routine();
    if (l->role == Role::INPUT) {
        if (l->scope != here) {
            a.error(n->span, "the formal statement name " + n->text + " belongs to an enclosing subroutine ("
                    + sections + ")");
        }
        return;
    }
    if (l->ref || !l->defined || l->scope != here) {
        a.error(n->span, n->text + " labels a statement in " + (l->ref || !l->defined ? "another module"
                : "an enclosing subroutine or program body") + "; it cannot be the target of " + what + " ("
                + sections + ")");
        return;
    }
    for (const Stmt* loop : l->loops) {
        if (std::find(loops_.begin(), loops_.end(), loop) == loops_.end()) {
            a.error(n->span, n->text + " labels a statement within a controlled statement; it can be the target"
                    " of " + what + " only within that controlled statement (" + sections + ", 4.2)");
            return;
        }
    }
}

void Statements::reset() {
    loops_.clear();
    controlVariables_.clear();
}

}  // namespace j73
