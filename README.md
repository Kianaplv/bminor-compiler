# B-Minor Front-End

Lexical analyzer (DFA), EBNF grammar, LL(1) recursive-descent parser, abstract syntax tree (AST), panic-mode error
recovery and an AST-based syntax highlighter (ANSI and HTML output) for the **B-Minor** language — **Phase 1**.

**Phase 2:** semantic analysis — a hierarchical symbol table built with a two-pass strategy, name resolution with
shadowing detection, the strict B-Minor type system, flow analysis (use before initialization, missing return), an
IntelliSense engine (context-aware code completion and hover) and structured diagnostics (text and JSON).
Details: [`docs/SEMANTIC.md`](docs/SEMANTIC.md).

## Build and run

```bash
make            # build ./bminor
make test       # build and run the unit tests (./run_tests)
make ll1check   # tool that computes FIRST/FOLLOW sets and LL(1) conflicts
```

Windows (MinGW): `mingw32-make`; or with CMake: `cmake -S . -B build && cmake --build build`.

```bash
./bminor examples/all_features.bm                  # colored source in the terminal (ANSI)
./bminor --html out.html examples/all_features.bm  # standalone HTML page
./bminor --tokens examples/factorial.bm            # token table (kind, lexeme, file:line:column)
./bminor --token-stream examples/factorial.bm      # IDENT(factorial) COLON KW(function) ...
./bminor --ast examples/factorial.bm               # AST dump
./ll1check grammar/bminor.bnf --sets               # FIRST/FOLLOW sets + conflicts
```

### Phase 2: semantic analysis and IntelliSense

Semantic analysis always runs after parsing; the options below only select what is printed.

```bash
./bminor --check examples/errors_semantic.bm            # diagnostics only (lexical, syntax, semantic)
./bminor --symbols examples/semantic_valid.bm           # symbol table as a tree of scopes
./bminor --ast examples/factorial.bm                    # AST with the computed type of every expression
./bminor --complete 15:8 examples/completion_demo.bm    # completion suggestions for a cursor at line 15, column 8
./bminor --hover 17:13 examples/completion_demo.bm      # information about the symbol under the cursor
./bminor --format json --check --symbols examples/errors_semantic.bm   # machine-readable output (one JSON object on stdout)
./bminor --html out.html examples/errors_semantic.bm    # HTML with symbol tooltips and error/warning underlines
./bminor --allow-forward-calls file.bm                  # accept calls to functions declared later without a prototype
```

Exit status: `0` no errors (warnings and info messages do not count), `1` lexical/syntax/semantic errors found (the
colored output is still produced), `2` usage or I/O error. `--hover` and `--complete` are editor queries and return
`0` (unless combined with `--check`).
Diagnostics are printed to `stderr`, sorted by position, in the form
`file:line:col: error|warning|info: message [lexical|syntax|semantic]`, followed by the source line, a `^~~~` marker as
long as the faulty region, and related notes (for example the location of a previous declaration).
In JSON each diagnostic has `severity`, `phase`, `code`, `message`, `file`, `line`, `column`, `length` and `notes`.


## Project layout and documentation

- `src/`, `include/bminor/` — lexer, parser, AST, highlighter, command-line interface
- Phase 2: `types` (type system), `symbol_table` (symbols and scopes), `semantic` (two-pass analyzer),
  `intellisense` (completion and hover), `diagnostics` (structured messages and JSON)
- `tests/` — phase 1 and phase 2 unit tests (`make test`); `examples/` — valid and erroneous B-Minor programs
  (`errors_semantic.bm`, `semantic_valid.bm`, `completion_demo.bm` for phase 2)
- [`docs/SEMANTIC.md`](docs/SEMANTIC.md) — symbol table, scopes, forward references, type rules, flow analysis,
  IntelliSense, diagnostic codes, assumptions and limitations
- [`docs/LEXER.md`](docs/LEXER.md) — regular expressions, DFA, longest match, keyword priority, lexical errors
- [`docs/GRAMMAR.md`](docs/GRAMMAR.md) — EBNF grammar, left-recursion removal, FIRST/FOLLOW, conflicts, AST, error recovery
- `grammar/bminor.bnf` — BNF grammar (input of the `ll1check` tool)
- `docs/samples/` — sample outputs (highlighted HTML, symbol tables, diagnostics, completion, hover)

## Main design decisions

- **Lexer:** hand-written DFA with longest match; keywords are looked up in a table after an identifier is accepted.
- **Parser:** LL(1) recursive descent (with a single LL(2) point: local declaration vs. expression); a dangling
  `else` binds to the nearest `if`.
- **Error recovery:** panic mode with `;`, `}` and statement keywords as synchronization points, and insertion of a
  missing `;` `)` `]`.
- **Highlighting:** AST-based, so that function names are distinguished from variables.
- **Semantic analysis (phase 2):** two passes (scan of the global declarations, then name resolution and type checking
  in source order); a scope tree in which every scope knows its source range; an `error` type that prevents cascading
  errors; declaration before use (prototypes enable forward references).
- **IntelliSense:** the context comes from the tokens before the cursor (so it works on incomplete code); symbols come
  from the symbol table and the innermost scope at the cursor; ranking by prefix, fuzzy match, expected type and scope
  depth.

## Assumptions about the B-Minor language

The language follows the B-Minor specification of *Introduction to Compilers and Language Design* (Thain) and the
examples in the project handout: declarations `name: type [= value];`, functions `f: function ret (params) = { ... }`,
arrays `array [n] type`, the statements `if/else for while print return`, and the operators
`^ * / % + - < <= > >= == != && || ! ++ -- =`.
