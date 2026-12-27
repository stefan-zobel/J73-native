// j73n: the command line of the compiler.
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "driver/platform.h"
#include "emit_c/emit_c.h"
#include "lower/lower.h"
#include "parse/front_end.h"
#include "sema/analyzer.h"

namespace {

using namespace j73;

const char* const USAGE =
        "usage: j73n compile [-o PROGRAM] [--emit-c FILE] [--cc COMPILER] [OPTIMIZATION] [DEVICES] FILE...\n"
        "       j73n run [OPTIMIZATION] [DEVICES] FILE... [-- ARGUMENT...]\n"
        "       j73n check [--start SYMBOL] [--tokens] [--ast] [--bound] FILE...\n"
        "       j73n parse [--start SYMBOL] [--tokens] [--ast] FILE...\n"
        "       j73n --version\n"
        "compile translates a complete program to a native program; run translates and runs it.\n"
        "OPTIMIZATION is -O0 (the default), -O1, -O2 (the same as -O), -O3 or -Os, and --march NAME\n"
        "and --mtune NAME, the processor to generate code for and to tune it for (native: this one).\n"
        "DEVICES are devices of J73BUS written in C: --device NAME registers the device whose object\n"
        "is j73bus_device_NAME, and --link FILE gives the C compiler a source file, object or library.\n"
        "SYMBOL is MODULE (the default), DECLARATIONS, STATEMENTS, FORMULA or DIRECTIVE.";

bool startSymbol(const std::string& s, StartSymbol& out) {
    static const std::pair<const char*, StartSymbol> all[] = {
            {"MODULE", StartSymbol::MODULE}, {"DECLARATIONS", StartSymbol::DECLARATIONS},
            {"STATEMENTS", StartSymbol::STATEMENTS}, {"FORMULA", StartSymbol::FORMULA},
            {"DIRECTIVE", StartSymbol::DIRECTIVE}};
    for (auto& [name, value] : all) {
        if (s == name) {
            out = value;
            return true;
        }
    }
    return false;
}

bool readUnit(const std::string& path, std::vector<SourceUnit>& units) {
    std::optional<std::string> text = platform::readFile(path);
    if (!text) {
        std::cerr << "error: no file " << path << "\n";
        return false;
    }
    units.push_back(SourceUnit{platform::fileName(path), *text});
    return true;
}

void warnUnnamed(const FrontEnd& fe) {
    for (const SourceUnit* u : fe.unnamedUnits()) {
        std::cerr << u->name << ": warning: this file is not used: only the first file is analyzed;"
                                " the others are read when a compool-directive or copy-directive names them,"
                                " or linked when they hold procedure modules\n";
    }
}

int frontEnd(const std::vector<std::string>& args) {
    bool check = args[0] == "check";
    bool bound = false;
    StartSymbol start = StartSymbol::MODULE;
    bool tokens = false;
    bool ast = false;
    std::vector<SourceUnit> units;
    for (size_t i = 1; i < args.size(); i++) {
        const std::string& a = args[i];
        if (a == "--start" && i + 1 < args.size()) {
            if (!startSymbol(args[++i], start)) {
                std::cerr << USAGE << "\n";
                return 2;
            }
        } else if (a == "--tokens") {
            tokens = true;
        } else if (a == "--ast") {
            ast = true;
        } else if (a == "--bound") {
            bound = true;
        } else if (a == "--profile" && i + 1 < args.size()) {
            i++;  // there is one target machine
        } else if (!readUnit(a, units)) {
            return 2;
        }
    }
    if (units.empty()) {
        std::cerr << "no file\n";
        return 2;
    }
    FrontEnd fe(units);
    if (tokens) {
        Diagnostics d;
        DefineScope scope;
        TokenStream ts(SourceText::make(units[0].name, units[0].text), d, scope,
                [&fe](const std::string& name) { return fe.file(name); });
        for (Token t = ts.next(true); !t.is(TokenKind::EOF_); t = ts.next(true)) {
            std::cout << t.span.root().position().str() << " " << kindName(t.kind) << " " << t.text << "\n";
        }
    }
    ParseResult r = fe.parse(start);
    warnUnnamed(fe);
    if (ast) {
        for (const Node* n : r.nodes) {
            std::cout << printTree(n) << "\n";
        }
        for (const Directive* d : r.directives) {
            std::cout << printTree(d) << "\n";
        }
    }
    for (const Diagnostic& d : r.diagnostics) {
        std::cerr << d.str() << "\n";
    }
    if (!check || r.hasErrors()) {
        return r.hasErrors() ? 1 : 0;
    }
    Analyzer analyzer(Profile::target(),
            [&fe](const std::string& name) { return fe.parseUnit(name, StartSymbol::MODULE); });
    Analysis analysis = analyzer.analyze(r);
    if (bound) {
        std::cout << printBound(analysis);
    }
    for (const Diagnostic& d : analysis.diagnostics) {
        std::cerr << d.str() << "\n";
    }
    return analysis.hasErrors() ? 1 : 0;
}

/// The C program of a complete J73 program; false after the diagnostics of a rejected program.
bool translate(const std::vector<std::string>& paths, const std::vector<std::string>& devices, std::string& c) {
    std::vector<SourceUnit> units;
    for (const std::string& p : paths) {
        if (!readUnit(p, units)) {
            return false;
        }
    }
    FrontEnd fe(units);
    ParseResult r = fe.parse(StartSymbol::MODULE);
    warnUnnamed(fe);
    for (const Diagnostic& d : r.diagnostics) {
        std::cerr << d.str() << "\n";
    }
    if (r.hasErrors()) {
        return false;
    }
    Analyzer analyzer(Profile::target(),
            [&fe](const std::string& name) { return fe.parseUnit(name, StartSymbol::MODULE); });
    Analysis analysis = analyzer.analyze(r);
    for (const Diagnostic& d : analysis.diagnostics) {
        std::cerr << d.str() << "\n";
    }
    if (analysis.hasErrors()) {
        return false;
    }
    try {
        ir::Module* m = lowerProgram(analyzer, analysis, paths.front());
        m->devices = devices;
        c = emitC(*m, true);
    } catch (const Unsupported& u) {
        std::string where = u.span.source != nullptr ? u.span.root().str() + ": " : std::string();
        std::cerr << where << "error: not yet supported: " << u.what << "\n";
        return false;
    }
    return true;
}

/// The options for the C compiler that a user can choose. The list is fixed: none of them changes
/// a result, which -ffast-math or -Ofast would do.
struct Optimization {
    std::string level = "-O0";
    std::string arch;
    std::string tune;
};

/// Takes an optimization option at args[i]; whether it was one. A name of a processor that could
/// be something else than a name sets `bad`.
bool optimizationOption(const std::vector<std::string>& args, size_t& i, Optimization& o, bool& bad) {
    const std::string& a = args[i];
    if (a == "-O") {
        o.level = "-O2";
        return true;
    }
    if (a == "-O0" || a == "-O1" || a == "-O2" || a == "-O3" || a == "-Os") {
        o.level = a;
        return true;
    }
    if ((a != "--march" && a != "--mtune") || i + 1 >= args.size()) {
        return false;
    }
    const std::string& value = args[++i];
    bool ok = !value.empty() && value[0] != '-';
    for (char ch : value) {
        ok = ok && ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')
                || ch == '-' || ch == '_' || ch == '.' || ch == '+');
    }
    if (!ok) {
        std::cerr << "error: " << a << " " << value << ": not the name of a processor\n";
        bad = true;
    }
    (a == "--march" ? o.arch : o.tune) = value;
    return true;
}

