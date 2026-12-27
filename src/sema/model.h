// The objects of semantic analysis: types, values, symbols, scopes, and the bound tree.
// They are created with `new` and live until the program ends.
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "ast/ast.h"
#include "support/bignum.h"

namespace j73 {

struct Scope;
struct Symbol;
struct TableShape;
struct BlockShape;
struct PointerTarget;
struct BFormula;
struct BPreset;
struct TypeNameSymbol;
struct TableItemSymbol;
struct SubroutineSymbol;
struct BlockSymbol;

/// The status list of a status type (2.1.1.6): the status constants in the order of their
/// representational values.
struct StatusList {
    std::vector<std::string> constants;  ///< the text inside V(...), upper case, in list order
    std::vector<long long> reps;         ///< the representational value of each constant
    bool defaultRepresentation = true;   ///< whether the list contains only a default sublist

    int indexOf(const std::string& constant) const;
    bool contains(const std::string& constant) const { return indexOf(constant) >= 0; }
    long long rep(const std::string& constant) const { return reps[indexOf(constant)]; }
    /// The constant with the lowest, the highest representation.
    const std::string& first() const;
    const std::string& last() const;
    long long minRep() const;
    long long maxRep() const;
    /// Whether signed integer representation is used: the lowest representation is negative.
    bool isSigned() const { return minRep() < 0; }
    /// The constant whose representation is `rep`, or null.
    const std::string* constantWithRep(long long rep) const;
    /// The status equivalence of 7.0 apart from the size attribute.
    bool equivalent(const StatusList& other) const;
    bool operator==(const StatusList& o) const {
        return constants == o.constants && reps == o.reps && defaultRepresentation == o.defaultRepresentation;
    }
    std::string str() const;
};

/// The type of a data object or formula (2.1, 7.0). Types within a type class differ in their
/// attributes. The round-or-truncate attribute is not part of a type.
///
/// Besides the type classes there are types of formulas whose type depends on the context:
/// RealLiteral (8.3.1), StatusConstant for a status constant whose status type is not yet known,
/// NullPointer for NULL (8.3.5), and FixedQuotient for a quotient that must be explicitly
/// converted (5.1.3). Error is the type of a formula that has an error.
struct Type {
    enum class K {
        Int, Float, Fixed, Bit, Char, Status, Pointer, Table, Block, RealLiteral, StatusConstant, NullPointer,
        FixedQuotient, Error
    };
    K k = K::Error;
    bool sign = false;                  ///< Int: S rather than U
    int n = 0;                          ///< size, precision, or scale
    int f = 0;                          ///< Fixed: the fraction
    const StatusList* list = nullptr;   ///< Status
    PointerTarget* target = nullptr;    ///< Pointer; null if untyped
    TableShape* table = nullptr;        ///< Table
    BlockShape* block = nullptr;        ///< Block
    std::string constant;               ///< StatusConstant

    static Type Int(bool isSigned, int size);
    static Type Float(int precision);
    static Type Fixed(int scale, int fraction);
    static Type Bit(int size);
    static Type Char(int size);
    static Type Status(const StatusList* list, int size);
    static Type Pointer(PointerTarget* target);
    static Type Table(TableShape* shape);
    static Type Block(BlockShape* shape);
    static Type StatusConstant(const std::string& constant);
    static Type of(K k);
    static Type error() { return Type(); }
    static Type realLiteral() { return of(K::RealLiteral); }
    static Type nullPointer() { return of(K::NullPointer); }
    static Type fixedQuotient() { return of(K::FixedQuotient); }
    static Type boolean() { return Bit(1); }

