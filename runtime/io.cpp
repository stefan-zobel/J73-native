// The library J73IO: units, records, edited output, list-directed input, the program's
// arguments, random numbers, date and time.
#include <chrono>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "j73rt.h"
#include "rt_internal.h"
#include "rt_sys.h"
#include "support/bignum.h"

using j73::BigInt;

namespace {

const int MAXREC = 2048;
const int MAXBIT = 64;
enum { SYSERR = 0, SYSIN = 5, SYSOUT = 6 };
enum { NORM = 0, END_OF_FILE = 1, BUF = 2, DATA = 3, NOFILE = 4, NOTOPEN = 5, FAILED = 6 };

// The generator of RANINT and RANSET (Lewis, Goodman and Miller, 1969).
const int64_t MULTIPLIER = 16807;
const int64_t MODULUS = 2147483647;

struct Unit {
    bool input = false;
    bool output = false;
    bool standard = false;
    std::string path;                  // the file of an output unit
    bool hasPath = false;
    std::vector<std::string> records;  // the records of an input unit
    bool openEnd = false;              // whether the last record has no record end
    bool terminated = false;
    bool pendingStdin = false;         // standard input is read when it is first used
    size_t next = 0;
    bool scanningRecord = false;       // list-directed input is within a record
    std::string scanning;
    size_t pos = 0;
    std::string text;                  // what an output file unit has written
    std::string record;                // the record being composed
    int status = NOTOPEN;
    std::FILE* live = nullptr;         // standard output or standard error
};

Unit g_units[64];
std::vector<std::string> g_args;
int64_t g_state = 123457;
std::chrono::steady_clock::time_point g_started;

int clamp(int64_t v) { return v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : static_cast<int>(v); }

void load(Unit& u, const std::string& text) {
    u.records.clear();
    size_t start = 0;
    while (start < text.size()) {
        size_t nl = text.find('\n', start);
        if (nl == std::string::npos) {
            u.records.push_back(text.substr(start));
            break;
        }
        size_t end = nl > start && text[nl - 1] == '\r' ? nl - 1 : nl;
        u.records.push_back(text.substr(start, end - start));
        start = nl + 1;
    }
    u.openEnd = !text.empty() && text.back() != '\n';
    u.next = 0;
    u.scanningRecord = false;
    u.terminated = false;
}

Unit& unit(int64_t v) {
    Unit& u = g_units[clamp(v) & 63];
    if (u.pendingStdin) {
        std::string text;
        char buffer[65536];
        size_t n;
        while ((n = std::fread(buffer, 1, sizeof buffer, stdin)) > 0) {
            text.append(buffer, n);
        }
        load(u, text);
        u.pendingStdin = false;
    }
    return u;
}

std::string stripTrailing(const std::string& s) {
    size_t e = s.size();
    while (e > 0 && s[e - 1] == ' ') {
        e--;
    }
    return s.substr(0, e);
}

void append(Unit& u, const std::string& s) {
    if (!u.output) {
        u.status = NOTOPEN;
        return;
    }
    int room = MAXREC - static_cast<int>(u.record.size());
    if (static_cast<int>(s.size()) > room) {
        u.record.append(s, 0, static_cast<size_t>(room > 0 ? room : 0));
        u.status = BUF;
        return;
    }
    u.record += s;
    u.status = NORM;
}

// The text in a field of `width` characters; width 0 is the free format. False for a negative width.
bool field(const std::string& text, int width, std::string& out) {
    if (width < 0) {
        return false;
    }
    if (width == 0) {
        out = text;
    } else if (static_cast<int>(text.size()) > width) {
        out = std::string(static_cast<size_t>(width), '*');
    } else {
        out = std::string(static_cast<size_t>(width) - text.size(), ' ') + text;
    }
    return true;
}

void edit(Unit& u, const std::string& text, int width) {
    if (!u.output) {
        u.status = NOTOPEN;
        return;
    }
    std::string f;
    if (!field(text, width, f)) {
        u.status = DATA;
        return;
    }
    append(u, f);
}

void write(Unit& u, const std::string& s) {
    if (u.live != nullptr) {
        if (u.live == stderr) {
            std::fflush(stdout);
        }
        std::fwrite(s.data(), 1, s.size(), u.live);
        if (u.live == stderr) {
            std::fflush(stderr);
        }
    } else {
        u.text += s;
    }
}

void endRecord(Unit& u) {
    write(u, u.record + "\n");
    u.record.clear();
}

void flush(Unit& u) {
    if (u.live != nullptr) {
        write(u, u.record);
        u.record.clear();
        std::fflush(u.live);
        return;
    }
    if (!u.record.empty()) {
        u.text += u.record;
        u.record.clear();
    }
    if (u.hasPath) {
        std::ofstream out(u.path, std::ios::binary | std::ios::trunc);
        if (!out || !(out << u.text)) {
            u.status = FAILED;
        }
    }
}

void open(Unit& u, const std::string& name, bool input) {
    if (u.standard || u.input || u.output) {
        u.status = FAILED;
        return;
    }
    std::string path = stripTrailing(name);
    if (input) {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            u.status = NOFILE;
            return;
        }
        std::ostringstream ss;
        ss << in.rdbuf();
        load(u, ss.str());
        u.input = true;
    } else {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) {
            u.status = NOFILE;
            return;
        }
        u.text.clear();
        u.record.clear();
        u.path = path;
        u.hasPath = true;
        u.output = true;
    }
    u.status = NORM;
}

