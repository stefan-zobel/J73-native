// The system layer of the run-time library.
#pragma once

namespace j73rt::sys {

/// Makes the standard streams byte streams: no translation of line ends.
void binaryStandardStreams();
/// The local date and time.
void localTime(int& year, int& month, int& day, int& hour, int& minute, int& second);
/// Memory of `bytes` zero bytes that takes room only where it is used, or null.
void* zeroMemory(unsigned long long bytes);

}  // namespace j73rt::sys
