// Scans and parses the units of a program.
#pragma once

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "parse/parser.h"

namespace j73 {

/// A source file: its name without directories, and its text (UTF-8).
struct SourceUnit {
    std::string name;
    std::string text;
};

/// The compools the implementation supplies. A compool-directive or copy-directive whose file
/// name names none of the units finds them here; the name is compared without regard to case, and
/// a trailing `.jov` is ignored.
namespace system_library {
/// The names of the supplied compools.
const std::vector<std::string>& names();
/// The source text of the supplied compool with this file name, if there is one.
std::optional<std::string> text(const std::string& fileName);
}  // namespace system_library

/// Scans and parses the first unit of a set of source units. The other units are the files that
/// copy-directives (9.2.1) and compool-directives (9.1) name, and, for a complete program, the
/// procedure modules that are linked with it (9.0).
class FrontEnd {
public:
    explicit FrontEnd(std::vector<SourceUnit> units);

    /// Parses the first unit as `start`. For MODULE, every later unit that no directive names and
    /// that holds only procedure modules is parsed as well, and its modules are added to the
    /// result. A later unit that holds a compool or a main program is left out; unnamedUnits()
    /// reports it.
    ParseResult parse(StartSymbol start);
    /// The units after the first that no copy-directive or compool-directive has named so far.
    std::vector<const SourceUnit*> unnamedUnits() const;
    /// Scans and parses the unit with this file name as `start`, if there is such a unit.
    std::optional<ParseResult> parseUnit(const std::string& name, StartSymbol start);
    /// The text of a file: the unit of that name, or a compool of the system library.
    std::optional<std::string> file(const std::string& name);
    const std::vector<SourceUnit>& units() const { return units_; }

private:
    ParseResult parse(const SourceText* text, StartSymbol start, DefineScope& defines, Diagnostics& diags);
    void compool(const Directive* d, DefineScope& defines, Diagnostics& diags);

    std::vector<SourceUnit> units_;
    std::set<size_t> named_;  // the units that copy-directives or compool-directives have named
};

}  // namespace j73
