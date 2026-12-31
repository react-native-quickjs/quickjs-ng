---
description: Share memory between C and JavaScript with ArrayBuffer, typed arrays and SharedArrayBuffer.
outline: [2, 3]
---

# Buffers and typed arrays

Declared in `quickjs.h`.

A pointer into a buffer is good only until JavaScript runs again, as a script can resize, transfer or detach the buffer. Read the pointer anew after each call into JavaScript.

## ArrayBuffer

### JS_NewArrayBuffer {#JS_NewArrayBuffer}

```c
JSValue JS_NewArrayBuffer(
    JSContext *ctx,
    uint8_t *buf,
    size_t len,
    size_t max_len,
    JSReallocArrayBufferDataFunc *realloc_func,
    void *opaque,
    bool is_shared
);
```

Makes an `ArrayBuffer` or `SharedArrayBuffer` over memory of your own, without copying it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buf` | The memory. |
| `len` | The length in bytes. |
| `max_len` | `0` for a fixed length. Any other value makes the buffer resizable up to that many bytes. |
| `realloc_func` | Resizes and frees the memory. `NULL` when the engine must not manage it. The buffer can then not be resized, and the memory has to outlive it. |
| `opaque` | Passed to `realloc_func`. |
| `is_shared` | `true` for a `SharedArrayBuffer`. |

**Returns** The buffer, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

A resizable `ArrayBuffer` needs `realloc_func`. A `SharedArrayBuffer` never moves, so `buf` has to be at least `max_len` bytes large.

### JSReallocArrayBufferDataFunc {#JSReallocArrayBufferDataFunc}

```c
typedef void *JSReallocArrayBufferDataFunc(JSRuntime *rt, void *opaque,
                                           void *ptr, size_t size);
```

Manages the memory of a buffer made with [`JS_NewArrayBuffer()`](#JS_NewArrayBuffer) or [`JS_NewUint8Array()`](#JS_NewUint8Array).

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `opaque` | The pointer given when the buffer was made. |
| `ptr` | The memory. |
| `size` | The new size in bytes, or `0` to free the memory. |

**Returns** `NULL` when `size` is `0`. Otherwise the resized block, or `NULL` when that is not possible. `ptr` has to stay valid then.

### JS_NewArrayBufferCopy {#JS_NewArrayBufferCopy}

```c
JSValue JS_NewArrayBufferCopy(JSContext *ctx, const uint8_t *buf, size_t len);
```

Makes an `ArrayBuffer` with a copy of your data.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buf` | The data. |
| `len` | The length in bytes. |

