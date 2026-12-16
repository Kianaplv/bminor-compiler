// highlighter.h - AST-aware syntax highlighting (ANSI terminal and standalone HTML).
//
// Token kinds alone cannot tell a function name from a variable (both are IDENT),
// so classification walks the AST and tracks lexical scopes: declared functions,
// call callees and identifiers that resolve to a function become `Function`.
// (Phase 2 will replace the small scope tracker with the real symbol table.)
#pragma once

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

#include "bminor/ast.h"
#include "bminor/diagnostics.h"
#include "bminor/token.h"

namespace bminor {

enum class HlCategory {
    Keyword, TypeName, Variable, Function, IntLiteral, StringLiteral, BoolLiteral,
    Operator, Punctuation, Comment, Error
};

// One category per token (same indices as `tokens`).
std::vector<HlCategory> classifyTokens(const std::vector<Token>& tokens, const Program& ast,
                                       const DiagnosticEngine& diags);

// Source text re-emitted exactly, with colour escapes around each token.
std::string renderAnsi(const std::string& source, const std::vector<Token>& tokens,
                       const std::vector<HlCategory>& cats);

// Optional semantic information for the HTML page (phase 2): a tooltip per token
// (shown when the mouse hovers over an identifier) and an extra CSS class per token
// ("err" / "warn" / "info") for tokens that a semantic diagnostic points at.
struct HtmlExtras {
    std::unordered_map<std::size_t, std::string> titles;      // token offset -> tooltip text
    std::unordered_map<std::size_t, std::string> marks;       // token offset -> css class
};

// Standalone HTML page (embedded stylesheet, no JavaScript).
std::string renderHtml(const std::string& source, const std::string& title,
                       const std::vector<Token>& tokens, const std::vector<HlCategory>& cats,
                       const DiagnosticEngine& diags, const HtmlExtras* extras = nullptr);

}  // namespace bminor
