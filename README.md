# B-Minor Front-End

تحلیلگر لغوی (DFA)، گرامر EBNF، تحلیلگر نحوی بازگشتی نزولی LL(1)، درخت نحو انتزاعی (AST)، بازیابی خطا (Panic Mode)
و رنگ‌آمیز نحوی مبتنی بر AST (خروجی ANSI و HTML) برای زبان **B-Minor**.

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
پیام‌های خطا روی `stderr` و به شکل `file:line:col: error: message [lexical|syntax]` همراه با خط منبع و علامت `^` چاپ می‌شوند.|

## فرض‌های مربوط به زبان B-Minor

زبان طبق مشخصات B-Minor کتاب *Introduction to Compilers and Language Design* (Thain) و مثال‌های فایل پروژه پیاده شده:
اعلان‌ها به شکل `name: type [= value];`، توابع `f: function ret (params) = { ... }`، آرایه‌ها
`array [n] type`، دستورهای `if/else for while print return`، و عملگرهای `^ * / % + - < <= > >= == != && || ! ++ -- =`.
اگر مشخصات درس تفاوتی دارد (مثلاً نوع `float`، کلمه‌ی `auto`، یا شکل `print`)، جای تغییر مشخص است:
جدول کلمات کلیدی در `src/lexer.cpp` (`keywordTable`)، قاعده‌های گرامر در `src/parser.cpp` و `docs/GRAMMAR.md`.