**Returns** The buffer, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetArrayBuffer {#JS_GetArrayBuffer}

```c
uint8_t *JS_GetArrayBuffer(JSContext *ctx, size_t *psize, JSValueConst obj);
```

Returns the memory of a buffer.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `psize` | Receives the length in bytes, or `0` on failure. Must not be `NULL`. |
| `obj` | An `ArrayBuffer` or `SharedArrayBuffer`. |

**Returns** The memory, which belongs to the buffer, or `NULL` with an exception when `obj` is no buffer or is detached.

### JS_DetachArrayBuffer {#JS_DetachArrayBuffer}

```c
void JS_DetachArrayBuffer(JSContext *ctx, JSValueConst obj);
```

Detaches an `ArrayBuffer`. Its memory is freed, and scripts see a length of `0`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The buffer. Anything else is ignored. |

### JS_IsArrayBuffer {#JS_IsArrayBuffer}

```c
bool JS_IsArrayBuffer(JSValueConst obj);
```

Checks whether a value is an `ArrayBuffer`.

| Parameter | Description |
|---|---|
| `obj` | The value. |

**Returns** `true` for an `ArrayBuffer`.

### JS_IsImmutableArrayBuffer {#JS_IsImmutableArrayBuffer}

```c
int JS_IsImmutableArrayBuffer(JSValueConst obj);
```

Checks whether an `ArrayBuffer` is immutable.

| Parameter | Description |
|---|---|
| `obj` | The buffer. |

**Returns** `1` when it is, `0` when not, `-1` when `obj` is no `ArrayBuffer`. No exception is thrown.

### JS_SetImmutableArrayBuffer {#JS_SetImmutableArrayBuffer}

```c
int JS_SetImmutableArrayBuffer(JSValueConst obj, bool immutable);
```

Makes an `ArrayBuffer` immutable, or mutable again. Scripts cannot write to an immutable one.

| Parameter | Description |
|---|---|
| `obj` | The buffer. |
| `immutable` | `true` to make it immutable. |

**Returns** `0`, or `-1` when `obj` is no `ArrayBuffer`. No exception is thrown.

## Typed arrays

### JS_NewTypedArray {#JS_NewTypedArray}

```c
JSValue JS_NewTypedArray(
    JSContext *ctx,
    int argc,
    JSValueConst *argv,
    JSTypedArrayEnum array_type
);
```

Makes a typed array of any type, with the arguments that its constructor takes.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `argc` | Number of arguments, `0` to `3`. |
| `argv` | A length, or a buffer with an optional offset and length, or an object to copy the elements from. |
| `array_type` | The type of the elements. |

**Returns** The typed array, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

```c
/* new Float32Array(buffer) */
JSValueConst args[] = { buffer };
JSValue floats = JS_NewTypedArray(ctx, 1, args, JS_TYPED_ARRAY_FLOAT32);
```

### JSTypedArrayEnum {#JSTypedArrayEnum}

```c
typedef enum JSTypedArrayEnum {
    JS_TYPED_ARRAY_UINT8C = 0,
    JS_TYPED_ARRAY_INT8,
    JS_TYPED_ARRAY_UINT8,
    JS_TYPED_ARRAY_INT16,
    JS_TYPED_ARRAY_UINT16,
    JS_TYPED_ARRAY_INT32,
    JS_TYPED_ARRAY_UINT32,
    JS_TYPED_ARRAY_BIG_INT64,
    JS_TYPED_ARRAY_BIG_UINT64,
    JS_TYPED_ARRAY_FLOAT16,
    JS_TYPED_ARRAY_FLOAT32,
    JS_TYPED_ARRAY_FLOAT64,
} JSTypedArrayEnum;
```

The types of typed arrays.

| Value | Description |
|---|---|
| `JS_TYPED_ARRAY_UINT8C` | `Uint8ClampedArray` |
| `JS_TYPED_ARRAY_INT8` | `Int8Array` |
| `JS_TYPED_ARRAY_UINT8` | `Uint8Array` |
| `JS_TYPED_ARRAY_INT16` | `Int16Array` |
| `JS_TYPED_ARRAY_UINT16` | `Uint16Array` |
| `JS_TYPED_ARRAY_INT32` | `Int32Array` |
| `JS_TYPED_ARRAY_UINT32` | `Uint32Array` |
| `JS_TYPED_ARRAY_BIG_INT64` | `BigInt64Array` |
| `JS_TYPED_ARRAY_BIG_UINT64` | `BigUint64Array` |
| `JS_TYPED_ARRAY_FLOAT16` | `Float16Array` |
| `JS_TYPED_ARRAY_FLOAT32` | `Float32Array` |
| `JS_TYPED_ARRAY_FLOAT64` | `Float64Array` |

### JS_GetTypedArrayType {#JS_GetTypedArrayType}

```c
int JS_GetTypedArrayType(JSValueConst obj);
```

Returns the type of a typed array.

| Parameter | Description |
|---|---|
| `obj` | The value. |

**Returns** A [`JSTypedArrayEnum`](#JSTypedArrayEnum), or `-1` when `obj` is no typed array. No exception is thrown.

### JS_GetTypedArrayBuffer {#JS_GetTypedArrayBuffer}

```c
JSValue JS_GetTypedArrayBuffer(
    JSContext *ctx,
    JSValueConst obj,
    size_t *pbyte_offset,
    size_t *pbyte_length,
    size_t *pbytes_per_element
);
```

Returns the buffer behind a typed array and the part of it that the array covers.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The typed array. |
| `pbyte_offset` | Receives where the array starts in the buffer, in bytes. May be `NULL`. |
| `pbyte_length` | Receives the length of the array in bytes. May be `NULL`. |
| `pbytes_per_element` | Receives the size of an element in bytes. May be `NULL`. |

**Returns** The buffer, or `JS_EXCEPTION` when `obj` is no typed array or lies outside of its buffer. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewUint8Array {#JS_NewUint8Array}

```c
JSValue JS_NewUint8Array(
    JSContext *ctx,
    uint8_t *buf,
    size_t len,
    JSReallocArrayBufferDataFunc *realloc_func,
    void *opaque,
    bool is_shared
);
```

Makes a `Uint8Array` over memory of your own, without copying it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buf` | The memory. |
| `len` | The length in bytes. |
| `realloc_func` | Frees the memory, or `NULL` when the engine must not manage it. |
| `opaque` | Passed to `realloc_func`. |
| `is_shared` | `true` to put it on a `SharedArrayBuffer`. |

**Returns** The array, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewUint8ArrayCopy {#JS_NewUint8ArrayCopy}

```c
JSValue JS_NewUint8ArrayCopy(JSContext *ctx, const uint8_t *buf, size_t len);
```

Makes a `Uint8Array` with a copy of your data.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buf` | The data. |
| `len` | The length in bytes. |

**Returns** The array, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetUint8Array {#JS_GetUint8Array}

```c
uint8_t *JS_GetUint8Array(JSContext *ctx, size_t *psize, JSValueConst obj);
```

Returns the memory that a `Uint8Array` covers.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `psize` | Receives the length in bytes, or `0` on failure. Must not be `NULL`. |
| `obj` | A `Uint8Array` or `Uint8ClampedArray`. |

**Returns** The memory, which belongs to the buffer, or `NULL` with an exception when `obj` is something else or lies outside of its buffer.

### JS_IsDataView {#JS_IsDataView}

```c
bool JS_IsDataView(JSValueConst val);
```

Checks whether a value is a `DataView`.

| Parameter | Description |
|---|---|
| `val` | The value. |

**Returns** `true` for a `DataView`.

## Shared memory

### JS_SetSharedArrayBufferFunctions {#JS_SetSharedArrayBufferFunctions}

```c
void JS_SetSharedArrayBufferFunctions(
    JSRuntime *rt,
    const JSSharedArrayBufferFunctions *sf
);
```

Sets how the memory of `SharedArrayBuffer` objects is allocated and counted. Set it when buffers are shared between runtimes, as with workers.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `sf` | The functions. They are copied. |

### JSSharedArrayBufferFunctions {#JSSharedArrayBufferFunctions}

```c
typedef struct {
    void *(*sab_alloc)(void *opaque, size_t size);
    void (*sab_free)(void *opaque, void *ptr);
    void (*sab_dup)(void *opaque, void *ptr);
    void *sab_opaque;
} JSSharedArrayBufferFunctions;
```

The functions given to [`JS_SetSharedArrayBufferFunctions()`](#JS_SetSharedArrayBufferFunctions). The memory is shared between threads, so the count has to be atomic.

| Field | Description |
|---|---|
| `sab_alloc` | Allocates `size` bytes with a count of one. |
| `sab_free` | Gives a count back and frees the memory when none is left. |
| `sab_dup` | Takes another count. |
| `sab_opaque` | Passed to the three functions. |

### JS_DupWasmMemory {#JS_DupWasmMemory}

```c
bool JS_DupWasmMemory(void *ptr);
```

<Badge type="tip" text="any thread" />

Takes a reference to the memory of a shared `WebAssembly.Memory`. [`JSSABTab`](./eval#JSSABTab) can list such memory, which `sab_alloc` did not make.

| Parameter | Description |
|---|---|
| `ptr` | The start of the memory. |

**Returns** `true` when it is such memory, `false` when it is not and nothing was done.

### JS_FreeWasmMemory {#JS_FreeWasmMemory}

```c
bool JS_FreeWasmMemory(void *ptr);
```

<Badge type="tip" text="any thread" />

Gives a reference from [`JS_DupWasmMemory()`](#JS_DupWasmMemory) back.

| Parameter | Description |
|---|---|
| `ptr` | The start of the memory. |

**Returns** `true` when it is such memory, `false` when it is not and nothing was done.
