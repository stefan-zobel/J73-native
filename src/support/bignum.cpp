#include "support/bignum.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace j73 {

namespace {
using Mag = std::vector<uint32_t>;

void trimMag(Mag& m) {
    while (!m.empty() && m.back() == 0) {
        m.pop_back();
    }
}

int bitsOf(const Mag& m) {
    if (m.empty()) {
        return 0;
    }
    uint32_t top = m.back();
    int n = 0;
    while (top != 0) {
        n++;
        top >>= 1;
    }
    return static_cast<int>(m.size() - 1) * 32 + n;
}

Mag shiftLeftMag(const Mag& m, int n) {
    if (m.empty()) {
        return m;
    }
    int limbs = n / 32;
    int bits = n % 32;
    Mag r(limbs, 0);
    uint32_t carry = 0;
    for (uint32_t v : m) {
        r.push_back(bits == 0 ? v : (v << bits) | carry);
        carry = bits == 0 ? 0 : v >> (32 - bits);
    }
    if (carry != 0) {
        r.push_back(carry);
    }
    return r;
}

Mag shiftRightMag(const Mag& m, int n) {
    size_t limbs = static_cast<size_t>(n / 32);
    int bits = n % 32;
    if (limbs >= m.size()) {
        return {};
    }
    Mag r;
    for (size_t i = limbs; i < m.size(); i++) {
        uint32_t v = m[i] >> bits;
        if (bits != 0 && i + 1 < m.size()) {
            v |= m[i + 1] << (32 - bits);
        }
        r.push_back(v);
    }
    trimMag(r);
    return r;
}

// Divides by a small number in place and returns the remainder.
uint32_t divSmall(Mag& m, uint32_t d) {
    uint64_t rem = 0;
    for (size_t i = m.size(); i-- > 0;) {
        uint64_t cur = (rem << 32) | m[i];
        m[i] = static_cast<uint32_t>(cur / d);
        rem = cur % d;
    }
    trimMag(m);
    return static_cast<uint32_t>(rem);
}

void mulAddSmall(Mag& m, uint32_t mul, uint32_t add) {
    uint64_t carry = add;
    for (uint32_t& v : m) {
        uint64_t cur = static_cast<uint64_t>(v) * mul + carry;
        v = static_cast<uint32_t>(cur);
        carry = cur >> 32;
    }
    if (carry != 0) {
        m.push_back(static_cast<uint32_t>(carry));
    }
}
}  // namespace

BigInt::BigInt(long long v) {
    negative_ = v < 0;
    uint64_t u = negative_ ? ~static_cast<uint64_t>(v) + 1 : static_cast<uint64_t>(v);
    while (u != 0) {
        mag_.push_back(static_cast<uint32_t>(u));
        u >>= 32;
    }
}

void BigInt::trim() {
    trimMag(mag_);
    if (mag_.empty()) {
        negative_ = false;
    }
}

BigInt BigInt::parse(std::string_view digits) {
    BigInt r;
    bool neg = false;
    size_t i = 0;
    if (i < digits.size() && (digits[i] == '-' || digits[i] == '+')) {
        neg = digits[i] == '-';
        i++;
    }
    for (; i < digits.size(); i++) {
        if (digits[i] < '0' || digits[i] > '9') {
            throw std::invalid_argument("not a number: " + std::string(digits));
        }
        mulAddSmall(r.mag_, 10, static_cast<uint32_t>(digits[i] - '0'));
    }
    r.negative_ = neg;
    r.trim();
    return r;
}

BigInt BigInt::pow10(int n) { return BigInt(10).pow(n); }

BigInt BigInt::operator-() const {
    BigInt r = *this;
    if (!r.mag_.empty()) {
        r.negative_ = !negative_;
    }
    return r;
}

BigInt BigInt::abs() const {
    BigInt r = *this;
    r.negative_ = false;
    return r;
}

int BigInt::compareMag(const Mag& a, const Mag& b) {
    if (a.size() != b.size()) {
        return a.size() < b.size() ? -1 : 1;
    }
    for (size_t i = a.size(); i-- > 0;) {
        if (a[i] != b[i]) {
            return a[i] < b[i] ? -1 : 1;
        }
    }
    return 0;
}

