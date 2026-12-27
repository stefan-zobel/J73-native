#include "lower/lower.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <map>
#include <set>

namespace j73 {

namespace {

using ir::Expr;
using ir::Op;
using ir::Stmt;
using ir::Ty;
using ir::Var;

/// A value of a formula in the intermediate representation.
struct Val {
    Expr* e = nullptr;    ///< the value, or the address of the characters
    Expr* len = nullptr;  ///< characters: how many there are; blanks follow up to the size of the type
    int frac = 0;         ///< fixed values: the number of fraction bits of the scaled integer
    const struct Product* product = nullptr;  ///< see Product
};

/// The factors of a product of two fixed values that may need more than 63 bits. A conversion or a
/// store that takes the product computes with the factors, and rounds the exact product once.
struct Product {
    const Expr* of;  ///< the value this describes: a Val with another expression is another value
    Val left;
    Val right;
    Type type;                     ///< of the product
    std::optional<Type> implicit;  ///< the type of an implicit conversion of the product
};

/// A field of a table.
struct FieldInfo {
    int64_t bit;    ///< from the start of the table, for the entry asked for
    int64_t width;
    Type type;
    char rounding;
};

/// A variable in the sense of J73: where a value is stored.
struct Place {
    enum class K {
        Scalar,  ///< a variable of the intermediate representation
        Chars,   ///< a byte array
        Field,   ///< bits of a word array
        Element, ///< an entry of an array of values
        Area,    ///< a table or a table entry as a whole: `count` bits of a word array, from `bit`
        BitSub,  ///< BIT(place, first, count)
        ByteSub, ///< BYTE(place, first, count)
        Rep      ///< REP(place): the bits the variable occupies
    };
    K k = K::Scalar;
    Type type;
    char rounding = ' ';
    Var* var = nullptr;
    Expr* base = nullptr;   ///< Chars: the address; Field: the words
    Expr* bit = nullptr;    ///< Field: the first bit; Element: the entry; substrings: the first position
    int64_t width = 0;      ///< Field, Element: the number of bits; Chars: the number of characters
    Expr* count = nullptr;  ///< substrings; Area: the number of bits
    Expr* step = nullptr;   ///< Area: the distance between its words if they lie apart, else null
    Place* inner = nullptr; ///< substrings: the variable they are part of
};

Expr* newExpr(Expr::K k, Ty ty) {
    Expr* e = new Expr();
    e->k = k;
    e->ty = ty;
    return e;
}

Expr* I(int64_t v) {
    Expr* e = newExpr(Expr::K::Int, Ty::I64);
    e->i = v;
    return e;
}

Expr* U(uint64_t v) {
    Expr* e = newExpr(Expr::K::Int, Ty::U64);
    std::memcpy(&e->i, &v, sizeof v);
    return e;
}

Expr* F(double v, Ty ty) {
    Expr* e = newExpr(Expr::K::Float, ty);
    e->f = v;
    return e;
}

Expr* text(const std::string& s) {
    Expr* e = newExpr(Expr::K::Text, Ty::Bytes);
    e->text = s;
    return e;
}

Expr* chars(const std::string& s) {
    Expr* e = newExpr(Expr::K::Chars, Ty::Bytes);
    e->text = s;
    return e;
}

Expr* at() { return newExpr(Expr::K::At, Ty::I64); }

Expr* use(Var* v) {
    Expr* e = newExpr(Expr::K::Var, v->count > 0 ? v->ty : v->ty);
    e->var = v;
    return e;
}

Expr* addr(Var* v) {
    Expr* e = newExpr(Expr::K::Addr, Ty::Words);
    e->var = v;
    return e;
}

Expr* op(Op o, Ty ty, std::vector<Expr*> args) {
    Expr* e = newExpr(Expr::K::Op, ty);
    e->op = o;
    e->args = std::move(args);
    return e;
}

Expr* rt(const std::string& name, Ty ty, std::vector<Expr*> args) {
    Expr* e = newExpr(Expr::K::Call, ty);
    e->text = name;
    e->args = std::move(args);
    e->runtime = true;
    return e;
}

Stmt* newStmt(Stmt::K k) {
    Stmt* s = new Stmt();
    s->k = k;
    return s;
}

uint64_t mask(int bits) { return bits >= 64 ? ~uint64_t(0) : ((uint64_t(1) << bits) - 1); }

bool isConst(const Expr* e) { return e->k == Expr::K::Int; }

/// A name that is a C identifier and tells the J73 name.
std::string cName(const std::string& prefix, const std::string& name) {
    std::string s = prefix;
    for (char c : name) {
        if (names::isLetter(c) || names::isDigit(c)) {
            s += c;
        } else if (c == '$') {
            s += "_S";
        } else if (c == '\'') {
            s += "_P";
        } else {
            s += '_';
        }
    }
    return s;
}

class Lowering {
public:
    Lowering(Analyzer& analyzer, const std::string& sourcePath)
        : a(analyzer), m(analyzer.machine), types(analyzer.types), ops(analyzer.formulas.valueOps()) {
        mod = new ir::Module();
        mod->sourcePath = sourcePath;
    }

    ir::Module* run(const Analysis& analysis) {
        const BModule* program = nullptr;
        for (const BModule* bm : analysis.modules) {
            if (bm->body != nullptr && program == nullptr) {
                program = bm;
            }
        }
        if (program == nullptr) {
            throw Unsupported{Span(), "a text without a main program module"};
        }
        link(analysis.modules, program);
        prepare(analysis.modules, program);
        // the subroutines of the modules, then the program-body
        for (const BModule* bm : analysis.modules) {
            for (const BRoutine* r : bm->subroutines) {
                declare(r);
            }
        }
        declareNested(program->body);
        for (const BModule* bm : analysis.modules) {
            for (const BRoutine* r : bm->subroutines) {
                define(r);
            }
        }
        defineNested(program->body);
        ir::Function* main = new ir::Function();
        main->name = "j73_program";
        main->comment = "the program-body";
        mod->functions.push_back(main);
        mod->main = main;
        body(main, nullptr, program->body);
        finishImage();
        return mod;
    }

private:
    Analyzer& a;
    const Machine& m;
    const Types& types;
    const ValueOps& ops;
    ir::Module* mod = nullptr;

    // ---- the function being translated
    ir::Function* fn = nullptr;
    SubroutineSymbol* sub = nullptr;
    std::vector<Stmt*>* out_ = nullptr;
    int nextLabel = 1;
    int nextTemp = 0;
    int exitLabel = 0;                      // the end of the function
    std::vector<int> loopExits;             // the ends of the enclosing loops
    // leaving the invocation other than by a return
    int leaveLabel = 0;                     // where the invocation ends without the work of a return
    int dispatchLabel = 0;                  // where an invocation that is being left is looked at
    Var* activation = nullptr;              // the number of the invocation, if it passes statement names
    std::vector<LabelSymbol*> passed;       // the statement names it passes
    LabelSymbol* abortLabel = nullptr;      // of the call with an abort phrase being translated
    Var* leavingVar = nullptr;              // j73_leaving of the run-time library
    std::map<SubroutineSymbol*, ir::Function*> protos;   // the parameters and result of formal subroutines
    std::map<SubroutineSymbol*, ir::Function*> thunks;   // subroutines as they are called through a parameter
    std::map<LabelSymbol*, int> labelIds;
    std::map<ControlLetter*, Var*> letters;
    Var* resultVar = nullptr;
    Var* resultFlag = nullptr;

    // ---- the program
    std::map<Symbol*, Var*> vars;           // the storage of items and tables
    std::map<TableSymbol*, std::vector<Var*>> starCounts;  // the entry counts of formal tables with * dimensions
    std::map<SubroutineSymbol*, ir::Function*> functions;
    std::map<SubroutineSymbol*, Var*> depths;
    std::map<std::string, int> siteIds;
    std::set<std::string> usedNames;

public:
    // ---- the variables of enclosing subroutines (3.1): a nested subroutine receives the address of
    // each one it or a subroutine it calls uses, as a parameter the program does not show. A first
    // translation (`probing`) finds out which ones; its result is not used otherwise.
    bool probing = false;
    std::vector<SubroutineSymbol*> order;                                   // as declared
    std::map<SubroutineSymbol*, std::vector<Symbol*>> uses;                 // found while probing
    std::map<SubroutineSymbol*, std::vector<SubroutineSymbol*>> calls;      // found while probing
    std::map<SubroutineSymbol*, std::vector<Symbol*>> captures;             // what each subroutine receives
    // ---- leaving an invocation other than by a return (4.7, 4.10): the subroutines that contain
    // an ABORT statement, a GOTO to a formal statement name or a call of a formal subroutine
    std::set<SubroutineSymbol*> leavers;                                    // found while probing
    std::set<SubroutineSymbol*> mayLeave;                                   // those, and what calls them

    /// The subroutines whose invocation can end other than by a return.
    std::set<SubroutineSymbol*> leavingSubroutines() const {
        std::set<SubroutineSymbol*> out = leavers;
        for (bool changed = true; changed;) {
            changed = false;
            for (SubroutineSymbol* s : order) {
                auto c = calls.find(s);
                if (c == calls.end() || out.count(s) > 0) {
                    continue;
                }
                for (SubroutineSymbol* callee : c->second) {
                    if (out.count(callee) > 0) {
                        out.insert(s);
                        changed = true;
                        break;
                    }
                }
            }
        }
        return out;
    }

    /// What each subroutine must receive: what it uses itself, and what the subroutines it calls
    /// must receive unless it is its own.
    std::map<SubroutineSymbol*, std::vector<Symbol*>> closure() const {
        std::map<SubroutineSymbol*, std::vector<Symbol*>> out = uses;
        for (bool changed = true; changed;) {
            changed = false;
            for (SubroutineSymbol* s : order) {
                auto c = calls.find(s);
                if (c == calls.end()) {
                    continue;
                }
                for (SubroutineSymbol* callee : c->second) {
                    auto need = out.find(callee);
                    if (need == out.end()) {
                        continue;
                    }
                    std::vector<Symbol*> wanted = need->second;
                    for (Symbol* d : wanted) {
                        std::vector<Symbol*>& mine = out[s];
                        if (d->scope->subroutine() != s && std::find(mine.begin(), mine.end(), d) == mine.end()) {
                            mine.push_back(d);
                            changed = true;
                        }
                    }
                }
            }
        }
        return out;
    }

private:
    std::map<ir::Function*, std::map<Symbol*, Var*>> captured;                       // the parameters
    std::map<ir::Function*, std::map<TableSymbol*, std::vector<Var*>>> capturedCounts;

    /// The parameter by which the function receives a variable of an enclosing subroutine.
    Var* captureParameter(ir::Function* f, Symbol* d, const Span& span) {
        Var* v = new Var();
        if (d->is<LabelSymbol>()) {
            // a formal statement name: its value
            v->ty = Ty::I64;
            v->comment = "the statement name " + d->name + " of an enclosing subroutine";
            v->name = unique(cName("up_", d->name));
            captured[f][d] = v;
            return v;
        }
        if (d->is<SubroutineSymbol>()) {
            // a formal subroutine: what the enclosing subroutine received
            v->ty = Ty::Words;
            v->count = 1;
            v->comment = "the subroutine " + d->name + " of an enclosing subroutine";
            v->name = unique(cName("up_", d->name));
            captured[f][d] = v;
            return v;
        }
        if (d->is<ItemSymbol>() && wordForm(dynamic_cast<DataSymbol*>(d))) {
            // the address of its words
            v->ty = Ty::Words;
            v->count = 1;
            v->comment = d->name + " of an enclosing subroutine";
        } else if (auto* item = d->as<ItemSymbol>()) {
            Ty ty = rep(item->type, span);
            v->ty = ty;
            v->comment = item->name + " " + item->type.str() + " of an enclosing subroutine";
            if (ty == Ty::Bytes) {
                v->count = item->type.size();
            } else {
                v->pointer = true;
            }
        } else if (auto* table = d->as<TableSymbol>()) {
            v->ty = Ty::Words;
            v->count = 1;
            v->comment = "TABLE " + table->shape->describe() + " of an enclosing subroutine";
            if (table->shape->starDimensions()) {
                std::vector<Var*> counts;
                for (size_t i = 0; i < table->shape->dims.size(); i++) {
                    Var* c = new Var();
                    c->name = unique(cName("upn" + std::to_string(i) + "_", table->name));
                    c->ty = Ty::I64;
                    counts.push_back(c);
                }
                capturedCounts[f][table] = counts;
            }
        } else {
            v->ty = Ty::Words;
            v->count = 1;
            v->comment = "BLOCK " + d->name + " of an enclosing subroutine";
        }
        v->name = unique(cName("up_", d->name));
        captured[f][d] = v;
        return v;
    }

    /// A variable of an enclosing subroutine, as the current function has it.
    Var* uplevel(Symbol* d, const Span& span) {
        auto& mine = captured[fn];
        auto it = mine.find(d);
        if (it != mine.end()) {
            return it->second;
        }
        if (!probing || sub == nullptr) {
            unsupported(span, "a variable of an enclosing subroutine used in a nested subroutine");
        }
        uses[sub].push_back(d);
        return captureParameter(fn, d, span);
    }

    /// The variables that hold the entry counts of a formal table with * dimensions, if any.
    const std::vector<Var*>* starVars(TableSymbol* t) {
        if (t == nullptr) {
            return nullptr;
        }
        auto f = capturedCounts.find(fn);
        if (f != capturedCounts.end()) {
            auto it = f->second.find(t);
            if (it != f->second.end()) {
                return &it->second;
            }
        }
        auto it = starCounts.find(t);
        return it == starCounts.end() ? nullptr : &it->second;
    }

    [[noreturn]] void unsupported(const Span& span, const std::string& what) { throw Unsupported{span, what}; }

    // ================================================================ the modules of the program (1.1, 2.5)
    //
    // The modules are translated together. A name that a REF specification declares denotes what
    // the DEF specification of that name defines in any module: for data the object, for a
    // subroutine the definition. External data without a definition is one object for the program.

    std::set<SubroutineSymbol*> defined;                       // the subroutines with a body in the program
    std::map<std::string, SubroutineSymbol*> subroutineDefs;   // the definitions of external subroutines
    std::map<std::string, DataSymbol*> dataDefs;               // the definitions of external data
    std::map<std::string, DataSymbol*> externals;              // external data without a definition

    void link(const std::vector<const BModule*>& modules, const BModule* program) {
        std::function<void(const BRoutine*)> add = [&](const BRoutine* r) {
            if (r->subroutine != nullptr) {
                defined.insert(r->subroutine);
                if (r->subroutine->def) {
                    subroutineDefs[r->subroutine->key()] = r->subroutine;
                }
            }
            for (const BRoutine* n : r->nested) {
                add(n);
            }
        };
        for (const BModule* bm : modules) {
            if (bm == program) {
                add(bm->body);
            }
            for (const BRoutine* r : bm->subroutines) {
                add(r);
                if (r->subroutine != nullptr && bm->module->is<module::Procedures>()) {
                    subroutineDefs.try_emplace(r->subroutine->key(), r->subroutine);
                }
            }
            if (bm->scope != nullptr) {
                for (Symbol* sym : bm->scope->symbols()) {
                    auto* d = dynamic_cast<DataSymbol*>(sym);
                    if (d != nullptr && d->def && sym->scope == bm->scope) {
                        dataDefs[d->key()] = d;
                    }
                }
            }
        }
    }

    /// The data object that a name denotes in the program.
    DataSymbol* canon(DataSymbol* d) {
        if (d == nullptr || !(d->def || d->ref)) {
            return d;
        }
        auto it = dataDefs.find(d->key());
        if (it != dataDefs.end()) {
            return it->second;
        }
        return externals.try_emplace(d->key(), d).first->second;
    }

    /// The subroutine that a name denotes in the program.
    SubroutineSymbol* canon(SubroutineSymbol* s) {
        if (s == nullptr || s->role != Role::NONE || defined.count(s) > 0) {
            return s;
        }
        if (s->ref || s->definition == nullptr) {
            auto it = subroutineDefs.find(s->key());
            if (it != subroutineDefs.end()) {
                return it->second;
            }
        }
        return s;
    }

    // ================================================================ the storage of the program
    //
    // Data whose address a program can observe lives in the words that pointers address
    // (runtime/storage.cpp): the objects LOC is applied to, the names of overlay-declarations,
    // blocks, and the items that are bound to a formal parameter by reference. Static data gets
    // its words here, from word 1 on, with its presets; automatic data lies in a frame that each
    // invocation of its subroutine takes from the stack. The layout is that of J73-jvm.

    std::set<DataSymbol*> stored;    // the data that lives there, decided before the translation
    std::set<Symbol*> resident;      // formal parameters bound by reference whose actual parameters must live there
    std::map<int64_t, uint64_t> image;                  // the initial contents, by word
    int64_t staticTop = 1;
    std::vector<std::pair<int64_t, int64_t>> absolute;  // overlays with an address: first word, word after the last
    Var* frame = nullptr;            // the frame of the function being translated, once it needs one
    int64_t frameWords = 0;
    std::map<Symbol*, int64_t> codeWords;
    std::map<std::pair<ir::Function*, DataSymbol*>, Var*> components;

    /// Where presets are written: the words of a table of its own, or the storage of the program.
    struct Sink {
        std::vector<uint64_t>* own = nullptr;
        std::map<int64_t, uint64_t>* storage = nullptr;
        uint64_t& word(int64_t i) { return own != nullptr ? (*own)[static_cast<size_t>(i)] : (*storage)[i]; }
    };

    struct BlockLayout {
        std::map<Symbol*, int64_t> offsets;
        int64_t words = 0;
    };
    std::map<BlockShape*, BlockLayout> blockLayouts;

    struct OverlayRegion {
        const decl::Overlay* declaration = nullptr;
        int64_t words = 0;
        std::vector<std::pair<Symbol*, int64_t>> members;  // the names and their offsets, in the order of the text
        bool isAbsolute = false;
        int64_t first = -1;        // static data: the first word, once allocated
        int64_t frameOffset = -1;  // automatic data: the offset in the frame, once allocated
    };
    struct ScopeOverlays {
        std::vector<OverlayRegion> regions;
        std::map<Symbol*, std::pair<size_t, int64_t>> places;  // the region of a name and its offset in it
    };
    std::map<Scope*, ScopeOverlays> scopeOverlayCache;

    static Span spanOf(Symbol* sym) { return sym != nullptr && sym->declaration != nullptr ? sym->declaration->span : Span(); }

    /// The number of words a data object occupies.
    int64_t wordsOf(Symbol* sym) {
        if (sym == nullptr) {
            return 0;
        }
        if (auto* b = sym->as<BlockSymbol>()) {
            return std::max<int64_t>(1, blockLayout(b->shape).words);
        }
        if (sym->is<ItemSymbol>() || sym->is<TableSymbol>()) {
            long long w = a.layout.words(sym);
            if (w < 0) {
                unsupported(spanOf(sym), "data whose size is not known");
            }
            return std::max<long long>(w, 1);
        }
        return 0;
    }

    /// Places the names of an overlay-expression from word `start`; returns its size (2.6).
    int64_t overlayPlaces(const decl::OverlayExpression& expr, int64_t start, Scope* scope,
            const std::function<void(Symbol*, int64_t)>& put) {
        int64_t size = 0;
        for (const auto& string : expr) {
            int64_t pos = start;
            for (const decl::OverlayElement* e : string) {
                if (auto* n = e->as<decl::OverlayName>()) {
                    Symbol* sym = scope->local(n->name->key());
                    put(sym, pos);
                    pos += wordsOf(sym);
                } else if (auto* sp = e->as<decl::Spacer>()) {
                    auto f = scope->spacers.find(sp);
                    pos += f == scope->spacers.end() ? 0 : f->second;
                } else if (auto* g = e->as<decl::OverlayGroup>()) {
                    pos += overlayPlaces(g->expression, pos, scope, put);
                }
            }
            size = std::max(size, pos - start);
        }
        return size;
    }

    /// The word offsets of the components of a block: those that no overlay-declaration places
    /// one after the other, then the overlay-declarations of the block (2.1.4, 2.6).
    const BlockLayout& blockLayout(BlockShape* shape) {
        BlockShape* c = shape->contents();
        auto it = blockLayouts.find(c);
        if (it != blockLayouts.end()) {
            return it->second;
        }
        BlockLayout l;
        int64_t at = 0;
        for (Symbol* comp : c->components) {
            if (c->overlaid.count(comp) > 0) {
                continue;
            }
            l.offsets[comp] = at;
            at += wordsOf(comp);
        }
        for (const decl::Overlay* d : c->overlayDecls) {
            at += overlayPlaces(d->expression, at, c->scope, [&](Symbol* sym, int64_t pos) { l.offsets[sym] = pos; });
        }
        l.words = at;
        return blockLayouts[c] = l;
    }

