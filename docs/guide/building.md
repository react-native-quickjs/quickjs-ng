# Building

TurboJS is built with [CMake](https://cmake.org) 3.10 or later. On Linux and macOS there is also a small `Makefile` that calls CMake for you.

## Which build do I need?

| You want | Options | Compiler |
|---|---|---|
| Full speed on Linux, macOS, Android or Windows x86-64 | `-DQJS_JIT=ON -DQJS_WASM=ON` | Clang |
| Full speed on iOS, or where code cannot be generated at run time | `-DQJS_JIT=ON -DQJS_JIT_AHEAD=ON -DQJS_WASM=ON` | Clang |
| `quickjs-embed.h`, for a browser-like or server host | add `-DQJS_EMBED=ON` | Clang |
| WebAssembly without generated code, and JavaScript as in a build without the JIT | `-DQJS_JIT_AHEAD=ON -DQJS_WASM=ON` | Clang |
| The interpreter only | none | Clang for the register VM, any C11 compiler for the stack VM |

Without `CMAKE_BUILD_TYPE`, CMake makes a `Release` build.

## Basic builds

### Register VM, JIT, and WebAssembly

```bash
cmake -B build \
  -DCMAKE_C_COMPILER=clang \
  -DQJS_JIT=ON \
  -DQJS_WASM=ON
cmake --build build
```

This needs a 64-bit x86-64 or arm64 target and a compiler that knows the attributes `musttail` and `preserve_none`:

- **Clang 19.1 or later**
- **Android NDK r29 or later**
- **a recent Xcode** on macOS and iOS; an older one stops with an error about `preserve_none`

`QJS_JIT=ON` also turns on the register VM (`QJS_REGVM`), values of 64 bits (`QJS_NAN_BOXING64`) and support for code compiled ahead of time (`QJS_AOT`). You don't set these yourself.

### Interpreter build {#portable-interpreter-build}

```bash
cmake -B build
cmake --build build
```

On Linux and macOS, `make` does the same. This build has no JIT and no WebAssembly, and uses the fastest interpreter that your compiler and CPU allow:

- **The register VM**, with values of 64 bits, with Clang 19 or later on 64-bit x86-64 or arm64. On Linux, CMake picks such a Clang by itself if it finds one and you did not name a compiler.
- **The stack VM** with GCC, MSVC, `clang-cl`, an older Clang or another CPU. CMake prints a warning. Pass `-DQJS_REGVM=OFF` if you want the stack VM.

Meson builds always use the stack VM.

### What a build contains

| File | Purpose |
|---|---|
| `libqjs.a` | The engine. With `-DBUILD_SHARED_LIBS=ON` it is `libqjs.so`, `libqjs.dylib` or `qjs.dll` |
| `libqjs-libc.a` | The [standard library](../reference/stdlib), unless `QJS_BUILD_LIBC=ON` puts it into the engine |
| `qjs`, `qjsc` | The [command line tools](./cli) |
| `qjswasmc-x64`, `qjswasmc-arm64` | Compile [WebAssembly ahead of time](../performance/wasm#ahead-of-time-webassembly-compilation), with `QJS_WASM=ON` |
| `run-test262`, `api-test`, `embed-test`, `lre-test` | Tests |

### Install

```bash
cmake --install build --prefix $HOME/.local
```

This copies the headers, the library, `qjs`, `qjsc`, the man pages and the CMake package. With the `Makefile`, use `make install`, or `make INSTALL_PREFIX=$HOME/.local install`. The default folder is `/usr/local`.

`quickjs-libc.h` and the standard library are installed only with `-DQJS_BUILD_LIBC=ON`.

## Use it in your project

### As a subdirectory

```cmake
set(QJS_JIT ON CACHE BOOL "")
set(QJS_WASM ON CACHE BOOL "")
add_subdirectory(third_party/turbojs)

target_link_libraries(my_app PRIVATE qjs)
# for qjs:std, qjs:os and qjs:bjson too:
target_link_libraries(my_app PRIVATE qjs-libc)
```

Write `CACHE BOOL ""` as shown. CMake ignores a plain `set(QJS_JIT ON)` here.

### As an installed package

```cmake
find_package(qjs REQUIRED CONFIG)
target_link_libraries(my_app PRIVATE qjs)
```

### Without CMake

The target `qjs` gives your program the include path, the libraries to link, and definitions such as `QJS_NAN_BOXING64=1`. With another build system you have to pass the same definitions. The installed `quickjs.h` has the right size of a value built in; the one in the source tree does not. A program that was compiled without the definitions sees another [`JSValue`](../api/values#JSValue) and does not work. See [One layout of values](../api/#value-layout).

### Ahead-of-time only builds (iOS and locked-down targets)

Platforms like iOS, tvOS, watchOS, and visionOS do not allow apps to map writable+executable memory at runtime. Configuring `-DQJS_JIT=ON` alone for a non-simulator Apple device will fail at configure time. Instead, combine `QJS_JIT=ON` with `QJS_JIT_AHEAD=ON`:

```bash
cmake -B build-ios \
  -DCMAKE_C_COMPILER=clang \
  -DQJS_JIT=ON \
  -DQJS_JIT_AHEAD=ON \
  -DQJS_JIT_BUILD_ID="my-app-v1"
```

This keeps the register VM and the runtime loader for ahead-of-time compiled machine code, while compiling out the JIT compiler itself. Any linked AOT functions run natively; everything else runs in the register interpreter. See [JIT and ahead-of-time compilation](../performance/jit#ahead-of-time-compilation) for the full workflow.

## CMake options reference

Pass options as `-DOPTION=VALUE`. Most `ON`/`OFF` options can also be set with an environment variable of the same name, which wins over the command line.

### Execution, JIT, and WebAssembly

| Option | Default | Description |
|---|---|---|
| `QJS_REGVM` | `ON` where the compiler and CPU allow it | The register VM (Clang 19 or later; x86-64 and arm64). `OFF`: the stack VM. |
| `QJS_NAN_BOXING64` | `ON` with the register VM | A `JSValue` is one 64-bit word. `OFF`: two words. |
| `QJS_JIT` | `OFF` | Enable the tiered JIT compiler (Clang 19.1 or later; x86-64 and arm64). Turns on the register VM. |
| `QJS_JIT_BASELINE` | `ON` | Build the template-based baseline JIT tier (used when `QJS_JIT=ON`; disabled automatically on Apple platforms, cross-builds, and `QJS_JIT_AHEAD=ON`). |
| `QJS_JIT_AHEAD` | `OFF` | Omit the runtime JIT compiler and execute only ahead-of-time compiled code plus the register interpreter. |
| `QJS_JIT_BUILD_ID` | *(auto hash)* | Explicit build identifier embedded into the engine to match AOT units across training and `QJS_JIT_AHEAD` builds. |
| `QJS_JIT_DEBUG` | `OFF` | Enable JIT IR verifiers, dumps, and test helpers ([`JS_JITTestFunction`](../api/jit#JS_JITTestFunction)). |
| `QJS_WASM` | `OFF` | Enable WebAssembly support. Requires `QJS_JIT=ON`, or only `QJS_JIT_AHEAD=ON`: then the engine has no JIT, and all modules are interpreted. |
| `QJS_WASM_SIMD` | `ON` | Enable 128-bit SIMD instructions in WebAssembly. |
| `QJS_WASM_GC` | `OFF` | Enable WasmGC (structs, arrays, and reference casts). |
| `QJS_WASM_GUARD` | `ON` on Linux, Android, macOS, Windows; `OFF` elsewhere | Use virtual memory guard pages and signal/exception handlers for WebAssembly bounds checks instead of explicit bounds comparisons. |
| `QJS_WASM_MODULES` | `""` | Semicolon-separated list of `.wasm` files to compile ahead of time during a native build and link into `qjs`. |
| `QJS_WASM_UNIT` | `""` | Path to a precompiled WebAssembly assembly unit (`wasm_unit.S`) produced by `qjswasmc-x64` or `qjswasmc-arm64` for cross-builds. |

### Embedding and library layout

| Option | Default | Description |
|---|---|---|
| `QJS_EMBED` | `OFF` | Enable the deep embedding interface in `quickjs-embed.h` (requires Clang; turns on `QJS_REGVM` and `QJS_NAN_BOXING64` on 64-bit targets unless `QJS_REGVM` is `OFF`). |
| `BUILD_SHARED_LIBS` | `OFF` | Build `libqjs` as a shared library instead of a static archive. |
| `QJS_BUILD_LIBC` | `OFF` | Compile `quickjs-libc.c` (`qjs:std`, `qjs:os`, `qjs:bjson`) directly into `libqjs` rather than as a separate `qjs-libc` target. |
| `QJS_DISABLE_PARSER` | `OFF` | Compile out the JS source parser for minimal bytecode-only embeddings. |
| `QJS_ENABLE_INSTALL` | `ON` | Generate CMake install rules. |
| `QJS_BUILD_EXAMPLES` | `OFF` | Build the sample programs and native modules under `examples/`. |
| `QJS_WASI_REACTOR` | `OFF` | On WASI, build a reactor module that exports functions instead of a command. |
| `QJS_BUILD_CLI_STATIC` | `OFF` | Statically link the `qjs` and `qjsc` CLI executables. |
| `QJS_BUILD_CLI_WITH_MIMALLOC` | `OFF` | Link `qjs` against mimalloc (`QJS_BUILD_CLI_WITH_STATIC_MIMALLOC` for static mimalloc). |

### Optional modules

| Option | Default | Description |
|---|---|---|
| `QJS_INTL` | `none` | Enable ECMA-402 `Intl`: `system`, `mini`, `compressed`, or `stub`. See [Intl module](../modules/intl). |
| `QJS_BUILD_TEXT_ENCODING` | `OFF` | Build `TextEncoder` and `TextDecoder` (`qjs_text_encoding`). See [Text Encoding](../modules/text-encoding). |
| `QJS_BUILD_CDP` | `OFF` | Build the Chrome DevTools Protocol agent (`qjs_cdp`). See [CDP module](../modules/cdp). |
| `QJS_CDP_WASM_TEXT` | `ON` | Show WebAssembly modules as text in the debugger. Adds 40 to 70 KB to `qjs_cdp`. |
| `QJS_BUILD_NAPI` | `OFF` | Build the Node-API layer (`qjs_napi`). See [Node-API module](../modules/napi). |
| `QJS_BUILD_TOOLS` | `OFF` | Build the programs in `tools/`, such as `qjs-pack`, `qjs-bench` and `qjs-run`. |
| `QJS_BUILD_MODULE_TESTS` | `OFF` | Build C++ and module test targets runnable with `ctest`. |

### Binary size and PGO

| Option | Default | Description |
|---|---|---|
| `QJS_SMALL` | `OFF` | Optimize `libqjs` for size (`-Os` / `/O1`), enable dead-code stripping, and omit unwind tables on Linux/Android. |
| `QJS_UNWIND_TABLES` | `OFF` | Keep `.eh_frame` C stack unwind tables in Clang release builds on Linux and Android. |
| `QJS_PACKED_RELOCS` | `OFF` | Enable RELR relative relocation packing (`-z pack-relative-relocs`; requires glibc 2.36+ or Android 9+). |
| `QJS_PROFILE_RECORD` | `OFF` | Instrument the engine with Clang PGO counters to record a profile. |
| `QJS_PROFILE` | `""` | Path to a merged `.proftext` profile to guide Clang optimization. |
| `QJS_PROFILE_REQUIRED` | `OFF` | Fail the build instead of warning if `QJS_PROFILE` cannot be applied. |

### Diagnostics and sanitizers

| Option | Default | Description |
|---|---|---|
| `QJS_BUILD_WERROR` | `OFF` | Treat compiler warnings as errors. |
| `QJS_ENABLE_ASAN` | `OFF` | Build with AddressSanitizer. |
| `QJS_ENABLE_MSAN` | `OFF` | Build with MemorySanitizer (Clang only). |
| `QJS_ENABLE_TSAN` | `OFF` | Build with ThreadSanitizer. |
| `QJS_ENABLE_UBSAN` | `OFF` | Build with UndefinedBehaviorSanitizer. |
| `QJS_ENABLE_GC_STRESS` | `OFF` | Force full GC before every allocation (`FORCE_GC_AT_MALLOC`). |
| `QJS_GC_TRACE` | `OFF` | Enable GC pause tracing to the file named by the `QJS_GC_TRACE` env var. |
| `QJS_ENV_VARS` | `OFF` | Read `QJS_*` environment variables for tests and measurements. Do not ship such a build: one of the variables runs machine code from a file. |

### C definitions

Two switches have no CMake option. Pass them in `CMAKE_C_FLAGS`:

| Definition | Default | Description |
|---|---|---|
| `JS_ENABLE_DEBUGGER` | `1` | Hooks for [debugging and profiling](../embedding/debugging). `-DJS_ENABLE_DEBUGGER=0` leaves them out. |
| `QJS_ENABLE_DUMPS` | not set | Lets [`JS_SetDumpFlags()`](../api/runtime#JS_SetDumpFlags) and `qjs -D` [print bytecode](./cli#debug-dump-flags-d-qjs-dump-flags). |

```bash
cmake -B build-dumps -DCMAKE_C_FLAGS="-DQJS_ENABLE_DUMPS"
```

### AddressSanitizer with the JIT

The interpreter functions of the register VM cannot be compiled with checked local variables. Turn that part off:

```bash
cmake -B build-asan \
  -DCMAKE_C_COMPILER=clang \
  -DCMAKE_C_FLAGS="-O1 -g1 -Xclang -mllvm -Xclang -asan-stack=0" \
  -DCMAKE_C_FLAGS_RELEASE= \
  -DQJS_ENABLE_ASAN=ON \
  -DQJS_JIT=ON
```

## Building on Windows

The portable stack VM compiles with Visual Studio 2022+ (MSVC), MinGW-w64, or Clang.

For **JIT and WebAssembly on Windows**, use **Clang 19 or later** via its GNU-style driver (`-DCMAKE_C_COMPILER=clang`) targeting **x86-64**, with either the MSVC or MinGW runtime. `clang-cl` and `cl.exe` are not supported for JIT builds.

Keep a few Windows-specific differences in mind when embedding the JIT or WebAssembly:

- **No generational nursery.** Windows builds do not use the mmap-based nursery, so allocation-heavy JS workloads run somewhat slower than on Linux or macOS.
- **No fast C-typed JIT calls.** Fast entries registered via `quickjs-embed.h` ([`QJSFastFn`](../api/embed/functions#QJSFastFn)) are accepted without error, but calls go through the standard callback path.
- **WebAssembly caching.** [`JS_SetWasmCacheDir`](../api/wasm#JS_SetWasmCacheDir) returns `-1` on Windows; use the callback-based [`JS_SetWasmCache`](../api/wasm#JS_SetWasmCache) API instead.
- **Stack commitment.** When a runtime starts executing on a thread, TurboJS commits stack pages down to the engine's configured stack limit.
- **No C++/SEH unwinding through JIT frames.** Native C functions invoked by JIT-compiled code must not let C++ exceptions or SEH exceptions escape back into JIT code, because generated code does not emit Windows unwind metadata.
- **No JS AOT training.** Recording AOT code ([`JS_StartJITTraining`](../api/jit#JS_StartJITTraining) / [`JS_WriteJITCode`](../api/jit#JS_WriteJITCode)) is not supported on Windows.

::: tip Testing the Windows calling convention on Linux
If you develop on x86-64 Linux and want to exercise the Windows JIT-to-C call path locally, pass `-DCMAKE_C_FLAGS=-DQJS_JIT_TEST_HOST=1`.
:::

## Optimizing for binary size

If you are shipping TurboJS inside a mobile app, plugin, or edge binary, download size often matters just as much as peak throughput.

### `-Os` vs. `-O2` vs. `-O3`

Because JIT-generated machine code is identical regardless of how the engine itself is compiled, optimizing the engine for size (`-DCMAKE_BUILD_TYPE=MinSizeRel` or `-DQJS_SMALL=ON`) shrinks the binary substantially while leaving JIT-heavy workloads nearly untouched.

Measured with Clang 19 on x86-64 Linux (register VM + JIT enabled, relative cycle counts across five benchmarks, `-O2 = 1.00`):

| Compiler flag | Code + data size | With JIT (`-O2` = 1) | Interpreter only (`-O2` = 1) |
|---|---:|---:|---:|
| `-O3` | 4.28 MB | 0.90 – 1.05 | 0.97 – 1.00 |
| `-O2` | 3.92 MB | 1.00 | 1.00 |
| `-Os` | 3.18 MB | 0.98 – 1.11 | 1.04 – 1.09 |

### Unwind tables and packed relocations

- **Unwind tables.** In Clang `Release` builds on Linux and Android, TurboJS strips C stack unwind tables (`.eh_frame`) by default, saving roughly 7% (~0.27 MB). Crash reports will show raw addresses inside the engine instead of C frame chains, and C++ exceptions must never unwind through the engine anyway. Pass `-DQJS_UNWIND_TABLES=ON` if you need native profilers or crash symbolizers to unwind through engine C frames (debug `-g` builds keep unwind info in DWARF regardless).
- **Packed relocations.** `-DQJS_PACKED_RELOCS=ON` turns on RELR packing, saving around 0.17 MB on binaries targeting glibc 2.36+ or Android 9+.

### Profile-guided optimization (`QJS_PROFILE`)

Combining `QJS_SMALL=ON` with Clang PGO gives you nearly the full size savings of `-Os` while recovering the lost speed. Clang keeps hot interpreter and runtime paths compact and well-inlined while compiling cold code for size.

**1. Build an instrumented binary and record profiles:**

```bash
cmake -B build-rec \
  -DCMAKE_C_COMPILER=clang \
  -DQJS_JIT=ON -DQJS_WASM=ON \
  -DQJS_PROFILE_RECORD=ON
cmake --build build-rec

# Run representative workloads (as many as you like)
LLVM_PROFILE_FILE="$PWD/rec/%p.profraw" ./build-rec/qjs workload1.js
LLVM_PROFILE_FILE="$PWD/rec/%p.profraw" ./build-rec/qjs workload2.js

# Merge into a portable text profile
llvm-profdata merge -text -o engine.proftext rec/*.profraw
```

**2. Rebuild using the merged profile:**

```bash
cmake -B build-pgo \
  -DCMAKE_C_COMPILER=clang \
  -DQJS_JIT=ON -DQJS_WASM=ON \
  -DQJS_SMALL=ON \
  -DQJS_PROFILE="$PWD/engine.proftext"
cmake --build build-pgo
```

Measured on x86-64 Linux (stripped `qjs` with register VM, JIT, and WebAssembly; cycles over nine JetStream-style workloads, most not included in training):

| Build configuration | Stripped size | Gzipped | Cycle delta |
|---|---:|---:|---:|
| Default (`-O2`) | 4.40 MB | — | baseline |
| `-DQJS_SMALL=ON` | 3.05 MB | 1.48 MB | +5% |
| `-DQJS_SMALL=ON -DQJS_PROFILE=...` | 3.25 MB | 1.59 MB | -0.5% |

Practical tips for PGO profiles:

- **Portable format.** The `.proftext` format works across Clang versions, source directories, and CPU architectures (you can record on x86-64 Linux and apply the profile when cross-compiling for arm64 Android or iOS). CMake converts it using the `llvm-profdata` alongside your compiler; if `llvm-profdata` isn't found, the build warns and continues unless `-DQJS_PROFILE_REQUIRED=ON` is set.
- **Cover all execution paths.** For best results, record each representative workload three ways: normal JIT execution, JIT disabled, and loaded from precompiled bytecode. That exercises the parser, interpreter, JIT compiler, and bytecode reader alike.
- **Refresh periodically.** A profile only affects speed, never correctness—functions whose code changed since recording simply fall back to default optimization heuristics. Re-record before major releases.

## Special build modes

### Amalgamated single-file build

If you want to drop the portable engine into a project without CMake, `make amalgam` bundles the core C sources into `build/quickjs-amalgam.zip` containing `quickjs-amalgam.c`, `quickjs.h`, and `quickjs-libc.h`. Compile `quickjs-amalgam.c` with `-DQJS_BUILD_LIBC` if you also want the `qjs:std`, `qjs:os`, and `qjs:bjson` modules.

### Big-endian targets

The pre-generated bytecode embedded in `gen/` and `builtin-*.h` is little-endian. When targeting a big-endian architecture, regenerate the bundled bytecode on the target (or a matching big-endian host) before building:

```bash
make codegen
make
```

For register-VM builds, run `make codegen-regvm`. Each of the two targets builds a `qjsc` with the VM it writes for.

### Debug builds and test suites

```bash
# Unoptimized debug build with symbols, in a fresh build folder
make debug

# Run the built-in test suite
make test

# Run the ECMAScript test262 conformance suite
make test262

# Re-run test262 and update the expected failure baseline after implementing new features
make test262-update
```

The `Makefile` configures the folder `build/` only when it does not exist yet. `make debug` after a normal `make` therefore changes nothing. Use a folder of its own with `make BUILD_DIR=build-debug debug`, or delete `build/` first with `make distclean`.

Other targets are `make jscheck`, `make ctest` and `make cxxtest` (quick checks that only parse the C and C++ code), `make stats`, `make fuzz`, `make test262-fast`, `make clean` and `make distclean`. The variables `BUILD_DIR`, `BUILD_TYPE`, `INSTALL_PREFIX` and `JOBS` change what `make` does:

```bash
make BUILD_DIR=build-rel BUILD_TYPE=RelWithDebInfo JOBS=8
make BUILD_DIR=build-rel test
```
