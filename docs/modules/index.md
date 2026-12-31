# Optional modules overview

TurboJS keeps the core `libqjs` binary small by putting optional web standards, debugging protocols, and native-addon layers in standalone modules under `modules/`.

Every module follows the same design rules:

- **Uses only the public API** — a module needs `quickjs.h` and nothing from inside the engine.
- **Off by default** — if you don't enable a module, it adds zero code size and zero build dependencies.
- **Self-contained CMake targets** — usable either through TurboJS's top-level CMake options or by adding an individual `modules/<name>` directory into your own CMake build.

## Available modules

| Module | What it provides | Language | CMake option | Target |
|---|---|---|---|---|
| **[Intl (ECMA-402)](./intl)** | Full `Intl` formatting, collation, plural rules, segmentation, and locale-aware prototype methods using OS APIs or bundled ICU4C | C++20 + JS; needs Node.js to build | `QJS_INTL=system`, `mini`, `compressed`, or `stub` | `qjs_intl` |
| **[Text Encoding](./text-encoding)** | WHATWG `TextEncoder` and `TextDecoder` with built-in UTF-8 / UTF-16 / windows-1252 and pluggable legacy decoders | C++17 | `QJS_BUILD_TEXT_ENCODING=ON` | `qjs_text_encoding` |
| **[Chrome DevTools (CDP)](./cdp)** | Pure-C Chrome DevTools Protocol agent (`Runtime`, `Debugger`, `Console`, `Profiler`, `HeapProfiler`, `Schema`) with support for attaching to a running program at full JIT speed | C11 | `QJS_BUILD_CDP=ON` | `qjs_cdp` |
| **[Node-API](./napi)** | Node-API C ABI (`node_api.h`, `js_native_api.h`) plus embedder lifecycle & event-loop hooks (`qjs_napi.h`) | C11 | `QJS_BUILD_NAPI=ON` | `qjs_napi` |

When enabled via the top-level CMake flags, `Intl` and `text-encoding` are automatically wired into the `qjs` CLI and `run-test262` as well. The debugger and Node-API are for programs of your own and change nothing in `qjs`.

In your program, enabling a module in CMake is only the first step. You also call its function for each context:

| Module | Header | Call |
|---|---|---|
| Intl | `IntlModuleC.h` | [`qjs_intl_install(ctx)`](./intl#c-api-intlmodulec-h) |
| Text Encoding | `quickjs-text-encoding.h` | [`qjs_text_encoding_install(ctx)`](./text-encoding#enabling-and-installing) |
| Chrome DevTools | `quickjs-cdp.h` | [`qjs_cdp_new(...)`](./cdp#two-ways-to-integrate), once per runtime |
| Node-API | `qjs_napi.h` | [`qjs_create_napi_env(...)`](./napi#c-api-qjs-napi-h) |

The Chrome DevTools module needs an engine with the debugger hooks, which is the default. It does not work with `-DJS_ENABLE_DEBUGGER=0`.

## Adding modules in CMake

### Option A: Top-level CMake flags

```bash
cmake -B build \
  -DCMAKE_C_COMPILER=clang \
  -DQJS_JIT=ON \
  -DQJS_INTL=system \
  -DQJS_BUILD_TEXT_ENCODING=ON \
  -DQJS_BUILD_CDP=ON \
  -DQJS_BUILD_NAPI=ON
cmake --build build
```

### Option B: Cherry-picking module directories in your app

If your application already builds TurboJS (or embeds `libqjs` under a custom CMake target), add only the modules you want after the engine target:

```cmake
add_subdirectory(third_party/turbojs)
add_subdirectory(third_party/turbojs/modules/intl)
add_subdirectory(third_party/turbojs/modules/text-encoding)
add_subdirectory(third_party/turbojs/modules/cdp)

target_link_libraries(my_app PRIVATE qjs qjs_intl qjs_text_encoding qjs_cdp)
```

Each module automatically links against the `qjs` (or `quickjs`) CMake target. If your build exposes the engine under a different target name, set `QJS_ENGINE_TARGET` before calling `add_subdirectory`:

```cmake
set(QJS_ENGINE_TARGET my_custom_qjs_target)
add_subdirectory(third_party/turbojs/modules/cdp)
```

## Building and running module tests

Turn on `-DQJS_BUILD_MODULE_TESTS=ON` (and `-DQJS_BUILD_TOOLS=ON` if you want benchmark/inspector helpers) to build the C++ and JavaScript test suites registered with CTest:

```bash
cmake -B build \
  -DQJS_BUILD_MODULE_TESTS=ON \
  -DQJS_INTL=system \
  -DQJS_BUILD_TEXT_ENCODING=ON \
  -DQJS_BUILD_CDP=ON \
  -DQJS_BUILD_NAPI=ON
cmake --build build
ctest --test-dir build
```

You can also run `.github/ci/check.sh modules` (or `modules-asan` with AddressSanitizer).
