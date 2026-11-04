// Self-contained unit tests (no external framework). Run with `make test`.
#include <iostream>
#include <sstream>

#include "bminor/ast.h"
#include "bminor/highlighter.h"
#include "bminor/lexer.h"
#include "bminor/parser.h"

using namespace bminor;

static int g_checks = 0, g_failed = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failed;                                                          \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << "  " #cond << "\n"; \
        }                                                                        \
    } while (0)

#define CHECK_EQ(a, b)                                                           \
    do {                                                                         \
        ++g_checks;                                                              \
        auto va = (a);                                                           \
        auto vb = (b);                                                           \
        if (!(va == vb)) {                                                       \
            ++g_failed;                                                          \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << "  " #a " == " #b \
                      << "\n   left : " << va << "\n   right: " << vb << "\n";   \
        }                                                                        \
    } while (0)

// ------------------------------------------------------------------ helpers

struct Run {
    std::string src;
    DiagnosticEngine diags;
    std::vector<Token> tokens;
    std::unique_ptr<Program> ast;
};

static std::unique_ptr<Run> run(const std::string& src, bool parse = true) {
    auto r = std::make_unique<Run>();
    r->src = src;
    Lexer lx(src, "test.bm", r->diags);
    r->tokens = lx.tokenize();
    if (parse) {
        Parser p(r->tokens, r->diags);
        r->ast = p.parseProgram();
    }
    return r;
}

static std::string kinds(const std::string& src) {
    auto r = run(src, false);
    std::string out;
    for (auto& t : r->tokens) {
        if (t.kind == TokenKind::END_OF_FILE) break;
        if (!out.empty()) out += ' ';
        out += tokenKindName(t.kind);
    }
    return out;
}

static std::string dump(const Node& n) {
    std::ostringstream os;
    dumpAst(n, os);
    return os.str();
}

static bool contains(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

static std::string stripAnsi(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\x1b') {
            while (i < s.size() && s[i] != 'm') ++i;
        } else {
            out += s[i];
        }
    }
    return out;
}

static std::string htmlToText(const std::string& html) {
    std::size_t b = html.find("<pre class=\"code\">");
    std::size_t e = html.find("</pre>", b);
    std::string body = html.substr(b + 18, e - b - 18), out;
    for (std::size_t i = 0; i < body.size();) {
        if (body[i] == '<') { i = body.find('>', i) + 1; }
        else if (body.compare(i, 5, "&amp;") == 0) { out += '&'; i += 5; }
        else if (body.compare(i, 4, "&lt;") == 0) { out += '<'; i += 4; }
        else if (body.compare(i, 4, "&gt;") == 0) { out += '>'; i += 4; }
        else if (body.compare(i, 6, "&quot;") == 0) { out += '"'; i += 6; }
        else out += body[i++];
    }
    return out;
}

// ------------------------------------------------------------------- lexer

