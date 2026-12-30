// deadcode.h - dead code detection (phase 3).
//
// Combines the call graph and the per-function CFG analyses into one report:
//
//   unreachable function   call graph: a defined function that 'main' cannot reach
//                          through calls that can actually run (without a main, a
//                          function that is never called at all)
//   unreachable block      CFG: a basic block that no path from ENTRY reaches
//                          (for example after a loop that never terminates)
//   post-return statement  CFG: a statement in a dead region that starts right
//                          after an unconditional return
//   unused variable        liveness: a local variable or parameter that is never
//                          read in reachable code (or a global that is never read)
//   dead assignment        liveness: a written value that no path reads
#pragma once

#include <string>
#include <vector>

#include "bminor/semantic.h"

namespace bminor {

struct DeadCodeItem {
    enum class Category { UnreachableFunction, UnreachableBlock, PostReturn, UnusedVariable, DeadAssignment };
    Category category = Category::UnreachableBlock;
    std::string function;     // enclosing function ("" for globals)
    std::string subject;      // function, block or variable name
    std::string message;
    SourceLoc loc;
    std::size_t length = 1;
};

const char* deadCodeCategoryName(DeadCodeItem::Category c);   // "unreachable-function", ...

struct DeadCodeReport {
    bool hasMain = false;
    std::vector<DeadCodeItem> items;   // grouped by category, then in source order

    std::size_t count(DeadCodeItem::Category c) const;
    std::string toText() const;
    std::string toJson() const;
};

DeadCodeReport findDeadCode(const SemanticResult& sem, const std::string& source);

}  // namespace bminor
