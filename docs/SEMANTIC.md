# Phase 2: Semantic Analysis and IntelliSense

This document describes the design of the semantic analyzer, the symbol table, the type system, the code-completion
engine, symbol information on hover, and the diagnostics system. The input of this phase is the phase 1 AST; every
phase 1 feature is preserved.

## 1. Code layout

| File | Responsibility |
|---|---|
| `include/bminor/types.h`, `src/types.cpp` | Type expressions (`Type`): `integer` `boolean` `char` `string` `void` `array` `function` and the `error` type |
| `include/bminor/symbol_table.h`, `src/symbol_table.cpp` | `Symbol`, `Scope` (the scope tree), `SymbolTable` (lookup along the scope chain, text and JSON dump) |
| `include/bminor/semantic.h`, `src/semantic.cpp` | Two-pass analyzer: declaration scan, name resolution, type checking, initialization flow analysis |
| `include/bminor/intellisense.h`, `src/intellisense.cpp` | Context-aware code completion and hover |
| `include/bminor/diagnostics.h`, `src/diagnostics.cpp` | Structured diagnostics (severity, code, file, line, column, length, notes) and JSON output |
| `tests/test_semantic.cpp` | Phase 2 tests (run together with the phase 1 tests by `make test`) |

Changes needed in phase 1: every AST node now stores, besides its start location, an `endOffset` (the end of its last
token) so that the length of an error region and the source range of each scope are known; the `type` slot of every
expression node is filled with its computed type (`--ast` shows it); and the lexer and parser report their errors with
a code and an exact length.

## 2. Symbol table

Every entry (`Symbol`) has all the required fields:

| Field in the handout | Implementation |
|---|---|
| `name` | `Symbol::name` |
| `kind` | `SymbolKind::Variable / Parameter / Function` |
| `type` | `Symbol::type` (a `Type`; for a function, the type `function ret (params)`) |
| `scope` | `Symbol::scope` — pointer to the enclosing scope node |
| `definition_loc` | `Symbol::definitionLoc` (file, line and column of the name in the first declaration) |
| `references` | `Symbol::references` — every location where the symbol is used |
| `signature` | `Symbol::signature()`, e.g. `(integer, char) -> boolean`; plus `paramNames`, `prototypeLocs`, `bodyLoc` |
| `is_initialized` | `Symbol::isInitialized` |
| `is_used` | `Symbol::isUsed` — only *reads* count; the left-hand side of an assignment is not a use |

### Scope hierarchy

Scopes form a tree (`Scope::parent`, `Scope::children`). Each scope also records its source range `[begin, end)` so
that the completion engine can find the innermost scope at the cursor (`SymbolTable::scopeAt`).

* **Global Scope** — global variables and functions.
* **Function Scope [f]** — the parameters and the top-level declarations of the body of `f`. As in C, the function
  body does not open a scope separate from the parameters, so `x: integer;` next to a parameter named `x` is a
  *duplicate declaration*, not shadowing.
