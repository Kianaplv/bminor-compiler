#include "bminor/cfg.h"

#include <algorithm>
#include <deque>
#include <sstream>

#include "bminor/diagnostics.h"   // jsonString / jsonLoc

namespace bminor {

const char* edgeKindName(CfgEdge::Kind k) {
    switch (k) {
        case CfgEdge::Kind::Normal: return "";
        case CfgEdge::Kind::True: return "true";
        case CfgEdge::Kind::False: return "false";
        case CfgEdge::Kind::Back: return "back";
        case CfgEdge::Kind::Return: return "return";
    }
    return "?";
}

int Cfg::varIndex(const Symbol* s) const {
    for (std::size_t i = 0; i < vars.size(); ++i)
        if (vars[i] == s) return static_cast<int>(i);
    return -1;
}

std::vector<int> Cfg::successors(int b) const {
    std::vector<int> v;
    for (int e : blocks[static_cast<std::size_t>(b)].out) v.push_back(edges[static_cast<std::size_t>(e)].to);
    return v;
}

std::vector<int> Cfg::predecessors(int b) const {
    std::vector<int> v;
    for (int e : blocks[static_cast<std::size_t>(b)].in) v.push_back(edges[static_cast<std::size_t>(e)].from);
    return v;
}

namespace {

constexpr std::size_t kNoEnd = static_cast<std::size_t>(-1);

bool isBoolTrue(const Expr* e) {
    auto* b = dynamic_cast<const BoolLiteral*>(e);
    return b && b->value;
}

// Source text of [begin, end) with every run of whitespace collapsed to one space.
std::string sourceText(const std::string& src, std::size_t begin, std::size_t end) {
    if (end == kNoEnd || end > src.size()) end = src.size();
    if (begin >= end) return std::string();
    std::string out;
    bool space = false;
    for (std::size_t i = begin; i < end; ++i) {
        char c = src[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            space = !out.empty();
        } else {
            if (space) out += ' ';
            space = false;
            out += c;
        }
    }
    return out;
}

class Builder {
public:
    Builder(Cfg& g, const std::unordered_map<std::size_t, Symbol*>& at, const std::string& src)
        : g_(g), at_(at), src_(src) {}

    void run(const FuncDecl& fn) {
        newBlock(BasicBlock::Kind::Entry, "ENTRY");
        newBlock(BasicBlock::Kind::Exit, "EXIT");
        for (const auto& p : fn.params) {
            if (const Symbol* s = lookup(p->nameLoc.offset)) addVar(s);
        }
        Exits ex{{Cfg::kEntry, CfgEdge::Kind::Normal}};
        if (fn.body) ex = stmts(fn.body->stmts, ex);
        for (const Exit& e : ex) addEdge(e.block, Cfg::kExit, e.kind, /*fallOff=*/true);
        computeReachability();
    }

private:
    struct Exit {
        int block;
        CfgEdge::Kind kind;
    };
    using Exits = std::vector<Exit>;

    // ---------------------------------------------------------------- blocks

    int newBlock(BasicBlock::Kind kind = BasicBlock::Kind::Normal, const std::string& name = "") {
        BasicBlock b;
        b.id = static_cast<int>(g_.blocks.size());
        b.kind = kind;
        b.name = name.empty() ? "B" + std::to_string(++counter_) : name;
        if (kind == BasicBlock::Kind::Normal) {
            b.role = nextRole_;
            nextRole_.clear();
        }
        g_.blocks.push_back(std::move(b));
        return g_.blocks.back().id;
    }

    void addEdge(int from, int to, CfgEdge::Kind kind, bool fallOff = false) {
        CfgEdge e;
        e.from = from;
        e.to = to;
        e.kind = kind;
        e.fallOff = fallOff;
        int idx = static_cast<int>(g_.edges.size());
        g_.edges.push_back(e);
        g_.blocks[static_cast<std::size_t>(from)].out.push_back(idx);
        g_.blocks[static_cast<std::size_t>(to)].in.push_back(idx);
    }

    // A fresh block reached from all pending exits. With no pending exit the
    // block has no predecessor: everything placed in it is unreachable.
    int startBlock(const Exits& in) {
        int b = newBlock();
        if (in.empty()) g_.blocks[static_cast<std::size_t>(b)].deadReason = deadReason_;
        for (const Exit& e : in) addEdge(e.block, b, e.kind);
        return b;
    }

