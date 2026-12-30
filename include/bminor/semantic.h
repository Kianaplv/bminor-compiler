// semantic.h - semantic analysis for B-Minor (phase 2).
//
// The analyzer works in two passes over the AST:
//
//   Pass 1 - declaration scan: every global variable, function prototype and
//            function definition is entered into the global scope. Prototypes and
//            definitions of the same function are merged after checking that their
//            signatures are identical; conflicting or duplicate names are reported.
//
//   Pass 2 - resolution + type checking: function bodies and initializers are
//            walked in source order. Each scope (function, block, if/else branch,
//            loop body) becomes a node of the scope tree; every identifier is bound
//            to its declaration through the scope chain, every expression node is
//            annotated with its type (Node::type), and the strict B-Minor type rules
//            are enforced. A small data-flow analysis tracks which local variables
//            are definitely initialized on every path.
//
// Collecting the globals in pass 1 does NOT make them usable before their
// declaration: like C, B-Minor requires a name (or a prototype) to be declared
// before it is used. Pass 1 only lets the analyzer explain such errors precisely
// ("declared later at 11:1; add a prototype"). Use SemanticOptions::allowForwardCalls
// to accept calls to functions that are declared later in the file.
#pragma once

#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "bminor/ast.h"
#include "bminor/callgraph.h"
#include "bminor/cfg.h"
#include "bminor/diagnostics.h"
#include "bminor/symbol_table.h"

namespace bminor {

struct SemanticOptions {
    bool allowForwardCalls = false;   // accept calls to functions declared later in the file
};

struct SemanticResult {
    SymbolTable table;
    // Byte offset of an identifier token (a use OR the name in a declaration) -> its symbol.
    std::unordered_map<std::size_t, Symbol*> symbolAt;
    // Byte offsets of identifier uses that could not be resolved.
    std::unordered_set<std::size_t> undefinedAt;
    bool allowForwardCalls = false;
    // Phase 3: the control-flow graph of every function definition (source order),
    // with the results of the data-flow analyses stored in each graph.
    std::vector<std::unique_ptr<Cfg>> cfgs;
    // Phase 3: program-wide call graph built from the call sites of the CFGs.
    CallGraph callGraph;

    const Cfg* cfgOf(const std::string& function) const;
};

// Runs both passes, then builds the CFGs and runs the data-flow analyses on them
// (use before initialization, missing return, ...). Never throws; all problems
// are reported to `diags` and the analysis continues with an error type so that
// one mistake is reported once.
std::unique_ptr<SemanticResult> analyze(const Program& program, const std::string& source,
                                        DiagnosticEngine& diags, const SemanticOptions& opts = {});

}  // namespace bminor