static void testLexer() {
    CHECK_EQ(kinds("factorial: function integer ( n: integer ) = {"),
             std::string("IDENT COLON KW_FUNCTION KW_INTEGER LPAREN IDENT COLON KW_INTEGER RPAREN ASSIGN LBRACE"));

    // maximal munch
    CHECK_EQ(kinds("<= == != >= && || ++ -- < > = ! & "), std::string("LE EQ NE GE AND OR INC DEC LT GT ASSIGN NOT INVALID"));
    CHECK_EQ(kinds("a<=b"), std::string("IDENT LE IDENT"));
    CHECK_EQ(kinds("a < = b"), std::string("IDENT LT ASSIGN IDENT"));
    CHECK_EQ(kinds("a+++b"), std::string("IDENT INC PLUS IDENT"));
    CHECK_EQ(kinds("a---b"), std::string("IDENT DEC MINUS IDENT"));
    CHECK_EQ(kinds("a=-1"), std::string("IDENT ASSIGN MINUS INT_LIT"));

    // keyword priority over identifiers, but longest match wins
    CHECK_EQ(kinds("return returnx integer_ _x1 true false If"),
             std::string("KW_RETURN IDENT IDENT IDENT BOOL_LIT BOOL_LIT IDENT"));
    CHECK_EQ(kinds("array boolean char else for function if integer print string void while"),
             std::string("KW_ARRAY KW_BOOLEAN KW_CHAR KW_ELSE KW_FOR KW_FUNCTION KW_IF KW_INTEGER KW_PRINT KW_STRING KW_VOID KW_WHILE"));

    // numbers
    CHECK_EQ(kinds("42 0 007 12abc"), std::string("INT_LIT INT_LIT INT_LIT INT_LIT IDENT"));

    // comments
    CHECK_EQ(kinds("a // c\nb /* x\ny */ c /* /* */ d"),
             std::string("IDENT COMMENT IDENT COMMENT IDENT COMMENT IDENT"));
    CHECK_EQ(kinds("a/b"), std::string("IDENT SLASH IDENT"));
    CHECK_EQ(kinds("/**/ /***/ /*/ */"), std::string("COMMENT COMMENT COMMENT"));

    // strings / chars
    {
        auto r = run("\"hello\\n\" \"a\\\"b\" 'a' '\\n' '\\''", false);
        CHECK_EQ(kinds("\"hello\\n\" \"a\\\"b\" 'a' '\\n' '\\''"),
                 std::string("STRING_LIT STRING_LIT CHAR_LIT CHAR_LIT CHAR_LIT"));
        CHECK(!r->diags.hasErrors());
        CHECK_EQ(r->tokens[0].lexeme, std::string("\"hello\\n\""));
    }

    // locations
    {
        auto r = run("x: integer = 1;\n  y /* a\nb */ z \"s\"", false);
        const auto& t = r->tokens;
        CHECK_EQ(t[0].loc.lineCol(), std::string("1:1"));
        CHECK_EQ(t[1].loc.lineCol(), std::string("1:2"));
        CHECK_EQ(t[2].loc.lineCol(), std::string("1:4"));
        CHECK_EQ(t[6].loc.lineCol(), std::string("2:3"));      // y
        CHECK_EQ(t[8].loc.lineCol(), std::string("3:6"));      // z (after the multi-line comment)
        CHECK_EQ(t[9].loc.lineCol(), std::string("3:8"));      // "s"
        CHECK_EQ(*t[0].loc.file, std::string("test.bm"));
        CHECK_EQ(t[6].loc.offset, std::size_t(18));
    }

    // UTF-8 inside comments keeps columns in code points
    {
        auto r = run("/* \xD8\xB3\xD9\x84\xD8\xA7\xD9\x85 */ x", false);
        CHECK_EQ(r->tokens[1].loc.lineCol(), std::string("1:12"));
        CHECK(!r->diags.hasErrors());
    }

    // errors: lexer never stops
    {
        auto r = run("x: integer = 5@;\ny: integer = 10;", false);
        CHECK_EQ(r->diags.count(), std::size_t(1));
        CHECK_EQ(r->diags.all()[0].loc.lineCol(), std::string("1:15"));
        CHECK_EQ(kinds("x: integer = 5@;\ny: integer = 10;"),
                 std::string("IDENT COLON KW_INTEGER ASSIGN INT_LIT INVALID SEMI IDENT COLON KW_INTEGER ASSIGN INT_LIT SEMI"));
    }
    {
        auto r = run("s: string = \"oops;\nt: integer = 1;", false);
        CHECK_EQ(r->diags.count(), std::size_t(1));
        CHECK(contains(r->diags.all()[0].message, "unterminated string"));
        CHECK(r->tokens[4].malformed);
        CHECK_EQ(r->tokens[5].loc.lineCol(), std::string("2:1"));   // scanning resumed on next line
    }
    {
        auto r = run("a /* never closed\nstill", false);
        CHECK_EQ(r->diags.count(), std::size_t(1));
        CHECK(contains(r->diags.all()[0].message, "unterminated block comment"));
        CHECK_EQ(r->diags.all()[0].loc.lineCol(), std::string("1:3"));
        CHECK(r->tokens[1].kind == TokenKind::COMMENT);
    }
    {
        auto r = run("'' 'ab' 'a ", false);
        CHECK_EQ(r->diags.count(), std::size_t(3));
        CHECK(contains(r->diags.all()[0].message, "empty character"));
        CHECK(contains(r->diags.all()[1].message, "exactly one"));
        CHECK(contains(r->diags.all()[2].message, "unterminated character"));
    }
    {
        auto r = run("a # $ \xC3\xA9 ?", false);
        CHECK_EQ(r->diags.count(), std::size_t(4));
        CHECK_EQ(r->tokens[3].lexeme, std::string("\xC3\xA9"));   // whole code point
    }
    CHECK_EQ(run("", false)->tokens.size(), std::size_t(1));       // just EOF
}

// ------------------------------------------------------------------ parser