Mag BigInt::addMag(const Mag& a, const Mag& b) {
    Mag r;
    uint64_t carry = 0;
    for (size_t i = 0; i < std::max(a.size(), b.size()); i++) {
        uint64_t cur = carry + (i < a.size() ? a[i] : 0) + (i < b.size() ? b[i] : 0);
        r.push_back(static_cast<uint32_t>(cur));
        carry = cur >> 32;
    }
    if (carry != 0) {
        r.push_back(static_cast<uint32_t>(carry));
    }
    return r;
}

// a - b for a >= b
Mag BigInt::subMag(const Mag& a, const Mag& b) {
    Mag r;
    int64_t borrow = 0;
    for (size_t i = 0; i < a.size(); i++) {
        int64_t cur = static_cast<int64_t>(a[i]) - (i < b.size() ? b[i] : 0) - borrow;
        borrow = cur < 0 ? 1 : 0;
        if (cur < 0) {
            cur += static_cast<int64_t>(1) << 32;
        }
        r.push_back(static_cast<uint32_t>(cur));
    }
    trimMag(r);
    return r;
}

BigInt BigInt::operator+(const BigInt& o) const {
    BigInt r;
    if (negative_ == o.negative_) {
        r.mag_ = addMag(mag_, o.mag_);
        r.negative_ = negative_;
    } else {
        int c = compareMag(mag_, o.mag_);
        if (c == 0) {
            return r;
        }
        r.mag_ = c > 0 ? subMag(mag_, o.mag_) : subMag(o.mag_, mag_);
        r.negative_ = c > 0 ? negative_ : o.negative_;
    }
    r.trim();
    return r;
}

BigInt BigInt::operator-(const BigInt& o) const { return *this + (-o); }

BigInt BigInt::operator*(const BigInt& o) const {
    BigInt r;
    if (mag_.empty() || o.mag_.empty()) {
        return r;
    }
    r.mag_.assign(mag_.size() + o.mag_.size(), 0);
    for (size_t i = 0; i < mag_.size(); i++) {
        uint64_t carry = 0;
        for (size_t j = 0; j < o.mag_.size(); j++) {
            uint64_t cur = static_cast<uint64_t>(mag_[i]) * o.mag_[j] + r.mag_[i + j] + carry;
            r.mag_[i + j] = static_cast<uint32_t>(cur);
            carry = cur >> 32;
        }
        r.mag_[i + o.mag_.size()] += static_cast<uint32_t>(carry);
    }
    r.negative_ = negative_ != o.negative_;
    r.trim();
    return r;
}

// Bitwise long division: simple, and fast enough for the sizes the compiler meets.
void BigInt::divMag(const Mag& a, const Mag& b, Mag& q, Mag& r) {
    q.clear();
    r.clear();
    if (compareMag(a, b) < 0) {
        r = a;
        return;
    }
    if (b.size() == 1) {
        q = a;
        uint32_t rem = divSmall(q, b[0]);
        if (rem != 0) {
            r.push_back(rem);
        }
        return;
    }
    // Knuth, The Art of Computer Programming, volume 2, 4.3.1, algorithm D
    int shift = 32 - (bitsOf(b) - static_cast<int>(b.size() - 1) * 32);
    Mag v = shiftLeftMag(b, shift);
    Mag u = shiftLeftMag(a, shift);
    if (u.size() == a.size()) {
        u.push_back(0);
    }
    size_t n = v.size();
    size_t m = u.size() - n - 1;
    q.assign(m + 1, 0);
    const uint64_t base = static_cast<uint64_t>(1) << 32;
    for (size_t j = m + 1; j-- > 0;) {
        uint64_t num = (static_cast<uint64_t>(u[j + n]) << 32) | u[j + n - 1];
        uint64_t qhat = num / v[n - 1];
        uint64_t rhat = num % v[n - 1];
        while (qhat >= base || qhat * v[n - 2] > ((rhat << 32) | u[j + n - 2])) {
            qhat--;
            rhat += v[n - 1];
            if (rhat >= base) {
                break;
            }
        }
        int64_t borrow = 0;
        uint64_t carry = 0;
        for (size_t i = 0; i < n; i++) {
            uint64_t p = qhat * v[i] + carry;
            carry = p >> 32;
            int64_t t = static_cast<int64_t>(u[i + j]) - borrow - static_cast<int64_t>(p & 0xFFFFFFFFu);
            u[i + j] = static_cast<uint32_t>(t);
            borrow = t < 0 ? 1 : 0;
        }
        int64_t t = static_cast<int64_t>(u[j + n]) - borrow - static_cast<int64_t>(carry);
        u[j + n] = static_cast<uint32_t>(t);
        if (t < 0) {
            qhat--;
            uint64_t c = 0;
            for (size_t i = 0; i < n; i++) {
                uint64_t s = static_cast<uint64_t>(u[i + j]) + v[i] + c;
                u[i + j] = static_cast<uint32_t>(s);
                c = s >> 32;
            }
            u[j + n] += static_cast<uint32_t>(c);
        }
        q[j] = static_cast<uint32_t>(qhat);
    }
    trimMag(q);
    u.resize(n);
    trimMag(u);
    r = shiftRightMag(u, shift);
}

