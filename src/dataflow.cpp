#include "bminor/dataflow.h"

#include <algorithm>
#include <map>

namespace bminor {

namespace {

// Depth-first post order of the blocks reachable from ENTRY, followed by the
// unreachable ones (in id order) so that every block is visited.
std::vector<int> postOrder(const Cfg& g) {
    std::vector<int> order;
    std::vector<char> seen(g.blocks.size(), 0);
    std::vector<std::pair<int, std::size_t>> stack{{Cfg::kEntry, 0}};
    seen[Cfg::kEntry] = 1;
    while (!stack.empty()) {
        auto& [b, next] = stack.back();
        std::vector<int> succ = g.successors(b);
        if (next < succ.size()) {
            int s = succ[next++];
            if (!seen[static_cast<std::size_t>(s)]) {
                seen[static_cast<std::size_t>(s)] = 1;
                stack.push_back({s, 0});
            }
        } else {
            order.push_back(b);
            stack.pop_back();
        }
    }
    for (const auto& b : g.blocks)
        if (!seen[static_cast<std::size_t>(b.id)]) order.push_back(b.id);
    return order;
}

VarSet meetAll(const std::vector<const VarSet*>& sets, DataflowProblem::Meet meet, const VarSet& empty) {
    if (sets.empty()) return empty;
    VarSet r = *sets[0];
    for (std::size_t i = 1; i < sets.size(); ++i) {
        for (std::size_t v = 0; v < r.size(); ++v) {
            r[v] = meet == DataflowProblem::Meet::Union ? (r[v] || (*sets[i])[v]) : (r[v] && (*sets[i])[v]);
        }
    }
    return r;
}

bool tracksInit(const Symbol* s) {
    // arrays are zero-filled, so only scalars can be read uninitialized
    return s && s->type && !s->type->is(Type::Kind::Array);
}

}  // namespace

DataflowSolution solveDataflow(const Cfg& g, const DataflowProblem& p) {
    const std::size_t n = g.blocks.size();
    const bool fwd = p.direction == DataflowProblem::Direction::Forward;
    const int boundaryBlock = fwd ? Cfg::kEntry : Cfg::kExit;
    DataflowSolution sol;
    sol.in.assign(n, p.initial);
    sol.out.assign(n, p.initial);
    VarSet empty(p.initial.size(), false);
    VarSet top(p.initial.size(), true);
    // A block with no predecessors (forward) / successors (backward) other than the
    // boundary gets the identity of the meet: top for intersection, empty for union.
    const VarSet& identity = p.meet == DataflowProblem::Meet::Intersection ? top : empty;

    std::vector<int> order = postOrder(g);
    if (fwd) std::reverse(order.begin(), order.end());   // reverse post-order

    bool changed = true;
    while (changed) {
        changed = false;
        ++sol.iterations;
        for (int b : order) {
            const BasicBlock& blk = g.blocks[static_cast<std::size_t>(b)];
            VarSet before;
            if (b == boundaryBlock) {
                before = p.boundary;
            } else {
                std::vector<const VarSet*> inputs;
                for (int nb : fwd ? g.predecessors(b) : g.successors(b))
                    inputs.push_back(fwd ? &sol.out[static_cast<std::size_t>(nb)] : &sol.in[static_cast<std::size_t>(nb)]);
                before = meetAll(inputs, p.meet, identity);
            }
            VarSet after = p.transfer(blk, before);
            VarSet& inSet = fwd ? sol.in[static_cast<std::size_t>(b)] : sol.out[static_cast<std::size_t>(b)];
            VarSet& outSet = fwd ? sol.out[static_cast<std::size_t>(b)] : sol.in[static_cast<std::size_t>(b)];
            if (inSet != before || outSet != after) {
                inSet = std::move(before);
                outSet = std::move(after);
                changed = true;
            }
        }
    }
    return sol;
}

std::string varSetString(const Cfg& g, const VarSet& s) {
    std::string r = "{";
    bool first = true;
    for (std::size_t i = 0; i < s.size() && i < g.vars.size(); ++i) {
        if (!s[i]) continue;
        r += (first ? "" : ", ") + g.vars[i]->name;
        first = false;
    }
    return r + "}";
}

namespace {

// ------------------------------------------------------- definite assignment

DataflowSolution assignmentAnalysis(const Cfg& g, DataflowProblem::Meet meet) {
    const std::size_t nv = g.vars.size();
    DataflowProblem p;
    p.direction = DataflowProblem::Direction::Forward;
    p.meet = meet;
    p.boundary.assign(nv, false);
    for (std::size_t i = 0; i < nv; ++i) {
        const Symbol* s = g.vars[i];
        if (s->kind == SymbolKind::Parameter || !tracksInit(s)) p.boundary[i] = true;
    }
    // must-analysis starts optimistic (top), may-analysis pessimistic (empty)
    p.initial.assign(nv, meet == DataflowProblem::Meet::Intersection);
    p.transfer = [&g](const BasicBlock& b, const VarSet& in) {
        VarSet out = in;
        for (const auto& el : b.elements)
            for (const auto& a : el.accesses)
                if (a.isDef()) {
                    int v = g.varIndex(a.var);
                    if (v >= 0) out[static_cast<std::size_t>(v)] = true;
                }
        return out;
    };
    return solveDataflow(g, p);
}

void reportUninitializedUses(const Cfg& g, const DataflowSolution& must, const DataflowSolution& may,
                             DiagnosticEngine& diags) {
    struct Use {
        const VarAccess* access;
        bool neverAssigned;
    };
    std::map<const Symbol*, Use> first;   // earliest offending read of each variable
    for (const auto& b : g.blocks) {
        if (!b.reachable || b.kind != BasicBlock::Kind::Normal) continue;
        VarSet cur = must.in[static_cast<std::size_t>(b.id)];
        VarSet maybe = may.in[static_cast<std::size_t>(b.id)];
        for (const auto& el : b.elements) {
            for (const auto& a : el.accesses) {
                int v = g.varIndex(a.var);
                if (v < 0) continue;
                auto vi = static_cast<std::size_t>(v);
                if (a.isDef()) {
                    cur[vi] = true;
                    maybe[vi] = true;
                } else if (!cur[vi] && tracksInit(a.var)) {
                    auto it = first.find(a.var);
                    if (it == first.end() || a.loc.offset < it->second.access->loc.offset)
                        first[a.var] = Use{&a, !maybe[vi]};
                }
            }
        }
    }
    std::vector<Use> uses;
    for (const auto& kv : first) uses.push_back(kv.second);
    std::sort(uses.begin(), uses.end(),
              [](const Use& x, const Use& y) { return x.access->loc.offset < y.access->loc.offset; });
    for (const Use& u : uses) {
        const VarAccess& a = *u.access;
        Diagnostic& d =
            diags.report(DiagKind::Semantic, Severity::Warning, a.loc, a.length, "use-before-init",
                         u.neverAssigned
                             ? "variable '" + a.var->name + "' is used before it has been assigned a value"
                             : "variable '" + a.var->name +
                                   "' may be used before it has been assigned a value (it is not assigned on "
                                   "every path from the start of '" + g.function + "')");
        d.notes.push_back(DiagNote{a.var->definitionLoc, "'" + a.var->name + "' is declared here without an initializer"});
    }
}

void reportMissingReturn(const Cfg& g, DiagnosticEngine& diags) {
    if (!g.symbol || !g.symbol->type || !g.symbol->type->is(Type::Kind::Function)) return;
    const TypePtr& ret = g.symbol->type->ret;
    if (ret->isError() || ret->is(Type::Kind::Void)) return;
    for (const auto& e : g.edges) {
        if (e.fallOff && g.blocks[static_cast<std::size_t>(e.from)].reachable) {
            diags.report(DiagKind::Semantic, Severity::Warning, g.decl->nameLoc, g.function.size(), "missing-return",
                         "control may reach the end of non-void function '" + g.function +
                             "' without returning a value of type " + ret->str());
            return;
        }
    }
}

// ------------------------------------------------------------- live variables

DataflowSolution livenessAnalysis(const Cfg& g) {
    const std::size_t nv = g.vars.size();
    DataflowProblem p;
    p.direction = DataflowProblem::Direction::Backward;
    p.meet = DataflowProblem::Meet::Union;
    p.boundary.assign(nv, false);   // locals are dead when the function returns
    p.initial.assign(nv, false);
    p.transfer = [&g](const BasicBlock& b, const VarSet& out) {
        VarSet live = out;
        for (auto el = b.elements.rbegin(); el != b.elements.rend(); ++el) {
            for (auto a = el->accesses.rbegin(); a != el->accesses.rend(); ++a) {
                int v = g.varIndex(a->var);
                if (v >= 0) live[static_cast<std::size_t>(v)] = !a->isDef();
            }
        }
        return live;
    };
    return solveDataflow(g, p);
}

void reportDeadAssignments(const Cfg& g, DiagnosticEngine& diags) {
    for (const VarAccess* a : findDeadAssignments(g)) {
        std::string what = a->how == VarAccess::How::Init        ? "the initial value of '" + a->var->name + "'"
                           : a->how == VarAccess::How::Increment ? "the value stored by '" + a->var->name + "' ++/--"
                                                                 : "the value assigned to '" + a->var->name + "'";
        diags.report(DiagKind::Semantic, Severity::Warning, a->loc, a->length, "dead-assignment",
                     what + " is never read (it is overwritten or the function ends before any use)");
    }
}

// ------------------------------------------------------------ unreachable code

bool onlyForStep(const BasicBlock& b) {
    for (const auto& el : b.elements)
        if (el.kind != CfgElement::Kind::ForStep) return false;
    return true;
}

void reportUnreachableCode(const Cfg& g, const std::string& source, DiagnosticEngine& diags) {
    for (const auto& b : g.blocks) {
        if (b.reachable || b.kind != BasicBlock::Kind::Normal || b.elements.empty() || onlyForStep(b)) continue;
        if (!isDeadRegionHead(g, b)) continue;   // one message per dead region
        const CfgElement& first = b.elements.front();
        const Node* span = first.stmt ? static_cast<const Node*>(first.stmt) : first.node;
        std::size_t end = std::min(span->endOffset, source.size());
        std::size_t len = end > span->loc.offset ? static_cast<std::size_t>(utf8Length(source.substr(span->loc.offset, end - span->loc.offset))) : 1;
        std::string why;
        switch (b.deadReason) {
            case BasicBlock::DeadReason::AfterReturn: why = "it follows a 'return' statement"; break;
            case BasicBlock::DeadReason::AfterInfiniteLoop: why = "the loop before it never terminates"; break;
            case BasicBlock::DeadReason::None: why = "no path from the start of '" + g.function + "' reaches it"; break;
        }
        diags.report(DiagKind::Semantic, Severity::Warning, span->loc, len, "unreachable-code",
                     "unreachable code: this statement is never executed because " + why);
    }
}

}  // namespace

std::vector<const VarAccess*> findDeadAssignments(const Cfg& g) {
    std::vector<const VarAccess*> dead;
    if (g.liveOut.size() != g.blocks.size()) return dead;
    for (const auto& b : g.blocks) {
        if (!b.reachable || b.kind != BasicBlock::Kind::Normal) continue;
        VarSet cur = g.liveOut[static_cast<std::size_t>(b.id)];
        for (auto el = b.elements.rbegin(); el != b.elements.rend(); ++el) {
            for (auto a = el->accesses.rbegin(); a != el->accesses.rend(); ++a) {
                int v = g.varIndex(a->var);
                if (v < 0) continue;
                auto vi = static_cast<std::size_t>(v);
                if (a->isDef()) {
                    if (!cur[vi] && a->var->isUsed && tracksInit(a->var)) dead.push_back(&*a);
                    cur[vi] = false;
                } else {
                    cur[vi] = true;
                }
            }
        }
    }
    std::sort(dead.begin(), dead.end(),
              [](const VarAccess* x, const VarAccess* y) { return x->loc.offset < y->loc.offset; });
    return dead;
}

// Blocks are numbered in source order, so a later block of a dead region has an
// unreachable predecessor with a smaller id; the head has none.
bool isDeadRegionHead(const Cfg& g, const BasicBlock& b) {
    if (b.reachable || b.kind != BasicBlock::Kind::Normal) return false;
    for (int p : g.predecessors(b.id)) {
        const BasicBlock& pb = g.blocks[static_cast<std::size_t>(p)];
        if (!pb.reachable && pb.kind == BasicBlock::Kind::Normal && pb.id < b.id) return false;
    }
    return true;
}

std::vector<BasicBlock::DeadReason> deadRegionReasons(const Cfg& g) {
    std::vector<BasicBlock::DeadReason> r(g.blocks.size(), BasicBlock::DeadReason::None);
    for (const auto& b : g.blocks) {   // ids are increasing, so heads come first
        if (b.reachable || b.kind != BasicBlock::Kind::Normal) continue;
        if (isDeadRegionHead(g, b)) {
            r[static_cast<std::size_t>(b.id)] = b.deadReason;
            continue;
        }
        int best = -1;
        for (int p : g.predecessors(b.id)) {
            const BasicBlock& pb = g.blocks[static_cast<std::size_t>(p)];
            if (!pb.reachable && pb.kind == BasicBlock::Kind::Normal && pb.id < b.id && (best < 0 || p < best)) best = p;
        }
        if (best >= 0) r[static_cast<std::size_t>(b.id)] = r[static_cast<std::size_t>(best)];
    }
    return r;
}

void analyzeFunctionFlow(Cfg& g, const std::string& source, DiagnosticEngine& diags) {
    DataflowSolution must = assignmentAnalysis(g, DataflowProblem::Meet::Intersection);
    DataflowSolution may = assignmentAnalysis(g, DataflowProblem::Meet::Union);
    DataflowSolution live = livenessAnalysis(g);
    g.assignedIn = must.in;
    g.assignedOut = must.out;
    g.liveIn = live.in;
    g.liveOut = live.out;
    reportUninitializedUses(g, must, may, diags);
    reportMissingReturn(g, diags);
    reportDeadAssignments(g, diags);
    reportUnreachableCode(g, source, diags);
}

}  // namespace bminor