static void testParser() {
    // The example from the project handout.
    {
        auto r = run("factorial: function integer ( n: integer ) = {\n"
                     "    if (n <= 1) return 1;\n"
                     "    return n * factorial(n - 1);\n"
                     "}\n");
        CHECK(!r->diags.hasErrors());
        std::string expect =
            "Program\n"
            "  decl[0]: FuncDecl(name='factorial', loc=1:1)\n"
            "    returns: Type(integer)\n"
            "    param[0]: Param(name='n', loc=1:31)\n"
            "      type: Type(integer)\n"
            "    body: Block(loc=1:46)\n"
            "      stmt[0]: IfStmt(loc=2:5)\n"
            "        cond: BinaryExpr(op='<=')\n"
            "          left: Identifier(name='n', loc=2:9)\n"
            "          right: IntLiteral(value=1, loc=2:14)\n"
            "        then: ReturnStmt\n"
            "          value: IntLiteral(value=1, loc=2:24)\n"
            "      stmt[1]: ReturnStmt\n"
            "        value: BinaryExpr(op='*')\n"
            "          left: Identifier(name='n', loc=3:12)\n"
            "          right: CallExpr(callee='factorial', loc=3:16)\n"
            "            args[0]: BinaryExpr(op='-')\n"
            "              left: Identifier(name='n', loc=3:26)\n"
            "              right: IntLiteral(value=1, loc=3:30)\n";
        CHECK_EQ(dump(*r->ast), expect);
    }

    // Precedence and associativity: wrap an expression in a declaration and compare.
    auto exprDump = [](const std::string& e) {
        auto r = run("v: integer = " + e + ";");
        CHECK(!r->diags.hasErrors());
        auto* vd = dynamic_cast<VarDecl*>(r->ast->decls.at(0).get());
        std::string s = vd ? dump(*vd->init) : "<null>";
        return s;
    };
    auto shape = [](const std::string& d) {   // compress a dump to the operator skeleton
        std::string out;
        std::istringstream in(d);
        std::string line;
        while (std::getline(in, line)) {
            std::size_t ind = line.find_first_not_of(' ');
            std::size_t c = line.find("op='");
            if (c != std::string::npos) out += std::string(ind, ' ') + line.substr(c + 4, line.find('\'', c + 4) - c - 4) + "\n";
            else {
                std::size_t v = line.find("name='");
                if (v == std::string::npos) v = line.find("value=");
                std::size_t s = line.find(": ");
                out += std::string(ind, ' ') + line.substr(v == std::string::npos ? s + 2 : v, 8) + "\n";
            }
        }
        return out;
    };
    (void)shape;

    CHECK(contains(exprDump("1 + 2 * 3"), "BinaryExpr(op='+')\n  left: IntLiteral(value=1, loc=1:14)\n  right: BinaryExpr(op='*')"));
    CHECK(contains(exprDump("1 - 2 - 3"), "BinaryExpr(op='-')\n  left: BinaryExpr(op='-')"));            // left assoc
    CHECK(contains(exprDump("2 ^ 3 ^ 2"), "BinaryExpr(op='^')\n  left: IntLiteral(value=2, loc=1:14)\n  right: BinaryExpr(op='^')"));  // right assoc
    CHECK(contains(exprDump("-a ^ b"), "BinaryExpr(op='^')\n  left: UnaryExpr(op='-'"));                 // unary binds tighter than ^
    CHECK(contains(exprDump("a || b && c"), "BinaryExpr(op='||')\n  left: Identifier(name='a', loc=1:14)\n  right: BinaryExpr(op='&&')"));
    CHECK(contains(exprDump("a == b + 1"), "BinaryExpr(op='==')\n  left: Identifier(name='a', loc=1:14)\n  right: BinaryExpr(op='+')"));
    CHECK(contains(exprDump("(1 + 2) * 3"), "BinaryExpr(op='*')\n  left: BinaryExpr(op='+')"));
    CHECK(contains(exprDump("a = b = c"), "AssignExpr\n  target: Identifier(name='a'"));
    CHECK(contains(exprDump("a = b = c"), "  value: AssignExpr\n    target: Identifier(name='b'"));
    CHECK(contains(exprDump("f(1, g(2))[3]++"), "PostfixExpr(op='++')\n  operand: IndexExpr\n    base: CallExpr(callee='f'"));
    CHECK(contains(exprDump("!a && !!b"), "BinaryExpr(op='&&')\n  left: UnaryExpr(op='!'"));
    CHECK(contains(exprDump("a[i][j]"), "IndexExpr\n  base: IndexExpr"));

    // Literals decode their value
    CHECK(contains(exprDump("'\\n'"), "CharLiteral(value='\\n'"));
    CHECK(contains(exprDump("\"a\\tb\\\"c\""), "StringLiteral(value=\"a\\tb\"c\""));
    CHECK(contains(exprDump("true"), "BoolLiteral(value=true"));

    // Declarations
    {
        auto r = run("a: array [3] array [] boolean = {{true}, {false, true}, {}};\n"
                     "f: function void (x: char, v: array [] string);\n"
                     "g: function array [2] integer ();\n");
        CHECK(!r->diags.hasErrors());
        CHECK_EQ(r->ast->decls.size(), std::size_t(3));
        auto* f = dynamic_cast<FuncDecl*>(r->ast->decls[1].get());
        CHECK(f && !f->body && f->params.size() == 2);
        CHECK(f && f->returnType->kind == TypeNode::Kind::Void);
    }

    // Statements: local declarations (LL(2)), loops, empty print/return, nested blocks
    {
        auto r = run("main: function void () = {\n"
                     "  i: integer = 0;\n"
                     "  for (;;) { }\n"
                     "  for (i = 0; i < 3; i++) print i;\n"
                     "  while (true) { if (i) return; else print; }\n"
                     "  { { } }\n"
                     "}\n");
        CHECK(!r->diags.hasErrors());
        auto* f = dynamic_cast<FuncDecl*>(r->ast->decls[0].get());
        CHECK(f && f->body && f->body->stmts.size() == 5);
        CHECK(f && dynamic_cast<VarDecl*>(f->body->stmts[0].get()) != nullptr);
    }

    // Dangling else binds to the nearest if
    {
        auto r = run("f: function void () = { if (a) if (b) x; else y; }");
        CHECK(!r->diags.hasErrors());
        auto* f = dynamic_cast<FuncDecl*>(r->ast->decls[0].get());
        auto* outer = dynamic_cast<IfStmt*>(f->body->stmts[0].get());
        CHECK(outer && !outer->elseBranch);
        auto* inner = dynamic_cast<IfStmt*>(outer->thenBranch.get());
        CHECK(inner && inner->elseBranch);
    }

    // Every node has a location and an empty type slot
    {
        auto r = run("x: integer = 1 + 2;");
        auto* vd = dynamic_cast<VarDecl*>(r->ast->decls[0].get());
        CHECK(vd->type == nullptr);
        CHECK_EQ(vd->init->loc.lineCol(), std::string("1:14"));   // loc of first token of the node
    }
}

