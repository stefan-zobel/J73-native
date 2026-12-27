// The intermediate representation: what a program does on the target machine, without the text
// of any output language. Checks, conversions and accesses to table fields are explicit; the
// operations of the run-time library are named, not spelled out.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace j73::ir {

/// How a value is held.
enum class Ty {
    Void,
    I64,    ///< integers, fixed values (as scaled integers), status values
    U64,    ///< bit strings of up to 64 bits, right-justified
    F32,    ///< floating values with up to 24 mantissa bits
    F64,    ///< floating values with more mantissa bits
    Bytes,  ///< the address of characters
    Words,  ///< the address of words of a table
    Names   ///< the address of a list of names (status constants), for messages
};

/// A variable: a scalar, an array of bytes or words, or an array of values.
struct Var {
    std::string name;       ///< unique in its function, or among the statics
    Ty ty = Ty::I64;        ///< the type of a scalar; the element type Bytes or Words of an array
    int64_t count = 0;      ///< the number of elements of an array; 0 for a scalar
    /// An array of values of type `ty`, each held in this many bits (8, 16, 32 or 64); 0 for any
    /// other variable. Its elements are read with Elem and set with an Assign that has an index.
    int elementBits = 0;
    bool elementSigned = true;  ///< whether elements of type I64 are extended with their sign
    bool isStatic = false;  ///< allocated for the whole run
    bool pointer = false;   ///< holds the address of a scalar of type `ty` (an output parameter)
    /// Words in the storage of the program, which pointers address: `offset` words after the
    /// address that `base` holds, or after the beginning of the storage if there is no base.
    /// Such a variable is not declared; its value is the address of its first word.
    bool placed = false;
    Var* base = nullptr;
    int64_t offset = 0;
    std::string comment;    ///< the J73 name and type, for the reader of the output
    /// The initial contents of a word array, if any; of an array of values, the bits of each value.
    std::vector<uint64_t> words;
    std::string bytes;            ///< the initial contents of a static byte array, if any
    bool hasInitial = false;
    int64_t initialInt = 0;       ///< the initial value of a static scalar
    double initialFloat = 0;
};

struct Function;

/// The operations the target machine does itself.
enum class Op {
    Add, Sub, Mul, Neg,                 ///< without checks (wrapping for integers)
    Eq, Ne, Lt, Gt, Le, Ge,             ///< yield 0 or 1 as U64
    And, Or, Xor, Not,                  ///< on bits
    Shl, Shr,                           ///< logical shifts of U64
    AndThen, OrElse,                    ///< short-circuit, on 0 or 1
    Select,                             ///< (condition, then, else)
    ToI64, ToU64, ToF32, ToF64,         ///< conversions between representations
    Offset                              ///< address plus a number of elements
};

struct Expr {
    enum class K {
        Int,     ///< an integer constant
        Float,   ///< a floating constant
        Chars,   ///< the address of constant characters
        Names,   ///< the address of a constant list of names
        Text,    ///< the address of a constant text for a message
        At,      ///< the place of the current statement, for the run-time library
        Var,     ///< the value of a scalar variable, or the address of an array
        Elem,    ///< the element args[0] of `var`, an array of values
        Addr,    ///< the address of a scalar variable
        Op,      ///< an operation of the machine
        Call,    ///< a call of a function of the program or of the run-time library
        Func,    ///< the address of a function of the program, as a word
        As       ///< the word args[0] as the value that the parameter `var` takes
    };
    K k = K::Int;
    Ty ty = Ty::I64;
    int64_t i = 0;
    double f = 0;
    std::string text;               ///< Chars, Text; Call: the name of the function
    std::vector<std::string> names; ///< Names
    Var* var = nullptr;
    Op op = Op::Add;
    std::vector<Expr*> args;
    bool runtime = false;           ///< Call: a function of the run-time library
    /// Call: the function is the one whose address the word args[0] holds; it takes the
    /// parameters of `proto` and yields its result, and args[1] and the following are passed.
    const Function* proto = nullptr;
};

struct Stmt {
    enum class K {
        At,      ///< a J73 statement begins: `site` is its place
        Assign,  ///< var = value (through the address, if the variable is a pointer), or var[index] = value
        Eval,    ///< an expression for its effect
        If,
        Loop,    ///< repeats `body` until a Goto leaves it
        Goto,
        Label,
        Return,  ///< with `value` in a function
        Block
    };
    K k = K::Block;
    int site = -1;
    Var* var = nullptr;
    Expr* index = nullptr;        ///< Assign: the element, if the variable is an array of values
    Expr* value = nullptr;        ///< Assign, Eval, Return; If: the condition
    std::vector<Stmt*> body;      ///< If: the then part; Loop, Block
    std::vector<Stmt*> otherwise; ///< If
    int label = 0;                ///< Goto, Label
};

struct Function {
    std::string name;
    Ty result = Ty::Void;
    std::vector<Var*> params;
    std::vector<Var*> locals;
    std::vector<Stmt*> body;
    std::string comment;
};

struct Site {
    std::string file;
    int line;
    int column;
};

/// Initial contents of words of the storage of the program.
struct Chunk {
    int64_t first;
    std::vector<uint64_t> words;
};

struct Module {
    /// The devices of J73BUS that the program registers before it begins: the names of --device.
    std::vector<std::string> devices;
    std::string sourcePath;        ///< the path of the first source file, for line information
    bool storage = false;          ///< whether the program uses the storage that pointers address
    std::vector<Chunk> reserved;   ///< the words of overlay-declarations with an absolute address (2.6)
    std::vector<Chunk> image;      ///< the other static data in the storage
    std::vector<Var*> statics;
    std::vector<Function*> functions;
    Function* main = nullptr;      ///< the program-body
    std::vector<Site> sites;
};

/// The module as text, for inspection.
std::string print(const Module& m);

}  // namespace j73::ir