    bool isInt() const { return k == K::Int; }
    bool isFloat() const { return k == K::Float; }
    bool isFixed() const { return k == K::Fixed; }
    bool isBit() const { return k == K::Bit; }
    bool isChar() const { return k == K::Char; }
    bool isStatus() const { return k == K::Status; }
    bool isPointer() const { return k == K::Pointer; }
    bool isTable() const { return k == K::Table; }
    bool isBlock() const { return k == K::Block; }
    bool isError() const { return k == K::Error; }
    bool isNumeric() const { return k == K::Int || k == K::Float || k == K::Fixed || k == K::RealLiteral; }
    int size() const { return n; }
    int precision() const { return k == K::Fixed ? n + f : n; }
    int scale() const { return n; }
    int fraction() const { return f; }
    bool untyped() const { return target == nullptr; }
    bool operator==(const Type& o) const;
    bool operator!=(const Type& o) const { return !(*this == o); }
    /// The name of the type class, for messages.
    std::string className() const;
    std::string str() const;
};

/// A value known at compile time (5.0); None stands for a value that is not known.
struct Value {
    enum class K { None, Int, Real, Bits, Chars, Status, Null, Pointer };
    K k = K::None;
    BigInt i;           ///< Int; Bits: the bits, bit 0 being the most significant of `size`
    BigDec r;           ///< Real: a fixed or floating value, exactly
    int size = 0;       ///< Bits
    std::string s;      ///< Chars: one byte per character; Status: the constant
    long long rep = 0;  ///< Status: the representation; Pointer: the address

    static Value Int(BigInt v);
    static Value Real(BigDec v);
    static Value Bits(BigInt bits, int size);
    static Value Chars(std::string v);
    static Value Status(std::string constant, long long rep);
    static Value Null();
    static Value Pointer(long long address);

    bool known() const { return k != K::None; }
    explicit operator bool() const { return k != K::None; }
    bool isInt() const { return k == K::Int; }
    bool isReal() const { return k == K::Real; }
    bool isBits() const { return k == K::Bits; }
    bool isChars() const { return k == K::Chars; }
    bool isStatus() const { return k == K::Status; }
    /// Bit `n` of a bit string, counted from the left.
    bool bit(int n) const { return i.testBit(size - 1 - n); }
    /// Whether the value is a number (integer, fixed or floating).
    bool isNumber() const { return k == K::Int || k == K::Real; }
    /// The value as a number.
    BigDec asNumber() const { return k == K::Int ? BigDec(i) : r; }
    /// Whether both are the same value in the same form.
    bool operator==(const Value& o) const;
    bool operator!=(const Value& o) const { return !(*this == o); }
    std::string str() const;
};

/// A dimension of a table (2.1.2.1).
struct Dim {
    Value lower;        ///< the lower bound: an integer or status value; for `*` zero
    Value upper;        ///< the upper bound; for `*` unknown
    Type type;          ///< the type of the dimension
    bool star = false;  ///< whether the dimension is `*`

    /// The number of elements, or -1 for a `*` dimension.
    long long count() const;
    /// The position of a bound or index value on the dimension's scale.
    static long long ordinal(const Value& v);
    bool contains(const Value& index) const;
    std::string str() const;
    static Dim integer(long long lower, long long upper, const Type& type);
};

/// A control letter of a loop statement (4.2): implicitly declared by the for-clause, with the
/// type of the initial value, and known only within the loop statement.
struct ControlLetter {
    char letter;
    Type type;
    const stmt::For* loop;
};

/// The allocation permanence of a data object (2.1.5).
enum class Alloc { STATIC, AUTOMATIC };
/// Whether a name is a formal parameter (3.3).
enum class Role { NONE, INPUT, OUTPUT };

/// A declared name (1.3.2, 2.0).
struct Symbol {
    std::string name;
    const Name* declaration;  ///< the name in its declaration, or null for implicit declarations
    Scope* scope = nullptr;
    bool def = false;         ///< declared in a DEF specification (2.5.1)
    bool ref = false;         ///< declared in a REF specification (2.5.2)
    std::string compool;      ///< made available by a compool-directive (9.1); empty if not
    bool fromCompool = false;

