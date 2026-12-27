// The run-time library: bit strings, floating values, fixed values, the mathematical functions.
#include <cmath>
#include <cstring>
#include <string>

#include "j73rt.h"
#include "rt_internal.h"
#include "support/bignum.h"

using j73::BigDec;
using j73::BigInt;
using j73::Rounding;

// A 128-bit integer for intermediate results; GCC and Clang provide it on 64-bit targets.
__extension__ typedef __int128 int128;

namespace j73rt {

std::string realText(const BigDec& value) {
    BigDec v = value.stripTrailingZeros();
    return v.scale() <= 0 ? v.setScale(1).plain() : v.plain();
}

bool inFloatRange(const BigDec& v, int digits) {
    if (v.signum() == 0) {
        return true;
    }
    int emin = digits <= 24 ? -125 : -1021;
    int emax = digits <= 24 ? 128 : 1024;
    BigDec a = v.abs();
    return a >= j73::pow2(emin - 1) && a <= (BigDec(1) - j73::pow2(-digits)) * j73::pow2(emax);
}

Rounding roundingOf(int64_t mode) {
    return mode == 'R' ? Rounding::HalfUp : mode == 'Z' ? Rounding::Down : mode == 'N' ? Rounding::HalfEven
                                                                                       : Rounding::Floor;
}

}  // namespace j73rt

