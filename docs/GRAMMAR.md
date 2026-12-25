# B-Minor Grammar and Parser Design

* Parser implementation: `src/parser.cpp` — a **recursive-descent** parser of type **LL(1)**, with one point of
  two-token lookahead (LL(2)) explained in section 4.
* The same grammar in plain BNF is in `grammar/bminor.bnf`; the tool `tools/ll1check.cpp` computes its FIRST/FOLLOW sets
  and reports LL(1) conflicts (full output: `docs/first_follow_output.txt`).
* EBNF notation: `{ X }` zero or more repetitions, `[ X ]` optional, `|` alternative, `'x'` a literal terminal, and
  upper-case names (`IDENT`, `INT_LIT`, `CHAR_LIT`, `STRING_LIT`, `BOOL_LIT`) are lexical token categories.

## 1. Complete grammar (EBNF)

```ebnf
(* ---------- program and declarations ---------- *)
program        ::= { decl } EOF ;
decl           ::= IDENT ':' decl_tail ;
decl_tail      ::= 'function' return_type '(' [ param_list ] ')' func_body
                 | type_spec [ '=' initializer ] ';' ;
func_body      ::= ';'                     (* prototype *)
                 | '=' block ;             (* function definition *)
param_list     ::= param { ',' param } ;
param          ::= IDENT ':' type_spec ;
return_type    ::= type_spec | 'void' ;
type_spec      ::= 'integer' | 'boolean' | 'char' | 'string'
                 | 'array' '[' [ expr ] ']' type_spec ;
initializer    ::= expr
                 | '{' [ initializer { ',' initializer } ] '}' ;

(* ---------- statements ---------- *)
statement      ::= block | if_stmt | for_stmt | while_stmt | print_stmt
                 | return_stmt
                 | decl                    (* when the next two tokens are IDENT ':' *)
                 | expr_stmt ;
block          ::= '{' { statement } '}' ;
if_stmt        ::= 'if' '(' expr ')' statement [ 'else' statement ] ;
for_stmt       ::= 'for' '(' [ expr ] ';' [ expr ] ';' [ expr ] ')' statement ;
while_stmt     ::= 'while' '(' expr ')' statement ;
print_stmt     ::= 'print' [ expr_list ] ';' ;
return_stmt    ::= 'return' [ expr ] ';' ;
expr_stmt      ::= expr ';' ;
expr_list      ::= expr { ',' expr } ;

(* ---------- expressions: from lowest to highest precedence ---------- *)
expr           ::= assignment ;
assignment     ::= logical_or [ '=' assignment ] ;                         (* right-associative *)
logical_or     ::= logical_and { '||' logical_and } ;
logical_and    ::= comparison  { '&&' comparison } ;
comparison     ::= additive { ( '<' | '<=' | '>' | '>=' | '==' | '!=' ) additive } ;
additive       ::= multiplicative { ( '+' | '-' ) multiplicative } ;
multiplicative ::= power { ( '*' | '/' | '%' ) power } ;
power          ::= unary [ '^' power ] ;                                   (* right-associative *)
unary          ::= ( '-' | '!' ) unary | postfix ;
postfix        ::= primary { '[' expr ']' | '(' [ expr_list ] ')' | '++' | '--' } ;
primary        ::= INT_LIT | CHAR_LIT | STRING_LIT | BOOL_LIT | IDENT
                 | '(' expr ')' ;
```

### Operator precedence and associativity (highest first)

| Level | Operators | Associativity |
|---|---|---|
| 1 | `( )` grouping, `[ ]` indexing, `f( )` call | left |
| 2 | postfix `++ --` | left |
| 3 | prefix (unary) `-` `!` | right |
| 4 | `^` exponentiation | right |
| 5 | `* / %` | left |
| 6 | `+ -` | left |
| 7 | `< <= > >= == !=` | left |
| 8 | `&&` | left |
| 9 | `\|\|` | left |
| 10 | `=` assignment | right |