// The next item of list-directed input: items are separated by blanks, commas and record ends.
bool token(Unit& u, std::string& out) {
    if (!u.input) {
        u.status = NOTOPEN;
        return false;
    }
    while (true) {
        if (!u.scanningRecord) {
            if (u.next >= u.records.size()) {
                u.status = END_OF_FILE;
                return false;
            }
            u.scanning = u.records[u.next++];
            u.scanningRecord = true;
            u.pos = 0;
        }
        const std::string& r = u.scanning;
        while (u.pos < r.size() && (r[u.pos] == ' ' || r[u.pos] == ',')) {
            u.pos++;
        }
        if (u.pos >= r.size()) {
            u.scanningRecord = false;
            continue;
        }
        size_t start = u.pos;
        while (u.pos < r.size() && r[u.pos] != ' ' && r[u.pos] != ',') {
            u.pos++;
        }
        out = r.substr(start, u.pos - start);
        return true;
    }
}

bool isInteger(const std::string& s) {
    size_t i = !s.empty() && (s[0] == '+' || s[0] == '-') ? 1 : 0;
    if (i == s.size()) {
        return false;
    }
    for (; i < s.size(); i++) {
        if (s[i] < '0' || s[i] > '9') {
            return false;
        }
    }
    return true;
}

std::string beads(uint64_t bits, int bead, int width) {
    static const char BEADS[] = "0123456789ABCDEFGHIJKLMNOPQRSTUV";
    int count = (MAXBIT + bead - 1) / bead;
    std::string all;
    for (int i = count - 1; i >= 0; i--) {
        int shift = i * bead;
        // the count of a shift is taken modulo 64, and the digit from the low 32 bits of the result
        int d = shift >= 64 ? 0 : static_cast<int>(static_cast<uint32_t>(bits >> shift) & ((1u << bead) - 1));
        all += BEADS[d];
    }
    if (width == 0) {
        size_t first = all.find_first_not_of('0');
        return first == std::string::npos ? "0" : all.substr(first);
    }
    if (width >= static_cast<int>(all.size())) {
        return std::string(static_cast<size_t>(width) - all.size(), '0') + all;
    }
    size_t lost = all.size() - static_cast<size_t>(width);
    if (all.find_first_not_of('0') < lost) {
        return std::string(static_cast<size_t>(width), '*');
    }
    return all.substr(lost);
}

std::string text(const uint8_t* p, int64_t len) { return std::string(reinterpret_cast<const char*>(p), static_cast<size_t>(len)); }

// The text as a string of MAXREC characters would hold it: at most MAXREC characters.
std::string record(const uint8_t* p, int64_t len) { return text(p, len < MAXREC ? len : MAXREC); }

}  // namespace

