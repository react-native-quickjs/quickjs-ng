# Getting started

TurboJS is a JavaScript engine written in C that you can put inside your own program. It builds on [QuickJS](https://bellard.org/quickjs): it keeps the small size and the plain C API, and adds a register VM, a JIT compiler, ahead-of-time compilation, WebAssembly, and a garbage collector with short pauses.

This page builds the engine, runs a script, and calls the engine from C.

## What you need

- [CMake](https://cmake.org) 3.10 or later
- **Clang 19.1 or later**, on 64-bit x86-64 or arm64. On macOS, a recent Xcode is enough.
- Git

No Clang, or another CPU? Build the [interpreter only](#portable-build), which works with any C11 compiler.

## Build the engine

```bash
git clone https://github.com/streetwriters/turbojs.git
cd turbojs

cmake -B build -DCMAKE_C_COMPILER=clang -DQJS_JIT=ON -DQJS_WASM=ON
cmake --build build
```

This gives you the register VM, the JIT compiler and WebAssembly. The folder `build/` now contains:

| File | What it is |
|---|---|
| `qjs` | Runs JavaScript files and has an interactive prompt |
| `qjsc` | Compiles JavaScript to bytecode or C source |
| `libqjs.a` | The engine, to link into your program |
| `libqjs-libc.a` | The [standard library](../reference/stdlib) for `qjs:std`, `qjs:os` and `qjs:bjson` |

### Interpreter only {#portable-build}

Leave out the options:

```bash
cmake -B build-portable
cmake --build build-portable
```

On Linux and macOS, plain `make` does the same in the folder `build/`.

This build has no JIT and no WebAssembly. With Clang 19 or later on 64-bit x86-64 or arm64 it uses the register VM, the fastest interpreter; with any other C11 compiler or CPU it uses the stack VM, which runs on almost every platform. The JavaScript features and the C API are the same. See [Supported platforms](../reference/platforms) for what works where.

::: tip One build folder per configuration
CMake remembers the options of a folder, and `make` does not change the options of a `build/` that already exists. Give each kind of build a folder of its own.
:::

## Run JavaScript

Run a script or an ES module:

```bash
./build/qjs examples/hello.js
```

Start the interactive prompt:

```bash
./build/qjs
```

Evaluate an expression, or record a CPU profile for Chrome DevTools:

```bash
./build/qjs -e "console.log(2 + 2)"
./build/qjs --cpu-prof app.cpuprofile app.js
```

[Command line tools](./cli) lists all options.

## Use TurboJS in a C program

Save this as `main.c`:

```c
#include <stdio.h>
#include <string.h>
#include "quickjs.h"

int main(void) {
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);

    const char *src = "const nums = [1, 2, 3, 4]; nums.reduce((a, b) => a + b, 0);";
    JSValue val = JS_Eval(ctx, src, strlen(src), "<eval>", JS_EVAL_TYPE_GLOBAL);

    if (JS_IsException(val)) {
        JSValue err = JS_GetException(ctx);
        const char *msg = JS_ToCString(ctx, err);
        fprintf(stderr, "Error: %s\n", msg ? msg : "<unknown>");
        JS_FreeCString(ctx, msg);
        JS_FreeValue(ctx, err);
    } else {
        int32_t result = 0;
        JS_ToInt32(ctx, &result, val);
        printf("Result: %d\n", result);
    }

    JS_FreeValue(ctx, val);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return 0;
}
```

What happens here:

1. [`JS_NewRuntime()`](../api/runtime#JS_NewRuntime) creates the heap, and [`JS_NewContext()`](../api/context#JS_NewContext) creates a global object with the JavaScript built-ins in it.
2. [`JS_Eval()`](../api/eval#JS_Eval) runs the source and returns the value of the last expression.
3. If the script threw an error, [`JS_IsException()`](../api/values#JS_IsException) is true and [`JS_GetException()`](../api/errors#JS_GetException) returns the error.
4. Everything you received is freed: C strings with [`JS_FreeCString()`](../api/strings#JS_FreeCString), values with [`JS_FreeValue()`](../api/values#JS_FreeValue).

### Build it with CMake

Add TurboJS as a subdirectory and link the `qjs` target. It brings the include path and the compiler settings with it:

```cmake
cmake_minimum_required(VERSION 3.10)
project(my_app C)

set(QJS_JIT ON CACHE BOOL "")
set(QJS_WASM ON CACHE BOOL "")
add_subdirectory(turbojs)

add_executable(my_app main.c)
target_link_libraries(my_app PRIVATE qjs)
```

```bash
cmake -B build -DCMAKE_C_COMPILER=clang
cmake --build build
./build/my_app
```

`console.log`, timers and file access are not part of the engine itself. They come from the [standard library](../reference/stdlib#use-it-in-a-c-program), or you [add your own functions](../embedding/c-api#exposing-c-functions).

## Where to go next

- [C API guide](../embedding/c-api): values, functions, classes, modules and limits.
- [API reference](../api/): every function and type, one by one.
- [Building](./building): all options, Windows, iOS and small binaries.
- [JIT and ahead-of-time compilation](../performance/jit): how code gets fast, also on iOS.
- [WebAssembly](../performance/wasm): run `.wasm` modules, or compile them beforehand.
- [Memory and garbage collection](../performance/memory): memory limits and short pauses.
- [Coming from QuickJS](./from-quickjs): what stays the same and what is new.