namespace {

using j73rt::fail;
using j73rt::realText;
using j73rt::roundingOf;

std::string bitsText(uint64_t v, int64_t size) {
    std::string s = "1B'";
    for (int64_t i = size - 1; i >= 0; i--) {
        s += i < 64 && ((v >> i) & 1) != 0 ? '1' : '0';
    }
    return s + "'";
}

BigDec fixedValue(int64_t units, int64_t frac) { return BigDec(BigInt(units)) * j73::pow2(-static_cast<int>(frac)); }

// The value rounded to the mantissa of the format; fails if it lies outside the range of the type.
double rounded(const BigDec& exact, int64_t digits, Rounding mode, const char* constraint, const char* what,
        const char* section, const char* type, int at) {
    BigDec r = j73::roundBinary(exact, static_cast<int>(digits), mode);
    if (!j73rt::inFloatRange(r, static_cast<int>(digits))) {
        fail(at, constraint, "the value " + realText(r) + " " + what + " " + type + " (" + section + ")");
    }
    return r.toDouble();
}

double formulaResult(const BigDec& exact, int64_t digits, const char* type, int at) {
    return rounded(exact, digits, Rounding::HalfEven, "5.1.2/C1", "is outside the range of", "5.1.2", type, at);
}

// Whether the result of an operation of the machine is the value the standard asks for: finite
// and clearly a normalized number.
bool plain(double r, int64_t digits) {
    double a = std::fabs(r);
    return std::isfinite(r) && a > (digits <= 24 ? 1.17549435e-38 * 2 : 2.2250738585072014e-308 * 2);
}

[[noreturn]] void wide(int at) {
    fail(at, nullptr, "a fixed value needs more than 63 bits; this implementation does not hold it");
}

int128 shifted(int64_t v, int64_t shift) { return static_cast<int128>(v) * (static_cast<int128>(1) << shift); }

int64_t narrow(int128 v, int at) {
    if (v > INT64_MAX || v < INT64_MIN) {
        wide(at);
    }
    return static_cast<int64_t>(v);
}

// The quotient of two integers rounded in the mode of a round-or-truncate attribute.
BigInt divide(const BigInt& n, const BigInt& d, int64_t mode) { return j73::divideRounded(n, d, roundingOf(mode)); }

// An exact value brought from `from` to `to` fraction bits; dropped bits are rounded in the mode.
int128 scaled(int128 v, int64_t from, int64_t to, int64_t mode) {
    if (to >= from) {
        return v * (static_cast<int128>(1) << (to - from));
    }
    int64_t drop = from - to;
    if (drop > 125) {
        // below half a unit of the target
        return v == 0 || mode == 'R' || (mode == 'Z' && v < 0) ? 0 : v < 0 ? -1 : 0;
    }
    int128 unit = static_cast<int128>(1) << drop;
    int128 q = v >> drop;  // toward minus infinity
    int128 rem = v - q * unit;
    if (rem == 0) {
        return q;
    }
    if (mode == 'R') {
        // half up: a tie goes away from zero
        int128 half = unit >> 1;
        return rem > half || (rem == half && v > 0) ? q + 1 : q;
    }
    return mode == 'Z' && v < 0 ? q + 1 : q;
}

[[noreturn]] void outOfRange(const BigInt& units, int64_t frac, int64_t kind, const char* type, int at) {
    std::string shown = realText(BigDec(units) * j73::pow2(-static_cast<int>(frac)));
    if (kind == 0) {
        fail(at, "5.1.3/C1", "the value " + shown + " is outside the range of " + type + " (5.1.3)");
    } else if (kind == 1) {
        fail(at, "7.0", "the value " + shown + " is not in the range of " + type + " (7.0)");
    }
    fail(at, "7.0", "the converted value " + shown + " is outside the range of " + type + " (7.0)");
}

BigInt bigOf(int128 v) {
    int64_t low = static_cast<int64_t>(v & 0xFFFFFFFF);
    int64_t middle = static_cast<int64_t>((v >> 32) & 0xFFFFFFFF);
    return BigInt(static_cast<int64_t>(v >> 64)).shiftLeft(64) + BigInt(middle).shiftLeft(32) + BigInt(low);
}

// Checks -2**scale <= units / 2**frac <= 2**scale - 2**-rangeFrac; the 64 bits of the result.
int64_t checkedBig(const BigInt& units, int64_t frac, int64_t scale, int64_t rangeFrac, int64_t kind,
        const char* type, int at) {
    BigDec x = BigDec(units) * j73::pow2(-static_cast<int>(frac));
    BigDec limit = j73::pow2(static_cast<int>(scale));
    if (x < -limit || x > limit - j73::pow2(-static_cast<int>(rangeFrac))) {
        outOfRange(units, frac, kind, type, at);
    }
    if (!units.fitsLong()) {
        wide(at);
    }
    return units.toLong();
}

void checkRange(int128 v, int64_t frac, int64_t scale, int64_t rangeFrac, int64_t kind, const char* type, int at) {
    if (scale + frac >= 0 && scale + frac < 126 && frac >= rangeFrac) {
        int128 limit = static_cast<int128>(1) << (scale + frac);
        if (v < -limit || v > limit - (static_cast<int128>(1) << (frac - rangeFrac))) {
            outOfRange(bigOf(v), frac, kind, type, at);
        }
        return;
    }
    BigDec x = BigDec(bigOf(v)) * j73::pow2(-static_cast<int>(frac));
    BigDec limit = j73::pow2(static_cast<int>(scale));
    if (x < -limit || x > limit - j73::pow2(-static_cast<int>(rangeFrac))) {
        outOfRange(bigOf(v), frac, kind, type, at);
    }
}

// The integer a field holds: the value must fit the field without its sign bit.
int64_t field(int128 r, int64_t frac, int64_t width, const char* type, int at) {
    int128 magnitude = r < 0 ? ~r : r;
    if ((magnitude >> (width - 1)) != 0) {
        fail(at, "7.0", "the value " + realText(BigDec(bigOf(r)) * j73::pow2(-static_cast<int>(frac)))
                + " is not in the range of " + type + " (7.0)");
    }
    return static_cast<int64_t>(r);
}

}  // namespace