namespace j73rt {

void startUnits(int argc, char** argv) {
    sys::binaryStandardStreams();
    g_started = std::chrono::steady_clock::now();
    for (int i = 1; i < argc; i++) {
        g_args.push_back(argv[i]);
    }
    Unit& err = g_units[SYSERR];
    err.output = true;
    err.standard = true;
    err.live = stderr;
    err.status = NORM;
    Unit& in = g_units[SYSIN];
    in.input = true;
    in.standard = true;
    in.pendingStdin = true;
    in.status = NORM;
    Unit& out = g_units[SYSOUT];
    out.output = true;
    out.standard = true;
    out.live = stdout;
    out.status = NORM;
}

void finishUnits() {
    for (Unit& u : g_units) {
        if (u.output) {
            flush(u);
        }
    }
    finishBus();
}

}  // namespace j73rt

extern "C" {

int64_t j73io_fstat(int64_t n) { return unit(n).status; }

void j73io_openin(int64_t n, const uint8_t* name, int64_t len) { open(unit(n), text(name, len), true); }

void j73io_openout(int64_t n, const uint8_t* name, int64_t len) { open(unit(n), text(name, len), false); }

void j73io_shutin(int64_t n) {
    Unit& u = unit(n);
    if (u.standard) {
        u.status = FAILED;
    } else if (!u.input) {
        u.status = NOTOPEN;
    } else {
        u.input = false;
        u.records.clear();
        u.scanningRecord = false;
        u.terminated = false;
        u.status = NORM;
    }
}

void j73io_shutout(int64_t n) {
    Unit& u = unit(n);
    if (u.standard) {
        u.status = FAILED;
    } else if (!u.output) {
        u.status = NOTOPEN;
    } else {
        u.status = NORM;
        flush(u);
        u.output = false;
        u.hasPath = false;
    }
}

void j73io_rewind(int64_t n) {
    Unit& u = unit(n);
    if (u.standard) {
        u.status = FAILED;
    } else if (!u.input) {
        u.status = NOTOPEN;
    } else {
        u.next = 0;
        u.scanningRecord = false;
        u.terminated = false;
        u.status = NORM;
    }
}

void j73io_input(int64_t n, uint8_t* out, int64_t* length) {
    Unit& u = unit(n);
    u.terminated = false;
    std::string r;
    bool have = false;
    if (!u.input) {
        u.status = NOTOPEN;
    } else {
        u.scanningRecord = false;
        if (u.next >= u.records.size()) {
            u.status = END_OF_FILE;
        } else {
            r = u.records[u.next++];
            u.terminated = !(u.openEnd && u.next == u.records.size());
            u.status = static_cast<int>(r.size()) > MAXREC ? BUF : NORM;
            if (static_cast<int>(r.size()) > MAXREC) {
                r.resize(MAXREC);
            }
            have = true;
        }
    }
    j73_cmove(out, MAXREC, reinterpret_cast<const uint8_t*>(r.data()), static_cast<int64_t>(r.size()));
    *length = have ? static_cast<int64_t>(r.size()) : 0;
}

uint64_t j73io_rectrm(int64_t n) { return unit(n).terminated ? 1 : 0; }

void j73io_output(int64_t n, const uint8_t* rec, int64_t len, int64_t length) {
    Unit& u = unit(n);
    if (!u.output) {
        u.status = NOTOPEN;
        return;
    }
    if (length < 0 || length > MAXREC) {
        u.status = DATA;
        return;
    }
    std::string s = record(rec, len);
    s.resize(static_cast<size_t>(length), ' ');
    append(u, s);
    int st = u.status;
    endRecord(u);
    u.status = st;
}

void j73io_puta(int64_t n, const uint8_t* p, int64_t len, int64_t width) {
    Unit& u = unit(n);
    int w = clamp(width);
    if (!u.output) {
        u.status = NOTOPEN;
    } else if (w < 0) {
        u.status = DATA;
    } else if (w == 0) {
        append(u, stripTrailing(record(p, len)));
    } else {
        // the text is a string of MAXREC characters; a wider field is filled with blanks
        std::string s = record(p, len);
        if (w <= MAXREC) {
            s.resize(static_cast<size_t>(w), ' ');
        } else {
            s.resize(MAXREC, ' ');
            s.append(static_cast<size_t>(w - MAXREC), ' ');
        }
        append(u, s);
    }
}

void j73io_puti(int64_t n, int64_t value, int64_t width) { edit(unit(n), std::to_string(value), clamp(width)); }

void j73io_putb(int64_t n, uint64_t bits, int64_t bead, int64_t width) {
    Unit& u = unit(n);
    if (!u.output) {
        u.status = NOTOPEN;
        return;
    }
    if (bead < 1 || bead > 5 || width < 0) {
        u.status = DATA;
        return;
    }
    append(u, beads(bits, static_cast<int>(bead), clamp(width)));
}

void j73io_putx(int64_t n, int64_t count) {
    Unit& u = unit(n);
    if (!u.output) {
        u.status = NOTOPEN;
    } else if (count < 0) {
        u.status = DATA;
    } else {
        append(u, std::string(static_cast<size_t>(count < MAXREC + 1 ? count : MAXREC + 1), ' '));
    }
}

void j73io_putt(int64_t n, int64_t column) {
    Unit& u = unit(n);
    if (!u.output) {
        u.status = NOTOPEN;
        return;
    }
    int64_t k = column - 1 - static_cast<int64_t>(u.record.size());
    append(u, k > 0 ? std::string(static_cast<size_t>(k < MAXREC + 1 ? k : MAXREC + 1), ' ') : std::string());
}

void j73io_endrec(int64_t n) {
    Unit& u = unit(n);
    if (!u.output) {
        u.status = NOTOPEN;
        return;
    }
    endRecord(u);
    u.status = NORM;
}

int64_t j73io_geti(int64_t n) {
    Unit& u = unit(n);
    std::string tok;
    if (!token(u, tok)) {
        return 0;
    }
    if (!isInteger(tok)) {
        u.status = DATA;
        return 0;
    }
    BigInt v = BigInt::parse(tok);
    if (!v.fitsLong()) {
        u.status = DATA;
        return 0;
    }
    u.status = NORM;
    return v.toLong();
}

int64_t j73io_argcnt(void) { return static_cast<int64_t>(g_args.size()); }

void j73io_getarg(int64_t index, uint8_t* out, int64_t* length) {
    bool have = index >= 1 && index <= static_cast<int64_t>(g_args.size());
    std::string a = have ? g_args[static_cast<size_t>(index - 1)] : std::string();
    if (static_cast<int>(a.size()) > MAXREC) {
        a.resize(MAXREC);
    }
    j73_cmove(out, MAXREC, reinterpret_cast<const uint8_t*>(a.data()), static_cast<int64_t>(a.size()));
    *length = have ? static_cast<int64_t>(a.size()) : -1;
}

void j73io_ranset(int64_t value) { g_state = 1 + BigInt(value).mod(BigInt(MODULUS - 1)).toLong(); }

int64_t j73io_ranint(int64_t low, int64_t high, int at) {
    BigInt count = BigInt(high) - BigInt(low) + BigInt(1);
    std::string call = "RANINT(" + std::to_string(low) + ", " + std::to_string(high) + ")";
    if (count.signum() <= 0) {
        j73rt::fail(at, nullptr, call + ": the range is empty");
    }
    if (count > BigInt(MODULUS - 1)) {
        j73rt::fail(at, nullptr, call + ": the range has more than 2**31-2 values");
    }
    g_state = g_state * MULTIPLIER % MODULUS;
    return low + (g_state - 1) * count.toLong() / (MODULUS - 1);
}

void j73io_getdat(uint8_t* out) {
    int y, mo, d, h, mi, s;
    j73rt::sys::localTime(y, mo, d, h, mi, s);
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%04d%02d%02d", y, mo, d);
    std::memcpy(out, buffer, 8);
}

void j73io_gettim(uint8_t* out) {
    int y, mo, d, h, mi, s;
    j73rt::sys::localTime(y, mo, d, h, mi, s);
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%02d%02d%02d", h, mi, s);
    std::memcpy(out, buffer, 6);
}

}  // extern "C"

