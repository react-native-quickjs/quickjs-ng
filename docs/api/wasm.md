---
description: Cache the machine code of WebAssembly modules and work with signal handlers.
outline: [2, 3]
---

# WebAssembly

These functions are there in builds with `-DQJS_WASM=ON`. Scripts use WebAssembly through the standard `WebAssembly` object. See [WebAssembly](../performance/wasm) for an overview.

Declared in `quickjs.h`.

## Caching machine code

### JS_SetWasmCacheDir <Badge type="warning" text="QJS_WASM" /> {#JS_SetWasmCacheDir}

```c
int JS_SetWasmCacheDir(JSRuntime *rt, const char *dir);
```

Keeps the machine code of modules in a folder, so that the next run of the program does not have to compile them. Call it after the first context was made.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `dir` | The folder, which is made if it is missing, or `NULL` to stop using one. |

**Returns** `0`, or `-1` when it is not possible, as before the first context, on Windows, or in builds with `QJS_JIT_AHEAD`.

::: warning
The files are executed. The folder has to belong to the user, and nobody else may be able to write to it.
:::

The engine deletes nothing in the folder. Empty it when you like, to get rid of files of older versions.

### JS_SetWasmCache <Badge type="warning" text="QJS_WASM" /> {#JS_SetWasmCache}

```c
int JS_SetWasmCache(JSRuntime *rt, const JSWasmCache *cache);
```

Keeps the machine code of modules in a place of your own. Call it after the first context was made.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `cache` | The functions that load and store the code. |

**Returns** `0`, or `-1` when it is not possible, as before the first context, on Windows, or in builds with `QJS_JIT_AHEAD`.

The code is executed, so nobody else may be able to change it where you keep it.

### JSWasmCache {#JSWasmCache}

```c
typedef struct JSWasmCache {
    void *opaque;
    uint8_t *(*load)(void *opaque, const char *name, size_t *len);
    void (*store)(void *opaque, const char *name, const uint8_t *data, size_t len);
} JSWasmCache;
```

Loads and stores machine code for [`JS_SetWasmCache()`](#JS_SetWasmCache). The names have only characters that are good in a file name.

| Field | Description |
|---|---|
| `opaque` | Passed to both functions. |
| `load` | Returns the bytes stored under `name` in a block from `malloc()`, which the engine frees, or `NULL`. |
| `store` | Stores the bytes under `name`. It is called on any thread. |

## Memory

In builds with `QJS_JIT_AHEAD`, what the engine keeps of a module comes from the runtime's own allocator. In other builds it comes from the C library, because the compiler works on threads of its own.

### JS_SetWasmMemoryFunctions <Badge type="warning" text="QJS_WASM" /> {#JS_SetWasmMemoryFunctions}

```c
int JS_SetWasmMemoryFunctions(JSRuntime *rt, const JSWasmMemoryFunctions *f);
```

Sets where the bytes of WebAssembly memories come from, in place of the system. Use it to count or limit them.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `f` | The functions, which are copied, or `NULL` for the system. |

**Returns** `0`, or `-1` when the runtime has a memory already, or in builds with `QJS_WASM_GUARD`.

### JSWasmMemoryFunctions {#JSWasmMemoryFunctions}

```c
typedef struct JSWasmMemoryFunctions {
    void *opaque;
    void *(*reserve)(void *opaque, size_t size, size_t max);
    int (*grow)(void *opaque, void *base, size_t old, size_t size);
    void (*release)(void *opaque, void *base, size_t size);
} JSWasmMemoryFunctions;
```

The functions for [`JS_SetWasmMemoryFunctions()`](#JS_SetWasmMemoryFunctions). A memory never moves.

| Field | Description |
|---|---|
| `opaque` | Passed to all functions. |
| `reserve` | Returns an address, a multiple of 16, with `size` bytes of zeros and room to grow up to `max` bytes, or `NULL`. After a `NULL` the engine collects garbage and asks once more. |
| `grow` | Makes the bytes from `old` to `size` usable. They have to be zeros. Returns `0`, or `-1` to refuse. |
| `release` | Takes back the memory, of which `size` bytes are in use. |

The memory of a shared `WebAssembly.Memory` can be grown and given back on any thread, also after the runtime is gone.

## Code compiled ahead of time

### JS_GetWasmUnitState <Badge type="warning" text="QJS_WASM" /> {#JS_GetWasmUnitState}

```c
int JS_GetWasmUnitState(JSRuntime *rt);
```

Tells whether WebAssembly code that was compiled ahead of time and linked into the program is used.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** `JS_WASM_UNIT_USED`, `JS_WASM_UNIT_NONE` when there is none, or `JS_WASM_UNIT_OTHER` when it was made for another version of the engine or another processor.

## Signals

On 64-bit Linux, Android and macOS, the engine finds an access outside of a WebAssembly memory through `SIGSEGV` or `SIGBUS`. On Windows it is an access violation. See [Signals and WebAssembly](../embedding/wasm-signals).

### JS_InstallWasmSignalHandler <Badge type="warning" text="QJS_WASM" /> {#JS_InstallWasmSignalHandler}

```c
void JS_InstallWasmSignalHandler(void);
```

Puts the handler of the engine in front of all others. Call it after something else, such as a crash reporter, has installed a handler.

It does nothing before the first WebAssembly memory is made, and on systems that do not need it.

### JS_HandleWasmSignal <Badge type="warning" text="QJS_WASM" /> {#JS_HandleWasmSignal}

```c
int JS_HandleWasmSignal(int sig, void *info, void *context);
```

Lets the engine handle a signal that a handler of your own has caught.

| Parameter | Description |
|---|---|
| `sig` | The number of the signal. On Windows, the code of the exception. |
| `info` | The `siginfo_t *` of the handler. On Windows, the `EXCEPTION_RECORD *`. |
| `context` | The `ucontext_t *` of the handler. On Windows, the `CONTEXT *`. |

**Returns** `1` when it was such an access. Return from the handler at once then, on Windows with `EXCEPTION_CONTINUE_EXECUTION`. `0` when it was something else.
