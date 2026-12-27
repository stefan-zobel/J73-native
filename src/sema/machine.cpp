#include "sema/machine.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace j73 {

// ---------------------------------------------------------------- the profile

const Profile& Profile::target() {
    static const Profile profile{"j73-64",
            {{"BITSINBYTE", "8"},
                    {"BITSINWORD", "64"},
                    {"LOCSINWORD", "8"},
                    {"BYTESINWORD", "8"},
                    {"BYTEPOS", "0,8,16,24,32,40,48,56"},
                    {"BITSINPOINTER", "64"},
                    {"INTPRECISION", "63"},
                    {"FLOATPRECISION", "53"},
                    {"FIXEDPRECISION", "63"},
                    {"FLOATRADIX", "2"},
                    {"IMPLINTSIZE", "31,63"},
                    {"IMPLFLOATPRECISION", "24,53"},
                    {"IMPLFIXEDPRECISION", "31,63"},
                    {"MAXFLOATPRECISION", "53"},
                    {"MAXFIXEDPRECISION", "63"},
                    {"MAXINTSIZE", "63"},
                    {"MAXBITS", "1048576"},
                    {"MAXBYTES", "131072"},
                    {"MAXTABLESIZE", "268435456"},
                    {"MAXSTOP", "255"},
                    {"MINSTOP", "0"},
                    {"MAXSIGDIGITS", "17"},
                    {"INTREPRESENTATION", "twos-complement"},
                    {"FLOATFORMAT", "ieee754"}}};
    return profile;
}

long long Profile::get(const std::string& key) const {
    auto it = values.find(key);
    if (it == values.end()) {
        throw std::invalid_argument("profile " + name + " has no " + key);
    }
    return std::stoll(it->second);
}

std::vector<long long> Profile::list(const std::string& key) const {
    auto it = values.find(key);
    if (it == values.end()) {
        throw std::invalid_argument("profile " + name + " has no " + key);
    }
    std::vector<long long> out;
    size_t start = 0;
    const std::string& v = it->second;
    while (true) {
        size_t comma = v.find(',', start);
        out.push_back(std::stoll(v.substr(start, comma == std::string::npos ? comma : comma - start)));
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1;
    }
    return out;
}

// ---------------------------------------------------------------- the machine

Machine::Machine(const Profile& profile) {
    bitsInByte = static_cast<int>(profile.get("BITSINBYTE"));
    bitsInWord = static_cast<int>(profile.get("BITSINWORD"));
    locsInWord = static_cast<int>(profile.get("LOCSINWORD"));
    bytesInWord = static_cast<int>(profile.get("BYTESINWORD"));
    bitsInPointer = static_cast<int>(profile.get("BITSINPOINTER"));
    intPrecision = static_cast<int>(profile.get("INTPRECISION"));
    floatPrecision = static_cast<int>(profile.get("FLOATPRECISION"));
    fixedPrecision = static_cast<int>(profile.get("FIXEDPRECISION"));
    floatRadix = static_cast<int>(profile.get("FLOATRADIX"));
    maxFloatPrecision = static_cast<int>(profile.get("MAXFLOATPRECISION"));
    maxFixedPrecision = static_cast<int>(profile.get("MAXFIXEDPRECISION"));
    maxIntSize = static_cast<int>(profile.get("MAXINTSIZE"));
    maxBits = profile.get("MAXBITS");
    maxBytes = profile.get("MAXBYTES");
    maxTableSize = profile.get("MAXTABLESIZE");
    maxStop = profile.get("MAXSTOP");
    minStop = profile.get("MINSTOP");
    maxSigDigits = static_cast<int>(profile.get("MAXSIGDIGITS"));
    bytePos = profile.list("BYTEPOS");
    floatFormat_ = profile.values.at("FLOATFORMAT");
    implIntSizes_ = profile.list("IMPLINTSIZE");
    implFloatSizes_ = profile.list("IMPLFLOATPRECISION");
    implFixedSizes_ = profile.list("IMPLFIXEDPRECISION");
}

long long Machine::storageWords() const {
    int locBits = 0;
    while ((1 << (locBits + 1)) <= std::max(1, locsInWord)) {
        locBits++;
    }
    int addressBits = bitsInPointer - locBits;
    return addressBits >= 26 ? 1LL << 26 : 1LL << std::max(addressBits, 4);
}