// ---------------------------------------------------------------- numbers in records

namespace {

using j73::BigDec;

BigDec numberOf(uint64_t value, int64_t frac) {
    if (frac < 0) {
        return BigDec::fromDouble(j73_f64_of_bits_raw(value));
    }
    int64_t units;
    std::memcpy(&units, &value, sizeof units);
    return BigDec(BigInt(units)) * j73::pow2(-static_cast<int>(frac));
}

std::string fixedNotation(const BigDec& v, int digits) {
    BigDec r = v.setScale(digits, j73::Rounding::HalfUp);
    std::string s = r.abs().plain();
    return r.signum() < 0 ? "-" + s : s;
}

std::string scientific(const BigDec& v, int digits) {
    if (v.signum() == 0) {
        return "0" + (digits > 0 ? "." + std::string(static_cast<size_t>(digits), '0') : std::string()) + "E+00";
    }
    BigDec r = v.abs().round(digits + 1, j73::Rounding::HalfUp);
    int exponent = r.precision() - r.scale() - 1;
    std::string d = r.unscaled().str();
    d.resize(static_cast<size_t>(digits) + 1, '0');
    std::string s = v.signum() < 0 ? "-" : "";
    s += d[0];
    if (digits > 0) {
        s += "." + d.substr(1);
    }
    s += exponent < 0 ? "E-" : "E+";
    std::string e = std::to_string(exponent < 0 ? -exponent : exponent);
    return s + (e.size() < 2 ? "0" : "") + e;
}

bool isNumber(const std::string& s) {
    size_t i = !s.empty() && (s[0] == '+' || s[0] == '-') ? 1 : 0;
    size_t digits = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        i++;
        digits++;
    }
    if (i < s.size() && s[i] == '.') {
        i++;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            i++;
            digits++;
        }
    }
    if (digits == 0) {
        return false;
    }
    if (i < s.size() && (s[i] == 'E' || s[i] == 'e')) {
        i++;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
            i++;
        }
        size_t exp = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            i++;
            exp++;
        }
        if (exp == 0) {
            return false;
        }
    }
    return i == s.size();
}

