// The run-time library: the storage of the program, which pointers address.
#include <cstring>
#include <string>

#include "j73rt.h"
#include "rt_internal.h"
#include "rt_sys.h"

uint64_t* j73_mem = nullptr;

namespace {
const int64_t kWords = J73_STORAGE_WORDS;
const int64_t kHalf = kWords / 2;
int64_t g_stackTop = kWords;     // the word above the stack
int64_t g_stackBottom = kWords;  // the lowest word of the stack

bool valid(int64_t a) { return a > 0 && (a & 7) == 0 && (a >> 3) < kWords; }
}  // namespace

extern "C" {

void j73_storage(void) {
    j73_mem = static_cast<uint64_t*>(j73rt::sys::zeroMemory(static_cast<unsigned long long>(kWords) * 8));
    if (j73_mem == nullptr) {
        j73rt::fail(-1, nullptr, "the system does not provide the storage of the program ("
                + std::to_string(kWords) + " words)");
    }
}

void j73_reserve(int64_t first, int64_t words) {
    (void)words;
    if (first >= kHalf && first < g_stackTop) {
        g_stackTop = first;
        g_stackBottom = first;
    }
}

void j73_load(int64_t first, int64_t words, const uint64_t* contents) {
    std::memcpy(j73_mem + first, contents, static_cast<size_t>(words) * sizeof(uint64_t));
}

uint64_t* j73_push(int64_t words, int at) {
    int64_t first = g_stackBottom - words;
    if (first < kHalf) {
        j73rt::fail(at, nullptr, "the stack of the program needs more than " + std::to_string(g_stackTop - kHalf)
                + " words (too deep a recursion?)");
    }
    g_stackBottom = first;
    return j73_mem + first;
}

void j73_pop(uint64_t* first, int64_t words) {
    std::memset(first, 0, static_cast<size_t>(words) * sizeof(uint64_t));
    g_stackBottom = (first - j73_mem) + words;
}

void j73_fail_pointer(int64_t a, int at) {
    if (a == 0) {
        j73rt::fail(at, "6.1/C18", "a NULL pointer cannot be dereferenced (6.1)");
    }
    j73rt::fail(at, "6.1/C17", "the pointer value " + std::to_string(a) + " is not the address of a word of storage"
            " (6.1)");
}

int64_t j73_next_pointer(int64_t a, int64_t n, int at) {
    int64_t r = static_cast<int64_t>(static_cast<uint64_t>(a) + static_cast<uint64_t>(n) * 8);
    if (!valid(a) || (r != 0 && !valid(r))) {
        j73rt::fail(at, "6.3.2/C4", "NEXT(" + std::to_string(a) + ", " + std::to_string(n)
                + ") does not give the address of a word of storage (6.3.2)");
    }
    return r;
}

}  // extern "C"
