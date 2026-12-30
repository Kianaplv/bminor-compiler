#include "bminor/semantic.h"

#include <algorithm>
#include <functional>

namespace bminor {

namespace {

constexpr std::size_t kEnd = static_cast<std::size_t>(-1);

// ------------------------------------------------------------------ helpers

std::string plural(std::size_t n, const char* word) {
    return std::to_string(n) + " " + word + (n == 1 ? "" : "s");
}

std::string article(const Symbol& s) {
    switch (s.kind) {
        case SymbolKind::Function: return "function";
        case SymbolKind::Parameter: return "parameter";
        case SymbolKind::Variable: return s.isGlobal() ? "global variable" : "local variable";
    }
    return "symbol";
}

// Optimal-string-alignment distance: insert, delete, substitute, swap neighbours.
std::size_t editDistance(const std::string& a, const std::string& b) {
    const std::size_t n = a.size(), m = b.size();
    std::vector<std::vector<std::size_t>> d(n + 1, std::vector<std::size_t>(m + 1));
    for (std::size_t i = 0; i <= n; ++i) d[i][0] = i;
    for (std::size_t j = 0; j <= m; ++j) d[0][j] = j;
    for (std::size_t i = 1; i <= n; ++i) {
        for (std::size_t j = 1; j <= m; ++j) {
            std::size_t cost = a[i - 1] == b[j - 1] ? 0 : 1;
            d[i][j] = std::min({d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + cost});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1])
                d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + 1);
        }
    }
    return d[n][m];
}

bool isConstantExpr(const Expr* e) {
    if (!e) return false;
    if (dynamic_cast<const IntLiteral*>(e) || dynamic_cast<const CharLiteral*>(e) ||
        dynamic_cast<const StringLiteral*>(e) || dynamic_cast<const BoolLiteral*>(e))
        return true;
    if (auto* u = dynamic_cast<const UnaryExpr*>(e))
        return u->op == "-" && dynamic_cast<const IntLiteral*>(u->operand.get());
    if (auto* l = dynamic_cast<const InitList*>(e)) {
        for (const auto& el : l->elements)
            if (!isConstantExpr(el.get())) return false;
        return true;
    }
    return false;
}

// Value of an integer constant expression (literal or -literal).
bool constIntValue(const Expr* e, long long& out) {
    if (auto* i = dynamic_cast<const IntLiteral*>(e)) { out = i->value; return true; }
    if (auto* u = dynamic_cast<const UnaryExpr*>(e)) {
        if (u->op == "-") {
            if (auto* i = dynamic_cast<const IntLiteral*>(u->operand.get())) { out = -i->value; return true; }
        }
    }
    return false;
}

bool isBoolTrue(const Expr* e) {
    auto* b = dynamic_cast<const BoolLiteral*>(e);
    return b && b->value;
}

// ----------------------------------------------------------------- analyzer

class Analyzer {
public:
    Analyzer(SemanticResult& r, const std::string& src, DiagnosticEngine& d, const SemanticOptions& o)
        : r_(r), t_(r.table), src_(src), d_(d), opt_(o), cur_(r.table.global()) {}

    void run(const Program& p) {
        // ---- pass 1: declaration scan of the global scope
        for (const auto& d : p.decls) {
            if (auto* f = dynamic_cast<const FuncDecl*>(d.get())) declareFunction(*f);
            else if (auto* v = dynamic_cast<const VarDecl*>(d.get())) declareGlobalVar(*v);
        }
        // ---- pass 2: resolution + type checking, in source order
        for (const auto& d : p.decls) {
            if (auto* f = dynamic_cast<const FuncDecl*>(d.get())) {
                if (f->body) checkFunctionBody(*f);
            } else if (auto* v = dynamic_cast<const VarDecl*>(d.get())) {
                if (v->init) checkGlobalInitializer(*v);
            }
        }
        checkMain();
        reportUnused();
        // references in source order (a for-loop step is checked after the body);
        // the access kinds are permuted together with their locations
        for (const auto& sym : t_.symbols()) {
            std::vector<std::size_t> idx(sym->references.size());
            for (std::size_t i = 0; i < idx.size(); ++i) idx[i] = i;
            std::stable_sort(idx.begin(), idx.end(), [&](std::size_t x, std::size_t y) {
                return sym->references[x].offset < sym->references[y].offset;
            });
            std::vector<SourceLoc> locs;
            std::vector<RefKind> kinds;
            for (std::size_t i : idx) {
                locs.push_back(sym->references[i]);
                kinds.push_back(sym->referenceKinds[i]);
            }
            sym->references = std::move(locs);
            sym->referenceKinds = std::move(kinds);
        }
    }

private:
    // Definite-initialization state: the local variables that have a value on every
    // path reaching the current point. `unreachable` marks code after a return.
    struct Flow {
        std::unordered_set<const Symbol*> init;
        bool unreachable = false;
    };

    static Flow merge(const Flow& a, const Flow& b) {
        if (a.unreachable) return b;
        if (b.unreachable) return a;
        Flow out;
        for (const Symbol* s : a.init)
            if (b.init.count(s)) out.init.insert(s);
        return out;
    }

    // ------------------------------------------------------------ diagnostics

