# Intl (ECMA-402)

`modules/intl` implements the ECMAScript Internationalization API (`Intl`) for TurboJS. It is designed around two practical constraints of embedded and mobile apps: **zero startup overhead if `Intl` isn't touched**, and **no need to bundle tens of megabytes of ICU data when the host OS already has it**.

## Supported APIs

- `Intl.DateTimeFormat`
- `Intl.NumberFormat`
- `Intl.Collator`
- `Intl.PluralRules`
- `Intl.RelativeTimeFormat`
- `Intl.ListFormat`
- `Intl.DisplayNames`
- `Intl.Segmenter`
- `Intl.Locale`
- `Intl.DurationFormat`
- `Intl.getCanonicalLocales` and `Intl.supportedValuesOf`
- Locale-aware prototype methods: `Number.prototype.toLocaleString`, `BigInt.prototype.toLocaleString`, `Date.prototype.toLocaleString` / `toLocaleDateString` / `toLocaleTimeString`, `Array.prototype.toLocaleString`, `TypedArray.prototype.toLocaleString`, `String.prototype.localeCompare`, `String.prototype.toLocaleUpperCase`, and `String.prototype.toLocaleLowerCase`.

## How it is structured

ECMA-402 splits cleanly into **specification rules** (BCP-47 tag parsing, option validation, locale negotiation, `resolvedOptions`, and constructor semantics) and **locale data** (calendars, currency symbols, collation tables, time zones, word boundaries).

- **One shared rules layer:** All ECMA-402 algorithms live in `js/intl.js` (along with CLDR plural rules in `js/plural-data.js`, since Apple Foundation does not expose CLDR plural rules directly). At build time, `js/intl.js` is compiled to bytecode by `qjsc` so loading is fast; in cross-builds without `QJS_INTL_QJSC`, it falls back to compiling from embedded source on first use.
- **Lazy installation:** `qjs_intl_install(ctx)` defines a single lazy getter on `globalThis.Intl`. Nothing in `js/intl.js` or ICU is loaded until user JavaScript actually accesses `Intl` or a locale-aware method.
- **Narrow C++ platform bridge:** `cpp/IntlPlatform.h` abstracts locale data behind a small C++ interface implemented by the backend chosen at CMake configure time.

## Choosing a backend (`QJS_INTL`)

| `QJS_INTL` | Locale coverage | How data is supplied | Best for |
|---|---|---|---|
| `system` | Host OS locales | Dynamic `dlopen` of system ICU on Linux/Windows/desktop macOS; Apple `Foundation` on iOS/macOS; `android.icu` via JNI on Android | Mobile apps and desktop tools that want minimal binary size |
| `mini` | Curated list (`QJS_INTL_LOCALES`, 28 common locales by default) | Compiled ICU4C embedded in the binary | Deterministic cross-platform formatting without shipping all of ICU |
| `compressed` | All ICU locales | Compiled ICU4C with zstd-compressed data unpacked lazily per locale on first use; also supplies legacy decoders for `modules/text-encoding` | Self-contained apps/CLI binaries needing full locale coverage everywhere |
| `stub` | `en-US` only | Built-in minimal stub with zero external dependencies | Unit tests or builds where no OS ICU is available |

## Building

Building the module needs a **C++20** compiler and **Node.js**, which prepares the JavaScript part. Node.js is not needed at run time.

### System backend (no extra downloads)

```bash
cmake -B build -DQJS_INTL=system
cmake --build build
```

### Bundled ICU (`mini` or `compressed`)

The `mini` and `compressed` modes compile ICU4C from source (not checked into this repository). Fetch the matching ICU4C version with the included helper script first:

```bash
./modules/intl/icu/get-icu.sh third_party/icu
cmake -B build \
  -DQJS_INTL=compressed \
  -DQJS_INTL_ICU_DIR="$PWD/third_party/icu/source"
cmake --build build
```

### CMake options reference

