// bminor - B-Minor front end: lexer, parser, AST, syntax highlighter (phase 1) and
// semantic analysis, symbol table, type checker and IntelliSense services (phase 2).

#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>

#include "bminor/ast.h"
#include "bminor/diagnostics.h"
#include "bminor/highlighter.h"
#include "bminor/intellisense.h"
#include "bminor/lexer.h"
#include "bminor/parser.h"
#include "bminor/semantic.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
static void enableAnsiOnWindows() {
    SetConsoleOutputCP(CP_UTF8);
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode))
        SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}
#else
static void enableAnsiOnWindows() {}
#endif

namespace {

void usage(std::ostream& os) {
    os << "Usage: bminor [options] <file.bm | ->\n"
          "\n"
          "Options:\n"
          "  --tokens          print the token table (type, lexeme, file:line:col)\n"
          "  --token-stream    print tokens in compact form: IDENT(x) COLON KW(integer) ...\n"
          "  --ast             print the abstract syntax tree\n"
          "  --ansi            print ANSI-coloured source to stdout (default action)\n"
          "  --html <file>     write a standalone HTML page (hover an identifier for its symbol info)\n"
          "  --no-diagnostics  do not print error messages\n"
          "\n"
          "Phase 2 (semantic analysis always runs; these select what to print):\n"
          "  --check           only report diagnostics (lexical, syntax and semantic)\n"
          "  --symbols         print the hierarchical symbol table (scope tree)\n"
          "  --hover L:C       show the symbol at line L, column C\n"
          "  --complete L:C    code-completion suggestions for a cursor at line L, column C\n"
          "  --format json     machine-readable output: one JSON object on stdout with the\n"
          "                    diagnostics and the requested symbols / hover / completion\n"
          "  --json            same as --format json\n"
          "  --allow-forward-calls  accept calls to functions declared later in the file\n"
          "  -h, --help        show this help\n"
          "\n"
          "--ast prints every expression with its computed type.\n"
          "Exit status: 0 = no errors, 1 = lexical/syntax/semantic errors found, 2 = usage / I/O error.\n"
          "(Warnings and info messages do not change the exit status.)\n";
}

bool parsePos(const std::string& s, int& line, int& col) {
    std::size_t c = s.find(':');
    if (c == std::string::npos || c == 0 || c + 1 >= s.size()) return false;
    try {
        line = std::stoi(s.substr(0, c));
        col = std::stoi(s.substr(c + 1));
    } catch (...) {
        return false;
    }
    return line >= 1 && col >= 1;
}

// Tooltips (hover info) and semantic underline marks for the HTML page.
bminor::HtmlExtras htmlExtras(const std::vector<bminor::Token>& tokens, const bminor::SemanticResult& sem,
                              const bminor::DiagnosticEngine& diags) {
    bminor::HtmlExtras ex;
    for (const bminor::Token& t : tokens) {
        if (t.kind != bminor::TokenKind::IDENT) continue;
        auto it = sem.symbolAt.find(t.offset());
        if (it != sem.symbolAt.end()) {
            const bminor::Symbol& s = *it->second;
            ex.titles[t.offset()] = s.describe() + "\ndeclared at " + s.definitionLoc.lineCol() + " in " +
                                    (s.scope ? s.scope->title() : std::string("?"));
        } else if (sem.undefinedAt.count(t.offset())) {
            ex.titles[t.offset()] = "undefined symbol '" + t.lexeme + "'";
        }
    }
    for (const bminor::Diagnostic& d : diags.all()) {
        if (d.kind != bminor::DiagKind::Semantic) continue;
        std::string cls = d.severity == bminor::Severity::Error ? "err"
                          : d.severity == bminor::Severity::Warning ? "warn" : "info";
        auto it = ex.marks.find(d.loc.offset);
        if (it == ex.marks.end() || cls == "err") ex.marks[d.loc.offset] = cls;
        std::string& title = ex.titles[d.loc.offset];
        title += (title.empty() ? "" : "\n") + std::string(bminor::severityName(d.severity)) + ": " + d.message;
    }
    return ex;
}

bool readAll(const std::string& path, std::string& out) {
    if (path == "-") {
        std::ostringstream ss;
        ss << std::cin.rdbuf();
        out = ss.str();
        return true;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    bool optTokens = false, optStream = false, optAst = false, optAnsi = false;
    bool optNoDiag = false, optCheck = false, optSymbols = false, optJson = false, optForward = false;
    bool optHover = false, optComplete = false;
    int hoverLine = 0, hoverCol = 0, compLine = 0, compCol = 0;
    std::string htmlPath, input;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-h" || a == "--help") { usage(std::cout); return 0; }
        else if (a == "--tokens") optTokens = true;
        else if (a == "--token-stream") optStream = true;
        else if (a == "--ast") optAst = true;
        else if (a == "--ansi") optAnsi = true;
        else if (a == "--no-diagnostics") optNoDiag = true;
        else if (a == "--check") optCheck = true;
        else if (a == "--symbols") optSymbols = true;
        else if (a == "--json") optJson = true;
        else if (a == "--allow-forward-calls") optForward = true;
        else if (a == "--format") {
            if (i + 1 >= argc) { std::cerr << "bminor: --format needs 'text' or 'json'\n"; return 2; }
            std::string f = argv[++i];
            if (f == "json") optJson = true;
            else if (f == "text") optJson = false;
            else { std::cerr << "bminor: unknown format '" << f << "' (use text or json)\n"; return 2; }
        } else if (a == "--hover" || a == "--complete") {
            int l = 0, c = 0;
            if (i + 1 >= argc || !parsePos(argv[i + 1], l, c)) {
                std::cerr << "bminor: " << a << " needs a position LINE:COLUMN, e.g. " << a << " 3:8\n";
                return 2;
            }
            ++i;
            if (a == "--hover") { optHover = true; hoverLine = l; hoverCol = c; }
            else { optComplete = true; compLine = l; compCol = c; }
        }
        else if (a == "--html") {
            if (i + 1 >= argc) { std::cerr << "bminor: --html needs a file name\n"; return 2; }
            htmlPath = argv[++i];
        } else if (a.size() > 1 && a[0] == '-') {
            std::cerr << "bminor: unknown option '" << a << "'\n";
            usage(std::cerr);
            return 2;
        } else if (input.empty()) {
            input = a;
        } else {
            std::cerr << "bminor: only one input file is supported\n";
            return 2;
        }
    }
    if (input.empty()) { usage(std::cerr); return 2; }
    if (optJson && (optTokens || optStream || optAst || optAnsi)) {
        std::cerr << "bminor: --tokens, --token-stream, --ast and --ansi are text-only; "
                     "--format json supports --check, --symbols, --hover and --complete\n";
        return 2;
    }
    if (!optTokens && !optStream && !optAst && htmlPath.empty() && !optCheck && !optSymbols && !optHover &&
        !optComplete && !optJson)
        optAnsi = true;

    std::string source;
    if (!readAll(input, source)) {
        std::cerr << "bminor: cannot read '" << input << "'\n";
        return 2;
    }
    if (source.compare(0, 3, "\xEF\xBB\xBF") == 0) source.erase(0, 3);   // UTF-8 BOM

    enableAnsiOnWindows();

    bminor::DiagnosticEngine diags;
    bminor::Lexer lexer(source, input == "-" ? "<stdin>" : input, diags);
    std::vector<bminor::Token> tokens = lexer.tokenize();
    bminor::Parser parser(tokens, diags);
    std::unique_ptr<bminor::Program> program = parser.parseProgram();
    bminor::SemanticOptions semOpts;
    semOpts.allowForwardCalls = optForward;
    std::unique_ptr<bminor::SemanticResult> sem = bminor::analyze(*program, source, diags, semOpts);

    if (optJson) {
        std::ostream& o = std::cout;
        o << "{\n  \"file\": " << bminor::jsonString(input == "-" ? "<stdin>" : input) << ",\n"
          << "  \"summary\": {\"errors\": " << diags.count(bminor::Severity::Error)
          << ", \"warnings\": " << diags.count(bminor::Severity::Warning)
          << ", \"infos\": " << diags.count(bminor::Severity::Info) << "},\n"
          << "  \"diagnostics\": " << diags.toJson();
        if (optSymbols) o << ",\n  \"symbols\": " << sem->table.toJson();
        if (optHover)
            o << ",\n  \"hover\": " << bminor::hoverJson(bminor::hover(tokens, *sem, source, hoverLine, hoverCol));
        if (optComplete)
            o << ",\n  \"completion\": "
              << bminor::completionJson(bminor::complete(source, tokens, *sem, compLine, compCol));
        o << "\n}\n";
        if (!htmlPath.empty()) {
            std::vector<bminor::HlCategory> cats = bminor::classifyTokens(tokens, *program, diags);
            bminor::HtmlExtras ex = htmlExtras(tokens, *sem, diags);
            std::ofstream out(htmlPath, std::ios::binary);
            if (!out) { std::cerr << "bminor: cannot write '" << htmlPath << "'\n"; return 2; }
            out << bminor::renderHtml(source, input == "-" ? "stdin" : input, tokens, cats, diags, &ex);
        }
        return diags.hasErrors() ? 1 : 0;
    }

    if (optTokens) {
        for (const auto& t : tokens) {
            if (t.kind == bminor::TokenKind::END_OF_FILE) continue;
            std::string text = t.lexeme;
            for (char& c : text) if (c == '\n' || c == '\r') c = ' ';
            std::cout << t.loc.str() << "\t" << bminor::tokenKindName(t.kind)
                      << (t.malformed ? " (malformed)" : "") << "\t" << text << "\n";
        }
    }
    if (optStream) {
        for (const auto& t : tokens) std::cout << bminor::shortTokenText(t) << " ";
        std::cout << "\n";
    }
    if (optAst) bminor::dumpAst(*program, std::cout);
    if (optSymbols) sem->table.dump(std::cout);
    if (optHover) std::cout << bminor::hoverText(bminor::hover(tokens, *sem, source, hoverLine, hoverCol));
    if (optComplete) std::cout << bminor::completionText(bminor::complete(source, tokens, *sem, compLine, compCol));

    if (optAnsi || !htmlPath.empty()) {
        std::vector<bminor::HlCategory> cats = bminor::classifyTokens(tokens, *program, diags);
        if (optAnsi) std::cout << bminor::renderAnsi(source, tokens, cats);
        if (!htmlPath.empty()) {
            std::ofstream out(htmlPath, std::ios::binary);
            if (!out) { std::cerr << "bminor: cannot write '" << htmlPath << "'\n"; return 2; }
            bminor::HtmlExtras ex = htmlExtras(tokens, *sem, diags);
            out << bminor::renderHtml(source, input == "-" ? "stdin" : input, tokens, cats, diags, &ex);
        }
    }

    std::cout.flush();
    // --hover / --complete are editor queries: their diagnostics are shown only with --check.
    if ((optHover || optComplete) && !optCheck) optNoDiag = true;
    if (!optNoDiag) {
        diags.print(std::cerr, source);
        if (diags.count() > 0) {
            std::cerr << diags.count(bminor::Severity::Error) << " error(s), "
                      << diags.count(bminor::Severity::Warning) << " warning(s), "
                      << diags.count(bminor::Severity::Info) << " info message(s)\n";
        }
    }
    if ((optHover || optComplete) && !optCheck) return 0;   // the query itself succeeded
    return diags.hasErrors() ? 1 : 0;
}
