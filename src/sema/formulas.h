// Resolves the names of formulas and determines their types and compile-time values.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "sema/machine.h"
#include "sema/model.h"

namespace j73 {

class Analyzer;

/// Resolves the names of formulas and determines their types and compile-time values (5, 6, 7,
/// 8.3). Formulas whose type depends on the context (real literals, ambiguous status constants)
/// keep a provisional type until coerce() or settle() gives them one.
class Formulas {
public:
    /// Where a formula is converted to a required type, with the constraint that applies.
    enum class Site { ASSIGNMENT, PRESET, PARAMETER, LOOP, CASE, INDEX, BOUND, RELATION, CONVERSION, CONSTANT_INDEX };

    explicit Formulas(Analyzer& analyzer);

    const BFormula* bind(const Formula* f, Scope* s);
    const BFormula* bindSettled(const Formula* f, Scope* s);
    const BFormula* settle(const BFormula* b, Scope* s);
    /// Whether a formula is a status constant whose type is not yet determined.
    static bool ambiguousStatus(const BFormula* b);
    const BFormula* coerce(const BFormula* b, const Type& target, char rounding, Site site, Scope* s);
    /// The number of fraction bits of the implemented precision of a fixed type (2.1.1.3).
    int fixedFraction(const Type& t) const { return ops.fixedFraction(t); }
    std::optional<BigInt> compileTimeInteger(const Formula* f, Scope* s, const std::string& what);
    std::optional<int> compileTimeInt(const Formula* f, Scope* s, const std::string& what);
    bool requireCompileTime(const BFormula* b, const std::string& what);
    const BFormula* ref(const formula::Ref* r, Scope* s, bool target);
    std::optional<std::vector<const BFormula*>> subscript(const std::vector<const Formula*>& indices,
            TableShape* shape, const std::string& name, const Span& span, Scope* s, bool constantTable);
    static bool isWithin(Scope* s, SubroutineSymbol* sub);
    static char roundingOf(const BFormula* b);
    bool validFixed(const Type& t) const;
    /// Compares two compile-time values of the same class, if they can be compared.
    static std::optional<int> compare(const Value& x, const Value& y);
    const BFormula* explicitConversion(const Type& target, char rounding, const Formula* argument, const Span& span,
            Scope* s);
    Value convertValue(const Value& v, const Type& from, const Type& to, char rounding, const Span& span,
            bool implicit);
    const BFormula* substringVariable(const formula::Intrinsic* f, Scope* s);
    const ValueOps& valueOps() const { return ops; }

private:
    const BFormula* invalid(const Span& span, const std::string& message);
    static std::string notConvertible(const Type& from, const Type& to, Site site);
    const BFormula* literalTo(const BFormula* b, const Type& target, char rounding, Site site);
    const BFormula* integerLiteral(const formula::IntegerLiteral* l);
    const BFormula* bitLiteral(const formula::BitLiteral* l);
    const BFormula* letter(const formula::Letter* l);
    const BFormula* itemRef(const formula::Ref* r, ItemSymbol* item, Scope* s);
    const BFormula* blockPointer(const formula::Ref* r, BlockShape* block, const std::string& name, Scope* s,
            const std::string& section);
    const BFormula* pointerOperand(const Formula* f, Scope* s);
    const BFormula* tableRef(const formula::Ref* r, TableSymbol* table, Scope* s);
    const BFormula* tableItemRef(const formula::Ref* r, TableItemSymbol* item, Scope* s);
    const BFormula* subroutineRef(const formula::Ref* r, SubroutineSymbol* sub, Scope* s, bool target);
    const BFormula* machineSpecificCall(const formula::Ref* r, SubroutineSymbol* sub, Scope* s);
    const BFormula* typeNameConversion(const formula::Ref* r, TypeNameSymbol* t, Scope* s);
    const BFormula* dereference(const formula::Dereference* d, Scope* s);
    const BFormula* unary(const formula::Unary* u, Scope* s);
    const BFormula* binary(const formula::Binary* f, Scope* s);
    void resolveLiterals(const BFormula*& l, const BFormula*& r, Scope* s);
    const BFormula* arithmetic(TokenKind op, const BFormula* l, const BFormula* r, const formula::Binary* f, Scope* s,
            bool inConversion);
    const BFormula* fixedQuotient(const BFormula* l, const BFormula* r, const formula::Binary* f, bool inConversion);
    const BFormula* checkedInteger(const BFormula* b);
    Value floatValue(TokenKind op, const BFormula* l, const BFormula* r, const Type& t, const Span& span);
    const BFormula* checkedFloat(const BFormula* b);
    Value fixedValue(TokenKind op, const BFormula* l, const BFormula* r, const Type& t);
    const BFormula* checkedFixed(const BFormula* b, bool operandOfConversion);
    const BFormula* relational(TokenKind op, const BFormula* l, const BFormula* r, const formula::Binary* f, Scope* s);
    const BFormula* trySettleStatus(const BFormula* b, Scope* s);
    const BFormula* logical(TokenKind op, const BFormula* l, const BFormula* r, const formula::Binary* f, Scope* s);
    const BFormula* conversion(const formula::Conversion* c, Scope* s);
    std::optional<std::string> explicitProblem(const Type& from, const Type& to);
    const BFormula* rep(const formula::Conversion* c, Scope* s);
    const BFormula* intrinsic(const formula::Intrinsic* f, Scope* s);
    const BFormula* loc(const formula::Intrinsic* f, Scope* s);
    const BFormula* next(const formula::Intrinsic* f, Scope* s);
    const BFormula* substring(const formula::Intrinsic* f, Scope* s, bool bit);
    const BFormula* substringTail(const formula::Intrinsic* f, const BFormula* x, Scope* s, bool bit, bool variable);
    const BFormula* shift(const formula::Intrinsic* f, Scope* s);
    const BFormula* abs(const formula::Intrinsic* f, Scope* s);
    const BFormula* sgn(const formula::Intrinsic* f, Scope* s);
    Symbol* nameArgument(const Formula* f, Scope* s);
    const BFormula* size(const formula::Intrinsic* f, Scope* s);
    TableShape* tableArgument(const Formula* arg, Scope* s, const std::string& fn, const std::string& section);
    const BFormula* bounds(const formula::Intrinsic* f, Scope* s);
    const BFormula* nwdsen(const formula::Intrinsic* f, Scope* s);
    const BFormula* nent(const formula::Intrinsic* f, Scope* s);
    const BFormula* starTable(const Formula* arg, Scope* s);
    const BFormula* statusInverse(const formula::Intrinsic* f, Scope* s);
    static bool isMachineParameter(const std::string& key);
    const BFormula* machineParameter(const formula::Ref* r, Scope* s);

    Analyzer& a;
    const Machine& m;
    const Types& types;
    ValueOps ops;
};

}  // namespace j73
