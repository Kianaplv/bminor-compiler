// token.h - token kinds and the Token record produced by the lexer.
#pragma once

#include <string>

#include "bminor/source.h"

namespace bminor {

enum class TokenKind {
    // Keywords (checked before identifiers)
    KW_ARRAY, KW_BOOLEAN, KW_CHAR, KW_ELSE, KW_FOR, KW_FUNCTION, KW_IF,
    KW_INTEGER, KW_PRINT, KW_RETURN, KW_STRING, KW_VOID, KW_WHILE,

    // Identifiers and literals
    IDENT, INT_LIT, CHAR_LIT, STRING_LIT, BOOL_LIT,

    // Operators
    PLUS, MINUS, STAR, SLASH, PERCENT, CARET,   // + - * / % ^
    INC, DEC,                                    // ++ --
    NOT,                                         // !
    LT, LE, GT, GE, EQ, NE,                      // < <= > >= == !=
    AND, OR,                                     // && ||
    ASSIGN,                                      // =

    // Delimiters
    LPAREN, RPAREN, LBRACKET, RBRACKET, LBRACE, RBRACE, COMMA, SEMI, COLON,

    // Special
    COMMENT,        // // ... or /* ... */ (kept in the stream for the highlighter)
    INVALID,        // a character that starts no token
    END_OF_FILE
};

struct Token {
    TokenKind kind = TokenKind::END_OF_FILE;
    std::string lexeme;      // exact substring of the source
    SourceLoc loc;           // where the lexeme starts (file, line, column, offset)
    bool malformed = false;  // unterminated string/comment, bad char literal, ...

    std::size_t offset() const { return loc.offset; }
    std::size_t length() const { return lexeme.size(); }
};

// Upper-case name of a kind, e.g. "KW_IF", "IDENT", "LE".
const char* tokenKindName(TokenKind k);

bool isKeyword(TokenKind k);
bool isTypeKeyword(TokenKind k);   // integer boolean char string void
bool isOperator(TokenKind k);
bool isDelimiter(TokenKind k);

// Compact rendering used by --token-stream, e.g. IDENT(n), KW(if), OP(<=), LPAREN.
std::string shortTokenText(const Token& t);

}  // namespace bminor
