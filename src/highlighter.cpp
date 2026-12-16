#include "bminor/highlighter.h"

#include <unordered_map>
#include <unordered_set>

namespace bminor {

namespace {

// ------------------------------------------------------------ AST identifier walk

class IdentWalker {
public:
    explicit IdentWalker(std::unordered_map<std::size_t, HlCategory>& out) : out_(out) {}

    void visit(const Node* n) {
        if (!n) return;

        if (auto* prog = dynamic_cast<const Program*>(n)) {
            scopes_.emplace_back();
            // Globals are visible everywhere in the file, even before their declaration.
            for (auto& d : prog->decls) {
                if (auto* f = dynamic_cast<const FuncDecl*>(d.get())) declare(f->name, true);
                else if (auto* v = dynamic_cast<const VarDecl*>(d.get())) declare(v->name, false);
            }
            visitChildren(*n);
            scopes_.pop_back();
        } else if (auto* f = dynamic_cast<const FuncDecl*>(n)) {
            out_[f->nameLoc.offset] = HlCategory::Function;
            declare(f->name, true);
            scopes_.emplace_back();
            for (auto& p : f->params) declare(p->name, false);
            visitChildren(*n);
            scopes_.pop_back();
        } else if (auto* v = dynamic_cast<const VarDecl*>(n)) {
            declare(v->name, false);
            visitChildren(*n);
        } else if (dynamic_cast<const Block*>(n)) {
            scopes_.emplace_back();
            visitChildren(*n);
            scopes_.pop_back();
        } else if (auto* id = dynamic_cast<const Identifier*>(n)) {
            bool isFn = false;
            if (lookup(id->name, isFn) && isFn) out_[id->loc.offset] = HlCategory::Function;
        } else if (auto* call = dynamic_cast<const CallExpr*>(n)) {
            if (auto* callee = dynamic_cast<const Identifier*>(call->callee.get())) {
                out_[callee->loc.offset] = HlCategory::Function;   // f(...) is always a function use
            } else {
                visit(call->callee.get());
            }
            for (auto& a : call->args) visit(a.get());
        } else {
            visitChildren(*n);
        }
    }

private:
    void visitChildren(const Node& n) {
        ChildList kids;
        n.children(kids);
        for (auto& kv : kids) visit(kv.second);
    }
    void declare(const std::string& name, bool isFn) {
        if (!scopes_.empty() && !name.empty()) scopes_.back()[name] = isFn;
    }
    bool lookup(const std::string& name, bool& isFn) const {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            auto f = it->find(name);
            if (f != it->end()) { isFn = f->second; return true; }
        }
        return false;
    }