    /// The word offset of a component within the block that declares it.
    int64_t componentOffset(DataSymbol* d) {
        const BlockLayout& l = blockLayout(d->block);
        auto it = l.offsets.find(d);
        if (it == l.offsets.end()) {
            unsupported(spanOf(d), "the component " + d->name + " of a block");
        }
        return it->second;
    }

    /// The word offset of a block within the outermost block type that contains it.
    int64_t offsetInType(BlockShape* s) {
        if (s == nullptr || s->isType || s->symbol == nullptr) {
            return 0;
        }
        return offsetInType(s->enclosing) + componentOffset(s->symbol);
    }

    /// The overlay-declarations of a scope outside blocks (2.6).
    ScopeOverlays& scopeOverlays(Scope* s) {
        auto it = scopeOverlayCache.find(s);
        if (it != scopeOverlayCache.end()) {
            return it->second;
        }
        ScopeOverlays out;
        for (const decl::Overlay* d : s->overlays) {
            OverlayRegion r;
            r.declaration = d;
            size_t index = out.regions.size();
            r.words = overlayPlaces(d->expression, 0, s, [&](Symbol* sym, int64_t pos) {
                r.members.push_back({sym, pos});
                out.places[sym] = {index, pos};
            });
            auto address = s->overlayAddresses.find(d);
            if (address != s->overlayAddresses.end()) {
                r.isAbsolute = true;
                r.first = address->second / m.locsInWord;
            }
            out.regions.push_back(r);
        }
        return scopeOverlayCache[s] = out;
    }

    /// Words of static storage that no overlay-declaration with an address occupies.
    int64_t allocateStatic(int64_t n, const Span& span) {
        int64_t first = staticTop;
        for (size_t i = 0; i < absolute.size(); i++) {
            if (first < absolute[i].second && first + std::max<int64_t>(n, 1) > absolute[i].first) {
                first = absolute[i].second;
                i = static_cast<size_t>(-1);
            }
        }
        int64_t half = m.storageWords() / 2;
        if (first + n > half) {
            unsupported(span, "static data of more than " + std::to_string(half - 1) + " words");
        }
        staticTop = first + std::max<int64_t>(n, 0);
        mod->storage = true;
        return first;
    }

    Var* placedVar(Var* base, int64_t offset, int64_t words, const std::string& comment) {
        Var* v = new Var();
        v->ty = Ty::Words;
        v->count = std::max<int64_t>(words, 1);
        v->placed = true;
        v->base = base;
        v->offset = offset;
        v->comment = comment;
        mod->storage = true;
        return v;
    }

    /// The variable that holds the first word of the frame of the current invocation.
    Var* frameVar() {
        if (frame == nullptr) {
            frame = new Var();
            frame->name = "frame";
            frame->ty = Ty::Words;
            fn->locals.push_back(frame);
        }
        mod->storage = true;
        return frame;
    }

    /// Words in the frame of the current invocation.
    Var* frameWordsFor(int64_t words, const std::string& comment) {
        Var* v = placedVar(frameVar(), frameWords, words, comment);
        frameWords += std::max<int64_t>(words, 1);
        return v;
    }

    bool inStorage(DataSymbol* d) {
        return d->block != nullptr || d->is<BlockSymbol>() || stored.count(d) > 0 || stored.count(canon(d)) > 0;
    }

    /// Whether a formal data parameter denotes its actual parameter (3.3).
    static bool byReference(DataSymbol* d) {
        if (!d->formal() || d->scope == nullptr) {
            return false;
        }
        SubroutineSymbol* owner = d->scope->subroutine();
        return owner != nullptr && !valueBound(owner, d);
    }

    /// Whether an item is held as words: in the storage of the program, or as the actual
    /// parameter that a formal item bound by reference denotes.
    bool wordForm(DataSymbol* d) { return inStorage(d) || (d->is<ItemSymbol>() && byReference(d)); }

    /// The words of a data object in the storage of the program, with its presets.
    Var* allocate(DataSymbol* d, const Span& span) {
        int64_t words = wordsOf(d);
        std::string comment = d->name;
        if (d->scope != nullptr) {
            ScopeOverlays& ov = scopeOverlays(d->scope);
            auto p = ov.places.find(d);
            if (p != ov.places.end()) {
                OverlayRegion& r = ov.regions[p->second.first];
                if (r.isAbsolute || d->alloc == Alloc::STATIC) {
                    if (r.first < 0) {
                        r.first = allocateStatic(r.words, span);
                        presetRegion(r, span);
                    }
                    return placedVar(nullptr, r.first + p->second.second, words, comment);
                }
                if (r.frameOffset < 0) {
                    frameVar();
                    r.frameOffset = frameWords;
                    frameWords += r.words;
                }
                return placedVar(frameVar(), r.frameOffset + p->second.second, words, comment);
            }
        }
        if (d->alloc == Alloc::STATIC) {
            int64_t first = allocateStatic(words, span);
            presetData(d, first, span);
            return placedVar(nullptr, first, words, comment);
        }
        return frameWordsFor(words, comment);
    }

    /// A component of a block: the words of the block from the offset of the component.
    Var* component(DataSymbol* d, const Span& span) {
        if (d->block->symbol == nullptr) {
            unsupported(span, "a component of a block type without a pointer");
        }
        auto key = std::make_pair(fn, d);
        auto it = components.find(key);
        if (it != components.end()) {
            return it->second;
        }
        Var* b = storage(d->block->symbol, span);
        int64_t off = componentOffset(d);
        Var* v = b->placed ? placedVar(b->base, b->offset + off, wordsOf(d), d->name) : placedVar(b, off, wordsOf(d), d->name);
        components[key] = v;
        return v;
    }

    /// A word whose address stands for a statement or subroutine (LOC, 6.3.1).
    int64_t codeWord(Symbol* target, const Span& span) {
        if (auto* s = dynamic_cast<SubroutineSymbol*>(target)) {
            target = canon(s);
        }
        auto it = codeWords.find(target);
        if (it != codeWords.end()) {
            return it->second;
        }
        return codeWords[target] = allocateStatic(1, span);
    }

    // ---- presets in the storage (2.1.6)

    Sink imageSink() { return Sink{nullptr, &image}; }

    void presetRegion(OverlayRegion& r, const Span& span) {
        for (auto& member : r.members) {
            if (auto* d = dynamic_cast<DataSymbol*>(member.first)) {
                presetData(d, r.first + member.second, span);
            }
        }
    }

    void presetItemAt(ItemSymbol* item, const BFormula* preset, int64_t word, const Span& span) {
        if (!preset->value) {
            unsupported(span, "a preset that is not known at compile time");
        }
        putValue(imageSink(), word * 64, types.storageBits(item->type), item->type, item->rounding, preset->value, span);
    }

    void presetData(DataSymbol* d, int64_t word, const Span& span) {
        if (auto* item = d->as<ItemSymbol>()) {
            if (item->presetValue != nullptr) {
                presetItemAt(item, item->presetValue, word, span);
            }
        } else if (auto* table = d->as<TableSymbol>()) {
            if (hasPreset(table)) {
                presetTableAt(table, imageSink(), word * 64, wordsOf(table));
            }
        } else if (auto* block = d->as<BlockSymbol>()) {
            BlockShape* c = block->shape->contents();
            const BlockLayout& l = blockLayout(c);
            if (block->shape->describedBy == nullptr) {
                for (Symbol* comp : c->components) {
                    if (auto* x = dynamic_cast<DataSymbol*>(comp)) {
                        presetData(x, word + l.offsets.at(comp), span);
                    }
                }
            }
            if (block->presetValue != nullptr) {
                presetComponents(c, word, block->presetValue->options, span);
            }
        }
    }

    void presetComponents(BlockShape* c, int64_t word, const std::vector<BPreset::Option>& options, const Span& span) {
        const BlockLayout& l = blockLayout(c);
        using K = BPreset::Option::K;
        for (size_t i = 0; i < options.size() && i < c->components.size(); i++) {
            Symbol* comp = c->components[i];
            int64_t at = word + l.offsets.at(comp);
            const BPreset::Option& o = options[i];
            if (o.k == K::Item && comp->is<ItemSymbol>()) {
                presetItemAt(comp->as<ItemSymbol>(), o.value, at, span);
            } else if (o.k == K::Nested && comp->is<TableSymbol>()) {
                TableSymbol* t = comp->as<TableSymbol>();
                TableShape* e = t->shape->entryShape();
                TablePreset p{*this, t->shape, imageSink(), at * 64, wordsOf(t) * 64, t->shape->entries(),
                        e->hasEntryType ? nullptr : &e->items, span};
                p.apply(o.options);
            } else if (o.k == K::Nested && comp->is<BlockSymbol>()) {
                presetComponents(comp->as<BlockSymbol>()->shape->contents(), at, o.options, span);
            }
        }
    }

    /// The initial contents of the storage, as the program loads them when it starts.
    void finishImage() {
        if (!mod->storage) {
            return;
        }
        auto wordAt = [&](int64_t w) {
            auto it = image.find(w);
            return it == image.end() ? uint64_t(0) : it->second;
        };
        for (const auto& region : absolute) {
            ir::Chunk c;
            c.first = region.first;
            for (int64_t w = region.first; w < region.second; w++) {
                c.words.push_back(wordAt(w));
            }
            mod->reserved.push_back(c);
        }
        ir::Chunk c;
        c.first = 1;
        for (int64_t w = 1; w < staticTop; w++) {
            c.words.push_back(wordAt(w));
        }
        if (!c.words.empty()) {
            mod->image.push_back(c);
        }
    }

    // ---- which data lives in the storage

    struct Binding {
        SubroutineSymbol* callee;
        Symbol* formal;
        const BFormula* actual;
    };
    std::vector<Binding> bindings;
    /// A subroutine passed for a formal subroutine.
    struct Passing {
        SubroutineSymbol* formal;
        SubroutineSymbol* actual;
    };
    std::vector<Passing> passings;

    static bool isVariable(const BFormula* b) {
        using K = BFormula::K;
        return b->is(K::ItemRef) || b->is(K::TableItemRef) || b->is(K::TableRef) || b->is(K::Deref) || b->is(K::BlockRef);
    }

    /// The declared data object that a variable is part of, or null if a pointer leads to it.
    static DataSymbol* rootOf(const BFormula* f) {
        using K = BFormula::K;
        switch (f->k) {
            case K::ItemRef:
            case K::TableRef:
            case K::BlockRef:
                return f->pointer != nullptr ? nullptr : dynamic_cast<DataSymbol*>(f->symbol);
            case K::TableItemRef: {
                TableItemSymbol* item = f->tableItem();
                return f->pointer != nullptr || item->owner->isType ? nullptr : item->table;
            }
            case K::Intrinsic:
                return (f->op == TokenKind::BIT || f->op == TokenKind::BYTE) && !f->arguments.empty()
                        ? rootOf(f->arguments[0]) : nullptr;
            case K::Rep:
                return rootOf(f->operand);
            default:
                return nullptr;
        }
    }

    /// Notes that a data object must live in the storage; true if that is new.
    bool require(DataSymbol* d) {
        if (d == nullptr || d->block != nullptr || d->is<BlockSymbol>()) {
            return false;
        }
        d = canon(d);
        if (byReference(d)) {
            return resident.insert(d).second;
        }
        return stored.insert(d).second;
    }

    void bind(SubroutineSymbol* s, const std::vector<const BFormula*>& ins, const std::vector<const BFormula*>& outs) {
        s = canon(s);
        if (s == nullptr || (s->role == Role::NONE && s->definition == nullptr)) {
            return;
        }
        for (size_t i = 0; i < ins.size() && i < s->inputs.size(); i++) {
            bindings.push_back({s, s->inputs[i]->symbol, ins[i]});
            auto* formal = symAs<SubroutineSymbol>(s->inputs[i]->symbol);
            if (formal != nullptr && ins[i]->is(BFormula::K::NameArg) && symAs<SubroutineSymbol>(ins[i]->symbol) != nullptr) {
                passings.push_back({formal, canon(symAs<SubroutineSymbol>(ins[i]->symbol))});
            }
        }
        for (size_t i = 0; i < outs.size() && i < s->outputs.size(); i++) {
            bindings.push_back({s, s->outputs[i]->symbol, outs[i]});
        }
    }

    void scan(const BFormula* f) {
        if (f == nullptr) {
            return;
        }
        if (f->is(BFormula::K::TableRef)) {
            // the entry of a table with an unnamed item is a value; anything else is made of words
            TableSymbol* t = f->table();
            used(t);
            if (!t->shape->entryShape()->hasEntryType || f->type.isTable()) {
                keepWords(t);
            }
        } else if (f->is(BFormula::K::TableItemRef) && !f->tableItem()->owner->isType) {
            used(f->tableItem()->table);
        } else if (f->is(BFormula::K::Rep)) {
            keepWords(rootOf(f->operand));
            if (f->operand->type.isFloat()) {
                // REP can give the item bits that are no floating value, and take them back
                require(rootOf(f->operand));
            }
        } else if (f->is(BFormula::K::Intrinsic) && !f->arguments.empty() && f->arguments[0]->is(BFormula::K::TableRef)
                && (f->op == TokenKind::NENT || f->op == TokenKind::LBOUND || f->op == TokenKind::UBOUND)) {
            // only the dimensions of the table
            for (size_t i = 1; i < f->arguments.size(); i++) {
                scan(f->arguments[i]);
            }
            return;
        }
        scan(f->pointer);
        for (const BFormula* x : f->subscript) {
            scan(x);
        }
        for (const BFormula* x : f->arguments) {
            scan(x);
        }
        for (const BFormula* x : f->outputs) {
            scan(x);
        }
        scan(f->operand);
        scan(f->left);
        scan(f->right);
        if (f->is(BFormula::K::Call)) {
            bind(f->function(), f->arguments, f->outputs);
        }
        if (f->is(BFormula::K::Intrinsic) && f->op == TokenKind::LOC && !f->arguments.empty()) {
            require(rootOf(f->arguments[0]));
        }
    }

    void scan(const BStmt* st) {
        if (st == nullptr) {
            return;
        }
        for (const BFormula* x : st->targets) {
            scan(x);
        }
        for (const BFormula* x : st->outputs) {
            scan(x);
        }
        scan(st->formula);
        scan(st->variable);
        scan(st->initial);
        scan(st->by);
        scan(st->then);
        scan(st->whilePhrase);
        scan(st->body);
        scan(st->otherwise);
        for (const BStmt::Alternative& alt : st->alternatives) {
            scan(alt.body);
        }
        for (const BStmt* x : st->statements) {
            scan(x);
        }
        if (st->k == BStmt::K::Call) {
            bind(st->procedure, st->targets, st->outputs);
        }
    }

    void scan(const BRoutine* r) {
        SubroutineSymbol* outer = scanned;
        scanned = r->subroutine;
        for (const BStmt* st : r->statements) {
            scan(st);
        }
        for (const BRoutine* n : r->nested) {
            scan(n);
        }
        scanned = outer;
    }

    // ---- tables held as arrays of values
    //
    // A table of which the program only uses the items, one entry at a time, needs no words: each
    // item is an array of values, one for each entry. The words matter, and are kept, where the
    // program can see them: for a table in the storage, a formal table, a table that is used as a
    // whole or with REP, one with items that share bits, and one of which an item is bound to a
    // formal parameter by reference. An enclosing subroutine hands its tables on as words, too.

    std::set<DataSymbol*> asWords;         // the tables whose words the program can see
    SubroutineSymbol* scanned = nullptr;   // the subroutine that is being looked at
    std::map<DataSymbol*, std::vector<Var*>> columns;   // the arrays of a table; none: held as words

    void keepWords(DataSymbol* d) {
        if (d != nullptr) {
            asWords.insert(canon(d));
        }
    }

    void used(TableSymbol* t) {
        DataSymbol* d = canon(t);
        if (d->alloc != Alloc::STATIC && d->scope != nullptr && d->scope->subroutine() != scanned) {
            asWords.insert(d);
        }
    }

    /// The number of bits, 8 to 64, in which an array holds the values of a field, or 0 if it cannot.
    int elementBits(const FieldInfo& f) {
        int64_t bits = 0;
        switch (f.type.k) {
            case Type::K::Int:
            case Type::K::Status:
            case Type::K::Bit:
                bits = types.bitSize(f.type);
                break;
            case Type::K::Fixed:
                bits = f.width;
                break;
            case Type::K::Float:
                bits = ops.floatDigits(f.type) <= 24 ? 32 : 64;
                return f.width == bits ? static_cast<int>(bits) : 0;
            case Type::K::Pointer:
                return f.width == 64 ? 64 : 0;
            default:
                return 0;
        }
        if (bits < 1 || bits > 64 || bits > f.width || f.width > 64) {
            return 0;
        }
        return bits <= 8 ? 8 : bits <= 16 ? 16 : bits <= 32 ? 32 : 64;
    }

    /// The arrays that hold a table, one for each item or one for the unnamed item, made when they
    /// are first needed; empty if the table is held as words.
    const std::vector<Var*>& columnsOf(TableSymbol* table) {
        static const std::vector<Var*> none;
        if (table == nullptr || table->block != nullptr) {
            return none;
        }
        DataSymbol* d = canon(table);
        auto it = columns.find(d);
        if (it != columns.end()) {
            return it->second;
        }
        auto* t = d->as<TableSymbol>();
        if (t == nullptr || t->formal() || inStorage(t) || asWords.count(t) > 0 || t->shape->starDimensions()) {
            return none;
        }
        std::vector<Var*>& out = columns[d];
        TableShape* s = t->shape;
        TableShape* e = s->entryShape();
        int64_t words = tableWords(t);
        int64_t n = std::max<int64_t>(s->entries(), 1);
        // The fields of the first entries: none may share a bit with another. An entry of a table
        // with variable-length entries is one word wherever its items lie (2.1.2.4), so an item
        // can lie in any of the entries up to its last word.
        size_t items = e->hasEntryType ? 1 : e->items.size();
        int64_t looked = 2;
        if (e->variable) {
            for (TableItemSymbol* item : e->items) {
                looked = std::max<int64_t>(looked, item->word + (item->bit + types.itemWidth(item) - 1) / m.bitsInWord + 1);
            }
        }
        std::vector<FieldInfo> first;
        std::vector<std::pair<int64_t, int64_t>> taken;
        for (int64_t k = 0; k < std::min<int64_t>(n, looked); k++) {
            for (size_t i = 0; i < items; i++) {
                FieldInfo f = e->hasEntryType ? entryField(s, k) : itemField(s, k, n, e->items[i]);
                if (k == 0) {
                    first.push_back(f);
                }
                taken.push_back({f.bit, f.bit + f.width});
            }
        }
        std::sort(taken.begin(), taken.end());
        for (size_t i = 1; i < taken.size(); i++) {
            if (taken[i].first < taken[i - 1].second) {
                return out;
            }
        }
        int64_t bytes = 0;
        for (const FieldInfo& f : first) {
            if (f.type.isChar()) {
                if (f.width != static_cast<int64_t>(f.type.size()) * m.bitsInByte) {
                    return out;
                }
                bytes += n * f.type.size();
            } else {
                int bits = elementBits(f);
                if (bits == 0) {
                    return out;
                }
                bytes += n * (bits / 8);
            }
        }
        bool isStatic = t->alloc == Alloc::STATIC;
        if (!isStatic && bytes > 65536 && bytes > words * 8) {
            return out;  // the arrays of a dense table would take more of the stack than its words
        }
        std::vector<uint64_t> image;
        if (hasPreset(t)) {
            image.resize(static_cast<size_t>(words), 0);
            presetTableAt(t, Sink{&image, nullptr}, 0, words);
        }
        for (size_t i = 0; i < items; i++) {
            const FieldInfo& f = first[i];
            std::string name = cName("w_", t->name);
            std::string comment = f.type.str() + " of TABLE " + s->describe();
            if (!e->hasEntryType) {
                name += cName("_", e->items[i]->name);
                comment = e->items[i]->name + " " + comment;
            }
            Var* v;
            if (f.type.isChar()) {
                int64_t size = f.type.size();
                v = newVar(name, Ty::Bytes, n * size, isStatic, comment);
                if (!image.empty()) {
                    for (int64_t k = 0; k < n; k++) {
                        FieldInfo at = e->hasEntryType ? entryField(s, k) : itemField(s, k, n, e->items[i]);
                        for (int64_t c = 0; c < size; c++) {
                            v->bytes += static_cast<char>(bitsAt(image, at.bit + c * m.bitsInByte, m.bitsInByte));
                        }
                    }
                }
            } else {
                Ty ty = rep(f.type, t->declaration->span);
                v = newVar(name, ty, n, isStatic, comment);
                v->elementBits = elementBits(f);
                v->elementSigned = !(f.type.isInt() && !f.type.sign)
                        && !(f.type.isStatus() && !f.type.list->isSigned());
                if (!image.empty()) {
                    bool isSigned = ty == Ty::I64 && v->elementSigned;
                    for (int64_t k = 0; k < n; k++) {
                        FieldInfo at = e->hasEntryType ? entryField(s, k) : itemField(s, k, n, e->items[i]);
                        uint64_t bits = bitsAt(image, at.bit, static_cast<int>(at.width));
                        if (isSigned && at.width < 64 && ((bits >> (at.width - 1)) & 1) != 0) {
                            bits |= ~uint64_t(0) << at.width;
                        }
                        v->words.push_back(bits);
                    }
                }
            }
            out.push_back(v);
        }
        return out;
    }

