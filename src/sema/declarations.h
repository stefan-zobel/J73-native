// Analyzes declarations (1589C 2): creates symbols, resolves types and checks the constraints.
#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "sema/model.h"

namespace j73 {

class Analyzer;
class Machine;
class Formulas;

class Declarations {
public:
    /// A resolved item type description.
    struct TypeInfo {
        Type type;
        char rounding;
        TypeNameSymbol* typeName;
    };

    /// Where declarations stand.
    struct Ctx {
        BlockShape* block = nullptr;        ///< the block whose body contains them, or null
        std::string external;               ///< "DEF" or "REF" within an external declaration, else empty
        bool inBlockType = false;           ///< whether they are in the body of a block type
        /// The names of the formal parameters of the subroutine whose declarations these are, or null.
        const std::set<std::string>* formals = nullptr;
        bool subroutineDeclaration = false; ///< whether they are the declarations of a subroutine-declaration

        Ctx inBlock(BlockShape* b, bool type) const;
        Ctx withExternal(const std::string& which) const;
    };

    explicit Declarations(Analyzer& analyzer);

    bool declareName(Symbol* sym, const Name* n, Scope* s);
    /// The kind with its indefinite article.
    static std::string article(const std::string& kind);
    void declare(const std::vector<const Decl*>& decls, Scope* s, const Ctx& ctx);
    void declaration(const Decl* d, Scope* s, const Ctx& ctx);
    static NameList declaredNames(const Decl* d);
    const BFormula* presetValue(const Formula* value, const Type& type, char rounding, Scope* s);
    std::optional<TypeInfo> itemType(const TypeDesc* d, Scope* s);
    std::optional<TypeInfo> conversionType(const TypeDesc* d, Scope* s);
    void dimensions(const std::vector<const decl::Dimension*>& ds, TableShape* shape, Scope* s, bool formal);
    std::optional<std::string> signatureDifference(SubroutineSymbol* x, SubroutineSymbol* y);

private:
    struct PresetWalk;

    Role role(const Name* n, const Ctx& ctx, Scope* s);
    void bindParam(Symbol* sym, Scope* s);
    Alloc alloc(Scope* s, const Ctx& ctx, bool explicitStatic, bool constant);
    void define(const decl::Define* x, Scope* s);
    void item(const decl::Item* d, Scope* s, const Ctx& ctx);
    void dataChecks(DataSymbol* sym, const Name* n, bool explicitStatic, bool preset, Scope* s, const Ctx& ctx,
            const std::string& what, const std::string& section);
    void checkLocPreset(const BFormula* arg, const Span& span);
    std::optional<Type> statusType(const typedesc::StatusType* t, Scope* s);
    void table(const decl::Table* d, Scope* s, const Ctx& ctx);
    std::optional<Dim> dimension(const decl::Dimension* d, Scope* s);
    const BFormula* trySettle(const BFormula* b, Scope* s);
    const Preset* description(const decl::TableDescription* desc, TableShape* shape, Scope* s, const Ctx& ctx,
            TableSymbol* table, bool typeDecl);
    void describedByType(TableShape* shape, TypeNameSymbol* type, const decl::TableDescription* desc,
            TableSymbol* table, bool typeDecl, const decl::OrdinaryEntry* e);
    std::pair<int, int> location(const decl::Location* loc, Scope* s);
    TableItemSymbol* tableItem(const decl::TableItem* d, TableShape* owner, TableSymbol* table, Scope* s,
            bool specified);
    const BPreset* tablePreset(const Preset* p, TableShape* shape, Scope* s);
    const BPreset* itemPreset(TableItemSymbol* item, TableShape* shape, Scope* s);
    const BPreset* presetList(const Preset* p, const std::vector<Type>& slots, const std::vector<char>& roundings,
            const std::vector<long long>& widths, TableShape* shape, Scope* s);
    void checkSpecifiedPresetOverlap(TableShape* shape, bool entryPreset);
    void block(const decl::Block* d, Scope* s, const Ctx& ctx);
    const BPreset* blockPreset(const std::vector<const PresetOption*>& options, BlockShape* shape, Scope* s);
    void itemTypeDeclaration(const decl::ItemType* d, Scope* s, const Ctx& ctx);
    void tableTypeDeclaration(const decl::TableType* d, Scope* s, const Ctx& ctx);
    void blockTypeDeclaration(const decl::BlockType* d, Scope* s, const Ctx& ctx);
    void statementNames(const decl::StatementNames* d, Scope* s, const Ctx& ctx);
    void external(const decl::External* e, Scope* s, const Ctx& ctx);
    void blockInstance(const decl::BlockInstance* d, Scope* s, const Ctx& ctx);

    Analyzer& a;
    const Machine& m;
    Formulas& f;
    /// The define-names each define-string calls, by scope and define-name.
    std::map<Scope*, std::map<std::string, std::set<std::string>>> defineCalls_;
};

}  // namespace j73