* **Block Scope [...]** — for every `{...}` block, and for the branches of `if` / `else` and the bodies of `while` /
  `for` (even when the body is a single statement, as in the handout's Listing 2 "if-true branch"). Labels: `block`,
  `if-true branch`, `if-false branch`, `while body`, `for body`.

```
$ ./bminor --symbols examples/factorial.bm
Global Scope
  [function]  'factorial' : (integer) -> integer  defined at 2:1
              refs: 4:16 | used: yes
  Function Scope [factorial]
    [param]  'n' : integer  defined at 2:31
             refs: 3:9, 4:12, 4:26 | initialized: yes | used: yes
    Block Scope [if-true branch]
      (no new declarations)
```

`--symbols --format json` prints the same tree with all the fields as JSON (sample: `docs/samples/`).

## 3. Two-pass strategy and forward references

* **Pass 1 — declaration scan:** all global variables, prototypes and function definitions are entered into the
  Global Scope. The prototype and the definition of a function are merged into one symbol, **provided their
  signatures are identical** (return type and the types of all parameters; parameter names may differ — the names are
  taken from the definition). Errors: `conflicting-declaration` (different signature), `redefinition` (two bodies),
  `duplicate-declaration` (name already used by a variable/function).
* **Pass 2 — reference resolution:** function bodies and global initializers are walked in source order, and every
  identifier is bound to its declaration through the scope chain.

**Forward-reference rule (per the note in the handout and the B-Minor specification):** collecting the declarations
in pass 1 does not grant permission to use a name before its declaration. B-Minor is like C: every name must be
declared before it is used, and the legal way to refer to a function ahead of its definition is a **prototype**. Using
a function or global variable that is declared further down produces the error `use-before-declaration` (with a note
pointing at the declaration and a suggestion to add a prototype). The role of pass 1 here is to make the message
precise ("declared later") instead of "undefined". If the instructor/TA considers forward calls without a prototype
legal, the option `--allow-forward-calls` accepts them (global variables must still be declared before use).

## 4. Name resolution and shadowing

1. The search starts in the current scope and moves outwards scope by scope up to the Global Scope.
2. If the name is not found: error `undefined-symbol` at the exact position; if a similar name is visible, a
   "did you mean" suggestion is given (edit distance with transpositions). Each undefined name is reported once per
   function to avoid cascading errors.
3. Declaring a name that exists in a visible outer scope: warning `shadowed-declaration`, with a note at the outer
   declaration. Declaring it again in the **same** scope: error `duplicate-declaration`.
4. Every reference is bound to **the symbol itself** (not to the name): `SemanticResult::symbolAt` maps the offset of
   each identifier token to a symbol pointer, so two symbols with the same name in different scopes are never mixed up
   (the handout's example 3 is checked in the tests).
5. An initializer is checked before the name is bound (the order of the textbook's `decl_resolve`): in
   `x: integer = x + 1;` inside a function, the `x` on the right refers to the outer `x`.

## 5. Type system

B-Minor is strict and has **no implicit conversions**. Every expression node is annotated with its type.

| Construct | Rule | Result type |
|---|---|---|
| Literals | number → `integer`, `true/false` → `boolean`, `'c'` → `char`, `"s"` → `string` | |
| `+ - * / % ^` and unary `-` | both operands `integer` | `integer` |
| `< <= > >=` | both `integer` (textbook section 7.3) | `boolean` |
| `== !=` | same type, and not `void` / `array` / `function` | `boolean` |
| `&& \|\| !` | `boolean` | `boolean` |
| `++ --` | `integer` operand that is a variable or an array element | `integer` |
| Assignment `a = b` | both sides exactly the same type; a whole array cannot be assigned; a function cannot be assigned to | type of the left side |
| Call `f(args)` | `f` must be a function; same number of arguments; each argument exactly the parameter's type (an `array []` parameter accepts an array of any size) | return type |
| Index `a[i]` | `a` is an array (a string cannot be indexed), `i` is `integer`; a constant out-of-range index is a warning | element type |
| `return e` | type of `e` = the function's return type; a `void` function returns no value; a non-`void` function must return a value | |
| `if` / `while` / `for` condition | `boolean` | |
| `print` | only `integer` `boolean` `char` `string` (not an array, not the result of a `void` function) | |
| Variable declaration | initializer of the same type; arrays only with `{...}`; at most as many elements as the array size; nested lists for multi-dimensional arrays | |
| Global variable | the initializer must be a constant (`3`, `-3`, `'c'`, `"s"`, `true`, `{...}` of constants) | |
| Array size | a positive integer constant; `array []` only for parameters, or when a `{...}` initializer determines the size | |
| Return type | `integer` `boolean` `char` `string` or `void` (a function does not return an array) | |
| `main` | must return `integer` (error); parameters: none or `(argc: integer, argv: array [] string)` (warning) | |
| Nested functions | not allowed (`nested-function`) | |

### Preventing cascading errors

After an error the type of that expression becomes `error`; the `error` type is treated as compatible with everything
and no rule reports an error on it again. For example, `while (b + 1)` with `b: boolean` gives **one** error (invalid
operand), not a second one saying "the condition is not boolean". An undefined symbol is reported once per function,
and broken statements (`ErrorStmt`) already reported by the parser are skipped. The analysis never stops; the rest of
the program is still checked.

## 6. Flow analysis: initialization and return

The analyzer tracks the set of local variables that are *definitely initialized* along the execution paths:

* `if/else`: intersection of the two branches; `if` without `else`: intersection with the state before it.
* Loops: the body may not run, so after the loop the state after the condition holds. `for(;;)` and `while(true)`
  (B-Minor has no `break`) make the code after them unreachable.
* `return` closes the path.

Results: the warning `use-before-init` (reading a variable that has not received a value on every path; once per
variable), and the warning `missing-return` (reaching the end of a non-`void` function without a `return`).
Parameters, global variables (zero-initialized) and arrays (filled with zeros per the specification) count as
initialized. The info messages `unused-variable` / `unused-parameter` are for symbols that are never read.

## 7. Code-completion engine

`./bminor --complete LINE:COL file.bm` (column counted in characters, starting at 1).

**a) Context detection** from the tokens before the cursor (not from the AST, so that it also works on incomplete
code):

| Context | Detected | Suggestions |
|---|---|---|
| `statement` | after `;` `{` `}` `else` or the `)` of an if/while/for header | all visible symbols + statement keywords (`if for while print return`) |
| `expression` | after an operator, `=`, `return`, `print`, `,`, `[` | symbols; `void` functions are removed; expected type from the operator / left side of an assignment / the function's return type |
| `call-argument` | inside `f(...)`; the argument number is found by counting the commas at the same nesting level | symbols whose type matches the parameter at that position come first |
| `condition` | inside the parentheses of `if` / `while` or the second part of `for` | `boolean` symbols and `true/false` first |
| `type` | after `:` | `integer boolean char string array` (+ `function` at the global level) |
| `return-type` | after `function` | `void integer boolean char string` |
| `none` | inside a comment/string/number, or right after a complete operand | nothing |

**b) Symbol-table query:** the innermost scope containing the cursor is found and the chain is walked up to Global.
A symbol declared after the cursor is not visible yet, an inner symbol hides an outer symbol with the same name, and
symbols of other scopes (for example the parameters of another function) are never suggested.

**c) Filtering and ranking:** case-sensitive prefix match > case-insensitive prefix match > fuzzy match
(subsequence, e.g. `cnt` → `count`). Then: match with the expected type, symbols before keywords, deeper scope first,
and alphabetical order.

