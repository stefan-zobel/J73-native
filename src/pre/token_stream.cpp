#include "pre/token_stream.h"

#include <algorithm>
#include <stdexcept>

namespace j73 {

const Definition* DefineScope::define(const Definition* d) {
    auto& scope = scopes_.back();
    std::string key = names::key(d->name);
    auto it = scope.find(key);
    const Definition* old = it == scope.end() ? nullptr : it->second;
    scope[key] = d;
    return old;
}

void DefineScope::declareOther(const std::string& name) { scopes_.back()[names::key(name)] = nullptr; }

const Definition* DefineScope::lookup(const std::string& name) const {
    std::string key = names::key(name);
    for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
        auto it = scope->find(key);
        if (it != scope->end()) {
            return it->second;
        }
    }
    return nullptr;
}

struct TokenStream::State {
    std::vector<std::pair<Frame*, int>> frames;
    std::deque<Token> pending;
    int diagnostics;
    bool crossed;
    std::vector<Token> openBegins;
    std::set<char> skipLetters;
    bool skipAll;
};

TokenStream::TokenStream(const SourceText* unit, Diagnostics& diags, DefineScope& defines, SourceResolver resolver)
    : diags_(diags), defines_(defines), resolver_(std::move(resolver)) {
    frames_.push_back(new Frame{Lexer(unit, diags), nullptr});
}

TokenSource::Snapshot TokenStream::snapshot() {
    auto s = std::make_shared<State>();
    for (Frame* f : frames_) {
        s->frames.emplace_back(f, f->lexer.offset());
    }
    s->pending = pending_;
    s->diagnostics = diags_.mark();
    s->crossed = crossed_;
    s->openBegins = openBegins_;
    s->skipLetters = skipLetters_;
    s->skipAll = skipAll_;
    return s;
}

void TokenStream::rewind(const Snapshot& snapshot) {
    const State& s = *static_cast<const State*>(snapshot.get());
    frames_.clear();
    for (auto& [frame, offset] : s.frames) {
        frame->lexer.reset(offset);
        frames_.push_back(frame);
    }
    pending_ = s.pending;
    diags_.truncate(s.diagnostics);
    crossed_ = s.crossed;
    openBegins_ = s.openBegins;
    skipLetters_ = s.skipLetters;
    skipAll_ = s.skipAll;
}

Token TokenStream::poll() {
    Token t = pending_.front();
    pending_.pop_front();
    return t;
}

// The next symbol, read from the frames, without define and directive processing.
Token TokenStream::raw() {
    while (true) {
        Frame* f = frames_.back();
        Token t = f->lexer.next();
        if (t.kind != TokenKind::EOF_ || frames_.size() == 1) {
            if (crossed_) {
                crossed_ = false;
                t.spaceBefore = true;
            }
            return t;
        }
        frames_.pop_back();
        crossed_ = true;
    }
}

Token TokenStream::next(bool expandNames) {
    if (!pending_.empty()) {
        return poll();
    }
    while (true) {
        Token t = raw();
        switch (t.kind) {
            case TokenKind::EOF_:
                for (auto b = openBegins_.rbegin(); b != openBegins_.rend(); ++b) {
                    diags_.error(b->span, "!BEGIN without a matching !END in the module (9.2.2)");
                }
                openBegins_.clear();
                return t;
            case TokenKind::DEFINE:
                defineDeclaration(t);
                return poll();
            case TokenKind::BANG:
                return directive(t);
            case TokenKind::NAME:
                if (expandNames && expand(t)) {
                    continue;
                }
                return t;
            default:
                return t;
        }
    }
}

// ---------------------------------------------------------------- define-declarations (2.4)

