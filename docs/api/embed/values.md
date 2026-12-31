---
description: Ask what a value is, define lazy properties, and work with strings, symbols and BigInts directly.
outline: [2, 3]
---

# Values

Declared in `quickjs-embed.h`. Needs `-DQJS_EMBED=ON`. See the [rules](./) for safepoints and badges.

## What a value is

### JS_GetKind {#JS_GetKind}

```c
QJSKind JS_GetKind(JSValueConst v);
```

<Badge type="info" text="not a safepoint" />

Tells what kind of object a value is.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** A [`QJSKind`](#QJSKind).

### QJSKind {#QJSKind}

```c
typedef enum QJSKind {
    QJS_KIND_NONE = 0,
    QJS_KIND_OBJECT,
    QJS_KIND_ARRAY, QJS_KIND_FUNCTION, QJS_KIND_ASYNC_FUNCTION,
    QJS_KIND_GENERATOR_FUNCTION, QJS_KIND_ASYNC_GENERATOR_FUNCTION,
    QJS_KIND_GENERATOR, QJS_KIND_ARGUMENTS, QJS_KIND_ERROR, QJS_KIND_DATE,
    QJS_KIND_REGEXP, QJS_KIND_BOOLEAN, QJS_KIND_NUMBER, QJS_KIND_STRING,
    QJS_KIND_SYMBOL, QJS_KIND_BIGINT, QJS_KIND_MAP, QJS_KIND_SET,
    QJS_KIND_MAP_ITERATOR, QJS_KIND_SET_ITERATOR, QJS_KIND_WEAK_MAP,
    QJS_KIND_WEAK_SET, QJS_KIND_WEAK_REF, QJS_KIND_PROMISE, QJS_KIND_PROXY,
    QJS_KIND_ARRAY_BUFFER, QJS_KIND_SHARED_ARRAY_BUFFER, QJS_KIND_TYPED_ARRAY,
    QJS_KIND_DATA_VIEW, QJS_KIND_MODULE_NAMESPACE, QJS_KIND_WASM_MODULE,
    QJS_KIND_WASM_INSTANCE, QJS_KIND_WASM_MEMORY, QJS_KIND_HOST,
    QJS_KIND_HOST_DATA,
} QJSKind;
```

Kinds of values.

| Value | Description |
|---|---|
| `QJS_KIND_NONE` | Not an object. |
| `QJS_KIND_OBJECT` | An object that is nothing special. |
| `QJS_KIND_ARRAY` | An array. |
| `QJS_KIND_FUNCTION` | A function. |
| `QJS_KIND_ASYNC_FUNCTION` | An async function. |
| `QJS_KIND_GENERATOR_FUNCTION` | A generator function. |
| `QJS_KIND_ASYNC_GENERATOR_FUNCTION` | An async generator function. |
| `QJS_KIND_GENERATOR` | A generator. |
| `QJS_KIND_ARGUMENTS` | An `arguments` object. |
| `QJS_KIND_ERROR` | An error. |
| `QJS_KIND_DATE` | A date. |
| `QJS_KIND_REGEXP` | A regular expression. |
| `QJS_KIND_BOOLEAN` | A `Boolean` object. |
| `QJS_KIND_NUMBER` | A `Number` object. |
| `QJS_KIND_STRING` | A `String` object. |
| `QJS_KIND_SYMBOL` | A `Symbol` object. |
| `QJS_KIND_BIGINT` | A `BigInt` object. |
| `QJS_KIND_MAP` | A `Map`. |
| `QJS_KIND_SET` | A `Set`. |
| `QJS_KIND_MAP_ITERATOR` | An iterator of a `Map`. |
| `QJS_KIND_SET_ITERATOR` | An iterator of a `Set`. |
| `QJS_KIND_WEAK_MAP` | A `WeakMap`. |
| `QJS_KIND_WEAK_SET` | A `WeakSet`. |
| `QJS_KIND_WEAK_REF` | A `WeakRef`. |
| `QJS_KIND_PROMISE` | A promise. |
| `QJS_KIND_PROXY` | A proxy. |
| `QJS_KIND_ARRAY_BUFFER` | An `ArrayBuffer`. |
| `QJS_KIND_SHARED_ARRAY_BUFFER` | A `SharedArrayBuffer`. |
| `QJS_KIND_TYPED_ARRAY` | A typed array. |
| `QJS_KIND_DATA_VIEW` | A `DataView`. |
| `QJS_KIND_MODULE_NAMESPACE` | A module namespace. |
| `QJS_KIND_WASM_MODULE` | A `WebAssembly.Module`. |
| `QJS_KIND_WASM_INSTANCE` | A `WebAssembly.Instance`. |
| `QJS_KIND_WASM_MEMORY` | A `WebAssembly.Memory`. |
| `QJS_KIND_HOST` | An object with internal fields. |
| `QJS_KIND_HOST_DATA` | An object from [`JS_NewHostData()`](./objects#JS_NewHostData). |

### JS_IsDenseArray {#JS_IsDenseArray}

```c
bool JS_IsDenseArray(JSValueConst v);
```

<Badge type="info" text="not a safepoint" />

Checks whether a value is an array with a plain value at each index, so without holes and getters. It says nothing about properties with other names.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` when it is. `false` also for a proxy of an array, and when it would take long to find out.

### JS_GetIdentityHash {#JS_GetIdentityHash}

```c
int JS_GetIdentityHash(JSContext *ctx, JSValueConst v);
```

Returns a number for hash tables of the host.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The value. |

**Returns** A number from 1 to 2<sup>30</sup>−1. It stays the same for the life of an object or symbol, and is the same for strings with the same text.

### JS_GetConstructorName {#JS_GetConstructorName}

```c
JSValue JS_GetConstructorName(JSContext *ctx, JSValueConst obj);
```

Returns the name of the class or function that an object was made with, as far as it is known without running code.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |

**Returns** A string, `"Object"` when the name is not known, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_GetObjectContext {#JS_GetObjectContext}

```c
JSContext *JS_GetObjectContext(JSValueConst obj);
```

<Badge type="info" text="not a safepoint" />

Finds the context whose function made an object.

| Parameter | Description |
|---|---|
| `obj` | The object. |

**Returns** The context, or `NULL` when it is not known. It is borrowed.

### JS_PreviewEntries {#JS_PreviewEntries}

```c
JSValue JS_PreviewEntries(JSContext *ctx, JSValueConst obj, bool *is_key_value);
```

Returns what is in a `Map`, `Set`, `WeakMap` or `WeakSet`, or what is left for an iterator of a `Map` or `Set`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `is_key_value` | Receives whether the array has a key and a value for each entry. |

**Returns** An array, `JS_UNDEFINED` for any other value, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_GetBoundTarget {#JS_GetBoundTarget}

```c
JSValue JS_GetBoundTarget(JSContext *ctx, JSValueConst func);
```

Returns the function that a bound function calls.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func` | The function. |

**Returns** The target, or `JS_UNDEFINED` for any other value. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_GetFunctionPlace {#JS_GetFunctionPlace}

```c
bool JS_GetFunctionPlace(
    JSContext *ctx,
    JSValueConst func,
    int *line,
    int *column,
    int *position
);
```

<Badge type="info" text="not a safepoint" />

Finds where a function starts in its script. The line and column offsets of the script are added.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func` | The function. |
| `line` | Receives the line from 0. |
| `column` | Receives the column from 0. |
| `position` | Receives the position in the source, in UTF-16 units. |

**Returns** `true`, or `false` when the function has no source.

### JS_PromiseHasHandler {#JS_PromiseHasHandler}

```c
bool JS_PromiseHasHandler(JSValueConst promise);
```

<Badge type="info" text="not a safepoint" />

Checks whether something handles a promise, such as `then()` or `await`.

| Parameter | Description |
|---|---|
| `promise` | The promise. |

**Returns** `true` when it is handled.

## Changing an object

### JS_SetImmutablePrototype {#JS_SetImmutablePrototype}

```c
int JS_SetImmutablePrototype(JSContext *ctx, JSValueConst obj);
```

Fixes the prototype of an object. Changing it fails from then on.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |

**Returns** `0`, or `-1` with a `TypeError` for an error object or a proxy.

### JS_RevokeProxy {#JS_RevokeProxy}

```c
int JS_RevokeProxy(JSContext *ctx, JSValueConst proxy);
```

Switches a proxy off, like the `revoke` function of `Proxy.revocable()`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `proxy` | The proxy. |

**Returns** `0`, or `-1` with a `TypeError` when it is no proxy.

## Lazy and native properties

### JS_DefineLazyProperty {#JS_DefineLazyProperty}

```c
int JS_DefineLazyProperty(
    JSContext *ctx,
    JSValueConst obj,
    JSAtom name,
    QJSLazyFunc *make,
    JSValue data,
    void *opaque,
    int flags
);
```

Defines a property whose value is made when it is read for the first time. It then becomes an ordinary property.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `name` | The name. |
| `make` | Makes the value. It is called once. |
| `data` | A value for `make`, which the property keeps alive. Consumed. |
| `opaque` | Passed to the callback unchanged. |
| `flags` | The `JS_PROP_*` flags of the property. |

**Returns** `1` on success, `-1` with an exception, as for a proxy.

### QJSLazyFunc {#QJSLazyFunc}

```c
typedef JSValue QJSLazyFunc(JSContext *ctx, JSValueConst obj, JSAtom name,
                            JSValueConst data, void *opaque);
```

Returns the value of a property, for [`JS_DefineLazyProperty()`](#JS_DefineLazyProperty) and [`JS_DefineNativeDataProperty()`](#JS_DefineNativeDataProperty).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `name` | The name. |
| `data` | The value given with the definition. |
| `opaque` | The pointer given with the definition. |

**Returns** The value, which the engine takes over, or `JS_EXCEPTION`.

### JS_DefineNativeDataProperty {#JS_DefineNativeDataProperty}

```c
int JS_DefineNativeDataProperty(
    JSContext *ctx,
    JSValueConst obj,
    JSAtom name,
    QJSLazyFunc *get,
    QJSDataSetter *set,
    JSValue data,
    void *opaque,
    int flags
);
```

Defines a property that looks like ordinary data to JavaScript, but calls your functions when it is read or written.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `name` | The name. |
| `get` | Called when the property is read. |
| `set` | Called when it is written. With `NULL`, a write turns it into an ordinary property. |
| `data` | A value for the functions, which the property keeps alive. Consumed. |
| `opaque` | Passed to the callback unchanged. |
| `flags` | The `JS_PROP_*` flags of the property. |

**Returns** `1` on success, `-1` with an exception.

Freezing the object or defining the property again changes only what the definition names. The value still comes from `get`, and a value that the definition gives goes to `set`.

### QJSDataSetter {#QJSDataSetter}

```c
typedef int QJSDataSetter(JSContext *ctx, JSValueConst obj, JSAtom name,
                          JSValueConst value, JSValueConst data, void *opaque);
```

Takes the new value of a property from [`JS_DefineNativeDataProperty()`](#JS_DefineNativeDataProperty).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `name` | The name. |
| `value` | The new value. |
| `data` | The value given with the definition. |
| `opaque` | The pointer given with the definition. |

**Returns** `1`, or `-1` with an exception.

## Strings

### JS_StringLength {#JS_StringLength}

```c
uint32_t JS_StringLength(JSValueConst str);
```

<Badge type="info" text="not a safepoint" />

Returns the length of a string.

| Parameter | Description |
|---|---|
| `str` | The string. |

**Returns** The length in UTF-16 units.

### JS_StringIsWide {#JS_StringIsWide}

```c
bool JS_StringIsWide(JSValueConst str);
```

<Badge type="info" text="not a safepoint" />

Checks how a string is stored.

| Parameter | Description |
|---|---|
| `str` | The string. |

**Returns** `true` for 16-bit units, `false` for Latin-1 bytes.

### JS_FlatString {#JS_FlatString}

```c
const void *JS_FlatString(
    JSContext *ctx,
    JSValueConst str,
    uint32_t *len,
    bool *wide
);
```

Gives direct access to the characters of a string. They stay in place while a slot or a count holds the string.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `str` | The string. |
| `len` | Receives the number of characters. |
| `wide` | Receives whether they are `uint16_t` or Latin-1 `uint8_t`. |

**Returns** The characters, or `NULL` when there is not enough memory. Do not free them.

### JS_NewStringLatin1 {#JS_NewStringLatin1}

```c
JSValue JS_NewStringLatin1(JSContext *ctx, const uint8_t *chars, size_t len);
```

Creates a string from Latin-1 text.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `chars` | The characters. |
| `len` | The number of characters. |

**Returns** The string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_NewStringUninitialized {#JS_NewStringUninitialized}

```c
JSValue JS_NewStringUninitialized(
    JSContext *ctx,
    size_t len,
    bool wide,
    void **chars
);
```

Creates a string whose characters you fill in. Do that before the next safepoint.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `len` | The number of characters. |
| `wide` | `true` for `uint16_t`, `false` for Latin-1 `uint8_t`. |
| `chars` | Receives the place for the characters. |

**Returns** The string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_ConcatStrings {#JS_ConcatStrings}

```c
JSValue JS_ConcatStrings(JSContext *ctx, JSValueConst a, JSValueConst b);
```

Joins two strings.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `a` | The first string. |
| `b` | The second string. |

**Returns** The new string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_InternString {#JS_InternString}

```c
JSValue JS_InternString(JSContext *ctx, JSValue str);
```

Returns the one string that stands for a text, so that its atom is found quickly with [`qjs_atom_of()`](#qjs_atom_of). A text that is an array index gives an ordinary string.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `str` | The string. Consumed. |

**Returns** The string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

## Atoms and symbols

### qjs_atom_of {#qjs_atom_of}

```c
static inline JSAtom qjs_atom_of(JSValueConst v);
```

<Badge type="info" text="not a safepoint" />

Returns the atom that a string or symbol is.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** The atom, or `0` when it is none. It is borrowed, so do not free it.

### JS_KeyToAtom {#JS_KeyToAtom}

```c
JSAtom JS_KeyToAtom(JSContext *ctx, JSValueConst key);
```

Returns the atom for any property key: a string, symbol or number.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `key` | The key. |

**Returns** The atom, or `JS_ATOM_NULL` with an exception. Free it with [`JS_FreeAtom()`](../strings#JS_FreeAtom).

### JS_NewSymbolValue {#JS_NewSymbolValue}

```c
JSValue JS_NewSymbolValue(
    JSContext *ctx,
    JSValueConst description,
    bool is_private
);
```

Creates a symbol.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `description` | The description, or `JS_UNDEFINED`. |
| `is_private` | `true` for a private symbol, which JavaScript cannot see among the keys of an object. |

**Returns** The symbol, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_IsPrivateSymbol {#JS_IsPrivateSymbol}

```c
bool JS_IsPrivateSymbol(JSValueConst v);
```

<Badge type="info" text="not a safepoint" />

Checks whether a value is a private symbol.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for a private symbol.

### JS_SymbolFor {#JS_SymbolFor}

```c
JSValue JS_SymbolFor(JSContext *ctx, JSValueConst key);
```

Returns the symbol that `Symbol.for()` gives for a key.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `key` | The key. |

**Returns** The symbol, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_GetSymbolDescription {#JS_GetSymbolDescription}

```c
JSValue JS_GetSymbolDescription(JSContext *ctx, JSValueConst symbol);
```

Returns the description of a symbol.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `symbol` | The symbol. |

**Returns** A string, `JS_UNDEFINED` when it has none, or `JS_EXCEPTION` when `symbol` is no symbol. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_GetWellKnownSymbol {#JS_GetWellKnownSymbol}

```c
JSValue JS_GetWellKnownSymbol(JSContext *ctx, const char *name);
```

Returns a symbol of the language, such as `Symbol.iterator`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `name` | Its name without `Symbol.`, such as `"iterator"` or `"asyncIterator"`. |

**Returns** The symbol, or `JS_UNDEFINED` when there is none with this name. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

## BigInts

### JS_NewBigIntWords {#JS_NewBigIntWords}

```c
JSValue JS_NewBigIntWords(
    JSContext *ctx,
    bool negative,
    int count,
    const uint64_t *words
);
```

Creates a BigInt from its sign and its absolute value.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `negative` | Whether it is negative. |
| `count` | The number of words. |
| `words` | The words, starting with the lowest. |

**Returns** The BigInt, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_BigIntWordCount {#JS_BigIntWordCount}

```c
int JS_BigIntWordCount(JSValueConst v);
```

<Badge type="info" text="not a safepoint" />

Counts the 64-bit words that the absolute value of a BigInt needs.

| Parameter | Description |
|---|---|
| `v` | The BigInt. |

**Returns** The number of words.

### JS_GetBigIntWords {#JS_GetBigIntWords}

```c
void JS_GetBigIntWords(JSValueConst v, bool *negative, int count, uint64_t *words);
```

<Badge type="info" text="not a safepoint" />

Reads the sign and the absolute value of a BigInt.

| Parameter | Description |
|---|---|
| `v` | The BigInt. |
| `negative` | Receives whether it is negative. |
| `count` | How many words fit in `words`. |
| `words` | Receives the words, starting with the lowest. |

### JS_BigIntLow64 {#JS_BigIntLow64}

```c
uint64_t JS_BigIntLow64(JSValueConst v, bool is_signed, bool *lossless);
```

<Badge type="info" text="not a safepoint" />

Returns the lowest 64 bits of a BigInt.

| Parameter | Description |
|---|---|
| `v` | The BigInt. |
| `is_signed` | Whether to look at the bits as a signed number when `lossless` is found out. |
| `lossless` | Receives whether the BigInt fits. May be `NULL`. |

**Returns** The bits.