/// Whether an argument that is no known option looks like one; reports it.
bool unknownOption(const std::string& a) {
    if (a.size() < 2 || a[0] != '-') {
        return false;
    }
    std::cerr << "error: unknown option " << a << ", or its value is missing\n";
    return true;
}

/// Builds the native program from the C program with the C compiler; its exit status.
int build(const std::string& cFile, const std::string& program, const std::string& compiler,
        const Optimization& optimization, const std::vector<std::string>& links) {
    std::string runtime = platform::programDirectory();
    if (const char* dir = std::getenv("J73_RUNTIME")) {
        runtime = dir;
    }
    std::vector<std::string> command = {compiler, "-std=c11", optimization.level, "-g", "-ffp-contract=off",
            "-I" + runtime, "-o", program, cFile};
    if (!optimization.arch.empty()) {
        command.push_back("-march=" + optimization.arch);
    }
    if (!optimization.tune.empty()) {
        command.push_back("-mtune=" + optimization.tune);
    }
    command.insert(command.end(), links.begin(), links.end());
    command.insert(command.end(), {runtime + "/libj73rt.a", "-lstdc++", "-lm"});
#ifdef _WIN32
    command.push_back("-static");
#endif
    int status = platform::run(command);
    if (status != 0) {
        std::cerr << "error: the C compiler " << compiler << (status < 0 ? " did not start" : " reported errors") << "\n";
    }
    return status;
}

