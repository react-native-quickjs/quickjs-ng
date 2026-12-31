# WebAssembly

TurboJS includes a built-in WebAssembly engine with a validating binary parser, an optimizing native compiler for x86-64 and arm64, 128-bit SIMD, optional WasmGC, hardware guard-page bounds checking, ahead-of-time compilation, and an interpreter fallback.

## Enabling WebAssembly

WebAssembly is an opt-in CMake feature that builds on the `QJS_JIT` backend (with or without `QJS_JIT_AHEAD`):

```bash
cmake -B build -DCMAKE_C_COMPILER=clang -DQJS_JIT=ON -DQJS_WASM=ON
cmake --build build
```

Once enabled, the standard `WebAssembly` global (`WebAssembly.Module`, `WebAssembly.Instance`, `WebAssembly.Memory`, `WebAssembly.Table`, `WebAssembly.Global`, `WebAssembly.compile`, `WebAssembly.instantiate`, etc.) is exposed automatically in every context.

### Try it

```js
import * as std from "qjs:std";

const bytes = std.loadFile("add.wasm", { binary: true });
const { instance } = await WebAssembly.instantiate(bytes, {
  env: { log: (x) => console.log(x) },
});
console.log(instance.exports.add(40, 2));
```

The engine has no `fetch()`, so read the bytes yourself and pass them on. If your host defines a global `Response`, `WebAssembly.compileStreaming()` and `WebAssembly.instantiateStreaming()` appear as well.

The C functions for WebAssembly are in the [API reference](../api/wasm).

### How a module gets its code

`new WebAssembly.Module(bytes)` checks the module and computes a hash of its content. The engine then uses the first of these that has code for that hash:

