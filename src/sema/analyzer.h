// Semantic analysis of a parsed text (1589C 1-9).
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "parse/parser.h"
#include "sema/declarations.h"
#include "sema/directives.h"
#include "sema/formulas.h"
#include "sema/layout.h"
#include "sema/machine.h"
#include "sema/model.h"
#include "sema/overlays.h"
#include "sema/preset_overlaps.h"
#include "sema/parameters.h"
#include "sema/statements.h"

namespace j73 {

/// This symbol as a `T`, or null if it is null or of another kind.
template <class T>
T* symAs(Symbol* s) {
    return s == nullptr ? nullptr : dynamic_cast<T*>(s);
}

/// Semantic analysis of a parsed text: resolves names, determines types and compile-time values,
/// lays out data, and checks the static constraints of the standard. The result is a bound tree.
class Analyzer {
public:
    /// Provides the parsed text of a compool module named by a compool-directive (9.1): the parse
    /// result of the unit with this file name, if there is one.
    using CompoolSource = std::function<std::optional<ParseResult>(const std::string&)>;

    Analyzer(const Profile& profile, CompoolSource compools);

    /// Analyzes a parse result without syntax errors.
    Analysis analyze(const ParseResult& parsed);

    void error(const Span& span, const std::string& message);
    void warning(const Span& span, const std::string& message);

    const Machine& machine;
    Types types;
    Diagnostics diags;
    Formulas formulas;
    Declarations declarations;
    Statements statements;
    Layout layout;
    Parameters parameters;
    Overlays overlays;
    PresetOverlaps presetOverlaps;
    Directives directives;
    /// Whether the formula being bound is the operand of a fixed conversion (5.1.3).
    bool inFixedConversion = false;

    /// Analyzes the heading and the declarations of a subroutine definition, once.
    void ensureSignature(SubroutineSymbol* sub);
    /// A subroutine-declaration (3.0): a REF'd subroutine, a formal subroutine, or the declaration
    /// of one defined here.
    void subroutineDeclaration(const decl::SubroutineDeclaration* d, Scope* s, const Declarations::Ctx& ctx);
    /// A DEF'd data declaration and a REF of the same name in a compool this module accesses must
    /// agree in name, type and all attributes (2.5.1).
    void checkExternalAgreement(Symbol* sym, const Name* n, Scope* s);

    void atDeclaration(const Decl* d, Scope* s);
    void noteCall(Scope* s, SubroutineSymbol* callee);
    void deferInline(const decl::Inline* d, Scope* s) { inlines_.emplace_back(d, s); }
    void deferStatementName(LabelSymbol* l, Scope* s) { statementNames_.emplace_back(l, s); }
    ControlLetter* controlLetter(char c) const;
    void pushLetter(ControlLetter* l) { letters_.push_back(l); }
    void popLetter() { letters_.pop_back(); }

private:
    struct Shared {
        std::map<std::string, Scope*> compoolCache;
        std::set<std::string> compoolsInProgress;
    };
    Analyzer(const Machine& machine, CompoolSource compools, std::shared_ptr<Shared> shared);

    Span fullSpan(const ParseResult& parsed) const;
    Scope* fragmentModule(Scope* system, const ParseResult& parsed);
    const BModule* module(const Module* m, Scope* system);
    void addModuleName(const Name* n, Scope* compool);
    void predeclare(const std::vector<const decl::SubroutineDefinition*>& defs, Scope* s);
    std::vector<const BRoutine*> subroutines(const std::vector<const decl::SubroutineDefinition*>& defs, Scope* s);
    const BRoutine* routine(const decl::Body* body, Scope* s, SubroutineSymbol* sub);
    void heading(SubroutineSymbol* sub, const decl::Heading* h, Scope* ss);
    void checkFormalsDeclared(SubroutineSymbol* sub);
    void importCompools(const std::vector<const Directive*>& all, const Span* module, Scope* compool);
    void importSymbol(Symbol* sym, Scope* compool, const Span& at);
    Scope* compoolScope(const std::string& fileName, const Span& at);
    void finish();
    bool reachesInline(SubroutineSymbol* from, SubroutineSymbol* target, std::set<SubroutineSymbol*>& seen);

    CompoolSource compools_;
    std::shared_ptr<Shared> shared_;
    std::vector<ControlLetter*> letters_;  // the innermost is the last
    std::vector<std::pair<const decl::Inline*, Scope*>> inlines_;
    std::vector<std::pair<LabelSymbol*, Scope*>> statementNames_;
    std::vector<std::pair<SubroutineSymbol*, SubroutineSymbol*>> declarationPairs_;
    std::map<SubroutineSymbol*, Directives::Heading*> headings_;
    std::map<SubroutineSymbol*, std::vector<SubroutineSymbol*>> calls_;
};

}  // namespace j73