    // The block in which the next straight-line statement goes: the current block
    // if control simply falls into it, otherwise a new one (basic blocks are maximal).
    int blockFor(const Exits& in) {
        if (in.size() == 1 && in[0].kind == CfgEdge::Kind::Normal) {
            const BasicBlock& b = g_.blocks[static_cast<std::size_t>(in[0].block)];
            if (b.kind == BasicBlock::Kind::Normal && b.out.empty()) return b.id;
        }
        return startBlock(in);
    }

    // -------------------------------------------------------------- elements

    const Symbol* lookup(std::size_t offset) const {
        auto it = at_.find(offset);
        return it == at_.end() ? nullptr : it->second;
    }

    static bool isLocal(const Symbol* s) {
        return s && (s->kind == SymbolKind::Variable || s->kind == SymbolKind::Parameter) && !s->isGlobal();
    }

    void addVar(const Symbol* s) {
        if (isLocal(s) && g_.varIndex(s) < 0) g_.vars.push_back(s);
    }

    CfgElement& append(int block, CfgElement::Kind kind, const Node* node, const Stmt* stmt) {
        CfgElement el;
        el.kind = kind;
        el.node = node;
        el.stmt = stmt;
        bool partial = kind == CfgElement::Kind::Condition || kind == CfgElement::Kind::ForInit ||
                       kind == CfgElement::Kind::ForStep;
        const Node* span = partial ? node : static_cast<const Node*>(stmt);
        el.loc = span->loc;
        el.endOffset = span->endOffset;
        el.text = sourceText(src_, span->loc.offset, span->endOffset);
        auto& elems = g_.blocks[static_cast<std::size_t>(block)].elements;
        elems.push_back(std::move(el));
        return elems.back();
    }

    void access(CfgElement& el, const Symbol* s, VarAccess::How how, const SourceLoc& loc, std::size_t len) {
        if (!isLocal(s)) return;
        addVar(s);
        VarAccess a;
        a.var = s;
        a.how = how;
        a.loc = loc;
        a.length = len;
        el.accesses.push_back(a);
    }

    // Records the variable reads/writes and the calls of an expression in evaluation order.
    void walk(CfgElement& el, const Expr* e) {
        if (!e) return;
        if (auto* id = dynamic_cast<const Identifier*>(e)) {
            access(el, lookup(id->loc.offset), VarAccess::How::Read, id->loc, id->name.size());
        } else if (auto* b = dynamic_cast<const BinaryExpr*>(e)) {
            walk(el, b->lhs.get());
            walk(el, b->rhs.get());
        } else if (auto* u = dynamic_cast<const UnaryExpr*>(e)) {
            walk(el, u->operand.get());
        } else if (auto* p = dynamic_cast<const PostfixExpr*>(e)) {
            if (auto* id = dynamic_cast<const Identifier*>(p->operand.get())) {
                const Symbol* s = lookup(id->loc.offset);
                access(el, s, VarAccess::How::Read, id->loc, id->name.size());
                access(el, s, VarAccess::How::Increment, id->loc, id->name.size());
            } else {
                walk(el, p->operand.get());   // a[i]++ reads a and i; arrays are never "killed"
            }
        } else if (auto* a = dynamic_cast<const AssignExpr*>(e)) {
            if (auto* id = dynamic_cast<const Identifier*>(a->target.get())) {
                walk(el, a->value.get());
                access(el, lookup(id->loc.offset), VarAccess::How::Write, id->loc, id->name.size());
            } else {
                walk(el, a->target.get());    // a[i] = v: uses a and i
                walk(el, a->value.get());
            }
        } else if (auto* c = dynamic_cast<const CallExpr*>(e)) {
            for (const auto& arg : c->args) walk(el, arg.get());
            if (auto* id = dynamic_cast<const Identifier*>(c->callee.get())) {
                CfgCall call;
                const Symbol* s = lookup(id->loc.offset);
                call.callee = s && s->kind == SymbolKind::Function ? s : nullptr;
                call.name = id->name;
                call.loc = id->loc;
                el.calls.push_back(call);
            } else {
                walk(el, c->callee.get());
            }
        } else if (auto* x = dynamic_cast<const IndexExpr*>(e)) {
            walk(el, x->base.get());
            walk(el, x->index.get());
        } else if (auto* l = dynamic_cast<const InitList*>(e)) {
            for (const auto& item : l->elements) walk(el, item.get());
        }
    }