Incomplete code: the parser's phase 1 error recovery keeps every well-formed declaration, and an unclosed block extends
to the end of the file; so in the handout's example 5 (`res|` in an incomplete function) exactly
`result | variable | integer` is suggested.

**d) Hover:** `./bminor --hover LINE:COL file.bm` binds the identifier under (or right before) the cursor, through
`symbolAt`, to the very declaration it refers to, and shows its name, kind, type, signature (with parameter names),
scope, declaration/prototype/definition locations, references, and initialization/usage status. In the `--html`
output the same information appears as a tooltip when the mouse rests on an identifier, and semantic errors, warnings
and infos are underlined under the relevant token.

## 8. Diagnostics and error reporting

Every message has `severity` (error / warning / info), `phase` (lexical / syntax / semantic), `code`, `message`,
`file`, `line`, `column`, `length` and, when needed, `notes` (e.g. the location of a previous declaration). Messages are
sorted by position.

Text (on stderr):
```
t.bm:8:18: error: cannot initialize 'x' of type integer with a value of type string [semantic]
      x: integer = "hi";
                   ^~~~
```
JSON (`--format json`, on stdout):
```json
{"severity": "error", "phase": "semantic", "code": "type-mismatch",
 "message": "cannot initialize 'x' of type integer with a value of type string",
 "file": "t.bm", "line": 8, "column": 18, "length": 4, "notes": []}
```

