/* The run-time library of J73-native, as the programs the compiler writes see it. */
#ifndef J73RT_H
#define J73RT_H

#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__GNUC__) || defined(__clang__)
#define J73_NORETURN __attribute__((noreturn))
#elif defined(_MSC_VER)
#define J73_NORETURN __declspec(noreturn)
#else
#define J73_NORETURN
#endif

#if defined(__GNUC__) && !defined(__clang__)
/* With -O3 GCC reports the copy of characters below for calls whose padding is never reached. */
#pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif
#if defined(__clang__)
/* A J73 program may compare a variable with itself, or a value of F 24 with a constant it cannot have. */
#pragma clang diagnostic ignored "-Wtautological-compare"
#pragma clang diagnostic ignored "-Wliteral-range"
#endif

/* A place in the source text: where a statement begins. */
typedef struct {
    const char* file;
    int line;
    int column;
} j73_site;

/* ---- the program */

/* Begins a program: its arguments and the places of its statements. */
void j73_start(int argc, char** argv, const j73_site* sites);
/* Ends a program normally: writes what the output units still hold; the exit status is 0. */
J73_NORETURN void j73_end(void);
/* A STOP statement; `has` tells whether it has a value. */
J73_NORETURN void j73_stop(int64_t code, int has, int at);
/* A run-time error at statement `at`: the message, and the constraint of the standard or null. */
J73_NORETURN void j73_fail(int at, const char* constraint, const char* message);
/* A subroutine that is not REC is invoked while it is active. */
J73_NORETURN void j73_fail_recursive(const char* name, int function, int at);
/* A function returns without a value assigned to its name. */
J73_NORETURN void j73_fail_no_result(const char* name, int at);

/* ---- integers (5.1.1): a result outside the range of its type is an error */

/* An operation whose result is outside the range of the type `type` ("S 31", "S 63"). op: + - * N(egate) A(bs). */
J73_NORETURN void j73_fail_int(char op, int64_t a, int64_t b, const char* type, int at);

static inline int64_t j73_add(int64_t a, int64_t b, int big, int at) {
    uint64_t r = (uint64_t)a + (uint64_t)b;
    int64_t s = (int64_t)r;
    if (((a ^ s) & (b ^ s)) < 0 || (!big && (s < -2147483648LL || s > 2147483647LL))) {
        j73_fail_int('+', a, b, big ? "S 63" : "S 31", at);
    }
    return s;
}

static inline int64_t j73_sub(int64_t a, int64_t b, int big, int at) {
    uint64_t r = (uint64_t)a - (uint64_t)b;
    int64_t s = (int64_t)r;
    if (((a ^ b) & (a ^ s)) < 0 || (!big && (s < -2147483648LL || s > 2147483647LL))) {
        j73_fail_int('-', a, b, big ? "S 63" : "S 31", at);
    }
    return s;
}

static inline int64_t j73_mul(int64_t a, int64_t b, int big, int at) {
#if defined(__GNUC__) || defined(__clang__)
    int64_t s;
    if (__builtin_mul_overflow(a, b, &s)) {
        j73_fail_int('*', a, b, big ? "S 63" : "S 31", at);
    }
#else
    int64_t s = (int64_t)((uint64_t)a * (uint64_t)b);
    if (a != 0 && (s / a != b || (a == -1 && b == INT64_MIN))) {
        j73_fail_int('*', a, b, big ? "S 63" : "S 31", at);
    }
#endif
    if (!big && (s < -2147483648LL || s > 2147483647LL)) {
        j73_fail_int('*', a, b, "S 31", at);
    }
    return s;
}

static inline int64_t j73_neg(int64_t a, int big, int at) {
    if (a == INT64_MIN || (!big && -a > 2147483647LL)) {
        j73_fail_int('N', a, 0, big ? "S 63" : "S 31", at);
    }
    return -a;
}

static inline int64_t j73_abs(int64_t a, int big, int at) {
    if (a == INT64_MIN || (!big && (a < -2147483647LL))) {
        j73_fail_int('A', a, 0, big ? "S 63" : "S 31", at);
    }
    return a < 0 ? -a : a;
}

