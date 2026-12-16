#include "bminor/lexer.h"

#include <unordered_map>

namespace bminor {

namespace {

bool isIdStart(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
bool isDigit(unsigned char c) { return c >= '0' && c <= '9'; }
bool isIdPart(unsigned char c) { return isIdStart(c) || isDigit(c); }
bool isSpace(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}
bool isLineEnd(unsigned char c) { return c == '\n' || c == '\r'; }

// Reserved words. Looked up after the identifier DFA accepts, which is how the
// "keyword before identifier" priority rule is implemented: `return` is a keyword,
// but `returnx` (longer match) is still an identifier.
const std::unordered_map<std::string, TokenKind>& keywordTable() {
    static const std::unordered_map<std::string, TokenKind> table = {
        {"array", TokenKind::KW_ARRAY},     {"boolean", TokenKind::KW_BOOLEAN},
        {"char", TokenKind::KW_CHAR},       {"else", TokenKind::KW_ELSE},
        {"for", TokenKind::KW_FOR},         {"function", TokenKind::KW_FUNCTION},
        {"if", TokenKind::KW_IF},           {"integer", TokenKind::KW_INTEGER},
        {"print", TokenKind::KW_PRINT},     {"return", TokenKind::KW_RETURN},
        {"string", TokenKind::KW_STRING},   {"void", TokenKind::KW_VOID},
        {"while", TokenKind::KW_WHILE},
        {"true", TokenKind::BOOL_LIT},      {"false", TokenKind::BOOL_LIT},
    };
    return table;
}

// Human readable description of a (possibly non-printable / multi-byte) character.
std::string describeChar(const std::string& bytes) {
    unsigned char c = static_cast<unsigned char>(bytes[0]);
    if (bytes.size() == 1 && (c < 0x20 || c == 0x7F)) {
        static const char* hex = "0123456789ABCDEF";
        std::string s = "\\x";
        s += hex[c >> 4];
        s += hex[c & 0xF];
        return s;
    }
    return bytes;
}

}  // namespace

Lexer::Lexer(std::string source, std::string filename, DiagnosticEngine& diags)
    : src_(std::move(source)),
      file_(std::make_shared<const std::string>(std::move(filename))),
      diags_(diags) {}

// ---------------------------------------------------------------------------
// The DFA
// ---------------------------------------------------------------------------

Lexer::State Lexer::step(State s, unsigned char c) {
    switch (s) {
        case State::START:
            if (isIdStart(c)) return State::IDENT;
            if (isDigit(c)) return State::INT;
            switch (c) {
                case '"': return State::STR;
                case '\'': return State::CHAR0;
                case '/': return State::SLASH;
                case '+': return State::PLUS;
                case '-': return State::MINUS;
                case '*': return State::STAR;
                case '%': return State::PERCENT;
                case '^': return State::CARET;
                case '!': return State::NOT;
                case '<': return State::LT;
                case '>': return State::GT;
                case '=': return State::ASSIGN;
                case '&': return State::AMP;
                case '|': return State::PIPE;
                case '(': return State::LPAREN;
                case ')': return State::RPAREN;
                case '[': return State::LBRACKET;
                case ']': return State::RBRACKET;
                case '{': return State::LBRACE;
                case '}': return State::RBRACE;
                case ',': return State::COMMA;
                case ';': return State::SEMI;
                case ':': return State::COLON;
                default: return State::DEAD;
            }
        case State::IDENT: return isIdPart(c) ? State::IDENT : State::DEAD;
        case State::INT: return isDigit(c) ? State::INT : State::DEAD;

        case State::SLASH:
            if (c == '/') return State::LINE_COMMENT;
            if (c == '*') return State::BLOCK;
            return State::DEAD;
        case State::LINE_COMMENT: return isLineEnd(c) ? State::DEAD : State::LINE_COMMENT;
        case State::BLOCK: return c == '*' ? State::BLOCK_STAR : State::BLOCK;
        case State::BLOCK_STAR:
            if (c == '/') return State::BLOCK_END;
            if (c == '*') return State::BLOCK_STAR;
            return State::BLOCK;

        case State::STR:
            if (c == '"') return State::STR_END;
            if (c == '\\') return State::STR_ESC;
            if (isLineEnd(c)) return State::DEAD;
            return State::STR;
        case State::STR_ESC: return isLineEnd(c) ? State::DEAD : State::STR;

        case State::CHAR0:
            if (c == '\\') return State::CHAR_ESC;
            if (c == '\'' || isLineEnd(c)) return State::DEAD;
            return State::CHAR_BODY;
        case State::CHAR_ESC: return isLineEnd(c) ? State::DEAD : State::CHAR_BODY;
        case State::CHAR_BODY: return c == '\'' ? State::CHAR_END : State::DEAD;

        case State::PLUS: return c == '+' ? State::INC : State::DEAD;
        case State::MINUS: return c == '-' ? State::DEC : State::DEAD;
        case State::NOT: return c == '=' ? State::NE : State::DEAD;
        case State::LT: return c == '=' ? State::LE : State::DEAD;
        case State::GT: return c == '=' ? State::GE : State::DEAD;
        case State::ASSIGN: return c == '=' ? State::EQ : State::DEAD;
        case State::AMP: return c == '&' ? State::AND : State::DEAD;
        case State::PIPE: return c == '|' ? State::OR : State::DEAD;

        default: return State::DEAD;   // all remaining states have no outgoing edges
    }
}

bool Lexer::accepting(State s, TokenKind& k) {
    switch (s) {
        case State::IDENT: k = TokenKind::IDENT; return true;
        case State::INT: k = TokenKind::INT_LIT; return true;
        case State::SLASH: k = TokenKind::SLASH; return true;
        case State::LINE_COMMENT:
        case State::BLOCK_END: k = TokenKind::COMMENT; return true;
        case State::STR_END: k = TokenKind::STRING_LIT; return true;
        case State::CHAR_END: k = TokenKind::CHAR_LIT; return true;
        case State::PLUS: k = TokenKind::PLUS; return true;
        case State::INC: k = TokenKind::INC; return true;
        case State::MINUS: k = TokenKind::MINUS; return true;
        case State::DEC: k = TokenKind::DEC; return true;
        case State::STAR: k = TokenKind::STAR; return true;
        case State::PERCENT: k = TokenKind::PERCENT; return true;
        case State::CARET: k = TokenKind::CARET; return true;
        case State::NOT: k = TokenKind::NOT; return true;
        case State::NE: k = TokenKind::NE; return true;
        case State::LT: k = TokenKind::LT; return true;
        case State::LE: k = TokenKind::LE; return true;
        case State::GT: k = TokenKind::GT; return true;
        case State::GE: k = TokenKind::GE; return true;
        case State::ASSIGN: k = TokenKind::ASSIGN; return true;
        case State::EQ: k = TokenKind::EQ; return true;
        case State::AND: k = TokenKind::AND; return true;
        case State::OR: k = TokenKind::OR; return true;
        case State::LPAREN: k = TokenKind::LPAREN; return true;
        case State::RPAREN: k = TokenKind::RPAREN; return true;
        case State::LBRACKET: k = TokenKind::LBRACKET; return true;
        case State::RBRACKET: k = TokenKind::RBRACKET; return true;
        case State::LBRACE: k = TokenKind::LBRACE; return true;
        case State::RBRACE: k = TokenKind::RBRACE; return true;
        case State::COMMA: k = TokenKind::COMMA; return true;
        case State::SEMI: k = TokenKind::SEMI; return true;
        case State::COLON: k = TokenKind::COLON; return true;
        default: return false;
    }
}

// ---------------------------------------------------------------------------
// Driver
// ---------------------------------------------------------------------------

SourceLoc Lexer::here() const {
    SourceLoc l;
    l.file = file_;
    l.line = line_;
    l.column = col_;
    l.offset = pos_;
    return l;
}

void Lexer::advance(std::size_t n) {
    for (std::size_t k = 0; k < n && pos_ < src_.size(); ++k) {
        unsigned char c = static_cast<unsigned char>(src_[pos_++]);
        if (c == '\n') {
            ++line_;
            col_ = 1;
        } else if ((c & 0xC0) != 0x80) {   // count code points, not UTF-8 continuation bytes
            ++col_;
        }
    }
}

void Lexer::skipWhitespace() {
    while (pos_ < src_.size() && isSpace(static_cast<unsigned char>(src_[pos_]))) advance(1);
}

Token Lexer::makeToken(TokenKind kind, std::size_t len, const SourceLoc& loc, bool malformed) {
    Token t;
    t.kind = kind;
    t.lexeme = src_.substr(pos_, len);
    t.loc = loc;
    t.malformed = malformed;
    advance(len);
    return t;
}

// A character that starts no token: consume one whole UTF-8 code point.
Token Lexer::scanInvalidChar(const SourceLoc& loc) {
    unsigned char lead = static_cast<unsigned char>(src_[pos_]);
    std::size_t len = 1;
    if (lead >= 0xC0) {
        while (pos_ + len < src_.size() && len < 4 &&
               (static_cast<unsigned char>(src_[pos_ + len]) & 0xC0) == 0x80) {
            ++len;
        }
    }
    std::string bytes = src_.substr(pos_, len);
    std::string msg = "invalid character '" + describeChar(bytes) + "'";
    if (bytes == "&") msg += " (did you mean '&&'?)";
    if (bytes == "|") msg += " (did you mean '||'?)";
    diags_.report(DiagKind::Lexical, Severity::Error, loc, 1, "unrecognized-character", msg);
    return makeToken(TokenKind::INVALID, len, loc, true);
}

// A character literal whose DFA got stuck: empty '', several characters 'ab', or
// an unterminated 'a. The malformed token extends to the closing quote on the same
// line if there is one, otherwise to the end of the line.
Token Lexer::scanMalformedChar(const SourceLoc& loc) {
    std::size_t j = pos_ + 1;
    bool closed = false;
    while (j < src_.size() && !isLineEnd(static_cast<unsigned char>(src_[j]))) {
        if (src_[j] == '\\' && j + 1 < src_.size() &&
            !isLineEnd(static_cast<unsigned char>(src_[j + 1]))) {
            j += 2;
            continue;
        }
        if (src_[j] == '\'') {
            closed = true;
            ++j;
            break;
        }
        ++j;
    }
    std::string msg;
    if (!closed) msg = "unterminated character literal";
    else if (j - pos_ == 2) msg = "empty character literal";
    else msg = "character literal must contain exactly one ASCII character";
    diags_.report(DiagKind::Lexical, Severity::Error, loc,
                  static_cast<std::size_t>(utf8Length(src_.substr(pos_, j - pos_))),
                  closed ? "invalid-character-literal" : "unterminated-character-literal", msg);
    return makeToken(TokenKind::CHAR_LIT, j - pos_, loc, true);
}

Token Lexer::scanToken() {
    const SourceLoc loc = here();
    const std::size_t begin = pos_;

    State s = State::START;
    std::size_t i = pos_;
    std::size_t lastEnd = std::string::npos;   // end of the longest accepted prefix
    State lastState = State::DEAD;
    TokenKind kind = TokenKind::INVALID;

    while (i < src_.size()) {
        State n = step(s, static_cast<unsigned char>(src_[i]));
        if (n == State::DEAD) break;
        s = n;
        ++i;
        TokenKind k;
        if (accepting(s, k)) {
            lastEnd = i;
            lastState = s;
        }
    }

    // The automaton stopped in state `s`. If that is a "half-open" state, the
    // construct was never closed and we report it instead of falling back to a
    // shorter accepted prefix (this matters for "/*" which has "/" as a prefix).
    switch (s) {
        case State::BLOCK:
        case State::BLOCK_STAR:
            diags_.report(DiagKind::Lexical, Severity::Error, loc, 2, "unterminated-comment",
                          "unterminated block comment");
            return makeToken(TokenKind::COMMENT, i - begin, loc, true);
        case State::STR:
        case State::STR_ESC:
            diags_.report(DiagKind::Lexical, Severity::Error, loc,
                          static_cast<std::size_t>(utf8Length(src_.substr(begin, i - begin))),
                          "unterminated-string", "unterminated string literal");
            return makeToken(TokenKind::STRING_LIT, i - begin, loc, true);
        case State::CHAR0:
        case State::CHAR_ESC:
        case State::CHAR_BODY:
            return scanMalformedChar(loc);
        default:
            break;
    }

    // `s` is START (first character is illegal), or AMP/PIPE (a lone & or |): nothing
    // accepted at all.
    if (lastEnd == std::string::npos) return scanInvalidChar(loc);

    accepting(lastState, kind);
    std::size_t len = lastEnd - begin;
    if (kind == TokenKind::IDENT) {
        auto it = keywordTable().find(src_.substr(begin, len));
        if (it != keywordTable().end()) kind = it->second;
    }
    return makeToken(kind, len, loc, false);
}

std::vector<Token> Lexer::tokenize() {
    std::vector<Token> tokens;
    for (;;) {
        skipWhitespace();
        if (pos_ >= src_.size()) {
            Token eof;
            eof.kind = TokenKind::END_OF_FILE;
            eof.loc = here();
            tokens.push_back(std::move(eof));
            break;
        }
        tokens.push_back(scanToken());
    }
    return tokens;
}

}  // namespace bminor
