// Exact integers and decimal numbers of any size, for the values the compiler computes.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace j73 {

/// An integer of any size. Bit operations see a negative number in two's complement with
/// infinitely many sign bits.
class BigInt {
public:
    BigInt() = default;
    BigInt(long long v);  // NOLINT: values convert implicitly, as literals do
    /// The number that decimal digits with an optional sign denote.
    static BigInt parse(std::string_view digits);
    static BigInt pow10(int n);

    int signum() const { return mag_.empty() ? 0 : negative_ ? -1 : 1; }
    bool isZero() const { return mag_.empty(); }
    BigInt operator-() const;
    BigInt abs() const;
    BigInt operator+(const BigInt& o) const;
    BigInt operator-(const BigInt& o) const;
    BigInt operator*(const BigInt& o) const;
    /// The quotient rounded toward zero.
    BigInt operator/(const BigInt& o) const;
    /// The remainder with the sign of the dividend.
    BigInt operator%(const BigInt& o) const;
    /// Quotient rounded toward zero, and remainder with the sign of the dividend.
    static void divRem(const BigInt& a, const BigInt& b, BigInt& q, BigInt& r);
    /// The remainder that is not negative, for a positive modulus.
    BigInt mod(const BigInt& m) const;
    BigInt pow(int n) const;
    BigInt shiftLeft(int n) const;
    /// Division by 2**n rounded toward minus infinity.
    BigInt shiftRight(int n) const;
    BigInt operator&(const BigInt& o) const;
    BigInt operator|(const BigInt& o) const;
    BigInt operator^(const BigInt& o) const;
    BigInt operator~() const;
    bool testBit(int n) const;
    /// The number of bits of the minimal two's complement representation, without the sign bit.
    int bitLength() const;
    int compare(const BigInt& o) const;
    bool operator==(const BigInt& o) const { return compare(o) == 0; }
    bool operator!=(const BigInt& o) const { return compare(o) != 0; }
    bool operator<(const BigInt& o) const { return compare(o) < 0; }
    bool operator<=(const BigInt& o) const { return compare(o) <= 0; }
    bool operator>(const BigInt& o) const { return compare(o) > 0; }
    bool operator>=(const BigInt& o) const { return compare(o) >= 0; }
    static const BigInt& max(const BigInt& a, const BigInt& b) { return a.compare(b) >= 0 ? a : b; }
    static const BigInt& min(const BigInt& a, const BigInt& b) { return a.compare(b) <= 0 ? a : b; }

    /// Whether the value is one a 64-bit signed integer holds.
    bool fitsLong() const;
    /// The low 64 bits in two's complement.
    long long toLong() const;
    int toInt() const { return static_cast<int>(toLong()); }
    std::string str() const;
    /// The number of decimal digits of the magnitude; 1 for zero.
    int decimalDigits() const;

private:
    static int compareMag(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b);
    static std::vector<uint32_t> addMag(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b);
    static std::vector<uint32_t> subMag(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b);
    static void divMag(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b, std::vector<uint32_t>& q,
            std::vector<uint32_t>& r);
    static BigInt bitwise(const BigInt& a, const BigInt& b, int op);
    void trim();

    std::vector<uint32_t> mag_;  // least significant limb first; no leading zero limbs
    bool negative_ = false;
};

/// How a decimal number is rounded.
enum class Rounding { Floor, Down, HalfUp, HalfEven, Unnecessary };

/// A decimal number: an integer times a power of ten. Two numbers of the same value may differ in
/// their scale, as 1.0 and 1.00 do; compare() ignores the scale.
class BigDec {
public:
    BigDec() = default;
    BigDec(BigInt unscaled, int scale = 0) : unscaled_(std::move(unscaled)), scale_(scale) {}  // NOLINT
    BigDec(long long v) : unscaled_(v) {}  // NOLINT
    /// The exact value of a binary floating number.
    static BigDec fromDouble(double d);
    /// The number that a decimal literal denotes: digits, an optional fraction, an optional exponent.
    static BigDec parse(std::string_view text);

    const BigInt& unscaled() const { return unscaled_; }
    int scale() const { return scale_; }
    /// The number of digits of the unscaled value; 1 for zero.
    int precision() const { return unscaled_.decimalDigits(); }
    int signum() const { return unscaled_.signum(); }
    BigDec operator-() const { return BigDec(-unscaled_, scale_); }
    BigDec abs() const { return BigDec(unscaled_.abs(), scale_); }
    BigDec operator+(const BigDec& o) const;
    BigDec operator-(const BigDec& o) const;
    BigDec operator*(const BigDec& o) const;
    /// The quotient rounded to `precision` digits; an exact quotient keeps the preferred scale
    /// (the difference of the scales) if it can.
    BigDec divide(const BigDec& o, int precision, Rounding mode) const;
    BigDec pow(int n) const;
    BigDec setScale(int scale, Rounding mode = Rounding::Unnecessary) const;
    BigDec stripTrailingZeros() const;
    BigDec scaleByPowerOfTen(int n) const { return BigDec(unscaled_, scale_ - n); }
    /// The number rounded to `precision` digits.
    BigDec round(int precision, Rounding mode) const;
    int compare(const BigDec& o) const;
    bool operator==(const BigDec& o) const { return compare(o) == 0; }
    bool operator<(const BigDec& o) const { return compare(o) < 0; }
    bool operator<=(const BigDec& o) const { return compare(o) <= 0; }
    bool operator>(const BigDec& o) const { return compare(o) > 0; }
    bool operator>=(const BigDec& o) const { return compare(o) >= 0; }
    /// The integer part.
    BigInt toBigInt() const;
    /// Whether the number is an integer.
    bool isInteger() const;
    /// The nearest binary floating number, ties to even.
    double toDouble() const;
    /// The number without an exponent.
    std::string plain() const;

private:
    BigInt unscaled_;
    int scale_ = 0;
};

/// 2**e as an exact decimal number.
BigDec pow2(int e);
/// The exponent e with 0.5 <= v/2**e < 1, for v > 0.
int binaryExponent(const BigDec& v);
/// The number rounded to a mantissa of `digits` binary digits; zero stays zero.
BigDec roundBinary(const BigDec& v, int digits, Rounding mode);

/// The integer quotient of `a` by `b` rounded in the given way; `b` is not zero.
BigInt divideRounded(const BigInt& a, const BigInt& b, Rounding mode, bool* exact = nullptr);

}  // namespace j73