    static uint64_t bitsAt(const std::vector<uint64_t>& words, int64_t bit, int width) {
        uint64_t v = 0;
        for (int64_t pos = bit; pos < bit + width; pos++) {
            v = (v << 1) | ((words[static_cast<size_t>(pos / 64)] >> (63 - pos % 64)) & 1);
        }
        return v;
    }

    /// Entry k of one of the arrays of a table.
    Place columnPlace(Var* v, Expr* k, const Type& type, char rounding, int64_t width) {
        Place p;
        p.type = type;
        p.rounding = rounding;
        if (type.isChar()) {
            p.k = Place::K::Chars;
            p.base = op(Op::Offset, Ty::Bytes, {use(v), mul(k, I(type.size()))});
            p.width = type.size();
            return p;
        }
        p.k = Place::K::Element;
        p.var = v;
        p.bit = k;
        p.width = width;
        return p;
    }

    /// Decides which data lives in the storage of the program, and places the overlay-declarations
    /// with an absolute address, which come before all other static data (2.6).
    void prepare(const std::vector<const BModule*>& modules, const BModule* program) {
        std::vector<Scope*> scopes;
        auto add = [&](Scope* s) {
            if (s != nullptr && std::find(scopes.begin(), scopes.end(), s) == scopes.end()) {
                scopes.push_back(s);
            }
        };
        std::function<void(const BRoutine*)> walk = [&](const BRoutine* r) {
            add(r->scope);
            for (const BRoutine* n : r->nested) {
                walk(n);
            }
        };
        for (const BModule* bm : modules) {
            add(bm->scope);
            for (const BRoutine* r : bm->subroutines) {
                walk(r);
            }
            if (bm == program) {
                walk(bm->body);
            }
        }
        for (size_t i = 0, n = scopes.size(); i < n; i++) {
            std::vector<Scope*> pools;
            scopes[i]->addCompools(pools);
            for (Scope* s : pools) {
                add(s);
            }
        }
        for (Scope* s : scopes) {
            for (OverlayRegion& r : scopeOverlays(s).regions) {
                for (auto& member : r.members) {
                    if (auto* d = dynamic_cast<DataSymbol*>(member.first)) {
                        stored.insert(d);
                    }
                }
                if (r.isAbsolute) {
                    absolute.push_back({r.first, r.first + r.words});
                    mod->storage = true;
                }
            }
        }
        for (Scope* s : scopes) {
            for (OverlayRegion& r : scopeOverlays(s).regions) {
                if (r.isAbsolute) {
                    presetRegion(r, r.declaration->span);
                }
            }
        }
        for (const BModule* bm : modules) {
            for (const BRoutine* r : bm->subroutines) {
                scan(r);
            }
        }
        scan(program->body);
        // an actual parameter that a formal parameter in the storage denotes lives there too, and
        // an item that a formal item denotes is held as words
        for (bool changed = true; changed;) {
            changed = false;
            // what an actual subroutine needs of its actual parameters, the formal subroutine needs
            for (const Passing& x : passings) {
                auto same = [&](const std::vector<SubroutineSymbol::Param*>& formal,
                        const std::vector<SubroutineSymbol::Param*>& actual) {
                    for (size_t i = 0; i < formal.size() && i < actual.size(); i++) {
                        if (formal[i]->symbol != nullptr && actual[i]->symbol != nullptr
                                && resident.count(actual[i]->symbol) > 0
                                && resident.insert(formal[i]->symbol).second) {
                            changed = true;
                        }
                    }
                };
                same(x.formal->inputs, x.actual->inputs);
                same(x.formal->outputs, x.actual->outputs);
            }
            for (const Binding& b : bindings) {
                auto* formal = dynamic_cast<DataSymbol*>(b.formal);
                if (formal == nullptr || valueBound(b.callee, formal) || !isVariable(b.actual)) {
                    continue;
                }
                DataSymbol* root = rootOf(b.actual);
                if (root == nullptr) {
                    continue;
                }
                keepWords(root);
                if (resident.count(formal) > 0) {
                    changed = require(root) || changed;
                } else if (formal->is<ItemSymbol>() && root->is<ItemSymbol>() && !byReference(root)
                        && types.equivalent(b.actual->type, formal->as<ItemSymbol>()->type)) {
                    changed = require(root) || changed;
                }
            }
        }
    }

    /// The place of a formula in the source text, for an error that is reported there.
    Expr* siteOf(const Span& span) {
        Span root = span.root();
        Position p = root.position();
        std::string key = root.source->name() + ":" + p.str();
        auto it = siteIds.find(key);
        if (it != siteIds.end()) {
            return I(it->second);
        }
        int id = static_cast<int>(mod->sites.size());
        mod->sites.push_back(ir::Site{root.source->name(), p.line, p.column});
        siteIds[key] = id;
        return I(id);
    }

    /// The first word of the object that a pointer designates; the pointer is checked (6.1).
    Expr* target(const BFormula* pointer, const Span& span) {
        mod->storage = true;
        Val p = value(pointer);
        return once(rt("j73_at", Ty::Words, {p.e, siteOf(span)}));
    }

    static Expr* offsetWords(Expr* base, int64_t n) { return n == 0 ? base : op(Op::Offset, Ty::Words, {base, I(n)}); }

    /// Whether a bit position is known to be the first bit of a word.
    static bool aligned(const Expr* e) {
        if (e->k == Expr::K::Int) {
            return e->i % 64 == 0;
        }
        if (e->k == Expr::K::Op && e->op == Op::Mul) {
            return (isConst(e->args[0]) && e->args[0]->i % 64 == 0) || (isConst(e->args[1]) && e->args[1]->i % 64 == 0);
        }
        if (e->k == Expr::K::Op && e->op == Op::Add) {
            return aligned(e->args[0]) && aligned(e->args[1]);
        }
        return false;
    }

    /// The address of the word that holds a bit of the words at `base`.
    static Expr* wordAddress(Expr* base, Expr* bit) {
        if (isConst(bit)) {
            return offsetWords(base, bit->i / 64);
        }
        return op(Op::Offset, Ty::Words, {base, op(Op::Shr, Ty::I64, {bit, I(6)})});
    }

    /// The first word of a data object in a formula; `pointer` is the dereference that leads to a
    /// component of a block type, if any (6.1).
    Expr* dataBase(DataSymbol* d, const BFormula* pointer, const Span& span) {
        if (pointer != nullptr) {
            if (d->block == nullptr) {
                unsupported(span, "this dereference");
            }
            return offsetWords(target(pointer, pointer->span), offsetInType(d->block) + componentOffset(d));
        }
        return use(storage(d, span));
    }

    // ================================================================ small helpers

    void emit(Stmt* s) { out_->push_back(s); }

    void assign(Var* v, Expr* value) {
        Stmt* s = newStmt(Stmt::K::Assign);
        s->var = v;
        s->value = value;
        emit(s);
    }

    void eval(Expr* e) {
        Stmt* s = newStmt(Stmt::K::Eval);
        s->value = e;
        emit(s);
    }

    void jump(int label) {
        Stmt* s = newStmt(Stmt::K::Goto);
        s->label = label;
        emit(s);
    }

    void label(int id) {
        Stmt* s = newStmt(Stmt::K::Label);
        s->label = id;
        emit(s);
    }

    void site(const Span& span) {
        Span root = span.root();
        Position p = root.position();
        std::string key = root.source->name() + ":" + p.str();
        auto it = siteIds.find(key);
        int id;
        if (it == siteIds.end()) {
            id = static_cast<int>(mod->sites.size());
            mod->sites.push_back(ir::Site{root.source->name(), p.line, p.column});
            siteIds[key] = id;
        } else {
            id = it->second;
        }
        Stmt* s = newStmt(Stmt::K::At);
        s->site = id;
        emit(s);
    }

    std::string unique(const std::string& wanted) {
        std::string name = wanted;
        for (int n = 2; !usedNames.insert(name).second; n++) {
            name = wanted + "_" + std::to_string(n);
        }
        return name;
    }

    Var* temp(Ty ty, int64_t count = 0) {
        Var* v = new Var();
        v->name = "t" + std::to_string(++nextTemp);
        v->ty = ty;
        v->count = count;
        fn->locals.push_back(v);
        return v;
    }

    /// The value in a temporary, so that it is computed once and now.
    Expr* once(Expr* e) {
        if (e->k == Expr::K::Int || e->k == Expr::K::Float || (e->k == Expr::K::Var && e->var->count > 0)) {
            return e;
        }
        Var* t = temp(e->ty);
        assign(t, e);
        return use(t);
    }

    // ================================================================ types

    Ty rep(const Type& t, const Span& span) {
        switch (t.k) {
            case Type::K::Int:
            case Type::K::Status:
            case Type::K::Fixed:
                return Ty::I64;
            case Type::K::Bit:
                if (t.size() > 64) {
                    unsupported(span, "bit strings of more than 64 bits");
                }
                return Ty::U64;
            case Type::K::Float:
                return ops.floatDigits(t) <= 24 ? Ty::F32 : Ty::F64;
            case Type::K::Char:
                return Ty::Bytes;
            case Type::K::Table:
                return Ty::Words;
            case Type::K::Pointer:
            case Type::K::NullPointer:
                return Ty::I64;
            case Type::K::Block:
                return Ty::Words;
            default:
                unsupported(span, "a formula of type " + t.str());
        }
    }

    static BigInt lowOf(const Type& t) { return t.sign ? Machine::minInt(t.size()) : BigInt(0); }
    static BigInt highOf(const Type& t) { return Machine::maxInt(t.size()); }

    /// The names of the status constants by representation 0, 1, ...; empty unless the list has
    /// the default representation.
    static std::vector<std::string> statusNames(const Type& t) {
        return t.isStatus() && t.list->defaultRepresentation ? t.list->constants : std::vector<std::string>();
    }

    // ================================================================ constants

    Val constant(const Value& v, const Type& t, const Span& span) {
        Val out;
        switch (t.k) {
            case Type::K::Int:
                if (!v.i.fitsLong()) {
                    unsupported(span, "an integer constant beyond 64 bits");
                }
                out.e = I(v.i.toLong());
                return out;
            case Type::K::Status:
                out.e = I(v.rep);
                return out;
            case Type::K::Pointer:
            case Type::K::NullPointer:
                // an address, or zero for NULL
                out.e = I(v.k == Value::K::Pointer ? v.rep : 0);
                return out;
            case Type::K::Bit:
                rep(t, span);
                out.e = U(static_cast<uint64_t>(v.i.toLong()));
                return out;
            case Type::K::Char:
                out.e = chars(v.s);
                out.len = I(static_cast<int64_t>(v.s.size()));
                return out;
            case Type::K::Float:
                out.e = F(v.asNumber().toDouble(), rep(t, span));
                return out;
            case Type::K::Fixed: {
                // the least number of fraction bits that holds the value exactly, but not fewer
                // than those of the type
                BigDec x = v.asNumber();
                int frac = ops.fixedFraction(t);
                BigDec scaled = x * Machine::pow2(frac);
                while (!scaled.isInteger()) {
                    frac++;
                    scaled = x * Machine::pow2(frac);
                }
                BigInt units = scaled.toBigInt();
                if (!units.fitsLong()) {
                    unsupported(span, "a fixed constant that needs more than 63 bits");
                }
                out.e = I(units.toLong());
                out.frac = frac;
                return out;
            }
            default:
                unsupported(span, "a constant of type " + t.str());
        }
    }

    // ================================================================ data

    Var* newVar(const std::string& name, Ty ty, int64_t count, bool isStatic, const std::string& comment) {
        Var* v = new Var();
        v->name = unique(name);
        v->ty = ty;
        v->count = count;
        v->isStatic = isStatic;
        v->comment = comment;
        if (isStatic) {
            mod->statics.push_back(v);
        } else {
            fn->locals.push_back(v);
        }
        return v;
    }

    /// The words of a table.
    int64_t tableWords(TableSymbol* t) {
        long long w = a.layout.words(t);
        if (w < 0) {
            unsupported(t->declaration->span, "a table whose size is not known");
        }
        return std::max<long long>(w, 1);
    }

    /// The storage of a data object that is no formal parameter; made when it is first needed.
    Var* storage(DataSymbol* d, const Span& span) {
        if (d->block != nullptr) {
            return component(d, span);
        }
        d = canon(d);
        if ((d->formal() || d->alloc != Alloc::STATIC) && d->scope != nullptr && d->scope->subroutine() != sub) {
            return uplevel(d, span);
        }
        auto it = vars.find(d);
        if (it != vars.end()) {
            return it->second;
        }
        if (d->formal()) {
            unsupported(span, "the formal parameter " + d->name + " used outside its subroutine");
        }
        bool isStatic = d->alloc == Alloc::STATIC;
        if (inStorage(d)) {
            Var* placed = allocate(d, span);
            vars[d] = placed;
            return placed;
        }
        Var* v = nullptr;
        if (auto* item = d->as<ItemSymbol>()) {
            Ty ty = rep(item->type, span);
            std::string comment = item->name + " " + item->type.str();
            if (ty == Ty::Bytes) {
                v = newVar(cName("c_", item->name), Ty::Bytes, item->type.size(), isStatic, comment);
            } else {
                v = newVar(cName("v_", item->name), ty, 0, isStatic, comment);
            }
            vars[d] = v;
            if (item->presetValue != nullptr) {
                presetItem(item, v, span);
            }
        } else if (auto* table = d->as<TableSymbol>()) {
            v = newVar(cName("w_", table->name), Ty::Words, tableWords(table), isStatic,
                    "TABLE " + table->shape->describe());
            vars[d] = v;
            presetTable(table, v);
        } else {
            unsupported(span, "blocks");
        }
        return v;
    }

    void presetItem(ItemSymbol* item, Var* v, const Span& span) {
        const BFormula* p = item->presetValue;
        if (!p->value) {
            unsupported(span, "a preset that is not known at compile time");
        }
        if (v->count > 0) {
            v->bytes = p->value.s;
            v->bytes.resize(static_cast<size_t>(v->count), ' ');
            return;
        }
        v->hasInitial = true;
        if (item->type.isFloat()) {
            v->initialFloat = p->value.asNumber().toDouble();
        } else if (item->type.isFixed()) {
            int width = static_cast<int>(types.storageBits(item->type));
            v->initialInt = fieldValue(item->type, p->value.asNumber(), width, item->rounding, span);
        } else {
            Val c = constant(p->value, item->type, span);
            v->initialInt = c.e->i;
        }
    }

    int64_t fieldValue(const Type& t, const BigDec& v, int width, char rounding, const Span& span) {
        try {
            return ValueOps::fieldValue(t, v, width, rounding).toLong();
        } catch (const Violation& x) {
            unsupported(span, "a preset outside the range of its item");
        }
    }

    // ---- presets of tables, computed now

    static void putBits(Sink w, int64_t bit, int width, uint64_t v) {
        for (int k = 0; k < width; k++) {
            int64_t pos = bit + k;
            uint64_t one = (v >> (width - 1 - k)) & 1;
            int shift = 63 - static_cast<int>(pos % 64);
            uint64_t& word = w.word(pos / 64);
            word = (word & ~(uint64_t(1) << shift)) | (one << shift);
        }
    }

    void putValue(Sink w, int64_t bit, int64_t width, const Type& t, char rounding, const Value& v,
            const Span& span) {
        if (t.isChar()) {
            int64_t n = width / 8;
            for (int64_t k = 0; k < n; k++) {
                unsigned char ch = k < static_cast<int64_t>(v.s.size()) ? static_cast<unsigned char>(v.s[k]) : ' ';
                putBits(w, bit + width - n * 8 + k * 8, 8, ch);
            }
            return;
        }
        if (width > 64) {
            unsupported(span, "a preset of a field of more than 64 bits");
        }
        uint64_t bits = 0;
        switch (t.k) {
            case Type::K::Int:
                bits = static_cast<uint64_t>(v.i.toLong());
                break;
            case Type::K::Status:
                bits = static_cast<uint64_t>(v.rep);
                break;
            case Type::K::Pointer:
            case Type::K::NullPointer:
                bits = v.k == Value::K::Pointer ? static_cast<uint64_t>(v.rep) : 0;
                break;
            case Type::K::Bit:
                bits = static_cast<uint64_t>(v.i.toLong());
                break;
            case Type::K::Fixed:
                bits = static_cast<uint64_t>(fieldValue(t, v.asNumber(), static_cast<int>(width), rounding, span));
                break;
            case Type::K::Float:
                if (ops.floatDigits(t) <= 24) {
                    float f = static_cast<float>(v.asNumber().toDouble());
                    uint32_t raw;
                    std::memcpy(&raw, &f, sizeof raw);
                    bits = raw;
                } else {
                    double d = v.asNumber().toDouble();
                    std::memcpy(&bits, &d, sizeof bits);
                }
                break;
            default:
                unsupported(span, "a preset of type " + t.str());
        }
        putBits(w, bit, static_cast<int>(width), bits);
    }

    /// The bit where entry k of a table begins, counted from the start of the table.
    int64_t entryBit(TableShape* s, int64_t k) {
        if (s->tight()) {
            int64_t perWord = std::max(1, m.bitsInWord / std::max(1, s->bitsPerEntry));
            return (k / perWord) * m.bitsInWord + (k % perWord) * s->bitsPerEntry;
        }
        return k * wordsPerEntry(s) * m.bitsInWord;
    }

    int wordsPerEntry(TableShape* s) { return s->wordsPerEntry > 0 ? s->wordsPerEntry : s->entryShape()->wordsPerEntry; }

    FieldInfo itemField(TableShape* s, int64_t k, int64_t n, TableItemSymbol* item) {
        int64_t bit = s->parallel() ? (item->word * std::max<int64_t>(n, 1) + k) * m.bitsInWord + item->bit
                                    : entryBit(s, k) + static_cast<int64_t>(item->word) * m.bitsInWord + item->bit;
        return FieldInfo{bit, types.itemWidth(item), item->type, item->rounding};
    }

    FieldInfo entryField(TableShape* s, int64_t k) {
        TableShape* e = s->entryShape();
        int64_t bit = s->parallel() ? k * m.bitsInWord : entryBit(s, k);
        if (!s->parallel() && e->specified) {
            bit += static_cast<int64_t>(e->entryWord) * m.bitsInWord + (e->entryStarBit ? 0 : e->entryBit);
        }
        return FieldInfo{bit, types.entryWidth(s), e->entryType, e->entryRounding};
    }

    struct TablePreset {
        Lowering& l;
        TableShape* s;
        Sink w;
        int64_t origin;  // the first bit of the table in the sink
        int64_t limit;   // the number of bits of the table
        int64_t n;
        const std::vector<TableItemSymbol*>* slots;  // null: the unnamed entry
        const Span& span;
        int64_t position = 0;

        int64_t slotCount() const { return slots == nullptr ? 1 : std::max<int64_t>(1, static_cast<int64_t>(slots->size())); }

        void apply(const std::vector<BPreset::Option>& options) {
            for (const BPreset::Option& o : options) {
                option(o);
            }
        }

        void option(const BPreset::Option& o) {
            using K = BPreset::Option::K;
            switch (o.k) {
                case K::Omitted:
                    position++;
                    break;
                case K::Item: {
                    int64_t k = position / slotCount();
                    size_t slot = static_cast<size_t>(position % slotCount());
                    FieldInfo f = slots == nullptr ? l.entryField(s, k) : l.itemField(s, k, n, (*slots)[slot]);
                    if (!o.value->value) {
                        l.unsupported(span, "a preset that is not known at compile time");
                    }
                    if (f.bit + f.width > limit) {
                        l.unsupported(span, "a preset beyond the table");
                    }
                    l.putValue(w, origin + f.bit, f.width, f.type, f.rounding, o.value->value, span);
                    position++;
                    break;
                }
                case K::Repetition:
                    for (long long i = 0; i < o.count; i++) {
                        apply(o.options);
                    }
                    break;
                case K::Positioned: {
                    int64_t k = 0;
                    for (size_t i = 0; i < o.indexes.size(); i++) {
                        const Dim& d = s->dims[i];
                        k = k * std::max<long long>(d.count(), 1) + (Dim::ordinal(o.indexes[i]) - Dim::ordinal(d.lower));
                    }
                    position = k * slotCount();
                    option(o.options.front());
                    break;
                }
                case K::Nested:
                    break;
            }
        }
    };

