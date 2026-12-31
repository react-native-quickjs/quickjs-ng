---
description: Create JavaScript contexts and choose the built-in objects they have.
outline: [2, 3]
---

# Contexts

A [`JSContext`](#JSContext) is a JavaScript realm: a global object with its own `Object`, `Array` and the other built-ins. A runtime can have several contexts, and they can exchange objects.

Declared in `quickjs.h`.

## Lifecycle

### JSContext {#JSContext}

```c
typedef struct JSContext JSContext;
```

A context. Its content is private to the engine.

### JS_NewContext {#JS_NewContext}

```c
JSContext *JS_NewContext(JSRuntime *rt);
```

Creates a context with all standard built-in objects, and `WebAssembly` in builds that have it.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The new context, or `NULL` when there is not enough memory. Free it with [`JS_FreeContext()`](#JS_FreeContext).

### JS_NewContextRaw {#JS_NewContextRaw}

```c
JSContext *JS_NewContextRaw(JSRuntime *rt);
```

Creates a context without built-in objects. Add those you need with the `JS_AddIntrinsic*` functions, which saves memory.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** The new context, or `NULL` when there is not enough memory. Free it with [`JS_FreeContext()`](#JS_FreeContext).

```c
JSContext *ctx = JS_NewContextRaw(rt);
JS_AddIntrinsicBaseObjects(ctx);
JS_AddIntrinsicEval(ctx);
JS_AddIntrinsicJSON(ctx);
```

### JS_DupContext {#JS_DupContext}

```c
JSContext *JS_DupContext(JSContext *ctx);
```

Takes another reference to a context.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `ctx`. Give the reference back with [`JS_FreeContext()`](#JS_FreeContext).

### JS_FreeContext {#JS_FreeContext}

```c
void JS_FreeContext(JSContext *s);
```

Gives back a reference to a context. The context is freed when nothing refers to it any more.

| Parameter | Description |
|---|---|
| `s` | The context. |

## Reading a context

### JS_GetRuntime {#JS_GetRuntime}

```c
JSRuntime *JS_GetRuntime(JSContext *ctx);
```

Returns the runtime that a context belongs to.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** The runtime.

### JS_GetGlobalObject {#JS_GetGlobalObject}

```c
JSValue JS_GetGlobalObject(JSContext *ctx);
```

Returns the global object, `globalThis` in JavaScript.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** The object. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_SetContextOpaque {#JS_SetContextOpaque}

```c
void JS_SetContextOpaque(JSContext *ctx, void *opaque);
```

Stores a pointer of the host in the context.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `opaque` | Any pointer. The engine does not look at it or free it. |

### JS_GetContextOpaque {#JS_GetContextOpaque}

```c
void *JS_GetContextOpaque(JSContext *ctx);
```

Reads the pointer stored with [`JS_SetContextOpaque()`](#JS_SetContextOpaque).

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** The pointer, or `NULL` when none was set.

### JS_GetFunctionProto {#JS_GetFunctionProto}

```c
JSValue JS_GetFunctionProto(JSContext *ctx);
```

Returns `Function.prototype` of the context.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** The object. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Built-in objects

Each of these functions adds one group of built-ins to a context made with [`JS_NewContextRaw()`](#JS_NewContextRaw). Add the base objects first.

### JS_AddIntrinsicBaseObjects {#JS_AddIntrinsicBaseObjects}

```c
int JS_AddIntrinsicBaseObjects(JSContext *ctx);
```

Adds the core of the language, such as `Object`, `Function`, `Array`, `String`, `Number`, `Boolean`, `Symbol`, `Math`, `Reflect`, the error types, iterators and `BigInt`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

### JS_AddIntrinsicDate {#JS_AddIntrinsicDate}

```c
int JS_AddIntrinsicDate(JSContext *ctx);
```

Adds `Date`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

### JS_AddIntrinsicEval {#JS_AddIntrinsicEval}

```c
int JS_AddIntrinsicEval(JSContext *ctx);
```

Adds the compiler. Without it, [`JS_Eval()`](./eval#JS_Eval), `eval()` and `new Function()` do not work, and only bytecode can run.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

It adds nothing in builds with `QJS_DISABLE_PARSER`.

### JS_AddIntrinsicRegExpCompiler {#JS_AddIntrinsicRegExpCompiler}

```c
void JS_AddIntrinsicRegExpCompiler(JSContext *ctx);
```

Adds the compiler for regular expressions, without the `RegExp` object. [`JS_AddIntrinsicRegExp()`](#JS_AddIntrinsicRegExp) does this too.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

### JS_AddIntrinsicRegExp {#JS_AddIntrinsicRegExp}

```c
int JS_AddIntrinsicRegExp(JSContext *ctx);
```

Adds `RegExp` and its compiler.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

### JS_AddIntrinsicJSON {#JS_AddIntrinsicJSON}

```c
int JS_AddIntrinsicJSON(JSContext *ctx);
```

Adds `JSON`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

### JS_AddIntrinsicProxy {#JS_AddIntrinsicProxy}

```c
int JS_AddIntrinsicProxy(JSContext *ctx);
```

Adds `Proxy`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

### JS_AddIntrinsicMapSet {#JS_AddIntrinsicMapSet}

```c
int JS_AddIntrinsicMapSet(JSContext *ctx);
```

Adds `Map`, `Set`, `WeakMap` and `WeakSet`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

### JS_AddIntrinsicTypedArrays {#JS_AddIntrinsicTypedArrays}

```c
int JS_AddIntrinsicTypedArrays(JSContext *ctx);
```

Adds `ArrayBuffer`, `SharedArrayBuffer`, the typed arrays, `DataView` and `Atomics`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

### JS_AddIntrinsicPromise {#JS_AddIntrinsicPromise}

```c
int JS_AddIntrinsicPromise(JSContext *ctx);
```

Adds `Promise` and what async functions and generators need.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

### JS_AddIntrinsicBigInt {#JS_AddIntrinsicBigInt}

```c
int JS_AddIntrinsicBigInt(JSContext *ctx);
```

Adds `BigInt`. [`JS_AddIntrinsicBaseObjects()`](#JS_AddIntrinsicBaseObjects) already does this.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

### JS_AddIntrinsicWeakRef {#JS_AddIntrinsicWeakRef}

```c
int JS_AddIntrinsicWeakRef(JSContext *ctx);
```

Adds `WeakRef` and `FinalizationRegistry`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

### JS_AddPerformance {#JS_AddPerformance}

```c
int JS_AddPerformance(JSContext *ctx);
```

Adds the `performance` object. Its time starts at this call.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

### JS_AddIntrinsicDOMException {#JS_AddIntrinsicDOMException}

```c
int JS_AddIntrinsicDOMException(JSContext *ctx);
```

Adds `DOMException`, which [`JS_ThrowDOMException()`](./errors#JS_ThrowDOMException) needs.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

### JS_AddIntrinsicAToB {#JS_AddIntrinsicAToB}

```c
int JS_AddIntrinsicAToB(JSContext *ctx);
```

Adds `atob()` and `btoa()`, and `DOMException`, which they throw.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

### JS_AddIntrinsicStructuredClone {#JS_AddIntrinsicStructuredClone}

```c
int JS_AddIntrinsicStructuredClone(JSContext *ctx);
```

Adds `structuredClone()`, together with `DOMException`, `Map` and `Set` when they are missing.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.

### JS_AddIntrinsicWebAssembly <Badge type="warning" text="QJS_WASM" /> {#JS_AddIntrinsicWebAssembly}

```c
int JS_AddIntrinsicWebAssembly(JSContext *ctx);
```

Adds `WebAssembly`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `-1` on failure.