    std::unordered_map<std::size_t, HlCategory>& out_;
    std::vector<std::unordered_map<std::string, bool>> scopes_;
};

HlCategory baseCategory(const Token& t) {
    if (t.kind == TokenKind::INVALID || t.malformed) return HlCategory::Error;
    switch (t.kind) {
        case TokenKind::INT_LIT: return HlCategory::IntLiteral;
        case TokenKind::CHAR_LIT:
        case TokenKind::STRING_LIT: return HlCategory::StringLiteral;
        case TokenKind::BOOL_LIT: return HlCategory::BoolLiteral;
        case TokenKind::COMMENT: return HlCategory::Comment;
        case TokenKind::IDENT: return HlCategory::Variable;
        default: break;
    }
    if (isTypeKeyword(t.kind)) return HlCategory::TypeName;
    if (isKeyword(t.kind)) return HlCategory::Keyword;
    if (isOperator(t.kind)) return HlCategory::Operator;
    return HlCategory::Punctuation;
}

// ----------------------------------------------------------------------- ANSI

const char* ansiCode(HlCategory c) {
    switch (c) {
        case HlCategory::Keyword: return "\x1b[1;34m";          // bold blue
        case HlCategory::TypeName: return "\x1b[36m";           // teal / cyan
        case HlCategory::Variable: return "";                   // default colour
        case HlCategory::Function: return "\x1b[38;5;220m";     // yellow / gold
        case HlCategory::IntLiteral: return "\x1b[38;5;208m";   // orange
        case HlCategory::BoolLiteral: return "\x1b[38;5;208m";  // orange
        case HlCategory::StringLiteral: return "\x1b[32m";      // warm green
        case HlCategory::Operator: return "\x1b[37m";           // light gray
        case HlCategory::Punctuation: return "\x1b[37m";
        case HlCategory::Comment: return "\x1b[3;90m";          // dim gray, italic
        case HlCategory::Error: return "\x1b[4;31m";            // red underline
    }
    return "";
}

const char* cssClass(HlCategory c) {
    switch (c) {
        case HlCategory::Keyword: return "kw";
        case HlCategory::TypeName: return "ty";
        case HlCategory::Variable: return "id";
        case HlCategory::Function: return "fn";
        case HlCategory::IntLiteral: return "lit";
        case HlCategory::BoolLiteral: return "lit";
        case HlCategory::StringLiteral: return "str";
        case HlCategory::Operator: return "op";
        case HlCategory::Punctuation: return "pn";
        case HlCategory::Comment: return "cm";
        case HlCategory::Error: return "err";
    }
    return "id";
}

std::string htmlEscape(const std::string& s) {
    std::string r;
    r.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': r += "&amp;"; break;
            case '<': r += "&lt;"; break;
            case '>': r += "&gt;"; break;
            case '"': r += "&quot;"; break;
            default: r += c;
        }
    }
    return r;
}

// Calls `emit(piece)` for the text before/after each '\n' so that colours never
// span a line break (terminals handle that badly).
template <class F>
void forEachLine(const std::string& text, F emit) {
    std::size_t start = 0;
    for (;;) {
        std::size_t nl = text.find('\n', start);
        if (nl == std::string::npos) {
            if (start < text.size()) emit(text.substr(start), false);
            return;
        }
        emit(text.substr(start, nl - start), true);
        start = nl + 1;
    }
}

}  // namespace

// ----------------------------------------------------------------- public API

std::vector<HlCategory> classifyTokens(const std::vector<Token>& tokens, const Program& ast,
                                       const DiagnosticEngine& diags) {
    std::unordered_map<std::size_t, HlCategory> overrides;
    IdentWalker(overrides).visit(&ast);

    std::unordered_set<std::size_t> errorOffsets;
    for (const Diagnostic& d : diags.all()) {
        if (d.kind == DiagKind::Syntax) errorOffsets.insert(d.tokenOffset);
    }

    std::vector<HlCategory> cats;
    cats.reserve(tokens.size());
    for (const Token& t : tokens) {
        HlCategory c = baseCategory(t);
        if (t.kind == TokenKind::IDENT) {
            auto it = overrides.find(t.offset());
            if (it != overrides.end()) c = it->second;
        }
        if (t.kind != TokenKind::END_OF_FILE && errorOffsets.count(t.offset())) c = HlCategory::Error;
        cats.push_back(c);
    }
    return cats;
}

std::string renderAnsi(const std::string& source, const std::vector<Token>& tokens,
                       const std::vector<HlCategory>& cats) {
    static const char* reset = "\x1b[0m";
    std::string out;
    std::size_t cur = 0;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const Token& t = tokens[i];
        if (t.kind == TokenKind::END_OF_FILE) break;
        out.append(source, cur, t.offset() - cur);   // whitespace between tokens
        const char* code = ansiCode(cats[i]);
        if (*code == '\0') {
            out += t.lexeme;
        } else {
            forEachLine(t.lexeme, [&](const std::string& piece, bool nl) {
                if (!piece.empty()) { out += code; out += piece; out += reset; }
                if (nl) out += '\n';
            });
        }
        cur = t.offset() + t.length();
    }
    out.append(source, cur, std::string::npos);
    return out;
}

