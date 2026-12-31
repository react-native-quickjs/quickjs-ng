---
description: Queues of microtasks, promises that the host settles, and stack frames of errors.
outline: [2, 3]
---

# Jobs, promises and errors

Declared in `quickjs-embed.h`. Needs `-DQJS_EMBED=ON`. See the [rules](./) for safepoints and badges.

## Job queues

### QJSJobQueue {#QJSJobQueue}

```c
typedef struct QJSJobQueue QJSJobQueue;
```

A queue of jobs, such as the reactions of promises. The runtime has one from the start. Wherever a queue is asked for, `NULL` means that one.

### JS_NewJobQueue {#JS_NewJobQueue}

```c
QJSJobQueue *JS_NewJobQueue(JSRuntime *rt);
```

Creates another queue.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The queue, or `NULL` when there is not enough memory. Free it with [`JS_FreeJobQueue()`](#JS_FreeJobQueue).

### JS_FreeJobQueue {#JS_FreeJobQueue}

```c
void JS_FreeJobQueue(JSRuntime *rt, QJSJobQueue *q);
```

Frees a queue. Contexts that use it go back to the queue of the runtime.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `q` | The queue. `NULL` is ignored. |

### JS_SetContextJobQueue {#JS_SetContextJobQueue}

```c
void JS_SetContextJobQueue(JSContext *ctx, QJSJobQueue *q);
```

Chooses the queue for the jobs of a context.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `q` | The queue. |

### JS_EnqueueFunction {#JS_EnqueueFunction}

```c
int JS_EnqueueFunction(JSContext *ctx, QJSJobQueue *q, JSValueConst func);
```

Adds a call of a JavaScript function to a queue. It is called without arguments, in its own context.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `q` | The queue. |
| `func` | The function. |

**Returns** `0`, or `-1` with an exception.

### JS_EnqueueCallback {#JS_EnqueueCallback}

```c
int JS_EnqueueCallback(
    JSContext *ctx,
    QJSJobQueue *q,
    void (*cb)(void *),
    void *opaque
);
```

Adds a call of a C function to a queue.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `q` | The queue. |
| `cb` | The function. |
| `opaque` | Passed to the callback unchanged. |

**Returns** `0`, or `-1` with an exception.

### JS_RunJobs {#JS_RunJobs}

```c
int JS_RunJobs(JSRuntime *rt, QJSJobQueue *q, QJSJobErrorHook *hook, void *opaque);
```

<Badge type="warning" text="runs user code" />

Runs jobs until the queue is empty, also those that are added meanwhile.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `q` | The queue. |
| `hook` | Called for each exception that a job throws. Jobs of promises throw none. |
| `opaque` | Passed to the callback unchanged. |

**Returns** `0`, or `-1` when the program was terminated. The queue is cleared then.

### QJSJobErrorHook {#QJSJobErrorHook}

```c
typedef void QJSJobErrorHook(JSContext *ctx, JSValue error, void *opaque);
```

Takes an exception that a job threw.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `error` | The exception. You own it, so free it with [`JS_FreeValue()`](../values#JS_FreeValue). |
| `opaque` | The pointer given to [`JS_RunJobs()`](#JS_RunJobs). |

## Continuation data

### JS_GetContinuationData {#JS_GetContinuationData}

```c
JSValueConst JS_GetContinuationData(JSRuntime *rt);
```

Returns the value that goes along with promises. Each job of a promise runs with the one that was set when its reaction was made, as with `AsyncLocalStorage` in Node.js.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The value, `undefined` at first. It is borrowed, so do not free it.

### JS_SetContinuationData {#JS_SetContinuationData}

```c
void JS_SetContinuationData(JSRuntime *rt, JSValue v);
```

Sets the value that goes along with promises.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `v` | The value. Consumed. |

## Promises

### JS_NewPendingPromise {#JS_NewPendingPromise}

```c
JSValue JS_NewPendingPromise(JSContext *ctx);
```

Creates a promise that the host settles with [`JS_SettlePromise()`](#JS_SettlePromise).

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** The promise, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_SettlePromise {#JS_SettlePromise}

```c
int JS_SettlePromise(
    JSContext *ctx,
    JSValueConst promise,
    JSValueConst value,
    bool reject
);
```

<Badge type="warning" text="runs user code" />

Resolves or rejects a promise. Nothing happens when it is settled or follows another promise already.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `promise` | The promise. |
| `value` | The value or the reason. |
| `reject` | `true` to reject it, `false` to resolve it. |

**Returns** `0`, or `-1` with an exception, as when `promise` is no promise.

### JS_SetContextPromiseHooks {#JS_SetContextPromiseHooks}

```c
void JS_SetContextPromiseHooks(JSContext *ctx, JSValueConst hooks[4]);
```

Sets JavaScript functions that are told what happens to promises of a context.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `hooks` | Four functions, for `init`, `before`, `after` and `resolve`. Use `JS_UNDEFINED` for those you do not need. |

### JS_SetPromiseRejectHook {#JS_SetPromiseRejectHook}

```c
void JS_SetPromiseRejectHook(JSRuntime *rt, QJSRejectHook *hook, void *opaque);
```

Sets a function that hears of promises that are rejected without a handler, and of ones that are settled twice.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `hook` | The function, or `NULL` to remove it. |
| `opaque` | Passed to the callback unchanged. |

### QJSRejectHook {#QJSRejectHook}

```c
typedef void QJSRejectHook(JSContext *ctx, JSValueConst promise,
                           QJSPromiseEvent event, JSValueConst value,
                           void *opaque);
```

Called for a [`QJSPromiseEvent`](#QJSPromiseEvent).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `promise` | The promise. |
| `event` | What happened. |
| `value` | The value or the reason. |
| `opaque` | The pointer given to [`JS_SetPromiseRejectHook()`](#JS_SetPromiseRejectHook). |

### QJSPromiseEvent {#QJSPromiseEvent}

```c
typedef enum QJSPromiseEvent {
    QJS_REJECT_WITH_NO_HANDLER = 0,
    QJS_HANDLER_ADDED_AFTER_REJECT = 1,
    QJS_REJECT_AFTER_RESOLVED = 2,
    QJS_RESOLVE_AFTER_RESOLVED = 3,
} QJSPromiseEvent;
```

What a [`QJSRejectHook`](#QJSRejectHook) is told of.

| Value | Description |
|---|---|
| `QJS_REJECT_WITH_NO_HANDLER` | The promise was rejected and nothing handles it. |
| `QJS_HANDLER_ADDED_AFTER_REJECT` | Something handles it now. |
| `QJS_REJECT_AFTER_RESOLVED` | It was rejected after it had been resolved. |
| `QJS_RESOLVE_AFTER_RESOLVED` | It was resolved again. |

## Stack frames

### QJSFrame {#QJSFrame}

```c
typedef struct QJSFrame {
    JSValue function_name, script_name, source_url;
    int script_id;
    int line, column;
    bool is_eval, is_constructor, is_wasm, is_user_code, is_native, is_async;
} QJSFrame;
```

A stack frame. The three values are owned by the list.

| Field | Description |
|---|---|
| `function_name` | The name of the function, or `JS_UNDEFINED`. |
| `script_name` | The name of the script, or `JS_UNDEFINED`. |
| `source_url` | The name from a `sourceURL` comment, or `JS_UNDEFINED`. |
| `script_id` | The number of the script. |
| `line` | The line from 1, or `0` when it is not known. `column` is the column. |
| `is_eval` | Whether it is the text of an `eval()`. |
| `is_constructor` | Whether it was called with `new`. |
| `is_wasm` | Whether it is a WebAssembly function. |
| `is_user_code` | Whether it is code of the program. |
| `is_native` | Whether it is a native function. |
| `is_async` | Whether it is an async function that waits for the ones above it. |

### JS_CaptureFrames {#JS_CaptureFrames}

```c
int JS_CaptureFrames(JSContext *ctx, int max, QJSFrame **out);
```

Returns the current stack.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `max` | The most frames to return. |
| `out` | Receives the list. Free it with [`JS_FreeFrames()`](#JS_FreeFrames). |

**Returns** The number of frames, or `-1` with an exception.

### JS_GetErrorFrames {#JS_GetErrorFrames}

```c
int JS_GetErrorFrames(JSContext *ctx, JSValueConst error, QJSFrame **out);
```

Returns the stack that was kept when an error was made.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `error` | The error. |
| `out` | Receives the list. Free it with [`JS_FreeFrames()`](#JS_FreeFrames). |

**Returns** The number of frames, `0` when there are none, or `-1` with an exception.

### JS_FreeFrames {#JS_FreeFrames}

```c
void JS_FreeFrames(JSContext *ctx, QJSFrame *frames, int n);
```

Frees a list from [`JS_CaptureFrames()`](#JS_CaptureFrames) or [`JS_GetErrorFrames()`](#JS_GetErrorFrames).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `frames` | The list. |
| `n` | The number of frames. |

## Stack traces

### JS_CaptureStackTrace {#JS_CaptureStackTrace}

```c
int JS_CaptureStackTrace(JSContext *ctx, JSValueConst obj);
```

<Badge type="warning" text="runs user code" />

Gives an object a `stack` property, like `Error.captureStackTrace()`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |

**Returns** `0`, or `-1` with an exception.

### JS_SetStackTraceLimit {#JS_SetStackTraceLimit}

```c
void JS_SetStackTraceLimit(JSContext *ctx, int limit);
```

Sets how many frames errors of a context keep.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `limit` | The number of frames. |

### JS_SetPrepareStackHook {#JS_SetPrepareStackHook}

```c
void JS_SetPrepareStackHook(JSRuntime *rt, QJSPrepareStackHook *hook, void *opaque);
```

Sets a function that makes the value of `error.stack`.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `hook` | The function, or `NULL` to remove it. |
| `opaque` | Passed to the callback unchanged. |

### QJSPrepareStackHook {#QJSPrepareStackHook}

```c
typedef JSValue QJSPrepareStackHook(JSContext *ctx, JSValueConst error,
                                    JSValueConst sites, void *opaque);
```

Makes the value of `error.stack`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `error` | The error. |
| `sites` | An array of `CallSite` objects. |
| `opaque` | The pointer given to [`JS_SetPrepareStackHook()`](#JS_SetPrepareStackHook). |

**Returns** The value, which the engine takes over, or `JS_EXCEPTION`.

### JS_GetThrowPlace {#JS_GetThrowPlace}

```c
bool JS_GetThrowPlace(JSContext *ctx, JSValueConst error, QJSPlace *out);
```

Finds where a value was thrown, also after [`JS_GetException()`](../errors#JS_GetException) took it. For errors the place is kept with the object. For other values only the last one thrown is remembered.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `error` | The value. |
| `out` | Receives the place. Free its `source_line` with [`JS_FreeValue()`](../values#JS_FreeValue). |

**Returns** `true`, or `false` when it is not known. `out` is unchanged then.

### QJSPlace {#QJSPlace}

```c
typedef struct QJSPlace {
    QJSScriptInfo script;
    int line;
    int start_column, end_column;
    JSValue source_line;
} QJSPlace;
```

Where something was thrown.

| Field | Description |
|---|---|
| `script` | The script. |
| `line` | The line from 1, or `0` when it is not known. |
| `start_column` | The first column, from 0. |
| `end_column` | The end column, from 0. |
| `source_line` | The text of the line, or `JS_UNDEFINED`. You own it. |