BigInt Machine::maxInt(int size) { return BigInt(1).shiftLeft(std::max(size, 0)) - BigInt(1); }
BigInt Machine::minInt(int size) { return -BigInt(1).shiftLeft(std::max(size, 0)); }

int Machine::minSize(const BigInt& v) {
    if (v.signum() >= 0) {
        return v.bitLength();
    }
    // -2**SS <= v  <=>  SS >= bitLength(-v - 1)
    return (-v - BigInt(1)).bitLength();
}

int Machine::impl(const std::vector<long long>& sizes, int argument) {
    for (long long v : sizes) {
        if (v >= argument) {
            return static_cast<int>(v);
        }
    }
    return -1;
}

Type Machine::literalType(const BigInt& v) const {
    int size = implInt(minSize(v));
    return Type::Int(true, size < 0 ? minSize(v) : size);
}

bool Machine::inRange(const Type& t, const BigInt& v) {
    BigInt min = t.sign ? minInt(t.size()) : BigInt(0);
    return v >= min && v <= maxInt(t.size());
}

BigDec Machine::maxFixed(int scale, int fraction) { return pow2(scale) - pow2(-fraction); }
BigDec Machine::minFixed(int scale, int) { return -pow2(scale); }

namespace {
Rounding roundingMode(char mode) {
    return mode == 'R' ? Rounding::HalfUp : mode == 'Z' ? Rounding::Down : Rounding::Floor;
}
}  // namespace

BigDec Machine::roundFixed(const BigDec& v, int fraction, char mode) {
    BigDec scaled = v * pow2(fraction);
    BigDec i = scaled.setScale(0, roundingMode(mode));
    return (i * pow2(-fraction)).stripTrailingZeros();
}

BigInt Machine::roundInteger(const BigDec& v, char mode) { return v.setScale(0, roundingMode(mode)).toBigInt(); }

Machine::FloatFormat Machine::floatFormat(int digits) const {
    if (floatFormat_ == "mil-std-1750a") {
        // 24-bit or 40-bit two's complement mantissa (fraction), 8-bit two's complement exponent
        return FloatFormat{digits, -128, 127, true, digits <= 23 ? 32 : 48};
    }
    // IEEE 754 binary32 and binary64; digits count the significand bits
    if (digits <= 24) {
        return FloatFormat{digits, -125, 128, false, 32};
    }
    return FloatFormat{digits, -1021, 1024, false, 64};
}

Machine::FloatFormat Machine::formatFor(int precision) const {
    int size = implFloat(precision);
    return floatFormat(size < 0 ? precision : size);
}

BigDec Machine::maxFloat(int precision) const {
    FloatFormat f = formatFor(precision);
    return (BigDec(1) - pow2(-precision)) * pow2(f.emax);
}

BigDec Machine::minFloat(int precision) const {
    FloatFormat f = formatFor(precision);
    return f.twosComplement ? -pow2(f.emax) : -maxFloat(precision);
}

BigDec Machine::floatUnderflow(int precision) const { return pow2(formatFor(precision).emin - 1); }

bool Machine::inFloatRange(const BigDec& v, int precision) const {
    if (v.signum() == 0) {
        return true;
    }
    int ii = implFloat(precision);
    int p = ii < 0 ? precision : ii;
    if (v.signum() > 0) {
        return v >= floatUnderflow(p) && v <= maxFloat(p);
    }
    return v >= minFloat(p) && -v >= floatUnderflow(p);
}

BigDec Machine::roundFloat(const BigDec& v, int digits, char mode) {
    return roundBinary(v, digits, mode == 'N' ? Rounding::HalfEven : roundingMode(mode));
}

int Machine::exponent(const BigDec& v) { return binaryExponent(v); }

int Machine::minFraction(const BigDec& a) {
    int f = -exponent(a) - 1;
    while (pow2(-f) > a) {
        f++;
    }
    while (pow2(-(f - 1)) <= a) {
        f--;
    }
    return f;
}

int Machine::minScale(const BigDec& a) {
    int s = exponent(a);
    while (pow2(s - 1) > a) {
        s--;
    }
    while (pow2(s) <= a) {
        s++;
    }
    return s;
}

int Machine::minRelPrecision(const BigDec& f) const {
    for (int p = 1; p <= maxFloatPrecision; p++) {
        if (floatRelPrecision(p) <= f) {
            return p;
        }
    }
    return maxFloatPrecision;
}

BigDec Machine::pow2(int e) { return j73::pow2(e); }

