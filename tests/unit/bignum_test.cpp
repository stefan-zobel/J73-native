// Checks the big numbers against the results of java.math in data/bignum.txt
// (written by tools/BignumCases.java).
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "support/bignum.h"

using namespace j73;

namespace {

BigDec dec(const std::string& s) {
    size_t blank = s.find(' ');
    return BigDec(BigInt::parse(s.substr(0, blank)), std::stoi(s.substr(blank + 1)));
}

std::string show(const BigDec& d) { return d.unscaled().str() + " " + std::to_string(d.scale()); }

Rounding mode(const std::string& s) {
    return s == "FLOOR" ? Rounding::Floor : s == "DOWN" ? Rounding::Down : s == "HALF_UP" ? Rounding::HalfUp
                                                                                           : Rounding::HalfEven;
}

std::string hexBits(double d) {
    uint64_t u;
    std::memcpy(&u, &d, sizeof u);
    std::ostringstream ss;
    ss << std::hex << u;
    return ss.str();
}

double fromHex(const std::string& s) {
    uint64_t u = std::stoull(s, nullptr, 16);
    double d;
    std::memcpy(&d, &u, sizeof d);
    return d;
}

std::string compute(const std::vector<std::string>& f) {
    const std::string& op = f[0];
    if (op[0] != 'd' || op == "div") {
        BigInt a = BigInt::parse(f[1]);
        if (op == "not") return (~a).str();
        if (op == "bitlen") return std::to_string(a.bitLength());
        if (op == "long") return std::to_string(a.toLong());
        if (op == "shl") return a.shiftLeft(std::stoi(f[2])).str();
        if (op == "shr") return a.shiftRight(std::stoi(f[2])).str();
        if (op == "testbit") return a.testBit(std::stoi(f[2])) ? "1" : "0";
        if (op == "pow") return a.pow(std::stoi(f[2])).str();
        BigInt b = BigInt::parse(f[2]);
        if (op == "add") return (a + b).str();
        if (op == "sub") return (a - b).str();
        if (op == "mul") return (a * b).str();
        if (op == "div") return (a / b).str();
        if (op == "rem") return (a % b).str();
        if (op == "mod") return a.mod(b).str();
        if (op == "and") return (a & b).str();
        if (op == "or") return (a | b).str();
        if (op == "xor") return (a ^ b).str();
        if (op == "cmp") return std::to_string(a.compare(b));
        return "unknown operation " + op;
    }
    if (op == "dparse") return show(BigDec::parse(f[1]));
    if (op == "dfrom") return show(BigDec::fromDouble(fromHex(f[1])));
    BigDec x = dec(f[1]);
    if (op == "dstrip") return show(x.stripTrailingZeros());
    if (op == "dplain") return x.plain();
    if (op == "dprec") return std::to_string(x.precision());
    if (op == "dint") return x.toBigInt().str();
    if (op == "ddouble") return hexBits(x.toDouble());
    if (op == "dscale") return show(x.setScale(std::stoi(f[2]), mode(f[3])));
    if (op == "dround") return show(x.round(std::stoi(f[2]), mode(f[3])));
    BigDec y = dec(f[2]);
    if (op == "dadd") return show(x + y);
    if (op == "dsub") return show(x - y);
    if (op == "dmul") return show(x * y);
    if (op == "dcmp") return std::to_string(x.compare(y));
    if (op == "ddiv") return show(x.divide(y, std::stoi(f[3]), mode(f[4])));
    return "unknown operation " + op;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: bignum_test DATA_FILE\n";
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    if (!in) {
        std::cerr << "no file " << argv[1] << "\n";
        return 2;
    }
    std::string line;
    int count = 0;
    int bad = 0;
    while (std::getline(in, line)) {
        std::vector<std::string> f;
        size_t start = 0;
        while (true) {
            size_t tab = line.find('\t', start);
            f.push_back(line.substr(start, tab == std::string::npos ? tab : tab - start));
            if (tab == std::string::npos) {
                break;
            }
            start = tab + 1;
        }
        count++;
        std::string actual;
        try {
            actual = compute(f);
        } catch (const std::exception& e) {
            actual = std::string("exception: ") + e.what();
        }
        if (actual != f.back()) {
            if (++bad <= 10) {
                std::cerr << "line " << count << ": " << line << "\n  computed: " << actual << "\n";
            }
        }
    }
    std::cout << count << " cases, " << bad << " wrong\n";
    return bad == 0 && count > 0 ? 0 : 1;
}