    std::size_t lengthOf(std::size_t begin, std::size_t end) const {
        if (end == kEnd || end <= begin || begin >= src_.size()) return 1;
        end = std::min(end, src_.size());
        return static_cast<std::size_t>(utf8Length(src_.substr(begin, end - begin)));
    }
    std::size_t lengthOf(const Node& n) const { return lengthOf(n.loc.offset, n.endOffset); }

    Diagnostic& diag(Severity sev, const SourceLoc& loc, std::size_t len, const char* code,
                     const std::string& msg) {
        return d_.report(DiagKind::Semantic, sev, loc, len, code, msg);
    }
    Diagnostic& error(const Node& at, const char* code, const std::string& msg) {
        return diag(Severity::Error, at.loc, lengthOf(at), code, msg);
    }
    Diagnostic& errorAtName(const SourceLoc& loc, const std::string& name, const char* code,
                            const std::string& msg) {
        return diag(Severity::Error, loc, name.size(), code, msg);
    }
    static void note(Diagnostic& d, const SourceLoc& loc, const std::string& msg) {
        d.notes.push_back(DiagNote{loc, msg});
    }

    // ------------------------------------------------------------------ types

    enum class TypeCtx { Variable, Parameter, Return, Element };

    // Converts a TypeNode into a Type, enforcing the rules that depend on where the
    // type is written (void only as a return type, arrays not returnable, sizes).
    TypePtr typeFrom(const TypeNode* n, TypeCtx ctx) {
        if (!n) return Type::error();
        switch (n->kind) {
            case TypeNode::Kind::Integer: return Type::integer();
            case TypeNode::Kind::Boolean: return Type::boolean();
            case TypeNode::Kind::Char: return Type::character();
            case TypeNode::Kind::String: return Type::string();
            case TypeNode::Kind::Void:
                if (ctx != TypeCtx::Return) {
                    error(*n, "invalid-type", "'void' can only be used as a function return type");
                    return Type::error();
                }
                return Type::voidType();
            case TypeNode::Kind::Array: break;
        }
        if (ctx == TypeCtx::Return) {
            error(*n, "invalid-return-type",
                  "a function cannot return an array; the return type must be integer, boolean, "
                  "char, string or void");
            return Type::error();
        }
        TypePtr elem = typeFrom(n->element.get(), TypeCtx::Element);
        long long size = -1;
        if (n->size) {
            long long v = 0;
            if (constIntValue(n->size.get(), v)) {
                if (v <= 0) {
                    error(*n->size, "invalid-array-size",
                          "array size must be a positive integer, got " + std::to_string(v));
                    return Type::array(elem, -1);
                }
                size = v;
            } else {
                TypePtr st = checkExpr(n->size.get());   // still resolve the names it uses
                if (!st->isError() && !st->is(Type::Kind::Integer)) {
                    error(*n->size, "invalid-array-size",
                          "array size must be an integer constant, got an expression of type " + st->str());
                } else {
                    error(*n->size, "invalid-array-size",
                          "array size must be an integer constant (B-Minor arrays have a fixed size)");
                }
                return Type::array(elem, -1);
            }
        } else if (ctx == TypeCtx::Element) {
            error(*n, "invalid-array-size", "the element type of an array must have a size, e.g. array [3] integer");
        }
        return Type::array(elem, size);
    }

    TypePtr functionType(const FuncDecl& f) {
        TypePtr ret = typeFrom(f.returnType.get(), TypeCtx::Return);
        std::vector<TypePtr> params;
        for (const auto& p : f.params) params.push_back(typeFrom(p->declType.get(), TypeCtx::Parameter));
        return Type::function(ret, std::move(params));
    }

    // Declared type of a variable; an unsized array takes its size from the initializer list.
    TypePtr variableType(const VarDecl& v) {
        TypePtr t = typeFrom(v.declType.get(), TypeCtx::Variable);
        if (t->is(Type::Kind::Array) && t->size < 0 && v.declType && !v.declType->size) {
            if (auto* list = dynamic_cast<const InitList*>(v.init.get())) {
                if (!list->elements.empty())
                    return Type::array(t->element, static_cast<long long>(list->elements.size()));
            }
            error(*v.declType, "invalid-array-size",
                  "array '" + v.name + "' needs a size (only parameters may be declared as 'array []')");
        }
        return t;
    }

    // ------------------------------------------------------- pass 1 (globals)

    std::string paramName(const FuncDecl& f, std::size_t i) const {
        return i < f.params.size() ? f.params[i]->name : std::string();
    }

