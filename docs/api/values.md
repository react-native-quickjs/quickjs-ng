---
description: Create, copy, free, test, compare and convert JavaScript values.
outline: [2, 3]
---

# Values

A [`JSValue`](#JSValue) holds any JavaScript value. Numbers, booleans, `null` and `undefined` are stored in it directly. Strings, symbols, large BigInts and objects are on the heap and counted, so each value you own has to be freed once.

Declared in `quickjs.h`. The rules for ownership are in the [overview](./#ownership).

## Types

### JSValue {#JSValue}

```c
typedef /* depends on the build */ JSValue;
```

Any JavaScript value. Its layout depends on the build, so read it only with the functions and macros on this page. As a parameter it means that the function takes the value over.

### JSValueConst {#JSValueConst}

```c
#define JSValueConst JSValue
```

The same type, for a value that is only borrowed. As a parameter it means that the value stays yours. A build with `JS_CHECK_JSVALUE` makes it a type of its own, so that the compiler finds mistakes.

## Reference counting

### JS_DupValue {#JS_DupValue}

```c
JSValue JS_DupValue(JSContext *ctx, JSValueConst v);
```

Takes another reference to a value.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The value. Values that are not on the heap are returned as they are. |

**Returns** The same value, now owned by you as well. Free it with [`JS_FreeValue()`](#JS_FreeValue).

### JS_DupValueRT {#JS_DupValueRT}

```c
JSValue JS_DupValueRT(JSRuntime *rt, JSValueConst v);
```

Takes another reference to a value when you have no context at hand.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `v` | The value. |

**Returns** The same value, now owned by you as well. Free it with [`JS_FreeValueRT()`](#JS_FreeValueRT).

### JS_FreeValue {#JS_FreeValue}

```c
void JS_FreeValue(JSContext *ctx, JSValue v);
```

Gives a reference back. The value is freed when no reference is left.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The value. Values that are not on the heap need no freeing, but passing them is fine. Consumed. |

### JS_FreeValueRT {#JS_FreeValueRT}

```c
void JS_FreeValueRT(JSRuntime *rt, JSValue v);
```

Gives a reference back when you have no context at hand, as in a finalizer.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `v` | The value. Consumed. |

### JS_FreeValues {#JS_FreeValues}

```c
JS_FreeValues(ctx, v1, v2, ...);
```

Frees several values with one call. This is a macro.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v1, v2, ...` | One to eight values. Consumed. |

### JS_FreeValuesRT {#JS_FreeValuesRT}

```c
JS_FreeValuesRT(rt, v1, v2, ...);
```

Frees several values when you have no context at hand. This is a macro.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `v1, v2, ...` | One to eight values. Consumed. |

## Constants

### Special values {#special-values}

These macros are complete values. They need no freeing.

| Constant | Meaning |
|---|---|
| `JS_NULL` | `null` |
| `JS_UNDEFINED` | `undefined` |
| `JS_TRUE` | `true` |
| `JS_FALSE` | `false` |
| `JS_NAN` | `NaN` |
| `JS_EXCEPTION` | Returned by a function that failed. The error is waiting in the context |
| `JS_UNINITIALIZED` | A variable that has no value yet. Scripts never see it |

## Creating numbers and booleans

### JS_NewBool {#JS_NewBool}

```c
static inline JSValue JS_NewBool(JSContext *ctx, bool val);
```

Makes a boolean.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** `JS_TRUE` or `JS_FALSE`.

### JS_NewInt32 {#JS_NewInt32}

```c
static inline JSValue JS_NewInt32(JSContext *ctx, int32_t val);
```

Makes a number from a 32-bit integer.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** The number.

### JS_NewUint32 {#JS_NewUint32}

```c
static inline JSValue JS_NewUint32(JSContext *ctx, uint32_t val);
```

Makes a number from an unsigned 32-bit integer.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** The number.

### JS_NewInt64 {#JS_NewInt64}

```c
static inline JSValue JS_NewInt64(JSContext *ctx, int64_t val);
```

Makes a number from a 64-bit integer. Numbers past 2^53 lose precision. Use [`JS_NewBigInt64()`](#JS_NewBigInt64) to keep all bits.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** The number.

### JS_NewUint64 {#JS_NewUint64}

```c
static inline JSValue JS_NewUint64(JSContext *ctx, uint64_t val);
```

Makes a number from an unsigned 64-bit integer. Numbers past 2^53 lose precision. Use [`JS_NewBigUint64()`](#JS_NewBigUint64) to keep all bits.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** The number.

### JS_NewFloat64 {#JS_NewFloat64}

```c
static inline JSValue JS_NewFloat64(JSContext *ctx, double val);
```

Makes a number from a double and always stores it as one.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** The number.

### JS_NewNumber {#JS_NewNumber}

```c
JSValue JS_NewNumber(JSContext *ctx, double d);
```

Makes a number from a double and stores it as an integer when it is one, which is faster to work with later.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `d` | The value. |

**Returns** The number.

### JS_NewBigInt64 {#JS_NewBigInt64}

```c
JSValue JS_NewBigInt64(JSContext *ctx, int64_t v);
```

Makes a BigInt from a 64-bit integer.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The value. |

**Returns** The BigInt, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](#JS_FreeValue).

### JS_NewBigUint64 {#JS_NewBigUint64}

```c
JSValue JS_NewBigUint64(JSContext *ctx, uint64_t v);
```

Makes a BigInt from an unsigned 64-bit integer.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | The value. |

**Returns** The BigInt, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](#JS_FreeValue).

### JS_NewCatchOffset {#JS_NewCatchOffset}

```c
static inline JSValue JS_NewCatchOffset(JSContext *ctx, int32_t val);
```

<Badge type="danger" text="internal" />

Makes a value that the interpreter uses for `catch` blocks. A host has no use for it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The offset. |

**Returns** The value.

## Testing the type

### JS_IsNumber {#JS_IsNumber}

```c
static inline bool JS_IsNumber(JSValueConst v);
```

Checks whether a value is a number.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for a number, including `NaN`.

### JS_IsBigInt {#JS_IsBigInt}

```c
static inline bool JS_IsBigInt(JSValueConst v);
```

Checks whether a value is a BigInt.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for a BigInt.

### JS_IsBool {#JS_IsBool}

```c
static inline bool JS_IsBool(JSValueConst v);
```

Checks whether a value is a boolean.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for `true` and `false`.

### JS_IsNull {#JS_IsNull}

```c
static inline bool JS_IsNull(JSValueConst v);
```

Checks whether a value is `null`.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for `null`.

### JS_IsUndefined {#JS_IsUndefined}

```c
static inline bool JS_IsUndefined(JSValueConst v);
```

Checks whether a value is `undefined`.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for `undefined`.

### JS_IsString {#JS_IsString}

```c
static inline bool JS_IsString(JSValueConst v);
```

Checks whether a value is a string.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for a string. A `String` object is an object, not a string.

### JS_IsSymbol {#JS_IsSymbol}

```c
static inline bool JS_IsSymbol(JSValueConst v);
```

Checks whether a value is a symbol.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for a symbol.

### JS_IsObject {#JS_IsObject}

```c
static inline bool JS_IsObject(JSValueConst v);
```

Checks whether a value is an object. Functions and arrays are objects too.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for an object, `false` for `null`.

### JS_IsException {#JS_IsException}

```c
static inline bool JS_IsException(JSValueConst v);
```

Checks whether a function that returns a value has failed.

| Parameter | Description |
|---|---|
| `v` | The value that was returned. |

**Returns** `true` for `JS_EXCEPTION`. Take the error with [`JS_GetException()`](./errors#JS_GetException).

### JS_IsUninitialized {#JS_IsUninitialized}

```c
static inline bool JS_IsUninitialized(JSValueConst v);
```

Checks for `JS_UNINITIALIZED`, which stands for a variable that has no value yet.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for `JS_UNINITIALIZED`.

### JS_IsModule {#JS_IsModule}

```c
static inline bool JS_IsModule(JSValueConst v);
```

Checks whether a value is a compiled module, as [`JS_Eval()`](./eval#JS_Eval) returns for `JS_EVAL_TYPE_MODULE` with `JS_EVAL_FLAG_COMPILE_ONLY`.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for a module.

## Comparing

### JS_IsEqual {#JS_IsEqual}

```c
int JS_IsEqual(JSContext *ctx, JSValueConst op1, JSValueConst op2);
```

Compares two values like `==`. It can convert them, which can run user code.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `op1` | The first value. |
| `op2` | The second value. |

**Returns** `1` when they are equal, `0` when not, `-1` with an exception.

### JS_IsStrictEqual {#JS_IsStrictEqual}

```c
bool JS_IsStrictEqual(JSContext *ctx, JSValueConst op1, JSValueConst op2);
```

Compares two values like `===`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `op1` | The first value. |
| `op2` | The second value. |

**Returns** `true` when they are equal.

### JS_IsSameValue {#JS_IsSameValue}

```c
bool JS_IsSameValue(JSContext *ctx, JSValueConst op1, JSValueConst op2);
```

Compares two values like `Object.is()`: `NaN` equals `NaN`, and `+0` differs from `-0`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `op1` | The first value. |
| `op2` | The second value. |

**Returns** `true` when they are the same.

### JS_IsSameValueZero {#JS_IsSameValueZero}

```c
bool JS_IsSameValueZero(JSContext *ctx, JSValueConst op1, JSValueConst op2);
```

Compares two values as `Map` and `Set` do: `NaN` equals `NaN`, and `+0` equals `-0`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `op1` | The first value. |
| `op2` | The second value. |

**Returns** `true` when they are the same.

## Converting

These functions convert as JavaScript does. For an object that can run user code, such as its `valueOf()` method.

The conversions to strings are in [Strings, symbols and atoms](./strings), and [`JS_ToObject()`](./objects#JS_ToObject) is with the [objects](./objects).

### JS_ToBool {#JS_ToBool}

```c
int JS_ToBool(JSContext *ctx, JSValueConst val);
```

Converts a value to a boolean in C.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** `1` or `0`, or `-1` when `val` is `JS_EXCEPTION`.

### JS_ToBoolean {#JS_ToBoolean}

```c
static inline JSValue JS_ToBoolean(JSContext *ctx, JSValueConst val);
```

Converts a value to a JavaScript boolean, like `Boolean(val)`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** `JS_TRUE` or `JS_FALSE`.

### JS_ToNumber {#JS_ToNumber}

```c
JSValue JS_ToNumber(JSContext *ctx, JSValueConst val);
```

Converts a value to a number, like unary `+`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** The number, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](#JS_FreeValue).

### JS_ToInt32 {#JS_ToInt32}

```c
int JS_ToInt32(JSContext *ctx, int32_t *pres, JSValueConst val);
```

Converts a value to a 32-bit integer. Larger numbers wrap around, and `NaN` becomes `0`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `pres` | Receives the integer. |
| `val` | The value. |

**Returns** `0`, or `-1` with an exception.

### JS_ToUint32 {#JS_ToUint32}

```c
static inline int JS_ToUint32(JSContext *ctx, uint32_t *pres, JSValueConst val);
```

Converts a value to an unsigned 32-bit integer. Larger numbers wrap around, and `NaN` becomes `0`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `pres` | Receives the integer. |
| `val` | The value. |

**Returns** `0`, or `-1` with an exception.

### JS_ToInt64 {#JS_ToInt64}

```c
int JS_ToInt64(JSContext *ctx, int64_t *pres, JSValueConst val);
```

Converts a value to a 64-bit integer. It throws for a BigInt.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `pres` | Receives the integer. |
| `val` | The value. |

**Returns** `0`, or `-1` with an exception.

### JS_ToInt64Ext {#JS_ToInt64Ext}

```c
int JS_ToInt64Ext(JSContext *ctx, int64_t *pres, JSValueConst val);
```

Converts a number or a BigInt to a 64-bit integer.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `pres` | Receives the integer. |
| `val` | The value. |

**Returns** `0`, or `-1` with an exception.

### JS_ToIndex {#JS_ToIndex}

```c
int JS_ToIndex(JSContext *ctx, uint64_t *plen, JSValueConst val);
```

Converts a value to an index from `0` to 2^53 - 1. It throws a `RangeError` for anything outside.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `plen` | Receives the index. |
| `val` | The value. |

**Returns** `0`, or `-1` with an exception.

### JS_ToFloat64 {#JS_ToFloat64}

```c
int JS_ToFloat64(JSContext *ctx, double *pres, JSValueConst val);
```

Converts a value to a double.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `pres` | Receives the double. |
| `val` | The value. |

**Returns** `0`, or `-1` with an exception.

### JS_ToBigInt64 {#JS_ToBigInt64}

```c
int JS_ToBigInt64(JSContext *ctx, int64_t *pres, JSValueConst val);
```

Converts a value to a BigInt and returns its low 64 bits. It throws for a number.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `pres` | Receives the integer. |
| `val` | The value. |

**Returns** `0`, or `-1` with an exception.

### JS_ToBigUint64 {#JS_ToBigUint64}

```c
int JS_ToBigUint64(JSContext *ctx, uint64_t *pres, JSValueConst val);
```

Converts a value to a BigInt and returns its low 64 bits as an unsigned integer. It throws for a number.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `pres` | Receives the integer. |
| `val` | The value. |

**Returns** `0`, or `-1` with an exception.

## Looking inside a value

Most programs do not need these macros. How a value is stored depends on the build, so use them rather than the fields.

### JS_VALUE_GET_TAG {#JS_VALUE_GET_TAG}

```c
int JS_VALUE_GET_TAG(JSValue v);
```

Returns the tag of a value. For a double it can be any number that `JS_TAG_IS_FLOAT64(tag)` accepts, so use [`JS_VALUE_GET_NORM_TAG()`](#JS_VALUE_GET_NORM_TAG) to switch over tags.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** One of the [`JS_TAG_*`](#JS_TAG) constants, or another number for a double.

### JS_VALUE_GET_NORM_TAG {#JS_VALUE_GET_NORM_TAG}

```c
int JS_VALUE_GET_NORM_TAG(JSValue v);
```

Returns the tag of a value, and always `JS_TAG_FLOAT64` for a double.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** One of the [`JS_TAG_*`](#JS_TAG) constants.

### JS_VALUE_GET_INT {#JS_VALUE_GET_INT}

```c
int JS_VALUE_GET_INT(JSValue v);
```

Reads the integer of a value whose tag is `JS_TAG_INT`.

| Parameter | Description |
|---|---|
| `v` | The value. Its tag is not checked. |

**Returns** The integer.

### JS_VALUE_GET_BOOL {#JS_VALUE_GET_BOOL}

```c
int JS_VALUE_GET_BOOL(JSValue v);
```

Reads the boolean of a value whose tag is `JS_TAG_BOOL`.

| Parameter | Description |
|---|---|
| `v` | The value. Its tag is not checked. |

**Returns** `0` or `1`.

### JS_VALUE_GET_FLOAT64 {#JS_VALUE_GET_FLOAT64}

```c
double JS_VALUE_GET_FLOAT64(JSValue v);
```

Reads the double of a value whose tag is `JS_TAG_FLOAT64`.

| Parameter | Description |
|---|---|
| `v` | The value. Its tag is not checked. |

**Returns** The double.

### JS_VALUE_GET_SHORT_BIG_INT {#JS_VALUE_GET_SHORT_BIG_INT}

```c
JS_VALUE_GET_SHORT_BIG_INT(v)
```

Reads a BigInt that is stored in the value itself, whose tag is `JS_TAG_SHORT_BIG_INT`.

| Parameter | Description |
|---|---|
| `v` | The value. Its tag is not checked. |

**Returns** An integer of 32, 48 or 64 bits, depending on the build.

### JS_VALUE_GET_PTR {#JS_VALUE_GET_PTR}

```c
void *JS_VALUE_GET_PTR(JSValue v);
```

Returns the address of a value on the heap.

| Parameter | Description |
|---|---|
| `v` | The value. Its tag is not checked. |

**Returns** The address.

### JS_VALUE_HAS_REF_COUNT {#JS_VALUE_HAS_REF_COUNT}

```c
bool JS_VALUE_HAS_REF_COUNT(JSValue v);
```

Checks whether a value is on the heap and counted.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` when the value is counted.

### JS_VALUE_IS_NAN {#JS_VALUE_IS_NAN}

```c
bool JS_VALUE_IS_NAN(JSValue v);
```

Checks whether a value is `NaN`.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for `NaN`.

### JS_MKVAL {#JS_MKVAL}

```c
JSValue JS_MKVAL(tag, val);
```

Builds a value from a tag and a 32-bit integer.

| Parameter | Description |
|---|---|
| `tag` | A [`JS_TAG_*`](#JS_TAG) constant for a value that is not on the heap. |
| `val` | The integer. |

**Returns** The value.

### JS_MKPTR {#JS_MKPTR}

```c
JSValue JS_MKPTR(tag, ptr);
```

Builds a value from a tag and an address.

| Parameter | Description |
|---|---|
| `tag` | A [`JS_TAG_*`](#JS_TAG) constant for a value on the heap. |
| `ptr` | The address. |

**Returns** The value. No reference is taken.

### JS_TAG_* constants {#JS_TAG}

What a value holds. The numbers behind the names differ between builds, so always compare with the names.

| Tag | Value |
|---|---|
| `JS_TAG_INT` | A number that is a 32-bit integer |
| `JS_TAG_FLOAT64` | Any other number |
| `JS_TAG_BOOL` | A boolean |
| `JS_TAG_NULL` | `null` |
| `JS_TAG_UNDEFINED` | `undefined` |
| `JS_TAG_STRING` | A string |
| `JS_TAG_STRING_ROPE` | A string made of parts that are not joined yet |
| `JS_TAG_SYMBOL` | A symbol |
| `JS_TAG_SHORT_BIG_INT` | A BigInt stored in the value itself |
| `JS_TAG_BIG_INT` | A BigInt on the heap |
| `JS_TAG_OBJECT` | An object |
| `JS_TAG_MODULE` | A compiled module |
| `JS_TAG_FUNCTION_BYTECODE` | A compiled script that was not run |
| `JS_TAG_EXCEPTION` | `JS_EXCEPTION` |
| `JS_TAG_UNINITIALIZED` | `JS_UNINITIALIZED` |
| `JS_TAG_CATCH_OFFSET` | Used by the interpreter |
