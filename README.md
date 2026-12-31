<h1 align="center"><img src="docs/branding/turbojs-social.svg" alt="TurboJS" width="640"></h1>

TurboJS is a small, embeddable JavaScript engine written in C. It is built on [QuickJS] and keeps its compact footprint and plain C API, while adding a register-based VM, a tiered JIT compiler, ahead-of-time compilation, WebAssembly, and a generational garbage collector tuned for low pause times.

## What's in the box

### Execution and speed

- **Register VM.** Built on Clang's tail-call dispatch (`musttail` and `preserve_none`) and 64-bit NaN-boxed values. It is faster than the classic stack interpreter on its own and serves as the foundation for the JIT.
- **Tiered JIT compiler** for x86-64 and arm64. Hot functions move from the interpreter through a fast template-based baseline compiler to an optimizing SSA compiler with call inlining, loop optimizations, array auto-vectorization, and compiled regular expression matchers.
- **Ahead-of-time (AOT) compilation.** Compile JavaScript (from a training run) or WebAssembly modules into native assembly and link them straight into your binary. The code lives in the normal `.text` section, so it is code-signed and loaded like the rest of your app—even on platforms like iOS that forbid runtime code generation.
- **WebAssembly.** Ships with a validating parser, an optimizing compiler for x86-64 and arm64, 128-bit SIMD, optional WasmGC, hardware guard-page bounds checks, persistent code caching, and an interpreter fallback.

The register VM is the default interpreter and needs Clang 19 or later on 64-bit x86-64 or arm64. With any other C11 compiler or CPU, the build uses the portable stack interpreter. The JIT and WebAssembly are opt-in CMake options.

### Memory management

- **Generational nursery.** Short-lived objects are allocated in a per-runtime nursery and collected cheaply (on 64-bit Unix-like systems; can be turned off per runtime if minimal footprint matters more than throughput).
- **Deferred reference counting.** Avoids constant reference-count churn in hot interpreter and JIT code.
- **Predictable pause times.** Hosts can cap cyclic garbage (`JS_SetGCBound`), split cycle collection into short microsecond slices (`JS_SetGCPieces` / `JS_RunGCPieces`), or defer cycle collection until the event loop is idle (`JS_SetGCDeferred`).

### Embedding and tooling

- **Familiar C API.** Everything from QuickJS stays in `quickjs.h`, plus zero-overhead C struct field accessors (`JS_FIELD_DEF`) and off-thread script compilation with lazy deserialization.
- **Deep embedding API.** Enable `-DQJS_EMBED=ON` for `quickjs-embed.h`, which exposes uncounted root slots, custom host object layouts with internal fields, property interceptors, fast C-typed JIT calls, and thread-safe backing stores.
- **Modern JavaScript.** Tracks the latest [ECMAScript] specification.
- **Built-in profiling and debugging.** Generate `.cpuprofile`, `.heapprofile`, and `.heapsnapshot` files directly from the CLI or C API, or attach Chrome DevTools over the optional CDP module.
- **Modular extras.** `Intl` (ECMA-402), `TextEncoder`/`TextDecoder`, the Chrome DevTools Protocol debugger, and static-linked Node-API live in [modules/](modules/README.md) and cost nothing unless you opt in.

## Getting started

For a quick build of the interpreter (`qjs` and `qjsc`), run `make`. It uses Clang 19 or later where it finds one, and builds the slower stack interpreter with any other C11 compiler:

```bash
git clone https://github.com/streetwriters/turbojs.git
cd turbojs
make
./build/qjs examples/hello.js
```

To enable the JIT compiler and WebAssembly, build with Clang:

```bash
cmake -B build-jit -DCMAKE_C_COMPILER=clang -DQJS_JIT=ON -DQJS_WASM=ON
cmake --build build-jit
./build-jit/qjs examples/hello.js
```

See the [building guide](docs/guide/building.md) for Windows notes, size-optimized builds (`QJS_SMALL`), and profile-guided optimization (`QJS_PROFILE`).

## Ahead-of-time compilation

If you are shipping on iOS or another platform that restricts writable executable memory—or if you want instant startup without shipping the JIT compiler—you can compile code ahead of time and link it into your executable. Building with `-DQJS_JIT=ON -DQJS_JIT_AHEAD=ON` drops the runtime compiler completely; linked AOT functions run as native machine code and everything else falls back to the register interpreter.

### JavaScript

JavaScript AOT uses a training run on a desktop or test build so the engine can observe which functions are hot and what types they see:

1. Enable training in a normal JIT build with `JS_StartJITTraining(rt, NULL)`, exercise your app's workloads, and save the compiled output with `JS_WriteJITCode(rt, "app.code")`.
2. Convert the output into an assembly file:
   ```bash
   node jit/unit.mjs app.code --format macho   # elf (default), macho, or coff
   ```
3. Assemble and link the resulting `aot_unit.S` into your application.

Generated code is tied to a specific CPU architecture and engine build. Because the training build and the `QJS_JIT_AHEAD=ON` build differ in that flag, pass the same `-DQJS_JIT_BUILD_ID=...` to both (and bump it whenever you update the engine). Training is not currently supported on Windows.

### WebAssembly

WebAssembly modules are statically typed, so no training run is needed. Point CMake at your `.wasm` files to compile and link them automatically:

```bash
cmake -B build-aot -DCMAKE_C_COMPILER=clang -DQJS_JIT=ON -DQJS_WASM=ON -DQJS_WASM_MODULES="$PWD/app.wasm"
cmake --build build-aot
```

When cross-compiling (for example, building for iOS or Android on a desktop host), compile the modules on your build machine using `qjswasmc-x64` or `qjswasmc-arm64` and pass the generated assembly file via `-DQJS_WASM_UNIT=wasm_unit.S`.

## Coming from QuickJS or QuickJS-NG

TurboJS keeps the `qjs` and `qjsc` CLI tools, the `quickjs.h` header, and the `QJS_*` CMake option convention, so migrating an existing embedding rarely requires renaming anything. The main thing to watch for is serialized bytecode: regenerate any precompiled `.jsc` or embedded C bytecode arrays with the matching TurboJS version and VM configuration.

## Documentation

Full documentation lives in [docs/](docs/). You can browse it locally with VitePress:

```bash
cd docs
npm install
npm run dev
```

## Authors and acknowledgments

TurboJS is developed and maintained by **Ammar Ahmed**.

It builds directly on years of work by the QuickJS and QuickJS-NG communities:

- **Fabrice Bellard** and **Charlie Gordon** created QuickJS.
- **Ben Noordhuis** and **Saúl Ibarra Corretgé** maintain [QuickJS-NG](https://github.com/quickjs-ng/quickjs), the fork TurboJS grew from.
- **Andrew Johnson**, **Divy Srivastava**, **Nathan Rajlich**, **Zurab Kvachadze**, **Pino Toscano**, **Richard Davison**, **Samir Rangwalla**, **Zephyr Lykos**, and [many other contributors] helped shape QuickJS-NG.

## License

Licensed under the [MIT License](LICENSE). Third-party components and attributions are listed in [NOTICE](NOTICE).

[QuickJS]: https://bellard.org/quickjs
[ECMAScript]: https://tc39.es/ecma262/
[many other contributors]: https://github.com/quickjs-ng/quickjs/graphs/contributors
