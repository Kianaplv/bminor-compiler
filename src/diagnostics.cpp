#include "bminor/diagnostics.h"

#include <ostream>

namespace bminor {

void DiagnosticEngine::error(DiagKind kind, const SourceLoc& loc,
                             std::size_t tokenOffset, std::string message) {
    diags_.push_back(Diagnostic{kind, loc, tokenOffset, std::move(message)});
}

std::string DiagnosticEngine::format(const Diagnostic& d) {
    return d.loc.str() + ": error: " + d.message +
           (d.kind == DiagKind::Lexical ? " [lexical]" : " [syntax]");
}

void DiagnosticEngine::print(std::ostream& os, const std::string& source) const {
    for (const Diagnostic& d : diags_) {
        os << format(d) << '\n';

        // Extract the source line that contains the error.
        std::size_t off = d.loc.offset;
        if (off > source.size()) off = source.size();
        std::size_t begin = off;
        while (begin > 0 && source[begin - 1] != '\n') --begin;
        std::size_t end = off;
        while (end < source.size() && source[end] != '\n' && source[end] != '\r') ++end;
        std::string line = source.substr(begin, end - begin);

        os << "  " << line << '\n';
        // Caret: keep tabs so it stays aligned, skip UTF-8 continuation bytes.
        os << "  ";
        for (std::size_t i = begin; i < off; ++i) {
            unsigned char c = static_cast<unsigned char>(source[i]);
            if (c == '\t') os << '\t';
            else if ((c & 0xC0) != 0x80) os << ' ';
        }
        os << "^\n";
    }
}

}  // namespace bminor
