// Matches actual parameters with formal parameters (1589C 3.3, 4.5, 6.3).
#pragma once

#include <optional>
#include <vector>

#include "sema/model.h"

namespace j73 {

class Analyzer;

class Parameters {
public:
    struct Bound {
        std::vector<const BFormula*> inputs;
        std::vector<const BFormula*> outputs;
    };

    explicit Parameters(Analyzer& analyzer) : a(analyzer) {}

    /// Binds the actual parameters of a call; nothing after reporting an error.
    std::optional<Bound> bind(SubroutineSymbol* sub, const std::vector<const Formula*>& ins,
            const std::vector<const Formula*>& outs, const Span& span, Scope* s);

private:
    const BFormula* input(SubroutineSymbol::Param* p, const Formula* actual, Scope* s);
    const BFormula* output(SubroutineSymbol::Param* p, const Formula* actual, Scope* s);
    const BFormula* table(TableSymbol* formal, const BFormula* actual, const Formula* raw);
    const BFormula* block(BlockSymbol* formal, const BFormula* actual, const Formula* raw);

    Analyzer& a;
};

}  // namespace j73