BigDec Machine::realLiteral(const std::string& text) const {
    std::string t = upper(text);
    size_t e = t.find('E');
    std::string mantissa = e == std::string::npos ? t : t.substr(0, e);
    int exp = 0;
    if (e != std::string::npos) {
        exp = std::stoi(replaceAll(t.substr(e + 1), "+", ""));
    }
    std::string sb;
    int significant = 0;
    bool leading = true;
    for (char c : mantissa) {
        if (c == '.') {
            sb += c;
            continue;
        }
        if (c != '0') {
            leading = false;
        }
        if (!leading) {
            significant++;
        }
        sb += significant > maxSigDigits ? '0' : c;
    }
    return BigDec::parse(sb).scaleByPowerOfTen(exp);
}

// ---------------------------------------------------------------- type rules

namespace {
bool samePointerTarget(const Type& x, const Type& y) {
    if (x.untyped() || y.untyped()) {
        return x.untyped() && y.untyped();
    }
    TypeNameSymbol* tx = x.target->type();
    TypeNameSymbol* ty = y.target->type();
    return tx == nullptr || ty == nullptr || tx == ty;
}
}  // namespace

bool Types::equivalent(const Type& a, const Type& b) const {
    if (a.isError() || b.isError()) {
        return true;
    }
    using K = Type::K;
    switch (a.k) {
        case K::Bit: return b.isBit() && a.size() == b.size();
        case K::Int: return b.isInt() && a.sign == b.sign && a.size() == b.size();
        case K::Float: return b.isFloat() && a.precision() == b.precision();
        case K::Fixed: return b.isFixed() && a.scale() == b.scale() && a.fraction() == b.fraction();
        case K::Char: return b.isChar() && a.size() == b.size();
        // Pointer: both untyped, or typed referring to the same type-declaration
        case K::Pointer: return b.isPointer() && samePointerTarget(a, b);
        // Status: equivalent lists and the same size
        case K::Status: return b.isStatus() && a.size() == b.size() && a.list->equivalent(*b.list);
        case K::Table: return b.isTable() && equivalentTables(a.table, b.table);
        case K::Block: return b.isBlock() && equivalentBlocks(a.block, b.block);
        default: return a == b;
    }
}

bool Types::equivalentTables(TableShape* a, TableShape* b) const {
    if (a->dims.size() != b->dims.size()) {
        return false;
    }
    for (size_t i = 0; i < a->dims.size(); i++) {
        long long ca = a->dims[i].count();
        long long cb = b->dims[i].count();
        if (ca >= 0 && cb >= 0 && ca != cb) {
            return false;
        }
    }
    if (a->dimensioned() && (a->structure != b->structure || (a->tight() && a->bitsPerEntry != b->bitsPerEntry))) {
        return false;
    }
    TableShape* ea = a->entryShape();
    TableShape* eb = b->entryShape();
    if (ea == eb) {
        return true;
    }
    if (ea->specified != eb->specified || ea->order != eb->order) {
        return false;
    }
    if (ea->hasEntryType != eb->hasEntryType) {
        return false;
    }
    if (ea->hasEntryType) {
        return equivalent(ea->entryType, eb->entryType) && ea->packing == eb->packing;
    }
    if (ea->specified && (ea->variable != eb->variable || ea->wordsPerEntry != eb->wordsPerEntry)) {
        return false;
    }
    const auto& ia = ea->items;
    const auto& ib = eb->items;
    if (ia.size() != ib.size()) {
        return false;
    }
    for (size_t i = 0; i < ia.size(); i++) {
        const TableItemSymbol* x = ia[i];
        const TableItemSymbol* y = ib[i];
        if (!equivalent(x->type, y->type)) {
            return false;
        }
        if (ea->specified ? (x->word != y->word || x->bit != y->bit) : packing(ea, x) != packing(eb, y)) {
            return false;
        }
    }
    return true;
}

char Types::packing(const TableShape* entry, const TableItemSymbol* item) {
    if (item->packing != ' ') {
        return item->packing;
    }
    if (entry->packing != ' ') {
        return entry->packing;
    }
    return item->owner != nullptr && item->owner->tight() ? 'D' : 'N';
}