void BigInt::divRem(const BigInt& a, const BigInt& b, BigInt& q, BigInt& r) {
    if (b.mag_.empty()) {
        throw std::domain_error("division by zero");
    }
    Mag qm;
    Mag rm;
    divMag(a.mag_, b.mag_, qm, rm);
    q.mag_ = qm;
    q.negative_ = a.negative_ != b.negative_;
    q.trim();
    r.mag_ = rm;
    r.negative_ = a.negative_;
    r.trim();
}

BigInt BigInt::operator/(const BigInt& o) const {
    BigInt q;
    BigInt r;
    divRem(*this, o, q, r);
    return q;
}

BigInt BigInt::operator%(const BigInt& o) const {
    BigInt q;
    BigInt r;
    divRem(*this, o, q, r);
    return r;
}

BigInt BigInt::mod(const BigInt& m) const {
    BigInt r = *this % m;
    return r.signum() < 0 ? r + m : r;
}

BigInt BigInt::pow(int n) const {
    BigInt result(1);
    BigInt base = *this;
    while (n > 0) {
        if (n & 1) {
            result = result * base;
        }
        n >>= 1;
        if (n > 0) {
            base = base * base;
        }
    }
    return result;
}

BigInt BigInt::shiftLeft(int n) const {
    if (n < 0) {
        return shiftRight(-n);
    }
    BigInt r;
    r.mag_ = shiftLeftMag(mag_, n);
    r.negative_ = negative_;
    r.trim();
    return r;
}

BigInt BigInt::shiftRight(int n) const {
    if (n < 0) {
        return shiftLeft(-n);
    }
    if (!negative_) {
        BigInt r;
        r.mag_ = shiftRightMag(mag_, n);
        return r;
    }
    // floor(x / 2**n) = ~(~x >> n) for a negative x
    return ~((~*this).shiftRight(n));
}

BigInt BigInt::operator~() const { return -*this - BigInt(1); }

// op: 0 and, 1 or, 2 xor
BigInt BigInt::bitwise(const BigInt& a, const BigInt& b, int op) {
    size_t n = std::max(a.mag_.size(), b.mag_.size()) + 1;
    auto twos = [n](const BigInt& x) {
        Mag m = x.mag_;
        m.resize(n, 0);
        if (x.negative_) {
            uint64_t carry = 1;
            for (uint32_t& v : m) {
                uint64_t cur = static_cast<uint64_t>(~v) + carry;
                v = static_cast<uint32_t>(cur);
                carry = cur >> 32;
            }
        }
        return m;
    };
    Mag x = twos(a);
    Mag y = twos(b);
    Mag z(n);
    for (size_t i = 0; i < n; i++) {
        z[i] = op == 0 ? x[i] & y[i] : op == 1 ? x[i] | y[i] : x[i] ^ y[i];
    }
    BigInt r;
    r.negative_ = (z[n - 1] & 0x80000000u) != 0;
    if (r.negative_) {
        uint64_t carry = 1;
        for (uint32_t& v : z) {
            uint64_t cur = static_cast<uint64_t>(~v) + carry;
            v = static_cast<uint32_t>(cur);
            carry = cur >> 32;
        }
    }
    r.mag_ = z;
    r.trim();
    return r;
}

