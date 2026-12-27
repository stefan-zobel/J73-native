// The target machine, its number model, the type rules and the value rules.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "sema/model.h"

namespace j73 {

/// The implementation parameters of MIL-STD-1589C 1.4 for a target machine.
struct Profile {
    std::string name;
    std::map<std::string, std::string> values;

    /// The profile of the one target machine of J73-native: 64-bit words, 8-bit bytes, byte
    /// addresses, IEEE 754 floating formats. It has the values of the profile j73-64 of J73-jvm.
    static const Profile& target();
    long long get(const std::string& key) const;
    std::vector<long long> list(const std::string& key) const;
};

/// The implementation parameters of the target machine (1.4) and its number model. All
/// compile-time computations use the range and precision of the target machine (5.0).
///
/// Integers use two's complement representation: MAXINT(SS) is 2**SS-1 and MININT(SS) is -2**SS
/// (1.4). Fixed values with scale SS and fraction FF range from MINFIXED(SS,FF) = -2**SS to
/// MAXFIXED(SS,FF) = 2**SS - 2**-FF. Floating values are described by the profile's FLOATFORMAT.
class Machine {
public:
    /// The representation of floating values with a given implemented precision.
    struct FloatFormat {
        int digits;
        int emin;
        int emax;
        bool twosComplement;
        int storageBits;
    };

    explicit Machine(const Profile& profile);

    int bitsInByte, bitsInWord, locsInWord, bytesInWord, bitsInPointer, intPrecision, floatPrecision, fixedPrecision,
            floatRadix, maxFloatPrecision, maxFixedPrecision, maxIntSize;
    long long maxBits, maxBytes, maxTableSize, maxStop, minStop;
    int maxSigDigits;
    std::vector<long long> bytePos;

    /// The number of words of the storage of a running program.
    long long storageWords() const;

    static BigInt maxInt(int size);
    static BigInt minInt(int size);
    /// MINSIZE(II): the least SS with MININT(SS) <= II <= MAXINT(SS) (1.4).
    static int minSize(const BigInt& v);
    /// IMPLINTSIZE(II), IMPLFLOATPRECISION(PP), IMPLFIXEDPRECISION(SS,FF); -1 beyond every implemented size.
    int implInt(int size) const { return impl(implIntSizes_, size); }
    int implFloat(int precision) const { return impl(implFloatSizes_, precision); }
    int implFixed(int scale, int fraction) const { return impl(implFixedSizes_, scale + fraction); }
    /// The type of an integer literal or integer machine parameter with value `v` (8.3.1, 1.4).
    Type literalType(const BigInt& v) const;
    /// Whether `v` is in the value set of an integer type (2.1.1.1).
    static bool inRange(const Type& t, const BigInt& v);

    static BigDec maxFixed(int scale, int fraction);
    static BigDec minFixed(int scale, int fraction);
    /// Rounds or truncates `v` to a multiple of 2**-fraction: R rounds, T truncates towards minus
    /// infinity, Z towards zero; a blank truncates towards minus infinity (2.1.1.3).
    static BigDec roundFixed(const BigDec& v, int fraction, char mode);
    /// Rounds or truncates a number to an integer according to a round-or-truncate attribute.
    static BigInt roundInteger(const BigDec& v, char mode);

    FloatFormat floatFormat(int digits) const;
    /// The number of bits a floating item with this precision occupies (6.3.8).
    int floatBits(int precision) const { return formatFor(precision).storageBits; }
    BigDec maxFloat(int precision) const;
    BigDec minFloat(int precision) const;
    /// FLOATUNDERFLOW(PP) (1.4): the smallest positive normalized value.
    BigDec floatUnderflow(int precision) const;
    /// FLOATRELPRECISION(PP) (1.4): the step from 1.0 to the next value with PP mantissa bits.
    BigDec floatRelPrecision(int precision) const { return pow2(1 - precision); }
    /// Whether `v` lies in the value set of floating precision PP (2.1.1.2, 5.1.2).
    bool inFloatRange(const BigDec& v, int precision) const;
    /// The mode in which floating formula results are approximated to the implemented precision:
    /// 'T' on the MIL-STD-1750A formats, otherwise 'N', the nearest value, ties to even.
    char floatResultMode() const { return floatFormat_ == "mil-std-1750a" ? 'T' : 'N'; }
    /// The decimal precision of a quotient that is then rounded to `digits` bits in `mode`.
    static int quotientDigits(int digits, char mode) { return mode == 'N' ? digits + 40 : digits + 200; }
    /// Rounds `v` to a mantissa of `digits` bits; `mode` as for roundFixed, or 'N'.
    static BigDec roundFloat(const BigDec& v, int digits, char mode);
    /// The exponent e with 0.5 <= v/2**e < 1, for v > 0.
    static int exponent(const BigDec& v);
    /// MINFRACTION(AA): the least FF with 2**(-FF) <= AA.
    static int minFraction(const BigDec& a);
    /// MINSCALE(AA): the least SS with 2**SS > AA.
    static int minScale(const BigDec& a);
    /// MINRELPRECISION(FF): the least PP with FLOATRELPRECISION(PP) <= FF.
    int minRelPrecision(const BigDec& f) const;
    /// 2**e as an exact decimal.
    static BigDec pow2(int e);
    /// The value of a real literal (8.3.1): digits beyond MAXSIGDIGITS count as zeros.
    BigDec realLiteral(const std::string& text) const;

private:
    static int impl(const std::vector<long long>& sizes, int argument);
    FloatFormat formatFor(int precision) const;
    std::string floatFormat_;
    std::vector<long long> implIntSizes_, implFloatSizes_, implFixedSizes_;
};

/// The type rules of 7.0 and the sizes of 6.3.8, for one target machine.
class Types {
public:
    explicit Types(const Machine& machine) : m(machine) {}
    const Machine& machine() const { return m; }

