// bminor - B-Minor lexer / parser / AST / syntax highlighter (compiler project, phase 1)

#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>

#include "bminor/ast.h"
#include "bminor/diagnostics.h"
#include "bminor/highlighter.h"
#include "bminor/lexer.h"
#include "bminor/parser.h"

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
          "  --html <file>     write a standalone HTML page with the highlighted source\n"
          "  --no-diagnostics  do not print error messages\n"
          "  -h, --help        show this help\n"
          "\n"
          "Exit status: 0 = no errors, 1 = lexical/syntax errors found, 2 = usage / I/O error.\n";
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
    bool optNoDiag = false;
    std::string htmlPath, input;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-h" || a == "--help") { usage(std::cout); return 0; }
        else if (a == "--tokens") optTokens = true;
        else if (a == "--token-stream") optStream = true;
        else if (a == "--ast") optAst = true;
        else if (a == "--ansi") optAnsi = true;
        else if (a == "--no-diagnostics") optNoDiag = true;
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
    if (!optTokens && !optStream && !optAst && htmlPath.empty()) optAnsi = true;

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

    if (optAnsi || !htmlPath.empty()) {
        std::vector<bminor::HlCategory> cats = bminor::classifyTokens(tokens, *program, diags);
        if (optAnsi) std::cout << bminor::renderAnsi(source, tokens, cats);
        if (!htmlPath.empty()) {
            std::ofstream out(htmlPath, std::ios::binary);
            if (!out) { std::cerr << "bminor: cannot write '" << htmlPath << "'\n"; return 2; }
            out << bminor::renderHtml(source, input == "-" ? "stdin" : input, tokens, cats, diags);
        }
    }

    std::cout.flush();
    if (!optNoDiag) diags.print(std::cerr, source);
    return diags.hasErrors() ? 1 : 0;
}