BigInt BigInt::operator&(const BigInt& o) const { return bitwise(*this, o, 0); }
BigInt BigInt::operator|(const BigInt& o) const { return bitwise(*this, o, 1); }
BigInt BigInt::operator^(const BigInt& o) const { return bitwise(*this, o, 2); }

bool BigInt::testBit(int n) const {
    if (negative_) {
        return !(~*this).testBit(n);
    }
    size_t limb = static_cast<size_t>(n / 32);
    return limb < mag_.size() && ((mag_[limb] >> (n % 32)) & 1) != 0;
}

int BigInt::bitLength() const { return negative_ ? bitsOf((~*this).mag_) : bitsOf(mag_); }

int BigInt::compare(const BigInt& o) const {
    if (negative_ != o.negative_) {
        return negative_ ? -1 : 1;
    }
    int c = compareMag(mag_, o.mag_);
    return negative_ ? -c : c;
}

bool BigInt::fitsLong() const { return bitLength() <= 63; }

long long BigInt::toLong() const {
    uint64_t u = 0;
    if (!mag_.empty()) {
        u = mag_[0];
    }
    if (mag_.size() > 1) {
        u |= static_cast<uint64_t>(mag_[1]) << 32;
    }
    if (negative_) {
        u = ~u + 1;
    }
    long long v;
    std::memcpy(&v, &u, sizeof v);
    return v;
}

std::string BigInt::str() const {
    if (mag_.empty()) {
        return "0";
    }
    Mag m = mag_;
    std::string digits;
    while (!m.empty()) {
        uint32_t rem = divSmall(m, 1000000000u);
        for (int i = 0; i < 9; i++) {
            digits += static_cast<char>('0' + rem % 10);
            rem /= 10;
        }
    }
    while (digits.size() > 1 && digits.back() == '0') {
        digits.pop_back();
    }
    if (negative_) {
        digits += '-';
    }
    std::reverse(digits.begin(), digits.end());
    return digits;
}

int BigInt::decimalDigits() const {
    if (mag_.empty()) {
        return 1;
    }
    return static_cast<int>(abs().str().size());
}

// ---------------------------------------------------------------- decimal numbers

BigInt divideRounded(const BigInt& a, const BigInt& b, Rounding mode, bool* exact) {
    BigInt q;
    BigInt r;
    BigInt::divRem(a, b, q, r);
    if (exact != nullptr) {
        *exact = r.isZero();
    }
    if (r.isZero()) {
        return q;
    }
    int sign = a.signum() * b.signum();  // the sign of the exact quotient
    bool away = false;                   // whether to round away from zero
    switch (mode) {
        case Rounding::Down:
            break;
        case Rounding::Floor:
            away = sign < 0;
            break;
        case Rounding::HalfUp:
        case Rounding::HalfEven: {
            int c = (r.abs() + r.abs()).compare(b.abs());
            away = c > 0 || (c == 0 && (mode == Rounding::HalfUp || q.testBit(0)));
            break;
        }
        case Rounding::Unnecessary:
            throw std::domain_error("rounding necessary");
    }
    return away ? q + BigInt(sign) : q;
}

BigDec BigDec::fromDouble(double d) {
    if (d == 0 || !std::isfinite(d)) {
        return BigDec();
    }
    int exp;
    double m = std::frexp(d, &exp);  // d = m * 2**exp, 0.5 <= |m| < 1
    long long mant = static_cast<long long>(std::ldexp(m, 53));
    exp -= 53;
    while ((mant & 1) == 0) {
        mant /= 2;
        exp++;
    }
    if (exp >= 0) {
        return BigDec(BigInt(mant).shiftLeft(exp));
    }
    // m / 2**e = m * 5**e / 10**e
    return BigDec(BigInt(mant) * BigInt(5).pow(-exp), -exp);
}