/* Quotient truncated toward zero, remainder with AA MOD BB = AA - (AA/BB)*BB, and power. */
J73_NORETURN void j73_fail_divide(int mod, int at);
static inline int64_t j73_div(int64_t a, int64_t b, int big, int at) {
    if (b == 0) {
        j73_fail_divide(0, at);
    }
    if (b == -1) {
        return j73_neg(a, big, at);
    }
    return a / b; /* not larger in magnitude than the dividend, which is in the range */
}
static inline int64_t j73_mod(int64_t a, int64_t b, int big, int at) {
    (void)big;
    if (b == 0) {
        j73_fail_divide(1, at);
    }
    return b == -1 ? 0 : a % b;
}
int64_t j73_pow(int64_t a, int64_t b, int big, int at);

/* The value converted to an integer type with the range lo..hi (7.0). */
J73_NORETURN void j73_fail_convert_int(int64_t v, const char* type, int at);
static inline int64_t j73_to_int(int64_t v, int64_t lo, int64_t hi, const char* type, int at) {
    if (v < lo || v > hi) {
        j73_fail_convert_int(v, type, at);
    }
    return v;
}

/* ---- tables: fields of words. Bit 0 of a word is its most significant bit. */

/* The index on the scale of its dimension, checked against the bounds lo..hi. `names` are the
   status constants of a status dimension in the order of their representations, or null; `where`
   is the text that names the bounds, the dimension and the table. */
J73_NORETURN void j73_fail_index(int64_t v, const char* const* names, const char* where, int at);
static inline int64_t j73_index(int64_t v, int64_t lo, int64_t hi, const char* const* names, const char* where,
        int at) {
    if (v < lo || v > hi) {
        j73_fail_index(v, names, where, at);
    }
    return v - lo;
}

/* The field of `width` bits (1..64) that begins at bit `bit` of the words. */
static inline uint64_t j73_get(const uint64_t* w, int64_t bit, int width) {
    const uint64_t* p = w + (bit >> 6);
    int off = (int)(bit & 63);
    uint64_t v = p[0] << off;
    if (off + width > 64) {
        v |= p[1] >> (64 - off);
    }
    return v >> (64 - width);
}

/* The field as a two's complement integer. */
static inline int64_t j73_gets(const uint64_t* w, int64_t bit, int width) {
    uint64_t v = j73_get(w, bit, width);
    return (int64_t)(v << (64 - width)) >> (64 - width);
}

static inline void j73_put(uint64_t* w, int64_t bit, int width, uint64_t v) {
    uint64_t* p = w + (bit >> 6);
    int off = (int)(bit & 63);
    uint64_t mask = width == 64 ? ~(uint64_t)0 : (((uint64_t)1 << width) - 1);
    v &= mask;
    if (off + width <= 64) {
        int shift = 64 - off - width;
        p[0] = (p[0] & ~(mask << shift)) | (v << shift);
    } else {
        int low = off + width - 64; /* the bits in the second word */
        p[0] = (p[0] & ~(mask >> low)) | (v >> low);
        p[1] = (p[1] & (~(uint64_t)0 >> low)) | (v << (64 - low));
    }
}

/* The index of a dimension `*` of a formal table, checked against 0..count-1. */
J73_NORETURN void j73_fail_index_star(int64_t v, int64_t count, const char* where, int at);
static inline int64_t j73_index_star(int64_t v, int64_t count, const char* where, int at) {
    if (v < 0 || v >= count) {
        j73_fail_index_star(v, count, where, at);
    }
    return v;
}

/* The first bit of entry k of a tightly structured table. */
static inline int64_t j73_tight_bit(int64_t k, int64_t per_word, int64_t bits) {
    return (k / per_word) * 64 + (k % per_word) * bits;
}

/* The number of bits of a tight table of n entries. */
static inline int64_t j73_tight_bits(int64_t n, int64_t per_word, int64_t bits) {
    int64_t full = (n - 1) / per_word;
    return full * 64 + (n - full * per_word) * bits;
}

/* ---- bit strings of up to 64 bits, right-justified */

