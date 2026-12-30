#include "bminor/callgraph.h"

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <sstream>

#include "bminor/diagnostics.h"   // jsonString / jsonLoc

namespace bminor {

bool CallEdge::live() const {
    for (const auto& s : sites)
        if (s.reachable) return true;
    return false;
}

const Symbol* CallGraph::find(const std::string& name) const {
    for (const Symbol* f : functions)
        if (f->name == name) return f;
    return nullptr;
}

std::vector<const Symbol*> CallGraph::callees(const Symbol* f) const {
    std::vector<const Symbol*> v;
    for (const auto& e : edges)
        if (e.caller == f && std::find(v.begin(), v.end(), e.callee) == v.end()) v.push_back(e.callee);
    return v;
}

std::vector<const Symbol*> CallGraph::callers(const Symbol* f) const {
    std::vector<const Symbol*> v;
    for (const auto& e : edges)
        if (e.callee == f && std::find(v.begin(), v.end(), e.caller) == v.end()) v.push_back(e.caller);
    return v;
}

std::vector<const Symbol*> CallGraph::reachableFrom(const Symbol* f, bool liveOnly) const {
    std::set<const Symbol*> seen;
    std::vector<const Symbol*> order, work{f};
    while (!work.empty()) {
        const Symbol* cur = work.back();
        work.pop_back();
        for (const auto& e : edges) {
            if (e.caller != cur || (liveOnly && !e.live())) continue;
            if (seen.insert(e.callee).second) {
                order.push_back(e.callee);
                work.push_back(e.callee);
            }
        }
    }
    // declaration order is easier to read than discovery order
    std::vector<const Symbol*> out;
    for (const Symbol* s : functions)
        if (seen.count(s)) out.push_back(s);
    return out;
}

std::vector<std::vector<const Symbol*>> CallGraph::recursionGroups() const {
    // Tarjan's strongly connected components.
    std::map<const Symbol*, int> index, low;
    std::set<const Symbol*> onStack;
    std::vector<const Symbol*> stack;
    std::vector<std::vector<const Symbol*>> groups;
    int counter = 0;
    std::function<void(const Symbol*)> visit = [&](const Symbol* v) {
        index[v] = low[v] = counter++;
        stack.push_back(v);
        onStack.insert(v);
        for (const Symbol* w : callees(v)) {
            if (!index.count(w)) {
                visit(w);
                low[v] = std::min(low[v], low[w]);
            } else if (onStack.count(w)) {
                low[v] = std::min(low[v], index[w]);
            }
        }
        if (low[v] == index[v]) {
            std::vector<const Symbol*> comp;
            const Symbol* w = nullptr;
            do {
                w = stack.back();
                stack.pop_back();
                onStack.erase(w);
                comp.push_back(w);
            } while (w != v);
            bool selfLoop = false;
            for (const Symbol* c : callees(v)) selfLoop |= c == v;
            if (comp.size() > 1 || selfLoop) {
                std::vector<const Symbol*> ordered;
                for (const Symbol* s : functions)
                    if (std::find(comp.begin(), comp.end(), s) != comp.end()) ordered.push_back(s);
                groups.push_back(ordered);
            }
        }
    };
    for (const Symbol* f : functions)
        if (!index.count(f)) visit(f);
    std::sort(groups.begin(), groups.end(), [&](const auto& a, const auto& b) {
        return std::find(functions.begin(), functions.end(), a[0]) < std::find(functions.begin(), functions.end(), b[0]);
    });
    return groups;
}

bool CallGraph::isRecursive(const Symbol* f) const {
    for (const auto& g : recursionGroups())
        if (std::find(g.begin(), g.end(), f) != g.end()) return true;
    return false;
}

std::vector<const Symbol*> CallGraph::unreachableFromEntry() const {
    std::vector<const Symbol*> out;
    if (!entry) return out;
    std::vector<const Symbol*> reach = reachableFrom(entry, true);
    for (const Symbol* f : functions) {
        if (f == entry || !isDefined(f)) continue;
        if (std::find(reach.begin(), reach.end(), f) == reach.end()) out.push_back(f);
    }
    return out;
}

namespace {

std::string siteList(const CallEdge& e) {
    std::string s;
    for (const auto& c : e.sites) {
        if (!s.empty()) s += ", ";
        s += c.loc.lineCol();
        if (!c.reachable) s += " (unreachable)";
    }
    return s;
}

std::string pad(std::string s, std::size_t w) {
    if (s.size() < w) s += std::string(w - s.size(), ' ');
    return s;
}

}  // namespace

std::string CallGraph::toText() const {
    std::ostringstream os;
    os << "Call graph: " << functions.size() << " function(s), " << edges.size() << " call edge(s)";
    os << (entry ? ", entry point 'main'" : ", no 'main' function") << "\n\n";
    std::size_t w = 0;
    for (const auto& e : edges) w = std::max(w, e.caller->name.size() + 4 + e.callee->name.size());
    for (const auto& e : edges) {
        std::string arrow = e.caller->name + " -> " + e.callee->name;
        std::string what = e.caller == e.callee ? "recursive call (self-call) in " + e.caller->name
                                                : "direct call from " + e.caller->name + " to " + e.callee->name;
        os << "  " << pad(arrow, w) << "   " << pad(what, 40) << "  at " << siteList(e) << "\n";
    }
    if (edges.empty()) os << "  (no calls)\n";

    auto names = [](const std::vector<const Symbol*>& v) {
        std::string s;
        for (const Symbol* f : v) s += (s.empty() ? "" : ", ") + f->name;
        return s.empty() ? std::string("(none)") : s;
    };
    os << "\nFunctions:\n";
    for (const Symbol* f : functions) {
        os << "  " << pad(f->name, 14) << " calls: " << pad(names(callees(f)), 28) << " called by: " << names(callers(f));
        if (!isDefined(f)) os << "   [external: prototype only]";
        if (isRecursive(f)) os << "   [recursive]";
        os << "\n";
    }
    auto groups = recursionGroups();
    os << "\nRecursion:";
    if (groups.empty()) os << " none";
    for (const auto& g : groups)
        os << "\n  " << (g.size() == 1 ? "self-recursive: " : "mutually recursive: ") << names(g);
    os << "\n";
    if (entry) os << "Not reachable from main: " << names(unreachableFromEntry()) << "\n";
    return os.str();
}

std::string CallGraph::toDot() const {
    std::ostringstream os;
    os << "digraph callgraph {\n  node [shape=box, style=rounded, fontname=\"sans-serif\"];\n";
    std::vector<const Symbol*> dead = unreachableFromEntry();
    for (const Symbol* f : functions) {
        os << "  \"" << f->name << "\"";
        std::vector<std::string> attrs;
        if (f == entry) attrs.push_back("penwidth=2");
        if (!isDefined(f)) attrs.push_back("style=\"rounded,dashed\"");
        if (std::find(dead.begin(), dead.end(), f) != dead.end()) attrs.push_back("color=gray50, fontcolor=gray40");
        if (!attrs.empty()) {
            os << " [";
            for (std::size_t i = 0; i < attrs.size(); ++i) os << (i ? ", " : "") << attrs[i];
            os << "]";
        }
        os << ";\n";
    }
    for (const auto& e : edges) {
        os << "  \"" << e.caller->name << "\" -> \"" << e.callee->name << "\"";
        if (!e.live()) os << " [style=dashed, label=\"dead call\"]";
        os << ";\n";
    }
    os << "}\n";
    return os.str();
}

std::string CallGraph::toJson() const {
    std::ostringstream os;
    os << "{\"entry\": " << (entry ? jsonString(entry->name) : std::string("null")) << ", \"functions\": [";
    for (std::size_t i = 0; i < functions.size(); ++i) {
        const Symbol* f = functions[i];
        os << (i ? ", " : "") << "{\"name\": " << jsonString(f->name) << ", \"signature\": " << jsonString(f->signature())
           << ", \"defined\": " << (isDefined(f) ? "true" : "false") << ", \"recursive\": " << (isRecursive(f) ? "true" : "false")
           << ", \"location\": " << jsonLoc(f->hasBody ? f->bodyLoc : f->definitionLoc) << "}";
    }
    os << "], \"edges\": [";
    for (std::size_t i = 0; i < edges.size(); ++i) {
        const CallEdge& e = edges[i];
        os << (i ? ", " : "") << "{\"caller\": " << jsonString(e.caller->name) << ", \"callee\": " << jsonString(e.callee->name)
           << ", \"live\": " << (e.live() ? "true" : "false") << ", \"sites\": [";
        for (std::size_t j = 0; j < e.sites.size(); ++j)
            os << (j ? ", " : "") << "{\"location\": " << jsonLoc(e.sites[j].loc)
               << ", \"reachable\": " << (e.sites[j].reachable ? "true" : "false") << "}";
        os << "]}";
    }
    os << "], \"recursion_groups\": [";
    auto groups = recursionGroups();
    for (std::size_t i = 0; i < groups.size(); ++i) {
        os << (i ? ", " : "") << "[";
        for (std::size_t j = 0; j < groups[i].size(); ++j) os << (j ? ", " : "") << jsonString(groups[i][j]->name);
        os << "]";
    }
    os << "], \"unreachable_from_main\": [";
    auto dead = unreachableFromEntry();
    for (std::size_t i = 0; i < dead.size(); ++i) os << (i ? ", " : "") << jsonString(dead[i]->name);
    os << "]}";
    return os.str();
}

CallGraph buildCallGraph(const SymbolTable& table, const std::vector<std::unique_ptr<Cfg>>& cfgs) {
    CallGraph cg;
    for (const Symbol* s : table.global()->symbols) {
        if (s->kind != SymbolKind::Function) continue;
        cg.functions.push_back(s);
        if (s->name == "main" && s->hasBody) cg.entry = s;
    }
    for (const auto& g : cfgs) {
        if (!g->symbol) continue;   // a rejected (duplicate/conflicting) definition
        // collect this function's call sites in source order
        std::vector<std::pair<const CfgCall*, bool>> calls;
        for (const auto& b : g->blocks)
            for (const auto& el : b.elements)
                for (const auto& c : el.calls)
                    if (c.callee) calls.push_back({&c, b.reachable});
        std::stable_sort(calls.begin(), calls.end(),
                         [](const auto& x, const auto& y) { return x.first->loc.offset < y.first->loc.offset; });
        for (const auto& [call, reachable] : calls) {
            CallEdge* edge = nullptr;
            for (auto& e : cg.edges)
                if (e.caller == g->symbol && e.callee == call->callee) edge = &e;
            if (!edge) {
                cg.edges.push_back(CallEdge{g->symbol, call->callee, {}});
                edge = &cg.edges.back();
            }
            edge->sites.push_back(CallSite{call->loc, reachable});
        }
    }
    return cg;
}

}  // namespace bminor