extern "C" {

void j73_fail_index_star(int64_t v, int64_t count, const char* where, int at) {
    fail(at, "6.1/C7", "the index " + std::to_string(v) + " is outside the bounds 0:" + std::to_string(count - 1) + where);
}

uint64_t j73_shift_checked(uint64_t x, int64_t n, int64_t size, int left, int at) {
    if (n < 0 || n > 1048576) {
        fail(at, "6.3.5/C1", "the shift count " + std::to_string(n) + " must be non-negative and at most MAXBITS (6.3.5)");
    }
    if (n >= 64) {
        return 0;
    }
    return left ? (x << n) & j73_mask(size) : x >> n;
}

int64_t j73_bits_to_status(uint64_t bits, int64_t size, int64_t count, const char* type, int at) {
    if (bits >= static_cast<uint64_t>(count)) {
        fail(at, "7.0", "the bit string " + bitsText(bits, size) + " is not the representation of a status"
                " constant of " + type + " (7.0)");
    }
    return static_cast<int64_t>(bits);
}

int64_t j73_next_status(int64_t v, int64_t n, int64_t count, const char* const* names, int at) {
    int128 j = static_cast<int128>(v) + n;
    if (v < 0 || v >= count || j < 0 || j >= count) {
        std::string shown = v >= 0 && v < count ? std::string("V(") + names[v] + ")" : "V(null)";
        fail(at, "6.3.2/C3", "NEXT(" + shown + ", " + std::to_string(n) + ") lies outside the status list (6.3.2)");
    }
    return static_cast<int64_t>(j);
}

void j73_fail_step(int64_t v, int64_t by, const char* type, int at) {
    fail(at, "7.0", "the value " + (BigInt(v) + BigInt(by)).str() + " is not in the range of " + type
            + ", so the conversion is illegal (7.0)");
}

[[noreturn]] static void failCase(const std::string& shown, int at) {
    fail(at, "4.4/C2", "the case selector has the value " + shown + ", which no case index represents,"
            " and there is no default option (4.4)");
}

void j73_fail_case(int64_t v, const char* const* names, int at) {
    failCase(names != nullptr ? std::string("V(") + names[v] + ")" : std::to_string(v), at);
}

void j73_fail_case_bits(uint64_t v, int64_t size, int at) { failCase(bitsText(v, size), at); }

void j73_fail_case_chars(const uint8_t* p, int64_t len, int64_t size, int at) {
    std::string s(reinterpret_cast<const char*>(p), static_cast<size_t>(len < size ? len : size));
    s.resize(static_cast<size_t>(size), ' ');
    std::string shown = "'";
    for (char c : s) {
        shown += c;
        if (c == '\'') {
            shown += c;
        }
    }
    failCase(shown + "'", at);
}

// ---------------------------------------------------------------- floating values

double j73_f_op_exact(int64_t op, double x, double y, int64_t digits, const char* type, int at) {
    bool single = digits <= 24;
    double r;
    switch (op) {
        case '+':
            r = single ? static_cast<double>(static_cast<float>(x) + static_cast<float>(y)) : x + y;
            if (plain(r, digits) || (r == 0 && x == -y)) {
                return r;
            }
            return formulaResult(BigDec::fromDouble(x) + BigDec::fromDouble(y), digits, type, at);
        case '-':
            r = single ? static_cast<double>(static_cast<float>(x) - static_cast<float>(y)) : x - y;
            if (plain(r, digits) || (r == 0 && x == y)) {
                return r;
            }
            return formulaResult(BigDec::fromDouble(x) - BigDec::fromDouble(y), digits, type, at);
        case '*':
            r = single ? static_cast<double>(static_cast<float>(x) * static_cast<float>(y)) : x * y;
            if (plain(r, digits) || (r == 0 && (x == 0 || y == 0))) {
                return r + 0.0;
            }
            return formulaResult(BigDec::fromDouble(x) * BigDec::fromDouble(y), digits, type, at);
        case '/': {
            if (y == 0) {
                fail(at, "5.1.2/C7", "the divisor must be non-zero (5.1.2)");
            }
            r = single ? static_cast<double>(static_cast<float>(x) / static_cast<float>(y)) : x / y;
            if (plain(r, digits) || (r == 0 && x == 0)) {
                return r + 0.0;
            }
            BigDec q = BigDec::fromDouble(x).divide(BigDec::fromDouble(y), static_cast<int>(digits) + 40, Rounding::HalfUp);
            return formulaResult(q, digits, type, at);
        }
        default: {
            if (x < 0) {
                fail(at, "5.1.2/C4", "the base of a floating exponentiation with a floating power must not be negative"
                        " (5.1.2)");
            }
            double d = std::pow(x, y);
            if (std::isnan(d) || std::isinf(d) || (d == 0 && x != 0)) {
                // zero is the power of zero only: any other base gives a value too small for a double
                fail(at, "5.1.2/C1", "the value of " + realText(BigDec::fromDouble(x)) + " ** "
                        + realText(BigDec::fromDouble(y)) + " is outside the range of " + type + " (5.1.2)");
            }
            return formulaResult(BigDec::fromDouble(d), digits, type, at);
        }
    }
}

double j73_f_powi(double x, int64_t n, int64_t digits, const char* type, int at) {
    BigInt power(n);
    if (power.abs().bitLength() > 16) {
        fail(at, "5.1.2/C1", "the value of " + realText(BigDec::fromDouble(x)) + " ** " + power.str()
                + " is outside the range of " + type + " (5.1.2)");
    }
    BigDec p = BigDec::fromDouble(x).abs().pow(static_cast<int>(n < 0 ? -n : n));
    if (n < 0) {
        if (p.signum() == 0) {
            fail(at, "5.1.2/C7", "zero raised to a negative power divides by zero (5.1.2)");
        }
        p = BigDec(1).divide(p, static_cast<int>(digits) + 40, Rounding::HalfUp);
    }
    return formulaResult(x < 0 && (n & 1) != 0 ? -p : p, digits, type, at);
}

double j73_f_round(double x, int64_t digits, int64_t mode, const char* type, int at) {
    // A value the format holds exactly is its own rounding in every mode.
    if (plain(x, digits) && (digits > 24 || static_cast<double>(static_cast<float>(x)) == x)) {
        return x;
    }
    return rounded(BigDec::fromDouble(x), digits, roundingOf(mode), "7.0", "is not in the range of", "7.0", type, at);
}

double j73_int_to_f_exact(int64_t v, int64_t digits, int64_t mode, const char* type, int at) {
    if (mode == 'N' && digits > 24) {
        return static_cast<double>(v);
    }
    return rounded(BigDec(BigInt(v)), digits, roundingOf(mode), "7.0", "is not in the range of", "7.0", type, at);
}

int64_t j73_f_to_int(double x, int64_t mode, int64_t lo, int64_t hi, const char* type, int at) {
    // Below 2**62 the rounding to an integer is exact in a double and the result fits an int64_t.
    if (std::fabs(x) < 4611686018427387904.0) {
        double d = mode == 'R' ? std::round(x) : mode == 'Z' ? std::trunc(x) : mode == 'N' ? std::nearbyint(x)
                                                                                           : std::floor(x);
        int64_t r = static_cast<int64_t>(d);
        if (r >= lo && r <= hi) {
            return r;
        }
    }
    BigInt r = BigDec::fromDouble(x).setScale(0, roundingOf(mode)).toBigInt();
    if (r < BigInt(lo) || r > BigInt(hi)) {
        fail(at, "7.0", "the value " + r.str() + " is not in the range of " + type + ", so the conversion is illegal (7.0)");
    }
    return r.toLong();
}

// The result d of a function; tooSmall tells that it is zero only because it is too small for a double.
static double mathResult(double d, bool tooSmall, const char* name, int64_t digits, const char* type, int at) {
    if (std::isnan(d) || std::isinf(d) || tooSmall) {
        fail(at, nullptr, std::string("the result of ") + name + " is not a floating value");
    }
    // A double is its own rounding to 53 bits, and the conversion to float rounds to 24 bits to
    // the nearest, ties to even: the same value the exact computation below gives.
    double same = digits <= 24 ? static_cast<double>(static_cast<float>(d)) : d;
    if (plain(same, digits) || d == 0) {
        return same;
    }
    return formulaResult(BigDec::fromDouble(d), digits, type, at);
}

[[noreturn]] static void domain(const char* name, const char* why, int at) {
    fail(at, nullptr, std::string(name) + ": " + why + " (docs/runtime-io.md)");
}

double j73_math(const char* name, double x, int64_t digits, const char* type, int at) {
    std::string_view n = name;
    double r;
    if (n == "SQRT") {
        if (x < 0) {
            domain(name, "the argument is negative", at);
        }
        r = std::sqrt(x);
    } else if (n == "SIN") {
        r = std::sin(x);
    } else if (n == "COS") {
        r = std::cos(x);
    } else if (n == "TAN") {
        r = std::tan(x);
    } else if (n == "ARCSIN" || n == "ARCCOS") {
        if (std::fabs(x) > 1) {
            domain(name, "the argument lies outside -1 .. 1", at);
        }
        r = n == "ARCSIN" ? std::asin(x) : std::acos(x);
    } else if (n == "ARCTAN") {
        r = std::atan(x);
    } else if (n == "EXP") {
        r = std::exp(x);
    } else {
        if (x <= 0) {
            domain(name, "the argument is not positive", at);
        }
        r = n == "LN" ? std::log(x) : std::log10(x);
    }
    // EXP is never zero
    return mathResult(r, r == 0 && n == "EXP", name, digits, type, at);
}

double j73_math2(const char* name, double y, double x, int64_t digits, const char* type, int at) {
    if (y == 0 && x == 0) {
        domain(name, "both arguments are zero", at);
    }
    double r = std::atan2(y, x);
    return mathResult(r, r == 0 && y != 0, name, digits, type, at);
}

int64_t j73_floor(double x, int64_t ceiling, int at) {
    BigDec v = BigDec::fromDouble(x);
    BigInt r = v.setScale(0, Rounding::Floor).toBigInt();
    if (ceiling && !v.isInteger()) {
        r = r + BigInt(1);
    }
    if (!r.fitsLong()) {
        fail(at, "5.1.1/C1", "the value " + r.str() + " is outside the range of S 63 (5.1.1)");
    }
    return r.toLong();
}

// ---------------------------------------------------------------- fixed values

int64_t j73_fx_scale(int64_t v, int64_t from, int64_t to, int64_t mode, int at) {
    if (to - from > 126) {
        wide(at);
    }
    return narrow(scaled(v, from, to, mode), at);
}

int64_t j73_fx_range(int64_t v, int64_t frac, int64_t scale, int64_t rangeFrac, int64_t kind, const char* type,
        int at) {
    checkRange(v, frac, scale, rangeFrac, kind, type, at);
    return v;
}

int64_t j73_fx_conv(int64_t v, int64_t from, int64_t to, int64_t mode, int64_t scale, int64_t rangeFrac,
        int64_t kind, const char* type, int at) {
    if (to - from > 62) {
        BigInt units = BigInt(v).shiftLeft(static_cast<int>(to - from));
        return checkedBig(units, to, scale, rangeFrac, kind, type, at);
    }
    int128 r = scaled(v, from, to, mode);
    checkRange(r, to, scale, rangeFrac, kind, type, at);
    return narrow(r, at);
}

int64_t j73_fx_arith(int64_t op, int64_t a, int64_t fa, int64_t b, int64_t fb, int64_t to, int64_t mode,
        int64_t scale, int64_t rangeFrac, int64_t kind, const char* type, int at) {
    int64_t frac = op == '*' ? fa + fb : fa > fb ? fa : fb;
    if (to - frac > 0 || (op != '*' && (frac - fa > 62 || frac - fb > 62))) {
        // more fraction bits than the operands have: exact numbers of any size
        BigInt x = op == '*' ? BigInt(a) : BigInt(a).shiftLeft(static_cast<int>(frac - fa));
        BigInt y = op == '*' ? BigInt(b) : BigInt(b).shiftLeft(static_cast<int>(frac - fb));
        BigInt r = op == '*' ? x * y : op == '+' ? x + y : x - y;
        r = to >= frac ? r.shiftLeft(static_cast<int>(to - frac))
                : divide(r, BigInt(1).shiftLeft(static_cast<int>(frac - to)), mode);
        return checkedBig(r, to, scale, rangeFrac, kind, type, at);
    }
    int128 r;
    if (op == '*') {
        r = static_cast<int128>(a) * b;
    } else {
        int128 x = shifted(a, frac - fa);
        int128 y = shifted(b, frac - fb);
        r = op == '+' ? x + y : x - y;
    }
    r = scaled(r, frac, to, mode);
    checkRange(r, to, scale, rangeFrac, kind, type, at);
    return narrow(r, at);
}

int64_t j73_fx_field(int64_t v, int64_t from, int64_t to, int64_t mode, int64_t width, const char* type, int at) {
    if (to - from > 62 && v != 0) {
        fail(at, "7.0", "the value " + realText(fixedValue(v, from)) + " is not in the range of " + type + " (7.0)");
    }
    return field(v == 0 ? 0 : scaled(v, from, to, mode), to, width, type, at);
}

int64_t j73_fx_mul_to_int(int64_t a, int64_t fa, int64_t b, int64_t fb, int64_t mode, int64_t scale, int64_t rangeFrac,
        const char* type, int at) {
    int128 r = static_cast<int128>(a) * b;
    checkRange(r, fa + fb, scale, rangeFrac, 0, type, at);
    return narrow(scaled(r, fa + fb, 0, mode), at);
}

double j73_fx_mul_to_f(int64_t a, int64_t fa, int64_t b, int64_t fb, int64_t scale, int64_t rangeFrac, const char* type,
        int64_t digits, int64_t mode, const char* toType, int at) {
    int128 r = static_cast<int128>(a) * b;
    checkRange(r, fa + fb, scale, rangeFrac, 0, type, at);
    BigDec exact = BigDec(bigOf(r)) * j73::pow2(-static_cast<int>(fa + fb));
    return rounded(exact, digits, roundingOf(mode), "7.0", "is not in the range of", "7.0", toType, at);
}

int64_t j73_fx_mul_field(int64_t a, int64_t fa, int64_t b, int64_t fb, int64_t scale, int64_t rangeFrac,
        const char* type, int64_t toScale, int64_t toRangeFrac, const char* toType, int64_t to, int64_t mode,
        int64_t width, const char* fieldType, int at) {
    int64_t frac = fa + fb;
    int128 r = static_cast<int128>(a) * b;
    checkRange(r, frac, scale, rangeFrac, 0, type, at);
    if (*toType != '\0') {
        checkRange(r, frac, toScale, toRangeFrac, 1, toType, at);
    }
    if (to > frac) {
        // the product needs fewer bits than the field holds: it fits 64 bits
        return j73_fx_field(narrow(r, at), frac, to, mode, width, fieldType, at);
    }
    return field(scaled(r, frac, to, mode), to, width, fieldType, at);
}

int64_t j73_fx_div(int64_t x, int64_t from, int64_t y, int64_t to, int at) {
    if (y == 0) {
        fail(at, "5.1.3/C5", "the divisor must be non-zero (5.1.3)");
    }
    BigInt n(x);
    BigInt d(y);
    if (to >= from) {
        n = n.shiftLeft(static_cast<int>(to - from));
    } else {
        d = d.shiftLeft(static_cast<int>(from - to));
    }
    BigInt q = n / d;  // toward zero
    if (!q.fitsLong()) {
        wide(at);
    }
    return q.toLong();
}

int64_t j73_fx_quot(int64_t x, int64_t fx, int64_t y, int64_t fy, int64_t to, int64_t mode, int64_t scale,
        int64_t rangeFrac, int64_t kind, const char* type, int at) {
    if (y == 0) {
        fail(at, "5.1.3/C5", "the divisor must be non-zero (5.1.3)");
    }
    // (x / 2**fx) / (y / 2**fy) * 2**to
    int64_t shift = to + fy - fx;
    BigInt n(x);
    BigInt d(y);
    if (shift >= 0) {
        n = n.shiftLeft(static_cast<int>(shift));
    } else {
        d = d.shiftLeft(static_cast<int>(-shift));
    }
    return checkedBig(divide(n, d, mode), to, scale, rangeFrac, kind, type, at);
}

int64_t j73_fx_cmp(int64_t a, int64_t fa, int64_t b, int64_t fb) {
    int64_t common = fa > fb ? fa : fb;
    if (common - fa > 62 || common - fb > 62) {
        return fixedValue(a, fa).compare(fixedValue(b, fb));
    }
    int128 x = shifted(a, common - fa);
    int128 y = shifted(b, common - fb);
    return x < y ? -1 : x > y ? 1 : 0;
}

int64_t j73_fx_to_int(int64_t v, int64_t frac, int64_t mode) { return j73_fx_scale(v, frac, 0, mode, -1); }

double j73_fx_to_f(int64_t v, int64_t frac, int64_t digits, int64_t mode, const char* type, int at) {
    return rounded(fixedValue(v, frac), digits, roundingOf(mode), "7.0", "is not in the range of", "7.0", type, at);
}

int64_t j73_f_to_fx(double x, int64_t to, int64_t mode, int64_t scale, int64_t rangeFrac, const char* type, int at) {
    BigDec exact = BigDec::fromDouble(x);
    BigInt units = (exact * j73::pow2(static_cast<int>(to))).setScale(0, roundingOf(mode)).toBigInt();
    BigDec r = BigDec(units) * j73::pow2(-static_cast<int>(to));
    if (r < -j73::pow2(static_cast<int>(scale))
            || r > j73::pow2(static_cast<int>(scale)) - j73::pow2(-static_cast<int>(rangeFrac))) {
        fail(at, "7.0", "the value " + realText(r) + " is not in the range of " + type + " (7.0)");
    }
    return units.toLong();
}

}  // extern "C"
