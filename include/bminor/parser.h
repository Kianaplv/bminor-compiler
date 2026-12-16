// parser.h - recursive-descent LL(1) parser (with 2-token lookahead in one place)
// for B-Minor. One function per grammar non-terminal; see docs/GRAMMAR.md.
#pragma once

#include <initializer_list>
#include <memory>
#include <vector>

#include "bminor/ast.h"
#include "bminor/diagnostics.h"
#include "bminor/token.h"

namespace bminor {

class Parser {
public:
    // `tokens` is the lexer output (comments / INVALID tokens are filtered out here).
    Parser(const std::vector<Token>& tokens, DiagnosticEngine& diags);

    // Never throws; syntax errors are reported to `diags` and parsing continues
    // (panic-mode recovery), leaving ErrorStmt / ErrorExpr nodes in the tree.
    std::unique_ptr<Program> parseProgram();

private:
    struct ParseError {};   // internal control-flow exception, always caught inside Parser

    // --- token access
    const Token& peek(std::size_t n = 0) const;
    const Token& advance();
    bool check(TokenKind k) const { return peek().kind == k; }
    bool match(TokenKind k);
    bool atEnd() const { return peek().kind == TokenKind::END_OF_FILE; }

    // --- errors
    void report(const std::string& msg, const SourceLoc& at, std::size_t tokenOffset,
                const char* code = "syntax-error");
    std::size_t prevEnd() const;   // byte offset just after the previously consumed token
    [[noreturn]] void fail(const std::string& msg);
    const Token& expect(TokenKind k, const std::string& what);          // throws
    void expectClose(TokenKind k, const std::string& what);             // reports, never throws
    SourceLoc endOfPrevious() const;

    // --- recovery
    void synchronizeStmt(std::size_t start);
    void synchronizeTopLevel(std::size_t start);
    void skipBalancedBraces();
    void skipBalancedParens();
    bool lexicalDamageBeforeCurrent() const;

    // --- declarations / types
    StmtPtr parseDeclaration();
    std::unique_ptr<TypeNode> parseTypeSpec();
    std::unique_ptr<TypeNode> parseReturnType();
    std::unique_ptr<Param> parseParam();
    ExprPtr parseInitializer();

    // --- statements
    StmtPtr parseStatement();
    StmtPtr parseStatementInner();
    std::unique_ptr<Block> parseBlock();
    StmtPtr parseIf();
    StmtPtr parseFor();
    StmtPtr parseWhile();
    StmtPtr parsePrint();
    StmtPtr parseReturn();

    // --- expressions (one function per precedence level)
    ExprPtr parseExpr();
    ExprPtr parseAssignment();
    ExprPtr parseOr();
    ExprPtr parseAnd();
    ExprPtr parseComparison();
    ExprPtr parseAdditive();
    ExprPtr parseMultiplicative();
    ExprPtr parsePower();
    ExprPtr parseUnary();
    ExprPtr parsePostfix();
    ExprPtr parsePrimary();
    ExprPtr parseLeftAssoc(ExprPtr (Parser::*next)(), std::initializer_list<TokenKind> ops);

    struct DepthGuard;

    std::vector<Token> toks_;
    std::size_t pos_ = 0;
    DiagnosticEngine& diags_;
    std::size_t lastErrOffset_ = static_cast<std::size_t>(-1);
    int depth_ = 0;
    std::vector<std::size_t> invalidOffsets_;   // offsets of INVALID tokens the parser skipped
};

}  // namespace bminor
