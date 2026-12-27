// The run-time library: the program as a whole, run-time errors, integers, tables and strings.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <string>
#include <vector>

#include "j73rt.h"
#include "rt_internal.h"
#include "support/bignum.h"

using j73::BigInt;

namespace {
const j73_site* g_sites = nullptr;

std::string where(int at) {
    if (g_sites == nullptr || at < 0) {
        return "";
    }
    const j73_site& s = g_sites[at];
    return std::string(s.file) + ":" + std::to_string(s.line) + ":" + std::to_string(s.column);
}

const char* constraintOfType(const char*) { return "5.1.1/C1"; }
}  // namespace

namespace j73rt {

void fail(int at, const char* constraint, const std::string& message) {
    finishUnits();
    std::string report = "run-time error";
    std::string w = where(at);
    if (!w.empty()) {
        report += " at " + w;
    }
    report += ": " + message;
    if (constraint != nullptr) {
        report += std::string(" [constraint ") + constraint + "]";
    }
    report += "\n";
    std::fwrite(report.data(), 1, report.size(), stderr);
    std::fflush(stderr);
    std::exit(70);
}

}  // namespace j73rt

extern "C" {

void j73_start(int argc, char** argv, const j73_site* sites) {
    g_sites = sites;
    j73rt::startUnits(argc, argv);
}

void j73_end(void) {
    j73rt::finishUnits();
    std::exit(0);
}

void j73_stop(int64_t code, int has, int at) {
    if (has && (code < 0 || code > 255)) {
        j73rt::fail(at, "4.9/C1", "the value " + std::to_string(code)
                + " of the STOP statement is outside MINSTOP .. MAXSTOP (0 .. 255) (4.9)");
    }
    j73rt::finishUnits();
    std::exit(has ? static_cast<int>(code) : 0);
}

int64_t j73_leaving = 0;

int64_t j73_activation(void) {
    static int64_t last = 0;
    return ++last;
}

void j73_fail_abort(void) {
    j73rt::finishUnits();
    const char* report = "ABORT: no active procedure call has an abort phrase (4.10)\n";
    std::fwrite(report, 1, std::strlen(report), stderr);
    std::fflush(stderr);
    std::exit(1);
}

void j73_fail(int at, const char* constraint, const char* message) { j73rt::fail(at, constraint, message); }

void j73_fail_recursive(const char* name, int function, int at) {
    j73rt::fail(at, function ? "3.2/C5" : "3.1/C3", std::string(name) + " is invoked recursively, but it"
            " is not declared REC (" + (function ? "3.2" : "3.1") + ")");
}

void j73_fail_no_result(const char* name, int at) {
    j73rt::fail(at, "3.2/C7", std::string("the function ") + name + " returns without a value assigned"
            " to its name (3.2)");
}

void j73_fail_int(char op, int64_t a, int64_t b, const char* type, int at) {
    BigInt x(a);
    BigInt y(b);
    BigInt v = op == '+' ? x + y : op == '-' ? x - y : op == '*' ? x * y : op == '/' ? x / y : op == 'N' ? -x : x.abs();
    j73rt::fail(at, constraintOfType(type), "the value " + v.str() + " is outside the range of " + type + " (5.1.1)");
}

static const char* typeName(int big) { return big ? "S 63" : "S 31"; }

static bool inRange(int64_t v, int big) { return big || (v >= -2147483648LL && v <= 2147483647LL); }

void j73_fail_divide(int mod, int at) {
    j73rt::fail(at, "5.1.1/C4", std::string("the right operand of ") + (mod ? "MOD" : "/") + " must be non-zero (5.1.1)");
}

int64_t j73_pow(int64_t a, int64_t b, int big, int at) {
    if (b >= 0 && b < 64) {
        // the usual case: the product stays within 64 bits
        int64_t r = 1;
        bool fits = true;
        for (int64_t i = 0; i < b && fits; i++) {
            int64_t s = static_cast<int64_t>(static_cast<uint64_t>(r) * static_cast<uint64_t>(a));
            fits = a == 0 || (s / a == r && !(a == -1 && r == INT64_MIN));
            r = s;
        }
        if (fits && inRange(r, big)) {
            return r;
        }
    }
    BigInt x(a);
    BigInt y(b);
    BigInt v;
    if (b == 0) {
        v = BigInt(1);
    } else if (b > 0) {
        if (x.abs() <= BigInt(1)) {
            v = a < 0 && (b & 1) == 0 ? BigInt(1) : x;
        } else if (y.bitLength() > 16) {
            j73rt::fail(at, "5.1.1/C1", "the value of " + x.str() + " ** " + y.str() + " is outside the range of "
                    + typeName(big) + " (5.1.1)");
        } else {
            v = x.pow(static_cast<int>(b));
        }
    } else {
        // 1 / (base ** abs(power)), truncated: zero unless the base is 1 or -1 (5.1.1)
        if (a == 0) {
            j73rt::fail(at, "5.1.1/C4", "zero raised to a negative power divides by zero (5.1.1)");
        }
        v = a == 1 ? BigInt(1) : a == -1 ? ((b & 1) != 0 ? BigInt(-1) : BigInt(1)) : BigInt(0);
    }
    BigInt lo = big ? BigInt(INT64_MIN) : BigInt(-2147483648LL);
    BigInt hi = big ? BigInt(INT64_MAX) : BigInt(2147483647LL);
    if (v < lo || v > hi) {
        j73rt::fail(at, "5.1.1/C1", "the value " + v.str() + " is outside the range of " + typeName(big) + " (5.1.1)");
    }
    return v.toLong();
}

void j73_fail_convert_int(int64_t v, const char* type, int at) {
    j73rt::fail(at, "7.0", "the value " + std::to_string(v) + " is not in the range of " + type
            + ", so the conversion is illegal (7.0)");
}

void j73_fail_index(int64_t v, const char* const* names, const char* where, int at) {
    std::string shown = names != nullptr ? std::string("V(") + names[v] + ")" : std::to_string(v);
    j73rt::fail(at, "6.1/C7", "the index " + shown + " is outside the bounds " + where);
}

uint8_t* j73_cget(const uint64_t* w, int64_t bit, int64_t n, uint8_t* dst) {
    for (int64_t k = 0; k < n; k++) {
        dst[k] = static_cast<uint8_t>(j73_get(w, bit + 8 * k, 8));
    }
    return dst;
}

void j73_cput(uint64_t* w, int64_t bit, int64_t n, const uint8_t* src, int64_t len) {
    for (int64_t k = 0; k < n; k++) {
        j73_put(w, bit + 8 * k, 8, k < len ? src[k] : ' ');
    }
}

J73_NORETURN void j73_fail_float_bits(uint64_t bits, int at) {
    char digits[17];
    std::snprintf(digits, sizeof digits, "%llx", static_cast<unsigned long long>(bits));
    j73rt::fail(at, nullptr, std::string("the bits ") + digits + " do not represent a floating value");
}

void j73_table_assign(uint64_t* to, int64_t bit, int64_t bits, const uint64_t* from, int64_t from_bit,
        int64_t from_bits) {
    // the value in pieces of up to 64 bits, the last bits first; read completely before any is stored
    std::vector<uint64_t> pieces;
    for (int64_t done = 0; done < bits; done += 64) {
        int width = static_cast<int>(std::min<int64_t>(64, bits - done));
        int64_t have = from_bits - done;  // the bits of the source that are left
        uint64_t v = 0;
        if (have > 0) {
            int take = static_cast<int>(std::min<int64_t>(width, have));
            v = j73_get(from, from_bit + have - take, take);
        }
        pieces.push_back(v);
    }
    size_t i = 0;
    for (int64_t done = 0; done < bits; done += 64, i++) {
        int width = static_cast<int>(std::min<int64_t>(64, bits - done));
        j73_put(to, bit + bits - done - width, width, pieces[i]);
    }
}

void j73_entry_assign(uint64_t* to, int64_t bit, int64_t step, const uint64_t* from, int64_t from_bit, int64_t from_step,
        int64_t words) {
    std::vector<uint64_t> entry;
    for (int64_t i = 0; i < words; i++) {
        entry.push_back(from[from_bit / 64 + i * from_step]);
    }
    for (int64_t i = 0; i < words; i++) {
        to[bit / 64 + i * step] = entry[static_cast<size_t>(i)];
    }
}

J73_NORETURN void j73_fail_substring(int64_t first, int64_t count, int64_t size, int bit, int variable, int at) {
    std::string section = variable ? "6.1" : bit ? "6.3.3" : "6.3.4";
    if (count <= 0) {
        const char* id = variable ? (bit ? "6.1/C11" : "6.1/C13") : (bit ? "6.3.3/C2" : "6.3.4/C2");
        j73rt::fail(at, id, "the length " + std::to_string(count) + " of the substring must be greater than zero ("
                + section + ")");
    }
    const char* id = variable ? (bit ? "6.1/C10" : "6.1/C12") : (bit ? "6.3.3/C1" : "6.3.4/C1");
    j73rt::fail(at, id, "the substring (" + std::to_string(first) + ", " + std::to_string(count)
            + ") lies beyond the bounds of the " + std::to_string(size) + "-" + (bit ? "bit" : "byte")
            + " string (" + section + ")");
}

}  // extern "C"