Consequences: `-a ^ b` is `(-a) ^ b`; `2 ^ 3 ^ 2` is `2 ^ (3 ^ 2)`; `a = b = c` is `a = (b = c)`.

## 2. Left recursion

The natural, mathematical form of the expression rules is left-recursive, for example:

```
additive ::= additive ('+' | '-') multiplicative | multiplicative        (* direct left recursion *)
postfix  ::= postfix '[' expr ']' | postfix '(' args ')' | postfix '++' | primary
```

In a recursive-descent parser such a rule leads to **infinite recursion** (the first thing the function `additive`
does is call itself). Left recursion is removed by rewriting `A ::= A α | β` as `A ::= β { α }`:

```
additive ::= multiplicative { ( '+' | '-' ) multiplicative }
postfix  ::= primary { '[' expr ']' | '(' [ expr_list ] ')' | '++' | '--' }
```

The same is done for every left-associative binary level (`||`, `&&`, comparison, `+ -`, `* / %`), and a `while`
loop in the parser (function `parseLeftAssoc`) builds the left-associative structure `((a - b) - c)`. For `^` and
`=`, which are **right-associative**, right recursion (`power ::= unary [ '^' power ]`) is used, which poses no
problem for LL(1).
The final grammar (and its BNF form in `grammar/bminor.bnf`) has no left recursion: in every rule the first symbol on
the right-hand side is either a terminal or a non-terminal lower in the precedence hierarchy.

## 3. Mapping of non-terminals to parser functions

| Non-terminal | Function | | Non-terminal | Function |
|---|---|---|---|---|
| `program` | `parseProgram` | | `assignment` | `parseAssignment` |
| `decl` / `decl_tail` | `parseDeclaration` | | `logical_or` | `parseOr` |
| `param` | `parseParam` | | `logical_and` | `parseAnd` |
| `type_spec` / `return_type` | `parseTypeSpec` / `parseReturnType` | | `comparison` | `parseComparison` |
| `initializer` | `parseInitializer` | | `additive` | `parseAdditive` |
| `statement` | `parseStatement` | | `multiplicative` | `parseMultiplicative` |
| `block` | `parseBlock` | | `power` | `parsePower` |
| `if/for/while/print/return` | `parseIf` … `parseReturn` | | `unary` | `parseUnary` |
| `expr_stmt` | inside `parseStatementInner` | | `postfix` / `primary` | `parsePostfix` / `parsePrimary` |

## 4. FIRST / FOLLOW and LL(1) conflicts

The sets are computed with `make ll1check && ./ll1check grammar/bminor.bnf --sets`. Some important ones:

| Non-terminal | FIRST |
|---|---|
| `type_spec` | `'integer' 'boolean' 'char' 'string' 'array'` |
| `statement` | `'{' 'if' 'for' 'while' 'print' 'return' IDENT '-' '!' '(' INT_LIT CHAR_LIT STRING_LIT BOOL_LIT` |
| `expr` / `unary` / `power` | `'-' '!' '(' IDENT INT_LIT CHAR_LIT STRING_LIT BOOL_LIT` |
| `primary` | `'(' IDENT INT_LIT CHAR_LIT STRING_LIT BOOL_LIT` |

Running the tool on the grammar reports **exactly two conflicts**; both are well known and resolved explicitly in the
parser:

```
conflict in 'statement' on {IDENT}
    alt 7: decl          (FIRST = IDENT)
    alt 8: expr_stmt     (FIRST contains IDENT)
conflict in 'else_part' on {'else'}
    alt 1: 'else' statement
    alt 2: eps           (FOLLOW(else_part) contains 'else')
Number of LL(1) conflicts: 2
```

### Conflict 1 — local declaration vs. expression statement (`IDENT`)

`x: integer = 3;` (a declaration) and `x = 3;` (an expression) both start with `IDENT`. **Resolution: two-token
lookahead, LL(2).** If the token after `IDENT` is `:`, it is a declaration. This decision is unambiguous because `:`
never appears inside an expression (B-Minor has no conditional operator `?:` and no labels). Implementation: the
condition `peek(1).kind == COLON` in `parseStatementInner`. The same rule detects the start of a declaration at the top
level (`program`). The grammar is therefore LL(2) at this single point only.