    void declareFunction(const FuncDecl& f) {
        if (f.name.empty()) return;
        TypePtr ft = functionType(f);
        fnType_[&f] = ft;

        // duplicate parameter names in a prototype (definitions are checked when their
        // function scope is built in pass 2)
        if (!f.body) {
            std::unordered_map<std::string, const Param*> seen;
            for (const auto& p : f.params) {
                if (p->name.empty()) continue;
                auto [it, fresh] = seen.emplace(p->name, p.get());
                if (!fresh) {
                    Diagnostic& d = errorAtName(p->nameLoc, p->name, "duplicate-declaration",
                                                "parameter '" + p->name + "' is declared twice in '" + f.name + "'");
                    note(d, it->second->nameLoc, "first declared here");
                }
            }
        }

        Scope* g = t_.global();
        Symbol* prev = g->lookupLocal(f.name);
        if (!prev) {
            auto s = std::make_unique<Symbol>();
            s->name = f.name;
            s->kind = SymbolKind::Function;
            s->type = ft;
            s->definitionLoc = f.nameLoc;
            s->isInitialized = true;
            s->declNode = &f;
            for (const auto& p : f.params) s->paramNames.push_back(p->name);
            if (f.body) { s->hasBody = true; s->bodyLoc = f.nameLoc; }
            else s->prototypeLocs.push_back(f.nameLoc);
            Symbol* sym = t_.declare(g, std::move(s));
            r_.symbolAt[f.nameLoc.offset] = sym;
            fnSym_[&f] = sym;
            return;
        }
        if (prev->kind != SymbolKind::Function) {
            Diagnostic& d = errorAtName(f.nameLoc, f.name, "duplicate-declaration",
                                        "'" + f.name + "' is already declared as a " + article(*prev) +
                                            " in the global scope");
            note(d, prev->definitionLoc, "previous declaration of '" + f.name + "' is here");
            fnSym_[&f] = nullptr;
            return;
        }
        if (!ft->containsError() && !prev->type->containsError() && !typeEquals(*ft, *prev->type)) {
            Diagnostic& d = errorAtName(f.nameLoc, f.name, "conflicting-declaration",
                                        "conflicting types for function '" + f.name + "': " + ft->signature() +
                                            " does not match the earlier declaration " + prev->type->signature());
            note(d, prev->definitionLoc, "previous declaration of '" + f.name + "' is here");
            fnSym_[&f] = nullptr;
            return;
        }
        if (f.body && prev->hasBody) {
            Diagnostic& d = errorAtName(f.nameLoc, f.name, "redefinition",
                                        "function '" + f.name + "' is already defined");
            note(d, prev->bodyLoc, "previous definition is here");
            fnSym_[&f] = nullptr;
            return;
        }
        // A compatible prototype/definition pair: merge into one symbol.
        r_.symbolAt[f.nameLoc.offset] = prev;
        fnSym_[&f] = prev;
        if (f.body) {
            prev->hasBody = true;
            prev->bodyLoc = f.nameLoc;
            prev->paramNames.clear();
            for (const auto& p : f.params) prev->paramNames.push_back(p->name);
        } else {
            prev->prototypeLocs.push_back(f.nameLoc);
        }
    }

    void declareGlobalVar(const VarDecl& v) {
        if (v.name.empty()) return;
        TypePtr t = variableType(v);
        Scope* g = t_.global();
        if (Symbol* prev = g->lookupLocal(v.name)) {
            Diagnostic& d = errorAtName(v.nameLoc, v.name, "duplicate-declaration",
                                        "'" + v.name + "' is already declared as a " + article(*prev) +
                                            " in the global scope");
            note(d, prev->definitionLoc, "previous declaration of '" + v.name + "' is here");
            varType_[&v] = t;
            return;
        }
        auto s = std::make_unique<Symbol>();
        s->name = v.name;
        s->kind = SymbolKind::Variable;
        s->type = t;
        s->definitionLoc = v.nameLoc;
        s->isInitialized = true;   // globals are zero-initialized when no initializer is given
        s->declNode = &v;
        Symbol* sym = t_.declare(g, std::move(s));
        r_.symbolAt[v.nameLoc.offset] = sym;
        varType_[&v] = t;
    }

    // ------------------------------------------------------------- pass 2

    template <class F>
    void inScope(Scope::Kind kind, const std::string& label, std::size_t begin, std::size_t end, F body) {
        Scope* saved = cur_;
        cur_ = t_.openScope(cur_, kind, label, begin, end);
        body();
        cur_ = saved;
    }

    void checkGlobalInitializer(const VarDecl& v) {
        if (!isConstantExpr(v.init.get())) {
            error(*v.init, "non-constant-initializer",
                  "global variable '" + v.name + "' must be initialized with a constant value");
        }
        checkInitializer(v, varType_[&v]);
    }

    void checkFunctionBody(const FuncDecl& f) {
        TypePtr ft = fnType_[&f];
        Symbol* fsym = fnSym_[&f];
        curRet_ = ft->ret;
        curFnName_ = f.name;
        flow_ = Flow{};
        undefinedReported_.clear();
        forwardReported_.clear();

        Scope* saved = cur_;
        cur_ = t_.openScope(t_.global(), Scope::Kind::Function, f.name, f.loc.offset, f.endOffset);
        cur_->function = fsym;

        for (std::size_t i = 0; i < f.params.size(); ++i) {
            const Param& p = *f.params[i];
            if (p.name.empty()) continue;
            TypePtr pt = i < ft->params.size() ? ft->params[i] : Type::error();
            if (Symbol* prev = cur_->lookupLocal(p.name)) {
                Diagnostic& d = errorAtName(p.nameLoc, p.name, "duplicate-declaration",
                                            "parameter '" + p.name + "' is declared twice in '" + f.name + "'");
                note(d, prev->definitionLoc, "first declared here");
                r_.symbolAt[p.nameLoc.offset] = prev;
                continue;
            }
            warnIfShadowing(p.name, p.nameLoc, "parameter");
            auto s = std::make_unique<Symbol>();
            s->name = p.name;
            s->kind = SymbolKind::Parameter;
            s->type = pt;
            s->definitionLoc = p.nameLoc;
            s->isInitialized = true;
            s->declNode = &p;
            Symbol* sym = t_.declare(cur_, std::move(s));
            r_.symbolAt[p.nameLoc.offset] = sym;
        }

        // The body's top-level block shares the function scope with the parameters
        // (as in C), so `x: integer;` next to a parameter `x` is a redeclaration.
        for (const auto& st : f.body->stmts) checkStmt(st.get());

        if (!flow_.unreachable && !curRet_->isError() && !curRet_->is(Type::Kind::Void)) {
            diag(Severity::Warning, f.nameLoc, f.name.size(), "missing-return",
                 "control may reach the end of non-void function '" + f.name +
                     "' without returning a value of type " + curRet_->str());
        }
        cur_ = saved;
    }

