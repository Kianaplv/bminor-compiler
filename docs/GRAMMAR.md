# گرامر زبان B-Minor و طراحی تحلیلگر نحوی

* پیاده‌سازی پارسر: `src/parser.cpp` — **تحلیلگر بازگشتی نزولی (Recursive-Descent)** از نوع **LL(1)**، با یک نقطه‌ی
  پیش‌نگری دوتایی (LL(2)) که در بخش ۵ توضیح داده شده است.
* همین گرامر به شکل BNF خالص در `grammar/bminor.bnf` آمده و ابزار `tools/ll1check.cpp` مجموعه‌های FIRST/FOLLOW را
  از روی آن محاسبه و تعارض‌های LL(1) را گزارش می‌کند (خروجی کامل: `docs/first_follow_output.txt`).
* نمادگذاری EBNF: `{ X }` تکرار صفر یا بیشتر، `[ X ]` اختیاری، `|` انتخاب، `'x'` پایانه‌ی تحت‌اللفظی، و
  نام‌های بزرگ (`IDENT`، `INT_LIT`، `CHAR_LIT`، `STRING_LIT`، `BOOL_LIT`) دسته‌ی توکن‌های لغوی هستند.

## ۱. گرامر کامل (EBNF)

```ebnf
(* ---------- برنامه و اعلان‌ها ---------- *)
program        ::= { decl } EOF ;
decl           ::= IDENT ':' decl_tail ;
decl_tail      ::= 'function' return_type '(' [ param_list ] ')' func_body
                 | type_spec [ '=' initializer ] ';' ;
func_body      ::= ';'                     (* نمونه‌ی اولیه / prototype *)
                 | '=' block ;             (* تعریف تابع *)
param_list     ::= param { ',' param } ;
param          ::= IDENT ':' type_spec ;
return_type    ::= type_spec | 'void' ;
type_spec      ::= 'integer' | 'boolean' | 'char' | 'string'
                 | 'array' '[' [ expr ] ']' type_spec ;
initializer    ::= expr
                 | '{' [ initializer { ',' initializer } ] '}' ;

(* ---------- دستورها ---------- *)
statement      ::= block | if_stmt | for_stmt | while_stmt | print_stmt
                 | return_stmt
                 | decl                    (* وقتی دو توکن بعدی IDENT ':' باشند *)
                 | expr_stmt ;
block          ::= '{' { statement } '}' ;
if_stmt        ::= 'if' '(' expr ')' statement [ 'else' statement ] ;
for_stmt       ::= 'for' '(' [ expr ] ';' [ expr ] ';' [ expr ] ')' statement ;
while_stmt     ::= 'while' '(' expr ')' statement ;
print_stmt     ::= 'print' [ expr_list ] ';' ;
return_stmt    ::= 'return' [ expr ] ';' ;
expr_stmt      ::= expr ';' ;
expr_list      ::= expr { ',' expr } ;

(* ---------- عبارت‌ها: از کم‌اولویت‌ترین تا پراولویت‌ترین ---------- *)
expr           ::= assignment ;
assignment     ::= logical_or [ '=' assignment ] ;                         (* راست‌شرکت‌پذیر *)
logical_or     ::= logical_and { '||' logical_and } ;
logical_and    ::= comparison  { '&&' comparison } ;
comparison     ::= additive { ( '<' | '<=' | '>' | '>=' | '==' | '!=' ) additive } ;
additive       ::= multiplicative { ( '+' | '-' ) multiplicative } ;
multiplicative ::= power { ( '*' | '/' | '%' ) power } ;
power          ::= unary [ '^' power ] ;                                   (* راست‌شرکت‌پذیر *)
unary          ::= ( '-' | '!' ) unary | postfix ;
postfix        ::= primary { '[' expr ']' | '(' [ expr_list ] ')' | '++' | '--' } ;
primary        ::= INT_LIT | CHAR_LIT | STRING_LIT | BOOL_LIT | IDENT
                 | '(' expr ')' ;
```

### جدول تقدم و شرکت‌پذیری عملگرها (از بالاترین)

| سطح | عملگرها | شرکت‌پذیری |
|---|---|---|
| ۱ | `( )` گروه‌بندی، `[ ]` اندیس، `f( )` فراخوانی | چپ |
| ۲ | `++ --` پسوندی | چپ |
| ۳ | `-` `!` پیشوندی (یکانی) | راست |
| ۴ | `^` توان | راست |
| ۵ | `* / %` | چپ |
| ۶ | `+ -` | چپ |
| ۷ | `< <= > >= == !=` | چپ |
| ۸ | `&&` | چپ |
| ۹ | `\|\|` | چپ |
| ۱۰ | `=` انتساب | راست |

نتیجه: `-a ^ b` برابر `(-a) ^ b` است؛ `2 ^ 3 ^ 2` برابر `2 ^ (3 ^ 2)`؛ `a = b = c` برابر `a = (b = c)`.