/// Takes --device NAME or --link FILE at args[i]; whether it was one of them. A name that is not
/// an identifier of C sets `bad`.
bool deviceOption(const std::vector<std::string>& args, size_t& i, std::vector<std::string>& devices,
        std::vector<std::string>& links, bool& bad) {
    const std::string& a = args[i];
    if ((a != "--device" && a != "--link") || i + 1 >= args.size()) {
        return false;
    }
    const std::string& value = args[++i];
    if (a == "--link") {
        links.push_back(value);
        return true;
    }
    bool ok = !value.empty();
    for (char ch : value) {
        ok = ok && ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_');
    }
    if (!ok) {
        std::cerr << "error: --device " << value << ": the name of a device has letters, digits and _ only\n";
        bad = true;
    }
    devices.push_back(value);
    return true;
}

/// The compiler that J73_CC names; without it the GCC of the release for Windows, which lies next to
/// the directory of j73n; without that the gcc of the search path.
std::string defaultCompiler() {
    const char* cc = std::getenv("J73_CC");
    if (cc != nullptr && *cc != '\0') {
        return cc;
    }
    std::string bundled = platform::programDirectory() + "/../gcc/bin/gcc" + platform::executableSuffix();
    return platform::fileExists(bundled) ? bundled : "gcc";
}

int compile(const std::vector<std::string>& args) {
    std::vector<std::string> paths;
    std::string program;
    std::string emit;
    std::string compiler = defaultCompiler();
    Optimization optimization;
    std::vector<std::string> devices;
    std::vector<std::string> links;
    bool bad = false;
    for (size_t i = 1; i < args.size(); i++) {
        const std::string& a = args[i];
        if (deviceOption(args, i, devices, links, bad) || optimizationOption(args, i, optimization, bad)) {
            continue;
        }
        if (a == "-o" && i + 1 < args.size()) {
            program = args[++i];
        } else if (a == "--emit-c" && i + 1 < args.size()) {
            emit = args[++i];
        } else if (a == "--cc" && i + 1 < args.size()) {
            compiler = args[++i];
        } else if (unknownOption(a)) {
            bad = true;
        } else {
            paths.push_back(a);
        }
    }
    if (bad) {
        return 2;
    }
    if (paths.empty() || (program.empty() && emit.empty())) {
        std::cerr << USAGE << "\n";
        return 2;
    }
    std::string c;
    if (!translate(paths, devices, c)) {
        return 1;
    }
    if (!emit.empty() && !platform::writeFile(emit, c)) {
        std::cerr << "error: cannot write " << emit << "\n";
        return 2;
    }
    if (program.empty()) {
        return 0;
    }
    std::string cFile = emit;
    std::string dir;
    if (cFile.empty()) {
        dir = platform::temporaryDirectory();
        cFile = dir + "/program.c";
        platform::writeFile(cFile, c);
    }
    int status = build(cFile, program, compiler, optimization, links);
    if (!dir.empty()) {
        platform::removeDirectory(dir);
    }
    return status == 0 ? 0 : 2;
}

int run(const std::vector<std::string>& args) {
    std::vector<std::string> paths;
    std::vector<std::string> programArgs;
    Optimization optimization;
    std::vector<std::string> devices;
    std::vector<std::string> links;
    bool bad = false;
    for (size_t i = 1; i < args.size(); i++) {
        if (deviceOption(args, i, devices, links, bad) || optimizationOption(args, i, optimization, bad)) {
            continue;
        }
        if (args[i] == "--") {
            programArgs.assign(args.begin() + static_cast<long>(i) + 1, args.end());
            break;
        }
        if (unknownOption(args[i])) {
            bad = true;
            continue;
        }
        paths.push_back(args[i]);
    }
    if (bad) {
        return 2;
    }
    if (paths.empty()) {
        std::cerr << USAGE << "\n";
        return 2;
    }
    std::string c;
    if (!translate(paths, devices, c)) {
        return 1;
    }
    std::string dir = platform::temporaryDirectory();
    std::string cFile = dir + "/program.c";
    std::string program = dir + "/program" + platform::executableSuffix();
    platform::writeFile(cFile, c);
    int status = build(cFile, program, defaultCompiler(), optimization, links);
    if (status == 0) {
        std::vector<std::string> command = {program};
        command.insert(command.end(), programArgs.begin(), programArgs.end());
        status = platform::run(command);
    } else {
        status = 2;
    }
    platform::removeDirectory(dir);
    return status;
}

}  // namespace

int main(int argc, char** argv) {
    j73::platform::binaryStandardStreams();
    std::vector<std::string> args(argv + 1, argv + argc);
    if (args.size() == 1 && args[0] == "--version") {
        std::cout << "J73-native " << J73N_VERSION << "\n";
        return 0;
    }
    if (!args.empty() && (args[0] == "parse" || args[0] == "check")) {
        return frontEnd(args);
    }
    if (!args.empty() && args[0] == "compile") {
        return compile(args);
    }
    if (!args.empty() && args[0] == "run") {
        return run(args);
    }
    std::cerr << USAGE << "\n";
    return 2;
}