    void checkMain() {
        Symbol* m = t_.global()->lookupLocal("main");
        if (!m || m->kind != SymbolKind::Function || !m->type || m->type->containsError()) return;
        const SourceLoc& at = m->hasBody ? m->bodyLoc : m->definitionLoc;
        if (!m->type->ret->is(Type::Kind::Integer)) {
            errorAtName(at, "main", "main-signature",
                        "'main' must return integer, but it is declared to return " + m->type->ret->str());
        }
        const auto& ps = m->type->params;
        bool argcArgv = ps.size() == 2 && ps[0]->is(Type::Kind::Integer) && ps[1]->is(Type::Kind::Array) &&
                        ps[1]->element->is(Type::Kind::String);
        if (!ps.empty() && !argcArgv) {
            diag(Severity::Warning, at, 4, "main-signature",
                 "'main' should take no parameters or (argc: integer, argv: array [] string)");
        }
    }

    void reportUnused() {
        for (const auto& s : t_.symbols()) {
            if (s->isUsed || s->kind == SymbolKind::Function || s->name.empty()) continue;
            if (s->kind == SymbolKind::Parameter) {
                diag(Severity::Info, s->definitionLoc, s->name.size(), "unused-parameter",
                     "parameter '" + s->name + "' is never used");
            } else {
                diag(Severity::Info, s->definitionLoc, s->name.size(), "unused-variable",
                     std::string(s->isGlobal() ? "global " : "") + "variable '" + s->name +
                         "' is declared but never used");
            }
        }
    }

    // A name declared in an inner scope that hides a visible declaration further out.
    void warnIfShadowing(const std::string& name, const SourceLoc& at, const char* what) {
        Symbol* outer = lookupVisible(cur_->parent, name, at.offset);
        if (!outer) return;
        Diagnostic& d = diag(Severity::Warning, at, name.size(), "shadowed-declaration",
                             std::string(what) + " '" + name + "' shadows the " + article(*outer) + " '" + name +
                                 "' declared in an outer scope");
        note(d, outer->definitionLoc, "shadowed declaration is here");
    }

    // Scope-chain lookup that ignores globals declared after `offset`
    // (they are not visible yet, see the forward-reference rule).
    Symbol* lookupVisible(const Scope* from, const std::string& name, std::size_t offset) const {
        Symbol* s = t_.lookup(from, name);
        if (s && s->isGlobal() && s->definitionLoc.offset > offset &&
            !(s->kind == SymbolKind::Function && opt_.allowForwardCalls))
            return nullptr;
        return s;
    }

    // ------------------------------------------------------------ statements

    void checkStmt(const Stmt* s) {
        if (!s) return;
        if (auto* b = dynamic_cast<const Block*>(s)) {
            inScope(Scope::Kind::Block, "block", b->loc.offset, b->endOffset, [&] {
                for (const auto& st : b->stmts) checkStmt(st.get());
            });
        } else if (auto* v = dynamic_cast<const VarDecl*>(s)) {
            checkLocalVar(*v);
        } else if (auto* f = dynamic_cast<const FuncDecl*>(s)) {
            errorAtName(f->nameLoc, f->name, "nested-function",
                        "function '" + f->name + "' cannot be declared inside function '" + curFnName_ +
                            "'; functions may only be declared at the top level");
        } else if (auto* i = dynamic_cast<const IfStmt*>(s)) {
            checkCondition(i->cond.get(), "if");
            Flow before = flow_;
            checkBranch(i->thenBranch.get(), "if-true branch");
            Flow afterThen = flow_;
            flow_ = before;
            if (i->elseBranch) checkBranch(i->elseBranch.get(), "if-false branch");
            flow_ = merge(afterThen, flow_);
        } else if (auto* w = dynamic_cast<const WhileStmt*>(s)) {
            checkCondition(w->cond.get(), "while");
            Flow afterCond = flow_;
            checkBranch(w->body.get(), "while body");
            flow_ = afterCond;   // the body may run zero times
            if (isBoolTrue(w->cond.get())) flow_.unreachable = true;   // B-Minor has no 'break'
        } else if (auto* fo = dynamic_cast<const ForStmt*>(s)) {
            if (fo->init) checkExpr(fo->init.get());
            if (fo->cond) checkCondition(fo->cond.get(), "for");
            Flow afterCond = flow_;
            checkBranch(fo->body.get(), "for body");
            if (fo->step) checkExpr(fo->step.get());
            flow_ = afterCond;
            if (!fo->cond || isBoolTrue(fo->cond.get())) flow_.unreachable = true;
        } else if (auto* p = dynamic_cast<const PrintStmt*>(s)) {
            for (const auto& a : p->args) {
                TypePtr t = checkExpr(a.get());
                if (t->isError() || t->isAtomic()) continue;
                error(*a, "invalid-print-argument",
                      t->is(Type::Kind::Void) ? std::string("cannot print the result of a void function")
                                              : "cannot print a value of type " + t->str() +
                                                    " (print accepts integer, boolean, char and string)");
            }
        } else if (auto* r = dynamic_cast<const ReturnStmt*>(s)) {
            checkReturn(*r);
        } else if (auto* e = dynamic_cast<const ExprStmt*>(s)) {
            checkExpr(e->expr.get());
        }
        // ErrorStmt: already reported by the parser.
    }

