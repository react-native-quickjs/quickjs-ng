---
description: Functions that are called without a wrapper, fast entries for compiled code, and calls from the host.
outline: [2, 3]
---

# Host functions

A host function gets its arguments right in the slots of the host. It can also have fast entries with plain C types, which compiled code calls directly.

Declared in `quickjs-embed.h`. Needs `-DQJS_EMBED=ON`. See the [rules](./) for safepoints and badges.

## Host functions

### JS_NewHostFunction {#JS_NewHostFunction}

```c
JSValue JS_NewHostFunction(
    JSContext *ctx,
    const QJSHostFn *fn,
    JSValueConst owner,
    JSAtom name,
    int length
);
```

Creates a function. It belongs to `ctx`, and the engine switches to that context for the call. It has no `prototype` property.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `fn` | What the function does. It has to live as long as `owner`. |
| `owner` | An object from [`JS_NewHostData()`](./objects#JS_NewHostData) whose pointer holds `fn`. The function keeps it alive. |
| `name` | The name. |
| `length` | The value of the `length` property. |

**Returns** The function, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### QJSHostFn {#QJSHostFn}

```c
typedef struct QJSHostFn {
    QJSHostCallback *cb;
    JSValue data;
    const QJSFastFn *fast;
    uint32_t n_fast;
    const QJSHostTemplate *receiver;
    const QJSHostTemplate *instance;
    JSValue (*instantiate)(JSContext *ctx, const struct QJSHostFn *fn,
                           JSValueConst new_target);
} QJSHostFn;
```

Describes a host function.

| Field | Description |
|---|---|
| `cb` | The callback. `NULL` does nothing and returns `undefined`. |
| `data` | A value for the callback, counted by the owner. |
| `fast` | Fast entries for compiled code, or `NULL`. |
| `n_fast` | The number of fast entries. |
| `receiver` | The template that `this` must be made from, or `NULL` for any. Another receiver throws `Illegal invocation`. |
| `instance` | The template of the object that `new` makes. `NULL` when the function is no constructor. |
| `instantiate` | Makes the object for `new`, for objects with properties of their own. `NULL` to use [`JS_NewHostObject()`](./objects#JS_NewHostObject) with the prototype of `new.target`. |

### QJSHostCallback {#QJSHostCallback}

```c
typedef void QJSHostCallback(const QJSHostCall *info);
```

The C function behind a host function.

| Parameter | Description |
|---|---|
| `info` | The arguments and where the result goes. |

### QJSHostCall {#QJSHostCall}

```c
typedef struct QJSHostCall {
    JSValue *implicit;
    JSValue *argv;
    uint64_t argc;
    void *host_state;
    JSValue *data;
} QJSHostCall;
```

What a [`QJSHostCallback`](#QJSHostCallback) gets. It is on the C stack, so it is valid only during the call.

| Field | Description |
|---|---|
| `implicit` | Two slots: `[0]` is for the result, `[1]` is `new.target`. |
| `argv` | The arguments. `argv[-1]` is `this`. |
| `argc` | The number of arguments. |
| `host_state` | The [`QJSHostState`](./#QJSHostState). |
| `data` | The `data` of the [`QJSHostFn`](#QJSHostFn). |

## Fast entries

### QJSFastFn {#QJSFastFn}

```c
typedef struct QJSFastFn {
    const void *address;
    uint8_t result;
    uint8_t n_args;
    bool int64_as_bigint;
    const uint8_t *args;
} QJSFastFn;
```

A second way into a function, with C types. Compiled code takes it when the arguments have these types without a conversion. All other calls go to the callback.

| Field | Description |
|---|---|
| `address` | The C function. |
| `result` | The [`QJSFastType`](#QJSFastType) of the result. |
| `n_args` | The number of arguments, with the receiver and the options. At most 34. |
| `int64_as_bigint` | Whether 64-bit integers are BigInts in JavaScript, both as arguments and as the result. |
| `args` | The [`QJSFastType`](#QJSFastType) of each argument. The first is the receiver, a `QJS_FAST_VALUE`. |

A fast entry has to be simple:

- It may not run JavaScript, throw, or make or change objects. It may change bytes of buffers.
- It has to leave `top` of the [`QJSHostState`](./#QJSHostState) as it found it. `native_frame` does not know of the call.
- A pointer as the result becomes a new object as from [`JS_NewHostData()`](./objects#JS_NewHostData) without a prototype, or `null` when it is `NULL`.
- `null` for a pointer and a BigInt that does not fit go to the callback.
- An entry with a value or a string as the result is not used.

### QJSFastType {#QJSFastType}

```c
typedef enum QJSFastType {
    QJS_FAST_VOID, QJS_FAST_BOOL, QJS_FAST_UINT8, QJS_FAST_INT32,
    QJS_FAST_UINT32, QJS_FAST_INT64, QJS_FAST_UINT64, QJS_FAST_FLOAT32,
    QJS_FAST_FLOAT64, QJS_FAST_POINTER, QJS_FAST_VALUE,
    QJS_FAST_ONE_BYTE_STRING,
    QJS_FAST_OPTIONS,
} QJSFastType;
```

The C types of a fast entry.

| Value | Description |
|---|---|
| `QJS_FAST_VOID` | No result. |
| `QJS_FAST_BOOL` | `bool`. |
| `QJS_FAST_UINT8` | `uint8_t`. |
| `QJS_FAST_INT32` | `int32_t`. |
| `QJS_FAST_UINT32` | `uint32_t`. |
| `QJS_FAST_INT64` | `int64_t`. |
| `QJS_FAST_UINT64` | `uint64_t`. |
| `QJS_FAST_FLOAT32` | `float`. |
| `QJS_FAST_FLOAT64` | `double`. |
| `QJS_FAST_POINTER` | `void *`. |
| `QJS_FAST_VALUE` | The address of a [`JSValue`](../values#JSValue), which the entry may not write to. |
| `QJS_FAST_ONE_BYTE_STRING` | The address of a `struct { const char *data; uint32_t length; }`. |
| `QJS_FAST_OPTIONS` | The address of a [`QJSFastOptions`](#QJSFastOptions). Always the last argument. |

### QJSFastOptions {#QJSFastOptions}

```c
typedef struct QJSFastOptions {
    void *host_state;
    JSValue *data;
} QJSFastOptions;
```

What a fast entry gets as its last argument when it asks for `QJS_FAST_OPTIONS`.

| Field | Description |
|---|---|
| `host_state` | The [`QJSHostState`](./#QJSHostState). |
| `data` | The `data` of the [`QJSHostFn`](#QJSHostFn). |

## Calling from the host

### JS_CallFromHost {#JS_CallFromHost}

```c
JSValue JS_CallFromHost(JSContext *ctx, JSValueConst func, int argc, JSValue *argv);
```

<Badge type="warning" text="runs user code" />

Calls a function with arguments that are in the slots of the host.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func` | The function. |
| `argc` | The number of arguments. |
| `argv` | The arguments, in the slots. `argv[-1]` is `this`. The function may write to them. |

**Returns** The result, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_ConstructFromHost {#JS_ConstructFromHost}

```c
JSValue JS_ConstructFromHost(
    JSContext *ctx,
    JSValueConst func,
    JSValueConst new_target,
    int argc,
    JSValue *argv
);
```

<Badge type="warning" text="runs user code" />

Calls a constructor with arguments that are in the slots of the host.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func` | The constructor. |
| `new_target` | The value of `new.target`, usually the same as `func`. |
| `argc` | The number of arguments. |
| `argv` | The arguments, in the slots. The function may write to them. |

**Returns** The new object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).
