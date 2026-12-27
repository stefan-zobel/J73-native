#include "lex/lexer.h"

namespace j73 {

namespace {
bool isLineEnd(char c) { return c == '\n' || c == '\r'; }
bool isSymbolStart(char c) {
    return names::isLetter(c) || names::isDigit(c) || std::string_view("$'\"%+-*/=<>@():,;!.").find(c) != std::string_view::npos;
}
}  // namespace

Lexer::Lexer(const SourceText* source, Diagnostics& diags) : source_(source), text_(source->text()), diags_(diags) {}

bool Lexer::skipSpace(bool comments, bool quoteComments) {
    int start = pos_;
    while (!atEnd()) {
        char c = text_[pos_];
        if (c == ' ' || isLineEnd(c)) {
            pos_++;
        } else if (comments && (c == '%' || (c == '"' && quoteComments))) {
            comment(c);
        } else {
            break;
        }
    }
    return pos_ > start;
}

// A <comment> (8.4): it ends at the next delimiter of the same kind.
void Lexer::comment(char delimiter) {
    int start = pos_;
    pos_++;
    size_t end = text_.find(delimiter, pos_);
    if (end == std::string::npos) {
        pos_ = static_cast<int>(text_.size());
        diags_.error(span(start), std::string("comment is not terminated by ") + delimiter + " (8.4)");
    } else {
        pos_ = static_cast<int>(end) + 1;
    }
}

bool Lexer::onlySpaceLeft() {
    int save = pos_;
    int mark = diags_.mark();
    skipSpace(true, false);
    bool result = atEnd();
    pos_ = save;
    diags_.truncate(mark);
    return result;
}

bool Lexer::nextCharIs(char c) {
    int save = pos_;
    int mark = diags_.mark();
    skipSpace(true, false);
    bool result = at(pos_) == c;
    pos_ = save;
    diags_.truncate(mark);
    return result;
}

Token Lexer::next() {
    bool space = skipSpace(true, true) || pos_ == 0;
    while (true) {
        if (atEnd()) {
            int n = static_cast<int>(text_.size());
            return Token{TokenKind::EOF_, "", Span(source_, n, n), true};
        }
        char c = text_[pos_];
        if (names::isLetter(c) || c == '$') {
            return word(space);
        }
        if (names::isDigit(c) || (c == '.' && names::isDigit(at(pos_ + 1)))) {
            return number(space);
        }
        if (c == '\'') {
            return characterLiteral(space);
        }
        Token t;
        if (op(space, t)) {
            return t;
        }
        // not a character of the language outside literals and comments (8.1)
        int start = pos_;
        while (!atEnd() && !isSymbolStart(text_[pos_]) && text_[pos_] != ' ' && !isLineEnd(text_[pos_])) {
            pos_++;
        }
        if (pos_ == start) {
            pos_++;
        }
        diags_.error(span(start), "'" + replaceAll(text_.substr(start, pos_ - start), "\t", "\\t")
                + "' is not a J73 symbol; such characters may appear only in character literals"
                  " and comments (8.1)");
        skipSpace(true, true);
        space = true;
    }
}

// A name, a single letter, or a reserved word.
Token Lexer::word(bool space) {
    int start = pos_;
    pos_++;
    while (!atEnd() && names::isNamePart(text_[pos_])) {
        pos_++;
    }
    std::string spelling = text_.substr(start, pos_ - start);
    if (spelling.size() == 1) {
        if (spelling == "$") {
            diags_.error(span(start), "a name has at least two characters (8.2.1)");
            return Token{TokenKind::NAME, spelling, span(start), space};
        }
        return Token{TokenKind::LETTER, spelling, span(start), space};
    }
    TokenKind reserved;
    if (reservedWord(upper(spelling), reserved)) {
        return Token{reserved, spelling, span(start), space};
    }
    return Token{TokenKind::NAME, spelling, span(start), space};
}

// A numeric literal, or a bit literal.
Token Lexer::number(bool space) {
    int start = pos_;
    // <bit-literal> ::= <bead-size> B ' <bead>... '   (8.3.2)
    int digitsEnd = pos_;
    while (names::isDigit(at(digitsEnd))) {
        digitsEnd++;
    }
    if (digitsEnd > pos_ && (at(digitsEnd) == 'B' || at(digitsEnd) == 'b') && at(digitsEnd + 1) == '\'') {
        return bitLiteral(start, digitsEnd, space);
    }
    pos_ = digitsEnd;
    bool real = false;
    if (at(pos_) == '.') {
        real = true;
        pos_++;
        while (names::isDigit(at(pos_))) {
            pos_++;
        }
    }
    if ((at(pos_) == 'E' || at(pos_) == 'e')
            && (names::isDigit(at(pos_ + 1))
                    || ((at(pos_ + 1) == '+' || at(pos_ + 1) == '-') && names::isDigit(at(pos_ + 2))))) {
        real = true;
        pos_ += 2;
        while (names::isDigit(at(pos_))) {
            pos_++;
        }
    }
    std::string t = upper(text_.substr(start, pos_ - start));
    return Token{real ? TokenKind::REAL_LITERAL : TokenKind::INTEGER_LITERAL, t, span(start), space};
}

Token Lexer::bitLiteral(int start, int digitsEnd, bool space) {
    std::string size = text_.substr(start, digitsEnd - start);
    int beadSize = size.size() == 1 ? size[0] - '0' : 0;
    pos_ = digitsEnd + 2;
    std::string beads;
    bool closed = false;
    while (!atEnd()) {
        char c = text_[pos_];
        if (c == '\'') {
            pos_++;
            closed = true;
            break;
        }
        if (isLineEnd(c)) {
            pos_++;
            continue;
        }
        int v = beadValue(c);
        if (v < 0) {
            diags_.error(Span(source_, pos_, pos_ + 1), std::string("'") + c + "' is not a bead (8.3.2)");
        } else if (beadSize >= 1 && beadSize <= 5 && v >= 1 << beadSize) {
            diags_.error(Span(source_, pos_, pos_ + 1), std::string("bead '") + c + "' does not fit in bead size "
                    + std::to_string(beadSize) + " (8.3.2, Table 8-1)");
        }
        beads += upperChar(c);
        pos_++;
    }
    if (beadSize < 1 || beadSize > 5) {
        diags_.error(span(start), "the bead size of a bit literal is 1, 2, 3, 4 or 5 (8.3.2)");
    }
    if (!closed) {
        diags_.error(span(start), "bit literal is not terminated by ' (8.3.2)");
    } else if (beads.empty()) {
        diags_.error(span(start), "a bit literal has at least one bead (8.3.2)");
    }
    return Token{TokenKind::BIT_LITERAL, size + "B'" + beads + "'", span(start), space};
}

int Lexer::beadValue(char c) {
    char u = upperChar(c);
    if (u >= '0' && u <= '9') {
        return u - '0';
    }
    if (u >= 'A' && u <= 'V') {
        return u - 'A' + 10;
    }
    return -1;
}

Token Lexer::characterLiteral(bool space) {
    int start = pos_;
    pos_++;
    std::string value;
    bool closed = false;
    while (!atEnd()) {
        char c = text_[pos_];
        if (c == '\'') {
            if (at(pos_ + 1) == '\'') {
                value += '\'';
                pos_ += 2;
                continue;
            }
            pos_++;
            closed = true;
            break;
        }
        if (isLineEnd(c)) {
            pos_++;
            continue;
        }
        value += c;
        pos_++;
    }
    if (!closed) {
        diags_.error(span(start), "character literal is not terminated by ' (8.3.4)");
    } else if (value.empty()) {
        diags_.error(span(start), "a character literal contains at least one character (8.3.4)");
    }
    return Token{TokenKind::CHARACTER_LITERAL, value, span(start), space};
}

bool Lexer::op(bool space, Token& out) {
    int start = pos_;
    char c = text_[pos_];
    TokenKind k;
    int n = 1;
    switch (c) {
        case '+': k = TokenKind::PLUS; break;
        case '-': k = TokenKind::MINUS; break;
        case '/': k = TokenKind::SLASH; break;
        case '=': k = TokenKind::EQ; break;
        case '@': k = TokenKind::AT; break;
        case '(': k = TokenKind::LPAREN; break;
        case ')': k = TokenKind::RPAREN; break;
        case ':': k = TokenKind::COLON; break;
        case ',': k = TokenKind::COMMA; break;
        case ';': k = TokenKind::SEMICOLON; break;
        case '!': k = TokenKind::BANG; break;
        case '*':
            if (at(pos_ + 1) == '*') { k = TokenKind::POWER; n = 2; } else { k = TokenKind::STAR; }
            break;
        case '<':
            if (at(pos_ + 1) == '=') { k = TokenKind::LE; n = 2; }
            else if (at(pos_ + 1) == '>') { k = TokenKind::NE; n = 2; }
            else { k = TokenKind::LT; }
            break;
        case '>':
            if (at(pos_ + 1) == '=') { k = TokenKind::GE; n = 2; } else { k = TokenKind::GT; }
            break;
        default: return false;
    }
    pos_ += n;
    out = Token{k, text_.substr(start, n), span(start), space};
    return true;
}

std::optional<Token> Lexer::defineString() {
    bool space = skipSpace(true, false);
    int start = pos_;
    if (at(pos_) != '"') {
        return std::nullopt;
    }
    pos_++;
    int bodyStart = pos_;
    while (!atEnd()) {
        if (text_[pos_] == '"') {
            if (at(pos_ + 1) == '"') {
                pos_ += 2;
                continue;
            }
            std::string body = text_.substr(bodyStart, pos_ - bodyStart);
            pos_++;
            return Token{TokenKind::DEFINE_STRING, body, span(start), space};
        }
        pos_++;
    }
    diags_.error(span(start), "define string is not terminated by \" (2.4)");
    return Token{TokenKind::DEFINE_STRING, text_.substr(bodyStart), span(start), space};
}

std::optional<std::vector<std::string>> Lexer::actualDefineParameters() {
    int save = pos_;
    skipSpace(false, false);
    if (at(pos_) != '(') {
        pos_ = save;
        return std::nullopt;
    }
    int listStart = pos_;
    pos_++;
    std::vector<std::string> params;
    while (true) {
        int afterComma = pos_;
        while (at(pos_) == ' ') {
            pos_++;
        }
        if (at(pos_) == '"') {
            int start = pos_;
            pos_++;
            std::string p;
            bool closed = false;
            while (!atEnd()) {
                char c = text_[pos_];
                if (c == '"') {
                    if (at(pos_ + 1) == '"') {
                        p += '"';
                        pos_ += 2;
                        continue;
                    }
                    pos_++;
                    closed = true;
                    break;
                }
                p += c;
                pos_++;
            }
            if (!closed) {
                diags_.error(span(start), "quoted define parameter is not terminated by \" (2.4.1)");
                return params;
            }
            params.push_back(p);
            while (at(pos_) == ' ') {
                pos_++;
            }
        } else {
            pos_ = afterComma;
            int start = pos_;
            int depth = 0;
            while (!atEnd()) {
                char c = text_[pos_];
                if (isLineEnd(c)) {
                    diags_.error(span(start), "an unquoted define parameter ends on its line (8.2)");
                    return params;
                }
                if (c == '(') {
                    depth++;
                } else if (c == ')') {
                    if (depth == 0) {
                        break;
                    }
                    depth--;
                } else if (c == ',' && depth == 0) {
                    break;
                }
                pos_++;
            }
            std::string p = text_.substr(start, pos_ - start);
            // the parameter starts with its first non-blank character
            size_t first = p.find_first_not_of(" \t\n\r\f\v");
            params.push_back(first == std::string::npos ? "" : p.substr(first));
        }
        if (at(pos_) == ',') {
            pos_++;
        } else if (at(pos_) == ')') {
            pos_++;
            return params;
        } else {
            diags_.error(span(listStart), "actual define parameter list is not terminated by ) (2.4.1)");
            return params;
        }
    }
}

}  // namespace j73
