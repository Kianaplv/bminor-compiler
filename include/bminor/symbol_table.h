// symbol_table.h - hierarchical symbol table (a tree of lexical scopes).
//
//   Global Scope
//     Function Scope [main]          parameters and the top-level locals of main
//       Block Scope [while body]
//         Block Scope [if-true branch]
//
// Every scope knows its parent, its children and the source range it covers, so a
// name is resolved by walking from the innermost scope outwards (scope chain) and
// code completion can find the innermost scope that contains the cursor.
#pragma once

#include <cstddef>
#include <iosfwd>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "bminor/source.h"
#include "bminor/types.h"

namespace bminor {

struct Node;
struct Scope;

enum class SymbolKind { Variable, Parameter, Function };
const char* symbolKindName(SymbolKind k);   // "variable", "parameter", "function"

// How a reference accesses its symbol.
//   Read      x + 1, print x, f(x)
//   Write     x = 3            (the target of an assignment)
//   ReadWrite x++, x--         (reads the old value and stores a new one)
//   Call      f(...)           (the callee name of a call)
enum class RefKind { Read, Write, ReadWrite, Call };
const char* refKindName(RefKind k);         // "read", "write", "read-write", "call"

struct Symbol {
    std::string name;
    SymbolKind kind = SymbolKind::Variable;
    TypePtr type;                       // declared type (a function type for functions)
    Scope* scope = nullptr;             // enclosing scope
    SourceLoc definitionLoc;            // name token of the FIRST declaration (prototype or definition)
    std::vector<SourceLoc> references;  // every use of the name that resolves to this symbol
    std::vector<RefKind> referenceKinds;  // access kind of each reference (same order as references)
    bool isInitialized = false;         // has a value before being read (initializer, assignment, ...)
    bool isUsed = false;                // read anywhere (assignment targets do not count)

    // functions only
    bool hasBody = false;               // a definition with a body was seen
    SourceLoc bodyLoc;                  // name token of that definition
    std::vector<SourceLoc> prototypeLocs;   // every body-less declaration
    std::vector<std::string> paramNames;    // from the definition (or the first prototype)

    const Node* declNode = nullptr;     // AST node of the first declaration

    bool isGlobal() const;
    std::string signature() const;     // functions: "(integer, char) -> boolean"; otherwise ""
    // One-line description used by hover, completion and the table dump, e.g.
    // "(local variable) count: integer" or "(function) square(x: integer) -> integer".
    std::string describe() const;
};

struct Scope {
    enum class Kind { Global, Function, Block };

    Kind kind = Kind::Global;
    std::string label;                  // e.g. "main", "if-true branch"
    Scope* parent = nullptr;
    std::vector<std::unique_ptr<Scope>> children;
    std::vector<Symbol*> symbols;       // in declaration order
    std::unordered_map<std::string, Symbol*> byName;
    std::size_t begin = 0, end = 0;     // byte range [begin, end) covered in the source
    int depth = 0;                      // 0 = global
    Symbol* function = nullptr;         // enclosing function (null in the global scope)

    Symbol* lookupLocal(const std::string& name) const;
    std::string title() const;          // "Global Scope", "Function Scope [main]", "Block Scope [...]"
};

class SymbolTable {
public:
    SymbolTable();

    Scope* global() { return global_.get(); }
    const Scope* global() const { return global_.get(); }

    Scope* openScope(Scope* parent, Scope::Kind kind, std::string label, std::size_t begin,
                     std::size_t end);
    // Adds a symbol to `scope` (the caller has already checked for duplicates).
    Symbol* declare(Scope* scope, std::unique_ptr<Symbol> sym);

    // Innermost-to-outermost search along the scope chain starting at `from`.
    Symbol* lookup(const Scope* from, const std::string& name) const;

    // The innermost scope whose source range contains `offset`.
    const Scope* scopeAt(std::size_t offset) const;

    const std::vector<std::unique_ptr<Symbol>>& symbols() const { return symbols_; }

    // Human readable scope tree (format of the project handout's examples).
    void dump(std::ostream& os) const;
    // The same information as a JSON object.
    std::string toJson() const;

private:
    std::unique_ptr<Scope> global_;
    std::vector<std::unique_ptr<Symbol>> symbols_;
};

}  // namespace bminor