    static bool hasPreset(TableSymbol* t) {
        bool any = t->presetValue != nullptr;
        for (TableItemSymbol* item : t->shape->entryShape()->items) {
            any = any || (item->presetValue != nullptr && item->table == t);
        }
        return any;
    }

    /// Writes the presets of a table whose first bit in the sink is `origin`.
    void presetTableAt(TableSymbol* t, Sink w, int64_t origin, int64_t words) {
        TableShape* s = t->shape;
        TableShape* e = s->entryShape();
        int64_t n = s->entries();
        const Span& span = t->declaration->span;
        if (t->presetValue != nullptr) {
            TablePreset p{*this, s, w, origin, words * 64, n, e->hasEntryType ? nullptr : &e->items, span};
            p.apply(t->presetValue->options);
        }
        for (TableItemSymbol* item : e->items) {
            if (item->presetValue != nullptr && item->table == t) {
                std::vector<TableItemSymbol*> one{item};
                TablePreset p{*this, s, w, origin, words * 64, n, &one, span};
                p.apply(item->presetValue->options);
            }
        }
    }

    void presetTable(TableSymbol* t, Var* v) {
        if (!hasPreset(t)) {
            return;
        }
        std::vector<uint64_t> w(static_cast<size_t>(v->count), 0);
        presetTableAt(t, Sink{&w, nullptr}, 0, v->count);
        v->words = w;
    }

    // ================================================================ variables (6.1)

    /// The number of entries of each dimension of a table: constants, or for a formal table with
    /// * dimensions the variables that hold the counts of the actual table.
    std::vector<Expr*> counts(TableShape* s, TableSymbol* t) {
        std::vector<Expr*> out;
        const std::vector<Var*>* star = starVars(t);
        for (size_t i = 0; i < s->dims.size(); i++) {
            if (s->dims[i].star) {
                if (star == nullptr) {
                    unsupported(t == nullptr ? Span() : t->declaration->span, "a table with * dimensions here");
                }
                out.push_back(use((*star)[i]));
            } else {
                out.push_back(I(s->dims[i].count()));
            }
        }
        return out;
    }

    Expr* add(Expr* x, Expr* y) {
        if (isConst(x) && isConst(y)) {
            return I(x->i + y->i);
        }
        if (isConst(y) && y->i == 0) {
            return x;
        }
        if (isConst(x) && x->i == 0) {
            return y;
        }
        return op(Op::Add, Ty::I64, {x, y});
    }

    Expr* mul(Expr* x, Expr* y) {
        if (isConst(x) && isConst(y)) {
            return I(x->i * y->i);
        }
        if (isConst(y) && y->i == 1) {
            return x;
        }
        if (isConst(x) && x->i == 1) {
            return y;
        }
        if ((isConst(x) && x->i == 0) || (isConst(y) && y->i == 0)) {
            return I(0);
        }
        return op(Op::Mul, Ty::I64, {x, y});
    }

    /// The number of the entry a subscript designates, in row-major order (2.1.6), with the checks
    /// of the bounds (6.1).
    Expr* entryNumber(TableShape* s, TableSymbol* t, const OptList<const BFormula*>& sub) {
        if (!sub.present) {
            return I(0);
        }
        std::vector<Expr*> c = counts(s, t);
        Expr* k = I(0);
        for (size_t i = 0; i < sub.size(); i++) {
            const Dim& d = s->dims[i];
            std::string tail = (sub.size() > 1 ? " of dimension " + std::to_string(i) + " (counted from 0)" : "")
                    + " of " + s->name + " (6.1)";
            Expr* v = value(sub[i]).e;
            Expr* offset;
            if (d.star) {
                offset = rt("j73_index_star", Ty::I64, {v, c[i], text(tail), at()});
            } else {
                int64_t lower = Dim::ordinal(d.lower);
                int64_t upper = Dim::ordinal(d.upper);
                if (isConst(v) && v->i >= lower && v->i <= upper) {
                    offset = I(v->i - lower);
                } else {
                    Expr* names = newExpr(Expr::K::Names, Ty::Names);
                    names->names = statusNames(d.type);
                    offset = rt("j73_index", Ty::I64, {v, I(lower), I(upper), names, text(d.str() + tail), at()});
                }
            }
            k = add(mul(k, c[i]), offset);
        }
        return isConst(k) ? k : once(k);
    }

    /// The first bit of entry k of a table.
    Expr* entryBitExpr(TableShape* s, Expr* k) {
        if (s->tight()) {
            int64_t perWord = std::max(1, m.bitsInWord / std::max(1, s->bitsPerEntry));
            if (isConst(k)) {
                return I(entryBit(s, k->i));
            }
            return rt("j73_tight_bit", Ty::I64, {k, I(perWord), I(s->bitsPerEntry)});
        }
        return mul(k, I(static_cast<int64_t>(wordsPerEntry(s)) * m.bitsInWord));
    }

    /// The number of entries of a table.
    Expr* entryCount(TableShape* s, TableSymbol* t) {
        Expr* n = I(1);
        for (Expr* c : counts(s, t)) {
            n = mul(n, c);
        }
        return n;
    }

    /// The number of bits of a table as a whole (2.1.2.2).
    Expr* tableBits(TableShape* s, TableSymbol* t) {
        if (!s->dimensioned()) {
            if (s->entryShape()->hasEntryType && !s->tight()) {
                return I(types.entryWidth(s));
            }
            return I(s->tight() ? s->bitsPerEntry : static_cast<int64_t>(wordsPerEntry(s)) * m.bitsInWord);
        }
        Expr* n = entryCount(s, t);
        if (s->tight()) {
            int64_t perWord = std::max(1, m.bitsInWord / std::max(1, s->bitsPerEntry));
            if (isConst(n)) {
                int64_t full = (n->i - 1) / perWord;
                return I(full * m.bitsInWord + (n->i - full * perWord) * s->bitsPerEntry);
            }
            return rt("j73_tight_bits", Ty::I64, {n, I(perWord), I(s->bitsPerEntry)});
        }
        return mul(n, I(static_cast<int64_t>(wordsPerEntry(s)) * m.bitsInWord));
    }

    Place areaPlace(Expr* base, Expr* bit, Expr* bits, const Type& type) {
        Place p;
        p.k = Place::K::Area;
        p.type = type;
        p.base = base;
        p.bit = bit;
        p.count = bits;
        return p;
    }

    /// A table at `base` as a whole, an entry without an unnamed item as a whole, or the unnamed
    /// item of an entry. `t` is the table, or null for the table that a pointer designates.
    Place tableOrEntry(TableShape* s, TableSymbol* t, Expr* base, const OptList<const BFormula*>& sub, const Type& type) {
        TableShape* e = s->entryShape();
        if (!sub.present && (type.isTable() || !e->hasEntryType)) {
            return areaPlace(base, I(0), tableBits(s, t), type);
        }
        Expr* k = entryNumber(s, t, sub);
        if (e->hasEntryType && !type.isTable()) {
            if (base == nullptr) {
                return columnPlace(columnsOf(t)[0], k, e->entryType, e->entryRounding, types.entryWidth(s));
            }
            Expr* bit = s->parallel() ? mul(k, I(m.bitsInWord)) : entryBitExpr(s, k);
            if (!s->parallel() && e->specified) {
                bit = add(bit, I(static_cast<int64_t>(e->entryWord) * m.bitsInWord + (e->entryStarBit ? 0 : e->entryBit)));
            }
            return fieldPlace(base, bit, types.entryWidth(s), e->entryType, e->entryRounding);
        }
        Expr* bit = s->parallel() ? mul(k, I(m.bitsInWord)) : entryBitExpr(s, k);
        Place p = areaPlace(base, bit,
                I(s->tight() ? s->bitsPerEntry : static_cast<int64_t>(wordsPerEntry(s)) * m.bitsInWord), type);
        if (s->parallel() && wordsPerEntry(s) > 1) {
            // word i of all entries comes before word i + 1 of any (2.1.2.2)
            p.step = entryCount(s, t);
        }
        return p;
    }

    /// The place of a formula of table or block type.
    Place tablePlace(const BFormula* x) {
        Place p = place(x);
        if (p.k != Place::K::Area) {
            unsupported(x->span, "this table or block as a value");
        }
        return p;
    }

    /// Copies a table or entry; the bits are right-justified where the sizes differ.
    void copyArea(Expr* to, Expr* toBit, Expr* toBits, Expr* from, Expr* fromBit, Expr* fromBits) {
        eval(rt("j73_table_assign", Ty::Void, {to, toBit, toBits, from, fromBit, fromBits}));
    }

    void copyArea(const Place& to, const Place& from) {
        if (to.step == nullptr && from.step == nullptr) {
            copyArea(to.base, to.bit, to.count, from.base, from.bit, from.count);
            return;
        }
        // an entry whose words lie apart; the other one has the same number of words
        auto step = [](const Place& p) { return p.step != nullptr ? p.step : static_cast<Expr*>(I(1)); };
        eval(rt("j73_entry_assign", Ty::Void, {to.base, to.bit, step(to), from.base, from.bit, step(from),
                I(from.count->i / m.bitsInWord)}));
    }

    /// A table or entry copied into words of its own, with the copy's first word as its first bit.
    Var* areaCopy(const Place& p, const Span& span, bool fill, bool inFrame = false) {
        if (!isConst(p.count)) {
            unsupported(span, "a copy of a table whose size is known only when the program runs");
        }
        int64_t words = std::max<int64_t>(1, (p.count->i + m.bitsInWord - 1) / m.bitsInWord);
        // LOC is applied to the formal table: the copy lies in the storage of the program
        Var* t = inFrame ? frameWordsFor(words, "a table bound by value") : temp(Ty::Words, words);
        // all words are given a value: no bits of the last word stay undefined
        copyArea(use(t), I(0), I(words * m.bitsInWord), use(t), I(0), I(0));
        if (fill) {
            copyArea(areaPlace(use(t), I(0), p.count, p.type), p);
        }
        return t;
    }

    Place fieldPlace(Expr* words, Expr* bit, int64_t width, const Type& type, char rounding) {
        Place p;
        p.k = Place::K::Field;
        p.type = type;
        p.rounding = rounding;
        p.base = words;
        p.bit = bit;
        p.width = width;
        return p;
    }

    Place place(const BFormula* x) {
        using K = BFormula::K;
        switch (x->k) {
            case K::ItemRef: {
                ItemSymbol* item = x->item();
                if (x->pointer != nullptr) {
                    return fieldPlace(dataBase(item, x->pointer, x->span), I(0), types.storageBits(item->type), item->type,
                            item->rounding);
                }
                Place p;
                p.type = item->type;
                p.rounding = item->rounding;
                p.var = storage(item, x->span);
                if (p.var->ty == Ty::Words) {
                    // in the storage of the program, or the actual parameter of a reference binding
                    return fieldPlace(use(p.var), I(0), types.storageBits(item->type), item->type, item->rounding);
                }
                if (p.var->ty == Ty::Bytes) {
                    p.k = Place::K::Chars;
                    p.base = use(p.var);
                    p.width = item->type.size();
                }
                return p;
            }
            case K::FunctionResult: {
                if (x->function() != sub || resultVar == nullptr) {
                    unsupported(x->span, "the result of an enclosing function assigned in a nested subroutine");
                }
                assign(resultFlag, I(1));
                Place p;
                p.type = sub->result;
                p.rounding = sub->resultRounding;
                p.var = resultVar;
                if (resultVar->ty == Ty::Bytes) {
                    p.k = Place::K::Chars;
                    p.base = use(resultVar);
                    p.width = sub->result.size();
                }
                return p;
            }
            case K::TableItemRef: {
                TableItemSymbol* item = x->tableItem();
                TableSymbol* t = nullptr;
                TableShape* s = nullptr;
                Expr* base = nullptr;
                if (item->owner->isType) {
                    // an item of a table type: the table is the object the pointer designates
                    if (x->pointer == nullptr || !x->pointer->type.isPointer() || x->pointer->type.target == nullptr
                            || x->pointer->type.target->type() == nullptr
                            || x->pointer->type.target->type()->table == nullptr) {
                        unsupported(x->span, "an item of a table type without a pointer to a table");
                    }
                    s = x->pointer->type.target->type()->table;
                    base = target(x->pointer, x->span);
                } else {
                    t = item->table;
                    s = t->shape;
                    if (x->pointer == nullptr) {
                        const std::vector<Var*>& arrays = columnsOf(t);
                        if (!arrays.empty()) {
                            const auto& items = s->entryShape()->items;
                            size_t i = static_cast<size_t>(std::find(items.begin(), items.end(), item) - items.begin());
                            if (i >= arrays.size()) {
                                unsupported(x->span, "this item of a table");
                            }
                            return columnPlace(arrays[i], entryNumber(s, t, x->subscript), item->type, item->rounding,
                                    types.itemWidth(item));
                        }
                    }
                    base = dataBase(t, x->pointer, x->span);
                }
                Expr* k = entryNumber(s, t, x->subscript);
                Expr* bit;
                if (s->parallel()) {
                    bit = add(mul(add(mul(I(item->word), entryCount(s, t)), k), I(m.bitsInWord)), I(item->bit));
                } else {
                    bit = add(entryBitExpr(s, k), I(static_cast<int64_t>(item->word) * m.bitsInWord + item->bit));
                }
                return fieldPlace(base, bit, types.itemWidth(item), item->type, item->rounding);
            }
            case K::TableRef: {
                TableSymbol* t = x->table();
                if (x->pointer == nullptr && !columnsOf(t).empty()) {
                    return tableOrEntry(t->shape, t, nullptr, x->subscript, x->type);
                }
                return tableOrEntry(t->shape, t, dataBase(t, x->pointer, x->span), x->subscript, x->type);
            }
            case K::BlockRef: {
                BlockSymbol* b = x->block();
                return areaPlace(dataBase(b, x->pointer, x->span), I(0), I(wordsOf(b) * m.bitsInWord), x->type);
            }
            case K::Deref: {
                if (!x->pointer->type.isPointer() || x->pointer->type.target == nullptr
                        || x->pointer->type.target->type() == nullptr) {
                    unsupported(x->span, "a dereference of an untyped pointer");
                }
                TypeNameSymbol* tn = x->pointer->type.target->type();
                Expr* base = target(x->pointer, x->span);
                switch (tn->typeKind) {
                    case TypeNameSymbol::Kind::ITEM:
                        return fieldPlace(base, I(0), types.storageBits(tn->itemType), tn->itemType, tn->rounding);
                    case TypeNameSymbol::Kind::BLOCK:
                        return areaPlace(base, I(0), I(std::max<int64_t>(1, blockLayout(tn->block).words) * m.bitsInWord),
                                x->type);
                    case TypeNameSymbol::Kind::TABLE:
                        return tableOrEntry(tn->table, nullptr, base, x->subscript, x->type);
                }
                unsupported(x->span, "this dereference");
            }
            case K::Rep: {
                Place p;
                p.k = Place::K::Rep;
                p.type = x->type;
                p.inner = new Place(place(x->operand));
                return p;
            }
            case K::Intrinsic:
                if (x->op == TokenKind::BIT || x->op == TokenKind::BYTE) {
                    Place p;
                    p.k = x->op == TokenKind::BIT ? Place::K::BitSub : Place::K::ByteSub;
                    p.type = x->type;
                    p.inner = new Place(place(x->arguments[0]));
                    p.bit = once(value(x->arguments[1]).e);
                    p.count = once(value(x->arguments[2]).e);
                    int64_t size = x->type.size();
                    if (!(isConst(p.bit) && isConst(p.count) && p.count->i > 0 && p.bit->i >= 0
                                && p.bit->i + p.count->i <= size)) {
                        eval(rt("j73_substring", Ty::Void,
                                {p.bit, p.count, I(size), I(x->op == TokenKind::BIT ? 1 : 0), I(1), at()}));
                    }
                    return p;
                }
                unsupported(x->span, "this function as a variable");
            default:
                unsupported(x->span, "this formula as a variable");
        }
    }

    /// The number of fraction bits of the scaled integer that a fixed field of `width` bits holds.
    static int fieldFraction(const Type& t, int64_t width) { return static_cast<int>(width) - 1 - t.scale(); }

    /// The address of the characters of a place of character type, and their number.
    Val charsOf(const Place& p) {
        Val v;
        if (p.k == Place::K::Chars) {
            v.e = p.base;
            v.len = I(p.width);
        } else if (p.k == Place::K::Field) {
            int64_t n = p.width / m.bitsInByte;
            Var* t = temp(Ty::Bytes, n);
            v.e = rt("j73_cget", Ty::Bytes, {p.base, add(p.bit, I(p.width - n * m.bitsInByte)), I(n), use(t)});
            v.len = I(n);
        } else {
            unsupported(Span(), "this character variable");
        }
        return v;
    }

    Val read(const Place& p, const Span& span) {
        Val v;
        switch (p.k) {
            case Place::K::Scalar:
                v.e = use(p.var);
                if (p.type.isFixed()) {
                    v.frac = fieldFraction(p.type, types.storageBits(p.type));
                }
                return v;
            case Place::K::Element:
                v.e = newExpr(Expr::K::Elem, p.var->ty);
                v.e->var = p.var;
                v.e->args = {p.bit};
                if (p.type.isFixed()) {
                    v.frac = fieldFraction(p.type, p.width);
                }
                return v;
            case Place::K::Chars:
                return charsOf(p);
            case Place::K::Field: {
                Expr* w = I(p.width);
                switch (p.type.k) {
                    case Type::K::Char:
                        return charsOf(p);
                    case Type::K::Int:
                        v.e = p.type.sign ? rt("j73_gets", Ty::I64, {p.base, p.bit, w})
                                          : op(Op::ToI64, Ty::I64, {rt("j73_get", Ty::U64, {p.base, p.bit, w})});
                        return v;
                    case Type::K::Status:
                        v.e = p.type.list->isSigned() ? rt("j73_gets", Ty::I64, {p.base, p.bit, w})
                                                      : op(Op::ToI64, Ty::I64, {rt("j73_get", Ty::U64, {p.base, p.bit, w})});
                        return v;
                    case Type::K::Pointer:
                        v.e = rt("j73_gets", Ty::I64, {p.base, p.bit, w});
                        return v;
                    case Type::K::Fixed:
                        v.e = rt("j73_gets", Ty::I64, {p.base, p.bit, w});
                        v.frac = fieldFraction(p.type, p.width);
                        return v;
                    case Type::K::Bit:
                        rep(p.type, span);
                        v.e = rt("j73_get", Ty::U64, {p.base, p.bit, w});
                        return v;
                    case Type::K::Float:
                        v.e = rt(rep(p.type, span) == Ty::F32 ? "j73_f32_of_bits" : "j73_f64_of_bits", rep(p.type, span),
                                {rt("j73_get", Ty::U64, {p.base, p.bit, w}), at()});
                        return v;
                    default:
                        unsupported(span, "a table field of type " + p.type.str());
                }
            }
            case Place::K::Rep:
                return repRead(*p.inner, span);
            case Place::K::BitSub: {
                Val whole = read(*p.inner, span);
                v.e = rt("j73_bit", Ty::U64, {whole.e, p.bit, p.count, I(p.type.size()), at()});
                return v;
            }
            case Place::K::ByteSub: {
                if (p.inner->k == Place::K::Chars) {
                    v.e = op(Op::Offset, Ty::Bytes, {p.inner->base, p.bit});
                    v.len = p.count;
                    return v;
                }
                if (p.inner->k == Place::K::Field && p.inner->type.isChar()) {
                    Var* t = temp(Ty::Bytes, std::max(1, p.type.size()));
                    v.e = rt("j73_cget", Ty::Bytes, {p.inner->base, add(p.inner->bit, mul(p.bit, I(m.bitsInByte))), p.count,
                            use(t)});
                    v.len = p.count;
                    return v;
                }
                unsupported(span, "BYTE of this variable as a value");
            }
            default:
                unsupported(span, "this variable as a value");
        }
    }

    /// Reads an actual output parameter for the formal one on entry. It may be undefined (2.1): bits
    /// that are no floating value do not stop the program if the types are equivalent (3.3).
    Val readActual(const Place& p, const Type& formal, const Span& span) {
        if (p.k == Place::K::Field && p.type.isFloat() && types.equivalent(p.type, formal)) {
            Ty ty = rep(p.type, span);
            Val v;
            v.e = rt(ty == Ty::F32 ? "j73_f32_of_bits_raw" : "j73_f64_of_bits_raw", ty,
                    {rt("j73_get", Ty::U64, {p.base, p.bit, I(p.width)})});
            return v;
        }
        return read(p, span);
    }