    // ------------------------------------------------------------ statements

    Exits stmts(const std::vector<StmtPtr>& list, Exits in) {
        for (const auto& s : list) in = stmt(s.get(), in);
        return in;
    }

    Exits simple(const Stmt* s, CfgElement::Kind kind, const Node* node, const Exits& in) {
        int b = blockFor(in);
        CfgElement& el = append(b, kind, node, s);
        if (auto* v = dynamic_cast<const VarDecl*>(node)) {
            const Symbol* sym = lookup(v->nameLoc.offset);
            addVar(sym);
            if (v->init) {
                walk(el, v->init.get());
                if (sym && sym->type && !sym->type->is(Type::Kind::Array))
                    access(el, sym, VarAccess::How::Init, v->nameLoc, v->name.size());
            }
        } else if (auto* p = dynamic_cast<const PrintStmt*>(node)) {
            for (const auto& a : p->args) walk(el, a.get());
        } else if (auto* r = dynamic_cast<const ReturnStmt*>(node)) {
            walk(el, r->value.get());
        } else if (auto* e = dynamic_cast<const Expr*>(node)) {
            walk(el, e);
        }
        return {{b, CfgEdge::Kind::Normal}};
    }

    Exits stmt(const Stmt* s, const Exits& in) {
        if (auto* b = dynamic_cast<const Block*>(s)) return stmts(b->stmts, in);
        if (auto* v = dynamic_cast<const VarDecl*>(s)) return simple(s, CfgElement::Kind::Declaration, v, in);
        if (auto* e = dynamic_cast<const ExprStmt*>(s)) return simple(s, CfgElement::Kind::Expression, e->expr.get(), in);
        if (auto* p = dynamic_cast<const PrintStmt*>(s)) return simple(s, CfgElement::Kind::Print, p, in);
        if (auto* r = dynamic_cast<const ReturnStmt*>(s)) {
            Exits ex = simple(s, CfgElement::Kind::Return, r, in);
            addEdge(ex[0].block, Cfg::kExit, CfgEdge::Kind::Return);
            deadReason_ = BasicBlock::DeadReason::AfterReturn;
            return {};
        }
        if (auto* i = dynamic_cast<const IfStmt*>(s)) return ifStmt(*i, in);
        if (auto* w = dynamic_cast<const WhileStmt*>(s)) return whileStmt(*w, in);
        if (auto* f = dynamic_cast<const ForStmt*>(s)) return forStmt(*f, in);
        return in;   // ErrorStmt, nested function (rejected by the analyzer)
    }

    Exits ifStmt(const IfStmt& s, const Exits& in) {
        int b = blockFor(in);
        if (g_.blocks[static_cast<std::size_t>(b)].role.empty()) g_.blocks[static_cast<std::size_t>(b)].role = "if condition";
        CfgElement& el = append(b, CfgElement::Kind::Condition, s.cond.get(), &s);
        walk(el, s.cond.get());
        nextRole_ = "if-true branch";
        Exits out = stmt(s.thenBranch.get(), {{b, CfgEdge::Kind::True}});
        nextRole_.clear();
        Exits other{{b, CfgEdge::Kind::False}};
        if (s.elseBranch) {
            nextRole_ = "if-false branch";
            other = stmt(s.elseBranch.get(), other);
            nextRole_.clear();
        }
        out.insert(out.end(), other.begin(), other.end());
        return out;
    }

    int loopHeader(const Exits& in, const char* role) {
        nextRole_ = role;
        return startBlock(in);
    }