    Symbol(std::string n, const Name* d) : name(std::move(n)), declaration(d) {}
    virtual ~Symbol() = default;
    std::string key() const { return names::key(name); }
    bool external() const { return def || ref; }
    /// What the name denotes, for messages.
    virtual std::string kind() const = 0;
    std::string str() const { return kind() + " " + name; }
    template <class T>
    T* as() { return dynamic_cast<T*>(this); }
    template <class T>
    const T* as() const { return dynamic_cast<const T*>(this); }
    template <class T>
    bool is() const { return dynamic_cast<const T*>(this) != nullptr; }
};

/// A data object whose declaration is a data declaration: an item, table or block.
struct DataSymbol : Symbol {
    Alloc alloc = Alloc::STATIC;
    Role role = Role::NONE;
    bool constant = false;
    BlockShape* block = nullptr;   ///< the block that contains the object, or null
    bool explicitStatic = false;   ///< whether the declaration contains STATIC
    bool preset = false;           ///< whether the declaration contains a preset
    /// Whether an initialize-directive is in effect at the declaration of this STATIC object (9.10).
    bool zeroed = false;
    using Symbol::Symbol;
    bool formal() const { return role != Role::NONE; }
};

/// An item (2.1.1) or constant item (2.1.3).
struct ItemSymbol final : DataSymbol {
    Type type;
    char rounding = ' ';
    TypeNameSymbol* typeName = nullptr;      ///< the item type name the declaration uses, or null
    Value value;                             ///< the value of a constant item, once known
    const BFormula* presetValue = nullptr;   ///< the bound preset, or null
    const decl::Item* node = nullptr;
    using DataSymbol::DataSymbol;
    std::string kind() const override { return constant ? "constant item" : "item"; }
};

/// A table (2.1.2) or constant table (2.1.3).
struct TableSymbol final : DataSymbol {
    TableShape* shape = nullptr;
    TypeNameSymbol* typeName = nullptr;
    const BPreset* presetValue = nullptr;
    const decl::Table* node = nullptr;
    using DataSymbol::DataSymbol;
    std::string kind() const override { return constant ? "constant table" : "table"; }
};

/// An item of a table or table type (2.1.2.3, 2.1.2.4).
struct TableItemSymbol final : Symbol {
    Type type;
    char rounding = ' ';
    TypeNameSymbol* typeName = nullptr;
    TableShape* owner = nullptr;     ///< the table or table type whose entry declares the item
    TableSymbol* table = nullptr;    ///< the table, if the item belongs to a table rather than a type
    char packing = ' ';              ///< the explicit packing specifier, or a blank
    int word = -1;                   ///< the location within the entry, after layout
    int bit = -1;
    int bits = 0;
    bool starBit = false;            ///< whether the location was given with POS(*, ...)
    const BPreset* presetValue = nullptr;
    const decl::TableItem* node = nullptr;
    using Symbol::Symbol;
    std::string kind() const override { return "table item"; }
};

/// A block (2.1.4).
struct BlockSymbol final : DataSymbol {
    BlockShape* shape = nullptr;
    TypeNameSymbol* typeName = nullptr;
    const BPreset* presetValue = nullptr;
    const decl::Block* node = nullptr;
    using DataSymbol::DataSymbol;
    std::string kind() const override { return "block"; }
};

/// An item, table or block type name (2.2).
struct TypeNameSymbol final : Symbol {
    enum class Kind { ITEM, TABLE, BLOCK };
    Kind typeKind;
    Type itemType;
    char rounding = ' ';
    TableShape* table = nullptr;
    BlockShape* block = nullptr;
    TypeNameSymbol(std::string n, const Name* d, Kind k) : Symbol(std::move(n), d), typeKind(k) {}
    std::string kind() const override {
        return typeKind == Kind::ITEM ? "item type name" : typeKind == Kind::TABLE ? "table type name" : "block type name";
    }
};

/// A statement name (4.0, 2.3).
struct LabelSymbol final : Symbol {
    bool defined = false;   ///< whether a label attaches the name to a statement in its scope
    bool declared = false;  ///< whether a statement-name-declaration declares it
    Role role = Role::NONE;
    /// The loop statements whose controlled statement contains the labelled statement, outermost first.
    std::vector<const Stmt*> loops;
    using Symbol::Symbol;
    std::string kind() const override { return "statement name"; }
};

/// A procedure or function (3.0).
struct SubroutineSymbol final : Symbol {
    /// A formal parameter of a subroutine heading.
    struct Param {
        std::optional<std::string> binding;
        const Name* name;
        bool input;
        Symbol* symbol = nullptr;  ///< the declaration of the parameter in the subroutine, once processed
    };
    bool function = false;
    Type result;
    char resultRounding = ' ';
    std::optional<std::string> attribute;
    std::vector<Param*> inputs;
    std::vector<Param*> outputs;
    const decl::Heading* heading = nullptr;
    const decl::SubroutineDefinition* definition = nullptr;
    const decl::SubroutineDeclaration* declarationNode = nullptr;
    Scope* body = nullptr;         ///< the scope of the subroutine's parameters and local names
    Role role = Role::NONE;
    bool isInline = false;         ///< whether an inline-declaration names it (3.4)
    bool signatureDone = false;    ///< whether its heading and parameter declarations have been analyzed
    bool linkage = false;
    bool reducible = false;
    bool machineSpecific = false;  ///< a machine-specific function of this implementation (3.5)
    using Symbol::Symbol;
    bool recursive() const { return attribute && *attribute == "REC"; }
    std::string kind() const override { return function ? "function" : "procedure"; }
};

/// A define-name (2.4); it occupies its spelling in its scope.
struct DefineSymbol final : Symbol {
    using Symbol::Symbol;
    std::string kind() const override { return "define-name"; }
};

/// The name of a module or compool (1.3.2: compool scope).
struct ModuleNameSymbol final : Symbol {
    using Symbol::Symbol;
    std::string kind() const override { return "module name"; }
};

/// The type name of a typed pointer (2.1.1.7). A type name in a pointer-item-description may be
/// used before its declaration (2.0), so it is resolved when it is first needed.
struct PointerTarget {
    const Name* nameNode;
    Scope* scope;
    TypeNameSymbol* resolved = nullptr;
    bool tried = false;

