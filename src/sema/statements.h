// Analyzes statements (1589C 4).
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "sema/model.h"

namespace j73 {

class Analyzer;
class Formulas;

class Statements {
public:
    explicit Statements(Analyzer& analyzer);

    void collectLabels(const std::vector<const Stmt*>& statements, const NameList& endLabels, Scope* s);
    std::vector<const BStmt*> statements(const std::vector<const Stmt*>& statements, Scope* s);
    const BStmt* statement(const Stmt* st, Scope* s);
    const BFormula* condition(const Formula* c, Scope* s, const std::string& where, const std::string& section);
    const BFormula* target(const Formula* t, Scope* s);
    void checkJumpTarget(LabelSymbol* l, const Name* n, Scope* s, const std::string& what,
            const std::string& sections);
    /// Clears the loop state between routines.
    void reset();

private:
    void collect(const Stmt* st, std::vector<const Stmt*>& chain, Scope* s);
    void label(const Name* n, const std::vector<const Stmt*>& chain, Scope* s);
    std::vector<LabelSymbol*> labels(const NameList& names, Scope* s);
    const BStmt* assignment(const stmt::Assignment* x, const std::vector<LabelSymbol*>& ls, Scope* s);
    const BStmt* forLoop(const stmt::For* x, const std::vector<LabelSymbol*>& ls, Scope* s);
    const BFormula* byFormula(const Formula* by, const Type& control, Scope* s);
    const BStmt* caseStatement(const stmt::Case* x, const std::vector<LabelSymbol*>& ls, Scope* s);
    std::optional<BStmt::CaseRange> caseIndex(const stmt::CaseIndex* ci, const Type& st, Scope* s,
            std::vector<std::pair<long long, long long>>& ranges, std::vector<Value>& singles);
    const BStmt* call(const stmt::Call* x, const std::vector<LabelSymbol*>& ls, Scope* s);
    LabelSymbol* jumpTarget(const Name* n, Scope* s, const std::string& what);

    Analyzer& a;
    Formulas& f;
    /// The loop statements enclosing the current statement within the current routine, outermost first.
    std::vector<const Stmt*> loops_;
    /// The control variables of the enclosing loops.
    std::vector<ItemSymbol*> controlVariables_;
};

}  // namespace j73
