// intellisense.h - context-aware code completion and hover information.
//
// Both services take the source text, its token stream, the semantic result
// (symbol table + resolved references) and a cursor position (1-based line and
// column, columns counted in characters). They work on incomplete programs too:
// the parser's error recovery keeps every declaration that was parsed correctly,
// and the completion context is derived from the tokens before the cursor.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "bminor/semantic.h"
#include "bminor/token.h"

namespace bminor {

// Byte offset of (line, column); positions past the end of a line clamp to the line end.
std::size_t offsetAt(const std::string& source, int line, int column);

struct CompletionItem {
    std::string label;
    std::string kind;          // variable | parameter | function | keyword | type
    std::string detail;        // type of a symbol, signature of a function
    bool typeMatch = false;    // matches the type expected at the cursor
    int matchQuality = 0;      // 0 exact-case prefix, 1 case-insensitive prefix, 2 fuzzy
    int scopeDepth = 0;        // depth of the declaring scope (deeper = more local)
};

struct CompletionResult {
    std::string context;       // statement | expression | call-argument | condition | type | return-type | none
    std::string contextDetail; // human readable explanation of the context
    std::string prefix;        // identifier characters before the cursor
    std::string expectedType;  // empty if no particular type is expected
    std::vector<CompletionItem> items;   // filtered and ranked, best first
};

CompletionResult complete(const std::string& source, const std::vector<Token>& tokens,
                          const SemanticResult& sem, int line, int column);

struct HoverResult {
    bool found = false;
    std::string message;       // explanation when nothing (or an undefined name) is found
    const Symbol* symbol = nullptr;
    SourceLoc tokenLoc;        // the identifier under the cursor
    std::string name;
};

HoverResult hover(const std::vector<Token>& tokens, const SemanticResult& sem, const std::string& source,
                  int line, int column);

// Text and JSON renderings used by the command-line interface.
std::string completionText(const CompletionResult& r);
std::string completionJson(const CompletionResult& r);
std::string hoverText(const HoverResult& h);
std::string hoverJson(const HoverResult& h);

}  // namespace bminor
