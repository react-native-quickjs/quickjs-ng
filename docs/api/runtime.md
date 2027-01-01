---
description: Create, configure and free a TurboJS runtime.
outline: [2, 3]
---

# Runtime

A [`JSRuntime`](#JSRuntime) owns the object heap, the garbage collector, the atom table and the compiled code. Runtimes share nothing with each other, and one runtime is used by one thread at a time.

Declared in `quickjs.h`.

## Lifecycle

### JSRuntime {#JSRuntime}

```c
typedef struct JSRuntime JSRuntime;
```

A runtime. Its content is private to the engine.

### JS_NewRuntime {#JS_NewRuntime}

```c
JSRuntime *JS_NewRuntime(void);
```

Creates a runtime that takes its memory from the C allocator.

**Returns** The new runtime, or `NULL` when there is not enough memory. Free it with [`JS_FreeRuntime()`](#JS_FreeRuntime).

```c
JSRuntime *rt = JS_NewRuntime();
JSContext *ctx = JS_NewContext(rt);
/* ... */
JS_FreeContext(ctx);
JS_FreeRuntime(rt);
```

### JS_NewRuntime2 {#JS_NewRuntime2}

```c
JSRuntime *JS_NewRuntime2(const JSMallocFunctions *mf, void *opaque);
```

Creates a runtime that takes its memory from your own allocator.

All of its memory comes from there, that of buffers and the tables of the garbage collector too. The memory of what other threads ask for (`JS_RequestInterrupt()`), of the debugger and of WebAssembly does not, nor does the nursery (`JS_SetNursery()`), nor, on 64-bit Linux and Android, what describes the properties of objects, which has to lie at low addresses. When the allocator returns `NULL` for a table of the collector, the collection does without it.

| Parameter | Description |
|---|---|
| `mf` | The allocator. The functions are copied, so the structure does not have to stay. |
| `opaque` | Passed to every allocator function except [`js_malloc_usable_size`](./memory#js_malloc_usable_size). |

**Returns** The new runtime, or `NULL` when there is not enough memory or the allocator gives addresses that do not fit in 48 bits (64-bit register VM builds).

### JSMallocFunctions {#JSMallocFunctions}

```c
typedef struct JSMallocFunctions {
    void *(*js_calloc)(void *opaque, size_t count, size_t size);
    void *(*js_malloc)(void *opaque, size_t size);
    void (*js_free)(void *opaque, void *ptr);
    void *(*js_realloc)(void *opaque, void *ptr, size_t size);
    size_t (*js_malloc_usable_size)(const void *ptr);
} JSMallocFunctions;
```

The allocator given to [`JS_NewRuntime2()`](#JS_NewRuntime2).

| Field | Description |
|---|---|
| `js_calloc` | Allocates `count * size` bytes, set to zero. |
| `js_malloc` | Allocates `size` bytes. |
| `js_free` | Frees a block. `ptr` may be `NULL`. |
| `js_realloc` | Resizes a block and returns its new address. |
| `js_malloc_usable_size` | Returns the real size of a block, or `0` when the allocator cannot tell. May be `NULL`. |

### JS_NewRuntime3 <Badge type="warning" text="QJS_JIT" /> {#JS_NewRuntime3}

```c
JSRuntime *JS_NewRuntime3(const JSMallocFunctions *mf, void *opaque, const JSJITMemoryFunctions *jit);
```

Creates a runtime as [`JS_NewRuntime2()`](#JS_NewRuntime2) does, whose JIT takes its memory from your functions too. Use it to count that memory, or to decide which runtimes may make code.

| Parameter | Description |
|---|---|
| `mf` | The allocator. |
| `opaque` | Passed to the allocator. |
| `jit` | Where the JIT's memory comes from. `NULL` takes it from the system. |

**Returns** The new runtime, or `NULL`, as `JS_NewRuntime2()`.

### JSJITMemoryFunctions <Badge type="warning" text="QJS_JIT" /> {#JSJITMemoryFunctions}

```c
typedef struct JSJITMemoryFunctions {
    void *opaque;
    void *(*reserve)(void *opaque, void *hint, size_t size, int code);
    void (*release)(void *opaque, void *base, size_t size, int code);
    void (*used)(void *opaque, size_t bytes);
} JSJITMemoryFunctions;
```

They are called on the runtime's thread while anything may run, so they must not call the engine.

| Field | Description |
|---|---|
| `opaque` | Passed to the functions. |
| `reserve` | Returns the address of `size` bytes, near `hint` if it can, or `NULL`. With `code` it is memory that can be made executable: mapped with `MAP_JIT` on macOS, and elsewhere memory that `mprotect()` may change. Other memory can be read and written, and is zero. After a `NULL` for code the runtime interprets. Without this function nothing is set up for the JIT. |
| `release` | Takes all of it back. |
| `used` | Hears how many of the reserved bytes are in use, whenever that changes. What a compile uses counts once it has ended. May be `NULL`. |

### JS_FreeRuntime {#JS_FreeRuntime}

```c
void JS_FreeRuntime(JSRuntime *rt);
```

Destroys a runtime and gives all its memory back.

| Parameter | Description |
|---|---|
| `rt` | The runtime. Free its contexts, values, atoms and C strings first. |

The functions registered with [`JS_AddRuntimeFinalizer()`](#JS_AddRuntimeFinalizer) run at the very end. Set `JS_DUMP_LEAKS` with [`JS_SetDumpFlags()`](#JS_SetDumpFlags) to have objects and strings that were not freed printed here.

### JS_AddRuntimeFinalizer {#JS_AddRuntimeFinalizer}

```c
int JS_AddRuntimeFinalizer(JSRuntime *rt, JSRuntimeFinalizer *finalizer, void *arg);
```

Registers a function that runs at the end of [`JS_FreeRuntime()`](#JS_FreeRuntime). The one registered last runs first.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `finalizer` | The function to call. |
| `arg` | Passed to `finalizer`. |

**Returns** `0`, or `-1` when there is not enough memory.

### JSRuntimeFinalizer {#JSRuntimeFinalizer}

```c
typedef void JSRuntimeFinalizer(JSRuntime *rt, void *arg);
```

Frees resources that belong to a runtime. The runtime itself can no longer be used when it is called.

| Parameter | Description |
|---|---|
| `rt` | The runtime that is being freed. |
| `arg` | The pointer given to [`JS_AddRuntimeFinalizer()`](#JS_AddRuntimeFinalizer). |

## Host data

### JS_SetRuntimeOpaque {#JS_SetRuntimeOpaque}

```c
void JS_SetRuntimeOpaque(JSRuntime *rt, void *opaque);
```

Stores a pointer of the host in the runtime.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `opaque` | Any pointer. The engine does not look at it or free it. |

### JS_GetRuntimeOpaque {#JS_GetRuntimeOpaque}

```c
void *JS_GetRuntimeOpaque(JSRuntime *rt);
```

Reads the pointer stored with [`JS_SetRuntimeOpaque()`](#JS_SetRuntimeOpaque).

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The pointer, or `NULL` when none was set.

### JS_SetRuntimeInfo {#JS_SetRuntimeInfo}

```c
void JS_SetRuntimeInfo(JSRuntime *rt, const char *info);
```

Gives the runtime a name, which is shown in memory dumps.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `info` | The name. It is not copied and has to outlive the runtime. |

## Limits

### JS_SetMemoryLimit {#JS_SetMemoryLimit}

```c
void JS_SetMemoryLimit(JSRuntime *rt, size_t limit);
```

Sets how much memory the runtime may allocate. An allocation past the limit fails with an out of memory error, which the script cannot catch. When it is a single large one (a string, an array or an `ArrayBuffer`) and a little memory is left, the error is a `RangeError` that can be caught.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `limit` | The limit in bytes. `0` removes it. |

### JS_SetMemoryTarget {#JS_SetMemoryTarget}

```c
void JS_SetMemoryTarget(JSRuntime *rt, size_t bytes);
int JS_GetMemoryStage(JSRuntime *rt);
```

Sets the memory use that the engine tries to stay under. The nearer it comes, the less the engine keeps that it can do without; see [A memory target](../performance/memory#a-memory-target-js_setmemorytarget). `JS_GetMemoryStage()` says how near it is, from `0` to `3`.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `bytes` | The target in bytes, at least 64 KB. `0`, the default, removes it. |

### JS_SetMemoryHandler {#JS_SetMemoryHandler}

```c
typedef enum JSMemoryAction { JS_MEMORY_STOP, JS_MEMORY_RETRY, JS_MEMORY_RAISE } JSMemoryAction;
typedef JSMemoryAction JSMemoryHandler(JSRuntime *rt, size_t used, size_t *limit, void *opaque);
void JS_SetMemoryHandler(JSRuntime *rt, JSMemoryHandler *handler, void *opaque);
```

Sets a function that is asked when what the script needs does not fit under the limit or the target. `*limit` is the one that is in the way, and `used` is what is in use. Its answer:

| Answer | What happens |
|---|---|
| `JS_MEMORY_STOP` | The script ends with an out of memory error. This is also what happens without a handler. |
| `JS_MEMORY_RETRY` | The host has freed something, and the engine looks again. If nothing was freed, this is `JS_MEMORY_STOP`. |
| `JS_MEMORY_RAISE` | The host has written a higher value to `*limit`, or `0` for none. |

The function may free memory with `js_free_rt()` and memory of the host. It may not run JavaScript or free values, because the engine can be in the middle of an operation. The runtime can be used again after the script has ended.

### JS_SetLargeStore {#JS_SetLargeStore}

```c
typedef struct JSLargeStore {
    int (*put)(void *opaque, const void *data, size_t size, uint64_t *id);
    int (*get)(void *opaque, uint64_t id, size_t offset, void *data, size_t size);
    void (*drop)(void *opaque, uint64_t id);
    void *opaque;
} JSLargeStore;
int JS_SetLargeStore(JSRuntime *rt, const JSLargeStore *store, size_t min_size);
```

Gives the engine a place outside of its memory for the characters of large strings, for when the memory in use comes near the [target](#JS_SetMemoryTarget). See [A store for large strings](../performance/memory#a-store-for-large-strings-js_setlargestore).

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `store` | The functions of the host. They are copied. `NULL` removes the store. |
| `min_size` | The size in bytes from which on a string may go, at least `4096`. |

| Function | What it does |
|---|---|
| `put` | Keeps a copy of `size` bytes and writes a number to `*id` that it is found by. Returns `0`, or another value when it has no room. |
| `get` | Reads `size` bytes from `offset` on. Returns `0`. If it returns another value, the script ends with an out of memory error. |
| `drop` | The bytes are needed no more. |

Returns `0`, or `-1` when there is no memory for the blocks or the present store has something in it. Set the target first: the size of the blocks follows it. The functions may not call the engine.

::: warning
The engine does not encrypt what it gives to the store. A host that writes it to a disk should do that. A random key that is only in memory is enough.
:::

### JS_SetMaxStackSize {#JS_SetMaxStackSize}

```c
void JS_SetMaxStackSize(JSRuntime *rt, size_t stack_size);
```

Sets how much of the C stack JavaScript may use. Deeper recursion throws an error.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `stack_size` | The size in bytes. `0` turns the check off. |

Without a call to this function the limit follows the real stack of the thread, up to 64 MB and less a margin.

### JS_UpdateStackTop {#JS_UpdateStackTop}

```c
void JS_UpdateStackTop(JSRuntime *rt);
```

Records the current position of the C stack, which the stack overflow check measures from.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

Call it when the runtime moves to another thread, before that thread runs any JavaScript.

### JS_SetInterruptHandler {#JS_SetInterruptHandler}

```c
void JS_SetInterruptHandler(JSRuntime *rt, JSInterruptHandler *cb, void *opaque);
```

Sets a function that is called now and then while JavaScript runs. Use it to stop a script that takes too long.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `cb` | The function, or `NULL` to remove it. |
| `opaque` | Passed to the callback unchanged. |

### JSInterruptHandler {#JSInterruptHandler}

```c
typedef int JSInterruptHandler(JSContext *ctx, void *opaque);
```

Decides whether the running script goes on.

| Parameter | Description |
|---|---|
| `ctx` | The context that is running. |
| `opaque` | The pointer given to [`JS_SetInterruptHandler()`](#JS_SetInterruptHandler). |

**Returns** `0` to go on, any other value to end the script with an error that it cannot catch.

### JS_SetCanBlock {#JS_SetCanBlock}

```c
void JS_SetCanBlock(JSRuntime *rt, bool can_block);
```

Sets whether `Atomics.wait()` may block the thread of this runtime.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `can_block` | `true` to allow it. When it is not allowed, `Atomics.wait()` throws a `TypeError`. |

## Engine settings

### JS_GetVersion {#JS_GetVersion}

```c
const char*JS_GetVersion(void);
```

Returns the version of the engine.

**Returns** A static string such as `"0.18.0"`. Do not free it.

The parts of the version are also there at compile time as `QJS_VERSION_MAJOR`, `QJS_VERSION_MINOR`, `QJS_VERSION_PATCH` and `QJS_VERSION_SUFFIX`.

### JS_SetRandomSource {#JS_SetRandomSource}

```c
void JS_SetRandomSource(
    void (*fill)(void *opaque, void *buf, size_t len),
    void *opaque
);
```

Sets where the engine takes random bytes from. It uses them for the keys of its hash tables and for the start of `Math.random()` in each context.

| Parameter | Description |
|---|---|
| `fill` | Fills `buf` with `len` bytes. It is called on the thread that makes the runtime or context. `NULL` stands for the system's source. |
| `opaque` | Passed to the callback unchanged. |

Call it before the first runtime is made. The hash keys protect a program from input with many colliding names, so use predictable bytes in tests only.

### JS_SetDumpFlags {#JS_SetDumpFlags}

```c
void JS_SetDumpFlags(JSRuntime *rt, uint64_t flags);
```

Sets which debug output the runtime prints.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `flags` | A combination of [`JS_DUMP_*` flags](#JS_DUMP). |

Most of the output is there only in builds with dumps enabled.

### JS_GetDumpFlags {#JS_GetDumpFlags}

```c
uint64_t JS_GetDumpFlags(JSRuntime *rt);
```

Reads the flags set with [`JS_SetDumpFlags()`](#JS_SetDumpFlags).

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The current combination of [`JS_DUMP_*` flags](#JS_DUMP).

### JS_DUMP_* flags {#JS_DUMP}

Flags for [`JS_SetDumpFlags()`](#JS_SetDumpFlags).

| Flag | Output |
|---|---|
| `JS_DUMP_BYTECODE_FINAL` | Final bytecode |
| `JS_DUMP_BYTECODE_PASS2` | Bytecode after pass 2 |
| `JS_DUMP_BYTECODE_PASS1` | Bytecode after pass 1 |
| `JS_DUMP_BYTECODE_HEX` | Bytecode in hexadecimal |
| `JS_DUMP_BYTECODE_PC2LINE` | Line number table |
| `JS_DUMP_BYTECODE_STACK` | How the stack size is computed |
| `JS_DUMP_BYTECODE_STEP` | Each bytecode as it runs |
| `JS_DUMP_READ_OBJECT` | Objects read by [`JS_ReadObject()`](./eval#JS_ReadObject) |
| `JS_DUMP_FREE` | Every object that is freed |
| `JS_DUMP_GC` | Each automatic collection |
| `JS_DUMP_GC_FREE` | Objects freed by the collector |
| `JS_DUMP_MODULE_RESOLVE` | Steps of module resolution |
| `JS_DUMP_PROMISE` | Steps of promises |
| `JS_DUMP_LEAKS` | Leaked objects and strings, in [`JS_FreeRuntime()`](#JS_FreeRuntime) |
| `JS_DUMP_ATOM_LEAKS` | Leaked atoms, in [`JS_FreeRuntime()`](#JS_FreeRuntime) |
| `JS_DUMP_MEM` | Memory usage, in [`JS_FreeRuntime()`](#JS_FreeRuntime) |
| `JS_DUMP_OBJECTS` | Objects, in [`JS_FreeRuntime()`](#JS_FreeRuntime) |
| `JS_DUMP_ATOMS` | Atoms, in [`JS_FreeRuntime()`](#JS_FreeRuntime) |
| `JS_DUMP_SHAPES` | Shapes, in [`JS_FreeRuntime()`](#JS_FreeRuntime) |
| `JS_ABORT_ON_LEAKS` | Aborts when atoms, objects or strings leaked. For tests |

### JS_SetJSONLazyEnabled {#JS_SetJSONLazyEnabled}

```c
void JS_SetJSONLazyEnabled(JSRuntime *rt, bool enabled);
```

Does nothing. `JSON.parse()` always parses the whole text, and the function is kept for compatibility.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `enabled` | Ignored. |
