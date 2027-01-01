---
description: Allocate memory, control the garbage collector and measure memory use.
outline: [2, 3]
---

# Memory and garbage collection

Objects are freed as soon as their last reference is gone. The garbage collector looks for the rest: objects that refer to each other in a cycle.

See [Memory and garbage collection](../performance/memory) for how the settings work together. Declared in `quickjs.h`.

## Collecting

### JS_RunGC {#JS_RunGC}

```c
void JS_RunGC(JSRuntime *rt);
```

Runs a full collection of cycles now.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

### JS_RunGCWithoutSiteCaches {#JS_RunGCWithoutSiteCaches}

```c
void JS_RunGCWithoutSiteCaches(JSRuntime *rt);
```

The same, and every place in the code forgets the shapes of the objects it met. Those keep prototypes, and with them the whole context of an object that is gone, for as long as the function lives. Call it after freeing a context whose objects others used. The code learns the shapes again when it runs. Compiled code that knows such an object is thrown away.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

### JS_GetGCThreshold {#JS_GetGCThreshold}

```c
size_t JS_GetGCThreshold(JSRuntime *rt);
```

Reads how much memory may be in use before a collection starts by itself.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The threshold in bytes.

### JS_SetGCThreshold {#JS_SetGCThreshold}

```c
void JS_SetGCThreshold(JSRuntime *rt, size_t gc_threshold);
```

Sets how much memory may be in use before a collection starts by itself. Each collection sets the threshold anew.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `gc_threshold` | The threshold in bytes. `(size_t)-1` turns automatic collections off. |

### JS_GetGCPacingCap {#JS_GetGCPacingCap}

```c
int JS_GetGCPacingCap(JSRuntime *rt);
```

