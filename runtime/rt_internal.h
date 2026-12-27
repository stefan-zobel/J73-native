// What the parts of the run-time library share.
#pragma once

#include <string>

namespace j73rt {

/// Reports a run-time error at statement `at` and ends the program with status 70.
[[noreturn]] void fail(int at, const char* constraint, const std::string& message);
/// Prepares the units of J73IO.
void startUnits(int argc, char** argv);
/// Writes what the output units still hold.
void finishUnits();
/// Closes the open device of J73BUS at the end of the program.
void finishBus();

}  // namespace j73rt

#include "support/bignum.h"

namespace j73rt {

/// A fixed or floating value as messages show it.
std::string realText(const j73::BigDec& v);
/// Whether a value lies in the value set of the floating format with this many mantissa bits.
bool inFloatRange(const j73::BigDec& v, int digits);
/// The rounding of a round-or-truncate attribute: R, Z, N (nearest, ties to even), else toward
/// minus infinity.
j73::Rounding roundingOf(int64_t mode);

}  // namespace j73rt