    Exits whileStmt(const WhileStmt& s, const Exits& in) {
        int h = loopHeader(in, "loop header (while)");
        CfgElement& el = append(h, CfgElement::Kind::Condition, s.cond.get(), &s);
        walk(el, s.cond.get());
        nextRole_ = "loop body";
        Exits body = stmt(s.body.get(), {{h, CfgEdge::Kind::True}});
        nextRole_.clear();
        for (const Exit& e : body) addEdge(e.block, h, CfgEdge::Kind::Back);
        if (isBoolTrue(s.cond.get())) {   // B-Minor has no 'break': the loop never ends
            deadReason_ = BasicBlock::DeadReason::AfterInfiniteLoop;
            return {};
        }
        return {{h, CfgEdge::Kind::False}};
    }

    Exits forStmt(const ForStmt& s, const Exits& in) {
        Exits cur = in;
        if (s.init) {
            int b = blockFor(cur);
            CfgElement& el = append(b, CfgElement::Kind::ForInit, s.init.get(), &s);
            walk(el, s.init.get());
            cur = {{b, CfgEdge::Kind::Normal}};
        }
        int h = loopHeader(cur, "loop header (for)");
        Exits bodyIn{{h, CfgEdge::Kind::Normal}};
        if (s.cond) {
            CfgElement& el = append(h, CfgElement::Kind::Condition, s.cond.get(), &s);
            walk(el, s.cond.get());
            bodyIn[0].kind = CfgEdge::Kind::True;
        }
        nextRole_ = "loop body";
        Exits body = stmt(s.body.get(), bodyIn);
        nextRole_.clear();
        if (s.step) {
            nextRole_ = "for step";
            int st = startBlock(body);
            CfgElement& el = append(st, CfgElement::Kind::ForStep, s.step.get(), &s);
            walk(el, s.step.get());
            addEdge(st, h, CfgEdge::Kind::Back);
        } else {
            for (const Exit& e : body) addEdge(e.block, h, CfgEdge::Kind::Back);
        }
        if (!s.cond || isBoolTrue(s.cond.get())) {
            deadReason_ = BasicBlock::DeadReason::AfterInfiniteLoop;
            return {};
        }
        return {{h, CfgEdge::Kind::False}};
    }

    void computeReachability() {
        for (auto& b : g_.blocks) b.reachable = false;
        std::deque<int> work{Cfg::kEntry};
        g_.blocks[Cfg::kEntry].reachable = true;
        while (!work.empty()) {
            int b = work.front();
            work.pop_front();
            for (int s : g_.successors(b)) {
                if (!g_.blocks[static_cast<std::size_t>(s)].reachable) {
                    g_.blocks[static_cast<std::size_t>(s)].reachable = true;
                    work.push_back(s);
                }
            }
        }
    }