static inline uint64_t j73_mask(int64_t bits) { return bits >= 64 ? ~(uint64_t)0 : (((uint64_t)1 << bits) - 1); }
/* The bits as a two's complement integer of `size` bits. */
static inline int64_t j73_sext(uint64_t v, int64_t size) {
    return size >= 64 ? (int64_t)v : (int64_t)(v << (64 - size)) >> (64 - size);
}
/* The string with the field (a mask, shifted) replaced by the low bits of a value. */
static inline uint64_t j73_insert(uint64_t old, uint64_t value, uint64_t field, int64_t shift) {
    return (old & ~(field << shift)) | ((value & field) << shift);
}
static inline int64_t j73_min(int64_t a, int64_t b) { return a < b ? a : b; }
/* Checks a substring (first, count) of a string of `size` bits or bytes. variable: as a variable (6.1). */
J73_NORETURN void j73_fail_substring(int64_t first, int64_t count, int64_t size, int bit, int variable, int at);
static inline void j73_substring(int64_t first, int64_t count, int64_t size, int bit, int variable, int at) {
    if (count <= 0 || first < 0 || first >= size || count > size - first) {
        j73_fail_substring(first, count, size, bit, variable, at);
    }
}
/* BIT(x, first, count) of a string of `size` bits. */
static inline uint64_t j73_bit(uint64_t x, int64_t first, int64_t count, int64_t size, int at) {
    j73_substring(first, count, size, 1, 0, at);
    return (x >> (size - first - count)) & j73_mask(count);
}
/* SHIFTL and SHIFTR; a count outside 0..63 goes the checked way. */
uint64_t j73_shift_checked(uint64_t x, int64_t n, int64_t size, int left, int at);
static inline uint64_t j73_shift(uint64_t x, int64_t n, int64_t size, int left, int at) {
    if (n < 0 || n >= 64) {
        return j73_shift_checked(x, n, size, left, at);
    }
    return left ? (x << n) & j73_mask(size) : x >> n;
}
/* The characters of a string as bits, and bits as n characters. */
static inline uint64_t j73_chars_to_bits(const uint8_t* p, int64_t len, int64_t size) {
    uint64_t bits = 0;
    for (int64_t k = size > 8 ? size - 8 : 0; k < size; k++) {
        bits = (bits << 8) | (k < len ? p[k] : ' ');
    }
    return bits;
}
static inline uint8_t* j73_bits_to_chars(uint64_t bits, int64_t n, uint8_t* dst) {
    for (int64_t i = 0; i < n; i++) {
        int64_t shift = (n - 1 - i) * 8;
        dst[i] = shift >= 64 ? 0 : (uint8_t)(bits >> shift);
    }
    return dst;
}
/* The status value with this representation, of a list with `count` constants numbered from 0. */
int64_t j73_bits_to_status(uint64_t bits, int64_t size, int64_t count, const char* type, int at);
/* NEXT of a status value. */
int64_t j73_next_status(int64_t v, int64_t n, int64_t count, const char* const* names, int at);
/* How many characters of a string of `len` characters the substring (first, count) holds. */
static inline int64_t j73_sub_len(int64_t len, int64_t first, int64_t count) {
    int64_t n = len - first;
    return n < 0 ? 0 : n < count ? n : count;
}

/* The control item of a loop plus the value of the by-phrase, as a value of lo..hi. */
J73_NORETURN void j73_fail_step(int64_t v, int64_t by, const char* type, int at);
static inline int64_t j73_step(int64_t v, int64_t by, int64_t lo, int64_t hi, const char* type, int at) {
    int64_t s = (int64_t)((uint64_t)v + (uint64_t)by);
    if (((v ^ s) & (by ^ s)) < 0 || s < lo || s > hi) {
        j73_fail_step(v, by, type, at);
    }
    return s;
}

/* A case statement without a default option whose selector no case index represents. */
J73_NORETURN void j73_fail_case(int64_t v, const char* const* names, int at);
J73_NORETURN void j73_fail_case_bits(uint64_t v, int64_t size, int at);
J73_NORETURN void j73_fail_case_chars(const uint8_t* p, int64_t len, int64_t size, int at);

/* ---- floating values: F32 for up to 24 mantissa bits, F64 above

   Zero has no sign (5.1.2), so no operation may leave the negative zero of the machine: only a
   product, a quotient and a negation of zero could, and the bits of a program. Adding zero turns
   it into zero.

   Infinities and NaNs are not values of a floating type. No operation gives them, but the bits of
   a program can: a conversion, REP, an overlay, items that share bits. The program stops where it
   uses such bits as a value. The _raw functions take any bits: for an output parameter, which may
   be undefined when the subroutine is invoked (2.1, 3.3). */

J73_NORETURN void j73_fail_float_bits(uint64_t bits, int at);