    PointerTarget(const Name* name, Scope* s) : nameNode(name), scope(s) {}
    /// A target that is already known.
    explicit PointerTarget(TypeNameSymbol* type) : nameNode(type->declaration), scope(nullptr), resolved(type), tried(true) {}
    std::string name() const { return resolved != nullptr ? resolved->name : nameNode->text; }
    /// The type declaration the pointer refers to, or null if there is none.
    TypeNameSymbol* type();
    /// Whether the name was looked up and found to be no type name.
    bool unresolved() { return type() == nullptr; }
};

/// The structure of a table or table type (2.1.2, 2.2): dimensions, structure, entry and the
/// layout of the entry.
struct TableShape {
    enum class Structure { SERIAL, PARALLEL, TIGHT };
    std::string name;                 ///< the name of the table or table type
    bool isType;                      ///< whether a table-type-declaration declares it
    std::vector<Dim> dims;
    Structure structure = Structure::SERIAL;
    int bitsPerEntry = 0;             ///< for a tight table: the explicit or default bits-per-entry
    bool explicitBitsPerEntry = false;
    bool specified = false;           ///< a specified table (2.1.2.4)
    bool variable = false;            ///< a variable-length-entry specified table (V)
    int entrySize = -1;               ///< the entry-size of W NN, or -1
    bool order = false;               ///< whether an !ORDER directive applies to the entry (9.11)
    bool hasEntryType = false;        ///< an entry declared with an unnamed item description
    Type entryType;
    char entryRounding = ' ';
    int entryWord = 0;                ///< the location of a specified unnamed entry (2.1.2.4)
    int entryBit = 0;
    bool entryStarBit = false;
    char packing = ' ';               ///< the packing specifier before the table body or entry type
    std::vector<TableItemSymbol*> items;  ///< the items of the entry in textual order
    TableShape* describedBy = nullptr;    ///< the table type whose entry the table or type uses
    TableShape* like = nullptr;           ///< the table type of a like-option
    TypeNameSymbol* typeSymbol = nullptr; ///< the type symbol of a table type
    int wordsPerEntry = 0;            ///< after layout
    int entryBits = 0;                ///< the minimum number of bits of an entry, after layout
    bool laidOut = false;