    Cfg& g_;
    const std::unordered_map<std::size_t, Symbol*>& at_;
    const std::string& src_;
    int counter_ = 0;
    std::string nextRole_;
    BasicBlock::DeadReason deadReason_ = BasicBlock::DeadReason::None;
};

// ------------------------------------------------------------------ output

std::string elementLabel(const CfgElement& el) {
    switch (el.kind) {
        case CfgElement::Kind::Condition:
            if (dynamic_cast<const IfStmt*>(el.stmt)) return "if (" + el.text + ")";
            if (dynamic_cast<const WhileStmt*>(el.stmt)) return "while (" + el.text + ")";
            return "for-test (" + el.text + ")";
        case CfgElement::Kind::ForInit: return "for-init " + el.text;
        case CfgElement::Kind::ForStep: return "for-step " + el.text;
        default: return el.text;
    }
}

const char* elementKindName(CfgElement::Kind k) {
    switch (k) {
        case CfgElement::Kind::Declaration: return "declaration";
        case CfgElement::Kind::Expression: return "expression";
        case CfgElement::Kind::Print: return "print";
        case CfgElement::Kind::Return: return "return";
        case CfgElement::Kind::Condition: return "condition";
        case CfgElement::Kind::ForInit: return "for-init";
        case CfgElement::Kind::ForStep: return "for-step";
    }
    return "?";
}

const char* deadReasonName(BasicBlock::DeadReason r) {
    switch (r) {
        case BasicBlock::DeadReason::None: return "no path from ENTRY";
        case BasicBlock::DeadReason::AfterReturn: return "after return";
        case BasicBlock::DeadReason::AfterInfiniteLoop: return "after a loop that never ends";
    }
    return "?";
}

std::string edgeList(const Cfg& g, const std::vector<int>& edgeIdx, bool outgoing) {
    std::string s;
    for (int ei : edgeIdx) {
        const CfgEdge& e = g.edges[static_cast<std::size_t>(ei)];
        if (!s.empty()) s += ", ";
        s += g.blocks[static_cast<std::size_t>(outgoing ? e.to : e.from)].name;
        std::string k = edgeKindName(e.kind);
        if (e.fallOff) k += k.empty() ? "fall-off" : ", fall-off";
        if (!k.empty()) s += " [" + k + "]";
    }
    return s;
}

std::string setText(const Cfg& g, const std::vector<bool>& s) {
    std::string r = "{";
    bool first = true;
    for (std::size_t i = 0; i < s.size() && i < g.vars.size(); ++i) {
        if (!s[i]) continue;
        r += (first ? "" : ", ") + g.vars[i]->name;
        first = false;
    }
    return r + "}";
}

std::string setJson(const Cfg& g, const std::vector<bool>& s) {
    std::string r = "[";
    bool first = true;
    for (std::size_t i = 0; i < s.size() && i < g.vars.size(); ++i) {
        if (!s[i]) continue;
        r += (first ? "" : ", ") + jsonString(g.vars[i]->name);
        first = false;
    }
    return r + "]";
}

std::string dotEscape(const std::string& s) {
    std::string r;
    for (char c : s) {
        if (c == '"' || c == '\\' || c == '{' || c == '}' || c == '<' || c == '>' || c == '|') r += '\\';
        r += c;
    }
    return r;
}

}  // namespace

std::string Cfg::toText() const {
    std::ostringstream os;
    int unreachable = 0;
    for (const auto& b : blocks) unreachable += !b.reachable;
    os << "CFG of function '" << function << "': " << blocks.size() << " blocks (ENTRY, EXIT and "
       << blocks.size() - 2 << " basic blocks), " << edges.size() << " edges";
    if (unreachable) os << ", " << unreachable << " unreachable";
    os << "\n";
    // ENTRY first, then the basic blocks in creation (source) order, EXIT last
    std::vector<const BasicBlock*> order;
    for (const auto& b : blocks)
        if (b.id != kExit) order.push_back(&b);
    order.push_back(&blocks[kExit]);
    for (const BasicBlock* bp : order) {
        const BasicBlock& b = *bp;
        os << "\n" << b.name;
        if (!b.role.empty()) os << "  (" << b.role << ")";
        if (!b.reachable) os << "  UNREACHABLE: " << deadReasonName(b.deadReason);
        os << "\n";
        for (const auto& el : b.elements) {
            std::string pos = el.loc.lineCol();
            os << "    " << pos << std::string(pos.size() < 7 ? 7 - pos.size() : 1, ' ') << elementLabel(el) << "\n";
        }
        if (!b.in.empty()) os << "    <- " << edgeList(*this, b.in, false) << "\n";
        if (!b.out.empty()) os << "    -> " << edgeList(*this, b.out, true) << "\n";
        auto id = static_cast<std::size_t>(b.id);
        if (b.kind == BasicBlock::Kind::Normal && b.reachable && id < assignedIn.size() && !vars.empty())
            os << "    definitely assigned: in " << setText(*this, assignedIn[id]) << "  out "
               << setText(*this, assignedOut[id]) << "\n";
        if (b.kind == BasicBlock::Kind::Normal && b.reachable && id < liveIn.size() && !vars.empty())
            os << "    live:                in " << setText(*this, liveIn[id]) << "  out " << setText(*this, liveOut[id])
               << "\n";
    }
    return os.str();
}

std::string Cfg::toDot() const {
    std::ostringstream os;
    os << "digraph \"cfg_" << function << "\" {\n"
       << "  node [shape=box, fontname=\"monospace\", fontsize=10];\n"
       << "  label=\"CFG of " << dotEscape(function) << "\"; labelloc=t;\n";
    for (const auto& b : blocks) {
        os << "  n" << b.id << " [";
        if (b.kind != BasicBlock::Kind::Normal) {
            os << "shape=ellipse, label=\"" << b.name << "\"";
        } else {
            std::string label = b.name;
            if (!b.role.empty()) label += " (" + b.role + ")";
            label += "\\l";
            for (const auto& el : b.elements) label += dotEscape(elementLabel(el)) + "\\l";
            os << "shape=record, label=\"{" << label << "}\"";
        }
        if (!b.reachable) os << ", style=dashed, color=gray50, fontcolor=gray40";
        os << "];\n";
    }
    for (const auto& e : edges) {
        os << "  n" << e.from << " -> n" << e.to;
        std::string k = edgeKindName(e.kind);
        if (!k.empty()) os << " [label=\"" << k << "\"" << (e.kind == CfgEdge::Kind::Back ? ", style=dashed" : "") << "]";
        os << ";\n";
    }
    os << "}\n";
    return os.str();
}

std::string Cfg::toJson() const {
    std::ostringstream os;
    os << "{\"function\": " << jsonString(function) << ", \"entry\": " << kEntry << ", \"exit\": " << kExit
       << ", \"variables\": [";
    for (std::size_t i = 0; i < vars.size(); ++i) os << (i ? ", " : "") << jsonString(vars[i]->name);
    os << "], \"blocks\": [";
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        const BasicBlock& b = blocks[i];
        os << (i ? ", " : "") << "{\"id\": " << b.id << ", \"name\": " << jsonString(b.name)
           << ", \"kind\": " << jsonString(b.kind == BasicBlock::Kind::Entry  ? "entry"
                                           : b.kind == BasicBlock::Kind::Exit ? "exit"
                                                                              : "block")
           << ", \"role\": " << jsonString(b.role) << ", \"reachable\": " << (b.reachable ? "true" : "false");
        if (!b.reachable) os << ", \"dead_reason\": " << jsonString(deadReasonName(b.deadReason));
        if (i < assignedIn.size())
            os << ", \"assigned_in\": " << setJson(*this, assignedIn[i]) << ", \"assigned_out\": "
               << setJson(*this, assignedOut[i]);
        if (i < liveIn.size())
            os << ", \"live_in\": " << setJson(*this, liveIn[i]) << ", \"live_out\": " << setJson(*this, liveOut[i]);
        os << ", \"elements\": [";
        for (std::size_t j = 0; j < b.elements.size(); ++j) {
            const CfgElement& el = b.elements[j];
            os << (j ? ", " : "") << "{\"kind\": " << jsonString(elementKindName(el.kind))
               << ", \"text\": " << jsonString(elementLabel(el)) << ", \"line\": " << el.loc.line
               << ", \"column\": " << el.loc.column << "}";
        }
        os << "]}";
    }
    os << "], \"edges\": [";
    for (std::size_t i = 0; i < edges.size(); ++i) {
        const CfgEdge& e = edges[i];
        os << (i ? ", " : "") << "{\"from\": " << e.from << ", \"to\": " << e.to
           << ", \"kind\": " << jsonString(edgeKindName(e.kind)) << ", \"fall_off\": " << (e.fallOff ? "true" : "false")
           << "}";
    }
    os << "]}";
    return os.str();
}

std::unique_ptr<Cfg> buildCfg(const FuncDecl& fn, const Symbol* fnSymbol,
                              const std::unordered_map<std::size_t, Symbol*>& symbolAt, const std::string& source) {
    auto g = std::make_unique<Cfg>();
    g->function = fn.name;
    g->decl = &fn;
    g->symbol = fnSymbol;
    Builder(*g, symbolAt, source).run(fn);
    return g;
}

std::vector<std::unique_ptr<Cfg>> buildCfgs(const Program& program,
                                            const std::unordered_map<std::size_t, Symbol*>& symbolAt,
                                            const std::string& source) {
    std::vector<std::unique_ptr<Cfg>> out;
    for (const auto& d : program.decls) {
        auto* f = dynamic_cast<const FuncDecl*>(d.get());
        if (!f || !f->body) continue;
        auto it = symbolAt.find(f->nameLoc.offset);
        const Symbol* sym = it != symbolAt.end() && it->second->kind == SymbolKind::Function ? it->second : nullptr;
        out.push_back(buildCfg(*f, sym, symbolAt, source));
    }
    return out;
}

}  // namespace bminor