| Phase | Code | Severity | Example |
|---|---|---|---|
| Lexer | `unrecognized-character` | error | `@` |
| Lexer | `unterminated-string` / `unterminated-comment` / `unterminated-character-literal` / `invalid-character-literal` | error | `"hello` |
| Parser | `unexpected-token` | error | `x: integer = ;` |
| Parser | `missing-delimiter` | error | `if (x > 0 {` |
| Parser | `invalid-assignment-target`, `integer-overflow` | error | `1 = x;` |
| Semantic | `undefined-symbol` | error | an undeclared variable |
| Semantic | `use-before-declaration` | error | calling a function declared further down without a prototype |
| Semantic | `type-mismatch` | error | `x: integer = "hi";` |
| Semantic | `argument-type-mismatch` | error | `writechar(65)` |
| Semantic | `wrong-argument-count` | error | `foo(1, 2)` for a one-parameter function |
| Semantic | `return-type-mismatch` | error | an integer function that returns a boolean |
| Semantic | `duplicate-declaration` / `conflicting-declaration` / `redefinition` | error | two `x` in one scope |
| Semantic | `invalid-operand`, `condition-not-boolean`, `not-a-function`, `function-as-value`, `not-an-array`, `index-not-integer`, `array-assignment`, `initializer-mismatch`, `invalid-array-size`, `invalid-return-type`, `invalid-print-argument`, `non-constant-initializer`, `nested-function`, `main-signature` | error | |
| Semantic | `shadowed-declaration` | warning | an inner `x` hides an outer `x` |
| Semantic | `use-before-init` | warning | reading `x` before it has a value |
| Semantic | `missing-return`, `index-out-of-bounds` | warning | |
| Semantic | `unused-variable` / `unused-parameter` | info | declared but never read |

Exit status: `0` no errors (warnings and infos do not count), `1` errors found, `2` usage error. `--hover` and
`--complete` are editor queries and always return `0` unless run together with `--check`.

## 9. Assumptions and design decisions (where the language specification is not explicit)

* **Forward references:** declaration before use (as in C); a prototype is the legal way; `--allow-forward-calls` for a
  lenient mode.
* **Comparisons:** per textbook section 7.3, `< <= > >=` only on integers and `== !=` on any two values of the same
  type except void/array/function (so `"a" == "b"` and `'a' != 'b'` are allowed).
* **Strings:** a type of their own, not arrays of char; so `s[0]` is an error. A string variable can be assigned a new
  value.
* **Arrays:** fixed size; assigning or comparing whole arrays is not allowed; passing to an `array []` parameter of any
  size is allowed.
* **Parameter scope:** the same scope as the function body (as in C).
* **Global variables without an initializer** are assumed to be zero; local scalar variables without an initializer
  are *uninitialized*.

## 10. Limitations

* If the header of a function is so broken that the parser discards the whole declaration (`ErrorStmt`), the symbols
  of that function are not recorded. The parser has local recovery for parameters, so in practice this is rare.
* Initialization is not tracked for individual array elements (arrays are filled with zeros as a whole).
* `&&` and `||`: assignments inside the second operand are conservatively ignored by the initialization analysis
  (they might not execute).
* In complex expressions the completion engine takes the expected type only from the nearest operator or parenthesis.

## 11. Tests

`make test` runs all phase 1 and phase 2 tests (400 checks). The phase 2 tests cover: the structure of the symbol
table and scopes (examples 1 to 3 of the handout), merging of prototypes and definitions, forward references,
shadowing and duplicate declarations, more than 30 type errors that must each produce **exactly one** error (to make
sure there are no cascading errors), valid programs that must produce no error, flow analysis, the text and JSON
formats of diagnostics, every completion context (including example 5), hover, and 2000 random (fuzz) inputs on which
the analyzer and IntelliSense must not crash. The whole suite also runs cleanly under AddressSanitizer and UBSan.