BigDec BigDec::parse(std::string_view text) {
    std::string digits;
    int scale = 0;
    size_t i = 0;
    bool neg = false;
    if (i < text.size() && (text[i] == '-' || text[i] == '+')) {
        neg = text[i] == '-';
        i++;
    }
    bool point = false;
    for (; i < text.size() && text[i] != 'E' && text[i] != 'e'; i++) {
        if (text[i] == '.') {
            point = true;
        } else {
            digits += text[i];
            if (point) {
                scale++;
            }
        }
    }
    if (i < text.size()) {
        scale -= std::stoi(std::string(text.substr(i + 1)));
    }
    BigInt u = BigInt::parse(digits.empty() ? "0" : digits);
    return BigDec(neg ? -u : u, scale);
}

namespace {
// Both numbers with the larger of their scales.
void align(const BigDec& a, const BigDec& b, BigInt& x, BigInt& y, int& scale) {
    scale = std::max(a.scale(), b.scale());
    x = a.scale() == scale ? a.unscaled() : a.unscaled() * BigInt::pow10(scale - a.scale());
    y = b.scale() == scale ? b.unscaled() : b.unscaled() * BigInt::pow10(scale - b.scale());
}
}  // namespace

BigDec BigDec::operator+(const BigDec& o) const {
    BigInt x;
    BigInt y;
    int s;
    align(*this, o, x, y, s);
    return BigDec(x + y, s);
}

BigDec BigDec::operator-(const BigDec& o) const {
    BigInt x;
    BigInt y;
    int s;
    align(*this, o, x, y, s);
    return BigDec(x - y, s);
}

BigDec BigDec::operator*(const BigDec& o) const { return BigDec(unscaled_ * o.unscaled_, scale_ + o.scale_); }

int BigDec::compare(const BigDec& o) const {
    BigInt x;
    BigInt y;
    int s;
    align(*this, o, x, y, s);
    return x.compare(y);
}

BigDec BigDec::divide(const BigDec& o, int mcp, Rounding mode) const {
    if (o.signum() == 0) {
        throw std::domain_error("division by zero");
    }
    int preferred = scale_ - o.scale_;
    if (signum() == 0) {
        return BigDec(BigInt(), preferred);
    }
    int xp = precision();
    int yp = o.precision();
    // the dividend and the divisor as fractions in [0.1, 1): is the dividend the larger one?
    BigInt xs = unscaled_.abs() * BigInt::pow10(std::max(0, yp - xp));
    BigInt ys = o.unscaled_.abs() * BigInt::pow10(std::max(0, xp - yp));
    if (xs.compare(ys) > 0) {
        yp -= 1;
    }
    int scl = preferred + yp - xp + mcp;
    int raise = mcp + yp - xp;
    bool exact;
    BigInt q = raise > 0 ? divideRounded(unscaled_ * BigInt::pow10(raise), o.unscaled_, mode, &exact)
                         : divideRounded(unscaled_, o.unscaled_ * BigInt::pow10(-raise), mode, &exact);
    BigDec result(q, scl);
    if (exact) {
        // an exact quotient loses the zeros that the preferred scale does not need
        BigInt ten(10);
        while (result.scale_ > preferred) {
            BigInt quotient;
            BigInt rem;
            BigInt::divRem(result.unscaled_, ten, quotient, rem);
            if (!rem.isZero()) {
                break;
            }
            result = BigDec(quotient, result.scale_ - 1);
        }
    }
    return result.round(mcp, mode);
}

BigDec BigDec::round(int precision, Rounding mode) const {
    BigDec r = *this;
    int drop = r.precision() - precision;
    while (drop > 0) {
        r = BigDec(divideRounded(r.unscaled_, BigInt::pow10(drop), mode), r.scale_ - drop);
        drop = r.precision() - precision;
    }
    return r;
}