    TableShape(std::string n, bool type) : name(std::move(n)), isType(type) {}
    bool dimensioned() const { return !dims.empty(); }
    bool tight() const { return structure == Structure::TIGHT; }
    bool parallel() const { return structure == Structure::PARALLEL; }
    /// The table type that holds the entry: the shape itself or the type it is described by.
    TableShape* entryShape();
    std::vector<TableItemSymbol*>& entryItems() { return entryShape()->items; }
    bool hasItem(const TableItemSymbol* item);
    /// Whether the entry has an unnamed item description rather than items.
    bool unnamedEntry() { return entryShape()->hasEntryType; }
    /// The number of entries, or -1 if a dimension is `*`.
    long long entries() const;
    bool starDimensions() const;
    /// The shape of one entry: an undimensioned table with the same entry.
    TableShape* entry();
    std::string describe() const;
};

/// The contents of a block or block type (2.1.4, 2.2).
struct BlockShape {
    std::string name;
    bool isType;                        ///< whether a block-type-declaration declares it
    std::vector<Symbol*> components;    ///< the data objects of the block in textual order
    bool order = false;                 ///< whether an !ORDER directive applies (9.11)
    bool hasOverlay = false;
    std::vector<std::string> overlays;  ///< the overlay-declarations, as text, for parameter matching
    std::set<Symbol*> overlaid;         ///< the components that overlay-declarations place
    std::vector<long long> overlayWords;  ///< the words each overlay-declaration occupies (2.6)
    std::vector<const decl::Overlay*> overlayDecls;
    Scope* scope = nullptr;             ///< the scope in which the components are declared
    BlockSymbol* symbol = nullptr;      ///< the block declared with this shape, or null for a type
    BlockShape* describedBy = nullptr;  ///< the block type whose contents the block has
    BlockShape* enclosing = nullptr;    ///< the block that encloses this one
    TypeNameSymbol* typeSymbol = nullptr;
    Alloc alloc = Alloc::STATIC;        ///< the allocation permanence, which the components inherit
    int words = 0;                      ///< after layout
    bool laidOut = false;

    BlockShape(std::string n, bool type) : name(std::move(n)), isType(type) {}
    /// The shape holding the components.
    BlockShape* contents();
    /// Whether this block lies within a block type (its components are reached through pointers).
    bool inType() const;
    /// The outermost block type that contains this block, or null.
    BlockShape* outerType();
};

/// A region in which a name has a single meaning (1.3.2): the compool scope, a module, the
/// program-body, or a subroutine.
struct Scope {
    enum class Kind { SYSTEM, COMPOOL, MODULE, BODY, SUBROUTINE };
    Kind kind;
    Scope* parent;
    SubroutineSymbol* owner;  ///< the subroutine of a SUBROUTINE scope
    /// The overlay-declarations of the scope outside blocks, in declaration order (2.6).
    std::vector<const decl::Overlay*> overlays;
    /// The number of words of each spacer of the overlay-declarations in the scope (2.6).
    std::map<const decl::Spacer*, long long> spacers;
    /// The overlay-address of each overlay-declaration that has one and passed the checks (2.6).
    std::map<const decl::Overlay*, long long> overlayAddresses;