    // if/else branches and loop bodies get their own scope, even for a single statement.
    void checkBranch(const Stmt* s, const char* label) {
        if (!s) return;
        if (auto* b = dynamic_cast<const Block*>(s)) {
            inScope(Scope::Kind::Block, label, b->loc.offset, b->endOffset, [&] {
                for (const auto& st : b->stmts) checkStmt(st.get());
            });
        } else {
            inScope(Scope::Kind::Block, label, s->loc.offset, s->endOffset, [&] { checkStmt(s); });
        }
    }

    void checkCondition(const Expr* e, const char* what) {
        if (!e) return;
        TypePtr t = checkExpr(e);
        if (!t->isError() && !t->is(Type::Kind::Boolean)) {
            error(*e, "condition-not-boolean",
                  std::string("the condition of '") + what + "' must be boolean, but it has type " + t->str());
        }
    }

    void checkReturn(const ReturnStmt& r) {
        if (r.value) {
            TypePtr t = checkExpr(r.value.get());
            if (curRet_->is(Type::Kind::Void)) {
                error(*r.value, "return-type-mismatch",
                      "void function '" + curFnName_ + "' should not return a value");
            } else if (!t->isError() && !curRet_->isError() && !typeEquals(*t, *curRet_)) {
                error(*r.value, "return-type-mismatch",
                      "function '" + curFnName_ + "' must return " + curRet_->str() + ", but this returns " +
                          t->str());
            }
        } else if (!curRet_->isError() && !curRet_->is(Type::Kind::Void)) {
            error(r, "return-type-mismatch",
                  "non-void function '" + curFnName_ + "' must return a value of type " + curRet_->str());
        }
        flow_.unreachable = true;
    }

    void checkLocalVar(const VarDecl& v) {
        TypePtr t = variableType(v);
        // The initializer is checked BEFORE the name is bound, so `x: integer = x;`
        // refers to an outer `x` (the same order as the textbook's decl_resolve).
        if (v.init) checkInitializer(v, t);
        if (v.name.empty()) return;

        if (Symbol* prev = cur_->lookupLocal(v.name)) {
            Diagnostic& d = errorAtName(v.nameLoc, v.name, "duplicate-declaration",
                                        "'" + v.name + "' is already declared in this scope (as a " +
                                            article(*prev) + ")");
            note(d, prev->definitionLoc, "previous declaration of '" + v.name + "' is here");
            r_.symbolAt[v.nameLoc.offset] = prev;
            return;
        }
        warnIfShadowing(v.name, v.nameLoc, "variable");
        auto s = std::make_unique<Symbol>();
        s->name = v.name;
        s->kind = SymbolKind::Variable;
        s->type = t;
        s->definitionLoc = v.nameLoc;
        s->declNode = &v;
        // Arrays are zero-filled when declared without a value (B-Minor spec).
        s->isInitialized = v.init != nullptr || t->is(Type::Kind::Array);
        Symbol* sym = t_.declare(cur_, std::move(s));
        r_.symbolAt[v.nameLoc.offset] = sym;
        if (sym->isInitialized) flow_.init.insert(sym);
    }

    void checkInitializer(const VarDecl& v, const TypePtr& declared) {
        const Expr* init = v.init.get();
        if (auto* list = dynamic_cast<const InitList*>(init)) {
            if (!declared->isError() && !declared->is(Type::Kind::Array)) {
                error(*list, "initializer-mismatch",
                      "'" + v.name + "' has type " + declared->str() +
                          "; a {...} initializer list can only initialize an array");
                resolveListNames(list);
                return;
            }
            checkList(list, declared);
            return;
        }
        TypePtr t = checkExpr(init);
        if (t->isError() || declared->isError()) return;
        if (declared->is(Type::Kind::Array)) {
            error(*init, "initializer-mismatch",
                  "array '" + v.name + "' must be initialized with a list such as {1, 2, 3}, not a value of type " +
                      t->str());
        } else if (!typeEquals(*t, *declared)) {
            error(*init, "type-mismatch",
                  "cannot initialize '" + v.name + "' of type " + declared->str() + " with a value of type " +
                      t->str());
        }
    }

    void resolveListNames(const InitList* list) {
        for (const auto& e : list->elements) {
            if (auto* inner = dynamic_cast<const InitList*>(e.get())) resolveListNames(inner);
            else checkExpr(e.get());
        }
    }