// Reads a define-declaration after its DEFINE, records it, and queues its symbols: DEFINE, the
// define-name, the formal parameter list, the define-string, and the semicolon.
void TokenStream::defineDeclaration(const Token& define) {
    pending_.push_back(define);
    Token name = raw();
    pending_.push_back(name);
    if (name.kind != TokenKind::NAME) {
        if (name.kind == TokenKind::LETTER) {
            diags_.error(name.span, "a define-name has at least two characters (2.4, 8.2.1)");
        } else {
            diags_.error(name.span, "define-name expected after DEFINE (2.4), found " + name.display());
            return;
        }
    }
    std::vector<char> params;
    bool hasList = false;
    Lexer* lx = &currentLexer();
    if (lx->nextCharIs('(')) {
        hasList = true;
        pending_.push_back(lx->next());
        while (true) {
            Token p = lx->next();
            pending_.push_back(p);
            if (p.kind != TokenKind::LETTER) {
                diags_.error(p.span, "a formal define parameter is a single letter (2.4), found " + p.display());
                return;
            }
            char c = upperChar(p.text[0]);
            if (std::find(params.begin(), params.end(), c) != params.end()) {
                diags_.error(p.span, std::string("the letter ") + c
                        + " appears twice in the formal define parameter list (2.4)");
            }
            params.push_back(c);
            Token sep = lx->next();
            pending_.push_back(sep);
            if (sep.kind == TokenKind::RPAREN) {
                break;
            }
            if (sep.kind != TokenKind::COMMA) {
                diags_.error(sep.span, "',' or ')' expected in the formal define parameter list (2.4)");
                return;
            }
        }
    }
    lx = &currentLexer();
    std::optional<Token> body = lx->defineString();
    if (!body) {
        Token found = lx->next();
        diags_.error(found.span, "define-string expected (2.4), found " + found.display());
        pending_.push_back(found);
        return;
    }
    pending_.push_back(*body);
    Token semi = raw();
    pending_.push_back(semi);
    Span span = define.span.to(semi.span);
    defines_.define(new Definition{name.text, params, hasList, body->text, span});
}

// ---------------------------------------------------------------- define-calls (2.4.1)

// Replaces a define-call by its expansion; returns false if `name` is no define-name.
bool TokenStream::expand(const Token& name) {
    const Definition* d = defines_.lookup(name.text);
    if (d == nullptr) {
        return false;
    }
    for (Frame* f : frames_) {
        if (f->definition == d) {
            diags_.error(name.span, "circular define-declarations: " + d->name
                    + " is called within its own expansion (2.4)");
            return false;
        }
    }
    std::vector<std::string> actuals;
    Span site = name.span;
    if (d->hasParameterList) {
        // When the name ends the text of an expansion, the list follows in the enclosing text
        // (2.4.1: scanning continues "as if the symbols found in the define-string had occurred
        // in the original text").
        std::optional<std::vector<std::string>> a = currentLexer().actualDefineParameters();
        if (!a) {
            diags_.error(name.span, "the define-call " + d->name + " needs an actual define parameter list (2.4.1)");
        } else {
            actuals = *a;
            Lexer& lx = frames_.back()->lexer;
            if (lx.source() == name.span.source) {
                site = Span(lx.source(), name.span.start, lx.offset());
            }
        }
        if (actuals.size() > d->parameters.size()) {
            diags_.error(site, "the define-call " + d->name + " has " + std::to_string(actuals.size())
                    + " actual parameters, more than its " + std::to_string(d->parameters.size())
                    + " formal parameters (2.4.1)");
        }
    }
    std::string text = substitute(*d, actuals, site);
    const SourceText* expansion =
            SourceText::make(d->name, text, new Origin{Origin::Kind::Define, d->name, new Span(site)});
    frames_.push_back(new Frame{Lexer(expansion, diags_), d});
    return true;
}

// The lexer of the innermost frame that has text left: an expansion that has only blanks left is
// finished, and the text continues in the enclosing frame.
Lexer& TokenStream::currentLexer() {
    while (frames_.size() > 1 && frames_.back()->lexer.onlySpaceLeft()) {
        frames_.pop_back();
        crossed_ = true;
    }
    return frames_.back()->lexer;
}

// The define-string with the actual parameters substituted for !-references to the formal
// parameters; !! and "" stand for one character (2.4).
std::string TokenStream::substitute(const Definition& d, const std::vector<std::string>& actuals, const Span& site) {
    const std::string& body = d.body;
    std::string out;
    for (size_t i = 0; i < body.size(); i++) {
        char c = body[i];
        if (c == '"' && i + 1 < body.size() && body[i + 1] == '"') {
            out += '"';
            i++;
        } else if (c == '!') {
            char n = i + 1 < body.size() ? body[i + 1] : '\0';
            auto formal = std::find(d.parameters.begin(), d.parameters.end(), upperChar(n));
            if (n == '!') {
                out += '!';
                i++;
            } else if (names::isLetter(n) && formal != d.parameters.end()) {
                size_t index = formal - d.parameters.begin();
                // a missing actual parameter is a null string (2.4.1)
                out += index < actuals.size() ? actuals[index] : "";
                i++;
            } else {
                diags_.error(site, "the define-string of " + d.name + " contains '!" + (n == '\0' ? "" : std::string(1, n))
                        + "', which is neither '!!' nor a reference to a formal define parameter (2.4)");
                out += c;
            }
        } else {
            out += c;
        }
    }
    return out;
}

// ---------------------------------------------------------------- text directives (9.2)