### Conflict 2 — dangling else

In `if (a) if (b) x; else y;` the `else` could belong to the inner `if` or (according to FOLLOW) to the outer one.
**Resolution: greedy matching** — an `else` always binds to the nearest `if` that has no `else` yet. In the
recursive-descent parser this is the check `if (match(KW_ELSE))` right after the `then` statement, which resolves the
ambiguity in the standard way (as in C). (Test `Dangling else binds to the nearest if` in `tests/test_main.cpp`.)

All other rules (including the helper non-terminals `*_tail`, `*_rest`) have no LL(1) conflicts.

## 5. Abstract syntax tree (AST)

Defined in `include/bminor/ast.h`. Every node has:

* a **location** (`SourceLoc`: file, line, column, offset) of the first token of its construct;
* `endOffset`, the byte offset just after its last token (used for diagnostic lengths and for the scope ranges that
  code completion relies on; added in phase 2);
* a **type slot** `TypePtr type` that is `nullptr` after parsing and is filled in by the semantic analyzer (phase 2)
  for every expression; `bminor --ast` prints it after analysis.

| Leaf nodes | `Identifier`, `IntLiteral`, `CharLiteral`, `StringLiteral`, `BoolLiteral` (and `ErrorExpr`, `ErrorStmt`) |
|---|---|
| Inner expression nodes | `BinaryExpr`, `UnaryExpr`, `PostfixExpr`, `AssignExpr`, `CallExpr`, `IndexExpr`, `InitList` |
| Inner statement nodes | `Block`, `IfStmt`, `ForStmt`, `WhileStmt`, `PrintStmt`, `ReturnStmt`, `ExprStmt` |
| Declarations and types | `Program`, `VarDecl`, `FuncDecl` (prototype: `body == nullptr`), `Param`, `TypeNode` |

For `return n * factorial(n - 1);` the output of `bminor --ast file.bm` has the structure given in the project handout
(after semantic analysis each expression line also ends with its type, e.g. `: integer`):

```
ReturnStmt
  value: BinaryExpr(op='*')
    left: Identifier(name='n', loc=3:12)
    right: CallExpr(callee='factorial', loc=3:16)
      args[0]: BinaryExpr(op='-')
        left: Identifier(name='n', loc=3:26)
        right: IntLiteral(value=1, loc=3:30)
```

## 6. Error recovery (panic mode)

* Every error is recorded with a suitable message and position (`file:line:col`) and parsing continues; the program
  never stops.
* **Statement level** (`synchronizeStmt`): tokens are skipped up to a synchronization point: right after a `;`, before
  a `}` (for the enclosing block), before the keywords `if for while return print`, or at the start of a declaration
  (`IDENT :`). The broken statement is replaced by an `ErrorStmt` node in the AST.
* **Top level** (`synchronizeTopLevel`): a broken declaration is skipped up to a `;`, over a whole `{ ... }` body
  (counting braces), or up to the next declaration; balanced parentheses are skipped in one go.
* **Recovery by token insertion:** for a missing `;` `)` `]` the error is reported and the parser continues as if the
  token were present (handout example: `if (y > 0 {` → "expected ')' ...", yet the body of the `if` is parsed
  correctly). The error is placed at the end of the previous token.
* **Local parameter recovery:** a broken parameter is skipped up to `,` or `)`, but the function body is still parsed.
* To avoid cascading messages, at most one error is recorded per token, and after a lexical error the "missing token"
  messages it would cause are suppressed.
* Guaranteed progress: if a statement returns without consuming any token, one token is consumed, so there are no
  infinite loops (tested with 3000 random inputs). Nesting deeper than 200 levels gives a "nested too deeply" error so
  that the stack cannot overflow.

Erroneous sample inputs: `examples/errors_lexical.bm` and `examples/errors_syntax.bm`.