    void checkList(const InitList* list, const TypePtr& arr) {
        list->type = arr;
        if (arr->isError()) { resolveListNames(list); return; }
        if (arr->size >= 0 && static_cast<long long>(list->elements.size()) > arr->size) {
            error(*list, "initializer-mismatch",
                  "too many initializers for " + arr->str() + ": " + plural(list->elements.size(), "element") +
                      " given");
        }
        const TypePtr& elem = arr->element;
        for (const auto& e : list->elements) {
            auto* inner = dynamic_cast<const InitList*>(e.get());
            if (elem->is(Type::Kind::Array)) {
                if (inner) {
                    checkList(inner, elem);
                } else {
                    TypePtr t = checkExpr(e.get());
                    if (!t->isError())
                        error(*e, "initializer-mismatch",
                              "expected a nested list {...} for an element of type " + elem->str() + ", got " + t->str());
                }
            } else if (inner) {
                error(*inner, "initializer-mismatch",
                      "unexpected nested list: the elements of this array have type " + elem->str());
                resolveListNames(inner);
            } else {
                TypePtr t = checkExpr(e.get());
                if (!t->isError() && !elem->isError() && !typeEquals(*t, *elem)) {
                    error(*e, "type-mismatch",
                          "array element must be of type " + elem->str() + ", but got " + t->str());
                }
            }
        }
    }

    // ----------------------------------------------------------- expressions

    // Binds an identifier to its declaration (records the reference and how it
    // accesses the symbol). Reports undefined names and uses that come before the
    // declaration.
    Symbol* resolve(const Identifier& id, RefKind kind = RefKind::Read) {
        Symbol* sym = t_.lookup(cur_, id.name);
        if (!sym) {
            r_.undefinedAt.insert(id.loc.offset);
            if (undefinedReported_.insert(id.name).second) {
                std::string msg = "use of undeclared identifier '" + id.name + "'";
                std::string hint = suggestion(id.name, id.loc.offset);
                if (!hint.empty()) msg += "; did you mean '" + hint + "'?";
                diag(Severity::Error, id.loc, id.name.size(), "undefined-symbol", msg);
            }
            return nullptr;
        }
        if (sym->isGlobal() && sym->definitionLoc.offset > id.loc.offset) {
            bool fn = sym->kind == SymbolKind::Function;
            if (!(fn && opt_.allowForwardCalls) && forwardReported_.insert(id.name).second) {
                Diagnostic& d = diag(Severity::Error, id.loc, id.name.size(), "use-before-declaration",
                                     fn ? "function '" + id.name + "' is used before its declaration; declare a "
                                                                   "prototype above this point"
                                        : "global variable '" + id.name + "' is used before its declaration");
                note(d, sym->definitionLoc, "'" + id.name + "' is declared here");
            }
        }
        sym->references.push_back(id.loc);
        sym->referenceKinds.push_back(kind);
        r_.symbolAt[id.loc.offset] = sym;
        id.type = sym->type;
        return sym;
    }

    // Closest visible name (edit distance) for "did you mean ...?".
    std::string suggestion(const std::string& name, std::size_t offset) const {
        std::string best;
        if (name.size() < 3) return best;   // too short for a meaningful suggestion
        std::size_t bestDist = std::max<std::size_t>(1, name.size() / 3) + 1;
        for (const Scope* s = cur_; s; s = s->parent) {
            for (const Symbol* sym : s->symbols) {
                if (lookupVisible(cur_, sym->name, offset) != sym) continue;
                std::size_t dist = editDistance(name, sym->name);
                if (dist < bestDist) { bestDist = dist; best = sym->name; }
            }
        }
        return best;
    }

    void markRead(Symbol* sym, const Identifier& id) {
        sym->isUsed = true;
        if (sym->kind != SymbolKind::Variable || sym->isGlobal() || flow_.unreachable) return;
        if (flow_.init.count(sym) || warnedUninit_.count(sym)) return;
        warnedUninit_.insert(sym);
        Diagnostic& d = diag(Severity::Warning, id.loc, id.name.size(), "use-before-init",
                             "variable '" + id.name + "' is used before it has been assigned a value");
        note(d, sym->definitionLoc, "'" + id.name + "' is declared here without an initializer");
    }

    void markWritten(Symbol* sym) {
        sym->isInitialized = true;
        flow_.init.insert(sym);
    }

    TypePtr checkExpr(const Expr* e) {
        if (!e) return Type::error();
        TypePtr t = computeType(e);
        e->type = t;
        return t;
    }

    TypePtr computeType(const Expr* e) {
        if (dynamic_cast<const IntLiteral*>(e)) return Type::integer();
        if (dynamic_cast<const BoolLiteral*>(e)) return Type::boolean();
        if (dynamic_cast<const CharLiteral*>(e)) return Type::character();
        if (dynamic_cast<const StringLiteral*>(e)) return Type::string();
        if (auto* id = dynamic_cast<const Identifier*>(e)) return checkIdentifier(*id);
        if (auto* b = dynamic_cast<const BinaryExpr*>(e)) return checkBinary(*b);
        if (auto* u = dynamic_cast<const UnaryExpr*>(e)) return checkUnary(*u);
        if (auto* p = dynamic_cast<const PostfixExpr*>(e)) return checkPostfix(*p);
        if (auto* a = dynamic_cast<const AssignExpr*>(e)) return checkAssign(*a);
        if (auto* c = dynamic_cast<const CallExpr*>(e)) return checkCall(*c);
        if (auto* x = dynamic_cast<const IndexExpr*>(e)) return checkIndex(*x);
        if (auto* l = dynamic_cast<const InitList*>(e)) {
            error(*l, "initializer-mismatch", "a {...} list can only be used to initialize an array declaration");
            resolveListNames(l);
            return Type::error();
        }
        return Type::error();   // ErrorExpr
    }