static inline float j73_f32_of_bits_raw(uint64_t bits) {
    uint32_t raw = (uint32_t)bits;
    float f;
    memcpy(&f, &raw, sizeof f);
    return f + 0.0f;
}
static inline double j73_f64_of_bits_raw(uint64_t bits) {
    double d;
    memcpy(&d, &bits, sizeof d);
    return d + 0.0;
}
static inline float j73_f32_of_bits(uint64_t bits, int at) {
    if ((bits & 0x7F800000u) == 0x7F800000u) {
        j73_fail_float_bits(bits, at);
    }
    return j73_f32_of_bits_raw(bits);
}
static inline double j73_f64_of_bits(uint64_t bits, int at) {
    if ((bits & 0x7FF0000000000000u) == 0x7FF0000000000000u) {
        j73_fail_float_bits(bits, at);
    }
    return j73_f64_of_bits_raw(bits);
}
static inline uint64_t j73_bits_of_f32(float f) {
    uint32_t raw;
    memcpy(&raw, &f, sizeof raw);
    return raw;
}
static inline uint64_t j73_bits_of_f64(double d) {
    uint64_t bits;
    memcpy(&bits, &d, sizeof bits);
    return bits;
}

/* x op y, rounded to `digits` mantissa bits and checked against the range of the type (5.1.2).
   op: + - * / ^ (a floating power). */
double j73_f_op_exact(int64_t op, double x, double y, int64_t digits, const char* type, int at);
/* Whether a result of the machine is the value the standard asks for: finite and clearly a
   normalized number. */
static inline int j73_f_plain(double r, int64_t digits) {
    double a = r < 0 ? -r : r;
    return a <= 1.7976931348623157e308 && a > (digits <= 24 ? 1.17549435e-38 * 2 : 2.2250738585072014e-308 * 2);
}
static inline double j73_f_op(int64_t op, double x, double y, int64_t digits, const char* type, int at) {
    int single = digits <= 24;
    double r;
    switch (op) {
        case '+':
            r = single ? (double)((float)x + (float)y) : x + y;
            if (j73_f_plain(r, digits) || (r == 0 && x == -y)) {
                return r;
            }
            break;
        case '-':
            r = single ? (double)((float)x - (float)y) : x - y;
            if (j73_f_plain(r, digits) || (r == 0 && x == y)) {
                return r;
            }
            break;
        case '*':
            r = single ? (double)((float)x * (float)y) : x * y;
            if (j73_f_plain(r, digits)) {
                return r;
            }
            if (r == 0 && (x == 0 || y == 0)) {
                return 0;
            }
            break;
        case '/':
            if (y != 0) {
                r = single ? (double)((float)x / (float)y) : x / y;
                if (j73_f_plain(r, digits)) {
                    return r;
                }
                if (r == 0 && x == 0) {
                    return 0;
                }
            }
            break;
        default:
            break;
    }
    return j73_f_op_exact(op, x, y, digits, type, at);
}
/* x ** n for an integer n. */
double j73_f_powi(double x, int64_t n, int64_t digits, const char* type, int at);
/* Conversions (7.0); mode is R, T, Z, a blank or N (to the nearest value, ties to even). */
double j73_f_round(double x, int64_t digits, int64_t mode, const char* type, int at);
double j73_int_to_f_exact(int64_t v, int64_t digits, int64_t mode, const char* type, int at);
/* An integer of at most as many bits as the mantissa is a value of the format in every mode. */
static inline double j73_int_to_f(int64_t v, int64_t digits, int64_t mode, const char* type, int at) {
    int64_t limit = (int64_t)1 << (digits <= 24 ? 24 : 53);
    if (v >= -limit && v <= limit) {
        return (double)v;
    }
    return j73_int_to_f_exact(v, digits, mode, type, at);
}
int64_t j73_f_to_int(double x, int64_t mode, int64_t lo, int64_t hi, const char* type, int at);
/* The machine-specific functions (3.5). */
double j73_math(const char* name, double x, int64_t digits, const char* type, int at);
double j73_math2(const char* name, double y, double x, int64_t digits, const char* type, int at);
int64_t j73_floor(double x, int64_t ceiling, int at);

/* ---- fixed values: an integer of units of 2**-frac */

/* The value with `to` fraction bits instead of `from`; fewer bits are rounded in the mode. */
int64_t j73_fx_scale(int64_t v, int64_t from, int64_t to, int64_t mode, int at);
/* Checks -2**scale <= value <= 2**scale - 2**-range_frac. kind 0: a result of a formula (5.1.3),
   1: a conversion, 2: the conversion of a formula with an operator (7.0). */
int64_t j73_fx_range(int64_t v, int64_t frac, int64_t scale, int64_t range_frac, int64_t kind, const char* type,
        int at);
/* The integer that a field of `width` bits with `to` fraction bits holds after a store (4.1). */
int64_t j73_fx_field(int64_t v, int64_t from, int64_t to, int64_t mode, int64_t width, const char* type, int at);
/* The exact result of a op b ('+', '-' or '*'), brought to `to` fraction bits and checked against the
   range as by j73_fx_range; the result before that may need up to 126 bits. */
