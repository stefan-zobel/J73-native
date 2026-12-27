// The syntax tree of MIL-STD-1589C. Nodes are immutable and live until the program ends.
#pragma once

#include <optional>
#include <string>
#include <type_traits>
#include <vector>

#include "lex/token.h"

namespace j73 {

struct Node;

/// A name as written, with its place.
struct Name {
    std::string text;
    Span span;
    std::string key() const { return names::key(text); }
};

/// A list that may be absent, which differs from an empty list: `F` and `F()`.
template <class T>
struct OptList : std::vector<T> {
    bool present = false;
    OptList() = default;
    OptList(std::vector<T> items) : std::vector<T>(std::move(items)), present(true) {}
};

/// A value of a node, in the form the tree printer shows it.
struct Printable {
    enum class Kind { Null, Raw, Quoted, Char, Bool, List, Record };
    Kind kind = Kind::Null;
    std::string text;
    char ch = ' ';
    bool flag = false;
    std::vector<Printable> list;
    const Node* node = nullptr;
};

/// The named values of a node, in the order of their declaration.
struct FieldList {
    std::vector<std::pair<std::string, Printable>> fields;
    template <class T>
    void add(const char* name, const T& value);
};

/// A node of the syntax tree.
struct Node {
    Span span;
    explicit Node(Span s) : span(s) {}
    virtual ~Node() = default;
    /// The name of the kind of node, as the tree printer shows it.
    virtual const char* nodeName() const = 0;
    virtual void fields(FieldList& out) const = 0;
    /// This node as a `T`, or null if it is of another kind.
    template <class T>
    const T* as() const { return dynamic_cast<const T*>(this); }
    template <class T>
    bool is() const { return dynamic_cast<const T*>(this) != nullptr; }
};

// ---- conversion of field values for the printer

inline Printable printable(bool v) {
    Printable p;
    p.kind = Printable::Kind::Bool;
    p.flag = v;
    return p;
}
inline Printable printable(char v) {
    Printable p;
    p.kind = Printable::Kind::Char;
    p.ch = v;
    return p;
}
inline Printable printable(int v) {
    Printable p;
    p.kind = Printable::Kind::Raw;
    p.text = std::to_string(v);
    return p;
}
inline Printable printable(const std::string& v) {
    Printable p;
    p.kind = Printable::Kind::Quoted;
    p.text = v;
    return p;
}
inline Printable printable(const std::optional<std::string>& v) { return v ? printable(*v) : Printable(); }
inline Printable printable(TokenKind v) {
    Printable p;
    p.kind = Printable::Kind::Raw;
    p.text = kindName(v);
    return p;
}
inline Printable printable(const Name* v) {
    Printable p;
    if (v != nullptr) {
        p.kind = Printable::Kind::Raw;
        p.text = v->text;
    }
    return p;
}
inline Printable printable(const Token* v) {
    Printable p;
    if (v != nullptr) {
        p.kind = Printable::Kind::Raw;
        p.text = v->text;
    }
    return p;
}
inline Printable printable(const Node* v) {
    Printable p;
    if (v != nullptr) {
        p.kind = Printable::Kind::Record;
        p.node = v;
    }
    return p;
}
template <class T>
Printable printable(const std::vector<T>& v) {
    Printable p;
    p.kind = Printable::Kind::List;
    for (const auto& e : v) {
        p.list.push_back(printable(e));
    }
    return p;
}
inline Printable printable(const std::vector<bool>& v) {
    Printable p;
    p.kind = Printable::Kind::List;
    for (bool e : v) {
        Printable b;
        b.kind = Printable::Kind::Raw;
        b.text = e ? "true" : "false";
        p.list.push_back(b);
    }
    return p;
}
template <class T>
Printable printable(const OptList<T>& v) {
    return v.present ? printable(static_cast<const std::vector<T>&>(v)) : Printable();
}

template <class T>
void FieldList::add(const char* name, const T& value) {
    std::string n = name;
    if (!n.empty() && n.back() == '_') {
        n.pop_back();
    }
    fields.emplace_back(n, printable(value));
}

/// Prints a syntax tree as indented S-expressions, for debugging and tests. Spans are left out.
std::string printTree(const Printable& value);
inline std::string printTree(const Node* node) { return printTree(printable(node)); }

// ---- node definitions

#define J73_FIELD_DECL(type, name) type name;
#define J73_FIELD_PARAM(type, name) type name##_arg,
#define J73_FIELD_INIT(type, name) , name(std::move(name##_arg))
#define J73_FIELD_ADD(type, name) out.add(#name, name);
#define J73_NODE(Name_, Base_, FIELDS)                                                   \
    struct Name_ final : Base_ {                                                         \
        FIELDS(J73_FIELD_DECL)                                                           \
        Name_(FIELDS(J73_FIELD_PARAM) Span span_arg) : Base_(span_arg) FIELDS(J73_FIELD_INIT) {} \
        const char* nodeName() const override { return #Name_; }                         \
        void fields(FieldList& out) const override { (void)out; FIELDS(J73_FIELD_ADD) }  \
    };
#define J73_NO_FIELDS(X)

struct Formula : Node { using Node::Node; };
struct TypeDesc : Node { using Node::Node; };
struct Decl : Node { using Node::Node; };
struct PresetOption : Node { using Node::Node; };
struct Module : Node { using Node::Node; };
/// A statement; every statement has labels.
struct Stmt : Node {
    std::vector<const Name*> labels;
    Stmt(std::vector<const Name*> l, Span s) : Node(s), labels(std::move(l)) {}
};
#define J73_STMT(Name_, FIELDS)                                                          \
    struct Name_ final : Stmt {                                                          \
        FIELDS(J73_FIELD_DECL)                                                           \
        Name_(std::vector<const Name*> labels_arg, FIELDS(J73_FIELD_PARAM) Span span_arg) \
            : Stmt(std::move(labels_arg), span_arg) FIELDS(J73_FIELD_INIT) {}            \
        const char* nodeName() const override { return #Name_; }                         \
        void fields(FieldList& out) const override { out.add("labels", labels); FIELDS(J73_FIELD_ADD) } \
    };

using FormulaList = std::vector<const Formula*>;
using NameList = std::vector<const Name*>;

// ---- type descriptions (2.1.1)
namespace typedesc {
#define F(X) X(bool, signed_) X(char, rounding) X(const Formula*, size)
J73_NODE(IntegerType, TypeDesc, F)
#undef F
#define F(X) X(char, rounding) X(const Formula*, precision)
J73_NODE(FloatingType, TypeDesc, F)
#undef F
#define F(X) X(char, rounding) X(const Formula*, scale) X(const Formula*, fraction)
J73_NODE(FixedType, TypeDesc, F)
#undef F
#define F(X) X(const Formula*, size)
J73_NODE(BitType, TypeDesc, F)
J73_NODE(CharacterType, TypeDesc, F)
#undef F
}  // namespace typedesc

// ---- formulas (5, 6, 7)
namespace formula {
#define F(X) X(std::string, digits)
J73_NODE(IntegerLiteral, Formula, F)
#undef F
#define F(X) X(std::string, text)
J73_NODE(RealLiteral, Formula, F)
#undef F
#define F(X) X(int, beadSize) X(std::string, beads)
J73_NODE(BitLiteral, Formula, F)
#undef F
#define F(X) X(bool, value)
J73_NODE(BooleanLiteral, Formula, F)
#undef F
#define F(X) X(std::string, value)
J73_NODE(CharacterLiteral, Formula, F)
#undef F
J73_NODE(NullLiteral, Formula, J73_NO_FIELDS)
#define F(X) X(std::string, status)
J73_NODE(StatusConstant, Formula, F)
#undef F
/// A name with an optional parenthesized list and an optional dereference: a variable, a named
/// constant, a function call, a table entry, a type name used as a conversion.
#define F(X) X(const Name*, name) X(OptList<const Formula*>, inputs) X(OptList<const Formula*>, outputs) \
    X(const Formula*, dereference)
J73_NODE(Ref, Formula, F)
#undef F
#define F(X) X(char, letter)
J73_NODE(Letter, Formula, F)
#undef F
#define F(X) X(const Formula*, pointer) X(OptList<const Formula*>, subscript)
J73_NODE(Dereference, Formula, F)
#undef F
#define F(X) X(const Formula*, inner)
J73_NODE(Parenthesized, Formula, F)
#undef F
#define F(X) X(TokenKind, operator_) X(const Formula*, operand)
J73_NODE(Unary, Formula, F)
#undef F
#define F(X) X(TokenKind, operator_) X(const Formula*, left) X(const Formula*, right)
J73_NODE(Binary, Formula, F)
#undef F
#define F(X) X(const TypeDesc*, type) X(char, letter) X(const Formula*, argument)
J73_NODE(Conversion, Formula, F)
#undef F
#define F(X) X(TokenKind, function) X(FormulaList, arguments)
J73_NODE(Intrinsic, Formula, F)
#undef F
}  // namespace formula

namespace typedesc {
#define F(X) X(const Formula*, index) X(std::vector<const formula::StatusConstant*>, constants)
J73_NODE(StatusSublist, Node, F)
#undef F
#define F(X) X(const Formula*, size) X(std::vector<const StatusSublist*>, sublists)
J73_NODE(StatusType, TypeDesc, F)
#undef F
#define F(X) X(const Name*, typeName)
J73_NODE(PointerType, TypeDesc, F)
#undef F
#define F(X) X(const Name*, name)
J73_NODE(TypeName, TypeDesc, F)
#undef F
}  // namespace typedesc

// ---- presets (2.1.6)
namespace preset {
J73_NODE(Omitted, PresetOption, J73_NO_FIELDS)
#define F(X) X(const Formula*, value)
J73_NODE(Value, PresetOption, F)
#undef F
#define F(X) X(const Formula*, count) X(std::vector<const PresetOption*>, options)
J73_NODE(Repetition, PresetOption, F)
#undef F
#define F(X) X(FormulaList, indexes) X(const PresetOption*, option)
J73_NODE(Positioned, PresetOption, F)
#undef F
#define F(X) X(std::vector<const PresetOption*>, options)
J73_NODE(Nested, PresetOption, F)
#undef F
}  // namespace preset
#define F(X) X(std::vector<const PresetOption*>, options)
J73_NODE(Preset, Node, F)
#undef F

// ---- statements (4)
namespace stmt {
#define F(X) X(FormulaList, targets) X(const Formula*, value)
J73_STMT(Assignment, F)
#undef F
#define F(X) X(const Formula*, condition) X(const Stmt*, body)
J73_STMT(While, F)
#undef F
#define F(X) X(const Name*, control) X(const Formula*, initial) X(const Formula*, by) X(const Formula*, then) \
    X(const Formula*, whilePhrase) X(const Stmt*, body)
J73_STMT(For, F)
#undef F
#define F(X) X(const Formula*, condition) X(const Stmt*, then) X(const Stmt*, otherwise)
J73_STMT(If, F)
#undef F
#define F(X) X(const Formula*, lower) X(const Formula*, upper)
J73_NODE(CaseIndex, Node, F)
#undef F
#define F(X) X(std::vector<const CaseIndex*>, indexes) X(const Stmt*, body) X(bool, fallthru)
J73_NODE(Alternative, Node, F)
#undef F
#define F(X) X(const Formula*, selector) X(std::vector<const Alternative*>, alternatives) X(NameList, endLabels)
J73_STMT(Case, F)
#undef F
#define F(X) X(const Name*, procedure) X(OptList<const Formula*>, inputs) X(OptList<const Formula*>, outputs) \
    X(const Name*, abortLabel)
J73_STMT(Call, F)
#undef F
J73_STMT(Return, J73_NO_FIELDS)
#define F(X) X(const Name*, target)
J73_STMT(Goto, F)
#undef F
J73_STMT(Exit, J73_NO_FIELDS)
#define F(X) X(const Formula*, code)
J73_STMT(Stop, F)
#undef F
J73_STMT(Abort, J73_NO_FIELDS)
#define F(X) X(NameList, endLabels)
J73_STMT(Null, F)
#undef F
#define F(X) X(std::vector<const Stmt*>, statements) X(NameList, endLabels)
J73_STMT(Compound, F)
#undef F
}  // namespace stmt

// ---- declarations (2, 3)
namespace decl {
struct Entry : Node { using Node::Node; };
struct OverlayElement : Node { using Node::Node; };
using DeclList = std::vector<const Decl*>;
using OverlayExpression = std::vector<std::vector<const OverlayElement*>>;

#define F(X) X(bool, constant) X(const Name*, name) X(bool, isStatic) X(const TypeDesc*, type) X(const Formula*, preset)
J73_NODE(Item, Decl, F)
#undef F
#define F(X) X(const Formula*, lower) X(const Formula*, upper)
J73_NODE(Dimension, Node, F)
#undef F
#define F(X) X(bool, parallel) X(const Formula*, bitsPerEntry)
J73_NODE(Structure, Node, F)
#undef F
#define F(X) X(const Formula*, startingBit) X(const Formula*, startingWord)
J73_NODE(Location, Node, F)
#undef F
#define F(X) X(char, packing) X(const TypeDesc*, type) X(const Preset*, preset) X(OptList<const Decl*>, body)
J73_NODE(OrdinaryEntry, Entry, F)
#undef F
#define F(X) X(bool, variable) X(const Formula*, wordsPerEntry) X(const TypeDesc*, type) X(const Location*, location) \
    X(const Preset*, preset) X(OptList<const Decl*>, body)
J73_NODE(SpecifiedEntry, Entry, F)
#undef F
#define F(X) X(const Structure*, structure) X(const Name*, like) X(const Entry*, entry)
J73_NODE(TableDescription, Node, F)
#undef F
#define F(X) X(bool, constant) X(const Name*, name) X(bool, isStatic) X(std::vector<const Dimension*>, dimensions) \
    X(const TableDescription*, description)
J73_NODE(Table, Decl, F)
#undef F
#define F(X) X(const Name*, name) X(const TypeDesc*, type) X(char, packing) X(const Location*, location) \
    X(const Preset*, preset)
J73_NODE(TableItem, Decl, F)
#undef F
#define F(X) X(const Name*, name) X(bool, isStatic) X(OptList<const Decl*>, body) X(const Name*, typeName) \
    X(const Preset*, preset)
J73_NODE(Block, Decl, F)
#undef F
#define F(X) X(const Name*, name) X(const TypeDesc*, type)
J73_NODE(ItemType, Decl, F)
#undef F
#define F(X) X(const Name*, name) X(std::vector<const Dimension*>, dimensions) X(const TableDescription*, description) \
    X(const Name*, typeName)
J73_NODE(TableType, Decl, F)
#undef F
#define F(X) X(const Name*, name) X(DeclList, body)
J73_NODE(BlockType, Decl, F)
#undef F
#define F(X) X(NameList, names)
J73_NODE(StatementNames, Decl, F)
J73_NODE(Inline, Decl, F)
#undef F
#define F(X) X(const Name*, name) X(NameList, parameters) X(std::string, body)
J73_NODE(Define, Decl, F)
#undef F
#define F(X) X(bool, def) X(bool, compound) X(DeclList, choices)
J73_NODE(External, Decl, F)
#undef F
#define F(X) X(const Name*, name)
J73_NODE(BlockInstance, Decl, F)
#undef F
#define F(X) X(const Formula*, words)
J73_NODE(Spacer, OverlayElement, F)
#undef F
#define F(X) X(const Name*, name)
J73_NODE(OverlayName, OverlayElement, F)
#undef F
#define F(X) X(OverlayExpression, expression)
J73_NODE(OverlayGroup, OverlayElement, F)
#undef F
#define F(X) X(const Formula*, address) X(OverlayExpression, expression)
J73_NODE(Overlay, Decl, F)
#undef F
J73_NODE(Null, Decl, J73_NO_FIELDS)
#define F(X) X(DeclList, declarations)
J73_NODE(Group, Decl, F)
#undef F
#define F(X) X(std::optional<std::string>, binding) X(const Name*, name)
J73_NODE(Parameter, Node, F)
#undef F
#define F(X) X(const Name*, name) X(std::optional<std::string>, attribute) X(std::vector<const Parameter*>, inputs) \
    X(std::vector<const Parameter*>, outputs) X(const TypeDesc*, resultType)
J73_NODE(Heading, Node, F)
#undef F
struct SubroutineDefinition;
#define F(X) X(bool, block) X(DeclList, declarations) X(std::vector<const Stmt*>, statements) \
    X(std::vector<const SubroutineDefinition*>, subroutines) X(NameList, labels)
J73_NODE(Body, Node, F)
#undef F
#define F(X) X(const Heading*, heading) X(const Decl*, parameters)
J73_NODE(SubroutineDeclaration, Decl, F)
#undef F
#define F(X) X(bool, def) X(const Heading*, heading) X(const Body*, body)
J73_NODE(SubroutineDefinition, Decl, F)
#undef F
}  // namespace decl

// ---- modules (1.2)
namespace module {
#define F(X) X(const Name*, name) X(decl::DeclList, declarations)
J73_NODE(Compool, Module, F)
#undef F
#define F(X) X(decl::DeclList, declarations) X(std::vector<const decl::SubroutineDefinition*>, subroutines)
J73_NODE(Procedures, Module, F)
#undef F
#define F(X) X(decl::DeclList, declarations) X(const Name*, name) X(const decl::Body*, body) \
    X(std::vector<const decl::SubroutineDefinition*>, subroutines)
J73_NODE(MainProgram, Module, F)
#undef F
}  // namespace module

/// A directive (9). `after` is the symbol that precedes it, which decides whether it stands at an
/// allowed place; the printer leaves it out.
struct Directive final : Node {
    std::string word;
    std::optional<std::string> fileName;
    NameList names;
    std::vector<bool> parenthesized;
    bool allNames;
    char letter;
    const Formula* control;
    std::optional<std::string> number;
    std::vector<const Token*> symbols;
    const Token* after;
    Directive(std::string w, std::optional<std::string> file, NameList n, std::vector<bool> paren, bool all, char l,
            const Formula* c, std::optional<std::string> num, std::vector<const Token*> sym, const Token* a, Span s)
        : Node(s), word(std::move(w)), fileName(std::move(file)), names(std::move(n)), parenthesized(std::move(paren)),
          allNames(all), letter(l), control(c), number(std::move(num)), symbols(std::move(sym)), after(a) {}
    const char* nodeName() const override { return "Directive"; }
    void fields(FieldList& out) const override {
        out.add("word", word);
        out.add("fileName", fileName);
        out.add("names", names);
        out.add("parenthesized", parenthesized);
        out.add("allNames", allNames);
        out.add("letter", letter);
        out.add("control", control);
        out.add("number", number);
        out.add("symbols", symbols);
    }
};

}  // namespace j73
