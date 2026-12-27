#include "parse/parser.h"

#include <algorithm>

namespace j73 {

namespace {
using K = TokenKind;

bool isIntrinsic(K k) {
    switch (k) {
        case K::LOC: case K::NEXT: case K::BIT: case K::BYTE: case K::SHIFTL: case K::SHIFTR: case K::ABS:
        case K::SGN: case K::BITSIZE: case K::BYTESIZE: case K::WORDSIZE: case K::LBOUND: case K::UBOUND:
        case K::NWDSEN: case K::FIRST: case K::LAST: case K::NENT:
            return true;
        default:
            return false;
    }
}
bool isDeclarationWord(K k) {
    switch (k) {
        case K::ITEM: case K::TABLE: case K::CONSTANT: case K::BLOCK: case K::TYPE: case K::LABEL:
        case K::DEFINE: case K::DEF: case K::REF: case K::OVERLAY: case K::INLINE: case K::PROC:
            return true;
        default:
            return false;
    }
}
bool isDirectivePredecessor(K k) {
    switch (k) {
        case K::BEGIN: case K::END: case K::START: case K::DEF: case K::REF: case K::ELSE: case K::FALLTHRU:
        case K::SEMICOLON:
            return true;
        default:
            return false;
    }
}
bool isRelational(K k) {
    return k == K::EQ || k == K::NE || k == K::LT || k == K::GT || k == K::LE || k == K::GE;
}
bool isLogical(K k) { return k == K::AND || k == K::OR || k == K::XOR || k == K::EQV; }

const Name* nameOf(const Token* t) { return new Name{t->text, t->span}; }

template <class T>
OptList<T> present(std::vector<T> items = {}) { return OptList<T>(std::move(items)); }
}  // namespace

bool ParseResult::hasErrors() const {
    return std::any_of(diagnostics.begin(), diagnostics.end(),
            [](const Diagnostic& d) { return d.severity == Severity::Error; });
}

ListTokenSource::ListTokenSource(std::vector<Token> tokens, const Token& end)
    : tokens_(std::move(tokens)), end_{TokenKind::EOF_, "", end.span, true} {}

Token ListTokenSource::next(bool) { return index_ < tokens_.size() ? tokens_[index_++] : end_; }
TokenSource::Snapshot ListTokenSource::snapshot() { return std::make_shared<size_t>(index_); }
void ListTokenSource::rewind(const Snapshot& snapshot) { index_ = *static_cast<const size_t*>(snapshot.get()); }

Parser::Parser(TokenSource& source, Diagnostics& diags, DefineScope* defines,
        std::function<void(const Directive*)> compoolHandler)
    : source_(source), diags_(diags), defines_(defines), compoolHandler_(std::move(compoolHandler)) {}

// ================================================================ entry points

ParseResult Parser::parse(StartSymbol start) {
    std::vector<const Node*> nodes;
    switch (start) {
        case StartSymbol::MODULE:
            nodes = completeProgram();
            break;
        case StartSymbol::DECLARATIONS:
            nodes = declarationsFragment();
            break;
        case StartSymbol::STATEMENTS:
            nodes = statementsFragment();
            break;
        case StartSymbol::FORMULA:
            enterScope();
            nodes = leadingDeclarations();
            try {
                nodes.push_back(formula());
                if (!at(K::EOF_)) {
                    throw error(peek(), "end of the formula expected, found " + peek()->display());
                }
            } catch (const SyntaxError&) {
                // reported
            }
            break;
        case StartSymbol::DIRECTIVE:
            if (!at(K::EOF_)) {
                error(peek(), "directive expected, found " + peek()->display());
            }
            break;
    }
    checkDirectivePlacement(start);
    return ParseResult{start, nodes, directives_, diags_.all()};
}

std::vector<const Node*> Parser::completeProgram() {
    std::vector<const Node*> modules;
    do {
        const Token* before = peek();
        try {
            modules.push_back(module());
        } catch (const SyntaxError&) {
            recoverToTerm();
        }
        if (peek() == before) {
            advance();
        }
    } while (!at(K::EOF_));
    return modules;
}

// Declarations, then subroutine definitions, as in a procedure module.
std::vector<const Node*> Parser::declarationsFragment() {
    enterScope();
    std::vector<const Node*> nodes;
    bool definitions = false;
    while (!at(K::EOF_)) {
        const Token* before = peek();
        try {
            const Decl* d = (at(K::DEF) && peekIs(1, K::PROC)) || at(K::PROC) ? subroutine(SubroutineMode::EITHER)
                                                                             : declaration();
            if (d->is<decl::SubroutineDefinition>()) {
                definitions = true;
            } else if (definitions) {
                diags_.error(d->span, "declarations precede the subroutine definitions (1.2.2)");
            }
            nodes.push_back(d);
        } catch (const SyntaxError&) {
            recover();
        }
        if (peek() == before) {
            error(peek(), "declaration expected, found " + peek()->display());
            advance();
        }
    }
    return nodes;
}

// The declarations before the statements or the formula of a fragment.
std::vector<const Node*> Parser::leadingDeclarations() {
    std::vector<const Node*> nodes;
    while (atDeclaration()) {
        const Token* before = peek();
        try {
            nodes.push_back(declaration());
        } catch (const SyntaxError&) {
            recover();
        }
        if (peek() == before) {
            advance();
        }
    }
    return nodes;
}

std::vector<const Node*> Parser::statementsFragment() {
    enterScope();
    std::vector<const Node*> nodes = leadingDeclarations();
    while (!at(K::EOF_)) {
        const Token* before = peek();
        try {
            NameList ls = labels();
            nodes.push_back(statement(ls));
        } catch (const SyntaxError&) {
            recover();
        }
        if (peek() == before) {
            advance();
        }
    }
    return nodes;
}

// ================================================================ symbols

const Token* Parser::peek(size_t k) {
    while (lookahead_.size() <= k) {
        fetch();
    }
    return lookahead_[k].token;
}

const Token* Parser::advance() {
    peek();
    const Token* t = lookahead_.front().token;
    lookahead_.erase(lookahead_.begin());
    previous_ = t;
    return t;
}

bool Parser::accept(K k) {
    if (at(k)) {
        advance();
        return true;
    }
    return false;
}

const Token* Parser::expect(K k, const std::string& context) {
    if (at(k)) {
        return advance();
    }
    throw error(peek(), kindDisplay(k) + " expected " + context + ", found " + peek()->display());
}

Parser::SyntaxError Parser::error(const Token* at, const std::string& message) {
    diags_.error(at->span, message);
    return SyntaxError{};
}

Span Parser::from(const Token* first) const {
    return previous_ == nullptr ? first->span : first->span.to(previous_->span);
}

// Reads the next symbol into the lookahead; directives are collected on the way.
void Parser::fetch() {
    while (true) {
        TokenSource::Snapshot snapshot = source_.snapshot();
        size_t directiveCount = directives_.size();
        const Token* lastBefore = lastFetched_;
        bool expand = !rawNext_;
        const Token* t = new Token(source_.next(expand));
        if (t->is(K::TEXT_DIRECTIVE)) {
            directives_.push_back(new Directive(t->text, std::nullopt, {}, {}, false, ' ', nullptr, std::nullopt, {},
                    lastFetched_, t->span));
            continue;
        }
        if (t->is(K::BANG)) {
            directive(t);
            continue;
        }
        rawNext_ = false;
        lastFetched_ = t;
        lookahead_.push_back(Fetched{t, snapshot, directiveCount, lastBefore});
        return;
    }
}

// Discards the lookahead so that its symbols are read again: after a scope ends, a name in the
// lookahead may no longer be a define-name, or may be another one.
void Parser::rescan() {
    if (lookahead_.empty()) {
        return;
    }
    const Fetched& first = lookahead_.front();
    source_.rewind(first.snapshot);
    directives_.resize(first.directives);
    lastFetched_ = first.lastBefore;
    lookahead_.clear();
}

void Parser::enterScope() {
    if (defines_ != nullptr) {
        defines_->enter();
    }
}

void Parser::exitScope() {
    if (defines_ != nullptr) {
        defines_->exit();
        rescan();
    }
}

// Reads a name that is being declared: it is not a define-call there (2.4.1), and it hides a
// define-name of an enclosing scope (2.4).
const Name* Parser::declaredName(const std::string& what) {
    if (!lookahead_.empty()) {
        rescan();
    }
    rawNext_ = true;
    const Token* t = peek();
    rawNext_ = false;
    if (t->is(K::NAME)) {
        advance();
        if (defines_ != nullptr) {
            defines_->declareOther(t->text);
        }
        return nameOf(t);
    }
    if (t->is(K::LETTER)) {
        advance();
        diags_.error(t->span, "a name has at least two characters (8.2.1); a single letter cannot be " + what);
        return nameOf(t);
    }
    if (isReserved(t->kind)) {
        throw error(t, what + " expected, found the reserved word " + kindName(t->kind)
                + ", which cannot be used as a name (8.2.2)");
    }
    throw error(t, what + " expected, found " + t->display());
}

// A name that is used, not declared.
const Name* Parser::name(const std::string& what) {
    const Token* t = peek();
    if (t->is(K::NAME)) {
        advance();
        return nameOf(t);
    }
    if (isReserved(t->kind)) {
        throw error(t, what + " expected, found the reserved word " + kindName(t->kind)
                + ", which cannot be used as a name (8.2.2)");
    }
    throw error(t, what + " expected, found " + t->display());
}

// ================================================================ recovery

// Skips to the end of the current declaration or statement.
void Parser::recover() {
    int depth = 0;
    while (true) {
        const Token* t = peek();
        switch (t->kind) {
            case K::EOF_:
            case K::TERM:
                return;
            case K::BEGIN:
                depth++;
                advance();
                break;
            case K::END:
                if (depth == 0) {
                    return;
                }
                depth--;
                advance();
                break;
            case K::SEMICOLON:
                advance();
                if (depth == 0) {
                    return;
                }
                break;
            default:
                advance();
        }
    }
}

void Parser::recoverToTerm() {
    while (!at(K::EOF_) && !at(K::TERM)) {
        advance();
    }
    accept(K::TERM);
}

// ================================================================ modules (1.2)

const Module* Parser::module() {
    const Token* start = expect(K::START, "at the beginning of a module (1.2)");
    enterScope();
    ScopeGuard guard{*this};
    if (accept(K::COMPOOL)) {
        const Name* name = declaredName("compool-name");
        expect(K::SEMICOLON, "after the compool-name (1.2.1)");
        decl::DeclList decls;
        while (!at(K::TERM) && !at(K::EOF_)) {
            const Token* before = peek();
            try {
                const Decl* d = declaration();
                checkCompoolDeclaration(d);
                decls.push_back(d);
            } catch (const SyntaxError&) {
                recover();
            }
            if (peek() == before) {
                error(peek(), "compool-declaration or TERM expected, found " + peek()->display());
                advance();
            }
        }
        expect(K::TERM, "at the end of the compool module (1.2.1)");
        return new module::Compool(name, decls, from(start));
    }
    decl::DeclList decls;
    std::vector<const decl::SubroutineDefinition*> subs;
    while (!at(K::TERM) && !at(K::EOF_) && !at(K::PROGRAM)) {
        const Token* before = peek();
        try {
            if (at(K::PROC) || (at(K::DEF) && peekIs(1, K::PROC))) {
                const Decl* d = subroutine(SubroutineMode::EITHER);
                if (auto* def = d->as<decl::SubroutineDefinition>()) {
                    subs.push_back(def);
                } else if (!subs.empty()) {
                    diags_.error(d->span, "declarations precede the subroutine definitions of a module (1.2.2)");
                    decls.push_back(d);
                } else {
                    decls.push_back(d);
                }
            } else {
                const Decl* d = declaration();
                if (!subs.empty()) {
                    diags_.error(d->span, "declarations precede the subroutine definitions of a module (1.2.2)");
                }
                decls.push_back(d);
            }
        } catch (const SyntaxError&) {
            recover();
        }
        if (peek() == before) {
            error(peek(), "declaration, subroutine definition or TERM expected, found " + peek()->display());
            advance();
        }
    }
    if (at(K::PROGRAM)) {
        const Token* program = advance();
        if (!subs.empty()) {
            diags_.error(program->span, "in a main program module, subroutine definitions follow the"
                                        " program-body (1.2.3)");
        }
        const Name* name = declaredName("program-name");
        expect(K::SEMICOLON, "after the program-name (1.2.3)");
        enterScope();
        const decl::Body* programBody;
        {
            ScopeGuard inner{*this};
            programBody = body("program-body (1.2.3)");
        }
        std::vector<const decl::SubroutineDefinition*> after;
        while (!at(K::TERM) && !at(K::EOF_)) {
            const Token* before = peek();
            try {
                if (at(K::PROC) || (at(K::DEF) && peekIs(1, K::PROC))) {
                    const Decl* d = subroutine(SubroutineMode::DEFINITION);
                    if (auto* def = d->as<decl::SubroutineDefinition>()) {
                        after.push_back(def);
                    }
                } else {
                    throw error(peek(), "subroutine definition or TERM expected after the program-body"
                                        " (1.2.3), found " + peek()->display());
                }
            } catch (const SyntaxError&) {
                recover();
            }
            if (peek() == before) {
                advance();
            }
        }
        expect(K::TERM, "at the end of the main program module (1.2.3)");
        return new module::MainProgram(decls, name, programBody, after, from(start));
    }
    expect(K::TERM, "at the end of the procedure module (1.2.2)");
    return new module::Procedures(decls, subs, from(start));
}

void Parser::checkCompoolDeclaration(const Decl* d) {
    bool ok = false;
    if (d->is<decl::External>() || d->is<decl::ItemType>() || d->is<decl::TableType>() || d->is<decl::BlockType>()
            || d->is<decl::Define>() || d->is<decl::Overlay>() || d->is<decl::Null>()) {
        ok = true;
    } else if (auto* i = d->as<decl::Item>()) {
        ok = i->constant;
    } else if (auto* t = d->as<decl::Table>()) {
        ok = t->constant;
    } else if (auto* g = d->as<decl::Group>()) {
        for (const Decl* inner : g->declarations) {
            checkCompoolDeclaration(inner);
        }
        ok = true;
    }
    if (!ok) {
        diags_.error(d->span, "not a compool-declaration: a compool module contains only external,"
                              " constant, type, define, overlay and null declarations (2.0)");
    }
}

// ================================================================ declarations (2)

// Whether the next symbols begin a declaration (and not a statement).
bool Parser::atDeclaration() {
    if (isDeclarationWord(peek()->kind) || at(K::SEMICOLON)) {
        return true;
    }
    if (at(K::BEGIN)) {
        size_t k = 0;
        while (peekIs(k, K::BEGIN)) {
            k++;
        }
        const Token* t = peek(k);
        return isDeclarationWord(t->kind) || (k == 1 && t->is(K::END));
    }
    return false;
}

const Decl* Parser::declaration() {
    const Token* t = peek();
    switch (t->kind) {
        case K::ITEM: return itemDeclaration(false, advance());
        case K::TABLE: return tableDeclaration(false, advance());
        case K::CONSTANT: return constantDeclaration();
        case K::BLOCK: return blockDeclaration();
        case K::TYPE: return typeDeclaration();
        case K::LABEL: return statementNameDeclaration();
        case K::DEFINE: return defineDeclaration();
        case K::DEF:
        case K::REF: return externalDeclaration();
        case K::OVERLAY: return overlayDeclaration();
        case K::INLINE: return inlineDeclaration();
        case K::PROC: return subroutine(SubroutineMode::DECLARATION);
        case K::SEMICOLON:
        case K::BEGIN: return nullOrGroup();
        default: throw error(t, "declaration expected, found " + t->display());
    }
}

const Decl* Parser::nullOrGroup() {
    const Token* first = peek();
    if (accept(K::SEMICOLON)) {
        return new decl::Null(first->span);
    }
    expect(K::BEGIN, "");
    if (accept(K::END)) {
        return new decl::Null(from(first));
    }
    decl::DeclList decls;
    while (!at(K::END) && !at(K::EOF_) && !at(K::TERM)) {
        const Token* before = peek();
        try {
            decls.push_back(declaration());
        } catch (const SyntaxError&) {
            recover();
        }
        if (peek() == before) {
            error(peek(), "declaration or END expected, found " + peek()->display());
            advance();
        }
    }
    expect(K::END, "at the end of the declarations (2.0)");
    return new decl::Group(decls, from(first));
}

const decl::Item* Parser::itemDeclaration(bool constant, const Token* first) {
    const Name* name = declaredName(constant ? "constant-item-name" : "item-name");
    bool isStatic = !constant && accept(K::STATIC);
    const TypeDesc* type = itemType(TypeContext::ITEM);
    const Formula* preset = nullptr;
    if (accept(K::EQ)) {
        preset = formula();
    } else if (constant) {
        throw error(peek(), "a constant item declaration has an item-preset (2.1.3), found " + peek()->display());
    }
    expect(K::SEMICOLON, "at the end of the item declaration (2.1.1)");
    return new decl::Item(constant, name, isStatic, type, preset, from(first));
}

const Decl* Parser::constantDeclaration() {
    const Token* first = advance();
    if (at(K::ITEM)) {
        advance();
        return itemDeclaration(true, first);
    }
    if (at(K::TABLE)) {
        advance();
        return tableDeclaration(true, first);
    }
    throw error(peek(), "ITEM or TABLE expected after CONSTANT (2.1.3), found " + peek()->display());
}

const decl::Table* Parser::tableDeclaration(bool constant, const Token* first) {
    const Name* name = declaredName(constant ? "constant-table-name" : "table-name");
    bool isStatic = !constant && accept(K::STATIC);
    std::vector<const decl::Dimension*> dims;
    if (at(K::LPAREN)) {
        dims = dimensionList();
    }
    const decl::TableDescription* desc = tableDescription(false);
    return new decl::Table(constant, name, isStatic, dims, desc, from(first));
}

std::vector<const decl::Dimension*> Parser::dimensionList() {
    expect(K::LPAREN, "");
    std::vector<const decl::Dimension*> dims;
    do {
        const Token* first = peek();
        if (at(K::STAR) && (peekIs(1, K::COMMA) || peekIs(1, K::RPAREN))) {
            advance();
            dims.push_back(new decl::Dimension(nullptr, nullptr, first->span));
            continue;
        }
        const Formula* a = numericFormula();
        if (accept(K::COLON)) {
            const Formula* b = numericFormula();
            dims.push_back(new decl::Dimension(a, b, from(first)));
        } else {
            dims.push_back(new decl::Dimension(nullptr, a, from(first)));
        }
    } while (accept(K::COMMA));
    expect(K::RPAREN, "at the end of the dimension list (2.1.2.1)");
    return dims;
}

// The part of a table declaration after the dimension list, or of a table type declaration after
// its dimension list.
const decl::TableDescription* Parser::tableDescription(bool typeDeclaration) {
    const Token* first = peek();
    const decl::Structure* structure = nullptr;
    if (at(K::PARALLEL)) {
        advance();
        structure = new decl::Structure(true, nullptr, first->span);
    } else if (peek()->isLetter('T') && !peekIs(1, K::LPAREN)) {
        const Token* t = advance();
        const Formula* bits = nullptr;
        if (bitsPerEntryFollows()) {
            bits = numericFormula();
        }
        structure = new decl::Structure(false, bits, from(t));
    }
    const Name* like = nullptr;
    if (typeDeclaration && accept(K::LIKE)) {
        like = name("table-type-name after LIKE (2.2)");
    }
    const decl::Entry* entry = entrySpecifier();
    return new decl::TableDescription(structure, like, entry, from(first));
}

// Whether a <bits-per-entry> follows T. A name there may also be the type name of the entry; it is
// taken as the bits-per-entry if an entry specifier still follows it or if it is followed by a
// semicolon and a table body.
bool Parser::bitsPerEntryFollows() {
    const Token* t = peek();
    if (!startsFormula(t) || startsEntry(t, peek(1))) {
        return false;
    }
    if (!t->is(K::NAME)) {
        return true;
    }
    const Token* n = peek(1);
    if (startsEntry(n, peek(2)) && !n->is(K::SEMICOLON) && !n->is(K::EQ)) {
        return true;
    }
    return n->is(K::SEMICOLON) && (peekIs(2, K::ITEM) || peekIs(2, K::BEGIN));
}

// Whether `t` (followed by `n`) begins an entry specifier or a type.
bool Parser::startsEntry(const Token* t, const Token* n) {
    if (t->is(K::LETTER)) {
        return t->isLetterIn("WVNMDSUFABCP") && !n->is(K::LPAREN);
    }
    return t->is(K::STATUS) || t->is(K::SEMICOLON) || t->is(K::EQ);
}

const decl::Entry* Parser::entrySpecifier() {
    const Token* first = peek();
    if ((first->isLetter('W') || first->isLetter('V')) && !peekIs(1, K::LPAREN)) {
        bool variable = advance()->isLetter('V');
        const Formula* size = nullptr;
        if (!variable && wordsPerEntrySizeFollows()) {
            size = numericFormula();
        }
        if (at(K::EQ) || at(K::SEMICOLON)) {
            const Preset* preset = accept(K::EQ) ? presetList(false) : nullptr;
            expect(K::SEMICOLON, "after the specified entry specifier (2.1.2.4)");
            std::vector<const Decl*> body = tableBody(true);
            return new decl::SpecifiedEntry(variable, size, nullptr, nullptr, preset, present(body), from(first));
        }
        const TypeDesc* type = itemType(TypeContext::TABLE_ITEM);
        const decl::Location* loc = location();
        const Preset* preset = accept(K::EQ) ? presetList(false) : nullptr;
        expect(K::SEMICOLON, "after the specified entry specifier (2.1.2.4)");
        return new decl::SpecifiedEntry(variable, size, type, loc, preset, {}, from(first));
    }
    char pack = packing();
    if (at(K::EQ) || at(K::SEMICOLON)) {
        const Preset* preset = accept(K::EQ) ? presetList(false) : nullptr;
        expect(K::SEMICOLON, "after the entry specifier (2.1.2.3)");
        std::vector<const Decl*> body = tableBody(false);
        return new decl::OrdinaryEntry(pack, nullptr, preset, present(body), from(first));
    }
    const TypeDesc* type = itemType(TypeContext::ITEM);
    const Preset* preset = accept(K::EQ) ? presetList(false) : nullptr;
    expect(K::SEMICOLON, "after the entry specifier (2.1.2.3)");
    return new decl::OrdinaryEntry(pack, type, preset, {}, from(first));
}

// Whether the size of W follows: a formula, but not a type and not a type name before POS.
bool Parser::wordsPerEntrySizeFollows() {
    const Token* t = peek();
    if (!startsFormula(t) || startsEntry(t, peek(1))) {
        return false;
    }
    return !(t->is(K::NAME) && peekIs(1, K::POS));
}

char Parser::packing() {
    if (peek()->isLetterIn("NMD") && !peekIs(1, K::LPAREN)) {
        return upperChar(advance()->text[0]);
    }
    return ' ';
}

// A table body: one table item declaration, or BEGIN ... END with table item declarations and
// null declarations.
std::vector<const Decl*> Parser::tableBody(bool specified) {
    std::vector<const Decl*> items;
    if (at(K::ITEM)) {
        items.push_back(tableItem(specified));
        return items;
    }
    if (!at(K::BEGIN)) {
        throw error(peek(), "table body expected: ITEM or BEGIN (2.1.2.3), found " + peek()->display());
    }
    advance();
    while (!at(K::END) && !at(K::EOF_) && !at(K::TERM)) {
        const Token* before = peek();
        try {
            if (at(K::ITEM)) {
                items.push_back(tableItem(specified));
            } else if (at(K::SEMICOLON) || (at(K::BEGIN) && peekIs(1, K::END))) {
                items.push_back(nullOrGroup());
            } else {
                throw error(peek(), "table item declaration or END expected (2.1.2.3), found " + peek()->display());
            }
        } catch (const SyntaxError&) {
            recover();
        }
        if (peek() == before) {
            advance();
        }
    }
    if (items.empty()) {
        error(peek(), "a table body declares at least one item (2.1.2.3)");
    }
    expect(K::END, "at the end of the table body (2.1.2.3)");
    return items;
}

const decl::TableItem* Parser::tableItem(bool specified) {
    const Token* first = expect(K::ITEM, "");
    const Name* name = declaredName("table-item-name");
    const TypeDesc* type = itemType(specified ? TypeContext::TABLE_ITEM : TypeContext::ORDINARY_TABLE_ITEM);
    char pack = ' ';
    const decl::Location* loc = nullptr;
    if (specified) {
        loc = location();
    } else {
        pack = packing();
    }
    const Preset* preset = accept(K::EQ) ? presetList(false) : nullptr;
    expect(K::SEMICOLON, "at the end of the table item declaration (2.1.2.3)");
    return new decl::TableItem(name, type, pack, loc, preset, from(first));
}

const decl::Location* Parser::location() {
    const Token* first = expect(K::POS, "before the location of a specified table item (2.1.2.4)");
    expect(K::LPAREN, "after POS (2.1.2.4)");
    const Formula* bit = nullptr;
    if (at(K::STAR) && peekIs(1, K::COMMA)) {
        advance();
    } else {
        bit = numericFormula();
    }
    expect(K::COMMA, "between the starting bit and the starting word (2.1.2.4)");
    const Formula* word = numericFormula();
    expect(K::RPAREN, "after the location specifier (2.1.2.4)");
    return new decl::Location(bit, word, from(first));
}

// A table or block preset list.
const Preset* Parser::presetList(bool block) {
    const Token* first = peek();
    std::vector<const PresetOption*> options = presetOptions(block);
    return new Preset(options, from(first));
}

std::vector<const PresetOption*> Parser::presetOptions(bool block) {
    std::vector<const PresetOption*> options;
    do {
        options.push_back(presetOption(block));
    } while (accept(K::COMMA));
    return options;
}

const PresetOption* Parser::presetOption(bool block) {
    const Token* first = peek();
    if (at(K::POS)) {
        advance();
        expect(K::LPAREN, "after POS (2.1.6)");
        FormulaList indexes;
        do {
            indexes.push_back(numericFormula());
        } while (accept(K::COMMA));
        expect(K::RPAREN, "after the preset indexes (2.1.6)");
        expect(K::COLON, "after the preset index specifier (2.1.6)");
        const PresetOption* o = presetOption(block);
        return new preset::Positioned(indexes, o, from(first));
    }
    if (at(K::COMMA) || at(K::SEMICOLON) || at(K::RPAREN)) {
        return new preset::Omitted(first->span);
    }
    if (block && at(K::LPAREN) && !conversionBracketAhead()) {
        advance();
        std::vector<const PresetOption*> inner = presetOptions(true);
        expect(K::RPAREN, "after the nested preset list (2.1.6)");
        return new preset::Nested(inner, from(first));
    }
    const Formula* f = formula();
    if (at(K::LPAREN)) {
        advance();
        std::vector<const PresetOption*> inner = presetOptions(block);
        expect(K::RPAREN, "after the repeated preset values (2.1.6)");
        return new preset::Repetition(f, inner, from(first));
    }
    return new preset::Value(f, from(first));
}

const Decl* Parser::blockDeclaration() {
    const Token* first = advance();
    const Name* name = declaredName("block-name");
    bool isStatic = accept(K::STATIC);
    if (accept(K::SEMICOLON)) {
        std::vector<const Decl*> body = blockBodyPart();
        return new decl::Block(name, isStatic, present(body), nullptr, nullptr, from(first));
    }
    const Name* typeName = this->name("block-type-name or ';' (2.1.4)");
    const Preset* preset = accept(K::EQ) ? presetList(true) : nullptr;
    expect(K::SEMICOLON, "at the end of the block declaration (2.1.4)");
    return new decl::Block(name, isStatic, {}, typeName, preset, from(first));
}

std::vector<const Decl*> Parser::blockBodyPart() {
    if (at(K::SEMICOLON)) {
        const Token* t = advance();
        return {new decl::Null(t->span)};
    }
    if (at(K::BEGIN)) {
        const Token* first = advance();
        if (at(K::END)) {
            advance();
            return {new decl::Null(from(first))};
        }
        std::vector<const Decl*> decls;
        while (!at(K::END) && !at(K::EOF_) && !at(K::TERM)) {
            const Token* before = peek();
            try {
                const Decl* d = declaration();
                if (!(d->is<decl::Item>() || d->is<decl::Table>() || d->is<decl::Block>() || d->is<decl::Overlay>()
                            || d->is<decl::Null>())) {
                    diags_.error(d->span, "a block contains only data, overlay and null declarations (2.1.4)");
                }
                decls.push_back(d);
            } catch (const SyntaxError&) {
                recover();
            }
            if (peek() == before) {
                advance();
            }
        }
        expect(K::END, "at the end of the block body (2.1.4)");
        return decls;
    }
    const Decl* d = declaration();
    if (!(d->is<decl::Item>() || d->is<decl::Table>() || d->is<decl::Block>())) {
        diags_.error(d->span, "the body of a block is a data declaration, a null declaration, or BEGIN ... END"
                              " (2.1.4)");
    }
    return {d};
}

const Decl* Parser::typeDeclaration() {
    const Token* first = advance();
    const Name* name = declaredName("type name");
    if (accept(K::TABLE)) {
        std::vector<const decl::Dimension*> dims;
        if (at(K::LPAREN)) {
            dims = dimensionList();
        }
        const decl::TableDescription* desc = tableDescription(true);
        return new decl::TableType(name, dims, desc, nullptr, from(first));
    }
    if (accept(K::BLOCK)) {
        std::vector<const Decl*> body = blockBodyPart();
        return new decl::BlockType(name, body, from(first));
    }
    const TypeDesc* type = itemType(TypeContext::ITEM);
    expect(K::SEMICOLON, "at the end of the type declaration (2.2)");
    return new decl::ItemType(name, type, from(first));
}

const Decl* Parser::statementNameDeclaration() {
    const Token* first = advance();
    NameList names;
    do {
        names.push_back(declaredName("statement-name"));
    } while (accept(K::COMMA));
    expect(K::SEMICOLON, "at the end of the statement name declaration (2.3)");
    return new decl::StatementNames(names, from(first));
}

// The symbols of a define-declaration as the token stream passes them on; it has already recorded
// the definition.
const Decl* Parser::defineDeclaration() {
    const Token* first = advance();
    const Token* n = advance();
    if (!n->is(K::NAME) && !n->is(K::LETTER)) {
        throw SyntaxError{};  // reported by the token stream
    }
    NameList params;
    if (accept(K::LPAREN)) {
        do {
            const Token* p = advance();
            if (!p->is(K::LETTER)) {
                throw SyntaxError{};
            }
            params.push_back(nameOf(p));
        } while (accept(K::COMMA));
        if (!accept(K::RPAREN)) {
            throw SyntaxError{};
        }
    }
    if (!at(K::DEFINE_STRING)) {
        throw SyntaxError{};
    }
    std::string body = advance()->text;
    expect(K::SEMICOLON, "at the end of the define declaration (2.4)");
    return new decl::Define(nameOf(n), params, body, from(first));
}

const Decl* Parser::externalDeclaration() {
    const Token* first = advance();
    bool def = first->is(K::DEF);
    decl::DeclList choices;
    if (at(K::BEGIN) && !peekIs(1, K::END)) {
        advance();
        while (!at(K::END) && !at(K::EOF_) && !at(K::TERM)) {
            const Token* before = peek();
            try {
                choices.push_back(externalChoice(def));
            } catch (const SyntaxError&) {
                recover();
            }
            if (peek() == before) {
                advance();
            }
        }
        expect(K::END, std::string("at the end of the compound ") + (def ? "DEF" : "REF") + " (2.5)");
        return new decl::External(def, true, choices, from(first));
    }
    choices.push_back(externalChoice(def));
    return new decl::External(def, false, choices, from(first));
}

const Decl* Parser::externalChoice(bool def) {
    const Token* t = peek();
    switch (t->kind) {
        case K::SEMICOLON:
            return nullOrGroup();
        case K::BEGIN:
            if (peekIs(1, K::END)) {
                return nullOrGroup();
            }
            break;
        case K::ITEM:
            return itemDeclaration(false, advance());
        case K::TABLE:
            return tableDeclaration(false, advance());
        case K::CONSTANT:
            return constantDeclaration();
        case K::BLOCK:
            if (def && peekIs(1, K::INSTANCE)) {
                advance();
                advance();
                const Name* n = name("block-name (2.5.1)");
                expect(K::SEMICOLON, "after BLOCK INSTANCE name (2.5.1)");
                return new decl::BlockInstance(n, from(t));
            }
            return blockDeclaration();
        case K::LABEL:
            return statementNameDeclaration();
        case K::PROC:
            if (!def) {
                return subroutine(SubroutineMode::DECLARATION);
            }
            break;
        default:
            break;
    }
    throw error(t, std::string(def ? "a DEF specification declares data, a block instance or statement names (2.5.1)"
                                   : "a REF specification declares data, subroutines or statement names (2.5.2)")
            + "; found " + t->display());
}

const Decl* Parser::overlayDeclaration() {
    const Token* first = advance();
    const Formula* address = nullptr;
    if (accept(K::POS)) {
        expect(K::LPAREN, "after POS (2.6)");
        address = numericFormula();
        expect(K::RPAREN, "after the overlay address (2.6)");
        expect(K::COLON, "after the absolute address (2.6)");
    }
    decl::OverlayExpression expr = overlayExpression();
    expect(K::SEMICOLON, "at the end of the overlay declaration (2.6)");
    return new decl::Overlay(address, expr, from(first));
}

decl::OverlayExpression Parser::overlayExpression() {
    decl::OverlayExpression strings;
    do {
        std::vector<const decl::OverlayElement*> s;
        do {
            const Token* t = peek();
            if (t->isLetter('W')) {
                advance();
                const Formula* words = numericFormula();
                s.push_back(new decl::Spacer(words, from(t)));
            } else if (t->is(K::LPAREN)) {
                advance();
                decl::OverlayExpression inner = overlayExpression();
                expect(K::RPAREN, "after the nested overlay expression (2.6)");
                s.push_back(new decl::OverlayGroup(inner, from(t)));
            } else {
                const Name* n = name("data name, spacer or '(' in the overlay expression (2.6)");
                s.push_back(new decl::OverlayName(n, n->span));
            }
        } while (accept(K::COMMA));
        strings.push_back(s);
    } while (accept(K::COLON));
    return strings;
}

const Decl* Parser::inlineDeclaration() {
    const Token* first = advance();
    NameList names;
    do {
        names.push_back(name("subroutine name (3.4)"));
    } while (accept(K::COMMA));
    expect(K::SEMICOLON, "at the end of the inline declaration (3.4)");
    return new decl::Inline(names, from(first));
}

// ================================================================ item types (2.1.1)

const TypeDesc* Parser::itemType(TypeContext ctx) {
    const Token* t = peek();
    if (t->is(K::STATUS)) {
        return statusType();
    }
    if (t->is(K::NAME)) {
        advance();
        return new typedesc::TypeName(nameOf(t), t->span);
    }
    if (!t->is(K::LETTER) || !t->isLetterIn("SUFABCP")) {
        throw error(t, "item type description expected: S, U, F, A, B, C, P, STATUS or a type name (2.1.1),"
                       " found " + t->display());
    }
    advance();
    char letter = upperChar(t->text[0]);
    switch (letter) {
        case 'S':
        case 'U': {
            char r = roundOrTruncate();
            const Formula* size = sizeFollows(ctx) ? numericFormula() : nullptr;
            return new typedesc::IntegerType(letter == 'S', r, size, from(t));
        }
        case 'F': {
            char r = roundOrTruncate();
            const Formula* precision = sizeFollows(ctx) ? numericFormula() : nullptr;
            return new typedesc::FloatingType(r, precision, from(t));
        }
        case 'A': {
            char r = roundOrTruncate();
            if (!startsFormula(peek())) {
                throw error(peek(), "a fixed type description has a scale specifier (2.1.1.3), found "
                        + peek()->display());
            }
            const Formula* scale = numericFormula();
            const Formula* fraction = accept(K::COMMA) ? numericFormula() : nullptr;
            return new typedesc::FixedType(r, scale, fraction, from(t));
        }
        case 'B': {
            const Formula* size = sizeFollows(ctx) ? numericFormula() : nullptr;
            return new typedesc::BitType(size, from(t));
        }
        case 'C': {
            const Formula* size = sizeFollows(ctx) ? numericFormula() : nullptr;
            return new typedesc::CharacterType(size, from(t));
        }
        default: {
            const Name* typeName = nullptr;
            if (at(K::NAME)) {
                typeName = nameOf(advance());
            }
            return new typedesc::PointerType(typeName, from(t));
        }
    }
}

// `, R`, `, T` or `, Z` (2.1.1.2), or a blank.
char Parser::roundOrTruncate() {
    if (at(K::COMMA) && peek(1)->isLetterIn("RTZ")) {
        advance();
        return upperChar(advance()->text[0]);
    }
    return ' ';
}

// Whether a size, precision or the like follows a type letter.
bool Parser::sizeFollows(TypeContext ctx) {
    const Token* t = peek();
    if (!startsFormula(t)) {
        return false;
    }
    if (ctx == TypeContext::ORDINARY_TABLE_ITEM && t->isLetterIn("NMD") && !peekIs(1, K::LPAREN)) {
        return false;
    }
    return true;
}

const TypeDesc* Parser::statusType() {
    const Token* first = advance();
    const Formula* size = nullptr;
    if (!at(K::LPAREN)) {
        if (at(K::NAME) && peekIs(1, K::LPAREN)) {
            // the status list follows the name: it is no parameter list
            const Token* n = advance();
            size = new formula::Ref(nameOf(n), {}, {}, nullptr, n->span);
        } else {
            size = numericFormula();
        }
    }
    expect(K::LPAREN, "before the status list (2.1.1.6)");
    std::vector<const typedesc::StatusSublist*> sublists;
    const Formula* index = nullptr;
    std::vector<const formula::StatusConstant*> constants;
    const Token* sublistStart = peek();
    do {
        const Token* t = peek();
        if (!(t->isLetter('V') && peekIs(1, K::LPAREN))) {
            if (!constants.empty() || index != nullptr) {
                sublists.push_back(new typedesc::StatusSublist(index, constants, from(sublistStart)));
            }
            sublistStart = peek();
            index = numericFormula();
            constants.clear();
        }
        constants.push_back(statusConstant());
    } while (accept(K::COMMA));
    sublists.push_back(new typedesc::StatusSublist(index, constants, from(sublistStart)));
    expect(K::RPAREN, "at the end of the status list (2.1.1.6)");
    return new typedesc::StatusType(size, sublists, from(first));
}

const formula::StatusConstant* Parser::statusConstant() {
    const Token* v = peek();
    if (!v->isLetter('V')) {
        throw error(v, "status constant V(...) expected (2.1.1.6), found " + v->display());
    }
    advance();
    expect(K::LPAREN, "after V (2.1.1.6)");
    const Token* s = peek();
    if (!(s->is(K::NAME) || s->is(K::LETTER) || isReserved(s->kind))) {
        throw error(s, "a status is a name, a letter or a reserved word (2.1.1.6), found " + s->display());
    }
    advance();
    expect(K::RPAREN, "after the status (2.1.1.6)");
    return new formula::StatusConstant(upper(s->text), from(v));
}

// ================================================================ subroutines (3)

// A subroutine declaration or definition: which one it is shows after the heading. A
// subroutine-body contains at least one non-null statement (3.1); a subroutine-declaration has a
// declaration there.
const Decl* Parser::subroutine(SubroutineMode mode) {
    const Token* first = peek();
    bool def = accept(K::DEF);
    const Token* proc = expect(K::PROC, "");
    const Name* name = declaredName("subroutine name");
    enterScope();
    ScopeGuard guard{*this};
    std::optional<std::string> attribute;
    if (at(K::REC) || at(K::RENT)) {
        attribute = kindName(advance()->kind);
    }
    std::vector<const decl::Parameter*> inputs;
    std::vector<const decl::Parameter*> outputs;
    if (at(K::LPAREN)) {
        formalParameterList(inputs, outputs);
    }
    const TypeDesc* result = nullptr;
    if (!at(K::SEMICOLON)) {
        result = itemType(TypeContext::ITEM);
    }
    const decl::Heading* heading = new decl::Heading(name, attribute, inputs, outputs, result, from(proc));
    expect(K::SEMICOLON, "after the subroutine heading (3.1, 3.2)");
    const Decl* result2;
    if (at(K::BEGIN) && !atDeclaration()) {
        const decl::Body* b = body("subroutine-body (3.1)");
        result2 = new decl::SubroutineDefinition(def, heading, b, from(first));
    } else if (at(K::BEGIN)) {
        const decl::Body* b = body("subroutine-body (3.1)");
        if (b->statements.empty()) {
            if (!b->subroutines.empty() || !b->labels.empty()) {
                diags_.error(b->span, "a subroutine-body contains at least one statement (3.1)");
            }
            result2 = new decl::SubroutineDeclaration(heading, new decl::Group(b->declarations, b->span), from(first));
        } else {
            result2 = new decl::SubroutineDefinition(def, heading, b, from(first));
        }
    } else if (atDeclaration()) {
        const Decl* params = declaration();
        result2 = new decl::SubroutineDeclaration(heading, params, from(first));
    } else {
        const decl::Body* b = body("subroutine-body (3.1)");
        result2 = new decl::SubroutineDefinition(def, heading, b, from(first));
    }
    if (auto* d = result2->as<decl::SubroutineDefinition>()) {
        if (mode == SubroutineMode::DECLARATION) {
            diags_.error(d->span, "a subroutine declaration is expected here, which contains no"
                                  " statements (3.0)");
        }
        const auto& stmts = d->body->statements;
        if (std::all_of(stmts.begin(), stmts.end(), [](const Stmt* s) { return s->is<stmt::Null>(); })) {
            diags_.error(d->body->span, "a subroutine-body contains at least one non-null statement (3.1)");
        }
    } else {
        if (def) {
            diags_.error(first->span, "DEF precedes only subroutine definitions (1.2.2)");
        }
        if (mode == SubroutineMode::DEFINITION) {
            diags_.error(result2->span, "a subroutine definition is expected here; its body contains"
                                        " at least one statement (3.1)");
        }
    }
    return result2;
}

void Parser::formalParameterList(std::vector<const decl::Parameter*>& inputs,
        std::vector<const decl::Parameter*>& outputs) {
    expect(K::LPAREN, "");
    if (!at(K::COLON) && !at(K::RPAREN)) {
        do {
            inputs.push_back(formalParameter());
        } while (accept(K::COMMA));
    }
    if (accept(K::COLON)) {
        do {
            outputs.push_back(formalParameter());
        } while (accept(K::COMMA));
    }
    expect(K::RPAREN, "at the end of the formal parameter list (3.3)");
}

const decl::Parameter* Parser::formalParameter() {
    const Token* first = peek();
    std::optional<std::string> binding;
    if (at(K::BYVAL) || at(K::BYREF) || at(K::BYRES)) {
        binding = kindName(advance()->kind);
    }
    const Name* n = declaredName("formal parameter name");
    return new decl::Parameter(binding, n, from(first));
}

// A subroutine-body or program-body.
const decl::Body* Parser::body(const std::string& what) {
    const Token* first = peek();
    if (!at(K::BEGIN)) {
        NameList ls = labels();
        const Stmt* s = statement(ls);
        return new decl::Body(false, {}, {s}, {}, {}, from(first));
    }
    // BEGIN [declaration...] statement... [subroutine-definition...] [label...] END
    advance();
    decl::DeclList decls;
    std::vector<const decl::SubroutineDefinition*> subs;
    while (atDeclaration() && subs.empty()) {
        const Token* before = peek();
        try {
            if (at(K::PROC)) {
                // a subroutine-declaration, or a nested definition without statements before it
                const Decl* d = subroutine(SubroutineMode::EITHER);
                if (auto* def = d->as<decl::SubroutineDefinition>()) {
                    subs.push_back(def);
                } else {
                    decls.push_back(d);
                }
            } else {
                decls.push_back(declaration());
            }
        } catch (const SyntaxError&) {
            recover();
        }
        if (peek() == before) {
            advance();
        }
    }
    std::vector<const Stmt*> stmts;
    NameList endLabels;
    while (subs.empty() && !at(K::END) && !at(K::EOF_) && !at(K::TERM) && !at(K::PROC)) {
        const Token* before = peek();
        try {
            NameList ls = labels();
            if (at(K::END) || at(K::PROC)) {
                endLabels = ls;
                break;
            }
            stmts.push_back(statement(ls));
        } catch (const SyntaxError&) {
            recover();
        }
        if (peek() == before) {
            advance();
        }
    }
    if (!subs.empty()) {
        diags_.error(subs.front()->span, "nested subroutine definitions follow the statements of the"
                                         " body (3.1)");
    }
    while (at(K::PROC)) {
        if (!endLabels.empty()) {
            diags_.error(endLabels.front()->span, "labels before END follow the subroutine definitions (3.1)");
        }
        const Token* before = peek();
        try {
            const Decl* d = subroutine(SubroutineMode::DEFINITION);
            if (auto* def = d->as<decl::SubroutineDefinition>()) {
                subs.push_back(def);
            }
        } catch (const SyntaxError&) {
            recover();
        }
        if (peek() == before) {
            advance();
        }
        endLabels = labels();
    }
    expect(K::END, "at the end of the " + what);
    return new decl::Body(true, decls, stmts, subs, endLabels, from(first));
}

// ================================================================ statements (4)

// Labels: names followed by a colon.
NameList Parser::labels() {
    NameList result;
    while (at(K::NAME) && peekIs(1, K::COLON)) {
        const Token* n = advance();
        advance();
        result.push_back(nameOf(n));
    }
    if (at(K::LETTER) && peekIs(1, K::COLON)) {
        throw error(peek(), "a statement name has at least two characters (8.2.1)");
    }
    return result;
}

const Stmt* Parser::statement(NameList labels) {
    const Token* t = peek();
    switch (t->kind) {
        case K::SEMICOLON:
            advance();
            return new stmt::Null(labels, {}, t->span);
        case K::BEGIN:
            return compound(labels);
        case K::IF:
            return ifStatement(labels);
        case K::WHILE:
        case K::FOR:
            return loop(labels);
        case K::CASE:
            return caseStatement(labels);
        case K::RETURN:
            advance();
            expect(K::SEMICOLON, "after RETURN (4.6)");
            return new stmt::Return(labels, from(t));
        case K::GOTO: {
            advance();
            const Name* target = name("statement name after GOTO (4.7)");
            expect(K::SEMICOLON, "after the GOTO statement (4.7)");
            return new stmt::Goto(labels, target, from(t));
        }
        case K::EXIT:
            advance();
            expect(K::SEMICOLON, "after EXIT (4.8)");
            return new stmt::Exit(labels, from(t));
        case K::STOP: {
            advance();
            const Formula* code = at(K::SEMICOLON) ? nullptr : numericFormula();
            expect(K::SEMICOLON, "after the STOP statement (4.9)");
            return new stmt::Stop(labels, code, from(t));
        }
        case K::ABORT:
            advance();
            expect(K::SEMICOLON, "after ABORT (4.10)");
            return new stmt::Abort(labels, from(t));
        case K::NAME:
        case K::AT:
        case K::BIT:
        case K::BYTE:
        case K::REP:
            return assignmentOrCall(labels);
        default:
            if (isDeclarationWord(t->kind)) {
                throw error(t, "statement expected, found " + t->display()
                        + "; declarations precede the statements (3.1, 1.2.3)");
            }
            throw error(t, "statement expected, found " + t->display());
    }
}

const Stmt* Parser::compound(NameList labels) {
    const Token* first = advance();
    std::vector<const Stmt*> stmts;
    NameList endLabels;
    while (!at(K::END) && !at(K::EOF_) && !at(K::TERM)) {
        const Token* before = peek();
        try {
            NameList ls = this->labels();
            if (at(K::END)) {
                endLabels = ls;
                break;
            }
            stmts.push_back(statement(ls));
        } catch (const SyntaxError&) {
            recover();
        }
        if (peek() == before) {
            advance();
        }
    }
    expect(K::END, "at the end of the compound statement (4.0)");
    if (stmts.empty()) {
        return new stmt::Null(labels, endLabels, from(first));
    }
    return new stmt::Compound(labels, stmts, endLabels, from(first));
}

const Stmt* Parser::assignmentOrCall(NameList labels) {
    const Token* first = peek();
    const Formula* target = variable();
    if (at(K::COMMA) || at(K::EQ)) {
        FormulaList targets;
        targets.push_back(target);
        while (accept(K::COMMA)) {
            targets.push_back(variable());
        }
        expect(K::EQ, "in the assignment statement (4.1)");
        const Formula* value = formula();
        expect(K::SEMICOLON, "at the end of the assignment statement (4.1)");
        return new stmt::Assignment(labels, targets, value, from(first));
    }
    if (auto* r = target->as<formula::Ref>(); r != nullptr && r->dereference == nullptr) {
        const Name* abort = nullptr;
        if (accept(K::ABORT)) {
            abort = name("statement name after ABORT (4.5)");
        }
        expect(K::SEMICOLON, "at the end of the procedure call (4.5)");
        return new stmt::Call(labels, r->name, r->inputs, r->outputs, abort, from(first));
    }
    throw error(peek(), "'=' expected in the assignment statement (4.1), found " + peek()->display());
}

// A target of an assignment.
const Formula* Parser::variable() {
    const Token* t = peek();
    switch (t->kind) {
        case K::NAME: return ref();
        case K::AT: return dereference();
        case K::BIT:
        case K::BYTE: return intrinsic();
        case K::REP: return repConversion();
        default: throw error(t, "variable expected (6.1), found " + t->display());
    }
}

const Stmt* Parser::ifStatement(NameList labels) {
    const Token* first = advance();
    const Formula* cond = formula();
    expect(K::SEMICOLON, "after the condition of the IF statement (4.3)");
    NameList thenLabels = this->labels();
    const Stmt* then = statement(thenLabels);
    const Stmt* otherwise = nullptr;
    if (accept(K::ELSE)) {
        NameList elseLabels = this->labels();
        otherwise = statement(elseLabels);
    }
    return new stmt::If(labels, cond, then, otherwise, from(first));
}

const Stmt* Parser::loop(NameList labels) {
    const Token* first = advance();
    if (first->is(K::WHILE)) {
        const Formula* cond = formula();
        expect(K::SEMICOLON, "after the condition of the WHILE clause (4.2)");
        NameList bodyLabels = this->labels();
        const Stmt* body = statement(bodyLabels);
        return new stmt::While(labels, cond, body, from(first));
    }
    const Token* c = peek();
    if (!c->is(K::NAME) && !c->is(K::LETTER)) {
        throw error(c, "control item expected after FOR: a name or a letter (4.2), found " + c->display());
    }
    advance();
    const Name* control = nameOf(c);
    expect(K::COLON, "after the control item (4.2)");
    const Formula* initial = formula();
    const Formula* by = nullptr;
    const Formula* then = nullptr;
    const Formula* whilePhrase = nullptr;
    bool byOrThen = false;
    bool seenWhile = false;
    while (at(K::BY) || at(K::THEN) || at(K::WHILE)) {
        const Token* p = advance();
        if (p->is(K::WHILE)) {
            if (seenWhile) {
                throw error(p, "a control clause has at most one WHILE phrase (4.2)");
            }
            seenWhile = true;
            whilePhrase = formula();
        } else {
            if (byOrThen) {
                throw error(p, "a control clause has at most one BY or THEN phrase (4.2)");
            }
            byOrThen = true;
            if (p->is(K::BY)) {
                by = formula();
            } else {
                then = formula();
            }
        }
    }
    expect(K::SEMICOLON, "at the end of the FOR clause (4.2)");
    NameList bodyLabels = this->labels();
    const Stmt* body = statement(bodyLabels);
    return new stmt::For(labels, control, initial, by, then, whilePhrase, body, from(first));
}

const Stmt* Parser::caseStatement(NameList labels) {
    const Token* first = advance();
    const Formula* selector = formula();
    expect(K::SEMICOLON, "after the case selector (4.4)");
    expect(K::BEGIN, "before the case body (4.4)");
    std::vector<const stmt::Alternative*> alternatives;
    while (at(K::LPAREN)) {
        const Token* start = advance();
        std::vector<const stmt::CaseIndex*> indexes;
        if (accept(K::DEFAULT)) {
            expect(K::RPAREN, "after DEFAULT (4.4)");
        } else {
            do {
                const Token* f = peek();
                const Formula* lower = formula();
                const Formula* upper = accept(K::COLON) ? formula() : nullptr;
                indexes.push_back(new stmt::CaseIndex(lower, upper, from(f)));
            } while (accept(K::COMMA));
            expect(K::RPAREN, "after the case indexes (4.4)");
        }
        caseColons_.insert(expect(K::COLON, "after the case index group (4.4)"));
        NameList bodyLabels = this->labels();
        const Stmt* body = statement(bodyLabels);
        bool fallthru = accept(K::FALLTHRU);
        alternatives.push_back(new stmt::Alternative(indexes, body, fallthru, from(start)));
    }
    if (alternatives.empty()) {
        throw error(peek(), "a case body has at least one case alternative (4.4), found " + peek()->display());
    }
    NameList endLabels = this->labels();
    expect(K::END, "at the end of the case statement (4.4)");
    return new stmt::Case(labels, selector, alternatives, endLabels, from(first));
}

// ================================================================ formulas (5)

// Whether `t` can begin a formula.
bool Parser::startsFormula(const Token* t) {
    switch (t->kind) {
        case K::INTEGER_LITERAL: case K::REAL_LITERAL: case K::BIT_LITERAL: case K::CHARACTER_LITERAL: case K::TRUE:
        case K::FALSE: case K::NULL_: case K::NAME: case K::LETTER: case K::LPAREN: case K::PLUS: case K::MINUS:
        case K::AT: case K::NOT: case K::REP:
            return true;
        default:
            return isIntrinsic(t->kind);
    }
}

// A formula of any type.
const Formula* Parser::formula() {
    const Token* first = peek();
    if (accept(K::NOT)) {
        const Formula* operand = logicalOperand();
        if (isLogical(peek()->kind)) {
            throw error(peek(), std::string("NOT applies to one logical operand; parentheses are needed before ")
                    + kindName(peek()->kind) + " (5.2)");
        }
        return new formula::Unary(K::NOT, operand, from(first));
    }
    const Formula* left = logicalOperand();
    if (isLogical(peek()->kind)) {
        K op = peek()->kind;
        while (at(op)) {
            advance();
            const Formula* right = logicalOperand();
            left = new formula::Binary(op, left, right, from(first));
        }
        if (isLogical(peek()->kind)) {
            throw error(peek(), std::string(kindName(op)) + " and " + kindName(peek()->kind)
                    + " cannot be combined without parentheses (5.2)");
        }
    }
    return left;
}

const Formula* Parser::logicalOperand() {
    const Token* first = peek();
    const Formula* left = numericFormula();
    if (isRelational(peek()->kind)) {
        K op = advance()->kind;
        const Formula* right = numericFormula();
        left = new formula::Binary(op, left, right, from(first));
        if (isRelational(peek()->kind)) {
            throw error(peek(), "relational expressions cannot be chained; use AND (5.2.1)");
        }
    }
    return left;
}

// A numeric formula; a sign may only stand at its beginning (5.1).
const Formula* Parser::numericFormula() {
    const Token* first = peek();
    const Formula* left;
    if (at(K::PLUS) || at(K::MINUS)) {
        K sign = advance()->kind;
        const Formula* operand = term();
        left = new formula::Unary(sign, operand, from(first));
    } else {
        left = term();
    }
    while (at(K::PLUS) || at(K::MINUS)) {
        K op = advance()->kind;
        const Formula* right = term();
        left = new formula::Binary(op, left, right, from(first));
    }
    return left;
}

const Formula* Parser::term() {
    const Token* first = peek();
    const Formula* left = factor();
    while ((at(K::STAR) && !closesConversion()) || at(K::SLASH) || at(K::MOD)) {
        K op = advance()->kind;
        const Formula* right = factor();
        left = new formula::Binary(op, left, right, from(first));
    }
    return left;
}

// Whether the next symbols are `*)`.
bool Parser::closesConversion() { return at(K::STAR) && peekIs(1, K::RPAREN) && !peek(1)->spaceBefore; }

// Whether the next symbols are `(*`.
bool Parser::conversionBracketAhead() { return at(K::LPAREN) && peekIs(1, K::STAR) && !peek(1)->spaceBefore; }

const Formula* Parser::factor() {
    const Token* first = peek();
    const Formula* left = primary();
    while (at(K::POWER)) {
        advance();
        const Formula* right = primary();
        left = new formula::Binary(K::POWER, left, right, from(first));
    }
    return left;
}

const Formula* Parser::primary() {
    const Token* t = peek();
    switch (t->kind) {
        case K::INTEGER_LITERAL:
            advance();
            return new formula::IntegerLiteral(t->text, t->span);
        case K::REAL_LITERAL:
            advance();
            return new formula::RealLiteral(t->text, t->span);
        case K::BIT_LITERAL: {
            advance();
            const std::string& s = t->text;
            size_t q = s.find('\'');
            int size = q == 2 ? s[0] - '0' : 0;
            return new formula::BitLiteral(size, s.substr(q + 1, s.size() - q - 2), t->span);
        }
        case K::CHARACTER_LITERAL:
            advance();
            return new formula::CharacterLiteral(t->text, t->span);
        case K::TRUE:
        case K::FALSE:
            advance();
            return new formula::BooleanLiteral(t->is(K::TRUE), t->span);
        case K::NULL_:
            advance();
            return new formula::NullLiteral(t->span);
        case K::LPAREN: {
            if (conversionBracketAhead()) {
                return typeConversion();
            }
            advance();
            if (at(K::STAR)) {
                throw error(peek(), "'(*' is written without a blank (8.5)");
            }
            const Formula* inner = formula();
            expect(K::RPAREN, "to close the parenthesized formula");
            return new formula::Parenthesized(inner, from(t));
        }
        case K::AT:
            return dereference();
        case K::NAME:
            return ref();
        case K::LETTER:
            return letterPrimary();
        case K::REP:
            return repConversion();
        case K::PLUS:
        case K::MINUS:
            throw error(t, "a sign may only begin a formula or a parenthesized formula (5.1)");
        case K::NOT:
            throw error(t, "NOT may only begin a formula or a parenthesized formula (5.2)");
        default:
            if (isIntrinsic(t->kind)) {
                return intrinsic();
            }
            if (isFutureReserved(t->kind)) {
                throw error(t, std::string(kindName(t->kind)) + " is reserved for future extensions and has no meaning in"
                                                               " J73 (8.2.2)");
            }
            throw error(t, "formula expected, found " + t->display());
    }
}

// A single letter in a formula: a status constant V(...), a conversion S(...), U(...), F(...),
// B(...), C(...), P(...), or a control letter.
const Formula* Parser::letterPrimary() {
    const Token* t = peek();
    if (t->isLetter('V') && peekIs(1, K::LPAREN)) {
        return statusConstant();
    }
    if (t->isLetterIn("SUFBCP") && peekIs(1, K::LPAREN)) {
        advance();
        char letter = upperChar(t->text[0]);
        expect(K::LPAREN, "");
        const Formula* arg = formula();
        expect(K::RPAREN, "after the converted formula (7.0)");
        return new formula::Conversion(nullptr, letter, arg, from(t));
    }
    advance();
    return new formula::Letter(upperChar(t->text[0]), t->span);
}

// `(* type-description *) ( formula )`.
const Formula* Parser::typeConversion() {
    const Token* first = advance();
    advance();  // *
    const TypeDesc* type = itemType(TypeContext::ITEM);
    if (!closesConversion()) {
        throw error(peek(), "'*)' expected after the type of the conversion (7.0), found " + peek()->display());
    }
    advance();
    advance();
    expect(K::LPAREN, "before the converted formula (7.0)");
    const Formula* arg = formula();
    expect(K::RPAREN, "after the converted formula (7.0)");
    return new formula::Conversion(type, ' ', arg, from(first));
}

const Formula* Parser::repConversion() {
    const Token* first = advance();
    expect(K::LPAREN, "after REP (7.0)");
    const Formula* arg = formula();
    expect(K::RPAREN, "after the argument of REP (7.0)");
    return new formula::Conversion(nullptr, 'R', arg, from(first));
}

namespace {
// Whether a formula has the form of a <variable> or <block-reference> (6.1): a name with optional
// subscript and dereference, a dereference, or a BIT, BYTE or REP function variable.
bool isVariable(const Formula* f) {
    if (f->is<formula::Ref>() || f->is<formula::Dereference>()) {
        return true;
    }
    if (auto* i = f->as<formula::Intrinsic>()) {
        return i->function == K::BIT || i->function == K::BYTE;
    }
    if (auto* c = f->as<formula::Conversion>()) {
        return c->letter == 'R';
    }
    return false;
}
}  // namespace

// A name with optional list and dereference.
const Formula* Parser::ref() {
    const Token* first = peek();
    const Name* n = name("name");
    OptList<const Formula*> inputs;
    OptList<const Formula*> outputs;
    if (at(K::LPAREN) && !conversionBracketAhead()) {
        advance();
        inputs.present = true;
        if (!at(K::COLON) && !at(K::RPAREN)) {
            do {
                inputs.push_back(formula());
            } while (accept(K::COMMA));
        }
        if (accept(K::COLON)) {
            outputs.present = true;
            do {
                const Formula* out = formula();
                if (!isVariable(out)) {
                    diags_.error(out->span, "an actual output parameter is a variable or a block reference"
                                            " (4.5)");
                }
                outputs.push_back(out);
            } while (accept(K::COMMA));
        }
        expect(K::RPAREN, "at the end of the parenthesized list after " + n->text);
    }
    const Formula* deref = nullptr;
    if (at(K::AT)) {
        deref = pointerAfterAt();
    }
    return new formula::Ref(n, inputs, outputs, deref, from(first));
}

// `@ name` or `@ ( formula )`.
const Formula* Parser::pointerAfterAt() {
    const Token* at = expect(K::AT, "");
    if (this->at(K::LPAREN)) {
        advance();
        const Formula* p = formula();
        expect(K::RPAREN, "after the pointer formula of the dereference (6.1)");
        return new formula::Parenthesized(p, from(at));
    }
    const Name* n = name("pointer item name or '(' after '@' (6.1)");
    return new formula::Ref(n, {}, {}, nullptr, n->span);
}

const Formula* Parser::dereference() {
    const Token* first = peek();
    const Formula* p = pointerAfterAt();
    OptList<const Formula*> subscript;
    if (at(K::LPAREN) && !conversionBracketAhead()) {
        advance();
        subscript.present = true;
        do {
            subscript.push_back(formula());
        } while (accept(K::COMMA));
        expect(K::RPAREN, "after the subscript (6.1)");
    }
    return new formula::Dereference(p, subscript, from(first));
}

const Formula* Parser::intrinsic() {
    const Token* f = advance();
    size_t arity;
    switch (f->kind) {
        case K::NEXT: case K::SHIFTL: case K::SHIFTR: case K::LBOUND: case K::UBOUND: arity = 2; break;
        case K::BIT: case K::BYTE: arity = 3; break;
        default: arity = 1;
    }
    std::string fn = kindName(f->kind);
    expect(K::LPAREN, "after " + fn + " (6.3)");
    FormulaList args;
    do {
        args.push_back(f->is(K::LOC) && at(K::AT) ? dereference() : formula());
    } while (accept(K::COMMA));
    expect(K::RPAREN, "after the arguments of " + fn + " (6.3)");
    if (args.size() != arity) {
        diags_.error(from(f), fn + " takes " + std::to_string(arity) + " argument" + (arity == 1 ? "" : "s")
                + ", not " + std::to_string(args.size()) + " (6.3)");
    }
    return new formula::Intrinsic(f->kind, args, from(f));
}

// ================================================================ directives (9)

// Reads a directive after its `!`: the symbols up to the semicolon are parsed by a separate
// parser.
void Parser::directive(const Token* bang) {
    Token word = source_.next(false);
    std::vector<Token> body;
    Token t;
    while (true) {
        t = source_.next(true);
        if (t.is(K::SEMICOLON) || t.is(K::EOF_)) {
            break;
        }
        body.push_back(t);
    }
    Span span = bang->span.to(t.span);
    if (t.is(K::EOF_)) {
        diags_.error(bang->span, "directive is not terminated by ';' (9.0)");
    }
    std::string w = upper(word.text);
    if (!(word.is(K::NAME) || isReserved(word.kind))) {
        diags_.error(word.span, "directive word expected after '!' (9.0), found " + word.display());
        return;
    }
    ListTokenSource list(body, t);
    Parser sub(list, diags_, nullptr, nullptr);
    const Directive* d = sub.directiveBody(w, new Token(word), span, lastFetched_);
    if (d != nullptr) {
        directives_.push_back(d);
        if (d->word == "COMPOOL" && compoolHandler_) {
            compoolHandler_(d);
        }
    }
}

const Directive* Parser::directiveBody(const std::string& w, const Token* word, Span span, const Token* after) {
    static const std::set<std::string> plain = {"REDUCIBLE", "NOLIST", "LIST", "EJECT", "LISTINV", "LISTEXP",
            "LISTBOTH", "LEFTRIGHT", "REARRANGE", "INITIALIZE", "ORDER"};
    try {
        const Directive* d;
        if (w == "COMPOOL") {
            std::optional<std::string> file;
            NameList names;
            std::vector<bool> paren;
            bool all = false;
            if (at(K::LPAREN) && (peekIs(1, K::CHARACTER_LITERAL) || peekIs(1, K::RPAREN))) {
                advance();
                if (at(K::CHARACTER_LITERAL)) {
                    file = advance()->text;
                }
                expect(K::RPAREN, "after the compool file name (9.1)");
                all = true;
            } else if (!at(K::EOF_)) {
                if (at(K::CHARACTER_LITERAL)) {
                    file = advance()->text;
                }
                do {
                    if (accept(K::LPAREN)) {
                        names.push_back(name("compool-declared name (9.1)"));
                        paren.push_back(true);
                        expect(K::RPAREN, "after the parenthesized compool-declared name (9.1)");
                    } else {
                        names.push_back(name("compool-declared name (9.1)"));
                        paren.push_back(false);
                    }
                } while (accept(K::COMMA));
            } else {
                all = true;
            }
            d = new Directive(w, file, names, paren, all, ' ', nullptr, std::nullopt, {}, after, span);
        } else if (w == "LINKAGE") {
            std::vector<const Token*> symbols;
            while (!at(K::EOF_)) {
                symbols.push_back(advance());
            }
            if (symbols.empty()) {
                throw error(peek(), "!LINKAGE has at least one symbol (9.3)");
            }
            d = new Directive(w, std::nullopt, {}, {}, false, ' ', nullptr, std::nullopt, symbols, after, span);
        } else if (w == "TRACE") {
            const Formula* control = nullptr;
            if (accept(K::LPAREN)) {
                control = formula();
                expect(K::RPAREN, "after the trace control (9.4)");
            }
            NameList names;
            do {
                names.push_back(name("name to trace (9.4)"));
            } while (accept(K::COMMA));
            d = new Directive(w, std::nullopt, names, {}, false, ' ', control, std::nullopt, {}, after, span);
        } else if (w == "INTERFERENCE") {
            NameList names;
            names.push_back(name("data name (9.5)"));
            expect(K::COLON, "in the interference control (9.5)");
            do {
                names.push_back(name("data name (9.5)"));
            } while (accept(K::COMMA));
            d = new Directive(w, std::nullopt, names, {}, false, ' ', nullptr, std::nullopt, {}, after, span);
        } else if (w == "BASE" || w == "ISBASE") {
            const Name* n = name("data name (9.8)");
            const Token* num = expect(K::INTEGER_LITERAL, "after the data name (9.8)");
            d = new Directive(w, std::nullopt, {n}, {}, false, ' ', nullptr, num->text, {}, after, span);
        } else if (w == "DROP") {
            const Token* num = expect(K::INTEGER_LITERAL, "after !DROP (9.8)");
            d = new Directive(w, std::nullopt, {}, {}, false, ' ', nullptr, num->text, {}, after, span);
        } else if (plain.count(w) > 0) {
            d = new Directive(w, std::nullopt, {}, {}, false, ' ', nullptr, std::nullopt, {}, after, span);
        } else {
            throw error(word, "unknown directive !" + w + " (9.0)");
        }
        if (!at(K::EOF_)) {
            throw error(peek(), "';' expected at the end of !" + w + " (9), found " + peek()->display());
        }
        return d;
    } catch (const SyntaxError&) {
        return nullptr;
    }
}

// Directives may appear immediately after BEGIN, END, START, DEF, REF, ELSE, FALLTHRU and
// semicolons, and after the colon of a case index group or default option (9.0). A
// compool-directive must follow START or another compool-directive (9.1).
void Parser::checkDirectivePlacement(StartSymbol start) {
    for (size_t i = 0; i < directives_.size(); i++) {
        const Directive* d = directives_[i];
        const Token* after = d->after;
        bool ok;
        if (after == nullptr) {
            ok = start != StartSymbol::MODULE;
        } else {
            ok = isDirectivePredecessor(after->kind) || (after->is(K::COLON) && caseColons_.count(after) > 0);
        }
        if (!ok) {
            diags_.error(d->span, "a directive may appear only after BEGIN, END, START, DEF, REF, ELSE,"
                                  " FALLTHRU or ';', or after the colon of a case index group (9.0)"
                    + (after == nullptr ? std::string() : "; this one follows " + after->display()));
        }
        if (d->word == "COMPOOL" && after != nullptr) {
            bool compoolOk = after->is(K::START);
            for (size_t j = i; compoolOk && j-- > 0 && directives_[j]->after == after;) {
                compoolOk = directives_[j]->word == "COMPOOL";
            }
            if (!compoolOk) {
                diags_.error(d->span, "a compool-directive must follow START or another compool-directive (9.1)");
            }
        }
    }
}

}  // namespace j73
