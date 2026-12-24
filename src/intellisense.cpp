#include "bminor/intellisense.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <unordered_set>

namespace bminor {

namespace {

constexpr long kNone = -1;

bool isIdChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::size_t tokEnd(const Token& t) { return t.loc.offset + t.lexeme.size(); }

bool significant(const Token& t) {
    return t.kind != TokenKind::COMMENT && t.kind != TokenKind::INVALID && t.kind != TokenKind::END_OF_FILE;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// 0: case-sensitive prefix, 1: case-insensitive prefix, 2: fuzzy (subsequence), -1: no match.
int matchQuality(const std::string& label, const std::string& prefix) {
    if (prefix.empty()) return 0;
    if (label.compare(0, prefix.size(), prefix) == 0) return 0;
    std::string l = lower(label), p = lower(prefix);
    if (l.compare(0, p.size(), p) == 0) return 1;
    // fuzzy: the prefix characters appear in order, and the first one matches the first letter
    if (l[0] != p[0]) return -1;
    std::size_t j = 0;
    for (char c : l) {
        if (j < p.size() && c == p[j]) ++j;
    }
    return j == p.size() ? 2 : -1;
}

// Symbols visible at `at`: walk the scope chain from the innermost scope containing
// the cursor; inner declarations hide outer ones with the same name; names declared
// after the cursor are not visible yet.
std::vector<const Symbol*> visibleSymbols(const SemanticResult& sem, std::size_t at) {
    std::vector<const Symbol*> out;
    std::unordered_set<std::string> seen;
    for (const Scope* s = sem.table.scopeAt(at); s; s = s->parent) {
        for (const Symbol* sym : s->symbols) {
            if (sym->name.empty()) continue;
            bool visible = sym->definitionLoc.offset < at ||
                           (sym->isGlobal() && sym->kind == SymbolKind::Function && sem.allowForwardCalls);
            if (!visible || !seen.insert(sym->name).second) continue;
            out.push_back(sym);
        }
    }
    return out;
}

const Symbol* visibleByName(const SemanticResult& sem, std::size_t at, const std::string& name) {
    for (const Symbol* s : visibleSymbols(sem, at))
        if (s->name == name) return s;
    return nullptr;
}

// Index (in P) of the innermost unmatched '(' or '[' before the cursor, or kNone.
// The search stops at statement boundaries (';' '{' '}').
long findOpen(const std::vector<const Token*>& P) {
    int paren = 0, bracket = 0;
    for (long i = static_cast<long>(P.size()) - 1; i >= 0; --i) {
        switch (P[static_cast<std::size_t>(i)]->kind) {
            case TokenKind::RPAREN: ++paren; break;
            case TokenKind::RBRACKET: ++bracket; break;
            case TokenKind::LPAREN:
                if (paren == 0) return i;
                --paren;
                break;
            case TokenKind::LBRACKET:
                if (bracket == 0) return i;
                --bracket;
                break;
            case TokenKind::SEMI:
            case TokenKind::LBRACE:
            case TokenKind::RBRACE:
                return kNone;
            default: break;
        }
    }
    return kNone;
}

// Index of the '(' that matches the ')' at index `close`, or kNone.
long matchingOpen(const std::vector<const Token*>& P, long close, TokenKind open, TokenKind closeKind) {
    int depth = 0;
    for (long i = close; i >= 0; --i) {
        TokenKind k = P[static_cast<std::size_t>(i)]->kind;
        if (k == closeKind) ++depth;
        else if (k == open && --depth == 0) return i;
    }
    return kNone;
}

// Number of top-level separators of kind `sep` between P[from+1] and the end.
int countTopLevel(const std::vector<const Token*>& P, long from, TokenKind sep) {
    int depth = 0, n = 0;
    for (std::size_t i = static_cast<std::size_t>(from) + 1; i < P.size(); ++i) {
        TokenKind k = P[i]->kind;
        if (k == TokenKind::LPAREN || k == TokenKind::LBRACKET) ++depth;
        else if (k == TokenKind::RPAREN || k == TokenKind::RBRACKET) --depth;
        else if (k == sep && depth == 0) ++n;
    }
    return n;
}

TypePtr typeKeyword(TokenKind k) {
    switch (k) {
        case TokenKind::KW_INTEGER: return Type::integer();
        case TokenKind::KW_BOOLEAN: return Type::boolean();
        case TokenKind::KW_CHAR: return Type::character();
        case TokenKind::KW_STRING: return Type::string();
        default: return nullptr;
    }
}

const Symbol* enclosingFunction(const SemanticResult& sem, std::size_t at) {
    const Scope* s = sem.table.scopeAt(at);
    return s ? s->function : nullptr;
}

void addTypes(CompletionResult& r, std::initializer_list<const char*> names) {
    for (const char* n : names) {
        CompletionItem it;
        it.label = n;
        it.kind = "type";
        it.detail = std::string(n) == "array"    ? "array [size] type"
                    : std::string(n) == "function" ? "function returntype (params)"
                                                   : "B-Minor type";
        r.items.push_back(it);
    }
}

}  // namespace

std::size_t offsetAt(const std::string& src, int line, int column) {
    std::size_t i = 0;
    for (int l = 1; l < line && i < src.size(); ++i) {
        if (src[i] == '\n') ++l;
    }
    for (int c = 1; c < column && i < src.size() && src[i] != '\n' && src[i] != '\r';) {
        ++i;
        while (i < src.size() && (static_cast<unsigned char>(src[i]) & 0xC0) == 0x80) ++i;
        ++c;
    }
    return std::min(i, src.size());
}

// ------------------------------------------------------------------ completion

CompletionResult complete(const std::string& src, const std::vector<Token>& tokens,
                          const SemanticResult& sem, int line, int column) {
    CompletionResult r;
    const std::size_t cursor = offsetAt(src, line, column);

    // No completion inside comments, strings and character literals.
    for (const Token& t : tokens) {
        if (t.loc.offset >= cursor) break;
        bool lineComment = t.kind == TokenKind::COMMENT && t.lexeme.compare(0, 2, "//") == 0;
        bool openLiteral = t.malformed && (t.kind == TokenKind::STRING_LIT || t.kind == TokenKind::CHAR_LIT ||
                                           t.kind == TokenKind::COMMENT);
        bool textual = t.kind == TokenKind::COMMENT || t.kind == TokenKind::STRING_LIT ||
                       t.kind == TokenKind::CHAR_LIT;
        if (textual && (cursor < tokEnd(t) || ((lineComment || openLiteral) && cursor == tokEnd(t)))) {
            r.context = "none";
            r.contextDetail = "inside a comment or literal";
            return r;
        }
    }

    // The identifier fragment being typed.
    std::size_t start = cursor;
    while (start > 0 && isIdChar(src[start - 1])) --start;
    r.prefix = src.substr(start, cursor - start);
    if (!r.prefix.empty() && std::isdigit(static_cast<unsigned char>(r.prefix[0]))) {
        r.context = "none";
        r.contextDetail = "inside a number";
        r.prefix.clear();
        return r;
    }

    std::vector<const Token*> P;   // significant tokens that end before the fragment
    for (const Token& t : tokens) {
        if (!significant(t)) continue;
        if (tokEnd(t) > start) break;
        P.push_back(&t);
    }
    const Token* last = P.empty() ? nullptr : P.back();
    TokenKind lk = last ? last->kind : TokenKind::SEMI;
    const long n = static_cast<long>(P.size());
    auto kindAt = [&](long i) { return i >= 0 && i < n ? P[static_cast<std::size_t>(i)]->kind : TokenKind::END_OF_FILE; };

    // ---- type positions
    if (lk == TokenKind::COLON) {
        // inside a parameter list? (an unmatched '(' that belongs to a 'function' header)
        bool inParams = false;
        long open = findOpen(P);
        if (open != kNone && kindAt(open) == TokenKind::LPAREN) {
            for (long i = open - 1; i >= 0; --i) {
                TokenKind k = kindAt(i);
                if (k == TokenKind::KW_FUNCTION) { inParams = true; break; }
                if (k == TokenKind::SEMI || k == TokenKind::LBRACE || k == TokenKind::RBRACE ||
                    k == TokenKind::ASSIGN || k == TokenKind::COLON) break;
            }
        }
        r.context = "type";
        if (inParams) {
            r.contextDetail = "parameter type";
            addTypes(r, {"integer", "boolean", "char", "string", "array"});
        } else {
            const Scope* sc = sem.table.scopeAt(start);
            bool global = sc && sc->kind == Scope::Kind::Global;
            r.contextDetail = global ? "type of a global declaration" : "type of a local declaration";
            addTypes(r, {"integer", "boolean", "char", "string", "array"});
            if (global) addTypes(r, {"function"});
        }
    } else if (lk == TokenKind::KW_FUNCTION) {
        r.context = "return-type";
        r.contextDetail = "function return type";
        addTypes(r, {"integer", "boolean", "char", "string", "void"});
    } else if (lk == TokenKind::RBRACKET &&
               kindAt(matchingOpen(P, n - 1, TokenKind::LBRACKET, TokenKind::RBRACKET) - 1) == TokenKind::KW_ARRAY) {
        r.context = "type";
        r.contextDetail = "array element type";
        addTypes(r, {"integer", "boolean", "char", "string", "array"});
    } else if (lk == TokenKind::KW_ARRAY || lk == TokenKind::IDENT || lk == TokenKind::INT_LIT ||
               lk == TokenKind::CHAR_LIT || lk == TokenKind::STRING_LIT || lk == TokenKind::BOOL_LIT ||
               lk == TokenKind::INC || lk == TokenKind::DEC || lk == TokenKind::RBRACKET ||
               isTypeKeyword(lk) ||
               (lk == TokenKind::RPAREN &&
                [&] {
                    TokenKind before = kindAt(matchingOpen(P, n - 1, TokenKind::LPAREN, TokenKind::RPAREN) - 1);
                    return before != TokenKind::KW_IF && before != TokenKind::KW_WHILE && before != TokenKind::KW_FOR;
                }())) {
        // right after a complete operand: an operator (not a name) is expected here
        r.context = "none";
        r.contextDetail = "an operator or delimiter is expected here";
        if (lk == TokenKind::IDENT && last && r.prefix.empty()) r.contextDetail += " (after '" + last->lexeme + "')";
        return r;
    } else {
        // ---- statement or expression positions
        bool statement = !last || lk == TokenKind::SEMI || lk == TokenKind::RBRACE || lk == TokenKind::KW_ELSE ||
                         (lk == TokenKind::LBRACE && kindAt(n - 2) != TokenKind::ASSIGN) ||
                         lk == TokenKind::RPAREN;   // the ')' of an if/while/for header
        TypePtr expected;
        const Symbol* callee = nullptr;
        if (statement) {
            r.context = "statement";
            r.contextDetail = "start of a statement";
        } else {
            r.context = "expression";
            r.contextDetail = "expression";
            switch (lk) {
                case TokenKind::AND:
                case TokenKind::OR:
                case TokenKind::NOT:
                    expected = Type::boolean();
                    r.contextDetail = "operand of '" + last->lexeme + "'";
                    break;
                case TokenKind::PLUS: case TokenKind::MINUS: case TokenKind::STAR: case TokenKind::SLASH:
                case TokenKind::PERCENT: case TokenKind::CARET: case TokenKind::LT: case TokenKind::LE:
                case TokenKind::GT: case TokenKind::GE:
                    expected = Type::integer();
                    r.contextDetail = "operand of '" + last->lexeme + "'";
                    break;
                case TokenKind::ASSIGN: {
                    if (kindAt(n - 2) == TokenKind::IDENT) {
                        if (const Symbol* s = visibleByName(sem, start, P[static_cast<std::size_t>(n - 2)]->lexeme))
                            if (s->kind != SymbolKind::Function) expected = s->type;
                        r.contextDetail = "value assigned to '" + P[static_cast<std::size_t>(n - 2)]->lexeme + "'";
                    } else if (kindAt(n - 3) == TokenKind::COLON && typeKeyword(kindAt(n - 2))) {
                        expected = typeKeyword(kindAt(n - 2));
                        r.contextDetail = "initializer of a declaration";
                    }
                    break;
                }
                case TokenKind::KW_RETURN:
                    if (const Symbol* f = enclosingFunction(sem, start)) {
                        if (f->type && f->type->is(Type::Kind::Function) && !f->type->ret->is(Type::Kind::Void))
                            expected = f->type->ret;
                        r.contextDetail = "return value of '" + f->name + "'";
                    }
                    break;
                default: {
                    long open = findOpen(P);
                    if (open == kNone) break;
                    if (kindAt(open) == TokenKind::LBRACKET) {
                        expected = Type::integer();
                        r.contextDetail = "array index";
                        break;
                    }
                    TokenKind before = kindAt(open - 1);
                    if (before == TokenKind::KW_IF || before == TokenKind::KW_WHILE) {
                        r.context = "condition";
                        r.contextDetail = std::string("condition of '") + P[static_cast<std::size_t>(open - 1)]->lexeme + "'";
                        expected = Type::boolean();
                    } else if (before == TokenKind::KW_FOR) {
                        if (countTopLevel(P, open, TokenKind::SEMI) == 1) {
                            r.context = "condition";
                            r.contextDetail = "condition of 'for'";
                            expected = Type::boolean();
                        }
                    } else if (before == TokenKind::IDENT) {
                        const std::string& fname = P[static_cast<std::size_t>(open - 1)]->lexeme;
                        const Symbol* f = visibleByName(sem, start, fname);
                        if (f && f->kind == SymbolKind::Function && f->type && f->type->is(Type::Kind::Function)) {
                            callee = f;
                            int arg = countTopLevel(P, open, TokenKind::COMMA);
                            r.context = "call-argument";
                            const auto& ps = f->type->params;
                            if (static_cast<std::size_t>(arg) < ps.size()) {
                                expected = ps[static_cast<std::size_t>(arg)];
                                std::string pname = static_cast<std::size_t>(arg) < f->paramNames.size()
                                                        ? f->paramNames[static_cast<std::size_t>(arg)]
                                                        : std::string();
                                r.contextDetail = "argument " + std::to_string(arg + 1) + " of '" + fname + "'" +
                                                  (pname.empty() ? "" : " (parameter '" + pname + "')");
                            } else {
                                r.contextDetail = "argument " + std::to_string(arg + 1) + " of '" + fname +
                                                  "' (which takes only " + std::to_string(ps.size()) + ")";
                            }
                        }
                    }
                }
            }
        }
        if (expected && !expected->isError()) r.expectedType = expected->str();

        for (const Symbol* s : visibleSymbols(sem, start)) {
            if (!s->type) continue;
            CompletionItem it;
            it.label = s->name;
            it.kind = symbolKindName(s->kind);
            it.scopeDepth = s->scope ? s->scope->depth : 0;
            if (s->kind == SymbolKind::Function) {
                if (!s->type->is(Type::Kind::Function)) continue;
                // a void function is only useful as a statement on its own
                if (!statement && s->type->ret->is(Type::Kind::Void)) continue;
                it.detail = s->type->signature();
                it.typeMatch = expected && typeEquals(*s->type->ret, *expected);
            } else {
                it.detail = s->type->str();
                it.typeMatch = expected && (callee ? argCompatible(*expected, *s->type) : typeEquals(*s->type, *expected));
            }
            r.items.push_back(it);
        }
        if (statement) {
            for (const char* kw : {"if", "for", "while", "print", "return"}) {
                CompletionItem it;
                it.label = kw;
                it.kind = "keyword";
                it.detail = "statement";
                it.scopeDepth = -1;
                r.items.push_back(it);
            }
        } else if (expected && expected->is(Type::Kind::Boolean)) {
            for (const char* kw : {"true", "false"}) {
                CompletionItem it;
                it.label = kw;
                it.kind = "keyword";
                it.detail = "boolean literal";
                it.typeMatch = true;
                it.scopeDepth = -1;
                r.items.push_back(it);
            }
        }
    }

    // ---- filter by the typed prefix, then rank
    std::vector<CompletionItem> kept;
    for (CompletionItem& it : r.items) {
        it.matchQuality = matchQuality(it.label, r.prefix);
        if (it.matchQuality >= 0) kept.push_back(it);
    }
    std::stable_sort(kept.begin(), kept.end(), [](const CompletionItem& a, const CompletionItem& b) {
        if (a.matchQuality != b.matchQuality) return a.matchQuality < b.matchQuality;
        if (a.typeMatch != b.typeMatch) return a.typeMatch;
        bool ak = a.kind == "keyword", bk = b.kind == "keyword";
        if (ak != bk) return !ak;
        if (a.scopeDepth != b.scopeDepth) return a.scopeDepth > b.scopeDepth;   // local before global
        return a.label < b.label;
    });
    r.items = std::move(kept);
    return r;
}

// ----------------------------------------------------------------------- hover

HoverResult hover(const std::vector<Token>& tokens, const SemanticResult& sem, const std::string& source,
                  int line, int column) {
    HoverResult h;
    std::size_t cursor = offsetAt(source, line, column);
    const Token* hit = nullptr;
    const Token* identBefore = nullptr;   // an identifier that ends exactly at the cursor
    for (const Token& t : tokens) {
        if (t.kind == TokenKind::END_OF_FILE || t.loc.offset > cursor) break;
        if (cursor < tokEnd(t)) { hit = &t; break; }
        if (t.kind == TokenKind::IDENT && cursor == tokEnd(t)) identBefore = &t;
    }
    // a cursor placed right after an identifier (e.g. "count|;") still refers to it
    if (identBefore && (!hit || hit->kind != TokenKind::IDENT)) hit = identBefore;
    if (!hit || hit->kind != TokenKind::IDENT) {
        h.message = hit ? "no symbol at this position ('" + hit->lexeme + "' is not an identifier)"
                        : "no symbol at this position";
        return h;
    }
    h.name = hit->lexeme;
    h.tokenLoc = hit->loc;
    auto it = sem.symbolAt.find(hit->loc.offset);
    if (it != sem.symbolAt.end()) {
        h.found = true;
        h.symbol = it->second;
        return h;
    }
    h.message = sem.undefinedAt.count(hit->loc.offset) ? "'" + h.name + "' is not declared (undefined symbol)"
                                                       : "'" + h.name + "' is not bound to any declaration";
    return h;
}

// ------------------------------------------------------------------- rendering

namespace {
std::string padTo(const std::string& s, std::size_t w) {
    return s.size() >= w ? s : s + std::string(w - s.size(), ' ');
}
}  // namespace

std::string completionText(const CompletionResult& r) {
    std::ostringstream os;
    os << "context: " << r.context;
    if (!r.contextDetail.empty()) os << " (" << r.contextDetail << ")";
    os << "\nprefix: \"" << r.prefix << "\"";
    if (!r.expectedType.empty()) os << "\nexpected type: " << r.expectedType;
    os << "\n";
    if (r.items.empty()) {
        os << "(no suggestions)\n";
        return os.str();
    }
    std::size_t wl = 5, wk = 4;
    for (const auto& it : r.items) {
        wl = std::max(wl, it.label.size());
        wk = std::max(wk, it.kind.size());
    }
    os << padTo("Label", wl) << "  " << padTo("Kind", wk) << "  Detail\n";
    os << std::string(wl, '-') << "  " << std::string(wk, '-') << "  " << std::string(20, '-') << "\n";
    for (const auto& it : r.items) {
        os << padTo(it.label, wl) << "  " << padTo(it.kind, wk) << "  " << it.detail;
        if (it.typeMatch) os << "   [matches " << r.expectedType << "]";
        if (it.matchQuality == 2) os << "   (fuzzy)";
        os << "\n";
    }
    return os.str();
}

std::string completionJson(const CompletionResult& r) {
    std::ostringstream os;
    os << "{\"context\": " << jsonString(r.context) << ", \"detail\": " << jsonString(r.contextDetail)
       << ", \"prefix\": " << jsonString(r.prefix) << ", \"expected_type\": "
       << (r.expectedType.empty() ? std::string("null") : jsonString(r.expectedType)) << ", \"items\": [";
    for (std::size_t i = 0; i < r.items.size(); ++i) {
        const auto& it = r.items[i];
        os << (i ? ",\n    " : "\n    ") << "{\"label\": " << jsonString(it.label) << ", \"kind\": " << jsonString(it.kind)
           << ", \"detail\": " << jsonString(it.detail) << ", \"type_match\": " << (it.typeMatch ? "true" : "false")
           << ", \"match\": "
           << jsonString(it.matchQuality == 0 ? "prefix" : it.matchQuality == 1 ? "prefix-ignore-case" : "fuzzy")
           << "}";
    }
    os << (r.items.empty() ? "]}" : "\n  ]}");
    return os.str();
}

namespace {
std::string locList(const std::vector<SourceLoc>& v) {
    std::string s;
    for (std::size_t i = 0; i < v.size(); ++i) s += (i ? ", " : "") + v[i].lineCol();
    return s;
}
}  // namespace

std::string hoverText(const HoverResult& h) {
    if (!h.found) return h.message + "\n";
    const Symbol& s = *h.symbol;
    std::ostringstream os;
    os << s.describe() << "\n";
    os << "  kind:         " << symbolKindName(s.kind) << "\n";
    os << "  type:         " << (s.type ? s.type->str() : "<error>") << "\n";
    if (s.kind == SymbolKind::Function) os << "  signature:    " << s.signature() << "\n";
    os << "  scope:        " << (s.scope ? s.scope->title() : "?") << "\n";
    os << "  declared at:  " << s.definitionLoc.str() << "\n";
    if (s.kind == SymbolKind::Function) {
        if (!s.prototypeLocs.empty()) os << "  prototype at: " << locList(s.prototypeLocs) << "\n";
        os << "  defined at:   " << (s.hasBody ? s.bodyLoc.lineCol() : std::string("(no body: prototype only)")) << "\n";
    }
    os << "  references:   " << s.references.size();
    if (!s.references.empty()) os << " (" << locList(s.references) << ")";
    os << "\n";
    if (s.kind != SymbolKind::Function) os << "  initialized:  " << (s.isInitialized ? "yes" : "no") << "\n";
    os << "  used:         " << (s.isUsed ? "yes" : "no") << "\n";
    return os.str();
}

std::string hoverJson(const HoverResult& h) {
    std::ostringstream os;
    if (!h.found) {
        os << "{\"found\": false, \"name\": " << (h.name.empty() ? std::string("null") : jsonString(h.name))
           << ", \"message\": " << jsonString(h.message) << "}";
        return os.str();
    }
    const Symbol& s = *h.symbol;
    os << "{\"found\": true, \"name\": " << jsonString(s.name) << ", \"kind\": " << jsonString(symbolKindName(s.kind))
       << ", \"type\": " << jsonString(s.type ? s.type->str() : "<error>")
       << ", \"signature\": " << (s.kind == SymbolKind::Function ? jsonString(s.signature()) : std::string("null"))
       << ", \"description\": " << jsonString(s.describe()) << ", \"scope\": " << jsonString(s.scope ? s.scope->title() : "")
       << ", \"definition_loc\": " << jsonLoc(s.definitionLoc) << ", \"references\": [";
    for (std::size_t i = 0; i < s.references.size(); ++i) os << (i ? ", " : "") << jsonLoc(s.references[i]);
    os << "], \"is_initialized\": " << (s.isInitialized ? "true" : "false")
       << ", \"is_used\": " << (s.isUsed ? "true" : "false") << "}";
    return os.str();
}

}  // namespace bminor
