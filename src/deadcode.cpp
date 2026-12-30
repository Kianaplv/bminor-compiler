#include "bminor/deadcode.h"

#include <algorithm>
#include <sstream>

#include "bminor/dataflow.h"

namespace bminor {

const char* deadCodeCategoryName(DeadCodeItem::Category c) {
    switch (c) {
        case DeadCodeItem::Category::UnreachableFunction: return "unreachable-function";
        case DeadCodeItem::Category::UnreachableBlock: return "unreachable-block";
        case DeadCodeItem::Category::PostReturn: return "post-return-statement";
        case DeadCodeItem::Category::UnusedVariable: return "unused-variable";
        case DeadCodeItem::Category::DeadAssignment: return "dead-assignment";
    }
    return "?";
}

std::size_t DeadCodeReport::count(DeadCodeItem::Category c) const {
    return static_cast<std::size_t>(
        std::count_if(items.begin(), items.end(), [c](const DeadCodeItem& i) { return i.category == c; }));
}

namespace {

const DeadCodeItem::Category kOrder[] = {
    DeadCodeItem::Category::UnreachableFunction, DeadCodeItem::Category::UnreachableBlock,
    DeadCodeItem::Category::PostReturn, DeadCodeItem::Category::UnusedVariable,
    DeadCodeItem::Category::DeadAssignment};

const char* title(DeadCodeItem::Category c) {
    switch (c) {
        case DeadCodeItem::Category::UnreachableFunction: return "Unreachable functions";
        case DeadCodeItem::Category::UnreachableBlock: return "Unreachable basic blocks";
        case DeadCodeItem::Category::PostReturn: return "Statements after return";
        case DeadCodeItem::Category::UnusedVariable: return "Unused variables";
        case DeadCodeItem::Category::DeadAssignment: return "Dead assignments";
    }
    return "?";
}

std::size_t textLength(const std::string& src, std::size_t begin, std::size_t end) {
    end = std::min(end, src.size());
    return end > begin ? static_cast<std::size_t>(utf8Length(src.substr(begin, end - begin))) : 1;
}

void unreachableFunctions(const SemanticResult& sem, DeadCodeReport& r) {
    const CallGraph& cg = sem.callGraph;
    const auto dead = cg.unreachableFromEntry();
    for (const Symbol* f : cg.functions) {
        if (!cg.isDefined(f) || f == cg.entry) continue;
        std::vector<const Symbol*> others;   // callers other than f itself
        for (const Symbol* c : cg.callers(f))
            if (c != f) others.push_back(c);
        std::string why;
        if (cg.entry) {
            if (std::find(dead.begin(), dead.end(), f) == dead.end()) continue;
            why = others.empty() ? "never called from main (directly or indirectly)"
                                 : "only called from functions or code that main never reaches";
        } else {
            if (!others.empty()) continue;
            why = "never called (the program has no main, so only uncalled functions are reported)";
        }
        DeadCodeItem it;
        it.category = DeadCodeItem::Category::UnreachableFunction;
        it.subject = f->name;
        it.message = "function '" + f->name + "' is " + why;
        it.loc = f->bodyLoc;
        it.length = f->name.size();
        r.items.push_back(it);
    }
}

void deadBlocks(const Cfg& g, const std::string& src, DeadCodeReport& r) {
    std::vector<BasicBlock::DeadReason> reasons = deadRegionReasons(g);
    for (const auto& b : g.blocks) {
        if (b.reachable || b.kind != BasicBlock::Kind::Normal || b.elements.empty()) continue;
        bool afterReturn = reasons[static_cast<std::size_t>(b.id)] == BasicBlock::DeadReason::AfterReturn;
        if (afterReturn) {
            for (const auto& el : b.elements) {   // one item per statement
                DeadCodeItem it;
                it.category = DeadCodeItem::Category::PostReturn;
                it.function = g.function;
                it.subject = b.name;
                it.message = "'" + el.text + "' follows a return and is never executed (block " + b.name + ")";
                const Node* span = el.stmt && el.kind != CfgElement::Kind::ForStep ? static_cast<const Node*>(el.stmt) : el.node;
                it.loc = span->loc;
                it.length = textLength(src, span->loc.offset, span->endOffset);
                r.items.push_back(it);
            }
            continue;
        }
        DeadCodeItem it;
        it.category = DeadCodeItem::Category::UnreachableBlock;
        it.function = g.function;
        it.subject = b.name;
        std::string why = reasons[static_cast<std::size_t>(b.id)] == BasicBlock::DeadReason::AfterInfiniteLoop
                              ? "it follows a loop that never terminates"
                              : "no path from ENTRY reaches it";
        it.message = "block " + b.name + " (" + std::to_string(b.elements.size()) + " statement" +
                     (b.elements.size() == 1 ? "" : "s") + ", starting with '" + b.elements.front().text +
                     "') is never executed: " + why;
        it.loc = b.elements.front().loc;
        it.length = textLength(src, b.elements.front().loc.offset, b.elements.front().endOffset);
        r.items.push_back(it);
    }
}

void unusedVariables(const Cfg& g, DeadCodeReport& r) {
    for (const Symbol* v : g.vars) {
        bool readLive = false, readDead = false;
        for (const auto& b : g.blocks)
            for (const auto& el : b.elements)
                for (const auto& a : el.accesses)
                    if (a.var == v && !a.isDef()) (b.reachable ? readLive : readDead) = true;
        if (readLive) continue;
        DeadCodeItem it;
        it.category = DeadCodeItem::Category::UnusedVariable;
        it.function = g.function;
        it.subject = v->name;
        std::string what = v->kind == SymbolKind::Parameter ? "parameter" : "variable";
        it.message = what + " '" + v->name + "' is " +
                     (readDead ? "only read in code that is never executed" : "never read (it is never live)");
        it.loc = v->definitionLoc;
        it.length = v->name.size();
        r.items.push_back(it);
    }
}

void unusedGlobals(const SemanticResult& sem, DeadCodeReport& r) {
    for (const Symbol* s : sem.table.global()->symbols) {
        if (s->kind != SymbolKind::Variable || s->isUsed) continue;
        DeadCodeItem it;
        it.category = DeadCodeItem::Category::UnusedVariable;
        it.subject = s->name;
        it.message = "global variable '" + s->name + "' is never read";
        it.loc = s->definitionLoc;
        it.length = s->name.size();
        r.items.push_back(it);
    }
}

void deadAssignments(const Cfg& g, DeadCodeReport& r) {
    for (const VarAccess* a : findDeadAssignments(g)) {
        DeadCodeItem it;
        it.category = DeadCodeItem::Category::DeadAssignment;
        it.function = g.function;
        it.subject = a->var->name;
        it.message = a->how == VarAccess::How::Init ? "the initial value of '" + a->var->name + "' is never read"
                     : a->how == VarAccess::How::Increment
                         ? "the value stored by '" + a->var->name + "' ++/-- is never read"
                         : "the value assigned to '" + a->var->name + "' is never read";
        it.loc = a->loc;
        it.length = a->length;
        r.items.push_back(it);
    }
}

std::string pad(std::string s, std::size_t w) {
    if (s.size() < w) s += std::string(w - s.size(), ' ');
    return s;
}

}  // namespace

DeadCodeReport findDeadCode(const SemanticResult& sem, const std::string& source) {
    DeadCodeReport r;
    r.hasMain = sem.callGraph.entry != nullptr;
    unreachableFunctions(sem, r);
    for (const auto& g : sem.cfgs) {
        deadBlocks(*g, source, r);
        unusedVariables(*g, r);
        deadAssignments(*g, r);
    }
    unusedGlobals(sem, r);
    std::stable_sort(r.items.begin(), r.items.end(), [](const DeadCodeItem& a, const DeadCodeItem& b) {
        auto rank = [](DeadCodeItem::Category c) { return static_cast<int>(c); };
        if (a.category != b.category) return rank(a.category) < rank(b.category);
        return a.loc.offset < b.loc.offset;
    });
    return r;
}

std::string DeadCodeReport::toText() const {
    std::ostringstream os;
    os << "Dead code report" << (hasMain ? " (entry point: main)" : " (no main function)") << "\n";
    for (DeadCodeItem::Category c : kOrder) {
        os << "\n" << title(c) << " (" << count(c) << ")\n";
        bool any = false;
        for (const auto& it : items) {
            if (it.category != c) continue;
            any = true;
            std::string where = it.loc.lineCol();
            os << "  " << pad(where, 7) << " " << pad(it.function.empty() ? "-" : it.function, 12) << " " << it.message
               << "\n";
        }
        if (!any) os << "  (none)\n";
    }
    os << "\nTotal: " << items.size() << " item(s)\n";
    return os.str();
}

std::string DeadCodeReport::toJson() const {
    std::ostringstream os;
    os << "{\"has_main\": " << (hasMain ? "true" : "false") << ", \"counts\": {";
    bool first = true;
    for (DeadCodeItem::Category c : kOrder) {
        os << (first ? "" : ", ") << jsonString(deadCodeCategoryName(c)) << ": " << count(c);
        first = false;
    }
    os << "}, \"items\": [";
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& it = items[i];
        os << (i ? ", " : "") << "{\"category\": " << jsonString(deadCodeCategoryName(it.category))
           << ", \"function\": " << jsonString(it.function) << ", \"subject\": " << jsonString(it.subject)
           << ", \"message\": " << jsonString(it.message) << ", \"location\": " << jsonLoc(it.loc)
           << ", \"length\": " << it.length << "}";
    }
    os << "]}";
    return os.str();
}

}  // namespace bminor