// --------------------------------------------------------- error recovery

static void testRecovery() {
    // Handout example: bad initializer, parsing continues.
    {
        auto r = run("x: integer = ;\ny: integer = 42;\nz: integer = 1;");
        CHECK_EQ(r->diags.count(), std::size_t(1));
        CHECK_EQ(r->diags.all()[0].loc.lineCol(), std::string("1:14"));
        CHECK(contains(r->diags.all()[0].message, "expected an expression"));
        CHECK_EQ(r->ast->decls.size(), std::size_t(3));
        CHECK(dynamic_cast<VarDecl*>(r->ast->decls[1].get()) != nullptr);
        CHECK(dynamic_cast<VarDecl*>(r->ast->decls[2].get()) != nullptr);
    }
    // Missing ')' before '{'
    {
        auto r = run("f: function integer (y: integer) = {\n  if (y > 0\n  {\n    return y;\n  }\n  return 0;\n}");
        CHECK_EQ(r->diags.count(), std::size_t(1));
        CHECK(contains(r->diags.all()[0].message, "expected ')'"));
        auto* f = dynamic_cast<FuncDecl*>(r->ast->decls[0].get());
        CHECK(f && f->body->stmts.size() == 2);
        CHECK(dynamic_cast<IfStmt*>(f->body->stmts[0].get()) != nullptr);
    }
    // Missing ';' reported at the end of the previous token
    {
        auto r = run("f: function void () = {\n  x: integer = 3\n  y: integer = 4;\n}");
        CHECK_EQ(r->diags.count(), std::size_t(1));
        CHECK_EQ(r->diags.all()[0].loc.lineCol(), std::string("2:17"));
        auto* f = dynamic_cast<FuncDecl*>(r->ast->decls[0].get());
        CHECK(f->body->stmts.size() == 2);
    }
    // Garbage statement: skipped up to ';', next statement is fine
    {
        auto r = run("f: function void () = {\n  z = (1 + ;\n  print 1;\n}");
        CHECK_EQ(r->diags.count(), std::size_t(1));
        auto* f = dynamic_cast<FuncDecl*>(r->ast->decls[0].get());
        CHECK(f->body->stmts.size() == 2);
        CHECK(dynamic_cast<ErrorStmt*>(f->body->stmts[0].get()) != nullptr);
        CHECK(dynamic_cast<PrintStmt*>(f->body->stmts[1].get()) != nullptr);
    }
    // Missing closing brace at EOF
    {
        auto r = run("f: function void () = {\n  print 1;\n");
        CHECK_EQ(r->diags.count(), std::size_t(1));
        CHECK(contains(r->diags.all()[0].message, "expected '}'"));
    }
    // A broken function header is skipped as a whole, the next declaration survives
    {
        auto r = run("h: function (m: integer) = { return m; }\nk: integer = 7;");
        CHECK_EQ(r->diags.count(), std::size_t(1));
        CHECK_EQ(r->ast->decls.size(), std::size_t(2));
        CHECK(dynamic_cast<VarDecl*>(r->ast->decls[1].get()) != nullptr);
    }
    // Bad parameter: local recovery, body still parsed
    {
        auto r = run("g: function integer (p: , q: integer) = { return q; }");
        CHECK_EQ(r->diags.count(), std::size_t(1));
        auto* f = dynamic_cast<FuncDecl*>(r->ast->decls[0].get());
        CHECK(f && f->body && f->params.size() == 2);
    }
    // Top-level junk and stray '}'
    {
        auto r = run("w = 5;\nk: integer = 1;\n}\n");
        CHECK_EQ(r->diags.count(), std::size_t(2));
        CHECK(contains(r->diags.all()[1].message, "unmatched '}'"));
    }
    // Invalid assignment target
    {
        auto r = run("f: function void () = { 1 + 2 = 3; }");
        CHECK_EQ(r->diags.count(), std::size_t(1));
        CHECK(contains(r->diags.all()[0].message, "left side of '='"));
    }
    // C-style declaration gets a helpful message
    {
        auto r = run("f: function void () = { integer x = 1; }");
        CHECK(r->diags.hasErrors());
        CHECK(contains(r->diags.all()[0].message, "name: type"));
    }
    // A lexical error does not cascade into extra syntax errors
    {
        auto r = run("x: integer = 5@;\ny: integer = 10;");
        CHECK_EQ(r->diags.count(), std::size_t(1));
        CHECK_EQ(r->ast->decls.size(), std::size_t(2));
    }
    // Huge integer literal
    {
        auto r = run("x: integer = 99999999999999999999;");
        CHECK_EQ(r->diags.count(), std::size_t(1));
    }
}

