// lexer.h - hand-written DFA lexer for B-Minor.
//
// The lexer is a deterministic finite automaton (see Lexer::State and
// Lexer::step) driven with the "maximal munch" rule: it keeps running until the
// automaton gets stuck and then emits the token for the LAST accepting state it
// passed through (rolling the input back to that point). Keywords are resolved
// after the identifier DFA accepts, so keywords always win over identifiers.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "bminor/diagnostics.h"
#include "bminor/token.h"

namespace bminor {

class Lexer {
public:
    Lexer(std::string source, std::string filename, DiagnosticEngine& diags);

    // Scans the whole input. The result always ends with an END_OF_FILE token and
    // never throws: bad input yields INVALID / malformed tokens plus diagnostics.
    // Comments are included (the highlighter needs them); whitespace is not.
    std::vector<Token> tokenize();

    const std::string& source() const { return src_; }

private:
    // DFA states. States marked (A) are accepting.
    enum class State : std::uint8_t {
        DEAD, START,
        IDENT,                                   // (A) [A-Za-z_][A-Za-z0-9_]*
        INT,                                     // (A) [0-9]+
        SLASH,                                   // (A) /
        LINE_COMMENT,                            // (A) // up to end of line
        BLOCK, BLOCK_STAR, BLOCK_END,            // /* ... */   (BLOCK_END is A)
        STR, STR_ESC, STR_END,                   // "..."       (STR_END is A)
        CHAR0, CHAR_ESC, CHAR_BODY, CHAR_END,    // '.'         (CHAR_END is A)
        PLUS, INC, MINUS, DEC, STAR, PERCENT, CARET,   // (A)
        NOT, NE, LT, LE, GT, GE, ASSIGN, EQ,           // (A)
        AMP, AND, PIPE, OR,                            // AMP/PIPE are not accepting
        LPAREN, RPAREN, LBRACKET, RBRACKET, LBRACE, RBRACE, COMMA, SEMI, COLON  // (A)
    };

    static State step(State s, unsigned char c);          // transition function delta
    static bool accepting(State s, TokenKind& kind);     // accepting states -> token kind

    Token scanToken();
    void skipWhitespace();
    void advance(std::size_t n);
    SourceLoc here() const;
    Token makeToken(TokenKind kind, std::size_t len, const SourceLoc& loc, bool malformed);
    Token scanInvalidChar(const SourceLoc& loc);
    Token scanMalformedChar(const SourceLoc& loc);

    std::string src_;
    std::shared_ptr<const std::string> file_;
    DiagnosticEngine& diags_;
    std::size_t pos_ = 0;
    int line_ = 1;
    int col_ = 1;
};

}  // namespace bminor