Reads the value set with [`JS_SetGCPacingCap()`](#JS_SetGCPacingCap).

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The current cap, `0` to `8`.

### JS_SetGCMinStep {#JS_SetGCMinStep}

```c
void JS_SetGCMinStep(JSRuntime *rt, size_t bytes);
```

Sets how much a small heap may grow, at least, before the engine looks for garbage in circles again. It is 4 MB unless you call this. Ask for less when your objects hold memory that the engine doesn't see, or when you have many small runtimes. With less than 4 MB, every collection looks at the whole heap. The engine also keeps no more freed memory than this for new objects.

### JS_SetGCPacingCap {#JS_SetGCPacingCap}

```c
void JS_SetGCPacingCap(JSRuntime *rt, int cap);
```

Sets how far the engine may put off collections that find little garbage. Each collection in a row that finds little doubles the memory allowed before the next one, within a fraction of the live heap. One that finds garbage resets it.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `cap` | How many such collections may count. Values outside `0` to `8` are clamped, and `0` keeps the plain rule. |

### JS_SetNursery {#JS_SetNursery}

```c
int JS_SetNursery(JSRuntime *rt, bool on);
```

Turns the nursery on or off. New small objects are made there, and those that die young cost almost nothing. Without it a runtime uses less memory.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `on` | `true` to use a nursery. |

**Returns** `0`, or `-1` when the runtime already has a context. Nothing changes then.

### JS_SetGCBound {#JS_SetGCBound}

```c
void JS_SetGCBound(JSRuntime *rt, bool bounded);
```

Limits the garbage in cycles that may wait. With the bound, a full collection runs when the memory in use passes twice what the last one left, plus 16 MB.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `bounded` | `true` to set the bound. It is off by default, which is faster but lets some programs grow by hundreds of megabytes. |

It can be changed at any time, also from a function that JavaScript called. It does not start a collection that is put off with [`JS_SetGCDeferred()`](#JS_SetGCDeferred).

### JS_IsLiveObject {#JS_IsLiveObject}

```c
bool JS_IsLiveObject(JSRuntime *rt, JSValueConst obj);
```

Checks whether an object can still be used. It is for a host that keeps an object without a reference until its finalizer has run.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `obj` | The object. |

**Returns** Outside a finalizer: `false` when the object is waiting to be freed. In a finalizer: whether the other object still has its data.

## Collecting in pieces

### JS_SetGCPieces {#JS_SetGCPieces}

```c
int JS_SetGCPieces(JSRuntime *rt, int us);
```

Splits collections into short pieces that run between parts of the program, instead of one long stop.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `us` | About how many microseconds each piece takes. `0` turns it off, which is the default. |

**Returns** `0`, or `-1` when `us` is negative or the engine was built without the register VM.

It can be called at any time. With [`JS_SetGCBound()`](#JS_SetGCBound), pieces follow each other without a pause when memory use comes near the bound. Past the bound each takes at least a millisecond, even if `us` is less.

### JS_RunGCPieces {#JS_RunGCPieces}

```c
int JS_RunGCPieces(JSRuntime *rt, int us);
```

Lets the collector work while the program is idle, for example after a frame.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `us` | How many microseconds the host can spare. |

**Returns** The milliseconds after which there is more to do if the program is still idle. `0` means now, and `-1` means that nothing is left.

## Deferring collections

### JS_SetGCDeferred {#JS_SetGCDeferred}

```c
void JS_SetGCDeferred(JSRuntime *rt, bool deferred, size_t limit);
```

Puts off automatic collections, so that the host can run them when the program is idle.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `deferred` | `true` to only note that a collection is due. `false` runs one that is pending, so call it with no JavaScript on the stack. |
| `limit` | Bytes in use past which the engine collects anyway. `0` means four times the threshold that each collection sets. |

```c
JS_SetGCDeferred(rt, true, 0);
for (;;) {
    run_a_task(ctx);
    if (nothing_to_do_now() && JS_HasPendingGC(rt))
        JS_RunPendingGC(rt);
}
```

Objects that are in no cycle are still freed at once.

### JS_HasPendingGC {#JS_HasPendingGC}

```c
bool JS_HasPendingGC(JSRuntime *rt);
```

Checks whether a deferred collection is waiting.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** `true` when [`JS_RunPendingGC()`](#JS_RunPendingGC) has something to do.

### JS_RunPendingGC {#JS_RunPendingGC}

```c
void JS_RunPendingGC(JSRuntime *rt);
```

Runs the collection that was noted, if there is one.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

Call it with no JavaScript on the stack, so not from a function that JavaScript called.

## Marking

### JS_MarkValue {#JS_MarkValue}

```c
void JS_MarkValue(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func);
```

Tells the collector about a value that a native object holds. Call it only from a [`gc_mark`](./classes#JSClassGCMark) function.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `val` | The value that is held. |
| `mark_func` | The function that `gc_mark` was given. |

### JS_MarkFunc {#JS_MarkFunc}

```c
typedef void JS_MarkFunc(JSRuntime *rt, JSGCObjectHeader *gp);
```

The collector's own function, handed to `gc_mark`. Pass it on to [`JS_MarkValue()`](#JS_MarkValue); there is no need to call it.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `gp` | The header of a heap block. |

## Runtime allocator

These functions use the allocator of the runtime and count towards [`JS_SetMemoryLimit()`](./runtime#JS_SetMemoryLimit). They throw nothing. Use the versions that take a context when a script should see the error.

### js_malloc_rt {#js_malloc_rt}

```c
void *js_malloc_rt(JSRuntime *rt, size_t size);
```

Allocates memory.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `size` | The number of bytes. |

**Returns** The block, or `NULL`. Free it with [`js_free_rt()`](#js_free_rt).

### js_calloc_rt {#js_calloc_rt}

```c
void *js_calloc_rt(JSRuntime *rt, size_t count, size_t size);
```

Allocates an array, set to zero.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `count` | The number of elements. |
| `size` | The size of one element in bytes. |

**Returns** The block, or `NULL`. Free it with [`js_free_rt()`](#js_free_rt).

### js_mallocz_rt {#js_mallocz_rt}

```c
void *js_mallocz_rt(JSRuntime *rt, size_t size);
```

Allocates memory, set to zero.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `size` | The number of bytes. |

**Returns** The block, or `NULL`. Free it with [`js_free_rt()`](#js_free_rt).

### js_realloc_rt {#js_realloc_rt}

```c
void *js_realloc_rt(JSRuntime *rt, void *ptr, size_t size);
```

Resizes a block.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `ptr` | The block, or `NULL` to allocate a new one. |
| `size` | The new size in bytes. |

**Returns** The block at its new address, or `NULL`. The old block is still valid then.

### js_free_rt {#js_free_rt}

```c
void js_free_rt(JSRuntime *rt, void *ptr);
```

Frees a block made by one of the allocator functions.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `ptr` | The block. `NULL` is allowed. |

### js_malloc_usable_size_rt {#js_malloc_usable_size_rt}

```c
size_t js_malloc_usable_size_rt(JSRuntime *rt, const void *ptr);
```

Returns how large a block really is, which can be more than was asked for.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `ptr` | The block. |

**Returns** The size in bytes, or `0` when the allocator cannot tell.

## Context allocator

These work like the runtime versions, but throw an out of memory error in `ctx` when they fail.

### js_malloc {#js_malloc}

```c
void *js_malloc(JSContext *ctx, size_t size);
```

Allocates memory.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `size` | The number of bytes. |

**Returns** The block, or `NULL` with an exception. Free it with [`js_free()`](#js_free).

### js_calloc {#js_calloc}

```c
void *js_calloc(JSContext *ctx, size_t count, size_t size);
```

Allocates an array, set to zero.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `count` | The number of elements. |
| `size` | The size of one element in bytes. |

**Returns** The block, or `NULL` with an exception. Free it with [`js_free()`](#js_free).

### js_mallocz {#js_mallocz}

```c
void *js_mallocz(JSContext *ctx, size_t size);
```

Allocates memory, set to zero.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `size` | The number of bytes. |

**Returns** The block, or `NULL` with an exception. Free it with [`js_free()`](#js_free).

### js_realloc {#js_realloc}

```c
void *js_realloc(JSContext *ctx, void *ptr, size_t size);
```

Resizes a block.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `ptr` | The block, or `NULL` to allocate a new one. |
| `size` | The new size in bytes. |

**Returns** The block at its new address, or `NULL` with an exception. The old block is still valid then.

### js_free {#js_free}

```c
void js_free(JSContext *ctx, void *ptr);
```

Frees a block made by one of the allocator functions.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `ptr` | The block. `NULL` is allowed. |

### js_malloc_usable_size {#js_malloc_usable_size}

```c
size_t js_malloc_usable_size(JSContext *ctx, const void *ptr);
```

Returns how large a block really is, which can be more than was asked for.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `ptr` | The block. |

**Returns** The size in bytes, or `0` when the allocator cannot tell.

### js_strdup {#js_strdup}

```c
char *js_strdup(JSContext *ctx, const char *str);
```

Copies a C string.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `str` | The string to copy. |

**Returns** The copy, or `NULL` with an exception. Free it with [`js_free()`](#js_free).

### js_strndup {#js_strndup}

```c
char *js_strndup(JSContext *ctx, const char *s, size_t n);
```

Copies the first `n` bytes of a string and adds a terminating zero.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `s` | The bytes to copy. All `n` of them have to be readable. |
| `n` | The number of bytes. |

**Returns** The copy, or `NULL` with an exception. Free it with [`js_free()`](#js_free).

## Measuring

### JS_GetMallocSize {#JS_GetMallocSize}

```c
size_t JS_GetMallocSize(JSRuntime *rt);
```

Returns how much memory the runtime has allocated.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The number of bytes.

### JS_ComputeMemoryUsage {#JS_ComputeMemoryUsage}

```c
void JS_ComputeMemoryUsage(JSRuntime *rt, JSMemoryUsage *s);
```

Counts what the memory of the runtime is used for. It walks the whole heap, so it is slow for a large program.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `s` | Receives the numbers. |

### JS_DumpMemoryUsage {#JS_DumpMemoryUsage}

```c
void JS_DumpMemoryUsage(FILE *fp, const JSMemoryUsage *s, JSRuntime *rt);
```

Prints a report of memory use.

| Parameter | Description |
|---|---|
| `fp` | The file to write to. |
| `s` | The numbers from [`JS_ComputeMemoryUsage()`](#JS_ComputeMemoryUsage). |
| `rt` | The runtime, for details that `s` does not have. |

### JSMemoryUsage {#JSMemoryUsage}

```c
typedef struct JSMemoryUsage {
    int64_t malloc_size, malloc_limit, memory_used_size;
    int64_t malloc_count;
    int64_t memory_used_count;
    int64_t atom_count, atom_size;
    int64_t str_count, str_size;
    int64_t obj_count, obj_size;
    int64_t prop_count, prop_size;
    int64_t shape_count, shape_size;
    int64_t js_func_count, js_func_size, js_func_code_size;
    int64_t js_func_pc2line_count, js_func_pc2line_size;
    int64_t c_func_count, array_count;
    int64_t fast_array_count, fast_array_elements;
    int64_t binary_object_count, binary_object_size;
    int64_t traced_count, notrace_count;
    int64_t traced_js_object, traced_fnbc, traced_shape, traced_var_ref,
            traced_async, traced_other;
} JSMemoryUsage;
```

Filled by [`JS_ComputeMemoryUsage()`](#JS_ComputeMemoryUsage). A `_count` is a number of things and a `_size` is in bytes.

| Field | Description |
|---|---|
| `malloc_size` | Bytes allocated. |
| `malloc_limit` | The limit set with [`JS_SetMemoryLimit()`](./runtime#JS_SetMemoryLimit). |
| `memory_used_size` | Bytes in use by the things counted below. |
| `malloc_count` | Number of allocated blocks. |
| `memory_used_count` | Number of blocks in use by the things counted below. |
| `atom_count` | Atoms. |
| `str_count` | Strings. |
| `obj_count` | Objects. |
| `prop_count` | Properties. |
| `shape_count` | Shapes, which describe the layout of objects. |
| `js_func_count` | JavaScript functions. |
| `js_func_code_size` | Bytes of bytecode. |
| `js_func_pc2line_count` | Functions with a line number table. |
| `c_func_count` | C functions. |
| `array_count` | Arrays. |
| `fast_array_count` | Arrays stored as a plain list of elements. |
| `fast_array_elements` | Elements in those arrays. |
| `binary_object_count` | `ArrayBuffer` objects and the like. |
| `traced_count` | Things the collector walks. Its parts are in the `traced_*` fields. |
| `notrace_count` | Things the collector does not have to walk. |