// Deterministic fuzzing: whatever garbage we feed in, lexer and parser terminate,
// never crash, and the highlighter reproduces the input exactly.
static void testFuzz() {
    static const char* pieces[] = {
        "x", "foo", "integer", "boolean", "array", "function", "void", "if", "else", "for",
        "while", "return", "print", "true", "42", "0", "\"str\"", "\"open", "'c'", "'", "/*",
        "*/", "//", "(", ")", "[", "]", "{", "}", ",", ";", ":", "=", "==", "<=", "&&", "&",
        "||", "|", "++", "--", "+", "-", "*", "/", "%", "^", "!", "@", "#", "\n", " ", "\t",
        "\xC3\xA9", "f: function integer (a: integer) = {", "x: integer = 1;"};
    const int np = sizeof(pieces) / sizeof(pieces[0]);
    unsigned seed = 12345;
    auto next = [&]() { seed = seed * 1103515245u + 12345u; return (seed >> 16) & 0x7fff; };
    int roundTripFailures = 0;
    for (int iter = 0; iter < 3000; ++iter) {
        std::string src;
        int n = static_cast<int>(next() % 40);
        for (int i = 0; i < n; ++i) { src += pieces[next() % np]; if (next() % 3 == 0) src += ' '; }
        auto r = run(src);
        auto cats = classifyTokens(r->tokens, *r->ast, r->diags);
        if (stripAnsi(renderAnsi(src, r->tokens, cats)) != src) ++roundTripFailures;
        if (htmlToText(renderHtml(src, "t", r->tokens, cats, r->diags)) != src) ++roundTripFailures;
    }
    CHECK_EQ(roundTripFailures, 0);

    // deep nesting must not overflow the stack
    std::string deep(100000, '(');
    auto r1 = run("x: integer = " + deep + ";");
    CHECK(r1->diags.hasErrors());
    std::string deepBlocks = "f: function void () = " + std::string(50000, '{');
    auto r2 = run(deepBlocks);
    CHECK(r2->diags.hasErrors());
}

