// A recursive-descent parser for MIL-STD-1589C.
#pragma once

#include <functional>
#include <set>
#include <string>
#include <vector>

#include "ast/ast.h"
#include "pre/token_stream.h"

namespace j73 {

/// What a text is parsed as.
enum class StartSymbol { MODULE, DECLARATIONS, STATEMENTS, FORMULA, DIRECTIVE };

/// The result of parsing a text.
struct ParseResult {
    StartSymbol start = StartSymbol::MODULE;
    std::vector<const Node*> nodes;              ///< the modules, declarations, statements, or the one formula
    std::vector<const Directive*> directives;    ///< the directives in text order
    std::vector<Diagnostic> diagnostics;         ///< all diagnostics of scanning and parsing
    bool hasErrors() const;
};

/// Symbols that have already been read, such as the body of a directive.
class ListTokenSource : public TokenSource {
public:
    /// `end` is returned after the last token: an EOF at the place where the list ends.
    ListTokenSource(std::vector<Token> tokens, const Token& end);
    Token next(bool expand) override;
    Snapshot snapshot() override;
    void rewind(const Snapshot& snapshot) override;

private:
    std::vector<Token> tokens_;
    Token end_;
    size_t index_ = 0;
};

/// The parser. The typed formula equations of Section 5 are recognized as their union.
///
/// Error recovery: a syntax error is reported and the parser skips to the end of the current
/// declaration or statement (the next semicolon outside nested BEGIN ... END), so that several
/// errors can be reported in one text.
class Parser {
public:
    /// `defines` are the define scopes the source uses, or null if it does not expand defines;
    /// `compoolHandler` is called for each compool-directive, if it is set.
    Parser(TokenSource& source, Diagnostics& diags, DefineScope* defines,
            std::function<void(const Directive*)> compoolHandler);

    /// Parses the whole text as `start`.
    ParseResult parse(StartSymbol start);

private:
    struct SyntaxError {};
    struct Fetched {
        const Token* token;
        TokenSource::Snapshot snapshot;
        size_t directives;
        const Token* lastBefore;
    };
    struct ScopeGuard {
        Parser& p;
        ~ScopeGuard() { p.exitScope(); }
    };
    enum class TypeContext { ITEM, ORDINARY_TABLE_ITEM, TABLE_ITEM };
    enum class SubroutineMode { DECLARATION, DEFINITION, EITHER };
    using K = TokenKind;

    std::vector<const Node*> completeProgram();
    std::vector<const Node*> declarationsFragment();
    std::vector<const Node*> leadingDeclarations();
    std::vector<const Node*> statementsFragment();

    const Token* peek(size_t k = 0);
    bool at(K k) { return peek()->kind == k; }
    bool peekIs(size_t k, K kind) { return peek(k)->kind == kind; }
    const Token* advance();
    bool accept(K k);
    const Token* expect(K k, const std::string& context);
    SyntaxError error(const Token* at, const std::string& message);
    Span from(const Token* first) const;
    void fetch();
    void rescan();
    void enterScope();
    void exitScope();
    const Name* declaredName(const std::string& what);
    const Name* name(const std::string& what);
    void recover();
    void recoverToTerm();

    const Module* module();
    void checkCompoolDeclaration(const Decl* d);
    bool atDeclaration();
    const Decl* declaration();
    const Decl* nullOrGroup();
    const decl::Item* itemDeclaration(bool constant, const Token* first);
    const Decl* constantDeclaration();
    const decl::Table* tableDeclaration(bool constant, const Token* first);
    std::vector<const decl::Dimension*> dimensionList();
    const decl::TableDescription* tableDescription(bool typeDeclaration);
    bool bitsPerEntryFollows();
    bool startsEntry(const Token* t, const Token* n);
    const decl::Entry* entrySpecifier();
    bool wordsPerEntrySizeFollows();
    char packing();
    std::vector<const Decl*> tableBody(bool specified);
    const decl::TableItem* tableItem(bool specified);
    const decl::Location* location();
    const Preset* presetList(bool block);
    std::vector<const PresetOption*> presetOptions(bool block);
    const PresetOption* presetOption(bool block);
    const Decl* blockDeclaration();
    std::vector<const Decl*> blockBodyPart();
    const Decl* typeDeclaration();
    const Decl* statementNameDeclaration();
    const Decl* defineDeclaration();
    const Decl* externalDeclaration();
    const Decl* externalChoice(bool def);
    const Decl* overlayDeclaration();
    decl::OverlayExpression overlayExpression();
    const Decl* inlineDeclaration();
    const TypeDesc* itemType(TypeContext ctx);
    char roundOrTruncate();
    bool sizeFollows(TypeContext ctx);
    const TypeDesc* statusType();
    const formula::StatusConstant* statusConstant();
    const Decl* subroutine(SubroutineMode mode);
    void formalParameterList(std::vector<const decl::Parameter*>& inputs, std::vector<const decl::Parameter*>& outputs);
    const decl::Parameter* formalParameter();
    const decl::Body* body(const std::string& what);

    NameList labels();
    const Stmt* statement(NameList labels);
    const Stmt* compound(NameList labels);
    const Stmt* assignmentOrCall(NameList labels);
    const Formula* variable();
    const Stmt* ifStatement(NameList labels);
    const Stmt* loop(NameList labels);
    const Stmt* caseStatement(NameList labels);

    bool startsFormula(const Token* t);
    const Formula* formula();
    const Formula* logicalOperand();
    const Formula* numericFormula();
    const Formula* term();
    bool closesConversion();
    bool conversionBracketAhead();
    const Formula* factor();
    const Formula* primary();
    const Formula* letterPrimary();
    const Formula* typeConversion();
    const Formula* repConversion();
    const Formula* ref();
    const Formula* pointerAfterAt();
    const Formula* dereference();
    const Formula* intrinsic();

    void directive(const Token* bang);
    const Directive* directiveBody(const std::string& w, const Token* word, Span span, const Token* after);
    void checkDirectivePlacement(StartSymbol start);

    TokenSource& source_;
    Diagnostics& diags_;
    DefineScope* defines_;
    std::function<void(const Directive*)> compoolHandler_;
    std::vector<Fetched> lookahead_;
    bool rawNext_ = false;
    const Token* previous_ = nullptr;
    const Token* lastFetched_ = nullptr;
    std::vector<const Directive*> directives_;
    std::set<const Token*> caseColons_;
};

}  // namespace j73