bool Types::equivalentBlocks(BlockShape* a, BlockShape* b) const {
    BlockShape* x = a->contents();
    BlockShape* y = b->contents();
    if (x == y) {
        return true;
    }
    if (x->order != y->order || x->components.size() != y->components.size() || x->overlays != y->overlays) {
        return false;
    }
    for (size_t i = 0; i < x->components.size(); i++) {
        Type tx;
        Type ty;
        if (!typeOf(x->components[i], tx) || !typeOf(y->components[i], ty) || !equivalent(tx, ty)) {
            return false;
        }
    }
    return true;
}

bool Types::typeOf(Symbol* s, Type& out) {
    if (auto* i = s->as<ItemSymbol>()) {
        out = i->type;
    } else if (auto* t = s->as<TableSymbol>()) {
        out = Type::Table(t->shape);
    } else if (auto* b = s->as<BlockSymbol>()) {
        out = Type::Block(b->shape);
    } else if (auto* ti = s->as<TableItemSymbol>()) {
        out = ti->type;
    } else {
        return false;
    }
    return true;
}

bool Types::implicitlyConvertible(const Type& from, const Type& to, bool booleanContext) const {
    if (from.isError() || to.isError()) {
        return true;
    }
    using K = Type::K;
    switch (to.k) {
        // a bit string is converted to any size, but not truncated to a boolean
        case K::Bit: return from.isBit() && (!booleanContext || from.size() <= to.size());
        // any integer type to any other
        case K::Int: return from.isInt();
        // floating to the same or greater precision
        case K::Float: return from.isFloat() && from.precision() <= to.precision();
        // fixed if scale and fraction of the target are at least as large
        case K::Fixed: return from.isFixed() && from.scale() <= to.scale() && from.fraction() <= to.fraction();
        // character strings to any size
        case K::Char: return from.isChar();
        // equivalent pointers, typed to untyped, NULL to any pointer
        case K::Pointer:
            return from.k == K::NullPointer || (from.isPointer() && (to.untyped() || equivalent(from, to)));
        // status types that differ only in size
        case K::Status: return from.isStatus() && from.list->equivalent(*to.list);
        // no implicit table conversions
        case K::Table: return from.isTable() && equivalent(from, to);
        case K::Block: return from.isBlock() && equivalent(from, to);
        default: return false;
    }
}

long long Types::bitSize(const Type& t) const {
    using K = Type::K;
    switch (t.k) {
        case K::Bit: return t.size();
        case K::Int: return t.sign ? t.size() + 1 : t.size();
        case K::Fixed: return t.scale() + t.fraction() + 1LL;
        case K::Float: return m.floatBits(t.precision());
        case K::Char: return static_cast<long long>(t.size()) * m.bitsInByte;
        case K::Pointer:
        case K::NullPointer: return m.bitsInPointer;
        case K::Status: return t.list->isSigned() ? t.size() + 1LL : t.size();
        case K::Table: return tableBits(t.table);
        case K::Block:
            return t.block->contents()->laidOut ? static_cast<long long>(t.block->contents()->words) * m.bitsInWord : -1;
        default: return -1;
    }
}

long long Types::tableBits(TableShape* s) const {
    TableShape* e = s->entryShape();
    if (!s->dimensioned() && e->hasEntryType && !s->tight()) {
        // an entry whose type class is not table: the item (6.3.8, Note)
        return bitSize(e->entryType);
    }
    int wpe = s->wordsPerEntry > 0 ? s->wordsPerEntry : e->wordsPerEntry;
    long long n = s->entries();
    if (n < 0 || (!s->laidOut && !e->laidOut)) {
        return -1;
    }
    if (s->tight()) {
        if (!s->dimensioned()) {
            return s->bitsPerEntry;
        }
        int perWord = std::max(1, m.bitsInWord / std::max(1, s->bitsPerEntry));
        long long full = (n - 1) / perWord;
        long long last = n - full * perWord;
        return full * m.bitsInWord + last * s->bitsPerEntry;
    }
    return n * wpe * m.bitsInWord;
}

long long Types::storageBits(const Type& t) const {
    if (t.isInt()) {
        int size = m.implInt(t.size());
        int bits = size < 0 ? t.size() : size;
        return t.sign ? bits + 1LL : bits;
    }
    if (t.isFixed()) {
        int size = m.implFixed(t.scale(), t.fraction());
        return (size < 0 ? t.precision() : size) + 1LL;
    }
    return bitSize(t);
}

long long Types::entryWidth(TableShape* s) const {
    TableShape* e = s->entryShape();
    if (e->specified) {
        return e->entryStarBit ? storageBits(e->entryType) : bitSize(e->entryType);
    }
    return e->entryBits > 0 ? e->entryBits : storageBits(e->entryType);
}

