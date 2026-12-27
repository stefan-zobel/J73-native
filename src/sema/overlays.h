// Checks overlay-declarations (1589C 2.6).
#pragma once

#include <set>
#include <string>
#include <vector>

#include "sema/declarations.h"
#include "sema/model.h"

namespace j73 {

class Analyzer;

class Overlays {
public:
    explicit Overlays(Analyzer& analyzer) : a(analyzer) {}

    void overlay(const decl::Overlay* d, Scope* s, const Declarations::Ctx& ctx);
    /// Records that an interference-directive relates two data names (9.5).
    void interference(Symbol* left, Symbol* right);
    /// Warns about absolute overlays that overlap one another without an interference-directive
    /// for their names: 9.5 says such overlap "must be stated by the use of an
    /// interference-directive".
    void checkOverlaps();

private:
    /// An overlay-declaration with an absolute address: its first word and its size in words.
    struct Absolute {
        const decl::Overlay* decl;
        long long first;
        long long words;
        std::vector<Symbol*> members;
    };
    void absolute(const decl::Overlay* d, Scope* s, const BigInt& address, const std::vector<Symbol*>& members);
    bool stated(const Absolute& x, const Absolute& y) const;
    long long words(const decl::OverlayExpression& expr, Scope* s);
    void elements(const decl::OverlayExpression& expr, NameList& names, Scope* s);

    Analyzer& a;
    /// The data objects that an overlay-declaration of the current analysis has placed.
    std::set<Symbol*> placed_;
    /// The overlay-declarations with an absolute address of the current analysis.
    std::vector<Absolute> absolutes_;
    /// The pairs of data names that interference-directives relate (9.5), in both orders.
    std::set<std::pair<Symbol*, Symbol*>> interferences_;
};

}  // namespace j73
