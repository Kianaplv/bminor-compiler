#include "bminor/diagnostics.h"

#include <algorithm>
#include <ostream>
#include <sstream>

namespace bminor {

const char* diagKindName(DiagKind k) {
    switch (k) {
        case DiagKind::Lexical: return "lexical";
        case DiagKind::Syntax: return "syntax";
        case DiagKind::Semantic: return "semantic";
    }
    return "?";
}

const char* severityName(Severity s) {
    switch (s) {
        case Severity::Error: return "error";
        case Severity::Warning: return "warning";
        case Severity::Info: return "info";
    }
    return "?";
}

void DiagnosticEngine::error(DiagKind kind, const SourceLoc& loc, std::size_t tokenOffset,
                             std::string message) {
    Diagnostic d;
    d.kind = kind;
    d.loc = loc;
    d.tokenOffset = tokenOffset;
    d.message = std::move(message);
    d.code = kind == DiagKind::Lexical ? "lexical-error" : "syntax-error";
    diags_.push_back(std::move(d));
}

Diagnostic& DiagnosticEngine::report(DiagKind kind, Severity sev, const SourceLoc& loc,
                                     std::size_t length, std::string code, std::string message) {
    Diagnostic d;
    d.kind = kind;
    d.severity = sev;
    d.loc = loc;
    d.tokenOffset = loc.offset;
    d.length = length == 0 ? 1 : length;
    d.code = std::move(code);
    d.message = std::move(message);
    diags_.push_back(std::move(d));
    return diags_.back();
}

std::size_t DiagnosticEngine::count(Severity s) const {
    return static_cast<std::size_t>(
        std::count_if(diags_.begin(), diags_.end(), [s](const Diagnostic& d) { return d.severity == s; }));
}

std::vector<const Diagnostic*> DiagnosticEngine::sorted() const {
    std::vector<const Diagnostic*> v;
    v.reserve(diags_.size());
    for (const Diagnostic& d : diags_) v.push_back(&d);
    std::stable_sort(v.begin(), v.end(), [](const Diagnostic* a, const Diagnostic* b) {
        return a->loc.offset < b->loc.offset;
    });
    return v;
}

std::string DiagnosticEngine::format(const Diagnostic& d) {
    return d.loc.str() + ": " + severityName(d.severity) + ": " + d.message + " [" +
           diagKindName(d.kind) + "]";
}

namespace {

// Prints the source line that contains `off` and a ^~~~ marker of `length` characters.
void printExcerpt(std::ostream& os, const std::string& source, std::size_t off, std::size_t length) {
    if (off > source.size()) off = source.size();
    std::size_t begin = off;
    while (begin > 0 && source[begin - 1] != '\n') --begin;
    std::size_t end = off;
    while (end < source.size() && source[end] != '\n' && source[end] != '\r') ++end;

    os << "  " << source.substr(begin, end - begin) << '\n';
    // Caret: keep tabs so it stays aligned, skip UTF-8 continuation bytes.
    os << "  ";
    for (std::size_t i = begin; i < off; ++i) {
        unsigned char c = static_cast<unsigned char>(source[i]);
        if (c == '\t') os << '\t';
        else if ((c & 0xC0) != 0x80) os << ' ';
    }
    os << '^';
    // Tildes for the rest of the region, but never past the end of this line.
    std::size_t remaining = utf8Length(source.substr(off, end - off));
    std::size_t tildes = length > 1 ? std::min(length - 1, remaining > 0 ? remaining - 1 : 0) : 0;
    os << std::string(tildes, '~') << '\n';
}

}  // namespace

void DiagnosticEngine::print(std::ostream& os, const std::string& source) const {
    for (const Diagnostic* d : sorted()) {
        os << format(*d) << '\n';
        printExcerpt(os, source, d->loc.offset, d->length);
        for (const DiagNote& n : d->notes) {
            os << n.loc.str() << ": note: " << n.message << '\n';
        }
    }
}

std::string jsonString(const std::string& s) {
    std::string r = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': r += "\\\""; break;
            case '\\': r += "\\\\"; break;
            case '\n': r += "\\n"; break;
            case '\r': r += "\\r"; break;
            case '\t': r += "\\t"; break;
            default:
                if (c < 0x20) {
                    static const char* hex = "0123456789abcdef";
                    r += "\\u00";
                    r += hex[c >> 4];
                    r += hex[c & 0xF];
                } else {
                    r += static_cast<char>(c);
                }
        }
    }
    return r + "\"";
}

std::string jsonLoc(const SourceLoc& loc) {
    return "{\"file\": " + jsonString(loc.file ? *loc.file : std::string()) +
           ", \"line\": " + std::to_string(loc.line) + ", \"column\": " + std::to_string(loc.column) + "}";
}

std::string DiagnosticEngine::toJson() const {
    std::ostringstream os;
    os << "[";
    bool first = true;
    for (const Diagnostic* d : sorted()) {
        os << (first ? "\n" : ",\n");
        first = false;
        os << "    {\"severity\": " << jsonString(severityName(d->severity))
           << ", \"phase\": " << jsonString(diagKindName(d->kind))
           << ", \"code\": " << jsonString(d->code)
           << ", \"message\": " << jsonString(d->message)
           << ", \"file\": " << jsonString(d->loc.file ? *d->loc.file : std::string())
           << ", \"line\": " << d->loc.line << ", \"column\": " << d->loc.column
           << ", \"length\": " << d->length;
        os << ", \"notes\": [";
        for (std::size_t i = 0; i < d->notes.size(); ++i) {
            if (i) os << ", ";
            os << "{\"message\": " << jsonString(d->notes[i].message)
               << ", \"location\": " << jsonLoc(d->notes[i].loc) << "}";
        }
        os << "]}";
    }
    os << (first ? "]" : "\n  ]");
    return os.str();
}

}  // namespace bminor