long long Types::itemWidth(const TableItemSymbol* item) const {
    const TableShape* owner = item->owner;
    bool packed = owner->specified || owner->tight() || packing(owner, item) != 'N';
    return packed ? item->bits : storageBits(item->type);
}

Type Types::signedOfSize(int size) const {
    int implemented = m.implInt(size);
    return Type::Int(true, implemented < 0 ? size : implemented);
}

// ---------------------------------------------------------------- value rules

Value ValueOps::integer(TokenKind op, const BigInt& x, const BigInt& y) const {
    switch (op) {
        case TokenKind::PLUS: return Value::Int(x + y);
        case TokenKind::MINUS: return Value::Int(x - y);
        case TokenKind::STAR: return Value::Int(x * y);
        case TokenKind::SLASH:
        case TokenKind::MOD: {
            if (y.signum() == 0) {
                throw Violation{"5.1.1/C4", std::string("the right operand of ") + (op == TokenKind::SLASH ? "/" : "MOD")
                                                    + " must be non-zero (5.1.1)"};
            }
            // quotient truncated towards zero; AA MOD BB = AA - (AA/BB)*BB (5.1.1)
            BigInt q = x / y;
            return Value::Int(op == TokenKind::SLASH ? q : x - q * y);
        }
        case TokenKind::POWER:
            if (y.signum() == 0) {
                return Value::Int(BigInt(1));
            }
            if (y.signum() > 0) {
                if (x.abs() <= BigInt(1)) {
                    return Value::Int(x.signum() < 0 && !y.testBit(0) ? BigInt(1) : x);
                }
                if (y.bitLength() > 16) {
                    return Value();
                }
                return Value::Int(x.pow(y.toInt()));
            }
            // 1 / (base ** abs(power)), truncated: zero unless the base is 1 or -1 (5.1.1)
            if (x.signum() == 0) {
                throw Violation{"5.1.1/C4", "zero raised to a negative power divides by zero (5.1.1)"};
            }
            if (x.abs() == BigInt(1)) {
                return Value::Int(x.signum() < 0 && y.testBit(0) ? BigInt(-1) : BigInt(1));
            }
            return Value::Int(BigInt(0));
        default:
            throw std::logic_error("integer operator");
    }
}

void ValueOps::checkInteger(const Type& t, const BigInt& v) const {
    if (!Machine::inRange(t, v)) {
        throw Violation{"5.1.1/C1", "the value " + v.str() + " is outside the range of " + t.str() + " (5.1.1)"};
    }
}

Value ValueOps::floating(TokenKind op, const BigDec& x, const BigDec& y, bool integerPower, const Type& t) const {
    int digits = floatDigits(t);
    char mode = m.floatResultMode();
    int quotient = Machine::quotientDigits(digits, mode);
    BigDec v;
    switch (op) {
        case TokenKind::PLUS:
            v = x + y;
            break;
        case TokenKind::MINUS:
            v = x - y;
            break;
        case TokenKind::STAR:
            v = x * y;
            break;
        case TokenKind::SLASH:
            if (y.signum() == 0) {
                throw Violation{"5.1.2/C7", "the divisor must be non-zero (5.1.2)"};
            }
            v = x.divide(y, quotient, Rounding::HalfUp);
            break;
        case TokenKind::POWER:
            if (integerPower) {
                BigInt n = y.toBigInt();
                if (n.abs().bitLength() > 16) {
                    return Value();
                }
                BigDec p = x.abs().pow(n.abs().toInt());
                if (n.signum() < 0) {
                    if (p.signum() == 0) {
                        throw Violation{"5.1.2/C7", "zero raised to a negative power divides by zero (5.1.2)"};
                    }
                    p = BigDec(1).divide(p, quotient, Rounding::HalfUp);
                }
                v = x.signum() < 0 && n.testBit(0) ? -p : p;
            } else {
                if (x.signum() < 0) {
                    throw Violation{"5.1.2/C4", "the base of a floating exponentiation with a floating power"
                                                " must not be negative (5.1.2)"};
                }
                double d = std::pow(x.toDouble(), y.toDouble());
                if (std::isnan(d) || std::isinf(d) || (d == 0 && x.signum() != 0)) {
                    // zero is the power of zero only: any other base gives a value too small for a double
                    return Value();
                }
                v = BigDec::fromDouble(d);
            }
            break;
        default:
            throw std::logic_error("floating operator");
    }
    return Value::Real(Machine::roundFloat(v, digits, mode));
}