## ۲. بررسی بازگشت چپ (Left Recursion)

شکل طبیعی و ریاضی قواعد عبارت‌ها بازگشت چپ دارد، مثلاً:

```
additive ::= additive ('+' | '-') multiplicative | multiplicative        (* بازگشت چپ مستقیم *)
postfix  ::= postfix '[' expr ']' | postfix '(' args ')' | postfix '++' | primary
```

چنین قاعده‌ای در تحلیلگر بازگشتی نزولی به **بازگشت بی‌نهایت** می‌انجامد (تابع `additive` اولین کارش فراخوانی
خودش است). حذف بازگشت چپ با تبدیل `A ::= A α | β` به `A ::= β { α }` انجام شده است:

```
additive ::= multiplicative { ( '+' | '-' ) multiplicative }
postfix  ::= primary { '[' expr ']' | '(' [ expr_list ] ')' | '++' | '--' }
```

برای همه‌ی سطوح دوتایی چپ‌شرکت‌پذیر (`||` `&&` مقایسه `+ -` `* / %`) همین کار انجام شده و حلقه‌ی `while` در پارسر
(تابع `parseLeftAssoc`) ساختار چپ‌شرکت‌پذیر `((a - b) - c)` را می‌سازد. برای `^` و `=` که **راست‌شرکت‌پذیرند**،
بازگشت راست (`power ::= unary [ '^' power ]`) بدون هیچ مشکلی برای LL(1) استفاده شده است.
گرامر نهایی (و فرم BNF آن در `grammar/bminor.bnf`) هیچ بازگشت چپی ندارد: در هر قاعده، اولین نماد سمت راست
یا پایانه است یا غیرپایانه‌ای پایین‌تر در سلسله‌مراتب تقدم.

## ۳. نگاشت غیرپایانه‌ها به توابع پارسر

| غیرپایانه | تابع | | غیرپایانه | تابع |
|---|---|---|---|---|
| `program` | `parseProgram` | | `assignment` | `parseAssignment` |
| `decl` / `decl_tail` | `parseDeclaration` | | `logical_or` | `parseOr` |
| `param` | `parseParam` | | `logical_and` | `parseAnd` |
| `type_spec` / `return_type` | `parseTypeSpec` / `parseReturnType` | | `comparison` | `parseComparison` |
| `initializer` | `parseInitializer` | | `additive` | `parseAdditive` |
| `statement` | `parseStatement` | | `multiplicative` | `parseMultiplicative` |
| `block` | `parseBlock` | | `power` | `parsePower` |
| `if/for/while/print/return` | `parseIf` … `parseReturn` | | `unary` | `parseUnary` |
| `expr_stmt` | در `parseStatementInner` | | `postfix` / `primary` | `parsePostfix` / `parsePrimary` |

## ۴. FIRST / FOLLOW و تعارض‌های LL(1)

مجموعه‌ها با `make ll1check && ./ll1check grammar/bminor.bnf --sets` محاسبه می‌شوند. چند مورد مهم:

| غیرپایانه | FIRST |
|---|---|
| `type_spec` | `'integer' 'boolean' 'char' 'string' 'array'` |
| `statement` | `'{' 'if' 'for' 'while' 'print' 'return' IDENT '-' '!' '(' INT_LIT CHAR_LIT STRING_LIT BOOL_LIT` |
| `expr` / `unary` / `power` | `'-' '!' '(' IDENT INT_LIT CHAR_LIT STRING_LIT BOOL_LIT` |
| `primary` | `'(' IDENT INT_LIT CHAR_LIT STRING_LIT BOOL_LIT` |

اجرای ابزار روی گرامر **دقیقاً دو تعارض** گزارش می‌کند؛ هر دو شناخته‌شده و در پارسر صریحاً حل شده‌اند:

```
conflict in 'statement' on {IDENT}
    alt 7: decl          (FIRST = IDENT)
    alt 8: expr_stmt     (FIRST شامل IDENT)
conflict in 'else_part' on {'else'}
    alt 1: 'else' statement
    alt 2: eps           (FOLLOW(else_part) شامل 'else')
Number of LL(1) conflicts: 2
```

### تعارض ۱ — اعلان محلی در برابر عبارت‌دستور (`IDENT`)

`x: integer = 3;` (اعلان) و `x = 3;` (عبارت) هر دو با `IDENT` شروع می‌شوند. **راه‌حل: پیش‌نگری دوتایی LL(2).**
اگر توکن بعد از `IDENT` علامت `:` باشد اعلان است. این تصمیم بدون ابهام است چون `:` در هیچ عبارتی ظاهر نمی‌شود
(B-Minor عملگر شرطی `?:` یا برچسب ندارد). پیاده‌سازی: در `parseStatementInner` شرط `peek(1).kind == COLON`.
در سطح بالای برنامه (`program`) همین قاعده برای تشخیص شروع اعلان استفاده می‌شود. بنابراین گرامر LL(2) است
(تنها در همین یک نقطه).

