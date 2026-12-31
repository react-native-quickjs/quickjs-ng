---
description: The rules of the C API, and where to find each function and type.
outline: [2, 3]
---

# C API reference

Every function and type has its own entry: what it does, its parameters, what it returns and who frees the result. If you are new here, read the [C API guide](../embedding/c-api) first.

To find a name, use the search box or the [alphabetical index](./symbols).

## Pages

### Core

In `quickjs.h`, in every build.

| Page | Content |
|---|---|
| [Runtime](./runtime) | Create and configure a runtime, limits, interrupts |
| [Memory](./memory) | Allocation, garbage collection, memory statistics |
| [Contexts](./context) | Create contexts and choose their built-in objects |
| [Values](./values) | Copy, free, test, compare and convert values |
| [Strings, symbols and atoms](./strings) | Text and property names |
| [Objects](./objects) | Properties, arrays, proxies, JSON |
| [Errors](./errors) | Throw and catch exceptions |
| [Buffers](./buffers) | `ArrayBuffer` and typed arrays |
| [Functions](./functions) | Call JavaScript, and make functions in C |
| [Classes](./classes) | Objects with C data |
| [Evaluating code](./eval) | Run source text, and store bytecode |
| [Modules](./modules) | Load modules, and make them in C |
| [Promises and jobs](./promises) | Promises, microtasks, `Atomics.waitAsync()` |
| [JIT and ahead-of-time code](./jit) | Control the compilers |
| [WebAssembly](./wasm) | Settings for WebAssembly |
| [Standard library](./libc) | `quickjs-libc.h`: the event loop and the `std` and `os` modules |

### Debugger

In `quickjs.h`, in builds with `JS_ENABLE_DEBUGGER`, which is on by default.

| Page | Content |
|---|---|
| [Debugger hooks](./debug-hooks) | Stop at statements, exceptions and requests |
| [Stack frames and variables](./debug-stack) | Read the stack, change variables, evaluate in a frame |
| [Scripts and breakpoints](./debug-scripts) | Follow scripts, and find where they can stop |
| [Inspecting values](./debug-inspect) | Show values, and evaluate without side effects |
| [Profiling and coverage](./profiling) | CPU and allocation profiles, heap snapshots, coverage |

### Deep embedding

In `quickjs-embed.h`, in builds with `-DQJS_EMBED=ON`.

| Page | Content |
|---|---|
| [Host state and counts](./embed/) | The rules of this header, and slots for values |
| [Host objects](./embed/objects) | Templates, internal fields, interceptors |
| [Host functions](./embed/functions) | Callbacks and fast entries |
| [Values](./embed/values) | Kinds, lazy properties, strings, symbols, BigInts |
| [Scripts and modules](./embed/scripts) | Compile, cache and link |
| [Jobs, promises and errors](./embed/jobs) | Microtask queues, promises, stack frames |
| [Contexts, threads and memory](./embed/runtime) | Termination, weak cells, collector hooks |
| [Buffers and WebAssembly](./embed/buffers) | Shared memory, views, modules |

## Rules

### Ownership {#ownership}

Values on the heap are counted. The types in a signature say who frees a value:

| Where | Type | Meaning |
|---|---|---|
| Parameter | [`JSValue`](./values#JSValue) | The function takes the value over, also when it fails. Do not free it. The entries say "Consumed" |
| Parameter | [`JSValueConst`](./values#JSValueConst) | The value is borrowed. It stays yours |
| Result | [`JSValue`](./values#JSValue) | The value is yours. Free it with [`JS_FreeValue()`](./values#JS_FreeValue) |
| Result | [`JSValueConst`](./values#JSValueConst) | The value is borrowed. Do not free it |
| `JSValue *` for a result | | Receives a value that is yours |

To let the compiler check this, compile your code with `-DJS_CHECK_JSVALUE`. This is only for checking: do not run what it builds.

### Errors {#errors}

A function that fails leaves an exception in the context and returns:

| Result type | On failure |
|---|---|
| [`JSValue`](./values#JSValue) | `JS_EXCEPTION`. Test for it with [`JS_IsException()`](./values#JS_IsException) |
| `int` | `-1` |
| A pointer | `NULL` |

Take the exception with [`JS_GetException()`](./errors#JS_GetException), or return the failure to your caller to pass it on. An entry says so when it differs from this.

```c
JSValue v = JS_GetPropertyStr(ctx, obj, "name");
if (JS_IsException(v))
    return JS_EXCEPTION;
/* use v */
JS_FreeValue(ctx, v);
```

### C strings {#c-strings}

A `const char *` is UTF-8 and ends with a zero, unless the function also takes a length. [`JS_Eval()`](./eval#JS_Eval) and [`JS_ParseJSON()`](./objects#JS_ParseJSON) take a length and still need the zero after it.

### Threads {#threads}

A runtime and all that belongs to it is used by one thread at a time. The few functions that any thread can call have the badge <Badge type="tip" text="any thread" />.

### Badges {#badges}

| Badge | Meaning |
|---|---|
| <Badge style="white-space: nowrap" type="warning" text="QJS_JIT" /> | Only in builds with this option |
| <Badge style="white-space: nowrap" type="tip" text="any thread" /> | Can be called from any thread |
| <Badge style="white-space: nowrap" type="danger" text="internal" /> | For tests or for the engine itself. It can change at any time |
| <Badge style="white-space: nowrap" type="info" text="not a safepoint" /> <Badge style="white-space: nowrap" type="warning" text="runs user code" /> | Used for [deep embedding](./embed/) |

## Building against the library

### One layout of values {#value-layout}

Builds with the JIT, ahead-of-time code or `QJS_EMBED` store a [`JSValue`](./values#JSValue) in 64 bits, others can store it differently. Compile your program with the same options as the library, or they do not fit together. The CMake target `qjs` takes care of that. Bytecode and profiles do not fit either.

### Android {#android}

With values of 64 bits, an app for Android 11 or later has to set this in the `application` element of `AndroidManifest.xml`:

```xml
<application android:allowNativeHeapPointerTagging="false">
```

### Windows {#windows}

To use the engine as a DLL, define `USING_QJS_SHARED`. The CMake target `qjs` does it for you. A native module exports `js_init_module` with `JS_MODULE_EXTERN` and is compiled with `-DQUICKJS_NG_MODULE_BUILD`.
