---
description: Share the memory of buffers between threads, make views, and pass on WebAssembly modules.
outline: [2, 3]
---

# Buffers and WebAssembly

Declared in `quickjs-embed.h`. Needs `-DQJS_EMBED=ON`. See the [rules](./) for safepoints and badges.

## Stores

### QJSStore {#QJSStore}

```c
typedef struct QJSStore QJSStore;
```

The memory of a buffer. It is counted, and can be shared between buffers, runtimes and threads.

### JS_NewStore {#JS_NewStore}

```c
QJSStore *JS_NewStore(
    void *data,
    size_t len,
    size_t max_len,
    bool shared,
    void (*free_func)(void *data, size_t len, void *opaque),
    void *opaque
);
```

Creates a store for memory that you have.

| Parameter | Description |
|---|---|
| `data` | The memory. |
| `len` | The length in bytes. |
| `max_len` | The most bytes that it can grow to, or `0` for a fixed length. |
| `shared` | `true` for a `SharedArrayBuffer`. |
| `free_func` | Called when the last count is gone, on any thread. May be `NULL`. |
| `opaque` | Passed to the callback unchanged. |

**Returns** The store, or `NULL` when `max_len` is too small or there is not enough memory. Give it back with [`JS_StoreUnref()`](#JS_StoreUnref).

### JS_StoreUnref {#JS_StoreUnref}

```c
void JS_StoreUnref(QJSStore *s);
```

<Badge type="tip" text="any thread" />

Gives a count of a store back.

| Parameter | Description |
|---|---|
| `s` | The store. |

### JS_StoreData {#JS_StoreData}

```c
void *JS_StoreData(const QJSStore *s);
```

<Badge type="tip" text="any thread" />

Returns the memory of a store.

| Parameter | Description |
|---|---|
| `s` | The store. |

**Returns** The address.

### JS_StoreLength {#JS_StoreLength}

```c
size_t JS_StoreLength(const QJSStore *s);
```

<Badge type="tip" text="any thread" />

Returns the length of a store.

| Parameter | Description |
|---|---|
| `s` | The store. |

**Returns** The length in bytes.

### JS_StoreMaxLength {#JS_StoreMaxLength}

```c
size_t JS_StoreMaxLength(const QJSStore *s);
```

<Badge type="tip" text="any thread" />

Returns how long a store can get.

| Parameter | Description |
|---|---|
| `s` | The store. |

**Returns** The length in bytes.

### JS_StoreIsShared {#JS_StoreIsShared}

```c
bool JS_StoreIsShared(const QJSStore *s);
```

<Badge type="tip" text="any thread" />

Checks whether a store is for a `SharedArrayBuffer`.

| Parameter | Description |
|---|---|
| `s` | The store. |

**Returns** `true` when it is.

### JS_StoreIsResizable {#JS_StoreIsResizable}

```c
bool JS_StoreIsResizable(const QJSStore *s);
```

<Badge type="tip" text="any thread" />

Checks whether the length of a store can change.

| Parameter | Description |
|---|---|
| `s` | The store. |

**Returns** `true` when it can.

### JS_NewArrayBufferFromStore {#JS_NewArrayBufferFromStore}

```c
JSValue JS_NewArrayBufferFromStore(JSContext *ctx, QJSStore *s);
```

Creates a buffer that uses a store. The buffer takes a count of its own.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `s` | The store. |

**Returns** The `ArrayBuffer` or `SharedArrayBuffer`, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_GetArrayBufferStore {#JS_GetArrayBufferStore}

```c
QJSStore *JS_GetArrayBufferStore(JSContext *ctx, JSValueConst buffer);
```

Returns the store of a buffer. It works for every buffer.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buffer` | The buffer. |

**Returns** The store with a new count, or `NULL` when the buffer is detached. Give it back with [`JS_StoreUnref()`](#JS_StoreUnref).

If the buffer was made with a `realloc` function by [`JS_NewArrayBuffer()`](../buffers#JS_NewArrayBuffer), give the store back on the thread of the runtime and before the runtime is freed. Other stores can live longer than the runtime.

## Buffers

### JS_GetBufferInfo {#JS_GetBufferInfo}

```c
void JS_GetBufferInfo(JSValueConst buffer, QJSBufferInfo *out);
```

<Badge type="info" text="not a safepoint" />

Describes an `ArrayBuffer` or `SharedArrayBuffer`.

| Parameter | Description |
|---|---|
| `buffer` | The buffer. |
| `out` | Receives the description. |

### QJSBufferInfo {#QJSBufferInfo}

```c
typedef struct QJSBufferInfo {
    uint8_t *data;
    size_t length;
    bool detached, detachable, shared;
} QJSBufferInfo;
```

Describes a buffer.

| Field | Description |
|---|---|
| `data` | The memory. |
| `length` | The length in bytes. |
| `detached` | Whether it is detached. |
| `detachable` | Whether it can be detached. |
| `shared` | Whether it is a `SharedArrayBuffer`. |

### JS_SetDetachKey {#JS_SetDetachKey}

```c
void JS_SetDetachKey(JSContext *ctx, JSValueConst buffer, JSValueConst key);
```

Protects a buffer, so that only who knows the key can detach it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buffer` | The buffer. |
| `key` | The key. Any value. |

### JS_DetachWithKey {#JS_DetachWithKey}

```c
int JS_DetachWithKey(JSContext *ctx, JSValueConst buffer, JSValueConst key);
```

Detaches a buffer.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buffer` | The buffer. |
| `key` | The key, or `JS_UNDEFINED` when none was set. |

**Returns** `0`, or `-1` with a `TypeError` when the key is another one or the buffer cannot be detached.

## Views

### JS_GetViewInfo {#JS_GetViewInfo}

```c
void JS_GetViewInfo(JSValueConst view, QJSViewInfo *out);
```

<Badge type="info" text="not a safepoint" />

Describes a typed array or `DataView`.

| Parameter | Description |
|---|---|
| `view` | The view. |
| `out` | Receives the description. |

### QJSViewInfo {#QJSViewInfo}

```c
typedef struct QJSViewInfo {
    JSValueConst buffer;
    uint8_t *data;
    size_t offset, byte_length;
    int type;
} QJSViewInfo;
```

Describes a view.

| Field | Description |
|---|---|
| `buffer` | The buffer. It is borrowed. |
| `data` | The first byte of the view, or `NULL` when it is out of bounds. |
| `offset` | The offset in the buffer in bytes. |
| `byte_length` | The length in bytes. |
| `type` | A [`JSTypedArrayEnum`](../buffers#JSTypedArrayEnum), or `-1` for a `DataView`. |

### JS_NewTypedArrayView {#JS_NewTypedArrayView}

```c
JSValue JS_NewTypedArrayView(
    JSContext *ctx,
    JSValueConst buffer,
    size_t offset,
    size_t length,
    int type
);
```

Creates a typed array or `DataView` on a buffer.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buffer` | The buffer. |
| `offset` | The offset in bytes. |
| `length` | The length in elements, or in bytes for a `DataView`. |
| `type` | A [`JSTypedArrayEnum`](../buffers#JSTypedArrayEnum), or `-1` for a `DataView`. |

**Returns** The view, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_NewTrackingView {#JS_NewTrackingView}

```c
JSValue JS_NewTrackingView(
    JSContext *ctx,
    JSValueConst buffer,
    size_t offset,
    int type
);
```

Creates a view whose length follows its resizable buffer.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buffer` | The buffer. |
| `offset` | The offset in bytes. |
| `type` | A [`JSTypedArrayEnum`](../buffers#JSTypedArrayEnum), or `-1` for a `DataView`. |

**Returns** The view, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_IsViewLengthTracking {#JS_IsViewLengthTracking}

```c
bool JS_IsViewLengthTracking(JSValueConst view);
```

<Badge type="info" text="not a safepoint" />

Checks whether the length of a view follows its buffer.

| Parameter | Description |
|---|---|
| `view` | The view. |

**Returns** `true` when it does.

## WebAssembly modules

### QJSWasmModule {#QJSWasmModule}

```c
typedef struct QJSWasmModule QJSWasmModule;
```

A compiled WebAssembly module. It is counted, and can be handed to other threads.

### JS_GetWasmModule {#JS_GetWasmModule}

```c
QJSWasmModule *JS_GetWasmModule(JSContext *ctx, JSValueConst obj);
```

Returns the module behind a `WebAssembly.Module` object.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |

**Returns** The module, or `NULL` when `obj` is none. It is borrowed, so take a count with [`JS_WasmModuleRef()`](#JS_WasmModuleRef) to keep it.

### JS_NewWasmModuleObject {#JS_NewWasmModuleObject}

```c
JSValue JS_NewWasmModuleObject(JSContext *ctx, QJSWasmModule *m);
```

Creates a `WebAssembly.Module` object, also in another runtime. The object takes a count of its own.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |

**Returns** The object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_WasmModuleRef {#JS_WasmModuleRef}

```c
QJSWasmModule *JS_WasmModuleRef(QJSWasmModule *m);
```

<Badge type="tip" text="any thread" />

Takes a count of a module.

| Parameter | Description |
|---|---|
| `m` | The module. |

**Returns** The same module.

### JS_WasmModuleUnref {#JS_WasmModuleUnref}

```c
void JS_WasmModuleUnref(QJSWasmModule *m);
```

<Badge type="tip" text="any thread" />

Gives a count of a module back.

| Parameter | Description |
|---|---|
| `m` | The module. |

### JS_WasmModuleBytes {#JS_WasmModuleBytes}

```c
const uint8_t *JS_WasmModuleBytes(QJSWasmModule *m, size_t *len);
```

Returns the bytes that a module was compiled from.

| Parameter | Description |
|---|---|
| `m` | The module. |
| `len` | Receives the length in bytes. |

**Returns** The bytes. They belong to the module.

### JS_SetWasmCodegenHook {#JS_SetWasmCodegenHook}

```c
void JS_SetWasmCodegenHook(
    JSRuntime *rt,
    int (*hook)(JSContext *ctx, void *opaque),
    void *opaque
);
```

Sets a function that decides whether WebAssembly may be compiled.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `hook` | Returns `1` to allow it, `0` to refuse it with the error of the engine, `-1` with an exception. |
| `opaque` | Passed to the callback unchanged. |

## WebAssembly memory

### JS_NewWasmMemoryObject {#JS_NewWasmMemoryObject}

```c
JSValue JS_NewWasmMemoryObject(
    JSContext *ctx,
    QJSStore *s,
    int64_t maximum_pages,
    bool memory64
);
```

Creates a `WebAssembly.Memory` object for a shared memory, such as one from another thread.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `s` | The store of the memory. |
| `maximum_pages` | The maximum that the memory was made with, or `-1` for none. |
| `memory64` | Whether the memory was made with 64-bit addresses. |

**Returns** The object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

The arguments may come from data that you do not trust. A `TypeError` is thrown unless a shared `WebAssembly.Memory` made the store with the same `maximum_pages` and `memory64`.

### JS_GetWasmMemoryInfo {#JS_GetWasmMemoryInfo}

```c
bool JS_GetWasmMemoryInfo(
    JSValueConst memory,
    int64_t *maximum_pages,
    bool *memory64
);
```

<Badge type="info" text="not a safepoint" />

Describes a `WebAssembly.Memory` object.

| Parameter | Description |
|---|---|
| `memory` | The object. |
| `maximum_pages` | Receives the maximum, or `-1` for none. |
| `memory64` | Receives whether it has 64-bit addresses. |

**Returns** `true`, or `false` for any other value.