void ValueOps::checkFloat(const Type& t, const BigDec& v) const {
    if (!m.inFloatRange(v, t.precision())) {
        throw Violation{"5.1.2/C1",
                "the value " + Value::Real(v).str() + " is outside the range of " + t.str() + " (5.1.2)"};
    }
}

int ValueOps::fixedFraction(const Type& t) const {
    int implemented = m.implFixed(t.scale(), t.fraction());
    return implemented < 0 ? t.fraction() : implemented - t.scale();
}

// The decimal places of a quotient. The implemented precision of a fixed type has at most 63 bits
// and the scale is at least -127, so its values and the midpoints between them have at most 191
// fraction bits, and as many decimal places.
static constexpr int QUOTIENT_PLACES = 200;

// The quotient of two numbers, to be rounded or truncated to a fixed type. An exact quotient that
// needs more decimal places is replaced by a number between the same two neighboring multiples of
// 10**-200, so that every rounding gives the result of the exact one.
static BigDec quotient(const BigDec& x, const BigDec& y) {
    int raise = QUOTIENT_PLACES - (x.scale() - y.scale());
    BigInt a = raise > 0 ? x.unscaled() * BigInt::pow10(raise) : x.unscaled();
    BigInt b = raise < 0 ? y.unscaled() * BigInt::pow10(-raise) : y.unscaled();
    bool exact;
    BigDec q(divideRounded(a, b, Rounding::Down, &exact), QUOTIENT_PLACES);
    if (exact) {
        return q.stripTrailingZeros();
    }
    BigDec rest(BigInt(1), QUOTIENT_PLACES + 1);
    return x.signum() == y.signum() ? q + rest : q - rest;
}

Value ValueOps::fixed(TokenKind op, const BigDec& x, const BigDec& y, const Type& t) const {
    switch (op) {
        case TokenKind::PLUS: return Value::Real(x + y);
        case TokenKind::MINUS: return Value::Real(x - y);
        case TokenKind::STAR: return Value::Real(x * y);
        case TokenKind::SLASH: {
            if (y.signum() == 0) {
                throw Violation{"5.1.3/C5", "the divisor must be non-zero (5.1.3)"};
            }
            return Value::Real(Machine::roundFixed(quotient(x, y), fixedFraction(t), 'Z'));
        }
        default:
            throw std::logic_error("fixed operator");
    }
}

Value ValueOps::fixedQuotient(const BigDec& x, const BigDec& y) const {
    if (y.signum() == 0) {
        throw Violation{"5.1.3/C5", "the divisor must be non-zero (5.1.3)"};
    }
    return Value::Real(quotient(x, y));
}

void ValueOps::checkFixed(const Type& t, const BigDec& v) const {
    int pp = std::max(m.implFixed(t.scale(), t.fraction()), t.precision());
    int ff = pp - t.scale();
    if (v > Machine::maxFixed(t.scale(), ff) || v < Machine::minFixed(t.scale(), ff)) {
        throw Violation{"5.1.3/C1",
                "the value " + Value::Real(v).str() + " is outside the range of " + t.str() + " (5.1.3)"};
    }
}

std::optional<int> ValueOps::compare(const Value& x, const Value& y) {
    using K = Value::K;
    auto sign = [](long long a, long long b) { return a < b ? -1 : a > b ? 1 : 0; };
    switch (x.k) {
        case K::Int:
            if (y.isInt()) {
                return x.i.compare(y.i);
            }
            if (y.isNumber()) {
                return BigDec(x.i).compare(y.asNumber());
            }
            return std::nullopt;
        case K::Real:
            if (y.isNumber()) {
                return x.r.compare(y.asNumber());
            }
            return std::nullopt;
        case K::Chars:
            if (y.isChars()) {
                size_t n = std::max(x.s.size(), y.s.size());
                std::string a = x.s + std::string(n - x.s.size(), ' ');
                std::string b = y.s + std::string(n - y.s.size(), ' ');
                int c = a.compare(b);
                return c < 0 ? -1 : c > 0 ? 1 : 0;
            }
            return std::nullopt;
        case K::Bits:
            if (y.isBits()) {
                return x.i == y.i ? 0 : 1;
            }
            return std::nullopt;
        case K::Status:
            if (y.isStatus()) {
                return sign(x.rep, y.rep);
            }
            return std::nullopt;
        case K::Null:
            if (y.k == K::Null) {
                return 0;
            }
            if (y.k == K::Pointer) {
                return y.rep == 0 ? 0 : 1;
            }
            return std::nullopt;
        case K::Pointer:
            if (y.k == K::Null) {
                return x.rep == 0 ? 0 : 1;
            }
            if (y.k == K::Pointer) {
                return sign(x.rep, y.rep);
            }
            return std::nullopt;
        default:
            return std::nullopt;
    }
}

