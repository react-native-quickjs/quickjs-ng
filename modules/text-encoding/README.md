# Text Encoding (`modules/text-encoding`)

WHATWG [Encoding Standard](https://encoding.spec.whatwg.org/) `TextEncoder` and `TextDecoder`, implemented over `quickjs.h` alone.

## Quick start

```c
#include "quickjs-text-encoding.h"

if (qjs_text_encoding_install(ctx) < 0) {
    /* exception pending on ctx */
}
```

Build with `-DQJS_BUILD_TEXT_ENCODING=ON` and link against `qjs_text_encoding`.

## Features and behavior

- **`TextEncoder`** encodes strings to UTF-8 (`encode` and `encodeInto`). Unpaired UTF-16 surrogates are replaced with `U+FFFD` without throwing. `encodeInto` stops cleanly before any character whose UTF-8 bytes do not fit in the remaining destination space.
- **`TextDecoder`** natively supports **UTF-8**, **UTF-16LE**, **UTF-16BE**, and **windows-1252** (covering the `latin1` and `ascii` labels), including `fatal`, `ignoreBOM`, and streaming (`stream: true`).
- **Legacy encodings:** Unknown labels throw a `RangeError` unless you register a process-wide fallback table with `qjs_text_encoding_set_decoders()` before the first `TextDecoder` is created. When `modules/intl` is built with `QJS_INTL=compressed` (or `QJS_INTL_ENCODINGS=ON`), pass `qjs_intl_text_decoders()` to unlock all WHATWG legacy encodings via ICU.

See [docs/modules/text-encoding.md](../../docs/modules/text-encoding.md) for the full `QJSTextDecoders` interface and test commands.
