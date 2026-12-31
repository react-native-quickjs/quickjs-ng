---
description: Create JavaScript strings and symbols, read them as C strings, and work with atoms.
outline: [2, 3]
---

# Strings, symbols and atoms

C strings are UTF-8. An atom is a number that stands for a property name. Comparing two names is then comparing two numbers, so keep atoms for names that you use often.

Declared in `quickjs.h`.

## Creating strings

### JS_NewString {#JS_NewString}

```c
static inline JSValue JS_NewString(JSContext *ctx, const char *str);
```

Makes a string from a C string.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `str` | The text in UTF-8, ending with a zero. It is copied. |

**Returns** The string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewStringLen {#JS_NewStringLen}

```c
JSValue JS_NewStringLen(JSContext *ctx, const char *str1, size_t len1);
```

Makes a string from UTF-8 text of a given length. The text may contain zeros.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `str1` | The text in UTF-8. It is copied. |
| `len1` | The length in bytes. |

**Returns** The string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewStringUTF16 {#JS_NewStringUTF16}

```c
JSValue JS_NewStringUTF16(JSContext *ctx, const uint16_t *buf, size_t len);
```

Makes a string from UTF-16 text.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buf` | The text. It is copied, and not checked for being valid UTF-16. |
| `len` | The number of 16-bit units. |

**Returns** The string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewStringExternal {#JS_NewStringExternal}

```c
typedef void JSFreeStringDataFunc(JSRuntime *rt, void *opaque, const char *buf);

JSValue JS_NewStringExternal(
    JSContext *ctx,
    const char *buf,
    size_t len,
    JSFreeStringDataFunc *free_func,
    void *opaque
);
```

Makes a string whose text stays in memory of your own, for example a mapped file. The engine does not copy it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buf` | The text in Latin-1: one byte for each character. No zero has to follow. It must not change while the string exists. |
| `len` | The number of characters. |
| `free_func` | Called when nothing needs the text any more. It can run whenever a value is freed, so it must not run JavaScript or free values. `NULL` if the text stays forever. |
| `opaque` | Passed to `free_func`. |

**Returns** The string, or `JS_EXCEPTION`, and then the text still belongs to you. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

- A text of up to 1024 characters is copied, and `free_func` is called before the function returns.
- A part that a script takes from the string (`slice`, a match of a regular expression) keeps all of the text when it is longer than 1024 characters. The last text that a regular expression matched is kept until the next match, because `RegExp.input` has it.
- [`JS_ToCString()`](#JS_ToCString) makes a copy.
- The process crashes when a mapped file gets shorter or cannot be read, as any program that maps files does. On iOS, a protected file cannot be read while the device is locked. Do not put decrypted private data into a file for this.

[`JS_ParseJSONText()`](./objects#JS_ParseJSONText) reads such a text without copying it.

### JS_NewAtomString {#JS_NewAtomString}

```c
JSValue JS_NewAtomString(JSContext *ctx, const char *str);
```

Makes a string that is shared by everyone who asks for the same text. Use it for texts that are made again and again.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `str` | The text in UTF-8, ending with a zero. |

**Returns** The string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Converting to strings

### JS_ToString {#JS_ToString}

```c
JSValue JS_ToString(JSContext *ctx, JSValueConst val);
```

Converts a value to a string, like `String(val)`, but throws for a symbol.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** The string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_ToPropertyKey {#JS_ToPropertyKey}

```c
JSValue JS_ToPropertyKey(JSContext *ctx, JSValueConst val);
```

Converts a value to a property key: symbols stay symbols, and everything else becomes a string.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** A string or a symbol, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Reading strings

### JS_ToCString {#JS_ToCString}

```c
static inline const char *JS_ToCString(JSContext *ctx, JSValueConst val1);
```

Converts a value to a UTF-8 string that C can read.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val1` | The value. Anything but a string is converted first. |

**Returns** The text, ending with a zero, or `NULL` with an exception. Free it with [`JS_FreeCString()`](#JS_FreeCString).

```c
const char *s = JS_ToCString(ctx, val);
if (!s)
    return JS_EXCEPTION;
puts(s);
JS_FreeCString(ctx, s);
```

### JS_ToCStringLen {#JS_ToCStringLen}

```c
static inline const char *JS_ToCStringLen(
    JSContext *ctx,
    size_t *plen,
    JSValueConst val1
);
```

Converts a value to a UTF-8 string and returns its length too. Use it for text that may contain zeros.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `plen` | Receives the length in bytes, without the terminating zero. May be `NULL`. |
| `val1` | The value. Anything but a string is converted first. |

**Returns** The text, ending with a zero, or `NULL` with an exception. Free it with [`JS_FreeCString()`](#JS_FreeCString).

### JS_ToCStringLen2 {#JS_ToCStringLen2}

```c
const char *JS_ToCStringLen2(
    JSContext *ctx,
    size_t *plen,
    JSValueConst val1,
    bool cesu8
);
```

Works like [`JS_ToCStringLen()`](#JS_ToCStringLen) and can write CESU-8.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `plen` | Receives the length in bytes, without the terminating zero. May be `NULL`. |
| `val1` | The value. Anything but a string is converted first. |
| `cesu8` | `true` to write characters past U+FFFF as two surrogates of three bytes each, instead of the four bytes of UTF-8. |

**Returns** The text, ending with a zero, or `NULL` with an exception. Free it with [`JS_FreeCString()`](#JS_FreeCString).

### JS_ToCStringUTF16 {#JS_ToCStringUTF16}

```c
static inline const uint16_t *JS_ToCStringUTF16(JSContext *ctx, JSValueConst val1);
```

Converts a value to UTF-16 in the byte order of the machine. There is no terminating zero, so you will mostly want [`JS_ToCStringLenUTF16()`](#JS_ToCStringLenUTF16).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val1` | The value. Anything but a string is converted first. |

**Returns** The text, or `NULL` with an exception. Free it with [`JS_FreeCStringUTF16()`](#JS_FreeCStringUTF16).

### JS_ToCStringLenUTF16 {#JS_ToCStringLenUTF16}

```c
const uint16_t *JS_ToCStringLenUTF16(
    JSContext *ctx,
    size_t *plen,
    JSValueConst val1
);
```

Converts a value to UTF-16 in the byte order of the machine and returns its length too.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `plen` | Receives the number of 16-bit units, so a character past U+FFFF counts as two. May be `NULL`. |
| `val1` | The value. Anything but a string is converted first. |

**Returns** The text, without a terminating zero, or `NULL` with an exception. It can have surrogates without a partner. Free it with [`JS_FreeCStringUTF16()`](#JS_FreeCStringUTF16).

### JS_FreeCString {#JS_FreeCString}

```c
void JS_FreeCString(JSContext *ctx, const char *ptr);
```

Frees a string from [`JS_ToCString()`](#JS_ToCString), [`JS_ToCStringLen()`](#JS_ToCStringLen), [`JS_AtomToCString()`](#JS_AtomToCString) and the like.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `ptr` | The string. `NULL` is allowed. |

### JS_FreeCStringRT {#JS_FreeCStringRT}

```c
void JS_FreeCStringRT(JSRuntime *rt, const char *ptr);
```

Works like [`JS_FreeCString()`](#JS_FreeCString) when you have no context at hand.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `ptr` | The string. `NULL` is allowed. |

### JS_FreeCStringUTF16 {#JS_FreeCStringUTF16}

```c
void JS_FreeCStringUTF16(JSContext *ctx, const uint16_t *ptr);
```

Frees a string from [`JS_ToCStringUTF16()`](#JS_ToCStringUTF16) or [`JS_ToCStringLenUTF16()`](#JS_ToCStringLenUTF16).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `ptr` | The string. `NULL` is allowed. |

### JS_FreeCStringRT_UTF16 {#JS_FreeCStringRT_UTF16}

```c
void JS_FreeCStringRT_UTF16(JSRuntime *rt, const uint16_t *ptr);
```

Works like [`JS_FreeCStringUTF16()`](#JS_FreeCStringUTF16) when you have no context at hand.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `ptr` | The string. `NULL` is allowed. |

## Symbols

### JS_NewSymbol {#JS_NewSymbol}

```c
JSValue JS_NewSymbol(JSContext *ctx, const char *description, bool is_global);
```

Makes a symbol.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `description` | The description in UTF-8. |
| `is_global` | `true` for the symbol that `Symbol.for(description)` returns, `false` for a new one, as `Symbol(description)` makes. |

**Returns** The symbol, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewPrivateSymbol {#JS_NewPrivateSymbol}

```c
JSValue JS_NewPrivateSymbol(JSContext *ctx, const char *description);
```

Makes a symbol that scripts cannot get hold of. `Object.getOwnPropertySymbols()` and everything else that lists properties skips it. Use it to attach data of the host to any object.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `description` | The description in UTF-8. |

**Returns** The symbol, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Creating atoms

### JSAtom {#JSAtom}

```c
typedef uint32_t JSAtom;
```

A number that stands for a property name. `JS_ATOM_NULL`, which is `0`, stands for none.

### JS_NewAtom {#JS_NewAtom}

```c
JSAtom JS_NewAtom(JSContext *ctx, const char *str);
```

Returns the atom of a name.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `str` | The name in UTF-8, ending with a zero. |

**Returns** The atom, or `JS_ATOM_NULL` with an exception. Free it with [`JS_FreeAtom()`](#JS_FreeAtom).

### JS_NewAtomLen {#JS_NewAtomLen}

```c
JSAtom JS_NewAtomLen(JSContext *ctx, const char *str, size_t len);
```

Returns the atom of a name of a given length.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `str` | The name in UTF-8. |
| `len` | The length in bytes. |

**Returns** The atom, or `JS_ATOM_NULL` with an exception. Free it with [`JS_FreeAtom()`](#JS_FreeAtom).

### JS_NewAtomUInt32 {#JS_NewAtomUInt32}

```c
JSAtom JS_NewAtomUInt32(JSContext *ctx, uint32_t n);
```

Returns the atom of an array index.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `n` | The index. |

**Returns** The atom, or `JS_ATOM_NULL` with an exception. Free it with [`JS_FreeAtom()`](#JS_FreeAtom).

### JS_ValueToAtom {#JS_ValueToAtom}

```c
JSAtom JS_ValueToAtom(JSContext *ctx, JSValueConst val);
```

Converts a value to a property key and returns its atom.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** The atom, or `JS_ATOM_NULL` with an exception. Free it with [`JS_FreeAtom()`](#JS_FreeAtom).

## Reading atoms

### JS_AtomToValue {#JS_AtomToValue}

```c
JSValue JS_AtomToValue(JSContext *ctx, JSAtom atom);
```

Returns the string or symbol that an atom stands for.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `atom` | The atom. |

**Returns** The value, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_AtomToString {#JS_AtomToString}

```c
JSValue JS_AtomToString(JSContext *ctx, JSAtom atom);
```

Returns the text of an atom. For a symbol that is its description.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `atom` | The atom. |

**Returns** The string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_AtomToCString {#JS_AtomToCString}

```c
static inline const char *JS_AtomToCString(JSContext *ctx, JSAtom atom);
```

Returns the text of an atom as a C string.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `atom` | The atom. |

**Returns** The text in UTF-8, or `NULL` with an exception. Free it with [`JS_FreeCString()`](#JS_FreeCString).

### JS_AtomToCStringLen {#JS_AtomToCStringLen}

```c
const char *JS_AtomToCStringLen(JSContext *ctx, size_t *plen, JSAtom atom);
```

Returns the text of an atom as a C string, with its length.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `plen` | Receives the length in bytes. May be `NULL`. |
| `atom` | The atom. |

**Returns** The text in UTF-8, or `NULL` with an exception. Free it with [`JS_FreeCString()`](#JS_FreeCString).

## Reference counting of atoms

Atoms are counted as values are.

### JS_DupAtom {#JS_DupAtom}

```c
JSAtom JS_DupAtom(JSContext *ctx, JSAtom v);
```

Takes another reference to an atom.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The atom. |

**Returns** The same atom, now owned by you as well. Free it with [`JS_FreeAtom()`](#JS_FreeAtom).

### JS_DupAtomRT {#JS_DupAtomRT}

```c
JSAtom JS_DupAtomRT(JSRuntime *rt, JSAtom v);
```

Takes another reference to an atom when you have no context at hand.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `v` | The atom. |

**Returns** The same atom, now owned by you as well. Free it with [`JS_FreeAtomRT()`](#JS_FreeAtomRT).

### JS_FreeAtom {#JS_FreeAtom}

```c
void JS_FreeAtom(JSContext *ctx, JSAtom v);
```

Gives a reference to an atom back.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The atom. |

### JS_FreeAtomRT {#JS_FreeAtomRT}

```c
void JS_FreeAtomRT(JSRuntime *rt, JSAtom v);
```

Gives a reference to an atom back when you have no context at hand.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `v` | The atom. |

### JS_FreeAtoms {#JS_FreeAtoms}

```c
JS_FreeAtoms(ctx, a1, a2, ...);
```

Frees several atoms with one call. This is a macro.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `a1, a2, ...` | One to eight atoms. |

### JS_FreeAtomsRT {#JS_FreeAtomsRT}

```c
JS_FreeAtomsRT(rt, a1, a2, ...);
```

Frees several atoms when you have no context at hand. This is a macro.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `a1, a2, ...` | One to eight atoms. |

## Testing

### js_string_codePointRange {#js_string_codePointRange}

```c
JSValue js_string_codePointRange(
    JSContext *ctx,
    JSValueConst this_val,
    int argc,
    JSValueConst *argv
);
```

<Badge type="danger" text="internal" />

Makes a string of all code points from `argv[0]` up to, but not including, `argv[1]`. The ECMAScript test suite needs it, and a host has no use for it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_val` | Ignored. |
| `argc` | Number of elements in `argv`. |
| `argv` | The arguments. |

**Returns** The string, or `JS_EXCEPTION`.
