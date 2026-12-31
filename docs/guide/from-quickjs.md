# Coming from QuickJS

TurboJS grew out of [QuickJS](https://bellard.org/quickjs). If your program already uses QuickJS, most of its C code compiles without a change.

## What stays the same

- **C API.** You still include `quickjs.h`, and functions such as [`JS_NewRuntime()`](../api/runtime#JS_NewRuntime), [`JS_NewContext()`](../api/context#JS_NewContext), [`JS_Eval()`](../api/eval#JS_Eval), [`JS_Call()`](../api/functions#JS_Call), [`JS_NewClass()`](../api/classes#JS_NewClass) and [`JS_DefineProperty()`](../api/objects#JS_DefineProperty) keep their names and meaning.
- **Command line tools.** They are still called `qjs` and `qjsc`, with the same basic options and the same modules `qjs:std`, `qjs:os` and `qjs:bjson`.
- **CMake.** Options start with `QJS_`, and the library target is `qjs`.

## What to check when you switch

### 1. Compile saved bytecode again

TurboJS has its own bytecode format, and the register VM and the stack VM have different instructions. Bytecode files and C arrays made by another engine or another build do not load. Generate them again with the `qjsc` of the build you link.

### 2. Compiler and value layout

- The **register VM** with the JIT compiler needs Clang on 64-bit x86-64 or arm64. A [`JSValue`](../api/values#JSValue) is a single 64-bit word there. Code that uses the functions and macros of `quickjs.h` does not notice; code that reads the fields of the `JSValue` struct does not compile.
- The **stack VM** works with GCC, Clang and MSVC on all platforms.
- Your program must see the same layout as the library. The CMake target takes care of this. If you call the compiler yourself, read [One layout of values](../api/#value-layout).

[Building](./building) shows how to choose between them.

### 3. A few signatures

A few signatures differ from older versions of QuickJS. For example, [`JS_NewClassID()`](../api/classes#JS_NewClassID) takes the runtime as its first argument, and [`JS_IsArray()`](../api/objects#JS_IsArray) takes only the value. The compiler reports these places, and the [API reference](../api/) has the current signatures.

### 4. Order of finalizers

Short-lived objects live in a [nursery](../performance/memory#_1-generational-nursery), and the VM does not count every temporary reference. An object without references can therefore be freed a little later than in QuickJS. Don't rely on the exact moment at which a finalizer runs.

To save memory in programs with many small runtimes, turn the nursery off with [`JS_SetNursery()`](../api/memory#JS_SetNursery) before you create the first context.

### 5. Stack size

QuickJS has a fixed default limit for the stack. TurboJS looks at the real stack of the current thread and uses most of it, up to 64 MB. [`JS_SetMaxStackSize()`](../api/runtime#JS_SetMaxStackSize) still sets a limit of your own.

## What is new

You can start to use these one at a time:

| Feature | What it does | Guide | API |
|---|---|---|---|
| **Register VM and JIT** | Faster interpreter, plus compilers for hot code | [JIT and AOT](../performance/jit) | [JIT](../api/jit) |
| **Ahead-of-time compilation** | Links compiled JavaScript into your program, also on iOS | [AOT](../performance/jit#ahead-of-time-compilation) | [JIT](../api/jit) |
| **WebAssembly** | Runs `.wasm` modules, with SIMD and optional garbage-collected types | [WebAssembly](../performance/wasm) | [WebAssembly](../api/wasm) |
| **Short GC pauses** | Collects garbage in small steps or while the program is idle | [Memory](../performance/memory) | [Memory](../api/memory) |
| **Field getters** | Reads a field of a C struct from JavaScript without calling C | [C API](../embedding/c-api#direct-c-struct-field-accessors-js-field-def) | [`JS_NewFieldGetter`](../api/functions#JS_NewFieldGetter) |
| **Off-thread compilation** | Parses a large script on another thread | [Off-thread compilation](../embedding/compile-off-thread) | [Evaluating code](../api/eval) |
| **Deep embedding** | More control for hosts such as browsers and servers | [Deep embedding](../embedding/deep-embedding) | [`quickjs-embed.h`](../api/embed/) |
| **Debugging and profiling** | CPU and memory profiles, coverage, Chrome DevTools | [Debugging](../embedding/debugging) | [Profiling](../api/profiling) |
| **Modules** | `Intl`, `TextEncoder`/`TextDecoder`, DevTools, Node-API | [Modules](../modules/) | |
| **Small builds** | Options for a smaller library with little loss of speed | [Binary size](./building#optimizing-for-binary-size) | |