std::string renderHtml(const std::string& source, const std::string& title,
                       const std::vector<Token>& tokens, const std::vector<HlCategory>& cats,
                       const DiagnosticEngine& diags, const HtmlExtras* extras) {
    std::string out;
    out +=
        "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n<title>" +
        htmlEscape(title) + "</title>\n<style>\n"
        ":root{--bg:#ffffff;--fg:#1f2328;--kw:#0b3fae;--ty:#007c80;--fn:#8a6500;--lit:#c25b00;"
        "--str:#2a7d2e;--op:#6b7280;--cm:#7a828c;--err:#d1242f;}\n"
        "@media (prefers-color-scheme: dark){:root{--bg:#0d1117;--fg:#e6edf3;--kw:#79a8ff;"
        "--ty:#4fd1d1;--fn:#f2cc60;--lit:#ffa657;--str:#7ee787;--op:#9aa4b2;--cm:#8b949e;"
        "--err:#ff7b72;}}\n"
        "body{background:var(--bg);color:var(--fg);font-family:system-ui,sans-serif;margin:2rem;}\n"
        "pre{font-family:ui-monospace,SFMono-Regular,Consolas,Menlo,monospace;font-size:14px;"
        "line-height:1.5;padding:1rem;border:1px solid var(--op);border-radius:6px;overflow:auto;}\n"
        ".kw{color:var(--kw);font-weight:bold}.ty{color:var(--ty)}.id{color:var(--fg)}"
        ".fn{color:var(--fn)}.lit{color:var(--lit)}.str{color:var(--str)}.op,.pn{color:var(--op)}"
        ".cm{color:var(--cm);font-style:italic}"
        ".err{color:var(--err);text-decoration:underline wavy var(--err)}\n"
        ".mark-err{text-decoration:underline wavy var(--err)}"
        ".mark-warn{text-decoration:underline wavy #d29922}"
        ".mark-info{text-decoration:underline dotted var(--op)}"
        "span[title]{cursor:help}\n"
        ".legend span{margin-right:1rem;font-family:monospace}.diags{color:var(--err);"
        "font-family:monospace;white-space:pre-wrap}\n"
        "</style>\n</head>\n<body>\n<h1>" + htmlEscape(title) + "</h1>\n<pre class=\"code\">";

    std::size_t cur = 0;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const Token& t = tokens[i];
        if (t.kind == TokenKind::END_OF_FILE) break;
        out += htmlEscape(source.substr(cur, t.offset() - cur));
        std::string cls = cssClass(cats[i]);
        std::string attrs;
        if (extras) {
            auto m = extras->marks.find(t.offset());
            if (m != extras->marks.end()) cls += " mark-" + m->second;
            auto ti = extras->titles.find(t.offset());
            if (ti != extras->titles.end()) attrs = " title=\"" + htmlEscape(ti->second) + "\"";
        }
        out += "<span class=\"" + cls + "\"" + attrs + ">" + htmlEscape(t.lexeme) + "</span>";
        cur = t.offset() + t.length();
    }
    out += htmlEscape(source.substr(cur));
    out += "</pre>\n";

    if (diags.count() > 0) {
        out += "<h2>Diagnostics</h2>\n<div class=\"diags\">";
        for (const Diagnostic& d : diags.all()) out += htmlEscape(DiagnosticEngine::format(d)) + "\n";
        out += "</div>\n";
    }
    out +=
        "<p class=\"legend\"><span class=\"kw\">keyword</span><span class=\"ty\">type</span>"
        "<span class=\"id\">variable</span><span class=\"fn\">function</span>"
        "<span class=\"lit\">number / boolean</span><span class=\"str\">string / char</span>"
        "<span class=\"op\">operator</span><span class=\"cm\">comment</span>"
        "<span class=\"err\">error</span></p>\n</body>\n</html>\n";
    return out;
}

}  // namespace bminor