// Handles the directive that starts with `bang`: carries out a text directive and returns its
// TEXT_DIRECTIVE symbol, or queues the directive word after the BANG and returns the BANG.
Token TokenStream::directive(const Token& bang) {
    Token word = raw();
    std::string w = upper(word.text);
    bool textDirective = w == "COPY" || w == "SKIP" || w == "BEGIN" || w == "END";
    if (!(word.kind == TokenKind::NAME || isReserved(word.kind)) || !textDirective) {
        pending_.push_back(word);
        return bang;
    }
    Span span = bang.span.to(word.span);
    Token result{TokenKind::TEXT_DIRECTIVE, w, span, bang.spaceBefore};
    if (w == "COPY") {
        Token file = raw();
        Token semi = file.kind == TokenKind::CHARACTER_LITERAL ? raw() : file;
        if (file.kind != TokenKind::CHARACTER_LITERAL) {
            diags_.error(file.span, "!COPY needs a character literal naming the file (9.2.1)");
            pushBack(semi);
            return result;
        }
        if (!semi.is(TokenKind::SEMICOLON)) {
            diags_.error(semi.span, "';' expected after the file name of !COPY (9.2.1)");
            pushBack(semi);
        }
        copy(file, span.to(file.span));
    } else if (w == "SKIP") {
        std::optional<char> letter = optionalLetterAndSemicolon("!SKIP");
        if (!letter) {
            skipAll_ = true;
        } else {
            skipLetters_.insert(*letter);
        }
    } else if (w == "BEGIN") {
        std::optional<char> letter = optionalLetterAndSemicolon("!BEGIN");
        bool active = skipAll_ || (letter && skipLetters_.count(*letter) > 0);
        if (active) {
            suppress(span);
        } else {
            openBegins_.push_back(result);
        }
    } else {
        Token semi = raw();
        if (!semi.is(TokenKind::SEMICOLON)) {
            diags_.error(semi.span, "';' expected after !END (9.2.2)");
            pushBack(semi);
        }
        if (openBegins_.empty()) {
            diags_.error(span, "!END without a matching !BEGIN (9.2.2)");
        } else {
            openBegins_.pop_back();
        }
    }
    return result;
}

void TokenStream::pushBack(const Token& t) {
    if (!t.is(TokenKind::EOF_)) {
        pending_.push_front(t);
    }
}

std::optional<char> TokenStream::optionalLetterAndSemicolon(const std::string& directive) {
    Token t = raw();
    std::optional<char> letter;
    if (t.kind == TokenKind::LETTER) {
        letter = upperChar(t.text[0]);
        t = raw();
    }
    if (!t.is(TokenKind::SEMICOLON)) {
        diags_.error(t.span, "';' expected after " + directive + " (9.2.2), found " + t.display());
        pushBack(t);
    }
    return letter;
}

// Skips the text after an active !BEGIN up to its !END. Only symbols are recognized there; nested
// !BEGIN/!END pairs are counted (9.2.2). Errors in the suppressed text are not reported (1.3.1).
void TokenStream::suppress(const Span& begin) {
    diags_.mute();
    int depth = 0;
    while (true) {
        Token t = raw();
        if (t.is(TokenKind::EOF_)) {
            diags_.unmute();
            diags_.error(begin, "!BEGIN without a matching !END in the module (9.2.2)");
            return;
        }
        if (!t.is(TokenKind::BANG)) {
            continue;
        }
        Token w = raw();
        if (w.is(TokenKind::BEGIN)) {
            depth++;
        } else if (w.is(TokenKind::END)) {
            if (depth == 0) {
                Token semi = raw();
                if (!semi.is(TokenKind::SEMICOLON)) {
                    pushBack(semi);
                }
                diags_.unmute();
                return;
            }
            depth--;
        }
    }
}

// Substitutes the contents of a file for a copy-directive (9.2.1).
void TokenStream::copy(const Token& file, const Span& site) {
    const std::string& name = file.text;
    for (Frame* f : frames_) {
        const Origin* o = f->lexer.source()->origin();
        if (o != nullptr && o->kind == Origin::Kind::Copy && o->name == name) {
            diags_.error(site, "!COPY '" + name + "' copies itself");
            return;
        }
    }
    std::optional<std::string> text = resolver_(name);
    if (!text) {
        diags_.error(site, "no file '" + name + "' to copy (9.2.1)");
        return;
    }
    const SourceText* copied = SourceText::make(name, *text, new Origin{Origin::Kind::Copy, name, new Span(site)});
    frames_.push_back(new Frame{Lexer(copied, diags_), nullptr});
    crossed_ = true;
}

}  // namespace j73