### تعارض ۲ — else معلق (Dangling Else)

در `if (a) if (b) x; else y;` توکن `else` هم می‌تواند به `if` درونی تعلق بگیرد و هم (از نظر FOLLOW) به `if` بیرونی.
**راه‌حل: تطبیق حریصانه** — `else` همیشه به نزدیک‌ترین `if` بدون `else` می‌چسبد. در پارسر بازگشتی نزولی با شرط
`if (match(KW_ELSE))` بلافاصله بعد از پایان دستور `then` پیاده شده و ابهام را به‌صورت استاندارد (مثل C) حل می‌کند.
(تست `Dangling else binds to the nearest if` در `tests/test_main.cpp`.)

سایر قاعده‌ها (شامل تمام غیرپایانه‌های کمکی `*_tail`, `*_rest`) در آزمون LL(1) تعارضی ندارند.

## ۵. درخت نحو انتزاعی (AST)

تعریف در `include/bminor/ast.h`. هر گره دارای:

* **موقعیت** (`SourceLoc`: فایل، خط، ستون، offset) اولین توکن همان ساختار؛
* **فیلد نوع** `std::shared_ptr<TypeInfo> type` که پس از تحلیل نحوی `nullptr` است و در فاز بعد پر می‌شود.

| گره‌های برگ | `Identifier`, `IntLiteral`, `CharLiteral`, `StringLiteral`, `BoolLiteral` (و `ErrorExpr`, `ErrorStmt`) |
|---|---|
| گره‌های داخلی عبارت | `BinaryExpr`, `UnaryExpr`, `PostfixExpr`, `AssignExpr`, `CallExpr`, `IndexExpr`, `InitList` |
| گره‌های داخلی دستور | `Block`, `IfStmt`, `ForStmt`, `WhileStmt`, `PrintStmt`, `ReturnStmt`, `ExprStmt` |
| اعلان‌ها و نوع‌ها | `Program`, `VarDecl`, `FuncDecl` (نمونه‌ی اولیه: `body == nullptr`), `Param`, `TypeNode` |

خروجی `bminor --ast file.bm` برای `return n * factorial(n - 1);` همان ساختار راهنمای پروژه را می‌دهد:

```
ReturnStmt
  value: BinaryExpr(op='*')
    left: Identifier(name='n', loc=3:12)
    right: CallExpr(callee='factorial', loc=3:16)
      args[0]: BinaryExpr(op='-')
        left: Identifier(name='n', loc=3:26)
        right: IntLiteral(value=1, loc=3:30)
```

## ۶. بازیابی خطا (Panic-Mode Recovery)

* هر خطا با پیام مناسب و موقعیت (`file:line:col`) ثبت می‌شود و تحلیل ادامه می‌یابد؛ برنامه هرگز متوقف نمی‌شود.
* **سطح دستور** (`synchronizeStmt`): توکن‌ها تا یک نقطه‌ی همگام‌سازی نادیده گرفته می‌شوند: بلافاصله بعد از `;`،
  یا قبل از `}` (برای بلاک بیرونی)، یا قبل از کلمات `if for while return print`، یا شروع یک اعلان (`IDENT :`).
  به‌جای دستور خراب یک گره `ErrorStmt` در AST می‌ماند.
* **سطح بالا** (`synchronizeTopLevel`): اعلان خراب تا `;` یا از روی کل بدنه‌ی `{ ... }` (با شمارش آکولاد) یا تا اعلان بعدی
  پرش می‌شود؛ پرانتزهای متوازن نیز یک‌جا رد می‌شوند.
* **بازیابی با درج توکن**: برای `;` `)` `]` گم‌شده خطا گزارش می‌شود و پارسر طوری ادامه می‌دهد که انگار توکن وجود داشت
  (مثال راهنما: `if (y > 0 {` ← «expected ')' ...» ولی بدنه‌ی `if` به‌درستی تحلیل می‌شود). موقعیت خطا انتهای توکن قبلی است.
* **بازیابی محلی پارامتر**: پارامتر خراب تا `,` یا `)` رد می‌شود ولی بدنه‌ی تابع تحلیل می‌شود.
* برای جلوگیری از پیام‌های زنجیره‌ای: برای یک توکن بیش از یک خطا ثبت نمی‌شود و بعد از خطای لغوی، پیام‌های
  «گم‌شدن توکن» ناشی از آن سرکوب می‌شوند.
* تضمین پیشرفت: در هر حلقه اگر دستور بدون مصرف توکن برگردد، یک توکن مصرف می‌شود؛ بنابراین حلقه‌ی بی‌نهایت وجود ندارد
  (با ۳۰۰۰ ورودی تصادفی آزموده شده است). عمق تو در تویی بیش از ۲۰۰ خطای «nested too deeply» می‌دهد تا پشته سرریز نشود.

نمونه‌های ورودی خطادار: `examples/errors_lexical.bm` و `examples/errors_syntax.bm`.
