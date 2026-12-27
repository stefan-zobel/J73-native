#include "sema/analyzer.h"

#include <algorithm>

namespace j73 {

namespace {

/// The machine-specific functions of this implementation (3.5): mathematical functions declared
/// at system scope, so that a program may declare the same names for its own purposes.
void declareMachineSpecific(Scope* system) {
    for (const char* n : {"SQRT", "SIN", "COS", "TAN", "ARCSIN", "ARCCOS", "ARCTAN", "EXP", "LN", "LOG10", "ARCTAN2",
                 "FLOOR", "CEILING"}) {
        auto* s = new SubroutineSymbol(n, new Name{n, Span()});
        s->function = true;
        s->machineSpecific = true;
        s->signatureDone = true;
        system->add(s);
    }
}

Scope* compoolScopeOf(Scope* s) {
    for (Scope* x = s; x != nullptr; x = x->parent) {
        if (x->kind == Scope::Kind::COMPOOL) {
            return x;
        }
    }
    return nullptr;
}

std::set<std::string>* formalNames(SubroutineSymbol* sub) {
    auto* formals = new std::set<std::string>();
    for (auto* p : sub->inputs) {
        formals->insert(p->name->key());
    }
    for (auto* p : sub->outputs) {
        formals->insert(p->name->key());
    }
    return formals;
}

bool allNull(const std::vector<const Stmt*>& stmts) {
    return std::all_of(stmts.begin(), stmts.end(), [](const Stmt* s) { return s->is<stmt::Null>(); });
}

void addType(std::vector<Symbol*>& out, TypeNameSymbol* t) {
    if (t != nullptr) {
        out.push_back(t);
    }
}

void addPointerType(std::vector<Symbol*>& out, const Type& t) {
    if (t.isPointer() && !t.untyped() && t.target->type() != nullptr) {
        out.push_back(t.target->type());
    }
}

void componentsOf(BlockShape* b, std::vector<Symbol*>& out) {
    for (Symbol* c : b->components) {
        out.push_back(c);
        if (auto* t = c->as<TableSymbol>()) {
            out.insert(out.end(), t->shape->items.begin(), t->shape->items.end());
            addType(out, t->typeName);
        } else if (auto* i = c->as<ItemSymbol>()) {
            addType(out, i->typeName);
        } else if (auto* nb = c->as<BlockSymbol>()) {
            addType(out, nb->typeName);
            componentsOf(nb->shape->contents(), out);
        }
    }
}

// The names made available together with a compool-declared name (9.1).
std::vector<Symbol*> associated(Symbol* sym, bool paren) {
    std::vector<Symbol*> out;
    if (auto* i = sym->as<ItemSymbol>()) {
        addType(out, i->typeName);
        addPointerType(out, i->type);
    } else if (auto* ti = sym->as<TableItemSymbol>()) {
        addType(out, ti->typeName);
        addPointerType(out, ti->type);
        if (ti->table != nullptr) {
            out.push_back(ti->table);
        }
    } else if (auto* t = sym->as<TableSymbol>()) {
        addType(out, t->typeName);
        if (paren) {
            for (TableItemSymbol* item : t->shape->items) {
                out.push_back(item);
                addType(out, item->typeName);
                addPointerType(out, item->type);
            }
        }
    } else if (auto* b = sym->as<BlockSymbol>()) {
        addType(out, b->typeName);
        if (paren) {
            componentsOf(b->shape->contents(), out);
        }
    } else if (auto* tn = sym->as<TypeNameSymbol>()) {
        if (tn->table != nullptr) {
            out.insert(out.end(), tn->table->items.begin(), tn->table->items.end());
        }
        if (tn->block != nullptr) {
            componentsOf(tn->block, out);
        }
        addPointerType(out, tn->itemType);
    } else if (auto* s = sym->as<SubroutineSymbol>()) {
        std::vector<SubroutineSymbol::Param*> ps = s->inputs;
        ps.insert(ps.end(), s->outputs.begin(), s->outputs.end());
        for (auto* p : ps) {
            if (auto* pi = symAs<ItemSymbol>(p->symbol)) {
                addType(out, pi->typeName);
            } else if (auto* pt = symAs<TableSymbol>(p->symbol)) {
                addType(out, pt->typeName);
            } else if (auto* pb = symAs<BlockSymbol>(p->symbol)) {
                addType(out, pb->typeName);
            }
        }
    }
    return out;
}

bool hasBody(const decl::TableDescription* d) {
    if (auto* o = d->entry->as<decl::OrdinaryEntry>()) {
        return o->body.present;
    }
    if (auto* e = d->entry->as<decl::SpecifiedEntry>()) {
        return e->body.present;
    }
    return false;
}

}  // namespace

Analyzer::Analyzer(const Profile& profile, CompoolSource compools)
    : Analyzer(*new Machine(profile), std::move(compools), std::make_shared<Shared>()) {}

Analyzer::Analyzer(const Machine& mach, CompoolSource compools, std::shared_ptr<Shared> shared)
    : machine(mach),
      types(mach),
      formulas(*this),
      declarations(*this),
      statements(*this),
      layout(*this),
      parameters(*this),
      overlays(*this),
      presetOverlaps(*this),
      directives(*this),
      compools_(std::move(compools)),
      shared_(std::move(shared)) {}

void Analyzer::error(const Span& span, const std::string& message) {
    if (span.source != nullptr) {
        diags.error(span, message);
    }
}

void Analyzer::warning(const Span& span, const std::string& message) {
    if (span.source != nullptr) {
        diags.warning(span, message);
    }
}

// ================================================================== entry

Analysis Analyzer::analyze(const ParseResult& parsed) {
    directives.setDirectives(parsed.directives);
    Scope* system = new Scope(Scope::Kind::SYSTEM, nullptr, nullptr);
    declareMachineSpecific(system);
    Analysis result;
    Scope* last = nullptr;
    switch (parsed.start) {
        case StartSymbol::MODULE:
            for (const Node* n : parsed.nodes) {
                if (auto* m = n->as<Module>()) {
                    const BModule* bm = module(m, system);
                    result.modules.push_back(bm);
                    last = bm->scope;
                }
            }
            break;
        case StartSymbol::DECLARATIONS: {
            Scope* ms = fragmentModule(system, parsed);
            std::vector<const Decl*> decls;
            std::vector<const decl::SubroutineDefinition*> defs;
            for (const Node* n : parsed.nodes) {
                if (auto* def = n->as<decl::SubroutineDefinition>()) {
                    defs.push_back(def);
                } else if (auto* d = n->as<Decl>()) {
                    decls.push_back(d);
                }
            }
            predeclare(defs, ms);
            declarations.declare(decls, ms, Declarations::Ctx());
            std::vector<const BRoutine*> nested = subroutines(defs, ms);
            result.fragment = new BRoutine{nullptr, ms, {}, {}, nested};
            last = ms;
            break;
        }
        case StartSymbol::STATEMENTS:
        case StartSymbol::FORMULA: {
            Scope* ms = fragmentModule(system, parsed);
            Scope* body = new Scope(Scope::Kind::BODY, ms, nullptr);
            if (fullSpan(parsed).source != nullptr) {
                directives.scope(fullSpan(parsed), body);
            }
            std::vector<const Decl*> decls;
            std::vector<const Stmt*> stmts;
            const Formula* f = nullptr;
            for (const Node* n : parsed.nodes) {
                if (auto* d = n->as<Decl>()) {
                    decls.push_back(d);
                } else if (auto* s = n->as<Stmt>()) {
                    stmts.push_back(s);
                } else if (auto* x = n->as<Formula>()) {
                    f = x;
                }
            }
            declarations.declare(decls, body, Declarations::Ctx());
            statements.collectLabels(stmts, {}, body);
            statements.reset();
            letters_.clear();
            std::vector<const BStmt*> bound = statements.statements(stmts, body);
            if (!stmts.empty()) {
                directives.statements(stmts.front()->span, stmts.back()->span);
            }
            if (f != nullptr) {
                result.formula = formulas.bindSettled(f, body);
            }
            result.fragment = new BRoutine{nullptr, body, bound, {}, {}};
            last = body;
            break;
        }
        case StartSymbol::DIRECTIVE:
            break;
    }
    finish();
    result.scope = last;
    result.diagnostics = diags.all();
    return result;
}

Span Analyzer::fullSpan(const ParseResult& parsed) const {
    if (parsed.nodes.empty()) {
        return Span();
    }
    const SourceText* source = parsed.nodes.front()->span.root().source;
    return Span(source, 0, source->length());
}

Scope* Analyzer::fragmentModule(Scope* system, const ParseResult& parsed) {
    Scope* compool = new Scope(Scope::Kind::COMPOOL, system, nullptr);
    importCompools(directives.all(), nullptr, compool);
    Scope* ms = new Scope(Scope::Kind::MODULE, compool, nullptr);
    Span all = fullSpan(parsed);
    if (all.source != nullptr) {
        directives.scope(all, ms);
    }
    return ms;
}

// ================================================================== modules (1.2)

const BModule* Analyzer::module(const Module* m, Scope* system) {
    Scope* compool = new Scope(Scope::Kind::COMPOOL, system, nullptr);
    importCompools(directives.all(), &m->span, compool);
    Scope* ms = new Scope(Scope::Kind::MODULE, compool, nullptr);
    directives.scope(m->span, ms);
    if (auto* c = m->as<module::Compool>()) {
        addModuleName(c->name, compool);
        declarations.declare(c->declarations, ms, Declarations::Ctx());
        return new BModule{m, ms, nullptr, {}};
    }
    if (auto* p = m->as<module::Procedures>()) {
        predeclare(p->subroutines, ms);
        declarations.declare(p->declarations, ms, Declarations::Ctx());
        return new BModule{m, ms, nullptr, subroutines(p->subroutines, ms)};
    }
    auto* mp = m->as<module::MainProgram>();
    addModuleName(mp->name, compool);
    predeclare(mp->subroutines, ms);
    declarations.declare(mp->declarations, ms, Declarations::Ctx());
    for (const decl::SubroutineDefinition* d : mp->subroutines) {
        if (auto* sub = symAs<SubroutineSymbol>(ms->local(d->heading->name->key()))) {
            ensureSignature(sub);
        }
    }
    Scope* bs = new Scope(Scope::Kind::BODY, ms, nullptr);
    directives.scope(mp->body->span, bs);
    const BRoutine* body = routine(mp->body, bs, nullptr);
    if (allNull(mp->body->statements)) {
        error(mp->body->span, "the program-body must contain at least one non-null statement (1.2.3)");
    }
    return new BModule{m, ms, body, subroutines(mp->subroutines, ms)};
}

void Analyzer::addModuleName(const Name* n, Scope* compool) {
    Symbol* old = compool->local(n->key());
    if (old != nullptr) {
        error(n->span, n->text + " is already declared in the compool scope as " + Declarations::article(old->kind())
                + " (1.3.2)");
        return;
    }
    compool->add(new ModuleNameSymbol(n->text, n));
}

// ================================================================== routines

// Declares the subroutines defined in a scope, whose names may be used before their definitions (2.0).
void Analyzer::predeclare(const std::vector<const decl::SubroutineDefinition*>& defs, Scope* s) {
    for (const decl::SubroutineDefinition* d : defs) {
        const Name* n = d->heading->name;
        auto* sym = new SubroutineSymbol(n->text, n);
        sym->definition = d;
        sym->heading = d->heading;
        sym->def = d->def;
        sym->function = d->heading->resultType != nullptr;
        sym->attribute = d->heading->attribute;
        if (declarations.declareName(sym, n, s) && sym->def) {
            Scope* compool = compoolScopeOf(s);
            if (compool != nullptr) {
                auto* ref = symAs<SubroutineSymbol>(compool->local(sym->key()));
                if (ref != nullptr && ref->ref) {
                    declarationPairs_.emplace_back(ref, sym);
                }
            }
        }
    }
}

// The signatures, then the bodies, of the subroutines defined in a scope.
std::vector<const BRoutine*> Analyzer::subroutines(const std::vector<const decl::SubroutineDefinition*>& defs,
        Scope* s) {
    std::vector<SubroutineSymbol*> syms;
    for (const decl::SubroutineDefinition* d : defs) {
        auto* sub = symAs<SubroutineSymbol>(s->local(d->heading->name->key()));
        if (sub != nullptr && sub->definition == d) {
            ensureSignature(sub);
            syms.push_back(sub);
        }
    }
    std::vector<const BRoutine*> out;
    for (SubroutineSymbol* sub : syms) {
        out.push_back(routine(sub->definition->body, sub->body, sub));
    }
    return out;
}

// Analyzes a program-body or subroutine-body. For a subroutine the declarations were analyzed
// with its signature.
const BRoutine* Analyzer::routine(const decl::Body* body, Scope* s, SubroutineSymbol* sub) {
    if (sub == nullptr) {
        predeclare(body->subroutines, s);
        declarations.declare(body->declarations, s, Declarations::Ctx());
        for (const decl::SubroutineDefinition* d : body->subroutines) {
            if (auto* nested = symAs<SubroutineSymbol>(s->local(d->heading->name->key()))) {
                ensureSignature(nested);
            }
        }
    }
    statements.collectLabels(body->statements, body->labels, s);
    statements.reset();
    letters_.clear();
    std::vector<const BStmt*> bound = statements.statements(body->statements, s);
    if (!body->statements.empty()) {
        directives.statements(body->statements.front()->span, body->span);
    }
    for (const decl::SubroutineDefinition* d : body->subroutines) {
        directives.excludeFromStatements(d->span);
    }
    std::vector<LabelSymbol*> endLabels;
    for (const Name* n : body->labels) {
        if (auto* l = symAs<LabelSymbol>(s->local(n->key()))) {
            endLabels.push_back(l);
        }
    }
    std::vector<const BRoutine*> nested;
    for (const decl::SubroutineDefinition* d : body->subroutines) {
        auto* n = symAs<SubroutineSymbol>(s->local(d->heading->name->key()));
        if (n != nullptr && n->definition == d) {
            nested.push_back(routine(d->body, n->body, n));
        }
    }
    return new BRoutine{sub, s, bound, endLabels, nested};
}

void Analyzer::ensureSignature(SubroutineSymbol* sub) {
    if (sub->signatureDone || sub->definition == nullptr) {
        return;
    }
    sub->signatureDone = true;
    const decl::SubroutineDefinition* def = sub->definition;
    Scope* ss = new Scope(Scope::Kind::SUBROUTINE, sub->scope, sub);
    sub->body = ss;
    directives.scope(def->span, ss);
    heading(sub, def->heading, ss);
    headings_[sub] = directives.heading(def->heading->span, def->body->span, sub, false);
    Declarations::Ctx ctx;
    ctx.formals = formalNames(sub);
    const decl::Body* body = def->body;
    predeclare(body->subroutines, ss);
    declarations.declare(body->declarations, ss, ctx);
    checkFormalsDeclared(sub);
    for (const decl::SubroutineDefinition* d : body->subroutines) {
        if (auto* nested = symAs<SubroutineSymbol>(ss->local(d->heading->name->key()))) {
            ensureSignature(nested);
        }
    }
}

// The heading of a subroutine: attribute, formal parameters and result type (3.1, 3.2, 3.3).
void Analyzer::heading(SubroutineSymbol* sub, const decl::Heading* h, Scope* ss) {
    sub->attribute = h->attribute;
    sub->function = h->resultType != nullptr;
    std::set<std::string> seen;
    for (const decl::Parameter* p : h->inputs) {
        if (!seen.insert(p->name->key()).second) {
            error(p->name->span, p->name->text + " occurs twice in the formal parameter list (3.3)");
        }
        if (p->binding && *p->binding == "BYRES") {
            error(p->span, "BYRES binding must not be specified for input parameters (3.3)");
        }
        sub->inputs.push_back(new SubroutineSymbol::Param{p->binding, p->name, true});
    }
    for (const decl::Parameter* p : h->outputs) {
        if (!seen.insert(p->name->key()).second) {
            error(p->name->span, p->name->text + " occurs twice in the formal parameter list (3.3)");
        }
        sub->outputs.push_back(new SubroutineSymbol::Param{p->binding, p->name, false});
    }
    if (h->resultType != nullptr) {
        std::optional<Declarations::TypeInfo> t = declarations.itemType(h->resultType, ss);
        if (t) {
            sub->result = t->type;
            sub->resultRounding = t->rounding;
            if (t->type.isStatus() && sub->scope != nullptr) {
                sub->scope->addStatusType(t->type);
            }
        }
    }
}

void Analyzer::checkFormalsDeclared(SubroutineSymbol* sub) {
    std::vector<SubroutineSymbol::Param*> all = sub->inputs;
    all.insert(all.end(), sub->outputs.begin(), sub->outputs.end());
    for (auto* p : all) {
        if (p->symbol == nullptr) {
            error(p->name->span, "the formal parameter " + p->name->text + " has no declaration in the subroutine"
                                                                           " (3.3)");
        } else if (!p->input && !p->symbol->is<DataSymbol>()) {
            error(p->name->span, "a formal output parameter is a data name (3.3)");
        }
    }
}

void Analyzer::subroutineDeclaration(const decl::SubroutineDeclaration* d, Scope* s, const Declarations::Ctx& ctx) {
    const Name* n = d->heading->name;
    Symbol* existing = s->local(n->key());
    bool formal = ctx.formals != nullptr && ctx.formals->count(n->key()) > 0;
    auto* sym = new SubroutineSymbol(n->text, n);
    sym->declarationNode = d;
    sym->heading = d->heading;
    sym->ref = ctx.external == "REF";
    sym->function = d->heading->resultType != nullptr;
    auto* def = symAs<SubroutineSymbol>(existing);
    if (formal) {
        sym->role = Role::INPUT;
        if (!ctx.external.empty()) {
            error(n->span, "a formal parameter cannot be declared external (2.5, 3.3)");
        }
        if (declarations.declareName(sym, n, s) && s->owner != nullptr) {
            for (auto* p : s->owner->inputs) {
                if (p->name->key() == n->key() && p->symbol == nullptr) {
                    p->symbol = sym;
                }
            }
            for (auto* p : s->owner->outputs) {
                if (p->name->key() == n->key()) {
                    error(n->span, "a formal output parameter is a data name, not a subroutine (3.3)");
                }
            }
        }
    } else if (def != nullptr && def->definition != nullptr && def->declarationNode == nullptr && !sym->ref) {
        def->declarationNode = d;
        declarationPairs_.emplace_back(sym, def);
    } else {
        declarations.declareName(sym, n, s);
    }
    Scope* ds = new Scope(Scope::Kind::SUBROUTINE, s, sym);
    sym->body = ds;
    heading(sym, d->heading, ds);
    headings_[sym] = directives.heading(d->heading->span, d->parameters->span, sym, true);
    directives.noInitialize(d->span);
    Declarations::Ctx inner;
    inner.formals = formalNames(sym);
    inner.subroutineDeclaration = true;
    declarations.declaration(d->parameters, ds, inner);
    checkFormalsDeclared(sym);
    sym->signatureDone = true;
}

// ================================================================== compools (9.1)

// Makes the names of the compools named by compool-directives available in the compool scope.
void Analyzer::importCompools(const std::vector<const Directive*>& all, const Span* module, Scope* compool) {
    for (const Directive* d : all) {
        if (d->word != "COMPOOL") {
            continue;
        }
        if (module != nullptr && !Directives::Region::of(*module).contains(d->span)) {
            continue;
        }
        if (!d->fileName) {
            continue;
        }
        Scope* cs = compoolScope(*d->fileName, d->span);
        if (cs == nullptr) {
            continue;
        }
        if (d->allNames || d->names.empty()) {
            for (Symbol* sym : cs->symbols()) {
                importSymbol(sym, compool, d->span);
            }
            continue;
        }
        for (size_t i = 0; i < d->names.size(); i++) {
            const Name* n = d->names[i];
            bool paren = d->parenthesized.size() > i && d->parenthesized[i];
            Symbol* sym = cs->local(n->key());
            if (sym == nullptr) {
                error(n->span, n->text + " is not declared in the compool " + *d->fileName + " (9.1)");
                continue;
            }
            auto* ti = sym->as<TableItemSymbol>();
            auto* data = sym->as<DataSymbol>();
            bool component = (ti != nullptr && ti->owner->isType)
                    || (data != nullptr && ((data->block != nullptr && data->block->inType()) || data->formal()));
            if (component) {
                error(n->span, n->text + " is a component of a type declaration or a formal parameter; it cannot be"
                                         " a compool-declared name (9.1)");
                continue;
            }
            importSymbol(sym, compool, n->span);
            for (Symbol* assoc : associated(sym, paren)) {
                if (cs->local(assoc->key()) == assoc) {
                    importSymbol(assoc, compool, n->span);
                }
            }
            TableSymbol* table = sym->as<TableSymbol>();
            if (table == nullptr && ti != nullptr) {
                table = ti->table;
            }
            if (table != nullptr) {
                // the status lists and status type names of its dimensions (9.1)
                for (const Dim& dim : table->shape->dims) {
                    if (dim.type.isStatus()) {
                        compool->addStatusType(dim.type);
                        for (Symbol* c : cs->symbols()) {
                            auto* tn = c->as<TypeNameSymbol>();
                            if (tn != nullptr && tn->scope == cs && tn->itemType.isStatus()
                                    && types.equivalent(tn->itemType, dim.type)) {
                                importSymbol(tn, compool, n->span);
                            }
                        }
                    }
                }
            }
        }
    }
}

void Analyzer::importSymbol(Symbol* sym, Scope* compool, const Span& at) {
    Symbol* old = compool->local(sym->key());
    if (old == sym) {
        return;
    }
    if (old != nullptr) {
        error(at, sym->name + " is made available twice in the compool scope with different meanings (1.3.2)");
        return;
    }
    compool->addImported(sym);
    Type t;
    if (auto* i = sym->as<ItemSymbol>()) {
        t = i->type;
    } else if (auto* ti = sym->as<TableItemSymbol>()) {
        t = ti->type;
    } else if (auto* tn = sym->as<TypeNameSymbol>()) {
        t = tn->itemType;
    } else if (auto* s = sym->as<SubroutineSymbol>()) {
        t = s->result;
    }
    if (t.isStatus()) {
        compool->addStatusType(t);
    }
}

// The module scope of an analyzed compool, or null.
Scope* Analyzer::compoolScope(const std::string& fileName, const Span& at) {
    auto cached = shared_->compoolCache.find(fileName);
    if (cached != shared_->compoolCache.end()) {
        return cached->second;
    }
    if (!compools_ || !shared_->compoolsInProgress.insert(fileName).second) {
        return nullptr;
    }
    Scope* result = nullptr;
    std::optional<ParseResult> pr = compools_(fileName);
    if (!pr || pr->hasErrors()) {
        shared_->compoolCache[fileName] = nullptr;
    } else {
        Analyzer sub(machine, compools_, shared_);
        Analysis an = sub.analyze(*pr);
        for (const BModule* m : an.modules) {
            if (m->module->is<module::Compool>()) {
                result = m->scope;
            }
        }
        if (an.hasErrors()) {
            std::string first;
            for (const Diagnostic& x : an.diagnostics) {
                if (x.severity == Severity::Error) {
                    first = x.str();
                    break;
                }
            }
            error(at, "the compool '" + fileName + "' has errors: " + first);
        }
        shared_->compoolCache[fileName] = result;
    }
    shared_->compoolsInProgress.erase(fileName);
    return result;
}

void Analyzer::checkExternalAgreement(Symbol* sym, const Name* n, Scope* s) {
    if (!sym->external()) {
        return;
    }
    Scope* compool = compoolScopeOf(s);
    if (compool == nullptr || compool == s) {
        return;
    }
    Symbol* other = compool->local(sym->key());
    if (other == nullptr || other == sym || !other->external() || other->def == sym->def) {
        return;
    }
    Type a1;
    Type a2;
    bool agree = typeid(*sym) == typeid(*other) && Types::typeOf(sym, a1) && Types::typeOf(other, a2)
            && types.equivalent(a1, a2);
    auto* d1 = sym->as<DataSymbol>();
    auto* d2 = other->as<DataSymbol>();
    if (agree && d1 != nullptr && d2 != nullptr) {
        agree = d1->constant == d2->constant;
    }
    if (!agree) {
        error(n->span, "the DEF and REF specifications of " + n->text + " must agree in type and all attributes"
                                                                       " (2.5.1)");
    }
}

// ================================================================== hooks

void Analyzer::atDeclaration(const Decl* d, Scope*) {
    if (auto* t = d->as<decl::Table>()) {
        if (hasBody(t->description)) {
            directives.noInitialize(t->description->entry->span);
        }
    } else if (auto* tt = d->as<decl::TableType>()) {
        if (hasBody(tt->description)) {
            directives.noInitialize(tt->description->entry->span);
        }
    } else if (auto* b = d->as<decl::Block>()) {
        if (b->body.present) {
            directives.noInitialize(b->span);
        }
    } else if (d->is<decl::BlockType>()) {
        directives.noInitialize(d->span);
    }
}

void Analyzer::noteCall(Scope* s, SubroutineSymbol* callee) {
    SubroutineSymbol* caller = s->subroutine();
    if (caller != nullptr) {
        auto& callees = calls_[caller];
        if (std::find(callees.begin(), callees.end(), callee) == callees.end()) {
            callees.push_back(callee);
        }
    }
}

ControlLetter* Analyzer::controlLetter(char c) const {
    for (auto it = letters_.rbegin(); it != letters_.rend(); ++it) {
        if ((*it)->letter == c) {
            return *it;
        }
    }
    return nullptr;
}

// ================================================================== final checks

void Analyzer::finish() {
    for (auto& [declared, def] : declarationPairs_) {
        ensureSignature(def);
        std::optional<std::string> why = declarations.signatureDifference(declared, def);
        if (why) {
            error(def->declaration->span, "the heading of " + def->name + " differs from its subroutine-declaration:"
                                          " " + *why + " (3.0)");
        }
        auto h1 = headings_.find(declared);
        auto h2 = headings_.find(def);
        directives.pair(h1 == headings_.end() ? nullptr : h1->second, h2 == headings_.end() ? nullptr : h2->second);
    }
    for (auto& [l, scope] : statementNames_) {
        if (!l->defined && l->role == Role::NONE && !l->ref) {
            error(l->declaration->span, "the statement name " + l->name + " is neither a formal input parameter nor"
                    " used in a label in the scope of its declaration, nor declared in a REF specification (2.3)");
        }
    }
    for (auto& [d, scope] : inlines_) {
        for (const Name* n : d->names) {
            Symbol* sym = scope->lookup(n->key());
            auto* sub = symAs<SubroutineSymbol>(sym);
            if (sub == nullptr) {
                error(n->span, n->text + (sym == nullptr ? " is not declared" : " is not a subroutine name") + " (3.4)");
                continue;
            }
            if (sub->role != Role::NONE) {
                error(n->span, "the formal parameter " + n->text + " cannot be declared inline (3.4)");
                continue;
            }
            if (sub->definition == nullptr) {
                error(n->span, "the definition of " + n->text + " is in another module, so it cannot be declared"
                                                                " inline (3.4)");
                continue;
            }
            sub->isInline = true;
            if (!sub->definition->body->subroutines.empty()) {
                error(n->span, "an inline subroutine may not contain nested subroutine definitions (3.4)");
            }
        }
    }
    for (auto& [d, scope] : inlines_) {
        for (const Name* n : d->names) {
            auto* sub = symAs<SubroutineSymbol>(scope->lookup(n->key()));
            std::set<SubroutineSymbol*> seen;
            if (sub != nullptr && sub->isInline && reachesInline(sub, sub, seen)) {
                error(n->span, "the inline subroutine " + n->text + " would be invoked inline while it is already"
                                                                    " being expanded inline (3.4)");
            }
        }
    }
    directives.check();
    overlays.checkOverlaps();
    presetOverlaps.check();
}

bool Analyzer::reachesInline(SubroutineSymbol* from, SubroutineSymbol* target, std::set<SubroutineSymbol*>& seen) {
    auto it = calls_.find(from);
    if (it == calls_.end()) {
        return false;
    }
    for (SubroutineSymbol* callee : it->second) {
        if (callee == target) {
            return true;
        }
        if (callee->isInline && seen.insert(callee).second && reachesInline(callee, target, seen)) {
            return true;
        }
    }
    return false;
}

}  // namespace j73
