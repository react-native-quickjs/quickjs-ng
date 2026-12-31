---
description: Show values as a debugger does, and evaluate code without side effects.
outline: [2, 3]
---

# Inspecting values

These functions read the state of the engine. Unless an entry says otherwise, they run no code of the program: no getter and no trap of a proxy.

Declared in `quickjs.h`.

## Describing a value

### JS_GetDebugKind {#JS_GetDebugKind}

```c
JSDebugKind JS_GetDebugKind(JSValueConst v);
```

Tells which kind of object a value is, for kinds that have no function of their own such as [`JS_IsMap()`](./objects#JS_IsMap).

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** A [`JSDebugKind`](#JSDebugKind).

### JSDebugKind {#JSDebugKind}

```c
typedef enum JSDebugKind {
    JS_DEBUG_KIND_NONE,
    JS_DEBUG_KIND_ARGUMENTS, JS_DEBUG_KIND_WRAPPER, JS_DEBUG_KIND_STRING_OBJECT, JS_DEBUG_KIND_COLLECTION_ITERATOR, JS_DEBUG_KIND_GENERATOR,
    JS_DEBUG_KIND_GENERATOR_FUNCTION, JS_DEBUG_KIND_NAMESPACE, JS_DEBUG_KIND_DATAVIEW, JS_DEBUG_KIND_ARRAY_BUFFER
} JSDebugKind;
```

Kinds of objects.

| Value | Description |
|---|---|
| `JS_DEBUG_KIND_NONE` | None of these, or one that has a function of its own. |
| `JS_DEBUG_KIND_ARGUMENTS` | An `arguments` object. |
| `JS_DEBUG_KIND_WRAPPER` | A `Number`, `Boolean`, `Symbol` or `BigInt` object. |
| `JS_DEBUG_KIND_STRING_OBJECT` | A `String` object. |
| `JS_DEBUG_KIND_COLLECTION_ITERATOR` | An iterator of a `Map` or `Set`. |
| `JS_DEBUG_KIND_GENERATOR` | A generator. |
| `JS_DEBUG_KIND_GENERATOR_FUNCTION` | A generator function. |
| `JS_DEBUG_KIND_NAMESPACE` | A module namespace. |
| `JS_DEBUG_KIND_DATAVIEW` | A `DataView`. |
| `JS_DEBUG_KIND_ARRAY_BUFFER` | An `ArrayBuffer` or `SharedArrayBuffer`. |

### JS_GetDebugClassName {#JS_GetDebugClassName}

```c
JSValue JS_GetDebugClassName(JSContext *ctx, JSValueConst v);
```

Returns the name of the function that made an object, as far as its prototypes tell.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The object. |

**Returns** A string, or `JS_UNDEFINED` when `v` is no object. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetDebugFunctionText {#JS_GetDebugFunctionText}

```c
JSValue JS_GetDebugFunctionText(JSContext *ctx, JSValueConst f);
```

Returns the source text of a function.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `f` | The function. |

**Returns** A string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetDebugDateText {#JS_GetDebugDateText}

```c
JSValue JS_GetDebugDateText(JSContext *ctx, JSValueConst date);
```

Returns the text of a date as `toString()` gives it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `date` | The date. |

**Returns** A string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetDebugDateISO {#JS_GetDebugDateISO}

```c
JSValue JS_GetDebugDateISO(JSContext *ctx, JSValueConst date);
```

Returns the text of a date as `toISOString()` gives it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `date` | The date. |

**Returns** A string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetDebugRegExpText {#JS_GetDebugRegExpText}

```c
JSValue JS_GetDebugRegExpText(JSContext *ctx, JSValueConst re);
```

Returns the text of a regular expression, as `/source/flags`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `re` | The regular expression. |

**Returns** A string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetDebugWasmType {#JS_GetDebugWasmType}

```c
JSValue JS_GetDebugWasmType(JSContext *ctx, JSValueConst v);
```

Returns the WebAssembly type of a value that a scope or an evaluation in a WebAssembly frame gave.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The value. |

**Returns** A string, or `JS_UNDEFINED` for any other value. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_ConvertDebugFormat {#JS_ConvertDebugFormat}

```c
JSValue JS_ConvertDebugFormat(JSContext *ctx, JSValueConst v, char specifier);
```

Converts a value as a format specifier of `console.log()` does. For an object it can run code of the program.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The value. |
| `specifier` | `'d'`, `'i'`, `'f'` or `'s'`. |

**Returns** The number or string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Looking inside an object

### JS_GetDebugInternals {#JS_GetDebugInternals}

```c
JSValue JS_GetDebugInternals(JSContext *ctx, JSValueConst v);
```

Returns the internal slots of an object, such as `[[PromiseState]]`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The object. |

**Returns** An array of name, value, name, value and so on, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetDebugPrivates {#JS_GetDebugPrivates}

```c
JSValue JS_GetDebugPrivates(JSContext *ctx, JSValueConst v);
```

Returns the private members of an object.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The object. |

**Returns** An array with four elements for each member, or `JS_EXCEPTION`: the name, the kind (`0` field, `1` method, `2` accessor), the value or getter, and the setter. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetDebugEntries {#JS_GetDebugEntries}

```c
JSValue JS_GetDebugEntries(JSContext *ctx, JSValueConst v, bool *pairs);
```

Returns the entries of a collection, or what is left for its iterator.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The collection or iterator. |
| `pairs` | Receives whether the array has a key and a value for each entry. |

**Returns** An array, `JS_UNDEFINED` when `v` is no collection, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Functions

### JS_IsDebugBuiltin {#JS_IsDebugBuiltin}

```c
bool JS_IsDebugBuiltin(JSValueConst f);
```

Checks whether a function is part of the engine or written in C.

| Parameter | Description |
|---|---|
| `f` | The function. |

**Returns** `true` when it is not from a script.

### JS_GetDebugTarget {#JS_GetDebugTarget}

```c
JSValueConst JS_GetDebugTarget(JSValueConst f);
```

Follows bound functions to the function they call in the end.

| Parameter | Description |
|---|---|
| `f` | The function. |

**Returns** That function, or `f` itself when it is not bound. It is borrowed from `f`, so do not free it.

### JS_GetDebugLocation {#JS_GetDebugLocation}

```c
bool JS_GetDebugLocation(
    JSContext *ctx,
    JSValueConst v,
    uint32_t *script,
    int *line,
    int *col
);
```

Finds where a function is written, or where a generator waits.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The function or generator. |
| `script` | Receives the number of the script. |
| `line` | Receives the line from 1. |
| `col` | Receives the column from 1. |

**Returns** `true`, or `false` when it is not from a script.

## Evaluating without side effects

A debugger can evaluate an expression while the user is still typing it. That must not change the program.

### JS_SetDebugSideEffects {#JS_SetDebugSideEffects}

```c
bool JS_SetDebugSideEffects(JSRuntime *rt, bool allowed);
```

Forbids code to change anything but objects that it made itself, or allows it again. Code that tries ends with an error that it cannot catch.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `allowed` | `false` before the evaluation, `true` after it. |

**Returns** With `false`: whether the check is on now. With `true`: whether something tried to change the program.

### JS_ThrowSideEffect {#JS_ThrowSideEffect}

```c
JSValue JS_ThrowSideEffect(JSContext *ctx);
```

Throws the error that a debugger shows when code tried to change something.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `JS_EXCEPTION`.

### JS_SetDebugQuietFilter {#JS_SetDebugQuietFilter}

```c
void JS_SetDebugQuietFilter(JSRuntime *rt, JSDebugQuietFunc *cb, void *opaque);
```

Sets a function that says which other native functions may be called during such an evaluation. The engine already knows which of its own change nothing.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `cb` | The function, or `NULL` to remove it. |
| `opaque` | Passed to the callback unchanged. |

### JSDebugQuietFunc {#JSDebugQuietFunc}

```c
typedef bool JSDebugQuietFunc(JSContext *ctx, JSValueConst func, void *native, int magic, void *opaque);
```

Decides whether a native function may be called.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func` | The function. |
| `native` | The address of the C function, if `func` was made from one. |
| `magic` | The `magic` number of the function. |
| `opaque` | The pointer given to [`JS_SetDebugQuietFilter()`](#JS_SetDebugQuietFilter). |

**Returns** `true` when it changes nothing.

### JS_SetQuietFunction {#JS_SetQuietFunction}

```c
void JS_SetQuietFunction(JSContext *ctx, JSValueConst func, JSQuietKind kind);
```

Allows a function that a module of the host adds to the language to be called during such an evaluation.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func` | The function. |
| `kind` | What it does. |

### JSQuietKind {#JSQuietKind}

```c
typedef enum JSQuietKind { JS_QUIET_CODE = 1, JS_QUIET_CALL, JS_QUIET_RECEIVER, JS_QUIET_MAKE } JSQuietKind;
```

What a function given to [`JS_SetQuietFunction()`](#JS_SetQuietFunction) does.

| Value | Description |
|---|---|
| `JS_QUIET_CODE` | `func` is a program or a function of it. The functions in there may change what they like, but only such functions may call them. |
| `JS_QUIET_CALL` | The program may call this function, which changes nothing or is one of the above. |
| `JS_QUIET_RECEIVER` | The same, but it changes the object it is called on, which has to be a new one. |
| `JS_QUIET_MAKE` | A native function that makes something late, which stays. |

## Evaluating with more rights

### JS_SetDebugCodegen {#JS_SetDebugCodegen}

```c
void JS_SetDebugCodegen(JSRuntime *rt, bool on);
```

Makes `eval()` and `Function()` work for a debugger even if the host refuses them with [`JS_SetCodegenHook()`](./embed/scripts#JS_SetCodegenHook).

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `on` | `true` before the evaluation, `false` after it. The calls can be nested. |

### JS_SetDebugPrivateNames {#JS_SetDebugPrivateNames}

```c
void JS_SetDebugPrivateNames(JSRuntime *rt, bool allowed);
```

Lets code that is compiled use private names from outside of their class, as in `object.#name`.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `allowed` | `true` before the evaluation, `false` after it. |
