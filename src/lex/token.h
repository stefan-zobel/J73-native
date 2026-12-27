// The symbols of J73 (1589C 8.2).
#pragma once

#include <string>

#include "support/source.h"

namespace j73 {

// The kinds of symbols. Reserved words (8.2.2) have one kind each; the words that 8.2.2 marks with
// an asterisk are reserved but have no meaning in J73.
#define J73_TOKEN_KINDS(X) \
    X(NAME, nullptr, 0, 0) X(LETTER, nullptr, 0, 0) \
    X(INTEGER_LITERAL, nullptr, 0, 0) X(REAL_LITERAL, nullptr, 0, 0) X(BIT_LITERAL, nullptr, 0, 0) \
    X(CHARACTER_LITERAL, nullptr, 0, 0) X(DEFINE_STRING, nullptr, 0, 0) \
    X(PLUS, "+", 0, 0) X(MINUS, "-", 0, 0) X(STAR, "*", 0, 0) X(SLASH, "/", 0, 0) X(POWER, "**", 0, 0) \
    X(EQ, "=", 0, 0) X(NE, "<>", 0, 0) X(LT, "<", 0, 0) X(GT, ">", 0, 0) X(LE, "<=", 0, 0) X(GE, ">=", 0, 0) \
    X(AT, "@", 0, 0) X(LPAREN, "(", 0, 0) X(RPAREN, ")", 0, 0) X(COLON, ":", 0, 0) X(COMMA, ",", 0, 0) \
    X(SEMICOLON, ";", 0, 0) X(BANG, "!", 0, 0) \
    X(TEXT_DIRECTIVE, nullptr, 0, 0) X(EOF_, "end of text", 0, 0) \
    X(ABORT, nullptr, 1, 0) X(ABS, nullptr, 1, 0) X(AND, nullptr, 1, 0) X(BEGIN, nullptr, 1, 0) \
    X(BIT, nullptr, 1, 0) X(BITSIZE, nullptr, 1, 0) X(BLOCK, nullptr, 1, 0) X(BY, nullptr, 1, 0) \
    X(BYREF, nullptr, 1, 0) X(BYRES, nullptr, 1, 0) X(BYTE, nullptr, 1, 0) X(BYTESIZE, nullptr, 1, 0) \
    X(BYVAL, nullptr, 1, 0) X(CASE, nullptr, 1, 0) X(COMPOOL, nullptr, 1, 0) X(CONDITION, nullptr, 1, 1) \
    X(CONSTANT, nullptr, 1, 0) X(DEF, nullptr, 1, 0) X(DEFAULT, nullptr, 1, 0) X(DEFINE, nullptr, 1, 0) \
    X(ELSE, nullptr, 1, 0) X(ENCAPSULATION, nullptr, 1, 1) X(END, nullptr, 1, 0) X(EQV, nullptr, 1, 0) \
    X(EXIT, nullptr, 1, 0) X(EXPORTS, nullptr, 1, 1) X(FALLTHRU, nullptr, 1, 0) X(FALSE, nullptr, 1, 0) \
    X(FIRST, nullptr, 1, 0) X(FOR, nullptr, 1, 0) X(FREE, nullptr, 1, 1) X(GOTO, nullptr, 1, 0) \
    X(HANDLER, nullptr, 1, 1) X(IF, nullptr, 1, 0) X(IN, nullptr, 1, 1) X(INLINE, nullptr, 1, 0) \
    X(INSTANCE, nullptr, 1, 0) X(INTERRUPT, nullptr, 1, 1) X(ITEM, nullptr, 1, 0) \
    X(LABEL, nullptr, 1, 0) X(LAST, nullptr, 1, 0) X(LBOUND, nullptr, 1, 0) X(LIKE, nullptr, 1, 0) \
    X(LOC, nullptr, 1, 0) X(MOD, nullptr, 1, 0) X(NENT, nullptr, 1, 0) X(NEW, nullptr, 1, 1) \
    X(NEXT, nullptr, 1, 0) X(NOT, nullptr, 1, 0) X(NULL_, nullptr, 1, 0) \
    X(NWDSEN, nullptr, 1, 0) X(OR, nullptr, 1, 0) X(OVERLAY, nullptr, 1, 0) X(PARALLEL, nullptr, 1, 0) \
    X(POS, nullptr, 1, 0) X(PROC, nullptr, 1, 0) X(PROGRAM, nullptr, 1, 0) X(PROTECTED, nullptr, 1, 1) \
    X(READONLY, nullptr, 1, 1) X(REC, nullptr, 1, 0) X(REF, nullptr, 1, 0) X(REGISTER, nullptr, 1, 1) \
    X(RENT, nullptr, 1, 0) X(REP, nullptr, 1, 0) X(RETURN, nullptr, 1, 0) X(SGN, nullptr, 1, 0) \
    X(SHIFTL, nullptr, 1, 0) X(SHIFTR, nullptr, 1, 0) X(SIGNAL, nullptr, 1, 1) \
    X(START, nullptr, 1, 0) X(STATIC, nullptr, 1, 0) X(STATUS, nullptr, 1, 0) X(STOP, nullptr, 1, 0) \
    X(TABLE, nullptr, 1, 0) X(TERM, nullptr, 1, 0) X(THEN, nullptr, 1, 0) X(TO, nullptr, 1, 1) \
    X(TRUE, nullptr, 1, 0) X(TYPE, nullptr, 1, 0) X(UBOUND, nullptr, 1, 0) X(UPDATE, nullptr, 1, 1) \
    X(WHILE, nullptr, 1, 0) X(WITH, nullptr, 1, 1) X(WORDSIZE, nullptr, 1, 0) \
    X(WRITEONLY, nullptr, 1, 1) X(XOR, nullptr, 1, 0) X(ZONE, nullptr, 1, 1)

enum class TokenKind {
#define X(name, spelling, reserved, future) name,
    J73_TOKEN_KINDS(X)
#undef X
};

/// The name of the kind, as in the token listing.
const char* kindName(TokenKind k);
/// The reserved word with this upper-case spelling; false if there is none.
bool reservedWord(const std::string& upper, TokenKind& kind);
bool isReserved(TokenKind k);
/// A word that 8.2.2 reserves "for future extensions" and that has no meaning in J73.
bool isFutureReserved(TokenKind k);
/// How the kind is shown in messages.
std::string kindDisplay(TokenKind k);

/// Spelling rules for names (1589C 8.1, 8.2.1).
namespace names {
/// "Only the first 31 characters of a J73 <name> are used to determine uniqueness."
constexpr int SIGNIFICANT = 31;
/// The key that identifies a name: upper case, cut to the significant characters.
std::string key(std::string_view spelling);
inline bool isLetter(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
inline bool isDigit(char c) { return c >= '0' && c <= '9'; }
inline bool isNamePart(char c) { return isLetter(c) || isDigit(c) || c == '$' || c == '\''; }
}  // namespace names

/// A symbol.
struct Token {
    TokenKind kind = TokenKind::EOF_;
    /// For a name or letter the spelling as written; for a character literal or define string its
    /// contents; otherwise the symbol as written.
    std::string text;
    Span span;
    /// Whether a blank, a line end, a comment, or the boundary of a substituted text separates it
    /// from the preceding symbol. `(*` and `*)` are recognized from this (8.5).
    bool spaceBefore = false;

    std::string key() const { return names::key(text); }
    bool is(TokenKind k) const { return kind == k; }
    bool isLetter(char c) const { return kind == TokenKind::LETTER && upperChar(text[0]) == c; }
    bool isLetterIn(std::string_view letters) const {
        return kind == TokenKind::LETTER && letters.find(upperChar(text[0])) != std::string_view::npos;
    }
    /// How the token is shown in messages.
    std::string display() const;
};

}  // namespace j73