    Scope(Kind k, Scope* p, SubroutineSymbol* o) : kind(k), parent(p), owner(o) {}
    /// The symbol of a name in this scope or an enclosing one, or null.
    Symbol* lookup(const std::string& key) const;
    /// The symbol of a name declared in this scope itself, or null.
    Symbol* local(const std::string& key) const;
    /// Adds a symbol; the caller has checked that the spelling is free.
    void add(Symbol* sym);
    /// Adds a symbol declared elsewhere, such as a name made available by a compool-directive.
    void addImported(Symbol* sym);
    /// Replaces the symbol of a name (an implicit declaration made explicit).
    void replace(Symbol* sym) { add(sym); }
    /// The symbols in the order in which their names were first added.
    const std::vector<Symbol*>& symbols() const { return order_; }
    /// Adds the module scopes of the compools whose names are available in this scope, and of the
    /// compools those name in turn (9.1), each once.
    void addCompools(std::vector<Scope*>& out);
    /// Records a status type declared in this scope; status constants are typed with them (7.0).
    void addStatusType(const Type& t);
    /// The status types visible here that contain a status constant; types that differ only in
    /// size count once.
    std::vector<Type> statusTypesWith(const std::string& constant) const;
    /// The innermost subroutine or program-body scope, or null.
    Scope* routine();
    /// The innermost enclosing subroutine, or null.
    SubroutineSymbol* subroutine();

private:
    void put(Symbol* sym);
    std::map<std::string, size_t> index_;
    std::vector<Symbol*> order_;
    std::vector<Type> statusTypes_;
};

// ---------------------------------------------------------------- the bound tree

/// A formula after semantic analysis: every name is resolved and every formula has its type
/// (5, 6, 7). `value` is the value if it is known at compile time (5.0).
struct BFormula {
    enum class K {
        Literal,          ///< a literal, machine parameter value or folded compile-time value
        ItemRef,          ///< an item (6.1); `pointer` is the block dereference of an item in a block type
        TableRef,         ///< a table (no subscript) or table entry (6.1, 6.2)
        TableItemRef,     ///< an item of a table; `pointer` is the table or block dereference
        BlockRef,         ///< a block reference (6.1)
        Deref,            ///< the object a typed pointer designates: @ptr with an optional subscript
        LetterRef,        ///< a control letter (6.2)
        FunctionResult,   ///< the name of a function as the target of an assignment within its body
        Call,             ///< a call of a user-defined function (6.3)
        Intrinsic,        ///< an intrinsic function call, also BIT and BYTE as variables
        MachineParameter, ///< a machine parameter (1.4)
        Unary,            ///< a sign or NOT
        Binary,           ///< an infix operator
        Convert,          ///< an explicit conversion (7.0)
        Rep,              ///< a REP conversion (7.0), also as a variable
        Implicit,         ///< an implicit conversion to the type a context requires (7.0, 8.3.1)
        NameArg,          ///< a name used as an argument: a statement, subroutine, type or block name
        Invalid           ///< a formula with an error
    };
    K k = K::Invalid;
    Type type;
    Value value;
    Span span;
    Symbol* symbol = nullptr;                 ///< the item, table, table item, block, function or name
    const BFormula* pointer = nullptr;        ///< ItemRef, TableRef, TableItemRef, BlockRef, Deref
    OptList<const BFormula*> subscript;       ///< TableRef, TableItemRef, Deref
    ControlLetter* letter = nullptr;          ///< LetterRef
    std::vector<const BFormula*> arguments;   ///< Call: the inputs; Intrinsic, MachineParameter
    std::vector<const BFormula*> outputs;     ///< Call
    TokenKind op = TokenKind::EOF_;           ///< Intrinsic: the function; Unary, Binary: the operator
    std::string name;                         ///< MachineParameter
    const BFormula* operand = nullptr;        ///< Unary, Convert, Rep, Implicit
    const BFormula* left = nullptr;           ///< Binary
    const BFormula* right = nullptr;          ///< Binary
    Type target;                              ///< Convert
    char rounding = ' ';                      ///< Convert: R, T, Z or blank

    bool is(K kind) const { return k == kind; }
    ItemSymbol* item() const { return static_cast<ItemSymbol*>(symbol); }
    TableSymbol* table() const { return static_cast<TableSymbol*>(symbol); }
    TableItemSymbol* tableItem() const { return static_cast<TableItemSymbol*>(symbol); }
    BlockSymbol* block() const { return static_cast<BlockSymbol*>(symbol); }
    SubroutineSymbol* function() const { return static_cast<SubroutineSymbol*>(symbol); }