BigDec BigDec::pow(int n) const { return BigDec(unscaled_.pow(n), scale_ * n); }

BigDec BigDec::setScale(int scale, Rounding mode) const {
    if (scale == scale_) {
        return *this;
    }
    if (scale > scale_) {
        return BigDec(unscaled_ * BigInt::pow10(scale - scale_), scale);
    }
    return BigDec(divideRounded(unscaled_, BigInt::pow10(scale_ - scale), mode), scale);
}

BigDec BigDec::stripTrailingZeros() const {
    if (signum() == 0) {
        return BigDec();
    }
    BigDec r = *this;
    BigInt ten(10);
    while (true) {
        BigInt q;
        BigInt rem;
        BigInt::divRem(r.unscaled_, ten, q, rem);
        if (!rem.isZero()) {
            return r;
        }
        r = BigDec(q, r.scale_ - 1);
    }
}

BigInt BigDec::toBigInt() const {
    return scale_ <= 0 ? unscaled_ * BigInt::pow10(-scale_) : unscaled_ / BigInt::pow10(scale_);
}

bool BigDec::isInteger() const {
    return scale_ <= 0 || (unscaled_ % BigInt::pow10(scale_)).isZero();
}

double BigDec::toDouble() const {
    if (signum() == 0) {
        return 0.0;
    }
    BigInt num = unscaled_.abs();
    BigInt den(1);
    if (scale_ > 0) {
        den = BigInt::pow10(scale_);
    } else {
        num = num * BigInt::pow10(-scale_);
    }
    // scale so that the quotient has 55 bits or more; the bits below the last kept bit and the
    // remainder decide the rounding
    int shift = std::max(0, 57 - (num.bitLength() - den.bitLength()));
    num = num.shiftLeft(shift);
    BigInt q;
    BigInt r;
    BigInt::divRem(num, den, q, r);
    int top = q.bitLength() - 1 - shift;       // the value is in [2**top, 2**(top + 1))
    int last = std::max(top - 52, -1074);      // the weight of the last kept bit is 2**last
    int drop = last + shift;                   // the bits of q below it
    BigInt kept = q.shiftRight(drop);
    BigInt lost = q - kept.shiftLeft(drop);
    int c = lost.compare(BigInt(1).shiftLeft(drop - 1));
    if (c > 0 || (c == 0 && (!r.isZero() || kept.testBit(0)))) {
        kept = kept + BigInt(1);
    }
    double d = std::ldexp(static_cast<double>(kept.toLong()), last);
    return unscaled_.signum() < 0 ? -d : d;
}

BigDec pow2(int e) {
    if (e >= 0) {
        return BigDec(BigInt(1).shiftLeft(e));
    }
    return BigDec(BigInt(5).pow(-e), -e);
}

int binaryExponent(const BigDec& v) {
    int e = static_cast<int>(std::floor(v.unscaled().bitLength() - v.scale() * std::log2(10.0)));
    while (v >= pow2(e)) {
        e++;
    }
    while (v < pow2(e - 1)) {
        e--;
    }
    return e;
}

BigDec roundBinary(const BigDec& v, int digits, Rounding mode) {
    if (v.signum() == 0) {
        return BigDec();
    }
    int e = binaryExponent(v.abs());
    BigDec m = (v * pow2(digits - e)).setScale(0, mode);
    return (m * pow2(e - digits)).stripTrailingZeros();
}

std::string BigDec::plain() const {
    std::string digits = unscaled_.abs().str();
    std::string out;
    if (scale_ <= 0) {
        out = digits;
        if (!unscaled_.isZero()) {
            out.append(static_cast<size_t>(-scale_), '0');
        }
    } else {
        size_t s = static_cast<size_t>(scale_);
        if (digits.size() <= s) {
            out = "0." + std::string(s - digits.size(), '0') + digits;
        } else {
            out = digits.substr(0, digits.size() - s) + "." + digits.substr(digits.size() - s);
        }
    }
    return unscaled_.signum() < 0 ? "-" + out : out;
}

}  // namespace j73