bool ValueOps::relation(TokenKind op, int c) {
    switch (op) {
        case TokenKind::EQ: return c == 0;
        case TokenKind::NE: return c != 0;
        case TokenKind::LT: return c < 0;
        case TokenKind::GT: return c > 0;
        case TokenKind::LE: return c <= 0;
        case TokenKind::GE: return c >= 0;
        default: throw std::logic_error("relational operator");
    }
}

Value ValueOps::logical(TokenKind op, const Value& x, const Value& y, int size) {
    BigInt res = op == TokenKind::AND ? x.i & y.i : op == TokenKind::OR ? x.i | y.i : op == TokenKind::XOR ? x.i ^ y.i
                                                                                                           : ~(x.i ^ y.i);
    return Value::Bits(res, size);
}

Value ValueOps::convert(const Value& v, const Type& from, const Type& to, char rounding, bool implicit) const {
    using K = Type::K;
    switch (to.k) {
        case K::Int: {
            BigInt r;
            if (v.isInt()) {
                r = v.i;
            } else if (v.isReal()) {
                r = Machine::roundInteger(v.r, rounding);
            } else if (v.isBits()) {
                int size = static_cast<int>(types_.bitSize(to));
                r = to.sign && v.i.testBit(size - 1) ? v.i - BigInt(1).shiftLeft(size) : v.i;
            } else {
                return Value();
            }
            if (!Machine::inRange(to, r)) {
                throw Violation{"7.0", "the value " + r.str() + " is not in the range of " + to.str()
                                               + ", so the conversion is illegal (7.0)"};
            }
            return Value::Int(r);
        }
        case K::Float: {
            if (v.isBits()) {
                return floatOfBits(v, to);
            }
            if (!v.isNumber()) {
                return Value();
            }
            BigDec r = Machine::roundFloat(v.asNumber(), floatDigits(to), implicit ? 'N' : rounding);
            if (!m.inFloatRange(r, to.precision())) {
                throw Violation{"7.0",
                        "the value " + Value::Real(r).str() + " is not in the range of " + to.str() + " (7.0)"};
            }
            return Value::Real(r);
        }
        case K::Fixed: {
            BigDec n;
            if (v.isBits()) {
                int size = static_cast<int>(types_.bitSize(to));
                BigInt raw = v.i.testBit(size - 1) ? v.i - BigInt(1).shiftLeft(size) : v.i;
                n = BigDec(raw) * Machine::pow2(-to.fraction());
            } else if (v.isNumber()) {
                n = v.asNumber();
            } else {
                return Value();
            }
            BigDec r = implicit ? n : Machine::roundFixed(n, fixedFraction(to), rounding);
            if (!inFixedRange(to, r)) {
                throw Violation{"7.0",
                        "the value " + Value::Real(r).str() + " is not in the range of " + to.str() + " (7.0)"};
            }
            return Value::Real(r);
        }
        case K::Bit: {
            Value rep = representation(v, from);
            if (!rep) {
                return Value();
            }
            return Value::Bits(rep.i, to.size());
        }
        case K::Char: {
            std::string s;
            if (v.isChars()) {
                s = v.s;
            } else if (v.isBits()) {
                s = decodeChars(v);
            } else {
                return Value();
            }
            size_t size = static_cast<size_t>(to.size());
            return Value::Chars(s.size() >= size ? s.substr(0, size) : s + std::string(size - s.size(), ' '));
        }
        case K::Status: {
            if (v.isStatus()) {
                return !v.s.empty() && to.list->contains(v.s) ? Value::Status(v.s, to.list->rep(v.s)) : Value();
            }
            if (v.isBits()) {
                long long rep = v.i.toLong();
                if (to.list->isSigned() && v.i.testBit(v.size - 1)) {
                    rep -= 1LL << v.size;
                }
                const std::string* c = to.list->constantWithRep(rep);
                if (c == nullptr) {
                    throw Violation{"7.0", "the bit string " + v.str() + " is not the representation of a status"
                                                   " constant of " + to.str() + " (7.0)"};
                }
                return Value::Status(*c, rep);
            }
            return Value();
        }
        case K::Pointer:
            return v.k == Value::K::Null || v.k == Value::K::Pointer ? v : Value();
        default:
            return Value();
    }
}