int64_t j73_fx_arith(int64_t op, int64_t a, int64_t fa, int64_t b, int64_t fb, int64_t to, int64_t mode, int64_t scale,
        int64_t range_frac, int64_t kind, const char* type, int at);
/* The product of two fixed values, checked as a result of a formula, where the exact product may need
   more than 63 bits: as an integer; as a floating value; as the integer that a field holds after a
   store, where the product is first converted to the type to_type unless that is empty. */
int64_t j73_fx_mul_to_int(int64_t a, int64_t fa, int64_t b, int64_t fb, int64_t mode, int64_t scale, int64_t range_frac,
        const char* type, int at);
double j73_fx_mul_to_f(int64_t a, int64_t fa, int64_t b, int64_t fb, int64_t scale, int64_t range_frac, const char* type,
        int64_t digits, int64_t mode, const char* to_type, int at);
int64_t j73_fx_mul_field(int64_t a, int64_t fa, int64_t b, int64_t fb, int64_t scale, int64_t range_frac,
        const char* type, int64_t to_scale, int64_t to_range_frac, const char* to_type, int64_t to, int64_t mode,
        int64_t width, const char* field_type, int at);
/* A value brought to `to` fraction bits and checked against the range. */
int64_t j73_fx_conv(int64_t v, int64_t from, int64_t to, int64_t mode, int64_t scale, int64_t range_frac, int64_t kind,
        const char* type, int at);
/* A fixed value divided by an integer, truncated toward zero at `to` fraction bits. */
int64_t j73_fx_div(int64_t x, int64_t from, int64_t y, int64_t to, int at);
/* The quotient of two fixed values, rounded once to `to` fraction bits. */
int64_t j73_fx_quot(int64_t x, int64_t fx, int64_t y, int64_t fy, int64_t to, int64_t mode, int64_t scale,
        int64_t range_frac, int64_t kind, const char* type, int at);
int64_t j73_fx_cmp(int64_t a, int64_t fa, int64_t b, int64_t fb);
int64_t j73_fx_to_int(int64_t v, int64_t frac, int64_t mode);
double j73_fx_to_f(int64_t v, int64_t frac, int64_t digits, int64_t mode, const char* type, int at);
/* A floating value as a fixed value with `to` fraction bits, checked as a conversion. */
int64_t j73_f_to_fx(double x, int64_t to, int64_t mode, int64_t scale, int64_t range_frac, const char* type,
        int at);

/* ---- character strings: `len` characters followed by as many blanks as the type has room for */

/* Stores the string in an item of n characters: truncated, or filled with blanks. */
static inline void j73_cmove(uint8_t* dst, int64_t n, const uint8_t* src, int64_t len) {
    int64_t k = len < n ? len : n;
    if (k > 0) {
        memmove(dst, src, (size_t)k);
    }
    if (n > k) {
        memset(dst + k, ' ', (size_t)(n - k));
    }
}
/* Compares two strings, the shorter extended with blanks: negative, zero or positive. */
static inline int j73_ccmp(const uint8_t* a, int64_t alen, const uint8_t* b, int64_t blen) {
    int64_t n = alen > blen ? alen : blen;
    for (int64_t i = 0; i < n; i++) {
        int x = i < alen ? a[i] : ' ';
        int y = i < blen ? b[i] : ' ';
        if (x != y) {
            return x < y ? -1 : 1;
        }
    }
    return 0;
}
/* Reads and writes n characters of a table field that begins at bit `bit`. */
uint8_t* j73_cget(const uint64_t* w, int64_t bit, int64_t n, uint8_t* dst);
void j73_cput(uint64_t* w, int64_t bit, int64_t n, const uint8_t* src, int64_t len);
/* Copies a table or a table entry: `bits` bits from `bit` of `to` receive the `from_bits` bits from
   `from_bit` of `from`, right-justified, with zeros in front or without the leading bits where the
   sizes differ. The two may overlap. */
void j73_table_assign(uint64_t* to, int64_t bit, int64_t bits, const uint64_t* from, int64_t from_bit,
        int64_t from_bits);
/* Copies a table entry of `words` words. The words of an entry of a parallel table do not follow each
   other: `step` and `from_step` are the distances between them, in words. The two may overlap. */
void j73_entry_assign(uint64_t* to, int64_t bit, int64_t step, const uint64_t* from, int64_t from_bit, int64_t from_step,
        int64_t words);