    TypePtr checkIdentifier(const Identifier& id) {
        Symbol* sym = resolve(id);
        if (!sym) return Type::error();
        if (sym->kind == SymbolKind::Function) {
            sym->isUsed = true;
            errorAtName(id.loc, id.name, "function-as-value",
                        "function '" + id.name + "' cannot be used as a value; call it with " + id.name + "(...)");
            return Type::error();
        }
        markRead(sym, id);
        return sym->type;
    }

    static bool isArithmetic(const std::string& op) {
        return op == "+" || op == "-" || op == "*" || op == "/" || op == "%" || op == "^";
    }
    static bool isOrdering(const std::string& op) {
        return op == "<" || op == "<=" || op == ">" || op == ">=";
    }

    TypePtr checkBinary(const BinaryExpr& b) {
        TypePtr l = checkExpr(b.lhs.get());
        TypePtr r = checkExpr(b.rhs.get());
        bool known = !l->isError() && !r->isError();
        const std::string both = l->str() + " and " + r->str();
        // When an operand is wrong the result type becomes Error, so that the
        // enclosing expression/statement does not report the same mistake again.
        if (isArithmetic(b.op)) {
            if (known && !(l->is(Type::Kind::Integer) && r->is(Type::Kind::Integer))) {
                error(b, "invalid-operand",
                      "arithmetic operator '" + b.op + "' requires integer operands, but got " + both);
                return Type::error();
            }
            return Type::integer();
        }
        if (isOrdering(b.op)) {
            if (known && !(l->is(Type::Kind::Integer) && r->is(Type::Kind::Integer))) {
                error(b, "invalid-operand",
                      "comparison operator '" + b.op + "' can only compare integers, but got " + both);
                return Type::error();
            }
            return Type::boolean();
        }
        if (b.op == "==" || b.op == "!=") {
            if (known) {
                if (!typeEquals(*l, *r)) {
                    error(b, "invalid-operand",
                          "operator '" + b.op + "' requires operands of the same type, but got " + both);
                    return Type::error();
                }
                if (l->is(Type::Kind::Void) || l->is(Type::Kind::Array) || l->is(Type::Kind::Function)) {
                    error(b, "invalid-operand",
                          "values of type " + l->str() + " cannot be compared with '" + b.op + "'");
                    return Type::error();
                }
            }
            return Type::boolean();
        }
        // && ||
        if (known && !(l->is(Type::Kind::Boolean) && r->is(Type::Kind::Boolean))) {
            error(b, "invalid-operand",
                  "logical operator '" + b.op + "' requires boolean operands, but got " + both);
            return Type::error();
        }
        return Type::boolean();
    }

    TypePtr checkUnary(const UnaryExpr& u) {
        TypePtr t = checkExpr(u.operand.get());
        if (u.op == "-") {
            if (!t->isError() && !t->is(Type::Kind::Integer)) {
                error(u, "invalid-operand", "unary '-' requires an integer operand, but got " + t->str());
                return Type::error();
            }
            return Type::integer();
        }
        if (!t->isError() && !t->is(Type::Kind::Boolean)) {
            error(u, "invalid-operand", "operator '!' requires a boolean operand, but got " + t->str());
            return Type::error();
        }
        return Type::boolean();
    }

    TypePtr checkPostfix(const PostfixExpr& p) {
        TypePtr t = checkExpr(p.operand.get());   // ++/-- read the old value
        const Expr* target = p.operand.get();
        auto* id = dynamic_cast<const Identifier*>(target);
        bool bad = false;
        if (!id && !dynamic_cast<const IndexExpr*>(target)) {
            error(p, "invalid-assignment-target",
                  "operator '" + p.op + "' can only be applied to a variable or an array element");
            bad = true;
        } else if (!t->isError() && !t->is(Type::Kind::Integer)) {
            error(p, "invalid-operand", "operator '" + p.op + "' requires an integer operand, but got " + t->str());
            bad = true;
        }
        if (id) {
            if (Symbol* s = t_.lookup(cur_, id->name)) {
                if (s->kind != SymbolKind::Function) {
                    markWritten(s);
                    // the operand was recorded as a read; ++/-- also writes it
                    if (!s->references.empty() && s->references.back().offset == id->loc.offset)
                        s->referenceKinds.back() = RefKind::ReadWrite;
                }
            }
        }
        return bad || t->isError() ? Type::error() : Type::integer();
    }

    TypePtr checkAssign(const AssignExpr& a) {
        TypePtr target = Type::error();
        Symbol* written = nullptr;
        std::string what;
        if (auto* id = dynamic_cast<const Identifier*>(a.target.get())) {
            Symbol* sym = resolve(*id, RefKind::Write);   // a write, not a read: no use/initialization check
            if (sym) {
                if (sym->kind == SymbolKind::Function) {
                    sym->isUsed = true;
                    errorAtName(id->loc, id->name, "invalid-assignment-target",
                                "cannot assign to function '" + id->name + "'");
                } else {
                    target = sym->type;
                    written = sym;
                    what = "'" + id->name + "' of type " + target->str();
                }
            }
            a.target->type = target;
        } else if (dynamic_cast<const IndexExpr*>(a.target.get())) {
            target = checkExpr(a.target.get());
            what = "an array element of type " + target->str();
        } else {
            checkExpr(a.target.get());   // not an lvalue: the parser already reported it
        }

        TypePtr value = checkExpr(a.value.get());
        if (!target->isError() && !value->isError()) {
            if (target->is(Type::Kind::Array)) {
                error(a, "array-assignment",
                      "arrays cannot be assigned as a whole; assign the elements one by one");
            } else if (!typeEquals(*target, *value)) {
                error(*a.value, "type-mismatch", "cannot assign a value of type " + value->str() + " to " + what);
            }
        }
        if (written) markWritten(written);
        return target;
    }