    static const BFormula* literal(Value value, Type type, Span span);
    static const BFormula* itemRef(ItemSymbol* item, const BFormula* pointer, Type type, Value value, Span span);
    static const BFormula* tableRef(TableSymbol* table, OptList<const BFormula*> subscript, const BFormula* pointer,
            Type type, Span span);
    static const BFormula* tableItemRef(TableItemSymbol* item, OptList<const BFormula*> subscript,
            const BFormula* pointer, Type type, Span span);
    static const BFormula* blockRef(BlockSymbol* block, const BFormula* pointer, Type type, Span span);
    static const BFormula* deref(const BFormula* pointer, OptList<const BFormula*> subscript, Type type, Span span);
    static const BFormula* letterRef(ControlLetter* letter, Type type, Span span);
    static const BFormula* functionResult(SubroutineSymbol* function, Type type, Span span);
    static const BFormula* call(SubroutineSymbol* function, std::vector<const BFormula*> inputs,
            std::vector<const BFormula*> outputs, Type type, Span span);
    static const BFormula* intrinsic(TokenKind function, std::vector<const BFormula*> arguments, Type type,
            Value value, Span span);
    static const BFormula* machineParameter(std::string name, std::vector<const BFormula*> arguments, Type type,
            Value value, Span span);
    static const BFormula* unary(TokenKind op, const BFormula* operand, Type type, Value value, Span span);
    static const BFormula* binary(TokenKind op, const BFormula* left, const BFormula* right, Type type, Value value,
            Span span);
    static const BFormula* convert(Type target, char rounding, const BFormula* operand, Type type, Value value,
            Span span);
    static const BFormula* rep(const BFormula* operand, Type type, Span span);
    static const BFormula* implicit(const BFormula* operand, Type type, Value value, Span span);
    static const BFormula* nameArg(Symbol* symbol, Type type, Span span);
    static const BFormula* invalid(Span span);
};

/// A statement after semantic analysis (4).
struct BStmt {
    enum class K { Assign, While, For, If, Case, Call, Return, Goto, Exit, Stop, Abort, Null, Compound };
    /// A case index or range of a case-index-group, as values of the selector's type.
    struct CaseRange {
        Value lower;
        Value upper;
    };
    /// A case alternative; the default option has no ranges.
    struct Alternative {
        std::vector<CaseRange> ranges;
        bool isDefault;
        const BStmt* body;
        bool fallthru;
    };
    K k;
    std::vector<LabelSymbol*> labels;         ///< the statement names of the labels before the statement
    Span span;
    std::vector<const BFormula*> targets;     ///< Assign; Call: the inputs
    std::vector<const BFormula*> outputs;     ///< Call
    const BFormula* formula = nullptr;        ///< Assign: source; While, If: condition; Case: selector; Stop: code
    const BStmt* body = nullptr;              ///< While, For; If: the then part
    const BStmt* otherwise = nullptr;         ///< If
    ControlLetter* letter = nullptr;          ///< For: the control letter, or
    const BFormula* variable = nullptr;       ///< For: the control variable
    const BFormula* initial = nullptr;        ///< For
    const BFormula* by = nullptr;
    const BFormula* then = nullptr;
    const BFormula* whilePhrase = nullptr;
    std::vector<Alternative> alternatives;    ///< Case
    std::vector<LabelSymbol*> endLabels;      ///< Case, Null, Compound
    SubroutineSymbol* procedure = nullptr;    ///< Call
    LabelSymbol* label = nullptr;             ///< Call: the abort label; Goto: the target
    std::vector<const BStmt*> statements;     ///< Compound

    BStmt(K kind, std::vector<LabelSymbol*> l, Span s) : k(kind), labels(std::move(l)), span(s) {}
};

/// A table or block preset after semantic analysis (2.1.6).
struct BPreset {
    struct Option {
        enum class K {
            Omitted,     ///< an omitted value: the object stays uninitialized
            Item,        ///< a preset value
            Repetition,  ///< count ( options )
            Positioned,  ///< POS (indexes) : option
            Nested       ///< a parenthesized preset list within a block preset
        };
        K k = K::Omitted;
        const BFormula* value = nullptr;
        long long count = 0;
        std::vector<Option> options;  ///< Repetition, Nested; Positioned: the one option
        std::vector<Value> indexes;
    };
    std::vector<Option> options;
};

/// The body of a subroutine or of the program-body after semantic analysis.
struct BRoutine {
    SubroutineSymbol* subroutine;        ///< the subroutine, or null for a program-body or a fragment
    Scope* scope;                        ///< the scope of its names
    std::vector<const BStmt*> statements;
    std::vector<LabelSymbol*> labels;    ///< the labels before its END
    std::vector<const BRoutine*> nested; ///< the nested subroutine definitions
};

/// A module after semantic analysis (1.2).
struct BModule {
    const Module* module;                    ///< the syntax tree of the module
    Scope* scope;                            ///< the scope of the module's own names
    const BRoutine* body;                    ///< the program-body of a main program module, or null
    std::vector<const BRoutine*> subroutines; ///< the non-nested subroutine definitions
};

/// The result of semantic analysis.
struct Analysis {
    std::vector<const BModule*> modules;  ///< the analyzed modules (start symbol MODULE)
    const BRoutine* fragment = nullptr;   ///< the declarations and statements of a fragment
    const BFormula* formula = nullptr;    ///< the formula of a FORMULA fragment
    Scope* scope = nullptr;               ///< the scope of a fragment's names, or of the last module
    std::vector<Diagnostic> diagnostics;  ///< the semantic diagnostics
    bool hasErrors() const;
};

/// Prints a bound tree for inspection: the declared names with their types, and the typed
/// statements.
std::string printBound(const Analysis& a);
/// A formula with the types of its parts: `(AA:U 31 + 1:S 31):S 31`.
std::string printBound(const BFormula* f);

}  // namespace j73