| Option | Default | Description |
|---|---|---|
| `QJS_INTL` | `none` | Backend: `none`, `system`, `mini`, `compressed`, or `stub`. |
| `QJS_INTL_ICU_DIR` | `""` | Path to ICU4C's `source/` directory (required for `mini` and `compressed`). |
| `QJS_INTL_ICU_DATA` | *(auto-detected)* | Path to `icudt*l.dat` or `.dat.bz2` (auto-discovered in `data/in` when omitted). |
| `QJS_INTL_LOCALES` | [28 locales](#default-locales-of-mini) (`mini`) / all (`compressed`) | Comma-separated locale codes to include; empty means all locales. |
| `QJS_INTL_DICTIONARIES` | `OFF` (`mini`) / `ON` (`compressed`) | Include word-break dictionaries for Chinese, Japanese, Thai, Lao, Khmer, and Burmese (`Intl.Segmenter`). |
| `QJS_INTL_ENCODINGS` | `OFF` (`mini`) / `ON` (`compressed`) | Include legacy character-encoding tables for `TextDecoder` (`qjs_intl_text_decoders()`). |
| `QJS_INTL_LEVEL` | `19` | Zstd compression level (`0` to `22`; `0` stores data uncompressed). |
| `QJS_INTL_ZSTD` | `""` | Existing CMake zstd library target to reuse if your project already builds zstd. |
| `QJS_INTL_QJSC` | `""` | Host `qjsc` binary for precompiling `js/intl.js` to bytecode during cross-compilation. |
| `QJS_INTL_BUILD_TOOLS` | `OFF` | Build the `intl-cli` (`--print-backend`) and `intl-bench` helper tools. |

### Default locales of `mini`

`ar`, `bn`, `cs`, `de`, `el`, `en`, `es`, `fa`, `fr`, `he`, `hi`, `hu`, `id`, `it`, `ja`, `ko`, `nl`, `pl`, `pt`, `ro`, `ru`, `sv`, `th`, `tr`, `uk`, `ur`, `vi`, `zh`

## C API (`IntlModuleC.h`)

Link against `qjs_intl` and include `IntlModuleC.h`:

```c
#include "quickjs.h"
#include "IntlModuleC.h"

int main(void) {
    /* Call once at startup on Linux, Windows, and desktop macOS when using
     * system/mini/compressed ICU. Not needed on iOS or Android. */
    qjs_intl_install_desktop_platform();

    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);

    /* Installs the lazy globalThis.Intl getter before running user scripts */
    qjs_intl_install(ctx);

    /* ... evaluate JS ... */

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return 0;
}
```

If the operating system has no locale data that the module can use, for example on a Linux system without ICU, `Intl` still works and formats everything as US English.

### Additional C helpers

- **`bool qjs_intl_set_data(const void *data, size_t size)`** (`mini` / `compressed`) — load an external packed locale archive produced by `modules/intl/icu/pack.mjs` (for example, shipping an app with `mini` and downloading full locale data later). Must be 16-byte aligned, live for the lifetime of the process, and be registered before first use of `Intl`. Returns `false` if the data is damaged or comes too late.
- **`size_t qjs_intl_unpacked_size(void)`** (`mini` / `compressed`) — reports how many bytes of compressed locale data have been unpacked so far.
- **`const QJSTextDecoders *qjs_intl_text_decoders(void)`** (`compressed` / `QJS_INTL_ENCODINGS=ON`) — returns an ICU-backed decoder table you can pass straight to `qjs_text_encoding_set_decoders()` so `TextDecoder` supports all WHATWG legacy encodings (Shift_JIS, GBK, Big5, ISO-8859-*, etc.).
- **`void qjs_intl_dump_counters(void)`** — prints instrumentation counters when built with `-DQJS_INTL_COUNTERS=1` (useful to verify `intl.sourceLoads == 0` when confirming bytecode precompilation worked).

## Platform-specific setup

- **Android (`QJS_INTL=system`):** Compile `modules/intl/android/IntlPlatform.kt` into your Android app and attach it during initialization so the native bridge can call `android.icu` via JNI. Everything used targets Android API 24+ (verified by `modules/intl/scripts/android-api-levels.py`).
- **iOS & macOS (`QJS_INTL=system`):** The Objective-C++ backend (`ios/IntlPlatform.mm`) links against `Foundation` and registers itself automatically on load—do not call `qjs_intl_install_desktop_platform()`. The small helper `ios/IntlLikelySubtags.swift` is linked weakly so pure C/ObjC++ builds without Swift still link cleanly (without likely-subtag expansion).

## Testing and known backend differences

Run the module's invariant and timezone tests, or the full TC39 `intl402` conformance suite:

```bash
# Module unit tests
cmake -B build -DQJS_INTL=system -DQJS_BUILD_MODULE_TESTS=ON
cmake --build build
ctest --test-dir build -R intl

# Full ECMA-402 test262 suite
git submodule update --init --checkout --depth 1 test262
./build/run-test262 -c test262.conf -c test262-intl.conf -d test262/test/intl402
```

Keep a few backend-specific differences in mind when using `QJS_INTL=system`:

- Formatting results follow the host OS's CLDR version.
- Where a platform API does not report individual part boundaries, `formatToParts()` falls back to a single `literal` part.
- Rounding for `notation: "standard"` is computed in JavaScript so tie-breaking is consistent across every OS.
- Apple Foundation lacks some forms of `RelativeTimeFormat` and certain measurement units; `android.icu` lacks compound units. Use `mini` or `compressed` if you require identical ICU behavior across every platform.
