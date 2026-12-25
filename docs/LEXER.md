# B-Minor Lexical Analyzer (Lexer)

Implementation: `src/lexer.cpp` and `include/bminor/lexer.h` — a **hand-written DFA** (transition function
`Lexer::step`) driven by the **longest match (maximal munch)** rule.

## 1. Token categories and regular expressions

| Category | Token kind (`TokenKind`) | Regular expression / formal description |
|---|---|---|
| Keywords | `KW_ARRAY KW_BOOLEAN KW_CHAR KW_ELSE KW_FOR KW_FUNCTION KW_IF KW_INTEGER KW_PRINT KW_RETURN KW_STRING KW_VOID KW_WHILE` | finite set: `array｜boolean｜char｜else｜for｜function｜if｜integer｜print｜return｜string｜void｜while` |
| Boolean literals | `BOOL_LIT` | `true｜false` |
| Identifier | `IDENT` | `[a-zA-Z_][a-zA-Z0-9_]*` |
| Integer literal | `INT_LIT` | `[0-9]+` |
| Character literal | `CHAR_LIT` | `'([^'\\\n\r]｜\\[^\n\r])'` |
| String literal | `STRING_LIT` | `"([^"\\\n\r]｜\\[^\n\r])*"` |
| Operators | `PLUS MINUS STAR SLASH PERCENT CARET INC DEC NOT LT LE GT GE EQ NE AND OR ASSIGN` | `+ - * / % ^ ++ -- ! < <= > >= == != && ｜｜ =` |
| Delimiters | `LPAREN RPAREN LBRACKET RBRACKET LBRACE RBRACE COMMA SEMI COLON` | `( ) [ ] { } , ; :` |
| Line comment | `COMMENT` | `//[^\n\r]*` |
| Block comment | `COMMENT` | `/\*([^*]｜\*+[^*/])*\*+/` (not nested) |
| Whitespace | — (discarded) | `[ \t\n\r\f\v]+` |
| Error | `INVALID` | any character that does not start a token |

Notes:

* **The minus sign is not part of a numeric literal.** `-` is always a `MINUS` token and the parser interprets it as a
  unary or binary operator, so `n - 1`, `n -1` and `n-1` all become three tokens (as in the project handout's example).
* `true` and `false` are in the keyword table but are returned as `BOOL_LIT`.
* A string literal cannot span a line break. An escape `\x` is valid in strings and characters (the parser decodes
  `\n \t \r \0` as themselves and any other `\x` as the character `x`).
* Columns are counted in Unicode characters (not bytes), so comments with non-ASCII text (e.g. Persian) do not shift
  column numbers.

## 2. DFA

DFA states (`Lexer::State`): a start state, one state per simple category, and intermediate states for multi-character
constructs. Accepting states are mapped to token kinds by `Lexer::accepting`.

```
START --[A-Za-z_]--> IDENT --[A-Za-z0-9_]--> IDENT          (accepting: IDENT; the keyword table is checked after acceptance)
START --[0-9]------> INT   --[0-9]---------> INT            (accepting: INT_LIT)
START --'/'--------> SLASH --'/'--> LINE_COMMENT --(anything but \n \r)--> LINE_COMMENT
                           --'*'--> BLOCK --'*'--> BLOCK_STAR --'/'--> BLOCK_END (accepting)
                                    BLOCK --(not *)--> BLOCK ;  BLOCK_STAR --'*'--> BLOCK_STAR ; BLOCK_STAR --(not * or /)--> BLOCK
START --'"'--------> STR --'\'--> STR_ESC --(anything but end of line)--> STR ;  STR --'"'--> STR_END (accepting)
START --'\''-------> CHAR0 --(one character)--> CHAR_BODY --'\''--> CHAR_END (accepting) ;  CHAR0 --'\'--> CHAR_ESC --(one character)--> CHAR_BODY
START --'+'--> PLUS --'+'--> INC      START --'-'--> MINUS --'-'--> DEC
START --'<'--> LT --'='--> LE         START --'>'--> GT --'='--> GE
START --'='--> ASSIGN --'='--> EQ     START --'!'--> NOT --'='--> NE
START --'&'--> AMP (non-accepting) --'&'--> AND      START --'|'--> PIPE (non-accepting) --'|'--> OR
START --( ) [ ] { } , ; :--> the accepting state of that delimiter
START --* % ^--> STAR / PERCENT / CARET (accepting)
```

### Longest match (maximal munch)

`Lexer::scanToken` runs the machine until it reaches the `DEAD` state and remembers the last position at which the
machine was in an accepting state. The input is then rewound to that point and the token is built. As a result:

* `<=` is one `LE` token, not `LT` followed by `ASSIGN`; `==` is one `EQ`; `++` is one `INC`; `&&` is one `AND`.
* `a+++b` → `a` `++` `+` `b`, and `a<=b` → `a` `<=` `b`.
* `12abc` → `INT_LIT(12)` and `IDENT(abc)`.

### Keyword priority over identifiers

Both rules (keyword and identifier) match `return` with the same length; the keyword wins: after the identifier DFA
accepts a lexeme, the lexeme is looked up in the keyword table. Because the longest match is chosen first, `returnx`,
`integer_` and `_if` stay identifiers while `return` and `if` become keywords. Letter case matters (`If` is an
identifier).

## 3. Error handling

The lexer never stops and never throws. Every error records a `Diagnostic` (file, line, column, message):

| Situation | Behaviour |
|---|---|
| Unknown character (`@ # $ ? ~`, a lone `&` or `\|`, non-ASCII bytes outside strings/comments) | an `INVALID` token for that single character (the whole UTF-8 sequence); the exact position is recorded, the character is skipped and analysis continues. |
| Unterminated string `"abc` | a `STRING_LIT` token with `malformed=true` up to the end of that line; analysis continues on the next line. |
| Unterminated block comment `/* ...` | a `COMMENT` token with `malformed=true` up to the end of the file; the error is reported at the `/*`. |
| Invalid character literal `''`, `'ab'`, `'a` | a `CHAR_LIT` token with `malformed=true` (up to the last `'` on that line, or to the end of the line). |

`INVALID` and `malformed` tokens are shown with a **red underline** by the highlighter. The parser skips `INVALID`
tokens and suppresses the cascading syntax errors they would cause.

Example (from the project handout): in `x: integer = 5@;` the token `INVALID('@')` is reported at `1:15`, and the next
line (`y: integer = 10;`) is analyzed correctly.
