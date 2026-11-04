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
پیام‌های خطا روی `stderr` و به شکل `file:line:col: error: message [lexical|syntax]` همراه با خط منبع و علامت `^` چاپ می‌شوند.

-
## ساختار پروژه و مستندات

- `src/`، `include/bminor/` — لکسر، پارسر، AST، رنگ‌آمیز، رابط خط فرمان
- `tests/` — تست‌های واحد (`make test`)، `examples/` — برنامه‌های B-Minor سالم و خطادار
- [`docs/LEXER.md`](docs/LEXER.md) — عبارات منظم، DFA، طولانی‌ترین تطبیق، اولویت کلمات کلیدی، خطاهای لغوی
- [`docs/GRAMMAR.md`](docs/GRAMMAR.md) — گرامر EBNF، حذف بازگشت چپ، FIRST/FOLLOW، تعارض‌ها، AST، بازیابی خطا
- `grammar/bminor.bnf` — گرامر BNF (ورودی ابزار `ll1check`)
- `docs/samples/` — نمونه خروجی HTML رنگی

-
## تصمیم‌های اصلی طراحی

- **لکسر:** DFA دست‌نویس با طولانی‌ترین تطبیق؛ کلمات کلیدی بعد از پذیرش شناسه از جدول بررسی می‌شوند.
- **پارسر:** بازگشتی نزولی LL(1) (با یک نقطه LL(2) برای اعلان محلی در برابر عبارت)؛ else معلق به نزدیک‌ترین `if` می‌چسبد.
- **بازیابی خطا:** Panic Mode با نقاط همگام `;`، `}` و کلمات کلیدی دستور، و درج `;` `)` `]` گم‌شده.
- **رنگ‌آمیزی:** مبتنی بر AST تا نام تابع از متغیر جدا شود.
- 
## فرض‌های مربوط به زبان B-Minor

زبان طبق مشخصات B-Minor کتاب *Introduction to Compilers and Language Design* (Thain) و مثال‌های فایل پروژه پیاده شده:
اعلان‌ها به شکل `name: type [= value];`، توابع `f: function ret (params) = { ... }`، آرایه‌ها
`array [n] type`، دستورهای `if/else for while print return`، و عملگرهای `^ * / % + - < <= > >= == != && || ! ++ -- =`
