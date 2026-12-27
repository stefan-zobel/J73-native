// The semantic constraints of directives (1589C 9).
#pragma once

#include <set>
#include <string>
#include <vector>

#include "sema/model.h"

namespace j73 {

class Analyzer;

/// The semantic constraints of directives (9): where they may stand and what they name. The front
/// end has already checked the general placement (9.0) and that of compool-directives (9.1).
class Directives {
public:
    /// A region of the source text.
    struct Region {
        std::string source;
        int start = 0;
        int end = 0;
        bool contains(const Span& s) const;
        static Region of(const Span& s);
        static Region between(const Span& from, const Span& to);
    };
    /// The place between the heading and the body of a subroutine (9.3, 9.6).
    struct Heading {
        Region region;
        SubroutineSymbol* subroutine;
        bool declaration;
        bool linkage = false;
        bool reducible = false;
    };

    explicit Directives(Analyzer& analyzer) : a(analyzer) {}

    void setDirectives(const std::vector<const Directive*>& directives) { all_ = directives; }
    const std::vector<const Directive*>& all() const { return all_; }
    void scope(const Span& span, Scope* s) { scopes_.push_back({Region::of(span), s}); }
    /// The statements of a routine start at `first` and end with `body`; nested subroutines are excluded.
    void statements(const Span& first, const Span& body);
    void excludeFromStatements(const Span& s) { excluded_.push_back(Region::of(s)); }
    void noInitialize(const Span& s) { noInitialize_.push_back(Region::of(s)); }
    Heading* heading(const Span& heading, const Span& body, SubroutineSymbol* sub, bool declaration);
    void pair(Heading* declaration, Heading* definition);
    /// Whether an !ORDER directive immediately follows the BEGIN of a block-body-part or
    /// ordinary-table-body that spans `container` and whose first declaration is the first of
    /// `body` (9.11).
    bool orderIn(const Span& container, const std::vector<const Decl*>& body);
    void check();

private:
    struct ScopeRegion {
        Region region;
        Scope* scope;
    };
    void initialize(const Directive* d);
    void headingDirective(const Directive* d);
    bool afterStatement(const Directive* d) const;
    Scope* scopeAt(const Directive* d) const;
    void dataNames(const Directive* d, const NameList& names, const std::string& section);
    void trace(const Directive* d);

    Analyzer& a;
    std::vector<const Directive*> all_;
    std::set<const Directive*> claimed_;
    std::vector<ScopeRegion> scopes_;
    std::vector<Region> statementRegions_;
    std::vector<Region> excluded_;
    std::vector<Region> noInitialize_;
    std::vector<Heading*> headings_;
    /// Pairs of a subroutine-declaration and the definition of the same subroutine.
    std::vector<std::pair<Heading*, Heading*>> pairs_;
};

}  // namespace j73
