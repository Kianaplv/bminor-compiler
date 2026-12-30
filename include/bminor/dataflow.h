// dataflow.h - data-flow analyses on the control-flow graph (phase 3).
//
// Every analysis is an instance of one iterative fixed-point solver
// (solveDataflow): facts are bit sets over Cfg::vars, each block has an IN and
// an OUT set, and the solver re-applies the transfer functions until no set
// changes. Blocks are visited in reverse post-order (forward problems) or post
// order (backward problems) so that loops converge in a few passes.
//
//   Definite assignment   forward,  meet = intersection, ENTRY = parameters
//                         (+ arrays, which are zero-filled); other blocks start
//                         at "all variables" (the top of the lattice)
//   Possible assignment   forward,  meet = union       (to tell "never assigned"
//                         from "not assigned on every path" in messages)
//   Live variables        backward, meet = union, OUT[EXIT] = {} ; a read makes a
//                         variable live, a write kills it
//
// Results are stored in the Cfg (assignedIn/Out, liveIn/Out) and reported as
// diagnostics:
//   use-before-init   (warning) a read that is not preceded by a write on every path
//   missing-return    (warning) EXIT is reachable through a fall-off edge
//   dead-assignment   (warning) a written value that no path ever reads (the variable
//                     is dead right after the write)
//   unreachable-code  (warning) the first statement of every region of blocks that
//                     no path from ENTRY reaches (after a return, after a loop that
//                     never ends, ...)
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "bminor/cfg.h"
#include "bminor/diagnostics.h"

namespace bminor {

using VarSet = std::vector<bool>;

struct DataflowProblem {
    enum class Direction { Forward, Backward };
    enum class Meet { Union, Intersection };

    Direction direction = Direction::Forward;
    Meet meet = Meet::Union;
    VarSet boundary;   // IN[ENTRY] (forward) or OUT[EXIT] (backward)
    VarSet initial;    // starting value of every other block
    // OUT = transfer(block, IN) for forward problems, IN = transfer(block, OUT) for backward ones.
    std::function<VarSet(const BasicBlock&, const VarSet&)> transfer;
};

struct DataflowSolution {
    std::vector<VarSet> in, out;   // indexed by block id
    int iterations = 0;            // passes over the blocks until the fixed point
};

// Generic iterative solver. Predecessors/successors that are unreachable from
// ENTRY take part like any other block (they keep their initial value).
DataflowSolution solveDataflow(const Cfg& g, const DataflowProblem& p);

// Runs every analysis on `g`, stores the results in it and reports diagnostics.
// `source` is used for diagnostic lengths.
void analyzeFunctionFlow(Cfg& g, const std::string& source, DiagnosticEngine& diags);

// Writes (assignments, initializers, ++/--) in reachable code whose value no path
// ever reads, in source order. Needs the liveness results stored in `g`.
// Variables that are never read at all are left out (they are "unused" instead).
std::vector<const VarAccess*> findDeadAssignments(const Cfg& g);

// The reason a dead region of the CFG cannot run, for every unreachable block:
// the reason recorded at the head of its region (after return / after an
// endless loop / no path), propagated to the blocks that follow it.
std::vector<BasicBlock::DeadReason> deadRegionReasons(const Cfg& g);
// True if `b` is the first block of its dead region.
bool isDeadRegionHead(const Cfg& g, const BasicBlock& b);

// Convenience: the names of the variables in a set, e.g. "{n, x}".
std::string varSetString(const Cfg& g, const VarSet& s);

}  // namespace bminor
