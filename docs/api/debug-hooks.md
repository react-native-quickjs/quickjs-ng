---
description: Stop a program at statements, exceptions and requests, and react to errors.
outline: [2, 3]
---

# Debugger hooks

These functions are what a debugger is built from. If you want to debug with Chrome DevTools, use the [CDP module](../modules/cdp), which is built on them. [Debugging and profiling](../embedding/debugging) has an overview.

Declared in `quickjs.h`. All pages of this group need `JS_ENABLE_DEBUGGER`, which is on by default. Without it the functions are there, but do nothing or fail.

## Stopping at statements

### JS_SetDebugTraceHandler {#JS_SetDebugTraceHandler}

```c
void JS_SetDebugTraceHandler(JSContext *ctx, JSDebugTraceFunc *cb, void *opaque);
```

Sets a function that is called in front of statements, where it can stop the program.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `cb` | The handler, or `NULL` to remove it. |
| `opaque` | Passed to the callback unchanged. |

Only code that is compiled while a handler is set can stop at each statement, so set it before you evaluate the program. That code is always interpreted. All other code runs at full speed and stops only at `debugger` statements. To add stops to code that is there already, see [`JS_AddDebugStops()`](./debug-scripts#JS_AddDebugStops).

### JSDebugTraceFunc {#JSDebugTraceFunc}

```c
typedef int JSDebugTraceFunc(JSContext *ctx,
                             JSAtom filename,
                             JSAtom funcname,
                             int line,
                             int col,
                             int flags,
                             void *opaque);
```

Called where the program can stop. The program goes on when the function returns, so a debugger waits for its user in here.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `filename` | The name of the file, or `JS_ATOM_NULL`. Take a reference with [`JS_DupAtom()`](./strings#JS_DupAtom) to keep it. |
| `funcname` | The name of the function, or `JS_ATOM_NULL`. Take a reference with [`JS_DupAtom()`](./strings#JS_DupAtom) to keep it. |
| `line` | The line. |
| `col` | The column. |
| `flags` | What comes next, see the [`JS_DEBUG_TRACE_*` flags](#JS_DEBUG_TRACE). |
| `opaque` | The pointer given to [`JS_SetDebugTraceHandler()`](#JS_SetDebugTraceHandler). |

**Returns** `0` to go on. Any other value ends the program with the exception that the handler threw, or with `InternalError: aborted by debugger` when it threw none.

An exception that the handler throws ends the program even when it returns `0`.

### JS_DEBUG_TRACE_* flags {#JS_DEBUG_TRACE}

| Flag | Meaning |
|---|---|
| `0` | A statement comes next |
| `JS_DEBUG_TRACE_DEBUGGER_STMT` | A `debugger` statement |
| `JS_DEBUG_TRACE_CALL` | A call comes next, and its arguments are evaluated |
| `JS_DEBUG_TRACE_RETURN` | The function is about to return |
| `JS_DEBUG_TRACE_SUSPEND` | An `await` or `yield` comes next, and its value is evaluated |

### JS_SetDebugTraceArmed {#JS_SetDebugTraceArmed}

```c
void JS_SetDebugTraceArmed(JSContext *ctx, bool armed);
```

Turns the trace handler off and on again, which is cheap. While it is off, only `debugger` statements call it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `armed` | `true` to turn it on. A handler that was just set is on. |

Any thread may turn it on. Turn it off only on the thread of the runtime.

### JS_GetDebugReturnValue {#JS_GetDebugReturnValue}

```c
JSValue JS_GetDebugReturnValue(JSContext *ctx);
```

Returns what a function is about to return. Call it in a trace handler that was called with `JS_DEBUG_TRACE_RETURN`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** The value, or `JS_UNINITIALIZED` when it is not known. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_SetDebugReturnValue {#JS_SetDebugReturnValue}

```c
bool JS_SetDebugReturnValue(JSContext *ctx, JSValue value);
```

Makes a function return something else. Call it in a trace handler that was called with `JS_DEBUG_TRACE_RETURN`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `value` | The new value. Consumed. |

**Returns** `true`, or `false` where the value cannot be changed.

## Stopping at exceptions

### JS_SetDebugExceptionHandler {#JS_SetDebugExceptionHandler}

```c
void JS_SetDebugExceptionHandler(
    JSContext *ctx,
    JSDebugExceptionFunc *cb,
    void *opaque
);
```

Sets a function that is called where a program throws, before the stack is unwound. It works for all code and costs nothing until something is thrown.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `cb` | The handler, or `NULL` to remove it. |
| `opaque` | Passed to the callback unchanged. |

### JSDebugExceptionFunc {#JSDebugExceptionFunc}

```c
typedef void JSDebugExceptionFunc(JSContext *ctx, JSValueConst exception,
                                  int how, void *opaque);
```

Called for an exception. The functions for [stack frames](./debug-stack) show the stack as it was when it was thrown.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `exception` | The value that was thrown. |
| `how` | A combination of `JS_DEBUG_UNCAUGHT` when no `catch` on the stack takes it, `JS_DEBUG_REJECTION`, and `JS_DEBUG_TO_PROMISE` when it rejects a promise before a `catch` of the callers can take it. |
| `opaque` | The pointer given to [`JS_SetDebugExceptionHandler()`](#JS_SetDebugExceptionHandler). |

An exception is reported once on its way out, and again when the program throws it again. Errors that no `catch` can take are not reported. The handler can run code, and an exception that it leaves behind is dropped.

### JS_GetDebugCatchPath {#JS_GetDebugCatchPath}

```c
int JS_GetDebugCatchPath(JSContext *ctx, int i, JSDebugFrameInfo *info);
```

Lists the functions that an exception passes on its way to the one that takes it. Call it only in a [`JSDebugExceptionFunc`](#JSDebugExceptionFunc), before the handler runs any code.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `i` | The number of the function, from `0`. The running ones come first, from the innermost out. Those that wait for a rejected promise follow, without a line. |
| `info` | Receives the function. |

**Returns** `0`, or `-1` when there is no such function.

### JS_SetDebugErrorHandler {#JS_SetDebugErrorHandler}

```c
void JS_SetDebugErrorHandler(JSContext *ctx, JSDebugErrorFunc *cb, void *opaque);
```

Sets a function that is called when an `Error` gets its stack trace, while the frames are still there.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `cb` | The handler, or `NULL` to remove it. |
| `opaque` | Passed to the callback unchanged. |

### JSDebugErrorFunc {#JSDebugErrorFunc}

```c
typedef void JSDebugErrorFunc(JSContext *ctx, JSValueConst error, int line, int col, void *opaque);
```

Called when an `Error` gets its stack trace.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `error` | The error. |
| `line` | The line of a mistake in a source that was not compiled, else `0`. |
| `col` | The column of that mistake, else `0`. |
| `opaque` | The pointer given to [`JS_SetDebugErrorHandler()`](#JS_SetDebugErrorHandler). |

### JS_SetDebugRunEndHandler {#JS_SetDebugRunEndHandler}

```c
void JS_SetDebugRunEndHandler(JSRuntime *rt, JSDebugRunEndFunc *cb, void *opaque);
```

Sets a function that is called when the host takes an exception with [`JS_GetException()`](./errors#JS_GetException) and no JavaScript runs any more.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `cb` | The handler, or `NULL` to remove it. |
| `opaque` | Passed to the callback unchanged. |

### JSDebugRunEndFunc {#JSDebugRunEndFunc}

```c
typedef void JSDebugRunEndFunc(JSContext *ctx, void *opaque);
```

Called when everything that led to an exception is over.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `opaque` | The pointer given to [`JS_SetDebugRunEndHandler()`](#JS_SetDebugRunEndHandler). |

## Stopping on request

### JS_SetDebugInterruptHandler {#JS_SetDebugInterruptHandler}

```c
void JS_SetDebugInterruptHandler(
    JSRuntime *rt,
    JSDebugInterruptFunc *cb,
    void *opaque
);
```

Sets a function that the running program calls soon after [`JS_RequestDebugInterrupt()`](#JS_RequestDebugInterrupt).

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `cb` | The handler, or `NULL` to remove it. |
| `opaque` | Passed to the callback unchanged. |

### JSDebugInterruptFunc {#JSDebugInterruptFunc}

```c
typedef bool JSDebugInterruptFunc(JSContext *ctx, void *opaque);
```

Called on the thread of the runtime after a request.

| Parameter | Description |
|---|---|
| `ctx` | The context that is running. |
| `opaque` | The pointer given to [`JS_SetDebugInterruptHandler()`](#JS_SetDebugInterruptHandler). |

**Returns** `true` to end the program with an error that it cannot catch, `false` to go on.

### JS_RequestDebugInterrupt {#JS_RequestDebugInterrupt}

```c
void JS_RequestDebugInterrupt(JSRuntime *rt);
```

<Badge type="tip" text="any thread" />

Asks the program to call the interrupt handler. When nothing runs, the handler is called as soon as something does.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

### JS_HurryDebugInterrupt {#JS_HurryDebugInterrupt}

```c
void JS_HurryDebugInterrupt(JSRuntime *rt);
```

Works like [`JS_RequestDebugInterrupt()`](#JS_RequestDebugInterrupt), but the program looks for the request at its next call or loop turn. Call it on the thread of the runtime.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

## Stopping when memory runs out

### JS_SetDebugMemoryHandler {#JS_SetDebugMemoryHandler}

```c
void JS_SetDebugMemoryHandler(JSRuntime *rt, JSDebugMemoryFunc *cb, void *opaque);
```

Sets a function that is asked when the limit of [`JS_SetMemoryLimit()`](./runtime#JS_SetMemoryLimit) is reached.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `cb` | The handler, or `NULL` to remove it. |
| `opaque` | Passed to the callback unchanged. |

### JSDebugMemoryFunc {#JSDebugMemoryFunc}

```c
typedef bool JSDebugMemoryFunc(JSRuntime *rt, void *opaque);
```

Decides whether the program gets more memory, so that it can be stopped and looked at. It is called from inside an allocation, and may only call [`JS_RequestDebugInterrupt()`](#JS_RequestDebugInterrupt) and [`JS_SetDebugTraceArmed()`](#JS_SetDebugTraceArmed).

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `opaque` | The pointer given to [`JS_SetDebugMemoryHandler()`](#JS_SetDebugMemoryHandler). |

**Returns** `true` to double the limit until [`JS_RestoreMemoryLimit()`](#JS_RestoreMemoryLimit), `false` to let the allocation fail.

### JS_RestoreMemoryLimit {#JS_RestoreMemoryLimit}

```c
void JS_RestoreMemoryLimit(JSRuntime *rt);
```

Brings the old memory limit back after a pause. That happens at once, or when the program has freed some of its memory.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
