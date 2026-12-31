---
description: Throw, catch and create JavaScript errors from C.
outline: [2, 3]
---

# Errors and exceptions

A function that fails returns `JS_EXCEPTION`, `-1` or `NULL` and leaves the error in the runtime. Either return the failure to your caller, or take the error with [`JS_GetException()`](#JS_GetException).

Declared in `quickjs.h`.

## Handling exceptions

### JS_GetException {#JS_GetException}

```c
JSValue JS_GetException(JSContext *ctx);
```

Takes the pending error, so that nothing is pending any more.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** The error, which can be any value, or `JS_UNINITIALIZED` when nothing was pending. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

```c
JSValue val = JS_Eval(ctx, src, strlen(src), "app.js", JS_EVAL_TYPE_GLOBAL);
if (JS_IsException(val)) {
    JSValue err = JS_GetException(ctx);
    const char *msg = JS_ToCString(ctx, err);
    fprintf(stderr, "%s\n", msg ? msg : "error");
    JS_FreeCString(ctx, msg);
    JS_FreeValue(ctx, err);
}
JS_FreeValue(ctx, val);
```

### JS_HasException {#JS_HasException}

```c
bool JS_HasException(JSContext *ctx);
```

Checks whether an error is pending, without taking it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `true` when there is one.

### JS_Throw {#JS_Throw}

```c
JSValue JS_Throw(JSContext *ctx, JSValue obj);
```

Throws a value. An error that was pending is dropped.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The value to throw. Any value can be thrown. Consumed. |

**Returns** `JS_EXCEPTION`, so that you can write `return JS_Throw(ctx, obj);`.

## Creating errors

These functions make an error object without throwing it. The stack trace is taken at this point.

### JS_NewError {#JS_NewError}

```c
JSValue JS_NewError(JSContext *ctx);
```

Makes an `Error` without a message.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** The error, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewPlainError {#JS_NewPlainError}

```c
JSValue JS_NewPlainError(JSContext *ctx, const char *fmt, ...);
```

Makes an `Error` with a message.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `fmt` | `printf`-style format string for the message, ASCII or UTF-8. |
| `...` | Values for the format string. |

**Returns** The error, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewTypeError {#JS_NewTypeError}

```c
JSValue JS_NewTypeError(JSContext *ctx, const char *fmt, ...);
```

Makes a `TypeError`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `fmt` | `printf`-style format string for the message, ASCII or UTF-8. |
| `...` | Values for the format string. |

**Returns** The error, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewRangeError {#JS_NewRangeError}

```c
JSValue JS_NewRangeError(JSContext *ctx, const char *fmt, ...);
```

Makes a `RangeError`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `fmt` | `printf`-style format string for the message, ASCII or UTF-8. |
| `...` | Values for the format string. |

**Returns** The error, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewReferenceError {#JS_NewReferenceError}

```c
JSValue JS_NewReferenceError(JSContext *ctx, const char *fmt, ...);
```

Makes a `ReferenceError`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `fmt` | `printf`-style format string for the message, ASCII or UTF-8. |
| `...` | Values for the format string. |

**Returns** The error, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewSyntaxError {#JS_NewSyntaxError}

```c
JSValue JS_NewSyntaxError(JSContext *ctx, const char *fmt, ...);
```

Makes a `SyntaxError`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `fmt` | `printf`-style format string for the message, ASCII or UTF-8. |
| `...` | Values for the format string. |

**Returns** The error, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewInternalError {#JS_NewInternalError}

```c
JSValue JS_NewInternalError(JSContext *ctx, const char *fmt, ...);
```

Makes an `InternalError`. A script cannot catch it when it is thrown.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `fmt` | `printf`-style format string for the message, ASCII or UTF-8. |
| `...` | Values for the format string. |

**Returns** The error, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Throwing errors

These functions make an error and throw it. Messages longer than 255 bytes are cut off, or 1023 bytes in builds with `QJS_EMBED`. The same holds for the functions above.

### JS_ThrowPlainError {#JS_ThrowPlainError}

```c
JSValue JS_ThrowPlainError(JSContext *ctx, const char *fmt, ...);
```

Throws an `Error`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `fmt` | `printf`-style format string for the message, ASCII or UTF-8. |
| `...` | Values for the format string. |

**Returns** `JS_EXCEPTION`.

### JS_ThrowTypeError {#JS_ThrowTypeError}

```c
JSValue JS_ThrowTypeError(JSContext *ctx, const char *fmt, ...);
```

Throws a `TypeError`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `fmt` | `printf`-style format string for the message, ASCII or UTF-8. |
| `...` | Values for the format string. |

**Returns** `JS_EXCEPTION`.

```c
if (argc < 1)
    return JS_ThrowTypeError(ctx, "expected %d argument", 1);
```

### JS_ThrowRangeError {#JS_ThrowRangeError}

```c
JSValue JS_ThrowRangeError(JSContext *ctx, const char *fmt, ...);
```

Throws a `RangeError`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `fmt` | `printf`-style format string for the message, ASCII or UTF-8. |
| `...` | Values for the format string. |

**Returns** `JS_EXCEPTION`.

### JS_ThrowReferenceError {#JS_ThrowReferenceError}

```c
JSValue JS_ThrowReferenceError(JSContext *ctx, const char *fmt, ...);
```

Throws a `ReferenceError`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `fmt` | `printf`-style format string for the message, ASCII or UTF-8. |
| `...` | Values for the format string. |

**Returns** `JS_EXCEPTION`.

### JS_ThrowSyntaxError {#JS_ThrowSyntaxError}

```c
JSValue JS_ThrowSyntaxError(JSContext *ctx, const char *fmt, ...);
```

Throws a `SyntaxError`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `fmt` | `printf`-style format string for the message, ASCII or UTF-8. |
| `...` | Values for the format string. |

**Returns** `JS_EXCEPTION`.

### JS_ThrowInternalError {#JS_ThrowInternalError}

```c
JSValue JS_ThrowInternalError(JSContext *ctx, const char *fmt, ...);
```

Throws an `InternalError`, which a script cannot catch. It ends everything up to the host.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `fmt` | `printf`-style format string for the message, ASCII or UTF-8. |
| `...` | Values for the format string. |

**Returns** `JS_EXCEPTION`.

### JS_ThrowDOMException {#JS_ThrowDOMException}

```c
JSValue JS_ThrowDOMException(
    JSContext *ctx,
    const char *name,
    const char *fmt,
    ...
);
```

Throws a `DOMException`. The context needs [`JS_AddIntrinsicDOMException()`](./context#JS_AddIntrinsicDOMException), which [`JS_NewContext()`](./context#JS_NewContext) takes care of.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `name` | The name of the exception, such as `"DataCloneError"`. |
| `fmt` | `printf`-style format string for the message, ASCII or UTF-8. |
| `...` | Values for the format string. |

**Returns** `JS_EXCEPTION`.

### JS_ThrowOutOfMemory {#JS_ThrowOutOfMemory}

```c
JSValue JS_ThrowOutOfMemory(JSContext *ctx);
```

Throws the error for missing memory. It works also when there is none left.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `JS_EXCEPTION`.

## Testing errors

### JS_IsError {#JS_IsError}

```c
bool JS_IsError(JSValueConst val);
```

Checks whether a value is an error object, of any of the error types.

| Parameter | Description |
|---|---|
| `val` | The value. |

**Returns** `true` for an error object.

## Errors that cannot be caught

An uncatchable error passes every `catch` and `finally` of a script until it reaches the host. The engine uses one to end a script that was interrupted.

### JS_IsUncatchableError {#JS_IsUncatchableError}

```c
bool JS_IsUncatchableError(JSValueConst val);
```

Checks whether an error cannot be caught.

| Parameter | Description |
|---|---|
| `val` | The value. |

**Returns** `true` for an error object that is marked as uncatchable.

### JS_SetUncatchableError {#JS_SetUncatchableError}

```c
void JS_SetUncatchableError(JSContext *ctx, JSValueConst val);
```

Marks an error as uncatchable.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The error object. Anything else is ignored. |

### JS_ClearUncatchableError {#JS_ClearUncatchableError}

```c
void JS_ClearUncatchableError(JSContext *ctx, JSValueConst val);
```

Makes an error catchable again.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The error object. Anything else is ignored. |

### JS_ResetUncatchableError {#JS_ResetUncatchableError}

```c
void JS_ResetUncatchableError(JSContext *ctx);
```

Makes the pending error catchable again, without taking it. Call it before you pass the error of an interrupted script on to another script.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
