#include "sema/parameters.h"

#include "sema/analyzer.h"

namespace j73 {

namespace {
// The symbol a plain name denotes, or null if the formula is not a plain name.
Symbol* plainName(const Formula* actual, Scope* s, const Name** name) {
    auto* r = actual->as<formula::Ref>();
    if (r == nullptr || r->inputs.present || r->dereference != nullptr) {
        return nullptr;
    }
    *name = r->name;
    return s->lookup(r->name->key());
}
}  // namespace

std::optional<Parameters::Bound> Parameters::bind(SubroutineSymbol* sub, const std::vector<const Formula*>& ins,
        const std::vector<const Formula*>& outs, const Span& span, Scope* s) {
    a.ensureSignature(sub);
    if (ins.size() != sub->inputs.size() || outs.size() != sub->outputs.size()) {
        a.error(span, sub->name + " has " + std::to_string(sub->inputs.size()) + " input and "
                + std::to_string(sub->outputs.size()) + " output parameter" + (sub->outputs.size() == 1 ? "" : "s")
                + "; the call has " + std::to_string(ins.size()) + " and " + std::to_string(outs.size()) + " ("
                + (sub->function ? "6.3" : "4.5") + ", 3.3)");
        for (const Formula* f : ins) {
            a.formulas.bind(f, s);
        }
        return std::nullopt;
    }
    bool ok = true;
    Bound bound;
    for (size_t i = 0; i < ins.size(); i++) {
        const BFormula* b = input(sub->inputs[i], ins[i], s);
        ok = ok && (!b->type.isError() || b->is(BFormula::K::NameArg));
        bound.inputs.push_back(b);
    }
    for (size_t i = 0; i < outs.size(); i++) {
        const BFormula* b = output(sub->outputs[i], outs[i], s);
        ok = ok && !b->type.isError();
        bound.outputs.push_back(b);
    }
    if (!ok) {
        return std::nullopt;
    }
    return bound;
}

const BFormula* Parameters::input(SubroutineSymbol::Param* p, const Formula* actual, Scope* s) {
    Symbol* formal = p->symbol;
    if (auto* item = symAs<ItemSymbol>(formal)) {
        return a.formulas.coerce(a.formulas.bind(actual, s), item->type, item->rounding, Formulas::Site::PARAMETER, s);
    }
    if (auto* t = symAs<TableSymbol>(formal)) {
        return table(t, a.formulas.bindSettled(actual, s), actual);
    }
    if (auto* b = symAs<BlockSymbol>(formal)) {
        return block(b, a.formulas.bindSettled(actual, s), actual);
    }
    if (symAs<LabelSymbol>(formal) != nullptr) {
        const Name* name = nullptr;
        auto* l = symAs<LabelSymbol>(plainName(actual, s, &name));
        if (l == nullptr) {
            a.error(actual->span, "the actual parameter for the statement-name parameter " + p->name->text
                    + " must be a statement name (3.3)");
            return BFormula::invalid(actual->span);
        }
        a.statements.checkJumpTarget(l, name, s, "an actual parameter", "4.5, 4.7");
        return BFormula::nameArg(l, Type::error(), actual->span);
    }
    if (auto* formalSub = symAs<SubroutineSymbol>(formal)) {
        const Name* name = nullptr;
        auto* actualSub = symAs<SubroutineSymbol>(plainName(actual, s, &name));
        if (actualSub == nullptr) {
            a.error(actual->span, "the actual parameter for the subroutine parameter " + p->name->text
                    + " must be the name of a subroutine (3.3)");
            return BFormula::invalid(actual->span);
        }
        a.ensureSignature(actualSub);
        std::optional<std::string> why = a.declarations.signatureDifference(formalSub, actualSub);
        if (why) {
            a.error(actual->span, "the parameters and result of " + actualSub->name + " must match those of the"
                    " formal parameter " + p->name->text + " exactly: " + *why + " (3.3, 3.0)");
            return BFormula::invalid(actual->span);
        }
        return BFormula::nameArg(actualSub, Type::error(), actual->span);
    }
    return a.formulas.bindSettled(actual, s);
}

const BFormula* Parameters::output(SubroutineSymbol::Param* p, const Formula* actual, Scope* s) {
    Symbol* formal = p->symbol;
    const Name* name = nullptr;
    auto* sub = symAs<SubroutineSymbol>(plainName(actual, s, &name));
    if (sub != nullptr && sub->function) {
        a.error(actual->span, "the function name " + sub->name + " may not be an actual output parameter (3.2)");
        return BFormula::invalid(actual->span);
    }
    const BFormula* target = a.statements.target(actual, s);
    if (target->type.isError()) {
        return target;
    }
    if (auto* item = symAs<ItemSymbol>(formal)) {
        const Types& types = a.types;
        const Type& at = target->type;
        bool back = types.implicitlyConvertible(item->type, at, false);
        bool forward = (p->binding && *p->binding == "BYRES") || types.implicitlyConvertible(at, item->type, false);
        if (!back || !forward) {
            a.error(actual->span, "the actual output parameter has type " + at.str() + ", which does not match the"
                    " formal parameter " + p->name->text + " of type " + item->type.str()
                    + " by implicit conversion (3.3, 7.0)");
            return BFormula::invalid(actual->span);
        }
        return target;
    }
    if (auto* t = symAs<TableSymbol>(formal)) {
        return table(t, target, actual);
    }
    if (auto* b = symAs<BlockSymbol>(formal)) {
        return block(b, target, actual);
    }
    return target;
}

const BFormula* Parameters::table(TableSymbol* formal, const BFormula* actual, const Formula* raw) {
    if (actual->type.isError()) {
        return actual;
    }
    if (!actual->type.isTable() || !a.types.equivalentTables(formal->shape, actual->type.table)) {
        a.error(raw->span, "the actual parameter must be a table equivalent in type to the formal table parameter "
                + formal->name + " (3.3, 7.0)");
        return BFormula::invalid(raw->span);
    }
    return actual;
}

const BFormula* Parameters::block(BlockSymbol* formal, const BFormula* actual, const Formula* raw) {
    if (actual->type.isError()) {
        return actual;
    }
    if (!actual->type.isBlock() || !a.types.equivalentBlocks(formal->shape, actual->type.block)) {
        a.error(raw->span, "the actual parameter must be a block whose components match those of the formal block"
                           " parameter " + formal->name + " (3.3)");
        return BFormula::invalid(raw->span);
    }
    return actual;
}

}  // namespace j73