// The bits of IEEE 754 binary32 or binary64 that represent a floating value.
BigInt ValueOps::bitsOfFloat(const BigDec& v, const Type& t) const {
    int digits = floatDigits(t);
    double d = Machine::roundFloat(v, digits, 'N').toDouble();
    if (digits <= 24) {
        return BigInt(static_cast<long long>(std::bit_cast<uint32_t>(static_cast<float>(d))));
    }
    return BigInt(std::bit_cast<int64_t>(d));  // Value::Bits takes the low 64 bits
}

// The floating value that a bit string represents (7.0). Subnormal values are accepted, as they are
// at run time; an infinity or a NaN is no value.
Value ValueOps::floatOfBits(const Value& b, const Type& t) const {
    uint64_t raw = static_cast<uint64_t>(b.i.toLong());
    double d = floatDigits(t) <= 24 ? static_cast<double>(std::bit_cast<float>(static_cast<uint32_t>(raw)))
                                    : std::bit_cast<double>(raw);
    if (!std::isfinite(d)) {
        static const char* const HEX = "0123456789abcdef";
        std::string digits;
        for (uint64_t r = raw; r != 0; r >>= 4) {
            digits.insert(digits.begin(), HEX[r & 15]);
        }
        throw Violation{"", "the bits " + digits + " do not represent a floating value"};
    }
    return Value::Real(BigDec::fromDouble(d));
}

BigInt ValueOps::fieldValue(const Type& t, const BigDec& v, int width, char rounding) {
    int fraction = width - 1 - t.scale();
    BigDec r = Machine::roundFixed(v, fraction, rounding);
    BigInt units = (r * Machine::pow2(fraction)).toBigInt();
    if (units.bitLength() > width - 1) {
        throw Violation{"7.0", "the value " + Value::Real(r).str() + " is not in the range of " + t.str() + " (7.0)"};
    }
    return units;
}

bool ValueOps::inFixedRange(const Type& t, const BigDec& v) {
    return v <= Machine::maxFixed(t.scale(), t.fraction()) && v >= Machine::minFixed(t.scale(), t.fraction());
}

Value ValueOps::representation(const Value& v, const Type& t) const {
    switch (v.k) {
        case Value::K::Bits:
            return v;
        case Value::K::Int: {
            int size = static_cast<int>(types_.bitSize(t.isInt() ? t : m.literalType(v.i)));
            return Value::Bits(v.i & (BigInt(1).shiftLeft(size) - BigInt(1)), size);
        }
        case Value::K::Real:
            if (t.isFixed()) {
                int size = static_cast<int>(types_.bitSize(t));
                BigInt scaled = (v.r * Machine::pow2(t.fraction())).setScale(0, Rounding::Floor).toBigInt();
                return Value::Bits(scaled, size);
            }
            if (t.isFloat()) {
                return Value::Bits(bitsOfFloat(v.r, t), static_cast<int>(types_.bitSize(t)));
            }
            return Value();
        case Value::K::Chars: {
            BigInt bits;
            for (char ch : v.s) {
                bits = bits.shiftLeft(m.bitsInByte) | BigInt(static_cast<unsigned char>(ch) & ((1 << m.bitsInByte) - 1));
            }
            return Value::Bits(bits, static_cast<int>(v.s.size()) * m.bitsInByte);
        }
        case Value::K::Status:
            if (t.isStatus()) {
                return Value::Bits(BigInt(v.rep), static_cast<int>(types_.bitSize(t)));
            }
            return Value();
        default:
            return Value();
    }
}

std::string ValueOps::decodeChars(const Value& b) const {
    int n = b.size / m.bitsInByte;
    std::string sb;
    for (int i = 0; i < n; i++) {
        int shift = (n - 1 - i) * m.bitsInByte;
        sb += static_cast<char>(b.i.shiftRight(shift).toInt() & ((1 << m.bitsInByte) - 1));
    }
    return sb;
}

}  // namespace j73
