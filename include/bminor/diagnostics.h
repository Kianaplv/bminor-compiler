// diagnostics.h - structured diagnostics shared by every compiler phase.
//
// Each diagnostic carries the phase that produced it (lexical / syntax / semantic),
// a severity (error / warning / info), a stable machine-readable code, the message,
// the exact source location (file, line, column) and the length of the faulty region,
// plus optional notes that point at related locations (e.g. "previous declaration").
// Diagnostics can be printed for humans (with the source line and a ^~~~ marker) or
// serialized as JSON for tools (see toJson).
#pragma once

#include <cstddef>
#include <iosfwd>
#include <string>
#include <vector>

#include "bminor/source.h"

namespace bminor {

enum class DiagKind { Lexical, Syntax, Semantic };      // which phase reported it
enum class Severity { Error, Warning, Info };

const char* diagKindName(DiagKind k);     // "lexical", "syntax", "semantic"
const char* severityName(Severity s);     // "error", "warning", "info"

struct DiagNote {
    SourceLoc loc;
    std::string message;
};

struct Diagnostic {
    DiagKind kind = DiagKind::Syntax;
    SourceLoc loc;              // where the message points (line:col shown to the user)
    std::size_t tokenOffset = 0;  // byte offset of the token to underline in the highlighter
    std::string message;
    Severity severity = Severity::Error;
    std::size_t length = 1;     // length of the faulty region in characters (code points)
    std::string code;           // stable identifier, e.g. "undefined-symbol"
    std::vector<DiagNote> notes;
};

class DiagnosticEngine {
public:
    // Phase-1 style entry point: an error whose length is not known (length 1).
    void error(DiagKind kind, const SourceLoc& loc, std::size_t tokenOffset,
               std::string message);

    // Full form; returns the stored diagnostic so that notes can be attached.
    Diagnostic& report(DiagKind kind, Severity sev, const SourceLoc& loc, std::size_t length,
                       std::string code, std::string message);

    const std::vector<Diagnostic>& all() const { return diags_; }
    std::size_t count() const { return diags_.size(); }
    std::size_t count(Severity s) const;
    bool hasErrors() const { return count(Severity::Error) > 0; }

    // Diagnostics ordered by position (stable: same position keeps report order).
    std::vector<const Diagnostic*> sorted() const;

    // "file:line:col: error: message [phase]" followed by the source line and a ^~~~ marker.
    void print(std::ostream& os, const std::string& source) const;

    // Single-line form without the source excerpt.
    static std::string format(const Diagnostic& d);

    // JSON array of diagnostic objects (sorted by position).
    std::string toJson() const;

private:
    std::vector<Diagnostic> diags_;
};

// Escapes a string for inclusion in a JSON document (adds the surrounding quotes).
std::string jsonString(const std::string& s);
// {"file": ..., "line": ..., "column": ...}
std::string jsonLoc(const SourceLoc& loc);

}  // namespace bminor