    TypePtr checkCall(const CallExpr& c) {
        auto checkArgs = [&] {
            std::vector<TypePtr> ts;
            for (const auto& a : c.args) ts.push_back(checkExpr(a.get()));
            return ts;
        };
        auto* id = dynamic_cast<const Identifier*>(c.callee.get());
        if (!id) {
            TypePtr t = checkExpr(c.callee.get());
            if (!t->isError()) error(*c.callee, "not-a-function", "a value of type " + t->str() + " cannot be called");
            checkArgs();
            return Type::error();
        }
        Symbol* fn = resolve(*id, RefKind::Call);
        std::vector<TypePtr> args = checkArgs();
        if (!fn) return Type::error();
        if (fn->kind != SymbolKind::Function) {
            fn->isUsed = true;
            Diagnostic& d = errorAtName(id->loc, id->name, "not-a-function",
                                        "'" + id->name + "' is a " + article(*fn) + " of type " + fn->type->str() +
                                            ", not a function");
            note(d, fn->definitionLoc, "'" + id->name + "' is declared here");
            return Type::error();
        }
        fn->isUsed = true;
        const TypePtr& ft = fn->type;
        if (!ft || !ft->is(Type::Kind::Function)) return Type::error();

        if (args.size() != ft->params.size()) {
            Diagnostic& d = error(c, "wrong-argument-count",
                                  "function '" + fn->name + "' expects " + plural(ft->params.size(), "argument") +
                                      " but " + std::to_string(args.size()) + (args.size() == 1 ? " was" : " were") +
                                      " given");
            note(d, fn->definitionLoc, "'" + fn->name + "' is declared here as " + fn->describe().substr(11));
        }
        std::size_t n = std::min(args.size(), ft->params.size());
        for (std::size_t i = 0; i < n; ++i) {
            const TypePtr& pt = ft->params[i];
            if (args[i]->isError() || pt->containsError()) continue;
            if (!argCompatible(*pt, *args[i])) {
                std::string pname = i < fn->paramNames.size() && !fn->paramNames[i].empty()
                                        ? " ('" + fn->paramNames[i] + "')"
                                        : std::string();
                Diagnostic& d = error(*c.args[i], "argument-type-mismatch",
                                      "argument " + std::to_string(i + 1) + pname + " of '" + fn->name +
                                          "' must be " + pt->str() + ", but got " + args[i]->str());
                note(d, fn->definitionLoc, "'" + fn->name + "' is declared here as " + fn->describe().substr(11));
            }
        }
        return ft->ret;
    }

    TypePtr checkIndex(const IndexExpr& x) {
        TypePtr base = checkExpr(x.base.get());
        TypePtr idx = checkExpr(x.index.get());
        if (!idx->isError() && !idx->is(Type::Kind::Integer)) {
            error(*x.index, "index-not-integer", "an array index must be an integer, but got " + idx->str());
        }
        if (base->isError()) return Type::error();
        if (!base->is(Type::Kind::Array)) {
            error(*x.base, "not-an-array",
                  base->is(Type::Kind::String)
                      ? std::string("a string cannot be indexed; in B-Minor only arrays support [ ]")
                      : "cannot index a value of type " + base->str() + "; it is not an array");
            return Type::error();
        }
        long long v = 0;
        if (base->size >= 0 && constIntValue(x.index.get(), v) && (v < 0 || v >= base->size)) {
            diag(Severity::Warning, x.index->loc, lengthOf(*x.index), "index-out-of-bounds",
                 "index " + std::to_string(v) + " is out of bounds for " + base->str() + " (valid indices: 0.." +
                     std::to_string(base->size - 1) + ")");
        }
        return base->element;
    }

    // ----------------------------------------------------------------- state

    SemanticResult& r_;
    SymbolTable& t_;
    const std::string& src_;
    DiagnosticEngine& d_;
    SemanticOptions opt_;
    Scope* cur_;

    TypePtr curRet_ = Type::error();
    std::string curFnName_;
    Flow flow_;
    std::unordered_set<std::string> undefinedReported_;   // per function: report a missing name once
    std::unordered_set<std::string> forwardReported_;
    std::unordered_set<const Symbol*> warnedUninit_;
    std::unordered_map<const FuncDecl*, TypePtr> fnType_;
    std::unordered_map<const FuncDecl*, Symbol*> fnSym_;
    std::unordered_map<const VarDecl*, TypePtr> varType_;
};

}  // namespace

std::unique_ptr<SemanticResult> analyze(const Program& program, const std::string& source,
                                        DiagnosticEngine& diags, const SemanticOptions& opts) {
    auto result = std::make_unique<SemanticResult>();
    result->allowForwardCalls = opts.allowForwardCalls;
    Analyzer(*result, source, diags, opts).run(program);
    return result;
}

}  // namespace bminor