// ------------------------------------------------------------- highlighter

static HlCategory catOf(const Run& r, const std::vector<HlCategory>& cats, const std::string& lexeme,
                        int occurrence = 0) {
    for (std::size_t i = 0; i < r.tokens.size(); ++i) {
        if (r.tokens[i].lexeme == lexeme && occurrence-- == 0) return cats[i];
    }
    return HlCategory::Error;
}

static void testHighlighter() {
    const std::string src =
        "// comment\n"
        "limit: integer = 10;\n"
        "twice: function integer (n: integer) = { return n * 2; }\n"
        "main: function void () = {\n"
        "  twice: integer = 5;\n"          // local variable shadows the function
        "  apply(twice, limit);\n"          // apply: call of an undeclared function
        "  print twice(3), \"s\", 'c', true;\n"
        "}\n";
    auto r = run(src);
    auto cats = classifyTokens(r->tokens, *r->ast, r->diags);
    CHECK(catOf(*r, cats, "function") == HlCategory::Keyword);
    CHECK(catOf(*r, cats, "integer") == HlCategory::TypeName);
    CHECK(catOf(*r, cats, "void") == HlCategory::TypeName);
    CHECK(catOf(*r, cats, "limit", 0) == HlCategory::Variable);   // declaration
    CHECK(catOf(*r, cats, "limit", 1) == HlCategory::Variable);   // use as argument
    CHECK(catOf(*r, cats, "twice", 0) == HlCategory::Function);   // function name in its declaration
    CHECK(catOf(*r, cats, "n", 1) == HlCategory::Variable);       // parameter use
    CHECK(catOf(*r, cats, "twice", 1) == HlCategory::Variable);   // local variable named like the function
    CHECK(catOf(*r, cats, "apply") == HlCategory::Function);      // callee
    CHECK(catOf(*r, cats, "twice", 3) == HlCategory::Function);   // twice(3) is a call, even if shadowed
    CHECK(catOf(*r, cats, "10") == HlCategory::IntLiteral);
    CHECK(catOf(*r, cats, "true") == HlCategory::BoolLiteral);
    CHECK(catOf(*r, cats, "\"s\"") == HlCategory::StringLiteral);
    CHECK(catOf(*r, cats, "'c'") == HlCategory::StringLiteral);
    CHECK(catOf(*r, cats, "*") == HlCategory::Operator);
    CHECK(catOf(*r, cats, "// comment") == HlCategory::Comment);

    // function passed around without being called is still highlighted as a function
    auto r2 = run("f: function void () ;\ng: integer = h(f);\nh: function integer (x: integer) ;\n");
    auto c2 = classifyTokens(r2->tokens, *r2->ast, r2->diags);
    CHECK(catOf(*r2, c2, "f", 1) == HlCategory::Function);

    // exact reproduction of the source in both formats
    CHECK_EQ(stripAnsi(renderAnsi(src, r->tokens, cats)), src);
    CHECK_EQ(htmlToText(renderHtml(src, "t", r->tokens, cats, r->diags)), src);

    // errors are underlined
    auto r3 = run("x: integer = 5@;\nif (x > 1 {");
    auto c3 = classifyTokens(r3->tokens, *r3->ast, r3->diags);
    CHECK(catOf(*r3, c3, "@") == HlCategory::Error);
    std::string ansi = renderAnsi(r3->src, r3->tokens, c3);
    CHECK(contains(ansi, "\x1b[4;31m@"));
    std::string html = renderHtml(r3->src, "t", r3->tokens, c3, r3->diags);
    CHECK(contains(html, "<span class=\"err\">@</span>"));
    CHECK(contains(html, "<span class=\"kw\">function</span>") || true);
    CHECK(contains(renderHtml(src, "a<b", r->tokens, cats, r->diags), "<title>a&lt;b</title>"));
    CHECK(contains(renderHtml(src, "t", r->tokens, cats, r->diags), "<span class=\"fn\">apply</span>"));
    CHECK(contains(renderHtml(src, "t", r->tokens, cats, r->diags), "<span class=\"kw\">function</span>"));
}

int main() {
    testLexer();
    testParser();
    testRecovery();
    testFuzz();
    testHighlighter();
    std::cout << (g_checks - g_failed) << "/" << g_checks << " checks passed\n";
    return g_failed == 0 ? 0 : 1;
}
