# Text Encoding (`TextEncoder` / `TextDecoder`)

`modules/text-encoding` implements the [WHATWG Encoding Standard](https://encoding.spec.whatwg.org/) (`TextEncoder` and `TextDecoder`) over `quickjs.h` alone.

## Enabling and installing

Build with `-DQJS_BUILD_TEXT_ENCODING=ON` (target `qjs_text_encoding`, requires C++17) and install into each [`JSContext`](../api/context#JSContext):

```c
#include "quickjs.h"
#include "quickjs-text-encoding.h"

JSRuntime *rt = JS_NewRuntime();
JSContext *ctx = JS_NewContext(rt);

if (qjs_text_encoding_install(ctx) < 0) {
    /* handle pending exception */
}
```

`qjs_text_encoding_install()` returns `0`, or `-1` with an [exception](../embedding/c-api#evaluating-code-and-handling-exceptions) in the context. After that, scripts can use both classes:

```js
const bytes = new TextEncoder().encode("grüße");
const text = new TextDecoder("utf-8").decode(bytes);
```

When built via the top-level CMake flag, `TextEncoder` and `TextDecoder` are also installed automatically in the `qjs` CLI and `run-test262`.

## Built-in encodings and behavior

### `TextEncoder`

- Encodes JavaScript strings to UTF-8 `Uint8Array`s (`encode()`) or writes directly into a caller-supplied `Uint8Array` (`encodeInto()`).
- Unpaired UTF-16 surrogates are replaced with `U+FFFD` rather than throwing.
- `encodeInto(source, destination)` stops cleanly before any code point whose UTF-8 sequence does not fit in the remaining bytes of `destination`, returning `{ read, written }`.

### `TextDecoder`

Built-in support (no ICU dependency required):

- **UTF-8** (`utf-8`, `utf8`, `unicode-1-1-utf-8`, etc.)
- **UTF-16LE** and **UTF-16BE**
- **windows-1252** (which WHATWG also maps for the labels `latin1`, `ascii`, `us-ascii`, and `iso-8859-1`)

All built-in decoders support the standard options:

- `fatal: true` — throw a `TypeError` on invalid byte sequences instead of emitting `U+FFFD`.
- `ignoreBOM: true` — preserve a leading byte-order mark instead of stripping it.
- `stream: true` — buffer incomplete trailing multi-byte sequences across consecutive `decode(chunk, { stream: true })` calls.

Any unrecognized label throws a `RangeError` unless a custom decoder table is registered.

## Adding legacy encodings (`qjs_text_encoding_set_decoders`)

To keep binary size small, legacy encodings (Shift_JIS, EUC-JP, GBK, Big5, KOI8-R, ISO-8859-2..16, etc.) are not compiled into `qjs_text_encoding`. Instead, you can register a process-wide fallback decoder table before the first `TextDecoder` is constructed.

### Pairing with `modules/intl` (`compressed` / `QJS_INTL_ENCODINGS=ON`)

If you already build `modules/intl` with `-DQJS_INTL=compressed` (or `-DQJS_INTL_ENCODINGS=ON`), wire its ICU legacy decoders into `TextDecoder` in two lines:

```c
#include "IntlModuleC.h"
#include "quickjs-text-encoding.h"

qjs_intl_install_desktop_platform();
qjs_text_encoding_set_decoders(qjs_intl_text_decoders());
```

### Supplying your own custom decoders

You can also plug in any custom encoding library (such as `iconv` or `encoding_rs`) by implementing `QJSTextDecoders`:

```c
typedef struct QJSTextDecoders {
    /* `label` is trimmed and lowercased. Return NULL if unsupported.
     * Set *name to the canonical TextDecoder.encoding name (max 23 chars). */
    void *(*open)(const char *label, const char **name);

    /* Decode `in[0..len)` and push UTF-16 code units to `emit(to, units, n)`.
     * If `last` is true, flush any buffered state and reset.
     * Return false only when `fatal` is true and invalid input is seen (and reset). */
    bool (*decode)(void *decoder, const uint8_t *in, size_t len, bool fatal,
                   bool last,
                   void (*emit)(void *to, const uint16_t *units, size_t n),
                   void *to);

    void (*close)(void *decoder);
} QJSTextDecoders;

void qjs_text_encoding_set_decoders(const QJSTextDecoders *decoders);
```

Registered callbacks serve all runtimes in the process and may be called from any thread, so `open`, `decode`, and `close` must be thread-safe (each `TextDecoder` instance gets its own opaque `decoder` handle from `open`).

## Running tests

```bash
cmake -B build -DQJS_BUILD_TEXT_ENCODING=ON -DQJS_BUILD_MODULE_TESTS=ON
cmake --build build
ctest --test-dir build -R "text-encoding|two-runtimes"
```
