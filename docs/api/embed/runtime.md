---
description: Global objects from templates, termination from other threads, weak cells and collector hooks.
outline: [2, 3]
---

# Contexts, threads and memory

Declared in `quickjs-embed.h`. Needs `-DQJS_EMBED=ON`. See the [rules](./) for safepoints and badges.

## Contexts

### JS_NewContextWithGlobal {#JS_NewContextWithGlobal}

```c
JSContext *JS_NewContextWithGlobal(JSRuntime *rt, const QJSHostTemplate *t);
```

Creates a context whose global object is made from a template.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `t` | The template, or `NULL` for an ordinary global object. |

**Returns** The context, or `NULL` on failure. Free it with [`JS_FreeContext()`](../context#JS_FreeContext).

When the template has interceptors, code of this context does not cache global variables, so they are slower.

### JS_DetachGlobalObject {#JS_DetachGlobalObject}

```c
int JS_DetachGlobalObject(JSContext *ctx);
```

Takes the global object away from a context, which gets an empty one. Hold the old one first if you want to use it again.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` with an exception.

### JS_NewContextReusingGlobal {#JS_NewContextReusingGlobal}

```c
JSContext *JS_NewContextReusingGlobal(
    JSRuntime *rt,
    const QJSHostTemplate *t,
    JSValueConst global
);
```

Creates a context with a global object that was used before, as a browser does when a window goes to another page. The object loses all its properties and gets the built-in ones of the new context.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `t` | The template that the global object was made from. |
| `global` | The global object, taken from its context with [`JS_DetachGlobalObject()`](#JS_DetachGlobalObject). |

**Returns** The context, or `NULL` on failure, as when the object is still in use or is from another template.

### JS_MarkContext {#JS_MarkContext}

```c
void JS_MarkContext(JSRuntime *rt, JSContext *ctx, JS_MarkFunc *mark_func);
```

Reports a context that a host object holds a reference to. Call it only in a `mark` function.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `ctx` | The context. |
| `mark_func` | The function that was handed to the `mark` function. |

## Other threads

### JS_RequestInterrupt {#JS_RequestInterrupt}

```c
void JS_RequestInterrupt(
    JSRuntime *rt,
    void (*fn)(JSContext *ctx, void *opaque),
    void *opaque
);
```

<Badge type="tip" text="any thread" />

Runs a function on the thread of the runtime as soon as the program checks for it, also while it sleeps in `Atomics.wait()`.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `fn` | The function. |
| `opaque` | Passed to the callback unchanged. |

The request is lost without a notice when there is not enough memory.

### JS_TerminateExecution {#JS_TerminateExecution}

```c
void JS_TerminateExecution(JSRuntime *rt);
```

<Badge type="tip" text="any thread" />

Asks the program to end. It gets an exception that it cannot catch. When nothing runs, the request waits for the next program.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

### JS_IsTerminating {#JS_IsTerminating}

```c
bool JS_IsTerminating(JSRuntime *rt);
```

Checks whether the program is being ended. A request that waits does not count.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** `true` until [`JS_CancelTerminate()`](#JS_CancelTerminate) or [`JS_EndTermination()`](#JS_EndTermination). Until then no JavaScript starts, even when [`JS_GetException()`](../errors#JS_GetException) took the exception.

### JS_CancelTerminate {#JS_CancelTerminate}

```c
void JS_CancelTerminate(JSRuntime *rt);
```

<Badge type="tip" text="any thread" />

Drops a request to end the program. On the thread of the runtime it also ends a termination that is under way and drops its exception.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

### JS_EndTermination {#JS_EndTermination}

```c
void JS_EndTermination(JSRuntime *rt);
```

Ends a termination when no JavaScript is left on the stack, so that new code can run. A request that came in after it began is kept.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

### JS_SetOwnerThread {#JS_SetOwnerThread}

```c
void JS_SetOwnerThread(JSRuntime *rt);
```

Moves the runtime to the calling thread. From then on only this thread may use it.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

## Weak cells

### QJSWeakCell {#QJSWeakCell}

```c
typedef struct QJSWeakCell {
    JSValue value;
    uint64_t host_bits;
    void *fields[2];
    void *engine[2];
} QJSWeakCell;
```

A weak reference to an object or symbol, in the memory of the host.

| Field | Description |
|---|---|
| `value` | The value, not counted. `JS_UNINITIALIZED` once it is dead. |
| `host_bits` | Bits of the host, which the engine leaves alone. |
| `fields` | Fields 0 and 1 of a host object that died. |
| `engine` | Used by the engine. |

### JS_WeakCellInit {#JS_WeakCellInit}

```c
int JS_WeakCellInit(JSContext *ctx, QJSWeakCell *cell, JSValueConst obj);
```

Makes a cell refer to an object or symbol.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `cell` | The cell. It has to stay in place until it is cleared or its value dies. |
| `obj` | The object or symbol. |

**Returns** `0`, or `-1` with a `TypeError` for any other value.

### JS_WeakCellClear {#JS_WeakCellClear}

```c
void JS_WeakCellClear(JSRuntime *rt, QJSWeakCell *cell);
```

Ends a cell. Call it before you free its memory.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `cell` | The cell. |

### JS_SetDeathHook {#JS_SetDeathHook}

```c
void JS_SetDeathHook(JSRuntime *rt, QJSDeathHook *hook);
```

Sets the function that is told when the value of a cell dies.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `hook` | The function, or `NULL` to remove it. |

### QJSDeathHook {#QJSDeathHook}

```c
typedef void QJSDeathHook(JSRuntime *rt, QJSWeakCell *cell);
```

Called once for each cell whose value died. It runs inside a collection, with the same limits as [`QJSHostHooks`](./objects#QJSHostHooks). The engine does not know the cell any more afterwards.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `cell` | The cell. |

## Collector and memory

### JS_SetGCHooks {#JS_SetGCHooks}

```c
void JS_SetGCHooks(JSRuntime *rt, const QJSGCHooks *hooks);
```

Sets functions that are told of collections and of memory running out.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `hooks` | The functions, which are copied, or `NULL` to remove them. |

### QJSGCHooks {#QJSGCHooks}

```c
typedef struct QJSGCHooks {
    void (*begin)(JSRuntime *rt, void *opaque);
    void (*end)(JSRuntime *rt, void *opaque);
    size_t (*near_limit)(JSRuntime *rt, size_t limit, void *opaque);
    void (*out_of_memory)(JSRuntime *rt, void *opaque);
    void *opaque;
} QJSGCHooks;
```

Functions for [`JS_SetGCHooks()`](#JS_SetGCHooks). Each may be `NULL`.

| Field | Description |
|---|---|
| `begin` | Called before a collection that looks for cycles. It may use slots, but not run JavaScript. |
| `end` | Called after it, with the same limits. |
| `near_limit` | Called when the memory limit is reached. It returns the new limit in bytes. The same limit or less means out of memory. |
| `out_of_memory` | Called when there is no more memory. |
| `opaque` | Passed to the functions. |

### JS_AdjustExternalMemory {#JS_AdjustExternalMemory}

```c
int64_t JS_AdjustExternalMemory(JSRuntime *rt, int64_t change);
```

Tells the collector of memory outside of the engine that objects keep alive, so that it runs in time.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `change` | The change in bytes. Negative when memory was freed. |

**Returns** The new total in bytes.

### JS_ReleaseSpareMemory {#JS_ReleaseSpareMemory}

```c
void JS_ReleaseSpareMemory(JSRuntime *rt);
```

Gives free memory back to the system. Call it when no JavaScript is on the stack, and only when the process has grown a lot or comes to rest, because the program has to get the memory again.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

## Jobs and weak references

What a `WeakRef` was made for or asked for stays alive until the current job ends. By default a job ends when the outermost call returns to the host.

### JS_SetHostEndsJobs {#JS_SetHostEndsJobs}

```c
void JS_SetHostEndsJobs(JSRuntime *rt, bool host_ends);
```

Lets the host say when a job ends. That is right for a host whose jobs are several calls followed by the microtasks.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `host_ends` | `true` when only [`JS_EndJob()`](#JS_EndJob) ends a job, `false` for the default. |

::: warning
With `true` you have to call [`JS_EndJob()`](#JS_EndJob) again and again. Otherwise everything that was ever read from a `WeakRef` stays in memory.
:::

### JS_EndJob {#JS_EndJob}

```c
void JS_EndJob(JSRuntime *rt);
```

Ends the current job. It can be called with JavaScript on the stack, and what that holds stays alive.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

## The process

### JS_KeepSignalHandlers {#JS_KeepSignalHandlers}

```c
void JS_KeepSignalHandlers(void);
```

Stops the engine from installing handlers for `SIGSEGV` and `SIGBUS`. Call it before the first runtime is made. The host then has to call [`JS_HandleWasmSignal()`](../wasm#JS_HandleWasmSignal) in its own handlers, see [WebAssembly signals](../../embedding/wasm-signals).

### JS_JITIsRunning {#JS_JITIsRunning}

```c
bool JS_JITIsRunning(JSRuntime *rt, const char **reason);
```

Checks whether the JIT compiles code.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `reason` | Receives a text that says why it does not, or `NULL` when it does. May be `NULL`. |

**Returns** `true` when it does. `false` also in a runtime that uses only code compiled ahead of time.
