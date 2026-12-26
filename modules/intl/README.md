# Intl

`Intl` (ECMA-402) for a program with a QuickJS context.

```c
#include "IntlModuleC.h"

qjs_intl_install_desktop_platform();   /* once, not on Apple's systems and Android */
qjs_intl_install(ctx);                 /* for each context, before the program's scripts */
```

Build it with `-DQJS_INTL=…` and link `qjs_intl`.

| `QJS_INTL` | Languages | Where they come from |
|---|---|---|
| `none` | no `Intl` at all | |
| `system` | those of the system | its ICU on Linux, Windows and macOS programs that install the desktop platform; Foundation on Apple's systems; `android.icu` on Android |
| `mini` | those of `QJS_INTL_LOCALES`, 28 by default | in the program |
| `compressed` | all | in the program, compressed; each is unpacked when it is first used |

`mini` and `compressed` build ICU4C from its source. `icu/get-icu.sh FOLDER` fetches the version they are made for, and
`QJS_INTL_ICU_DIR` names its `source` folder. The other options are described at the top of `CMakeLists.txt`.

## What is in it

`DateTimeFormat`, `NumberFormat`, `Collator`, `PluralRules`, `RelativeTimeFormat`, `ListFormat`, `DisplayNames`, `Segmenter`, `Locale`,
`DurationFormat`, `getCanonicalLocales` and `supportedValuesOf`, and the methods that need the same data: `toLocaleString` of numbers, big integers,
dates, arrays and typed arrays, `localeCompare`, `toLocaleUpperCase` and `toLocaleLowerCase`.

## How it works

ECMA-402 is an algorithm and data. The algorithm (language tags, options, negotiation, `resolvedOptions`, the classes) is written once, in
`js/intl.js`, and is the same everywhere. The data is reached through a narrow interface, `cpp/IntlPlatform.h`.

```
js/intl.js        the rules
js/plural-data.js the plural rules of CLDR: Apple's systems do not offer them to programs
cpp/              the module, the interface, and a stub that speaks US English
desktop/          ICU's C interface, through a table that is filled from the system's library or with the functions in the program
icu/              the build of ICU and the packing of its data
ios/              Foundation, and a small Swift file for what only Swift's Foundation says
android/          android.icu, through JNI
```

- **Lazy.** Installing defines one accessor on `globalThis`. The implementation is loaded when `Intl` is first read.
- **Bytecode.** `js/intl.js` is compiled when the program is built, by a compiler of the same engine. A build that crosses to another system names one in
  `QJS_INTL_QJSC`; without one the source is in the program and is compiled at first use.
- **Android** needs `android/IntlPlatform.kt` in the app, which attaches the native half. All it uses is in API 24; `scripts/android-api-levels.py`
  checks that.
- **Apple.** The functions of `ios/IntlLikelySubtags.swift` are weak: a build without Swift links, and has no opinion on likely subtags.

## Tests

```sh
cmake -B build -DQJS_INTL=system -DQJS_BUILD_MODULE_TESTS=ON && cmake --build build
ctest --test-dir build -R intl
```

`test/invariants.js` asserts what holds for every language source, `test/zones.js` that an unknown time zone is refused. The conformance tests:

```sh
git submodule update --init --checkout --depth 1 test262
build/run-test262 -c test262.conf -c test262-intl.conf -d test262/test/intl402
```

`-DQJS_INTL_BUILD_TOOLS=ON` builds `intl-cli`, which runs a script and says with `--print-backend` where the languages come from, and `intl-bench`.
`bench/README.md` describes the comparison with node.

Comments that name a file `docs/intl-….md` point at measurements that were never part of this repository.

## Deviations

The answers follow the CLDR version of the language source. `formatToParts` returns one `literal` part where a source does not say where the parts
are. Rounding for `notation: "standard"` is computed in JavaScript, so that a tie is the same everywhere. Foundation lacks some forms of
`RelativeTimeFormat` and some units; `android.icu` lacks compound units.

## Origin

The idea, not to ship languages that the system has, and the behaviour aimed for on phones come from the
[Hermes engine](https://github.com/facebook/hermes).