    /// The bits a variable occupies, as a bit string (REP, 7.0).
    Val repRead(const Place& p, const Span& span) {
        Val v;
        switch (p.k) {
            case Place::K::Field:
                if (p.width > 64) {
                    unsupported(span, "bit strings of more than 64 bits");
                }
                v.e = rt("j73_get", Ty::U64, {p.base, p.bit, I(p.width)});
                return v;
            case Place::K::Area:
                if (!isConst(p.count) || p.count->i > 64) {
                    unsupported(span, "bit strings of more than 64 bits");
                }
                v.e = rt("j73_get", Ty::U64, {p.base, p.bit, p.count});
                return v;
            case Place::K::Scalar: {
                int64_t width = types.storageBits(p.type);
                if (p.type.isFloat()) {
                    v.e = rt(p.var->ty == Ty::F32 ? "j73_bits_of_f32" : "j73_bits_of_f64", Ty::U64, {use(p.var)});
                } else if (p.type.isBit()) {
                    v.e = use(p.var);
                } else {
                    v.e = op(Op::And, Ty::U64, {op(Op::ToU64, Ty::U64, {use(p.var)}), U(mask(static_cast<int>(width)))});
                }
                return v;
            }
            case Place::K::Chars:
                if (p.width > 8) {
                    unsupported(span, "bit strings of more than 64 bits");
                }
                v.e = rt("j73_chars_to_bits", Ty::U64, {p.base, I(p.width), I(p.width)});
                return v;
            default:
                unsupported(span, "REP of this variable");
        }
    }

    /// Gives a variable the bits of a bit string (REP as a variable, 7.0).
    void repStore(const Place& p, Expr* bits, const Span& span) {
        switch (p.k) {
            case Place::K::Field:
                if (p.width > 64) {
                    unsupported(span, "bit strings of more than 64 bits");
                }
                eval(rt("j73_put", Ty::Void, {p.base, p.bit, I(p.width), bits}));
                return;
            case Place::K::Area:
                if (!isConst(p.count) || p.count->i > 64) {
                    unsupported(span, "bit strings of more than 64 bits");
                }
                eval(rt("j73_put", Ty::Void, {p.base, p.bit, p.count, bits}));
                return;
            case Place::K::Scalar: {
                int64_t width = types.storageBits(p.type);
                if (p.type.isFloat()) {
                    assign(p.var, rt(p.var->ty == Ty::F32 ? "j73_f32_of_bits" : "j73_f64_of_bits", p.var->ty, {bits, at()}));
                } else if (p.type.isBit()) {
                    assign(p.var, bits);
                } else {
                    bool isSigned = p.type.isInt() ? p.type.sign : p.type.isStatus() ? p.type.list->isSigned() : true;
                    assign(p.var, isSigned ? rt("j73_sext", Ty::I64, {bits, I(width)}) : op(Op::ToI64, Ty::I64, {bits}));
                }
                return;
            }
            case Place::K::Chars:
                if (p.width > 8) {
                    unsupported(span, "bit strings of more than 64 bits");
                }
                eval(rt("j73_bits_to_chars", Ty::Bytes, {bits, I(p.width), p.base}));
                return;
            default:
                unsupported(span, "REP of this variable as a variable");
        }
    }

    /// Stores a value that has the type of the place.
    void store(const Place& p, Val v, const Span& span) {
        switch (p.k) {
            case Place::K::Scalar:
                if (p.type.isFixed()) {
                    v.e = toField(v, p.type, types.storageBits(p.type), p.rounding);
                }
                assign(p.var, v.e);
                return;
            case Place::K::Element: {
                Stmt* s = newStmt(Stmt::K::Assign);
                s->var = p.var;
                s->index = p.bit;
                s->value = p.type.isFixed() ? toField(v, p.type, p.width, p.rounding) : v.e;
                emit(s);
                return;
            }
            case Place::K::Chars:
                eval(rt("j73_cmove", Ty::Void, {p.base, I(p.width), v.e, v.len}));
                return;
            case Place::K::Field: {
                Expr* w = I(p.width);
                switch (p.type.k) {
                    case Type::K::Char: {
                        int64_t n = p.width / m.bitsInByte;
                        eval(rt("j73_cput", Ty::Void,
                                {p.base, add(p.bit, I(p.width - n * m.bitsInByte)), I(n), v.e, v.len}));
                        return;
                    }
                    case Type::K::Int:
                    case Type::K::Status:
                    case Type::K::Pointer:
                        eval(rt("j73_put", Ty::Void, {p.base, p.bit, w, op(Op::ToU64, Ty::U64, {v.e})}));
                        return;
                    case Type::K::Fixed:
                        eval(rt("j73_put", Ty::Void,
                                {p.base, p.bit, w, op(Op::ToU64, Ty::U64, {toField(v, p.type, p.width, p.rounding)})}));
                        return;
                    case Type::K::Bit:
                        eval(rt("j73_put", Ty::Void, {p.base, p.bit, w, v.e}));
                        return;
                    case Type::K::Float:
                        eval(rt("j73_put", Ty::Void, {p.base, p.bit, w,
                                rt(rep(p.type, span) == Ty::F32 ? "j73_bits_of_f32" : "j73_bits_of_f64", Ty::U64, {v.e})}));
                        return;
                    default:
                        unsupported(span, "a table field of type " + p.type.str());
                }
            }
            case Place::K::BitSub: {
                // the low `count` bits of the value replace the substring
                int64_t size = p.type.size();
                Val old = read(*p.inner, span);
                Expr* shift = isConst(p.bit) && isConst(p.count) ? static_cast<Expr*>(I(size - p.bit->i - p.count->i))
                        : op(Op::Sub, Ty::I64, {I(size), op(Op::Add, Ty::I64, {p.bit, p.count})});
                Expr* field = isConst(p.count) ? static_cast<Expr*>(U(mask(static_cast<int>(p.count->i))))
                                               : rt("j73_mask", Ty::U64, {p.count});
                Expr* fresh = rt("j73_insert", Ty::U64, {old.e, v.e, field, shift});
                Val nv;
                nv.e = fresh;
                store(*p.inner, nv, span);
                return;
            }
            case Place::K::Area:
                unsupported(span, "this table as a variable here");
            case Place::K::Rep:
                repStore(*p.inner, v.e, span);
                return;
            case Place::K::ByteSub: {
                if (p.inner->k == Place::K::Field && p.inner->type.isChar()) {
                    // the characters from the first one selected, as J73-jvm places them
                    eval(rt("j73_cput", Ty::Void, {p.inner->base, add(p.inner->bit, mul(p.bit, I(m.bitsInByte))),
                            p.count, v.e, v.len}));
                    return;
                }
                if (p.inner->k != Place::K::Chars) {
                    unsupported(span, "BYTE of this variable as a variable");
                }
                eval(rt("j73_cmove", Ty::Void, {op(Op::Offset, Ty::Bytes, {p.inner->base, p.bit}), p.count, v.e, v.len}));
                return;
            }
        }
    }
    // ================================================================ formulas (5, 6, 7)

    static bool big(const Type& t) { return t.size() > 31; }

    static bool scalarClass(const Type& t) {
        return t.isInt() || t.isStatus() || t.isBit() || t.isChar() || t.isFloat() || t.isFixed() || t.isPointer()
                || t.k == Type::K::NullPointer;
    }

    Val value(const BFormula* f) {
        using K = BFormula::K;
        if (f->value && scalarClass(f->type) && !f->is(K::NameArg)) {
            return constant(f->value, f->type, f->span);
        }
        switch (f->k) {
            case K::ItemRef:
            case K::TableItemRef:
            case K::TableRef:
            case K::Deref:
            case K::Rep:
                return read(place(f), f->span);
            case K::Literal:
                if (f->type.k == Type::K::NullPointer || f->type.isPointer()) {
                    Val null;
                    null.e = I(0);
                    return null;
                }
                unsupported(f->span, "this formula");
            case K::LetterRef: {
                auto it = letters.find(f->letter);
                if (it == letters.end()) {
                    unsupported(f->span, "a control letter of an enclosing subroutine");
                }
                Val v;
                v.e = use(it->second);
                if (f->type.isFixed()) {
                    v.frac = ops.fixedFraction(f->type);
                }
                if (f->type.isChar()) {
                    v.len = I(f->type.size());
                }
                return v;
            }
            case K::Call:
                return call(f->function(), f->arguments, f->outputs, f->span, &f->type);
            case K::Intrinsic:
                return intrinsic(f);
            case K::Unary:
                return unary(f);
            case K::Binary:
                return binary(f, false);
            case K::Convert:
                return explicitConversion(f);
            case K::Implicit:
                return convert(value(f->operand), f->operand->type, f->type, ' ', true, f->span);
            default:
                unsupported(f->span, "this formula");
        }
    }

    Expr* typeText(const Type& t) { return text(t.str()); }

    Expr* modeOf(char rounding) { return I(rounding); }

    // ---- conversions (7.0)

    Val convert(Val v, const Type& from, const Type& to, char rounding, bool implicit, const Span& span) {
        if (implicit && types.equivalent(from, to)) {
            return v;
        }
        Val out;
        bool fromPointer = from.isPointer() || from.k == Type::K::NullPointer;
        if (to.isPointer() || to.k == Type::K::NullPointer) {
            // a pointer is an address; a bit string or an integer gives its value
            if (fromPointer || from.isInt()) {
                out.e = v.e;
                return out;
            }
            if (from.isBit()) {
                out.e = op(Op::ToI64, Ty::I64, {v.e});
                return out;
            }
        }
        if (fromPointer && to.isInt()) {
            out.e = v.e;
            return out;
        }
        if (fromPointer && to.isBit()) {
            rep(to, span);
            Expr* bits = op(Op::ToU64, Ty::U64, {v.e});
            out.e = to.size() < 64 ? op(Op::And, Ty::U64, {bits, U(mask(to.size()))}) : bits;
            return out;
        }
        switch (to.k) {
            case Type::K::Int: {
                BigInt lo = lowOf(to);
                BigInt hi = highOf(to);
                if (from.isInt()) {
                    if (lowOf(from) >= lo && highOf(from) <= hi) {
                        return v;
                    }
                    out.e = rt("j73_to_int", Ty::I64, {v.e, I(lo.toLong()), I(hi.toLong()), typeText(to), at()});
                    return out;
                }
                if (from.isBit()) {
                    int size = static_cast<int>(types.bitSize(to));
                    out.e = to.sign ? rt("j73_sext", Ty::I64, {v.e, I(size)}) : op(Op::ToI64, Ty::I64, {v.e});
                    return out;
                }
                if (from.isFixed()) {
                    const Product* p = productOf(v);
                    Expr* r = p != nullptr
                            ? rt("j73_fx_mul_to_int", Ty::I64, {p->left.e, I(p->left.frac), p->right.e, I(p->right.frac),
                                    modeOf(rounding), I(p->type.scale()), I(checkedFraction(p->type)), typeText(p->type), at()})
                            : rt("j73_fx_to_int", Ty::I64, {v.e, I(v.frac), modeOf(rounding)});
                    out.e = rt("j73_to_int", Ty::I64, {r, I(lo.toLong()), I(hi.toLong()), typeText(to), at()});
                    return out;
                }
                if (from.isFloat()) {
                    out.e = rt("j73_f_to_int", Ty::I64, {op(Op::ToF64, Ty::F64, {v.e}), modeOf(rounding), I(lo.toLong()),
                            I(hi.toLong()), typeText(to), at()});
                    return out;
                }
                break;
            }
            case Type::K::Bit: {
                rep(to, span);
                Expr* bits = nullptr;
                int size = 0;
                if (from.isBit()) {
                    bits = v.e;
                    size = from.size();
                } else if (from.isInt() || from.isStatus()) {
                    size = static_cast<int>(types.bitSize(from));
                    bits = op(Op::And, Ty::U64, {op(Op::ToU64, Ty::U64, {v.e}), U(mask(size))});
                } else if (from.isFixed()) {
                    size = static_cast<int>(types.bitSize(from));
                    Expr* units = rt("j73_fx_scale", Ty::I64, {v.e, I(v.frac), I(from.fraction()), I('T'), at()});
                    bits = op(Op::And, Ty::U64, {op(Op::ToU64, Ty::U64, {units}), U(mask(size))});
                } else if (from.isFloat()) {
                    size = static_cast<int>(types.bitSize(from));
                    bits = rt(size == 32 ? "j73_bits_of_f32" : "j73_bits_of_f64", Ty::U64, {v.e});
                } else if (from.isChar()) {
                    size = 64;
                    bits = rt("j73_chars_to_bits", Ty::U64, {v.e, v.len, I(from.size())});
                }
                if (bits == nullptr) {
                    break;
                }
                out.e = to.size() < size ? op(Op::And, Ty::U64, {bits, U(mask(to.size()))}) : bits;
                return out;
            }
            case Type::K::Char: {
                if (from.isChar()) {
                    out.e = v.e;
                    out.len = isConst(v.len) ? static_cast<Expr*>(I(std::min<int64_t>(v.len->i, to.size())))
                                             : rt("j73_min", Ty::I64, {v.len, I(to.size())});
                    return out;
                }
                if (from.isBit()) {
                    int64_t n = from.size() / m.bitsInByte;
                    Var* t = temp(Ty::Bytes, std::max<int64_t>(n, 1));
                    out.e = rt("j73_bits_to_chars", Ty::Bytes, {v.e, I(n), use(t)});
                    out.len = I(std::min<int64_t>(n, to.size()));
                    return out;
                }
                break;
            }
            case Type::K::Status: {
                if (from.isStatus()) {
                    return v;
                }
                if (from.isBit()) {
                    Expr* reps = newExpr(Expr::K::Names, Ty::Names);
                    if (!to.list->defaultRepresentation) {
                        unsupported(span, "a bit string converted to a status type with a specified representation");
                    }
                    reps->names = to.list->constants;
                    out.e = rt("j73_bits_to_status", Ty::I64,
                            {v.e, I(from.size()), I(static_cast<int64_t>(to.list->constants.size())), typeText(to), at()});
                    (void)reps;
                    return out;
                }
                break;
            }
            case Type::K::Float: {
                Ty ty = rep(to, span);
                int digits = ops.floatDigits(to);
                char mode = implicit ? 'N' : rounding;
                Expr* d = nullptr;
                if (from.isFloat()) {
                    if (ops.floatDigits(from) <= digits) {
                        out.e = ty == v.e->ty ? v.e : op(ty == Ty::F32 ? Op::ToF32 : Op::ToF64, ty, {v.e});
                        return out;
                    }
                    d = rt("j73_f_round", Ty::F64, {op(Op::ToF64, Ty::F64, {v.e}), I(digits), modeOf(mode), typeText(to), at()});
                } else if (from.isInt()) {
                    d = rt("j73_int_to_f", Ty::F64, {v.e, I(digits), modeOf(mode), typeText(to), at()});
                } else if (from.isFixed()) {
                    const Product* p = productOf(v);
                    d = p != nullptr
                            ? rt("j73_fx_mul_to_f", Ty::F64, {p->left.e, I(p->left.frac), p->right.e, I(p->right.frac),
                                    I(p->type.scale()), I(checkedFraction(p->type)), typeText(p->type), I(digits),
                                    modeOf(mode), typeText(to), at()})
                            : rt("j73_fx_to_f", Ty::F64, {v.e, I(v.frac), I(digits), modeOf(mode), typeText(to), at()});
                } else if (from.isBit()) {
                    out.e = rt(ty == Ty::F32 ? "j73_f32_of_bits" : "j73_f64_of_bits", ty, {v.e, at()});
                    return out;
                }
                if (d == nullptr) {
                    break;
                }
                out.e = ty == Ty::F32 ? op(Op::ToF32, Ty::F32, {d}) : d;
                return out;
            }
            case Type::K::Fixed: {
                int target = ops.fixedFraction(to);
                Expr* range = I(to.fraction());
                Expr* units = nullptr;
                if (from.isFixed() && implicit) {
                    units = v.e;
                    out.frac = v.frac;
                } else if (from.isFixed() || from.isInt()) {
                    out.frac = target;
                    out.e = rt("j73_fx_conv", Ty::I64, {v.e, I(from.isInt() ? 0 : v.frac), I(target), modeOf(rounding),
                            I(to.scale()), range, I(1), typeText(to), at()});
                    return out;
                } else if (from.isFloat()) {
                    out.frac = target;
                    out.e = rt("j73_f_to_fx", Ty::I64, {op(Op::ToF64, Ty::F64, {v.e}), I(target),
                            modeOf(implicit ? ' ' : rounding), I(to.scale()), range, typeText(to), at()});
                    return out;
                } else if (from.isBit()) {
                    units = rt("j73_sext", Ty::I64, {v.e, I(static_cast<int64_t>(types.bitSize(to)))});
                    out.frac = to.fraction();
                }
                if (units == nullptr) {
                    break;
                }
                out.e = rt("j73_fx_range", Ty::I64, {units, I(out.frac), I(to.scale()), range, I(1), typeText(to), at()});
                if (const Product* p = from.isFixed() ? productOf(v) : nullptr; p != nullptr && !p->implicit) {
                    out.product = newProduct({out.e, p->left, p->right, p->type, to});
                }
                return out;
            }
            default:
                break;
        }
        unsupported(span, "the conversion of " + from.str() + " to " + to.str());
    }

    Val explicitConversion(const BFormula* c) {
        const BFormula* x = c->operand;
        const Type& from = x->type;
        const Type& to = c->target;
        // the exact value of a fixed formula with an operator is rounded once, to the target (5.1.3)
        if (to.isFixed() && x->is(BFormula::K::Binary) && (from.isFixed() || from.k == Type::K::FixedQuotient)) {
            int target = ops.fixedFraction(to);
            Val out;
            out.frac = target;
            Expr* mode = modeOf(c->rounding);
            Expr* scale = I(to.scale());
            Expr* range = I(to.fraction());
            if (from.k == Type::K::FixedQuotient) {
                // the exact quotient, rounded once to the fraction of the target
                Val l = value(x->left);
                Val r = value(x->right);
                out.e = rt("j73_fx_quot", Ty::I64,
                        {l.e, I(l.frac), r.e, I(r.frac), I(target), mode, scale, range, I(2), typeText(to), at()});
            } else if (x->op == TokenKind::SLASH) {
                // divided by an integer: truncated at the fraction of the numerator's type first, as in J73-jvm
                Val v = binary(x, true);
                out.e = rt("j73_fx_conv", Ty::I64, {v.e, I(v.frac), I(target), mode, scale, range, I(2), typeText(to), at()});
            } else {
                // the exact sum, difference or product may need more than 64 bits
                Val l = value(x->left);
                Val r = value(x->right);
                out.e = fixedArith(x->op, l, r, target, mode, scale, range, I(2), typeText(to));
            }
            return out;
        }
        return convert(value(x), from, to, c->rounding, false, c->span);
    }

    /// The scaled integer that a fixed field of `width` bits holds after a store of the value.
    Expr* toField(Val v, const Type& t, int64_t width, char rounding) {
        if (const Product* p = productOf(v)) {
            bool converted = p->implicit.has_value();
            return rt("j73_fx_mul_field", Ty::I64, {p->left.e, I(p->left.frac), p->right.e, I(p->right.frac),
                    I(p->type.scale()), I(checkedFraction(p->type)), typeText(p->type),
                    I(converted ? p->implicit->scale() : 0), I(converted ? p->implicit->fraction() : 0),
                    converted ? typeText(*p->implicit) : text(""), I(fieldFraction(t, width)), modeOf(rounding), I(width),
                    typeText(t), at()});
        }
        return rt("j73_fx_field", Ty::I64, {v.e, I(v.frac), I(fieldFraction(t, width)), modeOf(rounding), I(width),
                typeText(t), at()});
    }

    // ---- operators (5.1, 5.2)

    Val unary(const BFormula* u) {
        Val x = value(u->operand);
        Val out;
        const Type& t = u->type;
        if (u->op == TokenKind::NOT) {
            rep(t, u->span);
            out.e = op(Op::And, Ty::U64, {op(Op::Not, Ty::U64, {x.e}), U(mask(t.size()))});
            return out;
        }
        bool minus = u->op == TokenKind::MINUS;
        if (!minus) {
            return x;
        }
        if (t.isInt()) {
            out.e = rt("j73_neg", Ty::I64, {x.e, I(big(t)), at()});
        } else if (t.isFloat()) {
            out.e = op(Op::Neg, x.e->ty, {x.e});
        } else if (t.isFixed()) {
            out.frac = x.frac;
            Val zero;
            zero.e = I(0);
            zero.frac = x.frac;
            out.e = fixedArith(TokenKind::MINUS, zero, x, x.frac, modeOf(' '), I(t.scale()), I(checkedFraction(t)), I(0),
                    typeText(t));
        } else {
            unsupported(u->span, "a sign on " + t.str());
        }
        return out;
    }

    std::vector<std::unique_ptr<Product>> products_;

    const Product* newProduct(Product p) {
        products_.push_back(std::make_unique<Product>(std::move(p)));
        return products_.back().get();
    }

