---
description: Create and read promises, run the job queue and support Atomics.waitAsync.
outline: [2, 3]
---

# Promises and jobs

Reactions of promises run as jobs. The engine queues them, and the host runs them with [`JS_ExecutePendingJob()`](#JS_ExecutePendingJob), usually after each call into JavaScript.

Declared in `quickjs.h`.

## Creating promises

### JS_NewPromiseCapability {#JS_NewPromiseCapability}

```c
JSValue JS_NewPromiseCapability(JSContext *ctx, JSValue *resolving_funcs);
```

Makes a pending promise with the functions that settle it, like `Promise.withResolvers()`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `resolving_funcs` | An array of two values. Receives the resolve function in `[0]` and the reject function in `[1]`. Free both with [`JS_FreeValue()`](./values#JS_FreeValue). |

**Returns** The promise, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

```c
JSValue funcs[2];
JSValue promise = JS_NewPromiseCapability(ctx, funcs);
/* later, when the result is there */
JSValue ret = JS_Call(ctx, funcs[0], JS_UNDEFINED, 1, (JSValueConst *)&result);
JS_FreeValues(ctx, ret, funcs[0], funcs[1]);
```

### JS_NewSettledPromise {#JS_NewSettledPromise}

```c
JSValue JS_NewSettledPromise(JSContext *ctx, bool is_reject, JSValueConst value);
```

Makes a promise that is settled already, like `Promise.resolve()` and `Promise.reject()`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `is_reject` | `true` to reject it. |
| `value` | The value or the reason. |

**Returns** The promise, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_PromiseThen {#JS_PromiseThen}

```c
JSValue JS_PromiseThen(
    JSContext *ctx,
    JSValueConst promise,
    JSValueConst on_fulfilled,
    JSValueConst on_rejected
);
```

Adds reactions to a promise. It does not look up a `then` method, so scripts cannot interfere.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `promise` | The promise. Anything else throws a `TypeError`. |
| `on_fulfilled` | Called with the value, or `JS_UNDEFINED`. |
| `on_rejected` | Called with the reason, or `JS_UNDEFINED`. |

**Returns** A promise for the result of the reaction, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Reading promises

### JS_IsPromise {#JS_IsPromise}

```c
bool JS_IsPromise(JSValueConst val);
```

Checks whether a value is a promise. Other objects with a `then` method do not count.

| Parameter | Description |
|---|---|
| `val` | The value. |

**Returns** `true` for a promise.

### JS_PromiseState {#JS_PromiseState}

```c
JSPromiseStateEnum JS_PromiseState(JSContext *ctx, JSValueConst promise);
```

Returns the state of a promise.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `promise` | The value. |

**Returns** A [`JSPromiseStateEnum`](#JSPromiseStateEnum).

### JSPromiseStateEnum {#JSPromiseStateEnum}

```c
typedef enum JSPromiseStateEnum {
    JS_PROMISE_NOT_A_PROMISE = -1,
    JS_PROMISE_PENDING       =  0,
    JS_PROMISE_FULFILLED,
    JS_PROMISE_REJECTED,
} JSPromiseStateEnum;
```

The states of a promise.

| Value | Description |
|---|---|
| `JS_PROMISE_NOT_A_PROMISE` | The value is no promise. |
| `JS_PROMISE_PENDING` | Not settled yet. |
| `JS_PROMISE_FULFILLED` | Fulfilled with a value. |
| `JS_PROMISE_REJECTED` | Rejected with a reason. |

### JS_PromiseResult {#JS_PromiseResult}

```c
JSValue JS_PromiseResult(JSContext *ctx, JSValueConst promise);
```

Returns the value or the reason of a settled promise.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `promise` | The promise. |

**Returns** The value or reason, or `JS_UNDEFINED` when the promise is pending or `promise` is something else. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_PromiseMarkAsHandled {#JS_PromiseMarkAsHandled}

```c
void JS_PromiseMarkAsHandled(JSContext *ctx, JSValueConst promise);
```

Marks a promise as handled, so that its rejection is not reported.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `promise` | The promise. |

## Watching promises

### JS_SetHostPromiseRejectionTracker {#JS_SetHostPromiseRejectionTracker}

```c
void JS_SetHostPromiseRejectionTracker(
    JSRuntime *rt,
    JSHostPromiseRejectionTracker *cb,
    void *opaque
);
```

Sets a function that hears of rejections nobody handles.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `cb` | The function, or `NULL` to remove it. |
| `opaque` | Passed to the callback unchanged. |

### JSHostPromiseRejectionTracker {#JSHostPromiseRejectionTracker}

```c
typedef void JSHostPromiseRejectionTracker(JSContext *ctx, JSValueConst promise,
                                           JSValueConst reason,
                                           bool is_handled, void *opaque);
```

Called when a promise without a handler is rejected, and again when it gets a handler later. Wait until the jobs have run before you report a rejection.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `promise` | The promise. |
| `reason` | The reason. |
| `is_handled` | `false` for the rejection, `true` when a handler was added later. |
| `opaque` | The pointer given to [`JS_SetHostPromiseRejectionTracker()`](#JS_SetHostPromiseRejectionTracker). |

### JS_SetPromiseHook {#JS_SetPromiseHook}

```c
void JS_SetPromiseHook(JSRuntime *rt, JSPromiseHook promise_hook, void *opaque);
```

Sets a function that hears of each step in the life of every promise. Use it to follow asynchronous work.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `promise_hook` | The function, or `NULL` to remove it. |
| `opaque` | Passed to the callback unchanged. |

### JS_SetDebugPromiseHook {#JS_SetDebugPromiseHook}

```c
void JS_SetDebugPromiseHook(
    JSRuntime *rt,
    JSPromiseHook promise_hook,
    void *opaque
);
```

Sets a second hook, for a debugger. It works beside the one of the host, and hears of rejected promises and of every reaction too.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `promise_hook` | The function, or `NULL` to remove it. |
| `opaque` | Passed to the callback unchanged. |

### JSPromiseHook {#JSPromiseHook}

```c
typedef void JSPromiseHook(JSContext *ctx, JSPromiseHookType type,
                           JSValueConst promise, JSValueConst parent_promise,
                           void *opaque);
```

Called for a step in the life of a promise.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `type` | The step. |
| `promise` | The promise. |
| `parent_promise` | For `JS_PROMISE_HOOK_INIT`, the promise whose `then` made this one, or `JS_UNDEFINED`. |
| `opaque` | The pointer given with the hook. |

### JSPromiseHookType {#JSPromiseHookType}

```c
typedef enum JSPromiseHookType {
    JS_PROMISE_HOOK_INIT,
    JS_PROMISE_HOOK_BEFORE,
    JS_PROMISE_HOOK_AFTER,
    JS_PROMISE_HOOK_RESOLVE,
} JSPromiseHookType;
```

The steps that a [`JSPromiseHook`](#JSPromiseHook) hears of.

| Value | Description |
|---|---|
| `JS_PROMISE_HOOK_INIT` | A promise was made. |
| `JS_PROMISE_HOOK_BEFORE` | A reaction is about to run. |
| `JS_PROMISE_HOOK_AFTER` | A reaction has run. |
| `JS_PROMISE_HOOK_RESOLVE` | A promise was resolved. A hook set with [`JS_SetPromiseHook()`](#JS_SetPromiseHook) does not hear of rejections. |

## Jobs

### JS_ExecutePendingJob {#JS_ExecutePendingJob}

```c
int JS_ExecutePendingJob(JSRuntime *rt, JSContext **pctx);
```

Runs the next job.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `pctx` | Receives the context of the job, which has the exception when it failed, or `NULL` when there was no job. Must not be `NULL`. |

**Returns** `1` when a job ran, `0` when none was waiting, a negative number when the job threw.

```c
JSContext *job_ctx;
int ret;
while ((ret = JS_ExecutePendingJob(rt, &job_ctx)) != 0) {
    if (ret < 0)
        report(job_ctx, JS_GetException(job_ctx));
}
```

### JS_IsJobPending {#JS_IsJobPending}

```c
bool JS_IsJobPending(JSRuntime *rt);
```

Checks whether a job is waiting.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** `true` when there is one.

### JS_GetPendingJobContext {#JS_GetPendingJobContext}

```c
JSContext *JS_GetPendingJobContext(JSRuntime *rt);
```

Returns the context of the next job.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The context, or `NULL` when no job is waiting. No reference is taken.

### JS_EnqueueJob {#JS_EnqueueJob}

```c
int JS_EnqueueJob(
    JSContext *ctx,
    JSJobFunc *job_func,
    int argc,
    JSValueConst *argv
);
```

Adds a job of your own to the queue.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `job_func` | The function to run. |
| `argc` | Number of elements in `argv`. |
| `argv` | The arguments. The job takes its own references. |

**Returns** `0`, or `-1` with an exception.

### JSJobFunc {#JSJobFunc}

```c
typedef JSValue JSJobFunc(JSContext *ctx, int argc, JSValueConst *argv);
```

A job.

| Parameter | Description |
|---|---|
| `ctx` | The context given to [`JS_EnqueueJob()`](#JS_EnqueueJob). |
| `argc` | Number of elements in `argv`. |
| `argv` | The arguments given to [`JS_EnqueueJob()`](#JS_EnqueueJob). Do not free them. |

**Returns** Any value, which is freed, or `JS_EXCEPTION`.

### JS_DropPendingJobs {#JS_DropPendingJobs}

```c
void JS_DropPendingJobs(JSRuntime *rt);
```

Throws all waiting jobs away, without running them. For a program that is ended from outside.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

## Atomics.waitAsync

The engine has no event loop, so the host settles the promises of `Atomics.waitAsync()`.

### JS_SetAsyncWaitWake {#JS_SetAsyncWaitWake}

```c
void JS_SetAsyncWaitWake(JSRuntime *rt, JSAsyncWaitWakeFunc *func, void *opaque);
```

Sets a function that wakes the event loop when a promise can be settled.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `func` | The function, or `NULL` to remove it. The old one is no longer called after this returns. |
| `opaque` | Passed to the callback unchanged. |

It does not hear of what was notified before it was set. Ask [`JS_NextAsyncWait()`](#JS_NextAsyncWait) for that.

### JSAsyncWaitWakeFunc {#JSAsyncWaitWakeFunc}

```c
typedef void JSAsyncWaitWakeFunc(JSRuntime *rt, void *opaque);
```

Wakes the event loop of a runtime. It is called once until the next [`JS_SettleAsyncWaits()`](#JS_SettleAsyncWaits), on any thread.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `opaque` | The pointer given to [`JS_SetAsyncWaitWake()`](#JS_SetAsyncWaitWake). |

A lock of the engine is held. The function must not call the engine, or wait for a thread that does.

### JS_SettleAsyncWaits {#JS_SettleAsyncWaits}

```c
int JS_SettleAsyncWaits(JSRuntime *rt);
```

Settles the promises that were notified or whose time is over. No JavaScript runs, but jobs can be waiting afterwards.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The number of promises that were settled.

### JS_NextAsyncWait {#JS_NextAsyncWait}

```c
int64_t JS_NextAsyncWait(JSRuntime *rt);
```

Returns when [`JS_SettleAsyncWaits()`](#JS_SettleAsyncWaits) has something to do.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The time in nanoseconds. `0` means now, `INT64_MAX` means when one is notified, and `-1` means that nothing waits.
