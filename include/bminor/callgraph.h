// callgraph.h - program-wide static call graph (phase 3).
//
// Nodes are the functions declared in the program (definitions and
// prototype-only "external" functions). There is a directed edge f -> g when the
// body of f contains a call whose callee name the symbol table resolves to g.
// Call sites come from the CFGs, so every site knows whether its basic block is
// reachable from ENTRY: reachability queries follow only calls that can
// actually execute (a call placed after a return does not keep its callee alive).
#pragma once

#include <string>
#include <vector>

#include "bminor/cfg.h"
#include "bminor/symbol_table.h"

namespace bminor {

struct CallSite {
    SourceLoc loc;              // the callee name in the call expression
    bool reachable = true;      // the call's basic block is reachable from the caller's ENTRY
};

struct CallEdge {
    const Symbol* caller = nullptr;
    const Symbol* callee = nullptr;
    std::vector<CallSite> sites;   // in source order

    bool live() const;             // at least one site is reachable
};

class CallGraph {
public:
    std::vector<const Symbol*> functions;   // every function symbol, in declaration order
    std::vector<CallEdge> edges;            // grouped by caller, in call order
    const Symbol* entry = nullptr;          // 'main', if the program defines it

    bool isDefined(const Symbol* f) const { return f && f->hasBody; }
    const Symbol* find(const std::string& name) const;

    std::vector<const Symbol*> callees(const Symbol* f) const;   // direct callees
    std::vector<const Symbol*> callers(const Symbol* f) const;   // direct callers
    // Functions reachable from f through one or more calls (f itself only if recursive).
    // With liveOnly, calls in unreachable code are ignored.
    std::vector<const Symbol*> reachableFrom(const Symbol* f, bool liveOnly = true) const;
    bool isRecursive(const Symbol* f) const;                   // f lies on a call cycle
    // Strongly connected components that form cycles (self-recursion or mutual recursion).
    std::vector<std::vector<const Symbol*>> recursionGroups() const;
    // Defined functions that main cannot reach (empty when there is no main).
    std::vector<const Symbol*> unreachableFromEntry() const;

    std::string toText() const;
    std::string toDot() const;
    std::string toJson() const;
};

CallGraph buildCallGraph(const SymbolTable& table, const std::vector<std::unique_ptr<Cfg>>& cfgs);

}  // namespace bminor
