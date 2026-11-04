# B-Minor Front-End — فاز اول پروژه‌ی کامپایلر

تحلیلگر لغوی (DFA)، گرامر EBNF، تحلیلگر نحوی بازگشتی نزولی LL(1)، درخت نحو انتزاعی (AST)، بازیابی خطا (Panic Mode)
و رنگ‌آمیز نحوی مبتنی بر AST (خروجی ANSI و HTML) برای زبان **B-Minor**. فقط C++17 و کتابخانه‌ی استاندارد.

## ساخت و اجرا

```bash
make            # ساخت ./bminor
make test       # ساخت و اجرای تست‌های واحد (./run_tests)
make ll1check   # ابزار محاسبه‌ی FIRST/FOLLOW و تعارض‌های LL(1)
```

ویندوز (MinGW): `mingw32-make`؛ یا با CMake: `cmake -S . -B build && cmake --build build`.

```bash
./bminor examples/all_features.bm                  # کد رنگی در ترمینال (ANSI)
./bminor --html out.html examples/all_features.bm  # صفحه‌ی HTML مستقل
./bminor --tokens examples/factorial.bm            # جدول توکن‌ها (نوع، لکسم، فایل:خط:ستون)
./bminor --token-stream examples/factorial.bm      # IDENT(factorial) COLON KW(function) ...
./bminor --ast examples/factorial.bm               # درخت AST
./ll1check grammar/bminor.bnf --sets               # مجموعه‌های FIRST/FOLLOW + تعارض‌ها
```

کد خروج: `0` بدون خطا، `1` وجود خطای لغوی/نحوی (خروجی رنگی باز هم تولید می‌شود)، `2` خطای استفاده/فایل.
پیام‌های خطا روی `stderr` و به شکل `file:line:col: error: message [lexical|syntax]` همراه با خط منبع و علامت `^` چاپ می‌شوند.

## ساختار پروژه

```
include/bminor/   source.h token.h diagnostics.h lexer.h ast.h parser.h highlighter.h
src/              پیاده‌سازی‌ها + main.cpp (رابط خط فرمان)
grammar/          bminor.bnf  (BNF خالص برای ابزار LL(1))
tools/            ll1check.cpp
tests/            test_main.cpp  (حدود ۱۵۰ بررسی: لکسر، پارسر، بازیابی خطا، هایلایتر، fuzz)
examples/         برنامه‌های B-Minor سالم و خطادار
docs/             LEXER.md  GRAMMAR.md  GIT_PLAN.md  first_follow_output.txt  samples/*.html
```

خط لوله: `Lexer → vector<Token> → Parser → AST (+ Diagnostics) → classifyTokens → renderAnsi / renderHtml`.
هر مؤلفه به بقیه فقط از طریق ساختارهای داده (`Token`, `Program`, `DiagnosticEngine`) وابسته است.

## تصمیم‌های طراحی (برای جلسه‌ی تحویل)

| موضوع | تصمیم | چرا |
|---|---|---|
| لکسر | DFA دست‌نویس (`Lexer::step`) + طولانی‌ترین تطبیق با بازگشت به آخرین حالت پذیرنده | بدون وابستگی؛ مطابق نظریه (DFA)؛ جزئیات در `docs/LEXER.md` |
| کلمات کلیدی | جستجو در جدول بعد از پذیرش `IDENT` | `returnx` شناسه می‌ماند و `return` کلیدی می‌شود |
| پارسر | بازگشتی نزولی LL(1)، یک تابع برای هر غیرپایانه‌ی اصلی | ساده، خوانا، مناسب بازیابی خطا |
| بازگشت چپ | `A ::= A α \| β` ← `A ::= β { α }` | جلوگیری از بازگشت بی‌نهایت (`docs/GRAMMAR.md` §2) |
| تعارض‌ها | IDENT در دستور (LL(2) با `:`) و else معلق (حریصانه) | هر دو را ابزار `ll1check` نشان می‌دهد |
| بازیابی خطا | Panic mode با نقاط همگام `;` `}` `if/for/while/return/print`، درج `;` `)` `]` گم‌شده | ادامه‌ی تحلیل و کمترین پیام زنجیره‌ای |
| AST | گره‌های وراثتی با `loc` و `type` (null)؛ پیمایش عمومی با `children()` | فاز ۲ مستقیم روی همین درخت کار می‌کند |
| رنگ‌آمیزی | پیمایش AST با ردیاب ساده‌ی scope برای جدا کردن نام تابع از متغیر | شرط پروژه: فقط regex کافی نیست |
| ستون | بر حسب کاراکتر یونیکد | توضیحات فارسی ستون‌ها را خراب نکنند |

## فرض‌های مربوط به زبان B-Minor

زبان طبق مشخصات B-Minor کتاب *Introduction to Compilers and Language Design* (Thain) و مثال‌های فایل پروژه پیاده شده:
اعلان‌ها به شکل `name: type [= value];`، توابع `f: function ret (params) = { ... }`، آرایه‌ها
`array [n] type`، دستورهای `if/else for while print return`، و عملگرهای `^ * / % + - < <= > >= == != && || ! ++ -- =`.
اگر مشخصات درس تفاوتی دارد (مثلاً نوع `float`، کلمه‌ی `auto`، یا شکل `print`)، جای تغییر مشخص است:
جدول کلمات کلیدی در `src/lexer.cpp` (`keywordTable`)، قاعده‌های گرامر در `src/parser.cpp` و `docs/GRAMMAR.md`.
