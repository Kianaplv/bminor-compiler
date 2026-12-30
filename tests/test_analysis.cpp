// Phase 3 tests: control-flow graphs, data-flow analyses, call graph and
// dead-code detection.
#include <algorithm>
#include <sstream>

#include "bminor/dataflow.h"
#include "bminor/deadcode.h"
#include "bminor/lexer.h"
#include "bminor/parser.h"
#include "bminor/semantic.h"
#include "check.h"

using namespace bminor;

namespace {

struct Analysis {
    std::string src;
    DiagnosticEngine diags;
    std::vector<Token> tokens;
    std::unique_ptr<Program> ast;
    std::unique_ptr<SemanticResult> sem;

    const Cfg& cfg(const std::string& fn) const { return *sem->cfgOf(fn); }
};

std::unique_ptr<Analysis> run(const std::string& src, bool forward = false) {
    auto a = std::make_unique<Analysis>();
    a->src = src;
    Lexer lx(src, "t.bm", a->diags);
    a->tokens = lx.tokenize();
    Parser p(a->tokens, a->diags);
    a->ast = p.parseProgram();
    SemanticOptions o;
    o.allowForwardCalls = forward;
    a->sem = analyze(*a->ast, src, a->diags, o);
    return a;
}

int countCode(const Analysis& a, const std::string& code) {
    int n = 0;
    for (const auto& d : a.diags.all()) n += d.code == code;
    return n;
}

bool has(const Analysis& a, const std::string& code, int line, int col) {
    for (const auto& d : a.diags.all())
        if (d.code == code && d.loc.line == line && d.loc.column == col) return true;
    return false;
}

const Diagnostic* find(const Analysis& a, const std::string& code) {
    for (const auto& d : a.diags.all())
        if (d.code == code) return &d;
    return nullptr;
}

bool contains(const std::string& hay, const std::string& needle) { return hay.find(needle) != std::string::npos; }

const BasicBlock& block(const Cfg& g, const std::string& name) {
    for (const auto& b : g.blocks)
        if (b.name == name) return b;
    static BasicBlock none;
    return none;
}

// Is there an edge from -> to of the given kind?
bool edge(const Cfg& g, const std::string& from, const std::string& to, CfgEdge::Kind kind) {
    for (const auto& e : g.edges)
        if (g.blocks[static_cast<std::size_t>(e.from)].name == from && g.blocks[static_cast<std::size_t>(e.to)].name == to &&
            e.kind == kind)
            return true;
    return false;
}

std::vector<std::string> names(const std::vector<const Symbol*>& v) {
    std::vector<std::string> r;
    for (const Symbol* s : v) r.push_back(s->name);
    return r;
}

std::string live(const Cfg& g, const std::string& blk, bool in) {
    const BasicBlock& b = block(g, blk);
    return varSetString(g, (in ? g.liveIn : g.liveOut)[static_cast<std::size_t>(b.id)]);
}

std::string assigned(const Cfg& g, const std::string& blk, bool in) {
    const BasicBlock& b = block(g, blk);
    return varSetString(g, (in ? g.assignedIn : g.assignedOut)[static_cast<std::size_t>(b.id)]);
}

// --------------------------------------------------------------------- CFG

void testCfgShapes() {
    // The handout's factorial example.
    auto a = run(
        "factorial: function integer (n: integer) = {\n"
        "    if (n <= 1) return 1;\n"
        "    return n * factorial(n - 1);\n"
        "}\n");
    const Cfg& f = a->cfg("factorial");
    CHECK_EQ(f.blocks.size(), std::size_t(5));    // ENTRY, EXIT, B1, B2, B3
    CHECK_EQ(f.blocks[Cfg::kEntry].name, std::string("ENTRY"));
    CHECK_EQ(f.blocks[Cfg::kExit].name, std::string("EXIT"));
    CHECK(edge(f, "ENTRY", "B1", CfgEdge::Kind::Normal));
    CHECK(edge(f, "B1", "B2", CfgEdge::Kind::True));
    CHECK(edge(f, "B1", "B3", CfgEdge::Kind::False));
    CHECK(edge(f, "B2", "EXIT", CfgEdge::Kind::Return));
    CHECK(edge(f, "B3", "EXIT", CfgEdge::Kind::Return));
    CHECK_EQ(f.edges.size(), std::size_t(5));
    CHECK_EQ(block(f, "B1").elements.size(), std::size_t(1));
    CHECK(block(f, "B1").elements[0].kind == CfgElement::Kind::Condition);
    CHECK_EQ(block(f, "B1").elements[0].text, std::string("n <= 1"));
    CHECK_EQ(block(f, "B3").elements[0].text, std::string("return n * factorial(n - 1);"));
    for (const auto& b : f.blocks) CHECK(b.reachable);
    CHECK(f.predecessors(Cfg::kEntry).empty());
    CHECK(f.successors(Cfg::kExit).empty());
    CHECK(contains(f.toText(), "B1  (if condition)"));
    CHECK(contains(f.toDot(), "n2 -> n3 [label=\"true\"]"));
    CHECK(contains(f.toJson(), "\"kind\": \"condition\""));

    // Straight-line code forms one maximal basic block; if/else joins.
    auto b = run(
        "g: function void (c: boolean) = {\n"
        "    x: integer = 1;\n"
        "    y: integer = 2;\n"
        "    if (c) { x = 3; } else { y = 4; }\n"
        "    print x, y;\n"
        "}\n");
    const Cfg& g = b->cfg("g");
    CHECK_EQ(block(g, "B1").elements.size(), std::size_t(3));   // two declarations + the condition
    CHECK(edge(g, "B1", "B2", CfgEdge::Kind::True));
    CHECK(edge(g, "B1", "B3", CfgEdge::Kind::False));
    CHECK(edge(g, "B2", "B4", CfgEdge::Kind::Normal));
    CHECK(edge(g, "B3", "B4", CfgEdge::Kind::Normal));
    CHECK_EQ(g.predecessors(block(g, "B4").id).size(), std::size_t(2));
    CHECK(edge(g, "B4", "EXIT", CfgEdge::Kind::Normal));
    CHECK(g.edges.back().fallOff);
    CHECK_EQ(block(g, "B2").role, std::string("if-true branch"));
    CHECK_EQ(block(g, "B3").role, std::string("if-false branch"));

    // if without else: the false edge goes straight to the join block
    auto c = run("h: function void (c: boolean) = { if (c) print 1; print 2; }\n");
    const Cfg& h = c->cfg("h");
    CHECK(edge(h, "B1", "B3", CfgEdge::Kind::False));
    CHECK(edge(h, "B2", "B3", CfgEdge::Kind::Normal));

    // while: header with a back edge; the loop exits on false
    auto w = run("w: function void (n: integer) = { while (n > 0) { n = n - 1; } print n; }\n");
    const Cfg& wg = w->cfg("w");
    CHECK_EQ(block(wg, "B1").role, std::string("loop header (while)"));
    CHECK(edge(wg, "B1", "B2", CfgEdge::Kind::True));
    CHECK(edge(wg, "B2", "B1", CfgEdge::Kind::Back));
    CHECK(edge(wg, "B1", "B3", CfgEdge::Kind::False));

    // for: init before the header, step block with the back edge
    auto fo = run("f: function void (n: integer) = { i: integer; for (i = 0; i < n; i++) print i; }\n");
    const Cfg& fg = fo->cfg("f");
    CHECK(block(fg, "B1").elements.back().kind == CfgElement::Kind::ForInit);
    CHECK_EQ(block(fg, "B2").role, std::string("loop header (for)"));
    CHECK(edge(fg, "B2", "B3", CfgEdge::Kind::True));
    CHECK_EQ(block(fg, "B4").role, std::string("for step"));
    CHECK(edge(fg, "B3", "B4", CfgEdge::Kind::Normal));
    CHECK(edge(fg, "B4", "B2", CfgEdge::Kind::Back));
    CHECK(edge(fg, "B2", "EXIT", CfgEdge::Kind::False));

    // return in the middle: the rest starts a block without predecessors
    auto r = run("r: function integer () = { print 1; return 2; print 3; print 4; }\n");
    const Cfg& rg = r->cfg("r");
    CHECK_EQ(rg.blocks.size(), std::size_t(4));
    const BasicBlock& dead = block(rg, "B2");
    CHECK(!dead.reachable);
    CHECK(dead.in.empty());
    CHECK(dead.deadReason == BasicBlock::DeadReason::AfterReturn);
    CHECK_EQ(dead.elements.size(), std::size_t(2));

    // loops that never end: the code after them and EXIT are unreachable
    auto inf = run("k: function void () = { for (;;) { print 1; } print 2; }\n"
                   "m: function void () = { while (true) print 1; print 2; }\n");
    for (const char* fn : {"k", "m"}) {
        const Cfg& kg = inf->cfg(fn);
        CHECK(!kg.blocks[Cfg::kExit].reachable);
        bool sawAfterLoop = false;
        for (const auto& bb : kg.blocks)
            sawAfterLoop |= !bb.reachable && bb.deadReason == BasicBlock::DeadReason::AfterInfiniteLoop;
        CHECK(sawAfterLoop);
    }
}

void testCfgAccesses() {
    auto a = run(
        "f: function integer (p: integer) = {\n"
        "    x: integer = p;\n"           // read p, init x
        "    x = x + 1;\n"                // read x, write x
        "    x++;\n"                      // read x, increment x
        "    a: array [3] integer;\n"
        "    a[x] = 2;\n"                 // reads a and x, no write of a scalar
        "    return g(x);\n"
        "}\n"
        "g: function integer (v: integer) = { return v; }\n", /*forward=*/true);
    const Cfg& f = a->cfg("f");
    const auto& els = block(f, "B1").elements;
    CHECK_EQ(els.size(), std::size_t(6));
    auto how = [](const CfgElement& el) {
        std::string s;
        for (const auto& acc : el.accesses) {
            s += acc.var->name;
            s += acc.how == VarAccess::How::Read ? "r " : acc.how == VarAccess::How::Write ? "w "
                 : acc.how == VarAccess::How::Init ? "i " : "++ ";
        }
        return s;
    };
    CHECK_EQ(how(els[0]), std::string("pr xi "));
    CHECK_EQ(how(els[1]), std::string("xr xw "));
    CHECK_EQ(how(els[2]), std::string("xr x++ "));
    CHECK_EQ(how(els[3]), std::string(""));
    CHECK_EQ(how(els[4]), std::string("ar xr "));
    CHECK_EQ(els[5].calls.size(), std::size_t(1));
    CHECK_EQ(els[5].calls[0].name, std::string("g"));
    CHECK(els[5].calls[0].callee && els[5].calls[0].callee->kind == SymbolKind::Function);
    CHECK_EQ(f.vars.size(), std::size_t(3));   // p, x, a
    CHECK_EQ(f.vars[0]->name, std::string("p"));
}

// --------------------------------------------------------------- data flow

void testDefiniteAssignment() {
    // The handout's example: x is uninitialized on the path where 'condition' is false.
    auto a = run(
        "f: function void (condition: boolean) = {\n"
        "    x: integer;\n"
        "    if (condition) { x = 42; }\n"
        "    print x;\n"
        "}\n");
    CHECK_EQ(countCode(*a, "use-before-init"), 1);
    CHECK(has(*a, "use-before-init", 4, 11));
    CHECK(contains(find(*a, "use-before-init")->message, "may be used"));
    const Cfg& f = a->cfg("f");
    CHECK_EQ(assigned(f, "B2", false), std::string("{condition, x}"));
    CHECK_EQ(assigned(f, "B3", true), std::string("{condition}"));   // intersection at the join

    auto b = run(
        "g: function void (c: boolean) = {\n"
        "    never: integer; print never;\n"                      // never assigned
        "    both: integer; if (c) both = 1; else both = 2; print both;\n"   // assigned on every path
        "    loop: integer; while (c) { loop = 1; c = false; } print loop;\n"  // loop may not run
        "    init: integer; for (init = 0; init < 3; init++) print init;\n"   // the for-init always runs
        "    print init;\n"
        "    arr: array [2] integer; print arr[0];\n"           // arrays are zero-filled
        "}\n");
    CHECK_EQ(countCode(*b, "use-before-init"), 2);
    CHECK(has(*b, "use-before-init", 2, 27));
    CHECK(contains(find(*b, "use-before-init")->message, "is used before"));
    CHECK(has(*b, "use-before-init", 4, 61));

    // no warning inside unreachable code; once per variable
    auto c = run("h: function void () = { x: integer; print x; print x; return; print x; }\n");
    CHECK_EQ(countCode(*c, "use-before-init"), 1);

    // missing return, computed from fall-off edges into EXIT
    auto d = run(
        "a: function integer (c: boolean) = { if (c) return 1; }\n"
        "b: function integer (c: boolean) = { if (c) return 1; else return 2; }\n"
        "k: function integer () = { for (;;) { print 1; } }\n"
        "v: function void () = { print 1; }\n");
    CHECK_EQ(countCode(*d, "missing-return"), 1);
    CHECK(has(*d, "missing-return", 1, 1));
}

void testLiveness() {
    auto a = run(
        "f: function integer (n: integer) = {\n"
        "    i: integer;\n"
        "    s: integer = 0;\n"
        "    for (i = 0; i < n; i++) { s = s + i; }\n"
        "    return s;\n"
        "}\n");
    const Cfg& f = a->cfg("f");
    CHECK_EQ(live(f, "B1", true), std::string("{n}"));           // i and s are written before use
    CHECK_EQ(live(f, "B2", true), std::string("{n, i, s}"));     // loop header
    CHECK_EQ(live(f, "B5", true), std::string("{s}"));           // after the loop
    CHECK_EQ(live(f, "B5", false), std::string("{}"));           // nothing is live at EXIT
    CHECK_EQ(countCode(*a, "dead-assignment"), 0);

    // dead assignments: the handout's example, overwritten values and dead ++
    auto b = run(
        "bar: function void () = {\n"
        "    y: integer = 10;\n"     // dead: overwritten before any read
        "    y = 99;\n"
        "    print y;\n"
        "    z: integer = 1;\n"      // never read: unused variable, not a dead assignment
        "    c: integer = 0;\n"
        "    c++;\n"                 // c is read by ++, but the new value is never read
        "    w: integer = 1;\n"
        "    if (y > 0) w = 2;\n"    // not dead: read below on one path
        "    print w;\n"
        "}\n");
    CHECK_EQ(countCode(*b, "dead-assignment"), 2);
    CHECK(has(*b, "dead-assignment", 2, 5));
    CHECK(has(*b, "dead-assignment", 7, 5));
    CHECK(contains(find(*b, "dead-assignment")->message, "initial value of 'y'"));
    CHECK(has(*b, "unused-variable", 5, 5));

    // the generic solver: a forward union problem ("possibly written") as a smoke test
    DataflowProblem p;
    p.direction = DataflowProblem::Direction::Forward;
    p.meet = DataflowProblem::Meet::Union;
    p.boundary.assign(f.vars.size(), false);
    p.initial.assign(f.vars.size(), false);
    p.transfer = [&f](const BasicBlock& bb, const VarSet& in) {
        VarSet out = in;
        for (const auto& el : bb.elements)
            for (const auto& acc : el.accesses)
                if (acc.isDef()) out[static_cast<std::size_t>(f.varIndex(acc.var))] = true;
        return out;
    };
    DataflowSolution sol = solveDataflow(f, p);
    CHECK(sol.iterations >= 2 && sol.iterations <= 4);
    CHECK_EQ(varSetString(f, sol.in[Cfg::kExit]), std::string("{i, s}"));
}

void testUnreachableCode() {
    // The handout's two patterns.
    auto a = run(
        "foo: function integer () = {\n"
        "    return 42;\n"
        "    print \"never\";\n"
        "}\n"
        "bar: function integer (x: integer) = {\n"
        "    if (x > 0) {\n"
        "        return x;\n"
        "        print \"skip\";\n"
        "    }\n"
        "    return 0;\n"
        "}\n");
    CHECK_EQ(countCode(*a, "unreachable-code"), 2);
    CHECK(has(*a, "unreachable-code", 3, 5));
    CHECK(has(*a, "unreachable-code", 8, 9));
    CHECK(contains(find(*a, "unreachable-code")->message, "follows a 'return'"));
    CHECK_EQ(find(*a, "unreachable-code")->length, std::size_t(14));   // print "never";

    // one message per dead region, even when it spans several blocks
    auto b = run("f: function void (c: boolean) = { return; print 1; if (c) print 2; else print 3; print 4; }\n");
    CHECK_EQ(countCode(*b, "unreachable-code"), 1);
    // after a loop that never terminates
    auto c = run("g: function void () = { while (true) { print 1; } print 2; }\n");
    CHECK_EQ(countCode(*c, "unreachable-code"), 1);
    CHECK(contains(find(*c, "unreachable-code")->message, "never terminates"));
    // a for-step that can never run is not reported on its own
    auto d = run("h: function integer (n: integer) = { i: integer; for (i = 0; i < n; i++) { return i; } return 0; }\n");
    CHECK_EQ(countCode(*d, "unreachable-code"), 0);
}

// -------------------------------------------------------------- call graph

const char* kCallProgram =
    "readarray: function void (a: array [] integer, n: integer);\n"                  // 1
    "printarray: function void (a: array [] integer, n: integer) = { print n; }\n"   // 2
    "sum: function integer (a: array [] integer, n: integer) = {\n"                  // 3
    "    if (n == 0) return 0;\n"
    "    return a[n - 1] + sum(a, n - 1);\n"
    "}\n"
    "max: function integer (a: array [] integer, n: integer) = { return a[0]; }\n"   // 7
    "process: function integer (a: array [] integer, n: integer) = {\n"              // 8
    "    return sum(a, n) + max(a, n);\n"
    "}\n"
    "pong: function integer (k: integer);\n"                                         // 11
    "ping: function integer (k: integer) = { if (k > 0) return pong(k - 1); return 0; }\n"
    "pong: function integer (k: integer) = { return ping(k); }\n"                    // 13
    "helper: function void () = { }\n"                                               // 14
    "lonely: function void () = { return; helper(); }\n"                             // 15
    "main: function integer () = {\n"                                                // 16
    "    data: array [5] integer;\n"
    "    readarray(data, 5);\n"
    "    print process(data, 5);\n"
    "    printarray(data, 5);\n"
    "    return 0;\n"
    "}\n";

void testCallGraph() {
    auto a = run(kCallProgram);
    const CallGraph& cg = a->sem->callGraph;
    CHECK_EQ(cg.functions.size(), std::size_t(10));
    CHECK(cg.entry && cg.entry->name == "main");
    const Symbol* main = cg.find("main");
    const Symbol* sum = cg.find("sum");
    const Symbol* process = cg.find("process");
    CHECK(names(cg.callees(main)) == (std::vector<std::string>{"readarray", "process", "printarray"}));
    CHECK(names(cg.callees(process)) == (std::vector<std::string>{"sum", "max"}));
    CHECK(names(cg.callers(sum)) == (std::vector<std::string>{"sum", "process"}));
    CHECK(cg.isRecursive(sum));
    CHECK(!cg.isRecursive(process));
    CHECK(!cg.isDefined(cg.find("readarray")));   // prototype only

    auto groups = cg.recursionGroups();
    CHECK_EQ(groups.size(), std::size_t(2));
    CHECK(names(groups[0]) == (std::vector<std::string>{"sum"}));
    CHECK(names(groups[1]) == (std::vector<std::string>{"pong", "ping"}));   // declaration order

    CHECK(names(cg.reachableFrom(main)) ==
          (std::vector<std::string>{"readarray", "printarray", "sum", "max", "process"}));
    CHECK(names(cg.unreachableFromEntry()) == (std::vector<std::string>{"pong", "ping", "helper", "lonely"}));

    // lonely -> helper exists, but the call sits after a return
    bool found = false;
    for (const auto& e : cg.edges) {
        if (e.caller->name == "lonely" && e.callee->name == "helper") {
            found = true;
            CHECK(!e.live());
            CHECK_EQ(e.sites.size(), std::size_t(1));
            CHECK_EQ(e.sites[0].loc.lineCol(), std::string("15:38"));
        }
    }
    CHECK(found);
    CHECK(names(cg.reachableFrom(cg.find("lonely"), true)).empty());
    CHECK(names(cg.reachableFrom(cg.find("lonely"), false)) == (std::vector<std::string>{"helper"}));

    CHECK_EQ(countCode(*a, "unreachable-function"), 4);
    CHECK(has(*a, "unreachable-function", 14, 1));

    std::string text = cg.toText();
    CHECK(contains(text, "main -> readarray"));
    CHECK(contains(text, "recursive call (self-call) in sum"));
    CHECK(contains(text, "mutually recursive: pong, ping"));
    CHECK(contains(cg.toDot(), "\"process\" -> \"sum\";"));
    CHECK(contains(cg.toJson(), "\"unreachable_from_main\": [\"pong\", \"ping\", \"helper\", \"lonely\"]"));

    // without main nothing is reported as unreachable
    auto b = run("f: function void () = { g(); }\ng: function void () = { }\n", true);
    CHECK(b->sem->callGraph.entry == nullptr);
    CHECK_EQ(countCode(*b, "unreachable-function"), 0);
}

// --------------------------------------------------------------- dead code

void testDeadCode() {
    // The handout's example (with a main that calls foo and bar).
    auto a = run(
        "helper: function void () = { }\n"
        "\n"
        "foo: function integer () = {\n"
        "    return 42;\n"
        "    x: integer = 0;\n"
        "}\n"
        "\n"
        "bar: function void () = {\n"
        "    y: integer = 10;\n"
        "    y = 99;\n"
        "    print y;\n"
        "    z: integer = 1;\n"
        "}\n"
        "main: function integer () = { bar(); return foo(); }\n");
    DeadCodeReport r = findDeadCode(*a->sem, a->src);
    CHECK(r.hasMain);
    CHECK_EQ(r.count(DeadCodeItem::Category::UnreachableFunction), std::size_t(1));
    CHECK_EQ(r.count(DeadCodeItem::Category::PostReturn), std::size_t(1));
    CHECK_EQ(r.count(DeadCodeItem::Category::UnreachableBlock), std::size_t(0));
    CHECK_EQ(r.count(DeadCodeItem::Category::UnusedVariable), std::size_t(2));   // x (dead code) and z
    CHECK_EQ(r.count(DeadCodeItem::Category::DeadAssignment), std::size_t(1));
    CHECK_EQ(r.items[0].subject, std::string("helper"));
    CHECK_EQ(r.items[0].loc.lineCol(), std::string("1:1"));
    std::string text = r.toText();
    CHECK(contains(text, "Unreachable functions (1)"));
    CHECK(contains(text, "'x: integer = 0;' follows a return"));
    CHECK(contains(text, "the initial value of 'y' is never read"));
    CHECK(contains(r.toJson(), "\"unreachable-function\": 1"));

    // unreachable block after an endless loop; unused parameter; global never read;
    // a variable read only in dead code
    auto b = run(
        "g: integer = 3;\n"
        "main: function integer () = {\n"
        "    k: integer = 1;\n"
        "    while (true) { print 1; }\n"
        "    print k;\n"
        "}\n"
        "f: function void (p: integer) = { }\n", true);
    DeadCodeReport s = findDeadCode(*b->sem, b->src);
    CHECK_EQ(s.count(DeadCodeItem::Category::UnreachableBlock), std::size_t(1));
    CHECK_EQ(s.count(DeadCodeItem::Category::PostReturn), std::size_t(0));
    bool sawK = false, sawP = false, sawG = false;
    for (const auto& it : s.items) {
        if (it.category != DeadCodeItem::Category::UnusedVariable) continue;
        sawK |= it.subject == "k" && contains(it.message, "only read in code that is never executed");
        sawP |= it.subject == "p" && contains(it.message, "parameter");
        sawG |= it.subject == "g" && contains(it.message, "global");
    }
    CHECK(sawK && sawP && sawG);

    // no main: functions that nobody calls (recursion does not count as a caller)
    auto c = run("a: function void () = { b(); }\nb: function void () = { }\nr: function void () = { r(); }\n", true);
    DeadCodeReport t = findDeadCode(*c->sem, c->src);
    CHECK(!t.hasMain);
    CHECK_EQ(t.count(DeadCodeItem::Category::UnreachableFunction), std::size_t(2));   // a and r
}

// Random programs: the CFG invariants hold and every analysis terminates.
void testCfgFuzz() {
    static const char* pieces[] = {
        "x = 1;", "y = x + 1;", "print x;", "return 0;", "return x;", "x++;",
        "if (x > 0) {", "} else {", "}", "while (x < 9) {", "for (i = 0; i < 3; i++) {",
        "for (;;) {", "while (true) {", "z: integer;", "print z;", "z = y;", "if (b) return 1;", "b = !b;", "f(x);"};
    const int np = sizeof(pieces) / sizeof(pieces[0]);
    unsigned seed = 4242;
    auto next = [&]() { seed = seed * 1103515245u + 12345u; return (seed >> 16) & 0x7fff; };
    int ok = 0;
    for (int iter = 0; iter < 1500; ++iter) {
        std::string body;
        int n = static_cast<int>(next() % 25);
        for (int i = 0; i < n; ++i) { body += pieces[next() % np]; body += ' '; }
        std::string src = "f: function integer (x: integer) = { y: integer; i: integer; b: boolean = true; " + body + " }\n";
        auto a = run(src);
        bool good = true;
        for (const auto& g : a->sem->cfgs) {
            good &= g->blocks[Cfg::kEntry].in.empty() && g->blocks[Cfg::kExit].out.empty();
            good &= g->blocks[Cfg::kEntry].reachable;
            for (std::size_t e = 0; e < g->edges.size(); ++e) {
                const CfgEdge& ed = g->edges[e];
                good &= ed.from >= 0 && ed.from < g->blockCount() && ed.to >= 0 && ed.to < g->blockCount();
                const auto& outs = g->blocks[static_cast<std::size_t>(ed.from)].out;
                good &= std::find(outs.begin(), outs.end(), static_cast<int>(e)) != outs.end();
            }
            good &= g->liveIn.size() == g->blocks.size() && g->assignedIn.size() == g->blocks.size();
            // a block reachable from ENTRY has a reachable predecessor
            for (const auto& b : g->blocks) {
                if (b.id == Cfg::kEntry || !b.reachable) continue;
                bool pred = false;
                for (int p : g->predecessors(b.id)) pred |= g->blocks[static_cast<std::size_t>(p)].reachable;
                good &= pred;
            }
        }
        findDeadCode(*a->sem, a->src);
        if (!good) std::cerr << "  fuzz case failed: " << src;
        ok += good;
    }
    CHECK_EQ(ok, 1500);
}

}  // namespace

void runPhase3AnalysisTests() {
    testCfgShapes();
    testCfgAccesses();
    testDefiniteAssignment();
    testLiveness();
    testUnreachableCode();
    testCallGraph();
    testDeadCode();
    testCfgFuzz();
}
