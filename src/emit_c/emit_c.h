// Writes a module of the intermediate representation as a C program.
#pragma once

#include <string>

#include "ir/ir.h"

namespace j73 {

/// The C program for a module. `lines` adds #line directives, so that a debugger shows the J73
/// source.
std::string emitC(const ir::Module& m, bool lines);

}  // namespace j73