/* ---- the storage of the program: the words that pointers address (6.1). Word 0 is never used,
   so that the address 0 is NULL; static data follows from word 1 on in the lower half, and the
   automatic data of the invocations lies on a stack that grows down from the end. An address is
   the number of a word times 8, the number of locations in a word. */

#define J73_STORAGE_WORDS INT64_C(67108864)
extern uint64_t* j73_mem;

/* Makes the storage. */
void j73_storage(void);
/* Keeps the words of an overlay-declaration with an absolute address out of the stack (2.6). */
void j73_reserve(int64_t first, int64_t words);
/* Gives words their initial contents (2.1.6). */
void j73_load(int64_t first, int64_t words, const uint64_t* contents);
/* The words of an invocation: `words` words of zeros on the stack. */
uint64_t* j73_push(int64_t words, int at);
/* Gives them back, as zeros. */
void j73_pop(uint64_t* first, int64_t words);
/* A pointer that is dereferenced must be the address of a word of the storage (6.1). */
J73_NORETURN void j73_fail_pointer(int64_t a, int at);
/* Leaving invocations other than by a return (3.3, 4.7, 4.10). `j73_leaving` is not 0 while
   invocations are being terminated: -1 for an ABORT statement, otherwise the statement name that
   a GOTO to a formal statement name leads to. Each invocation that passes one of its statement
   names has a number of its own. */
extern int64_t j73_leaving;
int64_t j73_activation(void);
void j73_fail_abort(void);

static inline uint64_t* j73_at(int64_t a, int at) {
    if (a <= 0 || (a & 7) != 0 || (a >> 3) >= J73_STORAGE_WORDS) {
        j73_fail_pointer(a, at);
    }
    return j73_mem + (a >> 3);
}
/* LOC: the address of the word that holds bit `bit` of the words (6.3.1). */
static inline int64_t j73_loc(const uint64_t* w, int64_t bit) { return ((w - j73_mem) + (bit >> 6)) * 8; }
/* NEXT of a pointer (6.3.2). */
int64_t j73_next_pointer(int64_t a, int64_t n, int at);

/* ---- J73IO */

int64_t j73io_fstat(int64_t unit);
void j73io_openin(int64_t unit, const uint8_t* name, int64_t len);
void j73io_openout(int64_t unit, const uint8_t* name, int64_t len);
void j73io_shutin(int64_t unit);
void j73io_shutout(int64_t unit);
void j73io_rewind(int64_t unit);
/* The record into `record` (2048 characters, filled with blanks), its length into *length. */
void j73io_input(int64_t unit, uint8_t* record, int64_t* length);
uint64_t j73io_rectrm(int64_t unit);
void j73io_output(int64_t unit, const uint8_t* record, int64_t len, int64_t length);
void j73io_puta(int64_t unit, const uint8_t* text, int64_t len, int64_t width);
void j73io_puti(int64_t unit, int64_t value, int64_t width);
void j73io_putb(int64_t unit, uint64_t bits, int64_t bead, int64_t width);
void j73io_putx(int64_t unit, int64_t count);
void j73io_putt(int64_t unit, int64_t column);
void j73io_endrec(int64_t unit);
int64_t j73io_geti(int64_t unit);
/* value: the bits of a floating value (frac -1), or the units of a fixed value with frac fraction bits. */
void j73io_putf(int64_t unit, uint64_t value, int64_t frac, int64_t width, int64_t digits);
void j73io_pute(int64_t unit, uint64_t value, int64_t frac, int64_t width, int64_t digits);
double j73io_getf(int64_t unit);
double j73io_getd(int64_t unit);
double j73io_random(void);
double j73io_elapse(void);
int64_t j73io_argcnt(void);
void j73io_getarg(int64_t index, uint8_t* text, int64_t* length);
void j73io_ranset(int64_t value);
int64_t j73io_ranint(int64_t low, int64_t high, int at);
void j73io_getdat(uint8_t* text);
void j73io_gettim(uint8_t* text);

/* ---- the library J73BUS (the interface of a device is j73bus.h) */

/* BUSOPEN: the ordinal of the status. */
int64_t j73bus_open(const uint8_t* device, int64_t device_len, const uint8_t* options, int64_t options_len,
        int64_t base, int64_t words, int at);
/* BUSFRAME: whether the run continues. */
uint64_t j73bus_frame(int at);
/* BUSSHUT. */
void j73bus_shut(int at);

#ifdef __cplusplus
}
#endif

#endif
