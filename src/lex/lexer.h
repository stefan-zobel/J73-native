// Divides a text into symbols (1589C 8.2).
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "lex/token.h"

namespace j73 {

/// Divides a text into symbols. Define-calls are not handled here; see TokenStream.
///
/// An input record (8.2) is a line. Only comments, define strings, quoted define parameters, bit
/// literals, and character literals may extend across lines; the line ends inside a bit or
/// character literal are not part of its value.
class Lexer {
public:
    Lexer(const SourceText* source, Diagnostics& diags);

    const SourceText* source() const { return source_; }
    /// The offset of the next character to read.
    int offset() const { return pos_; }
    /// Continues reading at `offset`.
    void reset(int offset) { pos_ = offset; }

    /// Whether only blanks, line ends and % comments remain.
    bool onlySpaceLeft();
    /// Whether the next character after blanks, line ends and % comments is `c`. Reads nothing.
    bool nextCharIs(char c);
    /// The next symbol; EOF at the end of the text.
    Token next();
    /// Reads the define-string of a define-declaration (2.4); nothing if there is none.
    std::optional<Token> defineString();
    /// Reads the actual-define-parameter-list of a define-call (2.4.1), if the next character
    /// after blanks and line ends is a left parenthesis; otherwise reads nothing.
    std::optional<std::vector<std::string>> actualDefineParameters();

    /// The value of a bead (Table 8-1), or -1.
    static int beadValue(char c);

private:
    Span span(int start) const { return Span(source_, start, pos_); }
    char at(int i) const { return i < static_cast<int>(text_.size()) ? text_[i] : '\0'; }
    bool atEnd() const { return pos_ >= static_cast<int>(text_.size()); }
    bool skipSpace(bool comments, bool quoteComments);
    void comment(char delimiter);
    Token word(bool space);
    Token number(bool space);
    Token bitLiteral(int start, int digitsEnd, bool space);
    Token characterLiteral(bool space);
    bool op(bool space, Token& out);

    const SourceText* source_;
    const std::string& text_;
    Diagnostics& diags_;
    int pos_ = 0;
};

}  // namespace j73
