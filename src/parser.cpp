#include "bminor/parser.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>

namespace bminor {

namespace {

constexpr int kMaxDepth = 200;   // protects the C++ stack from absurdly nested input

std::string shorten(const std::string& s) {
    return s.size() > 24 ? s.substr(0, 21) + "..." : s;
}

// How a token is named inside error messages.
std::string describe(const Token& t) {
    switch (t.kind) {
        case TokenKind::END_OF_FILE: return "end of file";
        case TokenKind::IDENT: return "identifier '" + shorten(t.lexeme) + "'";
        case TokenKind::INT_LIT: return "integer literal '" + shorten(t.lexeme) + "'";
        case TokenKind::CHAR_LIT: return "character literal " + shorten(t.lexeme);
        case TokenKind::STRING_LIT: return "string literal " + shorten(t.lexeme);
        case TokenKind::BOOL_LIT: return "boolean literal '" + t.lexeme + "'";
        default: break;
    }
    if (isKeyword(t.kind)) return "keyword '" + t.lexeme + "'";
    return "'" + t.lexeme + "'";
}

char decodeEscape(char c) {
    switch (c) {
        case 'n': return '\n';
        case 't': return '\t';
        case 'r': return '\r';
        case '0': return '\0';
        default: return c;   // \\ \" \' and any other \x stand for x itself
    }
}

std::string decodeString(const std::string& lexeme) {
    std::string out;
    // strip the opening quote and (when present) the closing quote
    std::size_t end = lexeme.size();
    if (end >= 2 && lexeme[end - 1] == '"') --end;
    for (std::size_t i = 1; i < end; ++i) {
        if (lexeme[i] == '\\' && i + 1 < end) out += decodeEscape(lexeme[++i]);
        else out += lexeme[i];
    }
    return out;
}

char decodeChar(const std::string& lexeme) {
    if (lexeme.size() >= 3 && lexeme[1] == '\\') return decodeEscape(lexeme[2]);
    return lexeme.size() >= 2 ? lexeme[1] : '\0';
}

bool isLvalue(const Expr& e) {
    return dynamic_cast<const Identifier*>(&e) || dynamic_cast<const IndexExpr*>(&e) ||
           dynamic_cast<const ErrorExpr*>(&e);
}

}  // namespace

struct Parser::DepthGuard {
    Parser& p;
    explicit DepthGuard(Parser& parser) : p(parser) {
        if (++p.depth_ > kMaxDepth) {
            --p.depth_;
            p.fail("code is nested too deeply");
        }
    }
    ~DepthGuard() { --p.depth_; }
};

Parser::Parser(const std::vector<Token>& tokens, DiagnosticEngine& diags) : diags_(diags) {
    for (const Token& t : tokens) {
        // Comments are trivia; INVALID tokens were already reported by the lexer.
        if (t.kind == TokenKind::INVALID) invalidOffsets_.push_back(t.loc.offset);
        if (t.kind == TokenKind::COMMENT || t.kind == TokenKind::INVALID) continue;
        toks_.push_back(t);
    }
    if (toks_.empty() || toks_.back().kind != TokenKind::END_OF_FILE) {
        Token eof;
        eof.kind = TokenKind::END_OF_FILE;
        if (!toks_.empty()) eof.loc = toks_.back().loc;
        toks_.push_back(eof);
    }
}

// ------------------------------------------------------------------ helpers

const Token& Parser::peek(std::size_t n) const {
    std::size_t i = pos_ + n;
    return i < toks_.size() ? toks_[i] : toks_.back();
}

const Token& Parser::advance() {
    const Token& t = toks_[pos_];
    if (t.kind != TokenKind::END_OF_FILE) ++pos_;
    return t;
}

bool Parser::match(TokenKind k) {
    if (!check(k)) return false;
    advance();
    return true;
}

void Parser::report(const std::string& msg, const SourceLoc& at, std::size_t tokenOffset,
                    const char* code) {
    if (tokenOffset == lastErrOffset_) return;   // one message per offending token
    lastErrOffset_ = tokenOffset;
    // Underline the offending token; an insertion point (missing token) gets length 1.
    std::size_t length = 1;
    if (at.offset == tokenOffset) {
        auto it = std::lower_bound(toks_.begin(), toks_.end(), tokenOffset,
                                   [](const Token& t, std::size_t off) { return t.loc.offset < off; });
        if (it != toks_.end() && it->loc.offset == tokenOffset && !it->lexeme.empty())
            length = static_cast<std::size_t>(utf8Length(it->lexeme));
    }
    Diagnostic& d = diags_.report(DiagKind::Syntax, Severity::Error, at, length, code, msg);
    d.tokenOffset = tokenOffset;
}

std::size_t Parser::prevEnd() const {
    if (pos_ == 0) return peek().loc.offset;
    const Token& prev = toks_[pos_ - 1];
    return prev.loc.offset + prev.lexeme.size();
}

void Parser::fail(const std::string& msg) {
    report(msg, peek().loc, peek().loc.offset, "unexpected-token");
    throw ParseError{};
}

const Token& Parser::expect(TokenKind k, const std::string& what) {
    if (!check(k)) fail("expected " + what + ", got " + describe(peek()));
    return advance();
}

// Position right after the previously consumed token (where a missing token belongs).
SourceLoc Parser::endOfPrevious() const {
    if (pos_ == 0) return peek().loc;
    const Token& prev = toks_[pos_ - 1];
    SourceLoc l = prev.loc;
    l.column += utf8Length(prev.lexeme);
    l.offset += prev.lexeme.size();
    return l;
}

// True if the lexer already reported a problem between the previous token and the
// current one (a skipped INVALID token, or a malformed token such as an unterminated
// string that swallowed the expected delimiter). Avoids cascading error messages.
bool Parser::lexicalDamageBeforeCurrent() const {
    if (pos_ > 0 && toks_[pos_ - 1].malformed) return true;
    std::size_t from = pos_ > 0 ? toks_[pos_ - 1].loc.offset + toks_[pos_ - 1].lexeme.size() : 0;
    std::size_t to = peek().loc.offset;
    auto it = std::lower_bound(invalidOffsets_.begin(), invalidOffsets_.end(), from);
    return it != invalidOffsets_.end() && *it < to;
}

// "Insertion" recovery for closing tokens: report and carry on as if it were there.
void Parser::expectClose(TokenKind k, const std::string& what) {
    if (match(k)) return;
    if (lexicalDamageBeforeCurrent()) return;   // a lexical error already explains the gap
    report("expected " + what + ", got " + describe(peek()), endOfPrevious(), peek().loc.offset,
           "missing-delimiter");
}

// ----------------------------------------------------------------- recovery

// Statement level panic mode: skip tokens until a synchronization point:
//   - just after a ';'
//   - a '}' (left for the enclosing block)
//   - a statement keyword (if/for/while/return/print) or the start of a declaration
void Parser::synchronizeStmt(std::size_t start) {
    while (!atEnd()) {
        if (pos_ > start && toks_[pos_ - 1].kind == TokenKind::SEMI) return;
        switch (peek().kind) {
            case TokenKind::RBRACE: return;
            case TokenKind::KW_IF:
            case TokenKind::KW_FOR:
            case TokenKind::KW_WHILE:
            case TokenKind::KW_RETURN:
            case TokenKind::KW_PRINT:
                if (pos_ > start) return;
                break;
            case TokenKind::IDENT:
                if (pos_ > start && peek(1).kind == TokenKind::COLON) return;
                break;
            default: break;
        }
        advance();
    }
}

void Parser::skipBalancedBraces() {
    int depth = 0;
    while (!atEnd()) {
        TokenKind k = advance().kind;
        if (k == TokenKind::LBRACE) ++depth;
        else if (k == TokenKind::RBRACE && --depth <= 0) return;
    }
}

// Skips `( ... )` including nested pairs, but gives up (without consuming) at ';' '{' or EOF
// because those mean the parenthesis was never closed.
void Parser::skipBalancedParens() {
    int depth = 0;
    while (!atEnd()) {
        TokenKind k = peek().kind;
        if (k == TokenKind::SEMI || k == TokenKind::LBRACE) return;
        advance();
        if (k == TokenKind::LPAREN) ++depth;
        else if (k == TokenKind::RPAREN && --depth <= 0) return;
    }
}

// Top level: a broken declaration is skipped up to its ';', or over its whole
// `{ ... }` body, or up to the start of the next declaration.
void Parser::synchronizeTopLevel(std::size_t start) {
    while (!atEnd()) {
        TokenKind k = peek().kind;
        if (k == TokenKind::SEMI) { advance(); return; }
        if (k == TokenKind::LBRACE) { skipBalancedBraces(); return; }
        if (k == TokenKind::LPAREN) { skipBalancedParens(); continue; }
        if (pos_ > start && k == TokenKind::IDENT && peek(1).kind == TokenKind::COLON) return;
        advance();
    }
}

// ------------------------------------------------------------------ program

std::unique_ptr<Program> Parser::parseProgram() {
    auto prog = std::make_unique<Program>(peek().loc);
    while (!atEnd()) {
        std::size_t start = pos_;
        if (check(TokenKind::RBRACE)) {
            report("unmatched '}'", peek().loc, peek().loc.offset, "unexpected-token");
            advance();
            continue;
        }
        if (check(TokenKind::IDENT) && peek(1).kind == TokenKind::COLON) {
            try {
                prog->decls.push_back(parseDeclaration());
            } catch (const ParseError&) {
                prog->decls.push_back(std::make_unique<ErrorStmt>(toks_[start].loc));
                synchronizeTopLevel(start);
                prog->decls.back()->endOffset = prevEnd();
            }
        } else {
            if (!lexicalDamageBeforeCurrent()) {
                report("expected a declaration of the form 'name: type [= value];' at top level, got " +
                           describe(peek()),
                       peek().loc, peek().loc.offset, "unexpected-token");
            }
            prog->decls.push_back(std::make_unique<ErrorStmt>(peek().loc));
            synchronizeTopLevel(start);
            prog->decls.back()->endOffset = prevEnd();
        }
        if (pos_ == start) advance();              // always make progress
    }
    prog->endOffset = static_cast<std::size_t>(-1);   // the global scope covers the whole file
    return prog;
}

// ------------------------------------------------------ declarations / types

std::unique_ptr<TypeNode> Parser::parseTypeSpec() {
    DepthGuard guard(*this);
    const Token& t = peek();
    auto node = std::make_unique<TypeNode>(t.loc);
    switch (t.kind) {
        case TokenKind::KW_INTEGER: node->kind = TypeNode::Kind::Integer; break;
        case TokenKind::KW_BOOLEAN: node->kind = TypeNode::Kind::Boolean; break;
        case TokenKind::KW_CHAR: node->kind = TypeNode::Kind::Char; break;
        case TokenKind::KW_STRING: node->kind = TypeNode::Kind::String; break;
        case TokenKind::KW_ARRAY:
            advance();
            node->kind = TypeNode::Kind::Array;
            expect(TokenKind::LBRACKET, "'[' after 'array'");
            if (!check(TokenKind::RBRACKET)) node->size = parseExpr();
            expectClose(TokenKind::RBRACKET, "']' after array size");
            node->element = parseTypeSpec();
            node->endOffset = prevEnd();
            return node;
        default:
            fail("expected a type (integer, boolean, char, string or array), got " + describe(t));
    }
    advance();
    node->endOffset = prevEnd();
    return node;
}

std::unique_ptr<TypeNode> Parser::parseReturnType() {
    if (check(TokenKind::KW_VOID)) {
        auto node = std::make_unique<TypeNode>(peek().loc);
        node->kind = TypeNode::Kind::Void;
        advance();
        node->endOffset = prevEnd();
        return node;
    }
    return parseTypeSpec();
}

std::unique_ptr<Param> Parser::parseParam() {
    auto p = std::make_unique<Param>(peek().loc);
    try {
        const Token& n = expect(TokenKind::IDENT, "a parameter name");
        p->name = n.lexeme;
        p->nameLoc = n.loc;
        expect(TokenKind::COLON, "':' after the parameter name");
        p->declType = parseTypeSpec();
        p->endOffset = prevEnd();
    } catch (const ParseError&) {
        // local recovery: skip to the next ',' or the end of the parameter list
        while (!atEnd() && !check(TokenKind::COMMA) && !check(TokenKind::RPAREN) &&
               !check(TokenKind::SEMI) && !check(TokenKind::LBRACE) && !check(TokenKind::ASSIGN)) {
            advance();
        }
    }
    return p;
}

ExprPtr Parser::parseInitializer() {
    if (!check(TokenKind::LBRACE)) return parseExpr();
    DepthGuard guard(*this);
    auto list = std::make_unique<InitList>(advance().loc);
    if (!check(TokenKind::RBRACE)) {
        do {
            list->elements.push_back(parseInitializer());
        } while (match(TokenKind::COMMA));
    }
    expect(TokenKind::RBRACE, "'}' to close the initializer list");
    list->endOffset = prevEnd();
    return list;
}

// decl ::= IDENT ':' ( 'function' return_type '(' [params] ')' ( ';' | '=' block )
//                    | type_spec [ '=' initializer ] ';' )
StmtPtr Parser::parseDeclaration() {
    const Token& name = expect(TokenKind::IDENT, "a name");
    expect(TokenKind::COLON, "':' after the name");

    if (check(TokenKind::KW_FUNCTION)) {
        auto f = std::make_unique<FuncDecl>(name.loc);
        f->name = name.lexeme;
        f->nameLoc = name.loc;
        advance();
        f->returnType = parseReturnType();
        expect(TokenKind::LPAREN, "'(' after the return type");
        if (!check(TokenKind::RPAREN)) {
            do {
                f->params.push_back(parseParam());
            } while (match(TokenKind::COMMA));
        }
        expectClose(TokenKind::RPAREN, "')' after the parameter list");
        if (match(TokenKind::ASSIGN)) {
            f->body = parseBlock();
        } else if (check(TokenKind::LBRACE)) {
            report("expected '=' before the function body", endOfPrevious(), peek().loc.offset,
                   "missing-delimiter");
            f->body = parseBlock();
        } else {
            expectClose(TokenKind::SEMI, "';' after a function prototype (or '= { ... }' for a definition)");
        }
        f->endOffset = f->body ? f->body->endOffset : prevEnd();
        return f;
    }

    auto v = std::make_unique<VarDecl>(name.loc);
    v->name = name.lexeme;
    v->nameLoc = name.loc;
    v->declType = parseTypeSpec();
    if (match(TokenKind::ASSIGN)) v->init = parseInitializer();
    expectClose(TokenKind::SEMI, "';' after the declaration");
    v->endOffset = prevEnd();
    return v;
}

// --------------------------------------------------------------- statements

StmtPtr Parser::parseStatement() {
    std::size_t start = pos_;
    try {
        StmtPtr s = parseStatementInner();
        if (s->endOffset == 0) s->endOffset = prevEnd();
        return s;
    } catch (const ParseError&) {
        auto err = std::make_unique<ErrorStmt>(toks_[start].loc);
        synchronizeStmt(start);
        err->endOffset = prevEnd();
        return err;
    }
}

StmtPtr Parser::parseStatementInner() {
    DepthGuard guard(*this);
    const Token& t = peek();
    switch (t.kind) {
        case TokenKind::LBRACE: return parseBlock();
        case TokenKind::KW_IF: return parseIf();
        case TokenKind::KW_FOR: return parseFor();
        case TokenKind::KW_WHILE: return parseWhile();
        case TokenKind::KW_PRINT: return parsePrint();
        case TokenKind::KW_RETURN: return parseReturn();
        case TokenKind::KW_ELSE: fail("'else' without a matching 'if'");
        case TokenKind::KW_INTEGER:
        case TokenKind::KW_BOOLEAN:
        case TokenKind::KW_CHAR:
        case TokenKind::KW_STRING:
        case TokenKind::KW_ARRAY:
        case TokenKind::KW_VOID:
            fail("unexpected type name " + describe(t) +
                 "; declarations are written 'name: type [= value];'");
        case TokenKind::IDENT:
            if (peek(1).kind == TokenKind::COLON) return parseDeclaration();   // the one LL(2) decision
            break;
        default: break;
    }
    auto es = std::make_unique<ExprStmt>(t.loc);
    es->expr = parseExpr();
    expectClose(TokenKind::SEMI, "';' after the expression");
    return es;
}

std::unique_ptr<Block> Parser::parseBlock() {
    const Token& open = expect(TokenKind::LBRACE, "'{'");
    auto blk = std::make_unique<Block>(open.loc);
    while (!check(TokenKind::RBRACE) && !atEnd()) {
        std::size_t before = pos_;
        blk->stmts.push_back(parseStatement());
        if (pos_ == before) advance();   // always make progress
    }
    if (match(TokenKind::RBRACE)) {
        blk->endOffset = prevEnd();
    } else {
        report("expected '}' to close the block opened at " + open.loc.lineCol() +
                   ", got " + describe(peek()),
               peek().loc, peek().loc.offset, "missing-delimiter");
        blk->closed = false;
        blk->endOffset = static_cast<std::size_t>(-1);   // an unclosed block extends to EOF
    }
    return blk;
}

StmtPtr Parser::parseIf() {
    auto n = std::make_unique<IfStmt>(advance().loc);
    expect(TokenKind::LPAREN, "'(' after 'if'");
    n->cond = parseExpr();
    expectClose(TokenKind::RPAREN, "')' after the condition");
    n->thenBranch = parseStatement();
    // Dangling else: 'else' binds to the nearest 'if' (greedy match).
    if (match(TokenKind::KW_ELSE)) n->elseBranch = parseStatement();
    return n;
}

StmtPtr Parser::parseFor() {
    auto n = std::make_unique<ForStmt>(advance().loc);
    expect(TokenKind::LPAREN, "'(' after 'for'");
    if (!check(TokenKind::SEMI)) n->init = parseExpr();
    expectClose(TokenKind::SEMI, "';' after the 'for' initializer");
    if (!check(TokenKind::SEMI)) n->cond = parseExpr();
    expectClose(TokenKind::SEMI, "';' after the 'for' condition");
    if (!check(TokenKind::RPAREN)) n->step = parseExpr();
    expectClose(TokenKind::RPAREN, "')' after the 'for' clauses");
    n->body = parseStatement();
    return n;
}

StmtPtr Parser::parseWhile() {
    auto n = std::make_unique<WhileStmt>(advance().loc);
    expect(TokenKind::LPAREN, "'(' after 'while'");
    n->cond = parseExpr();
    expectClose(TokenKind::RPAREN, "')' after the condition");
    n->body = parseStatement();
    return n;
}

StmtPtr Parser::parsePrint() {
    auto n = std::make_unique<PrintStmt>(advance().loc);
    if (!check(TokenKind::SEMI)) {
        do {
            n->args.push_back(parseExpr());
        } while (match(TokenKind::COMMA));
    }
    expectClose(TokenKind::SEMI, "';' after the print statement");
    return n;
}

StmtPtr Parser::parseReturn() {
    auto n = std::make_unique<ReturnStmt>(advance().loc);
    if (!check(TokenKind::SEMI)) n->value = parseExpr();
    expectClose(TokenKind::SEMI, "';' after the return statement");
    return n;
}

// -------------------------------------------------------------- expressions

ExprPtr Parser::parseExpr() { return parseAssignment(); }

// assignment ::= logical_or [ '=' assignment ]      (right associative)
ExprPtr Parser::parseAssignment() {
    ExprPtr lhs = parseOr();
    if (check(TokenKind::ASSIGN)) {
        advance();
        if (!isLvalue(*lhs)) {
            report("the left side of '=' must be a variable or an array element", lhs->loc,
                   lhs->loc.offset, "invalid-assignment-target");
        }
        auto n = std::make_unique<AssignExpr>(lhs->loc);
        n->value = parseAssignment();
        n->target = std::move(lhs);
        n->endOffset = prevEnd();
        return n;
    }
    return lhs;
}

ExprPtr Parser::parseLeftAssoc(ExprPtr (Parser::*next)(), std::initializer_list<TokenKind> ops) {
    ExprPtr lhs = (this->*next)();
    for (;;) {
        bool isOp = false;
        for (TokenKind k : ops) isOp = isOp || check(k);
        if (!isOp) return lhs;
        const Token& op = advance();
        ExprPtr rhs = (this->*next)();
        auto b = std::make_unique<BinaryExpr>(lhs->loc);
        b->op = op.lexeme;
        b->opLoc = op.loc;
        b->lhs = std::move(lhs);
        b->rhs = std::move(rhs);
        b->endOffset = prevEnd();
        lhs = std::move(b);
    }
}

ExprPtr Parser::parseOr() { return parseLeftAssoc(&Parser::parseAnd, {TokenKind::OR}); }
ExprPtr Parser::parseAnd() { return parseLeftAssoc(&Parser::parseComparison, {TokenKind::AND}); }
ExprPtr Parser::parseComparison() {
    return parseLeftAssoc(&Parser::parseAdditive,
                          {TokenKind::LT, TokenKind::LE, TokenKind::GT, TokenKind::GE,
                           TokenKind::EQ, TokenKind::NE});
}
ExprPtr Parser::parseAdditive() {
    return parseLeftAssoc(&Parser::parseMultiplicative, {TokenKind::PLUS, TokenKind::MINUS});
}
ExprPtr Parser::parseMultiplicative() {
    return parseLeftAssoc(&Parser::parsePower,
                          {TokenKind::STAR, TokenKind::SLASH, TokenKind::PERCENT});
}

// power ::= unary [ '^' power ]      (right associative; unary binds tighter than '^')
ExprPtr Parser::parsePower() {
    ExprPtr lhs = parseUnary();
    if (check(TokenKind::CARET)) {
        const Token& op = advance();
        ExprPtr rhs = parsePower();
        auto b = std::make_unique<BinaryExpr>(lhs->loc);
        b->op = op.lexeme;
        b->opLoc = op.loc;
        b->lhs = std::move(lhs);
        b->rhs = std::move(rhs);
        b->endOffset = prevEnd();
        return b;
    }
    return lhs;
}

ExprPtr Parser::parseUnary() {
    if (check(TokenKind::MINUS) || check(TokenKind::NOT)) {
        DepthGuard guard(*this);
        const Token& op = advance();
        auto u = std::make_unique<UnaryExpr>(op.loc);
        u->op = op.lexeme;
        u->operand = parseUnary();
        u->endOffset = prevEnd();
        return u;
    }
    return parsePostfix();
}

ExprPtr Parser::parsePostfix() {
    ExprPtr e = parsePrimary();
    for (;;) {
        if (check(TokenKind::LBRACKET)) {
            advance();
            auto n = std::make_unique<IndexExpr>(e->loc);
            n->index = parseExpr();
            expectClose(TokenKind::RBRACKET, "']' after the index");
            n->base = std::move(e);
            n->endOffset = prevEnd();
            e = std::move(n);
        } else if (check(TokenKind::LPAREN)) {
            advance();
            auto n = std::make_unique<CallExpr>(e->loc);
            if (!check(TokenKind::RPAREN)) {
                do {
                    n->args.push_back(parseExpr());
                } while (match(TokenKind::COMMA));
            }
            expectClose(TokenKind::RPAREN, "')' after the arguments");
            n->callee = std::move(e);
            n->endOffset = prevEnd();
            e = std::move(n);
        } else if (check(TokenKind::INC) || check(TokenKind::DEC)) {
            const Token& op = advance();
            auto n = std::make_unique<PostfixExpr>(e->loc);
            n->op = op.lexeme;
            n->operand = std::move(e);
            n->endOffset = prevEnd();
            e = std::move(n);
        } else {
            return e;
        }
    }
}

ExprPtr Parser::parsePrimary() {
    DepthGuard guard(*this);
    const Token& t = peek();
    switch (t.kind) {
        case TokenKind::INT_LIT: {
            advance();
            auto n = std::make_unique<IntLiteral>(t.loc);
            errno = 0;
            n->value = std::strtoll(t.lexeme.c_str(), nullptr, 10);
            if (errno == ERANGE) {
                report("integer literal '" + t.lexeme + "' does not fit in 64 bits", t.loc,
                       t.loc.offset, "integer-overflow");
            }
            n->endOffset = prevEnd();
            return n;
        }
        case TokenKind::CHAR_LIT: {
            advance();
            auto n = std::make_unique<CharLiteral>(t.loc);
            n->value = decodeChar(t.lexeme);
            n->endOffset = prevEnd();
            return n;
        }
        case TokenKind::STRING_LIT: {
            advance();
            auto n = std::make_unique<StringLiteral>(t.loc);
            n->value = decodeString(t.lexeme);
            n->endOffset = prevEnd();
            return n;
        }
        case TokenKind::BOOL_LIT: {
            advance();
            auto n = std::make_unique<BoolLiteral>(t.loc);
            n->value = (t.lexeme == "true");
            n->endOffset = prevEnd();
            return n;
        }
        case TokenKind::IDENT: {
            advance();
            auto n = std::make_unique<Identifier>(t.loc);
            n->name = t.lexeme;
            n->endOffset = prevEnd();
            return n;
        }
        case TokenKind::LPAREN: {
            advance();
            ExprPtr e = parseExpr();
            expectClose(TokenKind::RPAREN, "')' to close the parenthesized expression");
            return e;
        }
        default:
            fail("expected an expression, got " + describe(t));
    }
}

}  // namespace bminor
