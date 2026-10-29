// source.h - source locations shared by every compiler phase.
#pragma once

#include <cstddef>
#include <memory>
#include <string>

namespace bminor {

// A position in a source file. Lines and columns are 1-based. Columns count
// Unicode code points (not bytes) so that carets line up in diagnostics even
// when a line contains UTF-8 text (e.g. Persian comments). `offset` is the
// 0-based byte offset into the source text and is what the highlighter uses.
struct SourceLoc {
    std::shared_ptr<const std::string> file;
    int line = 0;
    int column = 0;
    std::size_t offset = 0;

    // "line:col"
    std::string lineCol() const {
        return std::to_string(line) + ":" + std::to_string(column);
    }
    // "file:line:col"
    std::string str() const {
        return (file ? *file : std::string("<unknown>")) + ":" + lineCol();
    }
};

// Number of Unicode code points in a UTF-8 string (counts non-continuation bytes).
inline int utf8Length(const std::string& s) {
    int n = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) ++n;
    }
    return n;
}

}  // namespace bminor