    /// The factors of a value that may need more than 63 bits, or null.
    static const Product* productOf(const Val& v) {
        return v.product != nullptr && v.product->of == v.e ? v.product : nullptr;
    }

    /// The fraction bits of the implemented precision of a type, which bounds a fixed result (5.1.3).
    int checkedFraction(const Type& t) {
        return std::max(m.implFixed(t.scale(), t.fraction()), t.precision()) - t.scale();
    }

    /// The check of a fixed result against the range of the implemented precision of its type (5.1.3).
    Expr* fixedCheck(Expr* units, int frac, const Type& t) {
        return rt("j73_fx_range", Ty::I64, {units, I(frac), I(t.scale()), I(checkedFraction(t)), I(0), typeText(t), at()});
    }

    /// A sum, difference or product computed exactly, brought to `target` fraction bits and checked.
    Expr* fixedArith(TokenKind k, const Val& l, const Val& r, int target, Expr* mode, Expr* scale, Expr* range, Expr* kind,
            Expr* type) {
        char o = k == TokenKind::PLUS ? '+' : k == TokenKind::MINUS ? '-' : '*';
        return rt("j73_fx_arith", Ty::I64,
                {I(o), l.e, I(l.frac), r.e, I(r.frac), I(target), mode, scale, range, kind, type, at()});
    }

    static Op relation(TokenKind k) {
        switch (k) {
            case TokenKind::EQ: return Op::Eq;
            case TokenKind::NE: return Op::Ne;
            case TokenKind::LT: return Op::Lt;
            case TokenKind::GT: return Op::Gt;
            case TokenKind::LE: return Op::Le;
            default: return Op::Ge;
        }
    }

    Val binary(const BFormula* b, bool operandOfConversion) {
        TokenKind k = b->op;
        const Type& lt = b->left->type;
        const Type& rtp = b->right->type;
        const Type& t = b->type;
        Val out;
        switch (k) {
            case TokenKind::AND:
            case TokenKind::OR:
            case TokenKind::XOR:
            case TokenKind::EQV: {
                rep(t, b->span);
                if ((k == TokenKind::AND || k == TokenKind::OR) && lt.isBit() && lt.size() == 1 && rtp.isBit()
                        && rtp.size() == 1) {
                    // the right operand is evaluated only if the left one does not decide (5.2)
                    Var* r = temp(Ty::U64);
                    Val l = value(b->left);
                    assign(r, l.e);
                    Stmt* s = newStmt(Stmt::K::If);
                    s->value = k == TokenKind::AND ? use(r) : op(Op::Eq, Ty::U64, {use(r), U(0)});
                    std::vector<Stmt*>* saved = out_;
                    out_ = &s->body;
                    Val rv = value(b->right);
                    assign(r, rv.e);
                    out_ = saved;
                    emit(s);
                    out.e = use(r);
                    return out;
                }
                Val l = value(b->left);
                Val r = value(b->right);
                Expr* e = op(k == TokenKind::AND ? Op::And : k == TokenKind::OR ? Op::Or : Op::Xor, Ty::U64, {l.e, r.e});
                out.e = k == TokenKind::EQV ? op(Op::And, Ty::U64, {op(Op::Not, Ty::U64, {e}), U(mask(t.size()))}) : e;
                return out;
            }
            case TokenKind::EQ:
            case TokenKind::NE:
            case TokenKind::LT:
            case TokenKind::GT:
            case TokenKind::LE:
            case TokenKind::GE: {
                Val l = value(b->left);
                Val r = value(b->right);
                Op o = relation(k);
                if (lt.isChar()) {
                    out.e = op(o, Ty::U64, {rt("j73_ccmp", Ty::I64, {l.e, l.len, r.e, r.len}), I(0)});
                } else if (lt.isFixed()) {
                    if (l.frac == r.frac) {
                        out.e = op(o, Ty::U64, {l.e, r.e});
                    } else {
                        out.e = op(o, Ty::U64, {rt("j73_fx_cmp", Ty::I64, {l.e, I(l.frac), r.e, I(r.frac)}), I(0)});
                    }
                } else if (lt.isFloat()) {
                    Expr* x = l.e->ty == Ty::F64 ? l.e : op(Op::ToF64, Ty::F64, {l.e});
                    Expr* y = r.e->ty == Ty::F64 ? r.e : op(Op::ToF64, Ty::F64, {r.e});
                    out.e = op(o, Ty::U64, {x, y});
                } else if (lt.isInt() || lt.isStatus() || lt.isBit() || lt.isPointer() || lt.k == Type::K::NullPointer) {
                    out.e = op(o, Ty::U64, {l.e, r.e});
                } else {
                    unsupported(b->span, "a comparison of " + lt.str());
                }
                return out;
            }
            default:
                break;
        }
        Val l = value(b->left);
        Val r = value(b->right);
        if (t.isInt()) {
            const char* fn = k == TokenKind::PLUS ? "j73_add" : k == TokenKind::MINUS ? "j73_sub"
                    : k == TokenKind::STAR ? "j73_mul" : k == TokenKind::SLASH ? "j73_div"
                    : k == TokenKind::MOD ? "j73_mod" : "j73_pow";
            out.e = rt(fn, Ty::I64, {l.e, r.e, I(big(t)), at()});
            return out;
        }
        if (t.isFloat()) {
            Ty ty = rep(t, b->span);
            char o = k == TokenKind::PLUS ? '+' : k == TokenKind::MINUS ? '-' : k == TokenKind::STAR ? '*'
                    : k == TokenKind::SLASH ? '/' : '^';
            Expr* x = op(Op::ToF64, Ty::F64, {l.e});
            if (o == '^' && rtp.isInt()) {
                out.e = rt("j73_f_powi", Ty::F64, {x, r.e, I(ops.floatDigits(t)), typeText(t), at()});
            } else {
                Expr* y = op(Op::ToF64, Ty::F64, {r.e});
                out.e = rt("j73_f_op", Ty::F64, {I(o), x, y, I(ops.floatDigits(t)), typeText(t), at()});
            }
            if (ty == Ty::F32) {
                out.e = op(Op::ToF32, Ty::F32, {out.e});
            }
            return out;
        }
        if (t.isFixed()) {
            if (k != TokenKind::SLASH) {
                l.frac = lt.isFixed() ? l.frac : 0;
                r.frac = rtp.isFixed() ? r.frac : 0;
                out.frac = k == TokenKind::STAR ? l.frac + r.frac : std::max(l.frac, r.frac);
                out.e = fixedArith(k, l, r, out.frac, modeOf(' '), I(t.scale()), I(checkedFraction(t)), I(0), typeText(t));
                if (k == TokenKind::STAR && lt.isFixed() && rtp.isFixed() && out.frac + t.scale() > 63) {
                    out.product = newProduct({out.e, l, r, t, std::nullopt});
                }
                return out;
            }
            // a fixed value divided by an integer: truncated toward zero at the fraction of the type
            out.frac = ops.fixedFraction(t);
            Expr* units = rt("j73_fx_div", Ty::I64, {l.e, I(l.frac), r.e, I(out.frac), at()});
            out.e = operandOfConversion ? units : fixedCheck(units, out.frac, t);
            return out;
        }
        unsupported(b->span, "this operator on " + t.str());
    }

    // ---- intrinsic functions (6.3)

    Val intrinsic(const BFormula* f) {
        const auto& args = f->arguments;
        Val out;
        switch (f->op) {
            case TokenKind::BIT: {
                rep(f->type, f->span);
                int64_t size = f->type.size();
                Val x = value(args[0]);
                Expr* first = once(value(args[1]).e);
                Expr* count = once(value(args[2]).e);
                if (isConst(first) && isConst(count) && count->i > 0 && first->i >= 0 && first->i + count->i <= size) {
                    out.e = op(Op::And, Ty::U64, {op(Op::Shr, Ty::U64, {x.e, I(size - first->i - count->i)}),
                            U(mask(static_cast<int>(count->i)))});
                } else {
                    out.e = rt("j73_bit", Ty::U64, {x.e, first, count, I(size), at()});
                }
                return out;
            }
            case TokenKind::BYTE: {
                int64_t size = f->type.size();
                Val x = value(args[0]);
                Expr* first = once(value(args[1]).e);
                Expr* count = once(value(args[2]).e);
                if (!(isConst(first) && isConst(count) && count->i > 0 && first->i >= 0 && first->i + count->i <= size)) {
                    eval(rt("j73_substring", Ty::Void, {first, count, I(size), I(0), I(0), at()}));
                }
                out.e = op(Op::Offset, Ty::Bytes, {x.e, first});
                out.len = rt("j73_sub_len", Ty::I64, {x.len, first, count});
                return out;
            }
            case TokenKind::SHIFTL:
            case TokenKind::SHIFTR: {
                rep(f->type, f->span);
                Val x = value(args[0]);
                Val n = value(args[1]);
                out.e = rt("j73_shift", Ty::U64, {x.e, n.e, I(f->type.size()), I(f->op == TokenKind::SHIFTL ? 1 : 0), at()});
                return out;
            }
            case TokenKind::ABS: {
                Val x = value(args[0]);
                if (f->type.isInt()) {
                    out.e = rt("j73_abs", Ty::I64, {x.e, I(big(f->type)), at()});
                } else if (f->type.isFloat()) {
                    Expr* v = once(x.e);
                    out.e = op(Op::Select, v->ty, {op(Op::Lt, Ty::U64, {v, F(0, v->ty)}), op(Op::Neg, v->ty, {v}), v});
                } else {
                    Expr* v = once(x.e);
                    const Type& t = f->type;
                    out.frac = x.frac;
                    // 0 - x or 0 + x, checked as the result of a formula (5.1.3, 6.3.6)
                    Expr* sign = op(Op::Select, Ty::I64, {op(Op::Lt, Ty::U64, {v, I(0)}), I('-'), I('+')});
                    out.e = rt("j73_fx_arith", Ty::I64, {sign, I(0), I(x.frac), v, I(x.frac), I(x.frac), modeOf(' '),
                            I(t.scale()), I(checkedFraction(t)), I(0), typeText(t), at()});
                }
                return out;
            }
            case TokenKind::SGN: {
                Val x = value(args[0]);
                Expr* v = once(x.e);
                Expr* zero = v->ty == Ty::I64 ? static_cast<Expr*>(I(0)) : F(0, v->ty);
                out.e = op(Op::Select, Ty::I64, {op(Op::Gt, Ty::U64, {v, zero}), I(1),
                        op(Op::Select, Ty::I64, {op(Op::Lt, Ty::U64, {v, zero}), I(-1), I(0)})});
                return out;
            }
            case TokenKind::NEXT: {
                if (!f->type.isStatus()) {
                    mod->storage = true;
                    Val x = value(args[0]);
                    Val n = value(args[1]);
                    out.e = rt("j73_next_pointer", Ty::I64, {x.e, n.e, at()});
                    return out;
                }
                Val x = value(args[0]);
                Val n = value(args[1]);
                Expr* names = newExpr(Expr::K::Names, Ty::Names);
                names->names = f->type.list->constants;
                out.e = rt("j73_next_status", Ty::I64,
                        {x.e, n.e, I(static_cast<int64_t>(f->type.list->constants.size())), names, at()});
                return out;
            }
            case TokenKind::LBOUND:
            case TokenKind::UBOUND:
            case TokenKind::NENT: {
                // a formal table with * dimensions: the numbers of entries of the actual table
                if (!args.empty() && args[0]->is(BFormula::K::TableRef)) {
                    TableSymbol* t = args[0]->table();
                    std::vector<Expr*> c = counts(t->shape, t);
                    if (f->op == TokenKind::NENT) {
                        out.e = entryCount(t->shape, t);
                    } else if (f->op == TokenKind::LBOUND) {
                        out.e = I(0);
                    } else {
                        out.e = op(Op::Sub, Ty::I64, {c[static_cast<size_t>(args[1]->value.i.toLong())], I(1)});
                    }
                    return out;
                }
                unsupported(f->span, "this bounds function");
            }
            case TokenKind::LOC: {
                if (args[0]->is(BFormula::K::NameArg)) {
                    // the address of a word that stands for the statement or subroutine
                    out.e = I(codeWord(args[0]->symbol, f->span) * m.locsInWord);
                    return out;
                }
                out.e = locOf(place(args[0]), f->span);
                return out;
            }
            default:
                unsupported(f->span, std::string("the function ") + kindName(f->op) + " at run time");
        }
    }
    /// The address of the word in which a variable begins (LOC, 6.3.1).
    Expr* locOf(const Place& p, const Span& span) {
        switch (p.k) {
            case Place::K::Field:
            case Place::K::Area:
                return rt("j73_loc", Ty::I64, {p.base, p.bit});
            case Place::K::BitSub:
            case Place::K::ByteSub:
                if (p.inner->k == Place::K::Field) {
                    return rt("j73_loc", Ty::I64, {p.inner->base,
                            add(p.inner->bit, p.k == Place::K::ByteSub ? mul(p.bit, I(m.bitsInByte)) : p.bit)});
                }
                break;
            case Place::K::Rep:
                return locOf(*p.inner, span);
            default:
                break;
        }
        unsupported(span, "LOC of this variable");
    }

    // ================================================================ subroutines (3)

    static std::optional<std::string> bindingOf(SubroutineSymbol* s, Symbol* formal) {
        for (auto* p : s->inputs) {
            if (p->symbol == formal) {
                return p->binding;
            }
        }
        for (auto* p : s->outputs) {
            if (p->symbol == formal) {
                return p->binding;
            }
        }
        return std::nullopt;
    }

    /// Whether a formal data parameter has storage of its own rather than denoting the actual
    /// parameter (3.3): items unless BYREF is given, tables and blocks only with BYVAL or BYRES.
    static bool valueBound(SubroutineSymbol* s, Symbol* formal) {
        std::optional<std::string> b = bindingOf(s, formal);
        if (formal->is<ItemSymbol>()) {
            return !(b && *b == "BYREF");
        }
        return b && (*b == "BYVAL" || *b == "BYRES");
    }

    void declareNested(const BRoutine* r) {
        for (const BRoutine* n : r->nested) {
            declare(n);
        }
    }

    void defineNested(const BRoutine* r) {
        for (const BRoutine* n : r->nested) {
            define(n);
        }
    }

    /// Makes the function of a subroutine and its parameters.
    void declare(const BRoutine* r) {
        SubroutineSymbol* s = r->subroutine;
        const Span& span = s->declaration->span;
        ir::Function* f = new ir::Function();
        f->name = unique(cName("p_", s->name));
        f->comment = std::string(s->function ? "function " : "procedure ") + s->name;
        functions[s] = f;
        order.push_back(s);
        mod->functions.push_back(f);
        heading(s, f, span);
        if (auto c = captures.find(s); c != captures.end()) {
            for (Symbol* d : c->second) {
                f->params.push_back(captureParameter(f, d, span));
                if (auto* table = d->as<TableSymbol>(); table != nullptr && table->shape->starDimensions()) {
                    for (Var* n : capturedCounts[f][table]) {
                        f->params.push_back(n);
                    }
                }
            }
        }
        for (auto* p : s->inputs) {
            parameter(s, f, p, false, span);
        }
        for (auto* p : s->outputs) {
            parameter(s, f, p, true, span);
        }
        declareNested(r);
    }

    /// Adds a formal parameter of the subroutine `s` to the parameters of the function `f`.
    void parameter(SubroutineSymbol* s, ir::Function* f, SubroutineSymbol::Param* p, bool output, const Span& span) {
        Symbol* formal = p->symbol;
        if (auto* item = symAs<ItemSymbol>(formal)) {
            if (!valueBound(s, formal)) {
                // bound by reference (3.3): the address of the words of the actual parameter
                Var* v = new Var();
                v->name = cName("r_", item->name);
                v->ty = Ty::Words;
                v->count = 1;
                v->comment = item->name + " " + item->type.str() + ", by reference";
                f->params.push_back(v);
                vars[formal] = v;
                return;
            }
            // an item LOC is applied to lives in the frame of the invocation: it gets the value
            // of the parameter on entry, and an output parameter gives its value back on exit
            bool own = stored.count(item) > 0;
            bool result = p->binding && *p->binding == "BYRES";
            Ty ty = rep(item->type, span);
            Var* v = new Var();
            v->name = cName(ty == Ty::Bytes ? "c_" : "v_", item->name);
            v->ty = ty;
            v->comment = item->name + " " + item->type.str();
            if (ty == Ty::Bytes) {
                v->count = item->type.size();
                if (!output) {
                    // a copy of the actual parameter, made on entry
                    Var* in = new Var();
                    in->name = cName("in_", item->name);
                    in->ty = Ty::Bytes;
                    in->count = 1;
                    Var* len = new Var();
                    len->name = cName("len_", item->name);
                    len->ty = Ty::I64;
                    f->params.push_back(in);
                    f->params.push_back(len);
                    if (own) {
                        arrivals.push_back({f, item, in, len, false, false});
                        return;
                    }
                    copies.push_back({f, v, in, len});
                    f->locals.push_back(v);
                    vars[formal] = v;
                    return;
                }
            } else if (output) {
                v->pointer = true;
            }
            f->params.push_back(v);
            if (own) {
                arrivals.push_back({f, item, v, nullptr, output, result});
                return;
            }
            vars[formal] = v;
        } else if (auto* table = symAs<TableSymbol>(formal)) {
            // a table bound by value or result has the same form: the caller passes a copy
            Var* v = new Var();
            v->name = cName("w_", table->name);
            v->ty = Ty::Words;
            v->count = 1;
            v->comment = "TABLE " + table->shape->describe();
            f->params.push_back(v);
            vars[formal] = v;
            if (table->shape->starDimensions()) {
                std::vector<Var*> counts;
                for (size_t i = 0; i < table->shape->dims.size(); i++) {
                    Var* c = new Var();
                    c->name = cName("n" + std::to_string(i) + "_", table->name);
                    c->ty = Ty::I64;
                    f->params.push_back(c);
                    counts.push_back(c);
                }
                starCounts[table] = counts;
            }
        } else if (auto* block = symAs<BlockSymbol>(formal)) {
            if (valueBound(s, formal)) {
                unsupported(span, "a block parameter bound by value or result");
            }
            Var* v = new Var();
            v->name = cName("b_", block->name);
            v->ty = Ty::Words;
            v->count = 1;
            v->comment = "BLOCK " + block->name;
            f->params.push_back(v);
            vars[formal] = v;
        } else if (auto* name = symAs<LabelSymbol>(formal)) {
            // a statement name (3.3): the invocation and the statement, as a number
            Var* v = new Var();
            v->name = cName("l_", name->name);
            v->ty = Ty::I64;
            v->comment = "the statement name " + name->name;
            f->params.push_back(v);
            vars[formal] = v;
        } else if (auto* routine = symAs<SubroutineSymbol>(formal)) {
            // a subroutine (3.3): the address of words that hold the address of a function and what
            // that function needs of the invocations that enclose the subroutine
            Var* v = new Var();
            v->name = cName("k_", routine->name);
            v->ty = Ty::Words;
            v->count = 1;
            v->comment = std::string(routine->function ? "the function " : "the procedure ") + routine->name;
            f->params.push_back(v);
            vars[formal] = v;
            formalSubroutine(routine, span);
        } else {
            unsupported(span, "this kind of formal parameter");
        }
    }

    /// The parameters and the result of a formal subroutine, as the function that is called through
    /// the parameter takes them: the words of the parameter first, then those of every subroutine.
    void formalSubroutine(SubroutineSymbol* s, const Span& span) {
        if (protos.count(s) > 0) {
            return;
        }
        ir::Function* f = new ir::Function();
        f->name = cName("formal_", s->name);
        protos[s] = f;
        Var* env = new Var();
        env->name = "env";
        env->ty = Ty::Words;
        env->count = 1;
        f->params.push_back(env);
        heading(s, f, span);
        for (auto* p : s->inputs) {
            parameter(s, f, p, false, span);
        }
        for (auto* p : s->outputs) {
            parameter(s, f, p, true, span);
        }
    }

    /// The parameters every function of a subroutine begins with, and its result.
    void heading(SubroutineSymbol* s, ir::Function* f, const Span& span) {
        // where the subroutine is called from, for the errors of the invocation itself
        Var* caller = new Var();
        caller->name = "caller";
        caller->ty = Ty::I64;
        f->params.push_back(caller);
        callers[f] = caller;
        if (s->function) {
            f->result = rep(s->result, span);
            if (f->result == Ty::Bytes) {
                // the caller provides the place of a character result
                Var* p = new Var();
                p->name = "result";
                p->ty = Ty::Bytes;
                p->count = s->result.size();
                f->params.push_back(p);
                f->result = Ty::Void;
            }
        }
    }

    void define(const BRoutine* r) {
        body(functions[r->subroutine], r->subroutine, r);
        defineNested(r);
    }

