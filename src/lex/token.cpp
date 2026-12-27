#include "lex/token.h"

#include <unordered_map>

namespace j73 {

namespace {
struct Info {
    const char* name;
    const char* spelling;
    bool reserved;
    bool future;
};
const Info INFO[] = {
#define X(name, spelling, reserved, future) {#name, spelling, reserved != 0, future != 0},
    J73_TOKEN_KINDS(X)
#undef X
};
const Info& info(TokenKind k) { return INFO[static_cast<int>(k)]; }
}  // namespace

const char* kindName(TokenKind k) {
    switch (k) {
        case TokenKind::EOF_: return "EOF";
        case TokenKind::NULL_: return "NULL";
        default: return info(k).name;
    }
}

bool reservedWord(const std::string& upper, TokenKind& kind) {
    static const std::unordered_map<std::string, TokenKind> words = [] {
        std::unordered_map<std::string, TokenKind> m;
        for (int i = 0; i < static_cast<int>(sizeof INFO / sizeof INFO[0]); i++) {
            if (INFO[i].reserved) {
                m.emplace(kindName(static_cast<TokenKind>(i)), static_cast<TokenKind>(i));
            }
        }
        return m;
    }();
    auto it = words.find(upper);
    if (it == words.end()) {
        return false;
    }
    kind = it->second;
    return true;
}

bool isReserved(TokenKind k) { return info(k).reserved; }
bool isFutureReserved(TokenKind k) { return info(k).future; }

std::string kindDisplay(TokenKind k) {
    if (isReserved(k)) {
        return kindName(k);
    }
    if (info(k).spelling != nullptr) {
        std::string s = info(k).spelling;
        return s == "end of text" ? s : "'" + s + "'";
    }
    switch (k) {
        case TokenKind::NAME: return "name";
        case TokenKind::LETTER: return "letter";
        case TokenKind::INTEGER_LITERAL: return "integer literal";
        case TokenKind::REAL_LITERAL: return "real literal";
        case TokenKind::BIT_LITERAL: return "bit literal";
        case TokenKind::CHARACTER_LITERAL: return "character literal";
        case TokenKind::DEFINE_STRING: return "define string";
        case TokenKind::TEXT_DIRECTIVE: return "directive";
        default: return kindName(k);
    }
}

std::string names::key(std::string_view spelling) {
    std::string u = upper(spelling);
    if (static_cast<int>(u.size()) > SIGNIFICANT) {
        u.resize(SIGNIFICANT);
    }
    return u;
}

std::string Token::display() const {
    switch (kind) {
        case TokenKind::NAME:
        case TokenKind::LETTER: return "'" + text + "'";
        case TokenKind::EOF_: return "end of text";
        case TokenKind::CHARACTER_LITERAL: return "character literal";
        case TokenKind::DEFINE_STRING: return "define string";
        case TokenKind::TEXT_DIRECTIVE: return "!" + text;
        default: return isReserved(kind) ? kindName(kind) : "'" + text + "'";
    }
}

}  // namespace j73
