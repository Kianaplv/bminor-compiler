// cfg.h - control-flow graphs (phase 3).
//
// One Cfg is built for every function definition. Its nodes are basic blocks:
// maximal sequences of statements that are entered at the top and left at the
// bottom, with no branch in between. Every CFG has a unique ENTRY block (block 0)
// and a unique EXIT block (block 1); both are empty markers.
//
//   if (c) S1 else S2     the block that evaluates c ends with two edges:
//                         true -> first block of S1, false -> first block of S2
//                         (or the code after the if when there is no else)
//   while (c) S           a loop-header block evaluates c: true -> body,
//                         false -> after the loop; the end of the body has a
//                         back edge to the header
//   for (i; c; s) S       i runs before the header; header evaluates c;
//                         body -> step block (s) -> back edge to the header
//   return e;             edge to EXIT (kind Return); code after it starts a
//                         new block without predecessors (unreachable)
//   end of the body       the last blocks fall off into EXIT (edge flag fallOff)
//
// Each element (statement or condition) records the local variables it reads
// and writes, in evaluation order, and the functions it calls. These facts are
// the input of the data-flow analyses (dataflow.h) and of the call graph.
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "bminor/ast.h"
#include "bminor/symbol_table.h"

namespace bminor {

// One read or write of a local variable or parameter.
struct VarAccess {
    enum class How { Read, Write, Init, Increment };   // Init: declaration initializer
    const Symbol* var = nullptr;
    How how = How::Read;
    SourceLoc loc;              // the identifier (or the declared name for Init)
    std::size_t length = 1;

    bool isDef() const { return how != How::Read; }
};

struct CfgCall {
    const Symbol* callee = nullptr;   // resolved through the symbol table (null if unresolved)
    std::string name;
    SourceLoc loc;
};

struct CfgElement {
    enum class Kind { Declaration, Expression, Print, Return, Condition, ForInit, ForStep };
    Kind kind = Kind::Expression;
    const Node* node = nullptr;       // VarDecl, Expr, PrintStmt or ReturnStmt
    const Stmt* stmt = nullptr;       // the statement this element belongs to
    SourceLoc loc;
    std::size_t endOffset = 0;
    std::string text;                 // source text, whitespace collapsed
    std::vector<VarAccess> accesses;  // in evaluation order
    std::vector<CfgCall> calls;
};

struct CfgEdge {
    enum class Kind { Normal, True, False, Back, Return };
    int from = 0, to = 0;
    Kind kind = Kind::Normal;
    bool fallOff = false;   // reaches EXIT by running off the end of the body (no return)
};
const char* edgeKindName(CfgEdge::Kind k);   // "", "true", "false", "back", "return"

struct BasicBlock {
    enum class Kind { Entry, Exit, Normal };
    // Why a block has no predecessor when it was created.
    enum class DeadReason { None, AfterReturn, AfterInfiniteLoop };

    int id = 0;
    Kind kind = Kind::Normal;
    std::string name;                 // "ENTRY", "EXIT", "B1", "B2", ...
    std::string role;                 // e.g. "if-true branch", "loop header", "for step"
    std::vector<CfgElement> elements;
    std::vector<int> out, in;         // indices into Cfg::edges
    bool reachable = true;            // reachable from ENTRY
    DeadReason deadReason = DeadReason::None;
};

struct Cfg {
    static constexpr int kEntry = 0;
    static constexpr int kExit = 1;

    std::string function;
    const FuncDecl* decl = nullptr;
    const Symbol* symbol = nullptr;   // function symbol (null if the definition was rejected)
    std::vector<BasicBlock> blocks;
    std::vector<CfgEdge> edges;
    std::vector<const Symbol*> vars; // parameters and local variables, in declaration order

    // Results of the data-flow analyses (dataflow.h), indexed by block id and then
    // by variable index; empty until the analyses have run.
    std::vector<std::vector<bool>> assignedIn, assignedOut;   // definitely assigned
    std::vector<std::vector<bool>> liveIn, liveOut;           // live variables

    int varIndex(const Symbol* s) const;   // -1 if not a local of this function
    std::vector<int> successors(int block) const;
    std::vector<int> predecessors(int block) const;
    int blockCount() const { return static_cast<int>(blocks.size()); }

    std::string toText() const;      // human readable listing
    std::string toDot() const;       // Graphviz
    std::string toJson() const;
};

// Builds the CFG of one function definition. `symbolAt` maps identifier offsets
// to symbols (SemanticResult::symbolAt).
std::unique_ptr<Cfg> buildCfg(const FuncDecl& fn, const Symbol* fnSymbol,
                              const std::unordered_map<std::size_t, Symbol*>& symbolAt,
                              const std::string& source);

// CFGs of every function definition of the program, in source order.
std::vector<std::unique_ptr<Cfg>> buildCfgs(const Program& program,
                                            const std::unordered_map<std::size_t, Symbol*>& symbolAt,
                                            const std::string& source);

}  // namespace bminor