    /// The statements of a program-body or subroutine-body.
    void body(ir::Function* f, SubroutineSymbol* s, const BRoutine* r) {
        fn = f;
        sub = s;
        out_ = &f->body;
        nextLabel = 1;
        nextTemp = 0;
        labelIds.clear();
        letters.clear();
        loopExits.clear();
        resultVar = nullptr;
        resultFlag = nullptr;
        frame = nullptr;
        frameWords = 0;
        leaveLabel = 0;
        dispatchLabel = 0;
        activation = nullptr;
        passed.clear();
        abortLabel = nullptr;
        // filled at the end, when it is known whether the invocation needs a frame
        Stmt* entry = newStmt(Stmt::K::Block);
        exitLabel = nextLabel++;
        Var* depth = nullptr;
        if (s != nullptr) {
            site(s->declaration->span);
            if (!s->recursive()) {
                depth = new Var();
                depth->name = unique(cName("active_", s->name));
                depth->ty = Ty::I64;
                depth->isStatic = true;
                mod->statics.push_back(depth);
                Stmt* check = newStmt(Stmt::K::If);
                check->value = op(Op::Ne, Ty::U64, {use(depth), I(0)});
                std::vector<Stmt*>* saved = out_;
                out_ = &check->body;
                eval(rt("j73_fail_recursive", Ty::Void, {text(s->name), I(s->function ? 1 : 0), use(callers[f])}));
                out_ = saved;
                emit(check);
                assign(depth, I(1));
            }
            emit(entry);
            for (const Arrival& x : arrivals) {
                if (x.function != f) {
                    continue;
                }
                Var* slot = frameWordsFor(wordsOf(x.item), x.item->name + " " + x.item->type.str());
                vars[x.item] = slot;
                if (x.result) {
                    continue;
                }
                Place to = fieldPlace(use(slot), I(0), types.storageBits(x.item->type), x.item->type, x.item->rounding);
                Val v;
                if (x.len != nullptr) {
                    v.e = use(x.param);
                    v.len = use(x.len);
                } else {
                    v = read(tempPlace(x.param, x.item->type, x.item->rounding), s->declaration->span);
                }
                store(to, v, s->declaration->span);
            }
            for (const Copy& c : copies) {
                if (c.function == f) {
                    eval(rt("j73_cmove", Ty::Void, {use(c.local), I(c.local->count), use(c.in), use(c.len)}));
                }
            }
            if (s->function) {
                Ty ty = rep(s->result, s->declaration->span);
                if (ty == Ty::Bytes) {
                    resultVar = f->params[1];
                } else {
                    resultVar = new Var();
                    resultVar->name = "result";
                    resultVar->ty = ty;
                    f->locals.push_back(resultVar);
                }
                resultFlag = new Var();
                resultFlag->name = "assigned";
                resultFlag->ty = Ty::I64;
                f->locals.push_back(resultFlag);
            }
        }
        if (s == nullptr) {
            emit(entry);
        }
        for (const BStmt* st : r->statements) {
            statement(st);
        }
        for (LabelSymbol* l : r->labels) {
            label(labelId(l));
        }
        label(exitLabel);
        for (const Arrival& x : arrivals) {
            if (x.function == f && x.output) {
                Place from = fieldPlace(use(vars[x.item]), I(0), types.storageBits(x.item->type), x.item->type,
                        x.item->rounding);
                store(tempPlace(x.param, x.item->type, x.item->rounding), read(from, s->declaration->span),
                        s->declaration->span);
            }
        }
        bool left = leaveLabel != 0;
        if (left) {
            // an invocation that is left other than by a return ends here: its output parameters
            // are not set (4.9, 4.10)
            if (dispatchLabel != 0) {
                jump(leaveLabel);
                label(dispatchLabel);
                if (activation != nullptr) {
                    // a GOTO to a statement name this invocation passed ends the leaving here
                    Stmt* mine = newStmt(Stmt::K::If);
                    mine->value = op(Op::Eq, Ty::U64, {op(Op::Shr, Ty::U64, {op(Op::ToU64, Ty::U64, {leaving()}),
                            U(labelBits)}), op(Op::ToU64, Ty::U64, {use(activation)})});
                    std::vector<Stmt*>* saved = out_;
                    out_ = &mine->body;
                    Var* which = temp(Ty::I64);
                    assign(which, op(Op::ToI64, Ty::I64, {op(Op::And, Ty::U64, {op(Op::ToU64, Ty::U64, {leaving()}),
                            U((uint64_t(1) << labelBits) - 1)})}));
                    assign(leavingVar, I(0));
                    for (LabelSymbol* l : passed) {
                        Stmt* hit = newStmt(Stmt::K::If);
                        hit->value = op(Op::Eq, Ty::U64, {use(which), I(labelId(l))});
                        Stmt* g = newStmt(Stmt::K::Goto);
                        g->label = labelId(l);
                        hit->body.push_back(g);
                        emit(hit);
                    }
                    out_ = saved;
                    emit(mine);
                }
            }
            label(leaveLabel);
        }
        if (activation != nullptr) {
            Stmt* number = newStmt(Stmt::K::Assign);
            number->var = activation;
            number->value = rt("j73_activation", Ty::I64, {});
            entry->body.push_back(number);
        }
        if (frame != nullptr) {
            // the words of the invocation: taken on entry, given back as zeros on exit
            Stmt* push = newStmt(Stmt::K::Assign);
            push->var = frame;
            push->value = rt("j73_push", Ty::Words, {I(frameWords), s != nullptr ? use(callers[f]) : static_cast<Expr*>(I(-1))});
            entry->body.push_back(push);
            eval(rt("j73_pop", Ty::Void, {use(frame), I(frameWords)}));
        }
        if (depth != nullptr) {
            assign(depth, I(0));
        }
        if (s == nullptr && left) {
            // no call with an abort phrase was active (4.10)
            Stmt* check = newStmt(Stmt::K::If);
            check->value = op(Op::Ne, Ty::U64, {leaving(), I(0)});
            check->body.push_back(newStmt(Stmt::K::Eval));
            check->body.back()->value = rt("j73_fail_abort", Ty::Void, {});
            emit(check);
        }
        if (s != nullptr && s->function) {
            Stmt* check = newStmt(Stmt::K::If);
            check->value = op(Op::Eq, Ty::U64, {use(resultFlag), I(0)});
            if (left) {
                check->value = op(Op::AndThen, Ty::U64, {check->value, op(Op::Eq, Ty::U64, {leaving(), I(0)})});
            }
            std::vector<Stmt*>* saved = out_;
            out_ = &check->body;
            eval(rt("j73_fail_no_result", Ty::Void, {text(s->name), use(callers[f])}));
            out_ = saved;
            emit(check);
            if (f->result != Ty::Void) {
                Stmt* ret = newStmt(Stmt::K::Return);
                ret->value = use(resultVar);
                emit(ret);
            }
        }
    }

    struct Copy {
        ir::Function* function;
        Var* local;
        Var* in;
        Var* len;
    };
    std::vector<Copy> copies;
    /// A formal item with value, value-result or result binding that lives in the frame.
    struct Arrival {
        ir::Function* function;
        ItemSymbol* item;
        Var* param;   // the value, the address of the output parameter, or the characters
        Var* len;     // input characters: their number
        bool output;
        bool result;  // bound by result: no value on entry
    };
    std::vector<Arrival> arrivals;
    std::map<ir::Function*, Var*> callers;

    // ---- leaving an invocation other than by a return (3.3, 4.7, 4.10)
    //
    // An ABORT statement and a GOTO to a formal statement name end invocations. The function sets
    // j73_leaving and goes to its end; each function that called it looks at j73_leaving after the
    // call and goes to its own end in turn, until the invocation that the transfer leads to is
    // reached: the one whose call has an abort phrase, or the one that passed the statement name.

    static constexpr int labelBits = 20;  // of the number of a statement name: the statement

    Expr* leaving() {
        if (leavingVar == nullptr) {
            leavingVar = new Var();
            leavingVar->name = "j73_leaving";
            leavingVar->ty = Ty::I64;
            leavingVar->isStatic = true;
        }
        return use(leavingVar);
    }

    int leave() {
        if (leaveLabel == 0) {
            leaveLabel = nextLabel++;
        }
        return leaveLabel;
    }

    /// A formal statement name or formal subroutine as the current function has it.
    Var* formalVar(Symbol* formal, const Span& span) {
        if (formal->scope != nullptr && formal->scope->subroutine() != sub) {
            return uplevel(formal, span);
        }
        auto it = vars.find(formal);
        if (it == vars.end()) {
            unsupported(span, "the formal parameter " + formal->name + " used outside its subroutine");
        }
        return it->second;
    }

    /// The number that stands for a statement name as an actual parameter.
    Expr* labelValue(LabelSymbol* l, const Span& span) {
        if (l->role != Role::NONE) {
            return use(formalVar(l, span));
        }
        if (l->scope != nullptr && l->scope->subroutine() != sub) {
            unsupported(span, "a statement name of an enclosing subroutine as an actual parameter");
        }
        if (activation == nullptr) {
            activation = new Var();
            activation->name = "invocation";
            activation->ty = Ty::I64;
            fn->locals.push_back(activation);
        }
        int id = labelId(l);
        if (id >= (1 << labelBits)) {
            unsupported(span, "a subroutine with more than a million statement names and loops");
        }
        if (std::find(passed.begin(), passed.end(), l) == passed.end()) {
            passed.push_back(l);
        }
        return op(Op::Add, Ty::I64, {op(Op::Mul, Ty::I64, {use(activation), I(int64_t(1) << labelBits)}), I(id)});
    }

    /// A GOTO to a statement name.
    void gotoLabel(LabelSymbol* l, const Span& span) {
        if (l->role == Role::NONE) {
            jump(labelId(l));
            return;
        }
        if (probing && sub != nullptr) {
            leavers.insert(sub);
        }
        Expr* target = use(formalVar(l, span));
        leaving();
        assign(leavingVar, target);
        jump(leave());
    }

    /// After a call that an invocation can leave: goes on leaving, or ends it here.
    void afterCall(const Span& span) {
        Stmt* s = newStmt(Stmt::K::If);
        s->value = op(Op::Ne, Ty::U64, {leaving(), I(0)});
        std::vector<Stmt*>* saved = out_;
        out_ = &s->body;
        if (abortLabel != nullptr) {
            Stmt* aborted = newStmt(Stmt::K::If);
            aborted->value = op(Op::Eq, Ty::U64, {leaving(), I(-1)});
            out_ = &aborted->body;
            assign(leavingVar, I(0));
            gotoLabel(abortLabel, span);
            out_ = &s->body;
            emit(aborted);
        }
        if (dispatchLabel == 0) {
            dispatchLabel = nextLabel++;
        }
        leave();
        jump(dispatchLabel);
        out_ = saved;
        emit(s);
    }

    // ---- subroutines as parameters (3.3)

    /// What a subroutine receives of the invocations that enclose it, as the current function has it.
    std::vector<Expr*> captureArgs(SubroutineSymbol* s, const Span& span) {
        std::vector<Expr*> args;
        auto c = captures.find(s);
        if (c == captures.end()) {
            return args;
        }
        for (Symbol* x : c->second) {
            auto* d = dynamic_cast<DataSymbol*>(x);
            if (d == nullptr) {
                args.push_back(use(formalVar(x, span)));
                continue;
            }
            Var* v = storage(d, span);
            args.push_back(v->count > 0 || v->ty == Ty::Words ? use(v) : addr(v));
            if (auto* t = d->as<TableSymbol>(); t != nullptr && t->shape->starDimensions()) {
                for (Expr* n : counts(t->shape, t)) {
                    args.push_back(n);
                }
            }
        }
        return args;
    }

    static bool samePassing(const Var* a, const Var* b) {
        return a->ty == b->ty && (a->count > 0) == (b->count > 0) && a->pointer == b->pointer;
    }

    /// The function that is called through a parameter for a subroutine of the program: it takes
    /// what the subroutine needs of the enclosing invocations from the words of the parameter.
    ir::Function* thunk(SubroutineSymbol* s) {
        auto it = thunks.find(s);
        if (it != thunks.end()) {
            return it->second;
        }
        ir::Function* target = functions[s];
        ir::Function* f = new ir::Function();
        f->name = unique("k_" + target->name);
        f->comment = s->name + " as an actual parameter";
        f->result = target->result;
        thunks[s] = f;
        mod->functions.push_back(f);
        Var* env = new Var();
        env->name = "env";
        env->ty = Ty::Words;
        env->count = 1;
        f->params.push_back(env);
        size_t fixed = 1 + (s->function && s->result.isChar() ? 1 : 0);
        size_t captured_ = 0;
        if (auto c = captures.find(s); c != captures.end()) {
            for (Symbol* x : c->second) {
                captured_++;
                if (auto* table = x->as<TableSymbol>(); table != nullptr && table->shape->starDimensions()) {
                    captured_ += table->shape->dims.size();
                }
            }
        }
        Expr* c = newExpr(Expr::K::Call, target->result);
        c->text = target->name;
        for (size_t i = 0; i < target->params.size(); i++) {
            const Var* param = target->params[i];
            if (i >= fixed && i < fixed + captured_) {
                Expr* word = rt("j73_get", Ty::U64, {use(env), I(int64_t(i - fixed + 1) * 64), I(64)});
                Expr* e = newExpr(Expr::K::As, param->count > 0 ? param->ty : param->ty);
                e->var = const_cast<Var*>(param);
                e->args.push_back(word);
                c->args.push_back(e);
                continue;
            }
            Var* own = new Var(*param);
            f->params.push_back(own);
            c->args.push_back(own->pointer ? addr(own) : use(own));
        }
        Stmt* st = newStmt(target->result != Ty::Void ? Stmt::K::Return : Stmt::K::Eval);
        st->value = c;
        f->body.push_back(st);
        return f;
    }

    /// A subroutine as an actual parameter: the address of the words that the formal subroutine is
    /// called through.
    Expr* closure(SubroutineSymbol* s, SubroutineSymbol* formal, const Span& span) {
        s = canon(s);
        if (s->role != Role::NONE) {
            // a formal subroutine: what the current subroutine received
            return use(formalVar(s, span));
        }
        if (functions.find(s) == functions.end()) {
            unsupported(span, "the library routine " + s->name + " as an actual parameter");
        }
        if (probing && sub != nullptr) {
            std::vector<SubroutineSymbol*>& mine = calls[sub];
            if (std::find(mine.begin(), mine.end(), s) == mine.end()) {
                mine.push_back(s);
            }
        }
        ir::Function* f = thunk(s);
        if (auto proto = protos.find(formal); proto != protos.end()) {
            const std::vector<Var*>& want = proto->second->params;
            bool same = want.size() == f->params.size() && proto->second->result == f->result;
            for (size_t i = 0; same && i < want.size(); i++) {
                same = samePassing(want[i], f->params[i]);
            }
            if (!same) {
                unsupported(span, "a subroutine whose parameters are passed in another way than those of the formal subroutine");
            }
        }
        std::vector<Expr*> parts = captureArgs(s, span);
        Var* words = temp(Ty::Words, static_cast<int64_t>(parts.size()) + 1);
        Expr* address = newExpr(Expr::K::Func, Ty::U64);
        address->text = f->name;
        eval(rt("j73_put", Ty::Void, {use(words), I(0), I(64), address}));
        for (size_t i = 0; i < parts.size(); i++) {
            eval(rt("j73_put", Ty::Void, {use(words), I(int64_t(i + 1) * 64), I(64), op(Op::ToU64, Ty::U64, {parts[i]})}));
        }
        return use(words);
    }

    // ---- calls (4.5, 6.3)

    Val call(SubroutineSymbol* s, const std::vector<const BFormula*>& ins, const std::vector<const BFormula*>& outs,
            const Span& span, const Type* resultType) {
        s = canon(s);
        bool formalCall = s->role != Role::NONE;
        ir::Function* f = nullptr;
        std::vector<Expr*> args;
        if (formalCall) {
            // through the words of the parameter: the address of the function, which gets the words
            auto proto = protos.find(s);
            if (proto == protos.end()) {
                unsupported(span, "a call of the formal subroutine " + s->name + " here");
            }
            f = proto->second;
            if (probing && sub != nullptr) {
                leavers.insert(sub);
            }
            Expr* words = use(formalVar(s, span));
            args.push_back(rt("j73_get", Ty::U64, {words, I(0), I(64)}));
            args.push_back(use(formalVar(s, span)));
        } else {
            if (s->machineSpecific) {
                return mathCall(s, ins, span, *resultType);
            }
            auto it = functions.find(s);
            if (it == functions.end()) {
                if (s->definition != nullptr) {
                    unsupported(span, "a call of " + s->name + " here");
                }
                return libraryCall(s, ins, outs, span);
            }
            f = it->second;
        }
        args.push_back(at());
        Val result;
        if (s->function && s->result.isChar()) {
            Var* t = temp(Ty::Bytes, s->result.size());
            args.push_back(use(t));
            result.e = use(t);
            result.len = I(s->result.size());
        }
        if (probing && !formalCall) {
            std::vector<SubroutineSymbol*>& mine = calls[sub];
            if (sub != nullptr && std::find(mine.begin(), mine.end(), s) == mine.end()) {
                mine.push_back(s);
            }
        }
        if (!formalCall) {
            for (Expr* e : captureArgs(s, span)) {
                args.push_back(e);
            }
        }
        struct Back {
            Place place;
            Var* tempVar;
            Type formal;
            char rounding;
            bool table = false;
            Expr* bits = nullptr;
            bool words = false;  // the temporary of a reference binding
        };
        std::vector<Back> backs;
        // the counts of the dimensions of an actual table, for a formal table with * dimensions
        auto actualCounts = [&](const BFormula* actual) {
            if (actual->is(BFormula::K::TableRef) && !actual->subscript.present) {
                TableSymbol* t = actual->table();
                for (Expr* c : counts(t->shape, t)) {
                    args.push_back(once(c));
                }
            } else if (actual->is(BFormula::K::Deref) && !actual->subscript.present && actual->type.isTable()) {
                for (Expr* c : counts(actual->type.table, nullptr)) {
                    args.push_back(c);
                }
            } else {
                unsupported(actual->span, "this table as an actual parameter");
            }
        };
        auto table = [&](const BFormula* actual, TableSymbol* formal, bool output) {
            if (!valueBound(s, formal)) {
                // reference binding (3.3): the address of the first word
                Place p = tablePlace(actual);
                if (p.step != nullptr) {
                    unsupported(actual->span, "an entry of a parallel table with more than one word per entry as an actual"
                            " parameter bound by reference");
                }
                if (!aligned(p.bit)) {
                    unsupported(actual->span, "an entry of a tight table as an actual parameter");
                }
                args.push_back(wordAddress(p.base, p.bit));
                if (formal->shape->starDimensions()) {
                    actualCounts(actual);
                }
                return;
            }
            // value, value-result or result binding (3.3): the formal table is an object of its own.
            // The caller makes it, hands it over, and takes an output parameter back from it.
            Place p = tablePlace(actual);
            std::optional<std::string> binding = bindingOf(s, formal);
            bool result = output && binding && *binding == "BYRES";
            if (!formal->shape->starDimensions()) {
                Expr* own = tableBits(formal->shape, formal);
                if (!isConst(p.count) || p.count->i != own->i) {
                    unsupported(actual->span, "an actual table that differs in size from the formal table");
                }
            }
            Var* copy = areaCopy(p, actual->span, !result, stored.count(formal) > 0);
            args.push_back(use(copy));
            if (formal->shape->starDimensions()) {
                actualCounts(actual);
            }
            if (output) {
                Back b{p, copy, Type(), ' '};
                b.table = true;
                b.bits = p.count;
                backs.push_back(b);
            }
        };
        // reference binding of an item (3.3): the formal parameter denotes the actual parameter if
        // that is a variable of its type that fills whole words; otherwise a temporary
        auto reference = [&](const BFormula* actual, ItemSymbol* formal, bool output) {
            int64_t width = types.storageBits(formal->type);
            int64_t words = std::max<int64_t>(1, (width + m.bitsInWord - 1) / m.bitsInWord);
            if (isVariable(actual) && types.equivalent(actual->type, formal->type)) {
                Place p = place(actual);
                if (p.k == Place::K::Field && p.width == width) {
                    if (aligned(p.bit)) {
                        args.push_back(wordAddress(p.base, p.bit));
                        return;
                    }
                    if (!isConst(p.bit)) {
                        unsupported(actual->span, "an entry or item of a tight table as an actual parameter bound by reference");
                    }
                }
            }
            Var* t = resident.count(formal) > 0 ? frameWordsFor(words, "a temporary") : temp(Ty::Words, words);
            Place tp = fieldPlace(use(t), I(0), width, formal->type, formal->rounding);
            if (output) {
                Place p = place(actual);
                store(tp, convert(readActual(p, formal->type, actual->span), actual->type, formal->type, ' ', true, actual->span), actual->span);
                Back b{p, t, formal->type, formal->rounding};
                b.words = true;
                backs.push_back(b);
            } else {
                store(tp, convert(value(actual), actual->type, formal->type, ' ', true, actual->span), actual->span);
            }
            args.push_back(use(t));
        };
        auto block = [&](const BFormula* actual) {
            Place p = tablePlace(actual);
            args.push_back(wordAddress(p.base, p.bit));
        };
        for (size_t i = 0; i < ins.size(); i++) {
            Symbol* formal = s->inputs[i]->symbol;
            if (auto* item = symAs<ItemSymbol>(formal)) {
                if (!valueBound(s, formal)) {
                    reference(ins[i], item, false);
                    continue;
                }
                Val v = value(ins[i]);
                if (item->type.isChar()) {
                    args.push_back(once(v.e));
                    args.push_back(once(v.len));
                } else if (item->type.isFixed()) {
                    args.push_back(once(toField(v, item->type, types.storageBits(item->type), item->rounding)));
                } else {
                    args.push_back(once(v.e));
                }
            } else if (auto* t = symAs<TableSymbol>(formal)) {
                table(ins[i], t, false);
            } else if (formal != nullptr && formal->is<BlockSymbol>()) {
                block(ins[i]);
            } else if (symAs<LabelSymbol>(formal) != nullptr && ins[i]->is(BFormula::K::NameArg)
                    && symAs<LabelSymbol>(ins[i]->symbol) != nullptr) {
                args.push_back(once(labelValue(symAs<LabelSymbol>(ins[i]->symbol), ins[i]->span)));
            } else if (symAs<SubroutineSymbol>(formal) != nullptr && ins[i]->is(BFormula::K::NameArg)
                    && symAs<SubroutineSymbol>(ins[i]->symbol) != nullptr) {
                args.push_back(closure(symAs<SubroutineSymbol>(ins[i]->symbol), symAs<SubroutineSymbol>(formal),
                        ins[i]->span));
            } else {
                unsupported(ins[i]->span, "this kind of parameter");
            }
        }
        for (size_t i = 0; i < outs.size(); i++) {
            Symbol* formal = s->outputs[i]->symbol;
            if (auto* item = symAs<ItemSymbol>(formal)) {
                if (!valueBound(s, formal)) {
                    reference(outs[i], item, true);
                    continue;
                }
                Place p = place(outs[i]);
                bool result = s->outputs[i]->binding && *s->outputs[i]->binding == "BYRES";
                // the formal parameter is a variable of its own: the value goes in on entry, unless
                // the binding is by result, and comes back on a normal exit (3.3)
                Ty ty = rep(item->type, outs[i]->span);
                Var* t = temp(ty, ty == Ty::Bytes ? item->type.size() : 0);
                if (!result) {
                    Val v = convert(readActual(p, item->type, outs[i]->span), outs[i]->type, item->type, ' ', true, outs[i]->span);
                    Place tp = tempPlace(t, item->type, item->rounding);
                    store(tp, v, outs[i]->span);
                }
                args.push_back(ty == Ty::Bytes ? use(t) : addr(t));
                backs.push_back(Back{p, t, item->type, item->rounding});
            } else if (auto* t = symAs<TableSymbol>(formal)) {
                table(outs[i], t, true);
            } else if (formal != nullptr && formal->is<BlockSymbol>()) {
                block(outs[i]);
            } else {
                unsupported(outs[i]->span, "this kind of parameter");
            }
        }
        Expr* c = newExpr(Expr::K::Call, f->result);
        c->text = f->name;
        c->args = args;
        if (formalCall) {
            c->proto = f;
        }
        if (f->result != Ty::Void) {
            Var* t = temp(f->result);
            assign(t, c);
            result.e = use(t);
            if (s->result.isFixed()) {
                result.frac = fieldFraction(s->result, types.storageBits(s->result));
            }
        } else {
            eval(c);
        }
        if (formalCall || probing || mayLeave.count(s) > 0) {
            // the invocation may have been left: the output parameters are not set then
            afterCall(span);
        }
        for (const Back& b : backs) {
            if (b.table) {
                copyArea(b.place, areaPlace(use(b.tempVar), I(0), b.bits, b.place.type));
                continue;
            }
            Place tp = b.words ? fieldPlace(use(b.tempVar), I(0), types.storageBits(b.formal), b.formal, b.rounding)
                               : tempPlace(b.tempVar, b.formal, b.rounding);
            Val v = convert(read(tp, span), b.formal, b.place.type, ' ', true, span);
            store(b.place, v, span);
        }
        return result;
    }

