// diagnostics.h - collects lexical and syntax errors and prints them.
#pragma once

#include <cstddef>
#include <iosfwd>
#include <string>
#include <vector>

#include "bminor/source.h"

namespace bminor {

enum class DiagKind { Lexical, Syntax };

struct Diagnostic {
    DiagKind kind;
    SourceLoc loc;              // where the message points (line:col shown to the user)
    std::size_t tokenOffset;    // byte offset of the token to underline in the highlighter
    std::string message;
};

class DiagnosticEngine {
public:
    void error(DiagKind kind, const SourceLoc& loc, std::size_t tokenOffset,
               std::string message);

    const std::vector<Diagnostic>& all() const { return diags_; }
    std::size_t count() const { return diags_.size(); }
    bool hasErrors() const { return !diags_.empty(); }

    // "file:line:col: error: message [lexical]" followed by the source line and a caret.
    void print(std::ostream& os, const std::string& source) const;

    // Single-line form without the source excerpt.
    static std::string format(const Diagnostic& d);

private:
    std::vector<Diagnostic> diags_;
};

}  // namespace bminor
