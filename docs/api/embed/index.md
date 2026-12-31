---
description: Hold values in slots of your own without counting them, and the rules that all of quickjs-embed.h follows.
outline: [2, 3]
---

# Host state and counts

`quickjs-embed.h` is for hosts that have an object model of their own, such as a layer with the interface of V8 or a browser DOM. [Deep embedding](../../embedding/deep-embedding) explains the ideas. If you only want to call JavaScript from C, `quickjs.h` is enough.

The functions of this group are declared in `quickjs-embed.h` and are there in builds with `-DQJS_EMBED=ON`.

## Rules

Ownership is the same as [everywhere else](../#ownership). Three more things matter here, and entries have a badge for them:

| Badge | Meaning |
|---|---|
| None | The function may allocate, and so is a **safepoint**. At a safepoint the engine may collect, and frees each value that no count, no slot of the host state and no running JavaScript holds. It runs no code of the program, and is called on the thread of the runtime |
| <Badge style="white-space: nowrap" type="info" text="not a safepoint" /> | The function never collects, so values that nothing holds stay valid |
| <Badge style="white-space: nowrap" type="warning" text="runs user code" /> | The function can run code of the program, so anything can have changed afterwards |
| <Badge style="white-space: nowrap" type="tip" text="any thread" /> | The function can be called from any thread |

### QJS_EMBED_VERSION {#QJS_EMBED_VERSION}

The version of this interface, which is `1`.

## The host state

### QJSHostState {#QJSHostState}

```c
typedef struct QJSHostState {
    JSValue *top;
    JSValue *base;
    JSContext *ctx;
    JSValue *ctx_slot;
    void *native_frame;
    JSRuntime *rt;
    JSValue *limit;
} QJSHostState;
```

A piece of memory of the host that it shares with the engine. The slots from `base` up to `top` hold values that are not counted. The engine reads them at each safepoint and keeps those values alive.

| Field | Description |
|---|---|
| `top` | The end of the slots in use. |
| `base` | The first slot. It may change only while the engine is not running. |
| `ctx` | The current context. The engine sets it when it switches. |
| `ctx_slot` | The slot of the current context, as from [`JS_GetContextHostSlot()`](#JS_GetContextHostSlot). The engine sets it. |
| `native_frame` | The address on the C stack of the innermost call from JavaScript into a host function or interceptor, or `NULL`. The engine saves and restores it. |
| `rt` | The runtime. |
| `limit` | The end of the memory for slots. A call that needs more throws a `RangeError`, as for too many nested calls. `NULL` means that it is not checked. |

### JS_SetHostState {#JS_SetHostState}

```c
void JS_SetHostState(JSRuntime *rt, QJSHostState *hs);
```

Gives the runtime your host state. Call it right after [`JS_NewRuntime()`](../runtime#JS_NewRuntime). Without it the runtime uses a small one of its own.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `hs` | The state. It must live longer than the runtime. |

```c
static JSValue slots[4096];
static QJSHostState hs = {
    .base = slots,
    .top = slots,
    .limit = slots + 4096,
};

JSRuntime *rt = JS_NewRuntime();
JS_SetHostState(rt, &hs);
```

### JS_GetHostState {#JS_GetHostState}

```c
QJSHostState *JS_GetHostState(JSRuntime *rt);
```

Returns the host state of a runtime.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The host state.

### JS_GetContextHostSlot {#JS_GetContextHostSlot}

```c
JSValue *JS_GetContextHostSlot(JSContext *ctx);
```

Returns the slot of a context that is there for the host, such as for the object that stands for the context. The collector marks the value in it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** The slot. Its value is counted, so change it with [`JS_SetContextHostValue()`](#JS_SetContextHostValue).

### JS_SetContextHostValue {#JS_SetContextHostValue}

```c
void JS_SetContextHostValue(JSContext *ctx, JSValue v);
```

Changes the value in the slot of a context, and frees the one that was there.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The new value. Consumed. |

## Counts

### qjs_is_counted {#qjs_is_counted}

```c
static inline bool qjs_is_counted(JSValueConst v);
```

<Badge type="info" text="not a safepoint" />

Checks whether a value has counted memory behind it.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for objects, strings, symbols and other values on the heap.

### qjs_dup {#qjs_dup}

```c
static inline JSValue qjs_dup(JSRuntime *rt, JSValueConst v);
```

Takes a count of a value. Do not raise the count in any other way, because the engine has to know of new objects that are counted.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `v` | The value. |

**Returns** The same value, now owned.

### qjs_uncount {#qjs_uncount}

```c
static inline void qjs_uncount(JSRuntime *rt, JSValue v);
```

<Badge type="info" text="not a safepoint" />

Gives a count back without freeing at once. The value stays valid as long as a slot holds it, and otherwise until the next safepoint.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `v` | The value. Consumed. |

### JS_CountReachedZero {#JS_CountReachedZero}

```c
void JS_CountReachedZero(JSRuntime *rt, JSValue v);
```

<Badge type="info" text="not a safepoint" />

Hands over a value whose count has just reached zero. [`qjs_uncount()`](#qjs_uncount) calls it for you.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `v` | The value. Consumed. |
