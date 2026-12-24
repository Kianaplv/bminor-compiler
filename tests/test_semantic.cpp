// Phase 2 tests: symbol table, scopes, name resolution, type checking,
// diagnostics, code completion and hover.
#include <sstream>

#include "bminor/intellisense.h"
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
};

std::unique_ptr<Analysis> analyzeSrc(const std::string& src, bool forward = false) {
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

// Is there a diagnostic with this code at line:col?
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

int semanticErrors(const Analysis& a) {
    int n = 0;
    for (const auto& d : a.diags.all()) n += d.kind == DiagKind::Semantic && d.severity == Severity::Error;
    return n;
}

bool contains(const std::string& hay, const std::string& needle) { return hay.find(needle) != std::string::npos; }

std::vector<std::string> labels(const CompletionResult& r) {
    std::vector<std::string> v;
    for (const auto& it : r.items) v.push_back(it.label);
    return v;
}

bool hasLabel(const CompletionResult& r, const std::string& l) {
    for (const auto& it : r.items)
        if (it.label == l) return true;
    return false;
}

// ------------------------------------------------------------- types

void testTypes() {
    CHECK_EQ(Type::array(Type::integer(), 5)->str(), std::string("array [5] integer"));
    CHECK_EQ(Type::array(Type::array(Type::character(), 2), -1)->str(), std::string("array [] array [2] char"));
    auto f = Type::function(Type::boolean(), {Type::integer(), Type::string()});
    CHECK_EQ(f->str(), std::string("function boolean (integer, string)"));
    CHECK_EQ(f->signature(), std::string("(integer, string) -> boolean"));
    CHECK(typeEquals(*Type::array(Type::integer(), 3), *Type::array(Type::integer(), 3)));
    CHECK(!typeEquals(*Type::array(Type::integer(), 3), *Type::array(Type::integer(), 4)));
    CHECK(!typeEquals(*Type::integer(), *Type::character()));
    CHECK(argCompatible(*Type::array(Type::integer(), -1), *Type::array(Type::integer(), 7)));
    CHECK(!argCompatible(*Type::array(Type::integer(), -1), *Type::array(Type::character(), 7)));
    CHECK(!argCompatible(*Type::array(Type::integer(), 2), *Type::array(Type::integer(), 7)));
}

// ------------------------------------------------------ symbol table

void testSymbolTable() {
    // Listing 2 of the handout: function scope with the parameter, if-true branch scope.
    auto a = analyzeSrc(
        "factorial: function integer ( n: integer ) = {\n"
        "    if (n <= 1) return 1;\n"
        "    return n * factorial(n - 1);\n"
        "}\n");
    CHECK_EQ(a->diags.count(), std::size_t(0));
    const Scope* g = a->sem->table.global();
    CHECK_EQ(g->symbols.size(), std::size_t(1));
    const Symbol* f = g->lookupLocal("factorial");
    CHECK(f && f->kind == SymbolKind::Function);
    CHECK_EQ(f->signature(), std::string("(integer) -> integer"));
    CHECK_EQ(f->definitionLoc.lineCol(), std::string("1:1"));
    CHECK_EQ(f->references.size(), std::size_t(1));   // the recursive call
    CHECK_EQ(g->children.size(), std::size_t(1));
    const Scope* fs = g->children[0].get();
    CHECK_EQ(fs->title(), std::string("Function Scope [factorial]"));
    const Symbol* n = fs->lookupLocal("n");
    CHECK(n && n->kind == SymbolKind::Parameter && n->type->is(Type::Kind::Integer));
    CHECK_EQ(n->definitionLoc.lineCol(), std::string("1:31"));
    CHECK_EQ(n->references.size(), std::size_t(3));
    CHECK(n->isUsed && n->isInitialized);
    CHECK_EQ(fs->children.size(), std::size_t(1));
    CHECK_EQ(fs->children[0]->title(), std::string("Block Scope [if-true branch]"));

    std::ostringstream os;
    a->sem->table.dump(os);
    CHECK(contains(os.str(), "[function]  'factorial' : (integer) -> integer  defined at 1:1"));
    CHECK(contains(os.str(), "(no new declarations)"));
    std::string json = a->sem->table.toJson();
    for (const char* field : {"\"name\"", "\"kind\"", "\"type\"", "\"scope\"", "\"definition_loc\"", "\"references\"",
                              "\"signature\"", "\"is_initialized\"", "\"is_used\""})
        CHECK(contains(json, field));

    // Prototype + definition are merged into one symbol (two-pass strategy).
    auto b = analyzeSrc(
        "square: function integer (x: integer);\n"
        "main: function integer () = { return square(3); }\n"
        "square: function integer (n: integer) = { return n * n; }\n");
    CHECK_EQ(semanticErrors(*b), 0);
    const Symbol* sq = b->sem->table.global()->lookupLocal("square");
    CHECK(sq && sq->hasBody);
    CHECK_EQ(sq->prototypeLocs.size(), std::size_t(1));
    CHECK_EQ(sq->bodyLoc.lineCol(), std::string("3:1"));
    CHECK_EQ(sq->definitionLoc.lineCol(), std::string("1:1"));
    CHECK_EQ(sq->paramNames[0], std::string("n"));   // names come from the definition

    // Scope ranges: the innermost scope at an offset.
    auto c = analyzeSrc("f: function void () = {\n  x: integer = 1;\n  { y: integer = x; print y; }\n}\n");
    const Scope* inner = c->sem->table.scopeAt(c->src.find("print"));
    CHECK_EQ(inner->title(), std::string("Block Scope [block]"));
    CHECK(inner->lookupLocal("y") != nullptr);
    CHECK(c->sem->table.lookup(inner, "x") != nullptr);
    CHECK_EQ(c->sem->table.scopeAt(0)->title(), std::string("Function Scope [f]"));
    CHECK_EQ(c->sem->table.scopeAt(c->src.size())->title(), std::string("Global Scope"));
}

// ------------------------------------------------------ name resolution

void testResolution() {
    // Listing 3 of the handout: inner x resolves to the function-scope x, not the global.
    auto a = analyzeSrc(
        "x: integer = 10;\n"
        "\n"
        "main: function integer () = {\n"
        "    x: integer = 20;\n"
        "    if (x > 0) {\n"
        "        print x;\n"
        "    }\n"
        "    return 0;\n"
        "}\n");
    CHECK_EQ(semanticErrors(*a), 0);
    CHECK(has(*a, "shadowed-declaration", 4, 5));
    const Symbol* globalX = a->sem->table.global()->lookupLocal("x");
    std::size_t useOffset = a->src.find("print x") + 6;
    const Symbol* resolved = a->sem->symbolAt.at(useOffset);
    CHECK(resolved != globalX);
    CHECK_EQ(resolved->definitionLoc.lineCol(), std::string("4:5"));
    CHECK(globalX->references.empty());
    CHECK_EQ(resolved->references.size(), std::size_t(2));

    // undefined symbol, reported once per function, with a suggestion
    auto b = analyzeSrc(
        "main: function integer () = {\n  count: integer = 1;\n  print cuont; print cuont;\n  return 0;\n}\n");
    CHECK_EQ(countCode(*b, "undefined-symbol"), 1);
    CHECK(has(*b, "undefined-symbol", 3, 9));
    CHECK(contains(find(*b, "undefined-symbol")->message, "did you mean 'count'"));
    CHECK_EQ(find(*b, "undefined-symbol")->length, std::size_t(5));

    // duplicate declaration in one scope = error; same name in a nested scope = warning
    auto c = analyzeSrc(
        "f: function void (p: integer) = {\n"
        "  a: integer = 1;\n"
        "  a: char = 'c';\n"            // duplicate
        "  p: integer = 2;\n"           // duplicate of the parameter (same scope as in C)
        "  { a: integer = 3; print a; }\n"   // shadowing
        "  print a, p;\n"
        "}\n");
    CHECK(has(*c, "duplicate-declaration", 3, 3));
    CHECK(has(*c, "duplicate-declaration", 4, 3));
    CHECK(has(*c, "shadowed-declaration", 5, 5));
    CHECK_EQ(find(*c, "duplicate-declaration")->notes.size(), std::size_t(1));
    CHECK_EQ(find(*c, "duplicate-declaration")->notes[0].loc.lineCol(), std::string("2:3"));
    CHECK(find(*c, "shadowed-declaration")->severity == Severity::Warning);

    // global duplicates and conflicting prototypes
    auto d = analyzeSrc(
        "g: integer;\ng: boolean;\n"
        "h: function integer (a: integer);\nh: function integer (a: char);\n"
        "k: function void () = {}\nk: function void () = {}\n");
    CHECK(has(*d, "duplicate-declaration", 2, 1));
    CHECK(has(*d, "conflicting-declaration", 4, 1));
    CHECK(has(*d, "redefinition", 6, 1));

    // forward references: declaration before use (prototypes make forward calls legal)
    auto e = analyzeSrc(
        "a: function integer () = { return b(); }\n"
        "b: function integer () = { return v; }\n"
        "v: integer = 1;\n");
    CHECK(has(*e, "use-before-declaration", 1, 35));
    CHECK(has(*e, "use-before-declaration", 2, 35));
    CHECK_EQ(countCode(*e, "undefined-symbol"), 0);
    auto e2 = analyzeSrc(
        "a: function integer () = { return b(); }\n"
        "b: function integer () = { return 1; }\n", /*forward=*/true);
    CHECK_EQ(countCode(*e2, "use-before-declaration"), 0);
    auto e3 = analyzeSrc(
        "b: function integer ();\n"
        "a: function integer () = { return b(); }\n"
        "b: function integer () = { return 1; }\n");
    CHECK_EQ(semanticErrors(*e3), 0);

    // an initializer is checked before the name is bound
    auto f = analyzeSrc("x: integer = 1;\nf: function void () = { x: integer = x + 1; print x; }\n");
    CHECK_EQ(semanticErrors(*f), 0);
    CHECK(f->sem->table.global()->lookupLocal("x")->isUsed);

    // nested function declarations are rejected
    auto g = analyzeSrc("f: function void () = { g: function void () = {} }\n");
    CHECK_EQ(countCode(*g, "nested-function"), 1);
}

// ------------------------------------------------------------- types

void testTypeChecking() {
    struct Case { const char* body; const char* code; };
    // Each body goes inside main; each must produce exactly the given error code.
    const Case cases[] = {
        {"x: integer = \"hi\";", "type-mismatch"},
        {"x: integer; x = 'c';", "type-mismatch"},
        {"b: boolean = 1 + true;", "invalid-operand"},
        {"b: boolean = 1 && true;", "invalid-operand"},
        {"b: boolean = !5;", "invalid-operand"},
        {"i: integer = -true;", "invalid-operand"},
        {"b: boolean = \"a\" < \"b\";", "invalid-operand"},
        {"b: boolean = 1 == 'c';", "invalid-operand"},
        {"if (1) print 1;", "condition-not-boolean"},
        {"while (\"s\") print 1;", "condition-not-boolean"},
        {"i: integer; for (i = 0; i; i++) print i;", "condition-not-boolean"},
        {"put('a', 2);", "wrong-argument-count"},
        {"put(65);", "argument-type-mismatch"},
        {"a: array [3] integer; a['x'] = 1;", "index-not-integer"},
        {"a: array [3] integer; a[0] = true;", "type-mismatch"},
        {"a: array [3] integer; b: array [3] integer; a = b;", "array-assignment"},
        {"s: string = \"abc\"; c: char = s[1];", "not-an-array"},
        {"x: integer = 3; x(1);", "not-a-function"},
        {"x: integer = put;", "function-as-value"},
        {"return 'c';", "return-type-mismatch"},
        {"return;", "return-type-mismatch"},
        {"a: array [2] integer; print a;", "invalid-print-argument"},
        {"print put('a');", "invalid-print-argument"},
        {"a: array [2] integer = {1, 2, 3};", "initializer-mismatch"},
        {"a: array [2] integer = 5;", "initializer-mismatch"},
        {"x: integer = {1};", "initializer-mismatch"},
        {"a: array [2] integer = {1, 'c'};", "type-mismatch"},
        {"a: array [0] integer;", "invalid-array-size"},
        {"n: integer = 3; a: array [n] integer;", "invalid-array-size"},
        {"a: array [] integer;", "invalid-array-size"},
        {"b: boolean = true; b++;", "invalid-operand"},
        {"main = 1;", "invalid-assignment-target"},
        {"a: array [2] integer; b: boolean = a == a;", "invalid-operand"},
    };
    for (const Case& c : cases) {
        std::string src = std::string("put: function void (c: char);\nmain: function integer () = {\n") + c.body +
                          "\nreturn 0;\n}\n";
        auto a = analyzeSrc(src);
        int n = countCode(*a, c.code);
        if (n != 1 || semanticErrors(*a) != 1) {
            std::cerr << "  case: " << c.body << "  (expected one '" << c.code << "', got " << n << " of "
                      << semanticErrors(*a) << " semantic errors)\n";
        }
        CHECK_EQ(n, 1);
        CHECK_EQ(semanticErrors(*a), 1);
    }

    // valid programs: no semantic errors at all
    const char* valid[] = {
        "x: integer = 1 + 2 * 3 ^ 2 - 10 / 3 % 2;",
        "b: boolean = 1 < 2 && !(3 >= 4) || 'a' == 'b' || \"s\" != \"t\" || true == false;",
        "a: array [3] integer = {1, 2, 3}; a[0] = a[1] + a[2]; a[2]++;",
        "m: array [2] array [2] char = {{'a', 'b'}, {'c', 'd'}}; c: char = m[1][0]; print c;",
        "s: string = \"x\"; s = \"y\"; print s, 1, 'c', true;",
        "i: integer; for (i = 0; i < 10; i++) { print i; }",
        "x: integer; y: integer; x = y = 3; print x + y;",
        "put('z');",
    };
    for (const char* body : valid) {
        auto a = analyzeSrc(std::string("put: function void (c: char);\nmain: function integer () = {\n") + body +
                            "\nreturn 0;\n}\n");
        if (semanticErrors(*a) != 0) std::cerr << "  valid case failed: " << body << "\n";
        CHECK_EQ(semanticErrors(*a), 0);
    }

    // every expression node is annotated with its type
    auto t = analyzeSrc("f: function boolean (a: array [] integer) = { return a[0] + 1 > 2; }\n");
    std::ostringstream os;
    dumpAst(*t->ast, os);
    CHECK(contains(os.str(), "BinaryExpr(op='>') : boolean"));
    CHECK(contains(os.str(), "BinaryExpr(op='+') : integer"));
    CHECK(contains(os.str(), "IndexExpr : integer"));
    CHECK(contains(os.str(), "Identifier(name='a', loc=1:54) : array [] integer"));

    // unsized array parameters accept arrays of any size; sized ones do not
    auto u = analyzeSrc(
        "sum: function integer (a: array [] integer, n: integer);\n"
        "fix: function integer (a: array [3] integer);\n"
        "main: function integer () = {\n"
        "  p: array [5] integer;\n"
        "  return sum(p, 5) + fix(p);\n"
        "}\n");
    CHECK_EQ(semanticErrors(*u), 1);
    CHECK(has(*u, "argument-type-mismatch", 5, 26));

    // function signature rules
    auto s = analyzeSrc(
        "f: function array [3] integer ();\n"
        "main: function boolean () = { return true; }\n");
    CHECK_EQ(countCode(*s, "invalid-return-type"), 1);
    CHECK_EQ(countCode(*s, "main-signature"), 1);

    // global initializers must be constants
    auto g = analyzeSrc("a: integer = 3;\nb: integer = a + 1;\nc: integer = -5;\nd: array [2] char = {'x', 'y'};\n");
    CHECK_EQ(countCode(*g, "non-constant-initializer"), 1);
    CHECK(has(*g, "non-constant-initializer", 2, 14));

    // no cascades: one bad operand -> one error
    auto k = analyzeSrc("f: function void () = { b: boolean = true; if (b + 1 > 2 && b) print 1; }\n");
    CHECK_EQ(semanticErrors(*k), 1);
    auto k2 = analyzeSrc("f: function void () = { x: integer = nope + nope * 2; if (nope) print nope; }\n");
    CHECK_EQ(semanticErrors(*k2), 1);
    CHECK_EQ(countCode(*k2, "undefined-symbol"), 1);
}

// ------------------------------------------------ warnings / infos / flow

void testFlowAndUsage() {
    auto a = analyzeSrc(
        "sign: function integer (n: integer) = {\n"
        "  r: integer;\n"
        "  if (n > 0) r = 1; else r = -1;\n"
        "  return r;\n"                              // initialized on both paths
        "}\n"
        "partial: function integer (n: integer) = {\n"
        "  r: integer;\n"
        "  if (n > 0) { r = 1; }\n"
        "  return r;\n"                              // 9:10 maybe uninitialized
        "}\n"
        "loop: function integer (n: integer) = {\n"
        "  k: integer;\n"
        "  while (n > 0) { k = n; n--; }\n"
        "  return k;\n"                              // 14:10 loop may not run
        "}\n"
        "forever: function integer () = { for (;;) { print 1; } }\n"   // no missing-return
        "noret: function integer (n: integer) = { if (n > 0) { return 1; } }\n"
        "both: function integer (n: integer) = { if (n > 0) { return 1; } else { return 2; } }\n"
        "unused: function void (p: integer) = { q: integer = 1; }\n");
    CHECK_EQ(semanticErrors(*a), 0);
    CHECK_EQ(countCode(*a, "use-before-init"), 2);
    CHECK(has(*a, "use-before-init", 9, 10));
    CHECK(has(*a, "use-before-init", 14, 10));
    CHECK_EQ(countCode(*a, "missing-return"), 1);
    CHECK(has(*a, "missing-return", 17, 1));
    CHECK(has(*a, "unused-parameter", 19, 24));
    CHECK(has(*a, "unused-variable", 19, 40));
    CHECK(find(*a, "unused-variable")->severity == Severity::Info);
    CHECK(find(*a, "use-before-init")->severity == Severity::Warning);

    // assignment targets are writes, not reads; arrays and globals count as initialized
    auto b = analyzeSrc(
        "g: integer;\n"
        "f: function void () = { w: integer; w = 3; a: array [2] integer; print a[0], g; }\n");
    CHECK_EQ(countCode(*b, "use-before-init"), 0);
    const Symbol* w = b->sem->table.global()->children[0]->lookupLocal("w");
    CHECK(w && w->isInitialized && !w->isUsed);
    CHECK(has(*b, "unused-variable", 2, 25));

    // constant out-of-bounds index
    auto c = analyzeSrc("f: function void () = { a: array [3] integer; print a[3], a[2]; }\n");
    CHECK_EQ(countCode(*c, "index-out-of-bounds"), 1);
}

// ------------------------------------------------------------ diagnostics

void testDiagnostics() {
    auto a = analyzeSrc("x: integer = @;\nf: function void () = { y: integer = \"hi\"; print y; }\n");
    // lexical, syntax and semantic diagnostics live in the same engine
    bool lex = false, syn = false, sem = false;
    for (const auto& d : a->diags.all()) {
        lex |= d.kind == DiagKind::Lexical;
        syn |= d.kind == DiagKind::Syntax;
        sem |= d.kind == DiagKind::Semantic;
    }
    CHECK(lex && syn && sem);
    const Diagnostic* tm = find(*a, "type-mismatch");
    CHECK(tm != nullptr);
    CHECK_EQ(tm->loc.line, 2);
    CHECK_EQ(tm->loc.column, 38);
    CHECK_EQ(tm->length, std::size_t(4));   // "hi" with quotes
    CHECK_EQ(DiagnosticEngine::format(*tm),
             std::string("t.bm:2:38: error: cannot initialize 'y' of type integer with a value of type string [semantic]"));

    std::ostringstream os;
    a->diags.print(os, a->src);
    CHECK(contains(os.str(), "^~~~"));
    std::string json = a->diags.toJson();
    for (const char* f : {"\"severity\": \"error\"", "\"phase\": \"semantic\"", "\"code\": \"type-mismatch\"",
                          "\"file\": \"t.bm\"", "\"line\": 2", "\"column\": 38", "\"length\": 4"})
        CHECK(contains(json, f));
    CHECK_EQ(jsonString("a\"b\\c\n"), std::string("\"a\\\"b\\\\c\\n\""));

    // sorted by position
    auto s = a->diags.sorted();
    for (std::size_t i = 1; i < s.size(); ++i) CHECK(s[i - 1]->loc.offset <= s[i]->loc.offset);

    // warnings and infos do not count as errors
    auto b = analyzeSrc("f: function void () = { x: integer; print x; }\n");
    CHECK(!b->diags.hasErrors());
    CHECK_EQ(b->diags.count(Severity::Warning), std::size_t(1));

    // codes of phase-1 errors
    auto c = analyzeSrc("x: integer = \"open;\ny: integer = 3 $;\nf: function void () = { if (y > 0 { } }\n");
    CHECK(countCode(*c, "unterminated-string") == 1);
    CHECK(countCode(*c, "unrecognized-character") == 1);
    CHECK(countCode(*c, "missing-delimiter") >= 1);
}

// ----------------------------------------------------------- IntelliSense

void testCompletion() {
    // Listing 5 of the handout: prefix "res" inside an incomplete function body.
    const std::string src5 =
        "sum: function integer (a: integer, b: integer) = {\n"
        "    result: integer = a + b;\n"
        "    res\n"
        "}\n";
    auto a = analyzeSrc(src5);
    CompletionResult r = complete(src5, a->tokens, *a->sem, 3, 8);
    CHECK_EQ(r.prefix, std::string("res"));
    CHECK_EQ(r.items.size(), std::size_t(1));
    if (!r.items.empty()) {
        CHECK_EQ(r.items[0].label, std::string("result"));
        CHECK_EQ(r.items[0].kind, std::string("variable"));
        CHECK_EQ(r.items[0].detail, std::string("integer"));
    }

    const std::string src =
        "limit: integer = 10;\n"                                         // 1
        "add: function integer (a: integer, b: integer) = { return a + b; }\n"
        "log: function void (msg: string) = { print msg; }\n"
        "main: function integer () = {\n"                               // 4
        "    count: integer = 0;\n"
        "    label: string = \"x\";\n"
        "    flag: boolean = true;\n"
        "    while (count < limit) {\n"                                 // 8
        "        inner: integer = 1;\n"
        "        count = add(inner, c);\n"                              // 10
        "        log(l);\n"
        "        if (f) {}\n"
        "        \n"                                                    // 13
        "    }\n"
        "    later: integer = 3;\n"
        "    \n"                                                        // 16
        "    total: \n"                                                 // 17
        "    return cnt;\n"                                             // 18
        "}\n"
        "h: function \n";                                               // 20
    auto b = analyzeSrc(src);

    // statement start inside the loop: locals of every enclosing scope, globals, keywords;
    // 'later' is declared after the cursor, so it is not visible yet
    CompletionResult st = complete(src, b->tokens, *b->sem, 13, 9);
    CHECK_EQ(st.context, std::string("statement"));
    CHECK(hasLabel(st, "inner") && hasLabel(st, "count") && hasLabel(st, "limit") && hasLabel(st, "add"));
    CHECK(hasLabel(st, "log"));            // void functions are fine as statements
    CHECK(hasLabel(st, "while") && hasLabel(st, "return"));
    CHECK(!hasLabel(st, "later"));
    CHECK(!hasLabel(st, "a") && !hasLabel(st, "msg"));   // parameters of other functions
    CHECK_EQ(st.items[0].label, std::string("inner"));   // innermost scope ranks first

    // after the loop: 'inner' is out of scope
    CompletionResult st2 = complete(src, b->tokens, *b->sem, 16, 5);
    CHECK(!hasLabel(st2, "inner"));
    CHECK(hasLabel(st2, "later"));

    // argument 2 of add(a: integer, b: integer), prefix "c"
    CompletionResult arg = complete(src, b->tokens, *b->sem, 10, 29);
    CHECK_EQ(arg.context, std::string("call-argument"));
    CHECK_EQ(arg.expectedType, std::string("integer"));
    CHECK_EQ(arg.prefix, std::string("c"));
    CHECK(!arg.items.empty() && arg.items[0].label == "count" && arg.items[0].typeMatch);

    // argument of log(msg: string): string-typed symbols first, void function excluded
    CompletionResult arg2 = complete(src, b->tokens, *b->sem, 11, 14);
    CHECK_EQ(arg2.expectedType, std::string("string"));
    CHECK(!arg2.items.empty() && arg2.items[0].label == "label");
    CHECK(hasLabel(arg2, "limit"));
    CHECK(!hasLabel(arg2, "log"));

    // if condition: boolean expected, true/false offered
    CompletionResult cond = complete(src, b->tokens, *b->sem, 12, 14);
    CHECK_EQ(cond.context, std::string("condition"));
    CHECK(labels(cond) == (std::vector<std::string>{"flag", "false"}));

    // type positions
    CompletionResult ty = complete(src, b->tokens, *b->sem, 17, 12);
    CHECK_EQ(ty.context, std::string("type"));
    CHECK(hasLabel(ty, "integer") && hasLabel(ty, "string") && hasLabel(ty, "array"));
    CHECK(!hasLabel(ty, "function"));   // only at the top level
    CompletionResult rt = complete(src, b->tokens, *b->sem, 20, 13);
    CHECK_EQ(rt.context, std::string("return-type"));
    CHECK(hasLabel(rt, "void"));

    // fuzzy matching: "cnt" -> count
    CompletionResult fz = complete(src, b->tokens, *b->sem, 18, 15);
    CHECK(hasLabel(fz, "count"));
    CHECK_EQ(fz.expectedType, std::string("integer"));

    // no suggestions inside comments / strings or right after an operand
    const std::string src3 = "x: integer = 1; // comm\ns: string = \"abc\";\ny: integer = x ";
    auto c = analyzeSrc(src3);
    CHECK_EQ(complete(src3, c->tokens, *c->sem, 1, 22).context, std::string("none"));
    CHECK_EQ(complete(src3, c->tokens, *c->sem, 2, 15).context, std::string("none"));
    CHECK_EQ(complete(src3, c->tokens, *c->sem, 3, 16).items.size(), std::size_t(0));

    // a parameter type position
    const std::string src4 = "f: function void (a: ";
    auto d = analyzeSrc(src4);
    CompletionResult pt = complete(src4, d->tokens, *d->sem, 1, 22);
    CHECK_EQ(pt.contextDetail, std::string("parameter type"));
    CHECK(!hasLabel(pt, "void"));

    CHECK_EQ(offsetAt("ab\ncd", 2, 2), std::size_t(4));
    CHECK_EQ(offsetAt("ab\ncd", 1, 99), std::size_t(2));
    CHECK_EQ(offsetAt("\xD8\xB3\xD9\x84x", 1, 3), std::size_t(4));   // columns count characters
}

void testHover() {
    const std::string src =
        "x: integer = 10;\n"
        "square: function integer (n: integer);\n"
        "main: function integer () = {\n"
        "    x: integer = 20;\n"
        "    print x, square(x), y;\n"
        "    return 0;\n"
        "}\n"
        "square: function integer (v: integer) = { return v * v; }\n";
    auto a = analyzeSrc(src);
    HoverResult h = hover(a->tokens, *a->sem, src, 5, 11);   // the x in print
    CHECK(h.found);
    CHECK_EQ(h.symbol->definitionLoc.lineCol(), std::string("4:5"));   // the local, not the global
    CHECK(contains(hoverText(h), "(local variable) x: integer"));
    CHECK(contains(hoverText(h), "Function Scope [main]"));

    HoverResult hf = hover(a->tokens, *a->sem, src, 5, 15);   // square
    CHECK(hf.found && hf.symbol->kind == SymbolKind::Function);
    CHECK(contains(hoverText(hf), "square(v: integer) -> integer"));
    CHECK(contains(hoverText(hf), "prototype at: 2:1"));
    CHECK(contains(hoverText(hf), "defined at:   8:1"));
    CHECK(contains(hoverJson(hf), "\"signature\": \"(integer) -> integer\""));

    HoverResult hd = hover(a->tokens, *a->sem, src, 1, 1);    // declaration of the global
    CHECK(hd.found && hd.symbol->isGlobal());
    HoverResult hEnd = hover(a->tokens, *a->sem, src, 1, 2);  // right after the identifier
    CHECK(hEnd.found && hEnd.symbol == hd.symbol);

    HoverResult hu = hover(a->tokens, *a->sem, src, 5, 25);   // y is undefined
    CHECK(!hu.found);
    CHECK(contains(hu.message, "not declared"));
    HoverResult hk = hover(a->tokens, *a->sem, src, 6, 6);    // keyword
    CHECK(!hk.found);
}

// Robustness: analysis must never crash on garbage, and must terminate.
void testSemanticFuzz() {
    static const char* pieces[] = {
        "x", "f", "g", "integer", "boolean", "char", "string", "array", "[", "]", "function", "void", "if",
        "else", "for", "while", "return", "print", "true", "1", "'c'", "\"s\"", "(", ")", "{", "}", ",",
        ";", ":", "=", "==", "<", "&&", "+", "-", "!", "++", "^", "\n",
        "f: function integer (a: integer) = {", "x: integer = 1;", "x = f(1, 2);", "a: array [2] integer;"};
    const int np = sizeof(pieces) / sizeof(pieces[0]);
    unsigned seed = 777;
    auto next = [&]() { seed = seed * 1103515245u + 12345u; return (seed >> 16) & 0x7fff; };
    int ok = 0;
    for (int iter = 0; iter < 2000; ++iter) {
        std::string src;
        int n = static_cast<int>(next() % 40);
        for (int i = 0; i < n; ++i) { src += pieces[next() % np]; src += ' '; }
        auto a = analyzeSrc(src);
        complete(src, a->tokens, *a->sem, 1 + static_cast<int>(next() % 3), 1 + static_cast<int>(next() % 30));
        hover(a->tokens, *a->sem, src, 1, 1 + static_cast<int>(next() % 30));
        ++ok;
    }
    CHECK_EQ(ok, 2000);
}

}  // namespace

void runPhase2Tests() {
    testTypes();
    testSymbolTable();
    testResolution();
    testTypeChecking();
    testFlowAndUsage();
    testDiagnostics();
    testCompletion();
    testHover();
    testSemanticFuzz();
}
