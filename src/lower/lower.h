// Translates an analyzed program into the intermediate representation.
#pragma once

#include <string>

#include "ir/ir.h"
#include "sema/analyzer.h"

namespace j73 {

/// What the back end cannot translate yet.
struct Unsupported {
    Span span;
    std::string what;
};

/// The intermediate representation of a complete program. `sourcePath` is the path of the first
/// source file as the debugger shall see it. Throws Unsupported.
ir::Module* lowerProgram(Analyzer& analyzer, const Analysis& analysis, const std::string& sourcePath);

}  // namespace j73
