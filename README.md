# B-Minor Front-End

تحلیلگر لغوی (DFA)، گرامر EBNF، تحلیلگر نحوی بازگشتی نزولی LL(1)، درخت نحو انتزاعی (AST)، بازیابی خطا (Panic Mode)
و رنگ‌آمیز نحوی مبتنی بر AST (خروجی ANSI و HTML) برای زبان **B-Minor** — **فاز ۱**.

**فاز ۲:** تحلیل معنایی — جدول نمادهای سلسله‌مراتبی با راهبرد دومرحله‌ای، حل نام‌ها و تشخیص Shadowing، سیستم نوع
سخت‌گیرانه‌ی B-Minor، تحلیل جریان (استفاده پیش از مقداردهی، return جاافتاده)، موتور IntelliSense (تکمیل خودکار وابسته به
زمینه و hover) و پیام‌های تشخیصی ساخت‌یافته (متنی و JSON). جزئیات: [`docs/SEMANTIC.md`](docs/SEMANTIC.md).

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

### فاز ۲: تحلیل معنایی و IntelliSense

تحلیل معنایی همیشه بعد از پارس اجرا می‌شود؛ گزینه‌های زیر فقط تعیین می‌کنند چه چیزی چاپ شود.

```bash
./bminor --check examples/errors_semantic.bm            # فقط پیام‌های تشخیصی (لغوی، نحوی، معنایی)
./bminor --symbols examples/semantic_valid.bm           # جدول نمادها به شکل درخت حوزه‌ها
./bminor --ast examples/factorial.bm                    # AST با نوع محاسبه‌شده‌ی هر عبارت
./bminor --complete 15:8 examples/completion_demo.bm    # پیشنهادهای تکمیل خودکار برای مکان‌نما در خط ۱۵ ستون ۸
./bminor --hover 17:13 examples/completion_demo.bm      # اطلاعات نماد زیر مکان‌نما
./bminor --format json --check --symbols examples/errors_semantic.bm   # خروجی ماشین‌خوان (یک شیء JSON روی stdout)
./bminor --html out.html examples/errors_semantic.bm    # HTML با tooltip اطلاعات نماد و خط‌کشی خطا/هشدار
./bminor --allow-forward-calls file.bm                  # پذیرش فراخوانی تابعی که پایین‌تر و بدون پروتوتایپ اعلان شده
```

کد خروج: `0` بدون خطا (هشدار و info اثری ندارند)، `1` وجود خطای لغوی/نحوی/معنایی (خروجی رنگی باز هم تولید می‌شود)،
`2` خطای استفاده/فایل. `--hover` و `--complete` پرس‌وجوی ویرایشگرند و `0` برمی‌گردانند (مگر همراه `--check`).
پیام‌ها بر اساس محل مرتب‌شده روی `stderr` و به شکل `file:line:col: error|warning|info: message [lexical|syntax|semantic]`
همراه با خط منبع، علامت `^~~~` به طول ناحیه‌ی خطا، و یادداشت‌های مرتبط (مثلاً محل اعلان قبلی) چاپ می‌شوند.
در قالب JSON هر پیام شامل `severity`، `phase`، `code`، `message`، `file`، `line`، `column`، `length` و `notes` است.


## ساختار پروژه و مستندات

- `src/`، `include/bminor/` — لکسر، پارسر، AST، رنگ‌آمیز، رابط خط فرمان
- فاز ۲: `types` (سیستم نوع)، `symbol_table` (جدول نمادها و حوزه‌ها)، `semantic` (تحلیلگر دومرحله‌ای)،
  `intellisense` (تکمیل خودکار و hover)، `diagnostics` (پیام‌های ساخت‌یافته و JSON)
- `tests/` — تست‌های واحد فاز ۱ و ۲ (`make test`)، `examples/` — برنامه‌های B-Minor سالم و خطادار
  (`errors_semantic.bm`، `semantic_valid.bm`، `completion_demo.bm` برای فاز ۲)
- [`docs/SEMANTIC.md`](docs/SEMANTIC.md) — جدول نمادها، حوزه‌ها، ارجاع پیشرو، قواعد نوع، تحلیل جریان، IntelliSense، کدهای خطا،
  فرض‌ها و محدودیت‌ها
- [`docs/LEXER.md`](docs/LEXER.md) — عبارات منظم، DFA، طولانی‌ترین تطبیق، اولویت کلمات کلیدی، خطاهای لغوی
- [`docs/GRAMMAR.md`](docs/GRAMMAR.md) — گرامر EBNF، حذف بازگشت چپ، FIRST/FOLLOW، تعارض‌ها، AST، بازیابی خطا
- `grammar/bminor.bnf` — گرامر BNF (ورودی ابزار `ll1check`)
- `docs/samples/` — نمونه خروجی HTML رنگی

## تصمیم‌های اصلی طراحی

- **لکسر:** DFA دست‌نویس با طولانی‌ترین تطبیق؛ کلمات کلیدی بعد از پذیرش شناسه از جدول بررسی می‌شوند.
- **پارسر:** بازگشتی نزولی LL(1) (با یک نقطه LL(2) برای اعلان محلی در برابر عبارت)؛ else معلق به نزدیک‌ترین `if` می‌چسبد.
- **بازیابی خطا:** Panic Mode با نقاط همگام `;`، `}` و کلمات کلیدی دستور، و درج `;` `)` `]` گم‌شده.
- **رنگ‌آمیزی:** مبتنی بر AST تا نام تابع از متغیر جدا شود.
- **تحلیل معنایی (فاز ۲):** دو مرحله (پیمایش اعلان‌های سراسری، سپس حل نام و بررسی نوع به ترتیب متن)؛ درخت حوزه‌ها با
  محدوده‌ی متنی هر حوزه؛ نوع `error` برای جلوگیری از خطای زنجیره‌ای؛ اعلان پیش از استفاده (پروتوتایپ برای ارجاع پیشرو).
- **IntelliSense:** زمینه از روی توکن‌های قبل از مکان‌نما (کار روی کد ناقص)، نمادها از جدول نمادها و داخلی‌ترین حوزه‌ی
  مکان‌نما؛ رتبه‌بندی با پیشوند، تطابق تقریبی، نوع مورد انتظار و عمق حوزه.

## فرض‌های مربوط به زبان B-Minor

زبان طبق مشخصات B-Minor کتاب *Introduction to Compilers and Language Design* (Thain) و مثال‌های فایل پروژه پیاده شده:
اعلان‌ها به شکل `name: type [= value];`، توابع `f: function ret (params) = { ... }`، آرایه‌ها
`array [n] type`، دستورهای `if/else for while print return`، و عملگرهای `^ * / % + - < <= > >= == != && || ! ++ -- =`.
