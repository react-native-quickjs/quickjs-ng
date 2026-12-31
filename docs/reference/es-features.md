# ECMAScript & Web Standards

TurboJS follows the current [ECMAScript specification](https://tc39.es/ecma262/) and is tested with **test262**, the official test suite. All VMs run the same language: the stack VM, the register VM and compiled code.

## Core ECMAScript (ECMA-262)

The whole language and its built-in objects are part of the engine: classes with private members, ES modules, `async`/`await`, generators, `Proxy`, typed arrays, `BigInt`, `WeakRef` and `FinalizationRegistry`, `SharedArrayBuffer` and `Atomics`.

Newer features that are included:

| Area | Features |
|---|---|
| Iterators | Iterator helpers, `Iterator.concat`, `Iterator.zip`, `Iterator.zipKeyed` |
| Arrays | `toSorted`, `toReversed`, `toSpliced`, `with`, `Array.fromAsync` |
| Collections | `Set` methods such as `union`, `Object.groupBy`, `Map.groupBy` |
| Promises | `Promise.withResolvers`, `Promise.try`, `Atomics.waitAsync` |
| RegExp | Named groups, lookbehind, Unicode properties, the `v` flag, `RegExp.escape` |
| Resources | `using` and `await using`, `DisposableStack`, `AsyncDisposableStack` |
| Other | `Error.isError`, `Math.sumPrecise`, `Uint8Array.fromBase64` and `fromHex` |

### Not supported

- Decorators
- `Temporal`
- `ShadowRealm`
- `import defer` and `import source`
- Tail calls as the specification describes them

### What a context contains

[`JS_NewContext()`](../api/context#JS_NewContext) adds all of these objects. To leave some out, start with [`JS_NewContextRaw()`](../api/context#JS_NewContextRaw) and add what you need, for example with [`JS_AddIntrinsicBaseObjects()`](../api/context#JS_AddIntrinsicBaseObjects) and [`JS_AddIntrinsicRegExp()`](../api/context#JS_AddIntrinsicRegExp). See [Contexts](../api/context).

`console`, timers, files and `fetch` are not part of ECMAScript. The [standard library](./stdlib) has the first three; there is no `fetch`.

### Run the tests


```bash
git submodule update --init --checkout --depth 1 test262
make test262
```

## Internationalization (ECMA-402 / `Intl`)

Internationalization data can be large, so TurboJS keeps ECMA-402 out of the core binary by default and provides it as an opt-in module (`modules/intl`) with three size/portability tiers:

- **`-DQJS_INTL=system`** — delegates locale data to system ICU (Linux/Windows/desktop macOS), Apple Foundation (iOS/macOS), or `android.icu` (Android) for minimal binary overhead.
- **`-DQJS_INTL=mini`** — embeds a curated ICU4C locale subset directly in your app.
- **`-DQJS_INTL=compressed`** — embeds full compressed ICU4C locale data, unpacked lazily per locale.

It implements `DateTimeFormat`, `NumberFormat`, `Collator`, `PluralRules`, `RelativeTimeFormat`, `ListFormat`, `DisplayNames`, `Segmenter`, `Locale`, `DurationFormat`, `getCanonicalLocales`, `supportedValuesOf`, and locale-aware `toLocaleString` / `localeCompare` / `toLocaleUpperCase` / `toLocaleLowerCase`, and is tested against `test262/test/intl402`. See [Intl (ECMA-402)](../modules/intl).

## WebAssembly

When built with `-DQJS_JIT=ON -DQJS_WASM=ON`, TurboJS exposes the standard `WebAssembly` JavaScript API along with:

- Core WebAssembly binary specification (validated parser + native x86-64/arm64 compiler + interpreter fallback)
- 128-bit SIMD (`-DQJS_WASM_SIMD=ON`, enabled by default)
- Optional WasmGC (`-DQJS_WASM_GC=ON`, structs, arrays, and casts)

See [WebAssembly](../performance/wasm) for details.

## WHATWG Encoding & Node-API

- **`TextEncoder` and `TextDecoder`** (WHATWG Encoding Standard) are available via `-DQJS_BUILD_TEXT_ENCODING=ON` ([Text Encoding](../modules/text-encoding)).
- **Node-API** C headers and static-linking runtime support are available via `-DQJS_BUILD_NAPI=ON` ([Node-API](../modules/napi)).
