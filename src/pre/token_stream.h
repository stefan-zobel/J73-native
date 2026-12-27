// Define processing and text directives (1589C 2.4, 9.2).
#pragma once

#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "lex/lexer.h"

namespace j73 {

/// A define-declaration (1589C 2.4).
struct Definition {
    std::string name;              ///< the define-name as written
    std::vector<char> parameters;  ///< the formal define parameters, upper case
    bool hasParameterList;         ///< whether the declaration has a formal define parameter list
    std::string body;              ///< the text between the quotation marks, as written
    Span span;                     ///< the declaration
};

/// The define-names known at a point of the text, by scope (1589C 1.3.2, 2.4). A define-name is
/// known in the scope containing its declaration and may be redeclared in an inner scope. A name
/// declared in an inner scope for anything else hides an outer define-name of the same spelling.
class DefineScope {
public:
    DefineScope() { scopes_.emplace_back(); }
    /// Opens a scope: a module, a subroutine, or a program-body.
    void enter() { scopes_.emplace_back(); }
    /// Closes the innermost scope.
    void exit() {
        if (scopes_.size() > 1) {
            scopes_.pop_back();
        }
    }
    int depth() const { return static_cast<int>(scopes_.size()); }
    /// Declares a define-name in the innermost scope; returns the definition it replaces there.
    const Definition* define(const Definition* d);
    /// Declares a name that is not a define-name in the innermost scope.
    void declareOther(const std::string& name);
    /// The definition a name refers to, or null if it is not a define-name here.
    const Definition* lookup(const std::string& name) const;

private:
    std::vector<std::unordered_map<std::string, const Definition*>> scopes_;
};

/// Finds the text named by an implementation-dependent file name: the character literal of a
/// copy-directive (9.2.1) or the compool-file-name of a compool-directive (9.1).
using SourceResolver = std::function<std::optional<std::string>(const std::string&)>;

/// A source of symbols for the parser.
class TokenSource {
public:
    using Snapshot = std::shared_ptr<void>;
    virtual ~TokenSource() = default;
    /// The next symbol. With `expand` false, a name is returned as it is, even if it is a
    /// define-name: the parser asks for that where a name is being declared (2.4.1).
    virtual Token next(bool expand) = 0;
    /// A state to return to with rewind().
    virtual Snapshot snapshot() = 0;
    /// Returns to a state from snapshot(): the symbols after it are read again.
    virtual void rewind(const Snapshot& snapshot) = 0;
};

/// The symbols of a source unit after define-calls (2.4.1) and the text directives !COPY, !SKIP,
/// !BEGIN and !END (9.2) have been carried out.
///
/// The text is read through a stack of frames: the source unit at the bottom, then the expansions
/// of define-calls and the contents of copied files. A define-declaration is recorded as soon as
/// its symbols are read, so that it applies to the text that follows it; its symbols are still
/// passed on to the parser. The parser tells the DefineScope where scopes begin and end and which
/// names it declares.
///
/// A text directive is replaced by one TEXT_DIRECTIVE symbol, so that the parser can check where
/// it stands (9.0). The other directives are passed on as a BANG followed by their symbols; their
/// directive word is never expanded.
class TokenStream : public TokenSource {
public:
    TokenStream(const SourceText* unit, Diagnostics& diags, DefineScope& defines, SourceResolver resolver);

    DefineScope& defines() { return defines_; }
    Token next(bool expand) override;
    Snapshot snapshot() override;
    void rewind(const Snapshot& snapshot) override;

private:
    struct Frame {
        Lexer lexer;
        const Definition* definition;
    };
    struct State;

    Token raw();
    void defineDeclaration(const Token& define);
    bool expand(const Token& name);
    Lexer& currentLexer();
    std::string substitute(const Definition& d, const std::vector<std::string>& actuals, const Span& site);
    Token directive(const Token& bang);
    void pushBack(const Token& t);
    std::optional<char> optionalLetterAndSemicolon(const std::string& directive);
    void suppress(const Span& begin);
    void copy(const Token& file, const Span& site);
    Token poll();

    Diagnostics& diags_;
    DefineScope& defines_;
    SourceResolver resolver_;
    std::vector<Frame*> frames_;  // the innermost frame is the last
    std::deque<Token> pending_;
    bool crossed_ = false;
    std::vector<Token> openBegins_;  // the innermost is the last
    std::set<char> skipLetters_;
    bool skipAll_ = false;
};

}  // namespace j73