double getNumber(Unit& u, int digits) {
    std::string tok;
    if (!token(u, tok)) {
        return 0;
    }
    if (!isNumber(tok)) {
        u.status = DATA;
        return 0;
    }
    BigDec r = j73::roundBinary(BigDec::parse(tok), digits, j73::Rounding::HalfEven);
    if (!j73rt::inFloatRange(r, digits)) {
        u.status = DATA;
        return 0;
    }
    u.status = NORM;
    return r.toDouble();
}

}  // namespace

extern "C" {

void j73io_putf(int64_t n, uint64_t value, int64_t frac, int64_t width, int64_t digits) {
    Unit& u = unit(n);
    if (digits < 0 || digits > 30) {
        u.status = u.output ? DATA : NOTOPEN;
        return;
    }
    edit(u, fixedNotation(numberOf(value, frac), static_cast<int>(digits)), clamp(width));
}

void j73io_pute(int64_t n, uint64_t value, int64_t frac, int64_t width, int64_t digits) {
    Unit& u = unit(n);
    if (digits < 0 || digits > 30) {
        u.status = u.output ? DATA : NOTOPEN;
        return;
    }
    edit(u, scientific(numberOf(value, frac), static_cast<int>(digits)), clamp(width));
}

double j73io_getf(int64_t n) { return getNumber(unit(n), 53); }

double j73io_getd(int64_t n) { return getNumber(unit(n), 53); }

double j73io_random(void) {
    g_state = g_state * MULTIPLIER % MODULUS;
    BigDec q = BigDec(BigInt(g_state)).divide(BigDec(BigInt(MODULUS)), 60, j73::Rounding::Down);
    return j73::roundBinary(q, 53, j73::Rounding::Down).toDouble();
}

double j73io_elapse(void) {
    auto now = std::chrono::steady_clock::now();
    long long nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(now - g_started).count();
    BigDec seconds(BigInt(nanos < 0 ? 0 : nanos), 9);
    return j73::roundBinary(seconds, 53, j73::Rounding::Down).toDouble();
}

}  // extern "C"