1. Code that was [compiled ahead of time](#ahead-of-time-webassembly-compilation) and linked into your program.
2. Machine code from the [cache](../api/wasm#JS_SetWasmCacheDir), if you set one up.
3. The compiler for x86-64 and arm64.
4. The interpreter, in `QJS_JIT_AHEAD` builds or while [`JS_SetDebugWasm()`](../api/debug-scripts#JS_SetDebugWasm) is on.

### WebAssembly build options

| Option | Default | What it controls |
|---|---|---|
| `QJS_WASM` | `OFF` | Enable WebAssembly support (requires `QJS_JIT=ON`). |
| `QJS_WASM_SIMD` | `ON` | Enable 128-bit SIMD vector instructions. |
| `QJS_WASM_GC` | `OFF` | Enable WasmGC (GC structs, arrays, and casts). |
| `QJS_WASM_GUARD` | `ON` on Linux, Android, macOS, Windows; `OFF` elsewhere | Use 6 GB virtual-memory guard regions and OS signal/exception handlers to check bounds, instead of a comparison on every load and store. See [Signals and WebAssembly](../embedding/wasm-signals). |
| `QJS_WASM_MODULES` | `""` | List of `.wasm` files to compile ahead of time during a native build and link directly into `libqjs`. |
| `QJS_WASM_UNIT` | `""` | Path to a precompiled `wasm_unit.S` assembly file produced by `qjswasmc-x64` or `qjswasmc-arm64` (used for cross-compilation). |

## Ahead-of-time WebAssembly compilation

Unlike JavaScript, WebAssembly is statically typed, so it needs **no training run** to compile ahead of time. You can compile your `.wasm` modules at build time and link the resulting machine code straight into your executable's `.text` section. This works on iOS, and nothing has to be compiled when the program starts.

### Native builds

Pass the paths of your `.wasm` modules to `QJS_WASM_MODULES` (semicolon-separated for multiple files):

```bash
cmake -B build-aot \
  -DCMAKE_C_COMPILER=clang \
  -DQJS_JIT=ON \
  -DQJS_WASM=ON \
  -DQJS_WASM_MODULES="$PWD/codec.wasm;$PWD/crypto.wasm"
cmake --build build-aot
```

CMake builds the host `qjswasmc` compiler, compiles every listed module into `wasm_unit.S`, assembles it, and links `qjs_wasm_unit` into `libqjs`.

### Cross-compiling (e.g., building for iOS or Android)

When `CMAKE_CROSSCOMPILING` is active, CMake cannot run `qjswasmc` built for the target. Instead, build `qjswasmc-x64` and `qjswasmc-arm64` once on your host machine (from a normal native build with `-DQJS_JIT=ON -DQJS_WASM=ON`), compile your modules offline, and hand the generated assembly file to your cross-build:

```bash
# On your build machine (targeting arm64 iOS with Mach-O, no guard pages):
./build-host/qjswasmc-arm64 --format macho -o wasm_unit.S codec.wasm crypto.wasm

# On your build machine (targeting arm64 Android with ELF + guard pages):
./build-host/qjswasmc-arm64 --format elf --guard -o wasm_unit.S codec.wasm crypto.wasm
```

Supported `--format` values are `elf`, `macho`, and `coff`. Pass `--guard` if and only if your target engine is built with `-DQJS_WASM_GUARD=ON`.

Then pass the generated file to your target CMake configure step:

```bash
cmake -B build-ios \
  -DCMAKE_C_COMPILER=clang \
  -DQJS_JIT=ON \
  -DQJS_JIT_AHEAD=ON \
  -DQJS_WASM=ON \
  -DQJS_WASM_UNIT="$PWD/wasm_unit.S"
```

### Runtime behavior and checking unit state

When JavaScript loads a `.wasm` module (via `new WebAssembly.Module(bytes)`, `WebAssembly.compile`, or `WebAssembly.instantiate`), TurboJS hashes the module bytes with BLAKE2b and checks whether `qjs_wasm_unit` already contains native code for it:

- **Match found:** the linked native code is used immediately with zero compilation time.
- **No match in a JIT build:** the module is compiled normally at runtime.
- **No match in a `QJS_JIT_AHEAD=ON` build:** the module still runs—TurboJS transparently falls back to its built-in WebAssembly interpreter.

Check whether the linked unit was accepted at runtime:

```c
int state = JS_GetWasmUnitState(rt);
/* JS_WASM_UNIT_USED  (1): linked unit is active
 * JS_WASM_UNIT_NONE  (0): no unit linked into the binary
 * JS_WASM_UNIT_OTHER (-1): unit was built for a different engine/CPU/guard mode
 */
```

## Persistent code caching

If your app runs with the runtime JIT enabled and loads large WebAssembly modules across restarts, you can cache the compiled machine code between runs so modules don't have to be recompiled on every startup.

Both caching APIs require a runtime with a JIT compiler (they return `-1` in `QJS_JIT_AHEAD=ON` builds) and must be called **after** creating at least one [`JSContext`](../api/context#JSContext).

### Directory-backed cache (Linux, macOS, Android)

```c
/* Creates the directory if needed; pass NULL to disable caching */
if (JS_SetWasmCacheDir(rt, "/var/cache/myapp/wasm") < 0) {
    /* failed (or unsupported platform such as Windows) */
}
```

- **Security:** Because cached artifacts are mapped and executed as native code, the directory must be owned by the current user and must not be writable by other users.
- **Cleanup:** TurboJS keys cache entries by the module hash and compiler build ID (`QJS_WASM_BUILD_ID`), so stale files from older engine versions are ignored rather than executed. The engine never deletes old files—your host can prune or clear the cache directory at any time.
- **Windows:** [`JS_SetWasmCacheDir`](../api/wasm#JS_SetWasmCacheDir) returns `-1` on Windows; use [`JS_SetWasmCache`](../api/wasm#JS_SetWasmCache) instead.

### Host-managed cache (all platforms)

If you want to store compiled bytes in your own database, encrypted store, or platform cache directory (or on Windows), provide `load` and `store` callbacks:

```c
static uint8_t *my_wasm_load(void *opaque, const char *name, size_t *len) {
    /* Return a malloc'd buffer (TurboJS will free() it) and set *len, or NULL on miss */
    return load_cache_entry(opaque, name, len);
}

static void my_wasm_store(void *opaque, const char *name, const uint8_t *data, size_t len) {
    /* Note: may be invoked from any thread! */
    save_cache_entry(opaque, name, data, len);
}

JSWasmCache cache = {
    .opaque = my_store_ctx,
    .load = my_wasm_load,
    .store = my_wasm_store,
};
JS_SetWasmCache(rt, &cache);
```

`name` is guaranteed to contain only filename-safe characters. Keep the same security rule in mind: store cached bytes only in a location that untrusted users cannot tamper with.

## Debugging WebAssembly

When using the Chrome DevTools Protocol module (`modules/cdp`) or TurboJS's C debugging hooks, calling [`JS_SetDebugWasm(rt, true)`](../api/debug-scripts#JS_SetDebugWasm) switches WebAssembly modules into the interpreter so the debugger can set breakpoints and single-step at individual bytecode offsets (reported as line 1, column `offset + 1`). When debugging stops, modules return to compiled execution once no Wasm frame is active on the stack.