    /// Type equivalence (7.0).
    bool equivalent(const Type& a, const Type& b) const;
    /// Table equivalence (7.0). A `*` dimension matches any number of elements.
    bool equivalentTables(TableShape* a, TableShape* b) const;
    /// The explicit or implied packing of an item of an ordinary table (2.1.2.3).
    static char packing(const TableShape* entry, const TableItemSymbol* item);
    /// Block parameter matching (3.3).
    bool equivalentBlocks(BlockShape* a, BlockShape* b) const;
    /// The type of a data object; false if the symbol is none.
    static bool typeOf(Symbol* s, Type& out);
    /// Whether a value of type `from` is implicitly converted to `to`, as in an assignment (4.1),
    /// preset (2.1.6) or item parameter (3.3). `booleanContext`: the syntax requires a
    /// boolean-formula, where bit strings are not truncated (7.0, 5.2.2).
    bool implicitlyConvertible(const Type& from, const Type& to, bool booleanContext) const;
    /// The logical BITSIZE of a value of this type (6.3.8), or -1 if unknown.
    long long bitSize(const Type& t) const;
    /// The BITSIZE of a table or table entry (6.3.8).
    long long tableBits(TableShape* s) const;
    /// The number of bits an unpacked item of this type occupies.
    long long storageBits(const Type& t) const;
    /// The number of bits that the unnamed item of a table entry occupies.
    long long entryWidth(TableShape* s) const;
    /// The number of bits that a table item occupies in its entry.
    long long itemWidth(const TableItemSymbol* item) const;
    /// The number of words needed for `bits` bits.
    long long words(long long bits) const { return (bits + m.bitsInWord - 1) / m.bitsInWord; }
    /// The type of an integer operator with two operands (5.1.1).
    Type integerResult(const Type& a, const Type& b) const { return signedOfSize(std::max(a.size(), b.size())); }
    /// S NN-1, where NN is the number of bits supplied for a signed integer of this size (5.1.1).
    Type signedOfSize(int size) const;

private:
    const Machine& m;
};

/// A violated value rule; the message cites the section of the standard.
struct Violation {
    std::string constraint;  ///< the constraint, as section/Cn, or empty
    std::string message;
};

/// The value rules of formulas and conversions (5.1, 5.2, 7.0).
///
/// Values are exact. A floating result is rounded to the implemented precision of its type; a
/// fixed result is exact until it is converted or stored. A violated rule is reported by a
/// Violation. A method returns an unknown value when it cannot be determined without the machine's
/// representation of the operand.
class ValueOps {
public:
    ValueOps(const Machine& machine, const Types& types) : m(machine), types_(types) {}
    const Machine& machine() const { return m; }
    const Types& types() const { return types_; }

    /// The exact value of an integer operation (5.1.1); unknown for an exponentiation whose result
    /// is too large to compute.
    Value integer(TokenKind op, const BigInt& x, const BigInt& y) const;
    /// Requires an integer value to lie in the range of its type (5.1.1).
    void checkInteger(const Type& t, const BigInt& v) const;
    /// The number of digits to which a floating result of type `t` is rounded.
    int floatDigits(const Type& t) const { return std::max(m.implFloat(t.precision()), t.precision()); }
    /// The value of a floating operation (5.1.2), rounded to the implemented precision of `t`.
    Value floating(TokenKind op, const BigDec& x, const BigDec& y, bool integerPower, const Type& t) const;
    void checkFloat(const Type& t, const BigDec& v) const;
    /// The number of fraction bits of the implemented precision of a fixed type (2.1.1.3).
    int fixedFraction(const Type& t) const;
    /// The value of a fixed operation of result type `t` (5.1.3).
    Value fixed(TokenKind op, const BigDec& x, const BigDec& y, const Type& t) const;
    /// The exact quotient with a fixed divisor, the operand of a fixed conversion (5.1.3).
    Value fixedQuotient(const BigDec& x, const BigDec& y) const;
    void checkFixed(const Type& t, const BigDec& v) const;
    /// Compares two values of the same class (5.2.1), if they can be compared.
    static std::optional<int> compare(const Value& x, const Value& y);
    /// The result of a relational operator, given the comparison (5.2.1).
    static bool relation(TokenKind op, int c);
    /// AND, OR, XOR or EQV of two bit strings (5.2).
    static Value logical(TokenKind op, const Value& x, const Value& y, int size);
    /// The value of a value converted to another type (7.0); unknown if it depends on the
    /// machine's representation of the operand.
    Value convert(const Value& v, const Type& from, const Type& to, char rounding, bool implicit) const;
    /// The two's complement integer that a field of `width` bits holds after a store of the fixed
    /// value `v`, rounded or truncated once with the attribute of the variable (2.1.1.3, 4.1).
    static BigInt fieldValue(const Type& t, const BigDec& v, int width, char rounding);
    /// Whether a fixed value lies in the range of a fixed type (2.1.1.3).
    static bool inFixedRange(const Type& t, const BigDec& v);
    /// The bit representation of a value (7.0); unknown if it depends on the machine's formats.
    Value representation(const Value& v, const Type& t) const;
    /// The characters a bit string represents, one byte per character (7.0).
    std::string decodeChars(const Value& b) const;

private:
    BigInt bitsOfFloat(const BigDec& v, const Type& t) const;
    Value floatOfBits(const Value& b, const Type& t) const;

    const Machine& m;
    const Types& types_;
};

}  // namespace j73