    Place tempPlace(Var* t, const Type& type, char rounding) {
        Place p;
        p.type = type;
        p.rounding = rounding;
        p.var = t;
        if (t->ty == Ty::Bytes) {
            p.k = Place::K::Chars;
            p.base = use(t);
            p.width = type.size();
        }
        return p;
    }

    Val mathCall(SubroutineSymbol* s, const std::vector<const BFormula*>& ins, const Span& span, const Type& result) {
        std::vector<Expr*> args;
        for (const BFormula* b : ins) {
            args.push_back(op(Op::ToF64, Ty::F64, {value(b).e}));
        }
        Val out;
        if (s->name == "FLOOR" || s->name == "CEILING") {
            out.e = rt("j73_floor", Ty::I64, {args[0], I(s->name == "CEILING" ? 1 : 0), at()});
            return out;
        }
        const Type& t = ins.front()->type;
        args.insert(args.begin(), text(s->name));
        args.push_back(I(ops.floatDigits(t)));
        args.push_back(typeText(t));
        args.push_back(at());
        Expr* d = rt(s->name == "ARCTAN2" ? "j73_math2" : "j73_math", Ty::F64, args);
        out.e = rep(result, span) == Ty::F32 ? op(Op::ToF32, Ty::F32, {d}) : d;
        return out;
    }

    /// A call of a routine of the libraries J73IO and J73BUS.
    Val libraryCall(SubroutineSymbol* s, const std::vector<const BFormula*>& ins,
            const std::vector<const BFormula*>& outs, const Span& span) {
        const std::string& n = s->name;
        std::vector<Val> v;
        for (const BFormula* b : ins) {
            v.push_back(value(b));
        }
        Val out;
        auto simple = [&](const char* name, Ty ty) {
            std::vector<Expr*> args;
            for (const Val& x : v) {
                args.push_back(x.e);
                if (x.len != nullptr) {
                    args.push_back(x.len);
                }
            }
            return rt(name, ty, args);
        };
        // the value an output parameter receives, stored with the conversion of its type
        auto give = [&](size_t i, Val x, const Type& formal) {
            Place p = place(outs[i]);
            store(p, convert(x, formal, p.type, ' ', true, span), span);
        };
        auto formalType = [&](size_t i) { return symAs<ItemSymbol>(s->outputs[i]->symbol)->type; };
        if (n == "FSTAT") {
            out.e = simple("j73io_fstat", Ty::I64);
        } else if (n == "OPENIN" || n == "OPENOUT" || n == "SHUTIN" || n == "SHUTOUT" || n == "REWIND" || n == "OUTPUT"
                || n == "PUTA" || n == "PUTI" || n == "PUTB" || n == "PUTX" || n == "PUTT" || n == "ENDREC"
                || n == "RANSET") {
            eval(simple(("j73io_" + lower(n)).c_str(), Ty::Void));
        } else if (n == "RECTRM") {
            out.e = simple("j73io_rectrm", Ty::U64);
        } else if (n == "ARGCNT") {
            out.e = rt("j73io_argcnt", Ty::I64, {});
        } else if (n == "INPUT" || n == "GETARG") {
            Var* record = temp(Ty::Bytes, 2048);
            Var* length = temp(Ty::I64);
            eval(rt(n == "INPUT" ? "j73io_input" : "j73io_getarg", Ty::Void, {v[0].e, use(record), addr(length)}));
            Val r;
            r.e = use(record);
            r.len = I(2048);
            give(0, r, formalType(0));
            Val l;
            l.e = use(length);
            give(1, l, formalType(1));
        } else if (n == "GETI") {
            Val r;
            r.e = once(rt("j73io_geti", Ty::I64, {v[0].e}));
            give(0, r, formalType(0));
        } else if (n == "GETF" || n == "GETD") {
            Val r;
            Expr* d = once(rt(n == "GETF" ? "j73io_getf" : "j73io_getd", Ty::F64, {v[0].e}));
            const Type& ft = formalType(0);
            r.e = rep(ft, span) == Ty::F32 ? op(Op::ToF32, Ty::F32, {d}) : d;
            give(0, r, ft);
        } else if (n == "PUTF" || n == "PUTE") {
            const Type& t = ins[1]->type;
            Expr* x = t.isFixed() ? v[1].e : rt("j73_bits_of_f64", Ty::U64, {op(Op::ToF64, Ty::F64, {v[1].e})});
            eval(rt(n == "PUTF" ? "j73io_putf" : "j73io_pute", Ty::Void,
                    {v[0].e, x, I(t.isFixed() ? v[1].frac : -1), v[2].e, v[3].e}));
        } else if (n == "RANINT") {
            out.e = rt("j73io_ranint", Ty::I64, {v[0].e, v[1].e, at()});
        } else if (n == "RANDOM" || n == "ELAPSE") {
            Expr* d = rt(n == "RANDOM" ? "j73io_random" : "j73io_elapse", Ty::F64, {});
            out.e = rep(s->result, span) == Ty::F32 ? op(Op::ToF32, Ty::F32, {d}) : d;
        } else if (n == "GETDAT" || n == "GETTIM") {
            int64_t size = n == "GETDAT" ? 8 : 6;
            Var* t = temp(Ty::Bytes, size);
            eval(rt(n == "GETDAT" ? "j73io_getdat" : "j73io_gettim", Ty::Void, {use(t)}));
            Val r;
            r.e = use(t);
            r.len = I(size);
            give(0, r, formalType(0));
        } else if (n == "BUSOPEN") {
            out.e = rt("j73bus_open", Ty::I64, {v[0].e, v[0].len, v[1].e, v[1].len, v[2].e, v[3].e, at()});
        } else if (n == "BUSFRAME") {
            Val r;
            r.e = once(rt("j73bus_frame", Ty::U64, {at()}));
            give(0, r, formalType(0));
        } else if (n == "BUSSHUT") {
            eval(rt("j73bus_shut", Ty::Void, {at()}));
        } else {
            unsupported(span, "the library routine " + n);
        }
        if (out.e != nullptr) {
            out.e = once(out.e);
        }
        return out;
    }

    // ================================================================ statements (4)

    int labelId(LabelSymbol* l) {
        auto it = labelIds.find(l);
        if (it != labelIds.end()) {
            return it->second;
        }
        int id = nextLabel++;
        labelIds[l] = id;
        return id;
    }

    void labels(const std::vector<LabelSymbol*>& ls) {
        for (LabelSymbol* l : ls) {
            label(labelId(l));
        }
    }

    /// Stores the value of a formula of type `from` in a place, with the conversion of an assignment.
    void assignTo(const Place& p, Val v, const Type& from, const Span& span) {
        store(p, convert(v, from, p.type, ' ', true, span), span);
    }

    /// The value held so that later statements cannot change it.
    Val settled(Val v, const Type& t) {
        if (t.isChar()) {
            if (v.e->k == Expr::K::Chars) {
                return v;
            }
            // a copy: the targets of an assignment may overlap the source
            Var* tmp = temp(Ty::Bytes, std::max(1, t.size()));
            eval(rt("j73_cmove", Ty::Void, {use(tmp), I(t.size()), v.e, v.len}));
            v.e = use(tmp);
            v.len = I(t.size());
            return v;
        }
        v.e = once(v.e);
        return v;
    }

    void statement(const BStmt* st) {
        labels(st->labels);
        using K = BStmt::K;
        switch (st->k) {
            case K::Assign: {
                site(st->span);
                const BFormula* src = st->formula;
                const BFormula* base = src->is(BFormula::K::Implicit) ? src->operand : src;
                if (base->type.isTable() || base->type.isBlock()) {
                    // the bits of the table or entry, as they are (4.1)
                    Place from = tablePlace(base);
                    if (st->targets.size() > 1) {
                        // a copy: an earlier target may be part of the source
                        Var* copy = areaCopy(from, st->span, true);
                        from.base = use(copy);
                        from.bit = I(0);
                        from.step = nullptr;
                    }
                    for (const BFormula* t : st->targets) {
                        Place to = tablePlace(t);
                        copyArea(to, from);
                    }
                    break;
                }
                Val v = value(base);
                if (st->targets.size() > 1 || base->type.isChar()) {
                    v = settled(v, base->type);
                }
                for (const BFormula* t : st->targets) {
                    Place p = place(t);
                    assignTo(p, v, base->type, st->span);
                }
                break;
            }
            case K::While: {
                int top = nextLabel++;
                int end = nextLabel++;
                label(top);
                site(st->span);
                branchUnless(value(st->formula).e, end);
                loopExits.push_back(end);
                statement(st->body);
                loopExits.pop_back();
                jump(top);
                label(end);
                break;
            }
            case K::For:
                forLoop(st);
                break;
            case K::If: {
                site(st->span);
                Stmt* s = newStmt(Stmt::K::If);
                s->value = value(st->formula).e;
                std::vector<Stmt*>* saved = out_;
                out_ = &s->body;
                statement(st->body);
                if (st->otherwise != nullptr) {
                    out_ = &s->otherwise;
                    statement(st->otherwise);
                }
                out_ = saved;
                emit(s);
                break;
            }
            case K::Case:
                caseStatement(st);
                break;
            case K::Call:
                site(st->span);
                if (st->label != nullptr) {
                    // an ABORT statement in this call leads to the statement the abort phrase names (4.5)
                    LabelSymbol* outer = abortLabel;
                    abortLabel = st->label;
                    call(st->procedure, st->targets, st->outputs, st->span, nullptr);
                    abortLabel = outer;
                } else {
                    call(st->procedure, st->targets, st->outputs, st->span, nullptr);
                }
                break;
            case K::Return:
                site(st->span);
                jump(exitLabel);
                break;
            case K::Goto:
                site(st->span);
                gotoLabel(st->label, st->span);
                break;
            case K::Exit:
                site(st->span);
                if (!loopExits.empty()) {
                    jump(loopExits.back());
                }
                break;
            case K::Stop: {
                site(st->span);
                Expr* code = st->formula != nullptr ? value(st->formula).e : I(0);
                eval(rt("j73_stop", Ty::Void, {code, I(st->formula != nullptr ? 1 : 0), at()}));
                break;
            }
            case K::Abort:
                site(st->span);
                if (probing && sub != nullptr) {
                    leavers.insert(sub);
                }
                leaving();
                assign(leavingVar, I(-1));
                jump(leave());
                break;
            case K::Null:
                labels(st->endLabels);
                break;
            case K::Compound:
                for (const BStmt* x : st->statements) {
                    statement(x);
                }
                labels(st->endLabels);
                break;
        }
    }

    void branchUnless(Expr* condition, int target) {
        Stmt* s = newStmt(Stmt::K::If);
        s->value = op(Op::Eq, Ty::U64, {condition, U(0)});
        Stmt* g = newStmt(Stmt::K::Goto);
        g->label = target;
        s->body.push_back(g);
        emit(s);
    }

    // ---- loops (4.2)

    void forLoop(const BStmt* st) {
        site(st->span);
        Type ct = st->letter != nullptr ? st->letter->type : st->variable->type;
        Place control;
        if (st->letter != nullptr) {
            Ty ty = rep(ct, st->span);
            Var* v = new Var();
            v->name = unique(std::string("letter_") + st->letter->letter);
            v->ty = ty;
            v->count = ty == Ty::Bytes ? ct.size() : 0;
            fn->locals.push_back(v);
            letters[st->letter] = v;
            control = tempPlace(v, ct, ' ');
        } else {
            control = place(st->variable);
        }
        auto set = [&](const BFormula* f) {
            const BFormula* base = f->is(BFormula::K::Implicit) ? f->operand : f;
            assignTo(control, value(base), base->type, st->span);
        };
        set(st->initial);
        int top = nextLabel++;
        int end = nextLabel++;
        label(top);
        if (st->whilePhrase != nullptr) {
            site(st->span);
            branchUnless(value(st->whilePhrase).e, end);
        }
        loopExits.push_back(end);
        statement(st->body);
        loopExits.pop_back();
        site(st->span);
        if (st->by != nullptr) {
            Val cur = read(control, st->span);
            Val by = value(st->by);
            const Type& bt = st->by->type;
            Val sum;
            Type sumType = ct;
            if (ct.isInt()) {
                // the sum is formed exactly; its conversion to the control item checks the range (4.2)
                sum.e = rt("j73_step", Ty::I64,
                        {cur.e, by.e, I(lowOf(ct).toLong()), I(highOf(ct).toLong()), typeText(ct), at()});
                store(control, sum, st->span);
            } else if (ct.isFloat()) {
                sumType = Type::Float(std::max(ct.precision(), bt.precision()));
                Expr* d = rt("j73_f_op", Ty::F64, {I('+'), op(Op::ToF64, Ty::F64, {cur.e}), op(Op::ToF64, Ty::F64, {by.e}),
                        I(ops.floatDigits(sumType)), typeText(sumType), at()});
                sum.e = rep(sumType, st->span) == Ty::F32 ? op(Op::ToF32, Ty::F32, {d}) : d;
                store(control, convert(sum, sumType, ct, ' ', true, st->span), st->span);
            } else if (ct.isFixed()) {
                int frac = std::max(cur.frac, by.frac);
                sum.frac = frac;
                sum.e = fixedArith(TokenKind::PLUS, cur, by, frac, modeOf(' '), I(ct.scale()), I(ct.fraction()), I(1),
                        typeText(ct));
                store(control, sum, st->span);
            } else {
                unsupported(st->span, "a BY phrase for a control item of type " + ct.str());
            }
        } else if (st->then != nullptr) {
            set(st->then);
        }
        jump(top);
        label(end);
    }

    // ---- case (4.4)

    void caseStatement(const BStmt* st) {
        site(st->span);
        const Type& t = st->formula->type;
        Val sel = settled(value(st->formula), t);
        std::vector<int> targets;
        int end = nextLabel++;
        int defaultTarget = -1;
        for (const BStmt::Alternative& alt : st->alternatives) {
            int id = nextLabel++;
            targets.push_back(id);
            if (alt.isDefault) {
                defaultTarget = id;
            }
            for (const BStmt::CaseRange& r : alt.ranges) {
                Expr* hit;
                if (t.isChar()) {
                    Val c = constant(r.lower, t, st->span);
                    hit = op(Op::Eq, Ty::U64, {rt("j73_ccmp", Ty::I64, {sel.e, sel.len, c.e, c.len}), I(0)});
                } else if (t.isBit()) {
                    hit = op(Op::Eq, Ty::U64, {sel.e, constant(r.lower, t, st->span).e});
                } else {
                    int64_t lo = Dim::ordinal(r.lower);
                    int64_t hi = Dim::ordinal(r.upper);
                    hit = lo == hi ? op(Op::Eq, Ty::U64, {sel.e, I(lo)})
                                   : op(Op::AndThen, Ty::U64, {op(Op::Ge, Ty::U64, {sel.e, I(lo)}), op(Op::Le, Ty::U64, {sel.e, I(hi)})});
                }
                Stmt* s = newStmt(Stmt::K::If);
                s->value = hit;
                Stmt* g = newStmt(Stmt::K::Goto);
                g->label = id;
                s->body.push_back(g);
                emit(s);
            }
        }
        if (defaultTarget >= 0) {
            jump(defaultTarget);
        } else {
            // no case index represents the value of the selector (4.4)
            Expr* names = newExpr(Expr::K::Names, Ty::Names);
            names->names = statusNames(t);
            if (t.isChar()) {
                eval(rt("j73_fail_case_chars", Ty::Void, {sel.e, sel.len, I(t.size()), at()}));
            } else if (t.isBit()) {
                eval(rt("j73_fail_case_bits", Ty::Void, {sel.e, I(t.size()), at()}));
            } else {
                eval(rt("j73_fail_case", Ty::Void, {sel.e, names, at()}));
            }
        }
        for (size_t i = 0; i < st->alternatives.size(); i++) {
            const BStmt::Alternative& alt = st->alternatives[i];
            label(targets[i]);
            statement(alt.body);
            if (!alt.fallthru) {
                jump(end);
            }
        }
        labels(st->endLabels);
        label(end);
    }
};

}  // namespace

ir::Module* lowerProgram(Analyzer& analyzer, const Analysis& analysis, const std::string& sourcePath) {
    Lowering probe(analyzer, sourcePath);
    probe.probing = true;
    probe.run(analysis);
    Lowering l(analyzer, sourcePath);
    l.captures = probe.closure();
    l.mayLeave = probe.leavingSubroutines();
    return l.run(analysis);
}

}  // namespace j73
