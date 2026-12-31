---
description: Call JavaScript functions from C and make C functions that JavaScript can call.
outline: [2, 3]
---

# Functions

Declared in `quickjs.h`.

## Calling JavaScript

### JS_Call {#JS_Call}

```c
JSValue JS_Call(
    JSContext *ctx,
    JSValueConst func_obj,
    JSValueConst this_obj,
    int argc,
    JSValueConst *argv
);
```

Calls a function.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func_obj` | The function. Anything else throws a `TypeError`. |
| `this_obj` | The value of `this`, often `JS_UNDEFINED`. |
| `argc` | Number of elements in `argv`. |
| `argv` | The arguments. You keep them. |

**Returns** What the function returned, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

```c
JSValue args[] = { JS_NewInt32(ctx, 1), JS_NewString(ctx, "two") };
JSValue ret = JS_Call(ctx, func, JS_UNDEFINED, 2, (JSValueConst *)args);
JS_FreeValue(ctx, args[0]);
JS_FreeValue(ctx, args[1]);
```

### JS_Invoke {#JS_Invoke}

```c
JSValue JS_Invoke(
    JSContext *ctx,
    JSValueConst this_val,
    JSAtom atom,
    int argc,
    JSValueConst *argv
);
```

Calls a method, like `this_val.name(...)`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_val` | The object with the method. It becomes `this`. |
| `atom` | The name of the method. You keep it. |
| `argc` | Number of elements in `argv`. |
| `argv` | The arguments. You keep them. |

**Returns** What the method returned, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_CallConstructor {#JS_CallConstructor}

```c
JSValue JS_CallConstructor(
    JSContext *ctx,
    JSValueConst func_obj,
    int argc,
    JSValueConst *argv
);
```

Calls a constructor, like `new func_obj(...)`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func_obj` | The constructor. |
| `argc` | Number of elements in `argv`. |
| `argv` | The arguments. You keep them. |

**Returns** The new object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_CallConstructor2 {#JS_CallConstructor2}

```c
JSValue JS_CallConstructor2(
    JSContext *ctx,
    JSValueConst func_obj,
    JSValueConst new_target,
    int argc,
    JSValueConst *argv
);
```

Calls a constructor with another `new.target`, like `Reflect.construct(func_obj, args, new_target)`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func_obj` | The constructor. |
| `new_target` | The constructor that `new.target` gives, which decides the prototype. |
| `argc` | Number of elements in `argv`. |
| `argv` | The arguments. You keep them. |

**Returns** The new object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Testing functions

### JS_IsFunction {#JS_IsFunction}

```c
bool JS_IsFunction(JSContext *ctx, JSValueConst val);
```

Checks whether a value can be called.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** `true` for a function, and for any other object that can be called.

### JS_IsAsyncFunction {#JS_IsAsyncFunction}

```c
bool JS_IsAsyncFunction(JSValueConst val);
```

Checks whether a value is an async function.

| Parameter | Description |
|---|---|
| `val` | The value. |

**Returns** `true` for an async function, `false` for an async generator function.

### JS_IsConstructor {#JS_IsConstructor}

```c
bool JS_IsConstructor(JSContext *ctx, JSValueConst val);
```

Checks whether a value can be called with `new`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** `true` for a constructor.

## Callback types

### JSCFunction {#JSCFunction}

```c
typedef JSValue JSCFunction(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
```

A C function that JavaScript can call.

| Parameter | Description |
|---|---|
| `ctx` | The context that the function belongs to. |
| `this_val` | The value of `this`. For a constructor it is `new.target`. |
| `argc` | The number of arguments of the call. |
| `argv` | The arguments. Do not free them. When fewer than the `length` of the function were given, the rest are there as `JS_UNDEFINED`. |

**Returns** A value that the caller owns, or `JS_EXCEPTION` after throwing an error.

### JSCFunctionMagic {#JSCFunctionMagic}

```c
typedef JSValue JSCFunctionMagic(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic);
```

Like [`JSCFunction`](#JSCFunction), with a number that tells which JavaScript function was called. One C function can then serve several.

| Parameter | Description |
|---|---|
| `magic` | The number given when the function was made. |

### JSCFunctionData {#JSCFunctionData}

```c
typedef JSValue JSCFunctionData(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValueConst *func_data);
```

Like [`JSCFunction`](#JSCFunction), with JavaScript values that the function keeps.

| Parameter | Description |
|---|---|
| `magic` | The number given when the function was made. |
| `func_data` | The values given when the function was made. Do not free them. |

### JSCClosure {#JSCClosure}

```c
typedef JSValue JSCClosure(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, void *opaque);
```

Like [`JSCFunction`](#JSCFunction), with a C pointer that the function keeps.

| Parameter | Description |
|---|---|
| `magic` | The number given when the function was made. |
| `opaque` | The pointer given when the function was made. |

### JSCClosureFinalizerFunc {#JSCClosureFinalizerFunc}

```c
typedef void JSCClosureFinalizerFunc(void*);
```

Frees the pointer of a function made with [`JS_NewCClosure()`](#JS_NewCClosure), when the function is gone.

## Creating functions

### JS_NewCFunction {#JS_NewCFunction}

```c
static inline JSValue JS_NewCFunction(
    JSContext *ctx,
    JSCFunction *func,
    const char *name,
    int length
);
```

Makes a JavaScript function from a C function.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func` | The C function. |
| `name` | The `name` property, in UTF-8. |
| `length` | The `length` property, the number of arguments expected. |

**Returns** The function, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

```c
static JSValue js_add(JSContext *ctx, JSValueConst this_val,
                      int argc, JSValueConst *argv)
{
    double a, b;
    if (JS_ToFloat64(ctx, &a, argv[0]) || JS_ToFloat64(ctx, &b, argv[1]))
        return JS_EXCEPTION;
    return JS_NewNumber(ctx, a + b);
}

JS_SetPropertyStr(ctx, global, "add", JS_NewCFunction(ctx, js_add, "add", 2));
```

### JS_NewCFunction2 {#JS_NewCFunction2}

```c
JSValue JS_NewCFunction2(
    JSContext *ctx,
    JSCFunction *func,
    const char *name,
    int length,
    JSCFunctionEnum cproto,
    int magic
);
```

Makes a JavaScript function and chooses the kind of the C function.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func` | The C function. Cast it to `JSCFunction *` when it is of another kind. |
| `name` | The `name` property, in UTF-8. |
| `length` | The `length` property. |
| `cproto` | The kind of the C function. |
| `magic` | The number passed to kinds that take one. |

**Returns** The function, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewCFunction3 {#JS_NewCFunction3}

```c
JSValue JS_NewCFunction3(
    JSContext *ctx,
    JSCFunction *func,
    const char *name,
    int length,
    JSCFunctionEnum cproto,
    int magic,
    JSValueConst proto_val,
    int n_fields
);
```

Works like [`JS_NewCFunction2()`](#JS_NewCFunction2), and also sets the prototype and reserves room for properties.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func` | The C function. |
| `name` | The `name` property, in UTF-8. |
| `length` | The `length` property. |
| `cproto` | The kind of the C function. |
| `magic` | The number passed to kinds that take one. |
| `proto_val` | The prototype of the function, such as the parent class of a constructor. |
| `n_fields` | How many properties to reserve room for, or `0`. |

**Returns** The function, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewCFunctionMagic {#JS_NewCFunctionMagic}

```c
static inline JSValue JS_NewCFunctionMagic(
    JSContext *ctx,
    JSCFunctionMagic *func,
    const char *name,
    int length,
    JSCFunctionEnum cproto,
    int magic
);
```

Makes a JavaScript function from a C function that takes a `magic` number.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func` | The C function. |
| `name` | The `name` property, in UTF-8. |
| `length` | The `length` property. |
| `cproto` | A kind that takes a number, such as `JS_CFUNC_generic_magic`. |
| `magic` | The number to pass. |

**Returns** The function, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewCFunctionData {#JS_NewCFunctionData}

```c
JSValue JS_NewCFunctionData(
    JSContext *ctx,
    JSCFunctionData *func,
    int length,
    int magic,
    int data_len,
    JSValueConst *data
);
```

Makes a function that keeps JavaScript values. It has an empty name.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func` | The C function. |
| `length` | The `length` property. |
| `magic` | The number to pass. |
| `data_len` | The number of values to keep. |
| `data` | The values. The function takes its own references. |

**Returns** The function, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewCFunctionData2 {#JS_NewCFunctionData2}

```c
JSValue JS_NewCFunctionData2(
    JSContext *ctx,
    JSCFunctionData *func,
    const char *name,
    int length,
    int magic,
    int data_len,
    JSValueConst *data
);
```

Makes a named function that keeps JavaScript values.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func` | The C function. |
| `name` | The `name` property, in UTF-8. `NULL` for an empty name. |
| `length` | The `length` property. |
| `magic` | The number to pass. |
| `data_len` | The number of values to keep. |
| `data` | The values. The function takes its own references. |

**Returns** The function, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewCClosure {#JS_NewCClosure}

```c
JSValue JS_NewCClosure(
    JSContext *ctx,
    JSCClosure *func,
    const char *name,
    JSCClosureFinalizerFunc *opaque_finalize,
    int length,
    int magic,
    void *opaque
);
```

Makes a function that keeps a C pointer.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func` | The C function. |
| `name` | The `name` property, in UTF-8. `NULL` for an empty name. |
| `opaque_finalize` | Called with `opaque` when the function is freed. May be `NULL`. |
| `length` | The `length` property. |
| `magic` | The number to pass. |
| `opaque` | The pointer to keep. |

**Returns** The function, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewFieldGetter {#JS_NewFieldGetter}

```c
JSValue JS_NewFieldGetter(
    JSContext *ctx,
    const char *name,
    JSClassID class_id,
    size_t offset,
    JSFieldType type
);
```

Makes a getter that reads a field of the C structure behind an object. Compiled code reads the field directly, without a call.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `name` | The name of the getter, in UTF-8. |
| `class_id` | The class of the objects. Their opaque pointer points to the structure. |
| `offset` | The offset of the field, less than 65536. |
| `type` | What the field holds. |

**Returns** The getter, or `JS_EXCEPTION` with a `RangeError`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

The opaque pointer has to be valid, or `NULL`, for as long as the object can be reached. Change the field only on the thread of the runtime. `JS_FIELD_DEF` does the same in a [property list](#JSCFunctionListEntry).

### JSFieldType {#JSFieldType}

```c
typedef enum JSFieldType {
    JS_FIELD_BOOL,
    JS_FIELD_INT8,
    JS_FIELD_UINT8,
    JS_FIELD_INT16,
    JS_FIELD_UINT16,
    JS_FIELD_INT32,
    JS_FIELD_UINT32,
    JS_FIELD_FLOAT32,
    JS_FIELD_FLOAT64,
} JSFieldType;
```

What a field read by [`JS_NewFieldGetter()`](#JS_NewFieldGetter) holds.

| Value | Description |
|---|---|
| `JS_FIELD_BOOL` | A byte. Anything but `0` is `true`. |
| `JS_FIELD_INT8` | `int8_t` |
| `JS_FIELD_UINT8` | `uint8_t` |
| `JS_FIELD_INT16` | `int16_t` |
| `JS_FIELD_UINT16` | `uint16_t` |
| `JS_FIELD_INT32` | `int32_t` |
| `JS_FIELD_UINT32` | `uint32_t` |
| `JS_FIELD_FLOAT32` | `float` |
| `JS_FIELD_FLOAT64` | `double` |

### JSCFunctionEnum {#JSCFunctionEnum}

```c
typedef enum JSCFunctionEnum {
    JS_CFUNC_generic,
    JS_CFUNC_generic_magic,
    JS_CFUNC_constructor,
    JS_CFUNC_constructor_magic,
    JS_CFUNC_constructor_or_func,
    JS_CFUNC_constructor_or_func_magic,
    JS_CFUNC_f_f,
    JS_CFUNC_f_f_f,
    JS_CFUNC_getter,
    JS_CFUNC_setter,
    JS_CFUNC_getter_magic,
    JS_CFUNC_setter_magic,
    JS_CFUNC_iterator_next,
    JS_CFUNC_field,
} JSCFunctionEnum;
```

The kinds of C functions. Each stands for a member of [`JSCFunctionType`](#JSCFunctionType).

| Value | Description |
|---|---|
| `JS_CFUNC_generic` | An ordinary function, a [`JSCFunction`](#JSCFunction). |
| `JS_CFUNC_generic_magic` | An ordinary function with a `magic` number. |
| `JS_CFUNC_constructor` | A constructor. Calling it without `new` throws a `TypeError`. |
| `JS_CFUNC_constructor_magic` | The same with a `magic` number. |
| `JS_CFUNC_constructor_or_func` | A constructor that can be called without `new`. `new.target` is `undefined` then. |
| `JS_CFUNC_constructor_or_func_magic` | The same with a `magic` number. |
| `JS_CFUNC_f_f` | `double f(double)`. The engine converts the argument and the result. |
| `JS_CFUNC_f_f_f` | `double f(double, double)`. |
| `JS_CFUNC_getter` | A getter. |
| `JS_CFUNC_setter` | A setter. |
| `JS_CFUNC_getter_magic` | A getter with a `magic` number. |
| `JS_CFUNC_setter_magic` | A setter with a `magic` number. |
| `JS_CFUNC_iterator_next` | The `next()` method of an iterator. The function returns the value itself and sets `*pdone`. |
| `JS_CFUNC_field` | A getter that reads a field. Use [`JS_NewFieldGetter()`](#JS_NewFieldGetter) or `JS_FIELD_DEF`. |

### JSCFunctionType {#JSCFunctionType}

```c
typedef union JSCFunctionType {
    JSCFunction *generic;
    JSValue (*generic_magic)(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic);
    JSCFunction *constructor;
    JSValue (*constructor_magic)(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv, int magic);
    JSCFunction *constructor_or_func;
    double (*f_f)(double);
    double (*f_f_f)(double, double);
    JSValue (*getter)(JSContext *ctx, JSValueConst this_val);
    JSValue (*setter)(JSContext *ctx, JSValueConst this_val, JSValueConst val);
    JSValue (*getter_magic)(JSContext *ctx, JSValueConst this_val, int magic);
    JSValue (*setter_magic)(JSContext *ctx, JSValueConst this_val, JSValueConst val, int magic);
    JSValue (*iterator_next)(JSContext *ctx, JSValueConst this_val,
                             int argc, JSValueConst *argv, int *pdone, int magic);
} JSCFunctionType;
```

A C function of any kind. Which member is used is told by a [`JSCFunctionEnum`](#JSCFunctionEnum).

## Changing functions

### JS_SetConstructor {#JS_SetConstructor}

```c
int JS_SetConstructor(JSContext *ctx, JSValueConst func_obj, JSValueConst proto);
```

Links a constructor with its prototype object: sets `func_obj.prototype` and `proto.constructor`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func_obj` | The constructor. |
| `proto` | The prototype object. |

**Returns** `0`, or `-1` with an exception.

### JS_SetConstructorBit {#JS_SetConstructorBit}

```c
bool JS_SetConstructorBit(JSContext *ctx, JSValueConst func_obj, bool val);
```

Sets whether an object can be called with `new`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func_obj` | The function. |
| `val` | `true` to allow it. |

**Returns** `true`, or `false` when `func_obj` is no object.

### JS_HideFromStacks {#JS_HideFromStacks}

```c
void JS_HideFromStacks(JSValueConst func);
```

Leaves a native function out of stack traces that are written in the format of V8.

| Parameter | Description |
|---|---|
| `func` | The function. |

## Property lists

### JS_SetPropertyFunctionList {#JS_SetPropertyFunctionList}

```c
int JS_SetPropertyFunctionList(
    JSContext *ctx,
    JSValueConst obj,
    const JSCFunctionListEntry *tab,
    int len
);
```

Defines many functions, accessors and constants on an object at once.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object, often a prototype. |
| `tab` | The list. It has to stay valid as long as the runtime, so make it `static const`. |
| `len` | The number of entries. |

**Returns** `0`, or `-1` with an exception.

```c
static const JSCFunctionListEntry js_point_funcs[] = {
    JS_CFUNC_DEF("norm", 0, js_point_norm),
    JS_CGETSET_DEF("x", js_point_get_x, js_point_set_x),
    JS_PROP_INT32_DEF("DIMENSIONS", 2, JS_PROP_ENUMERABLE),
};

JS_SetPropertyFunctionList(ctx, proto, js_point_funcs,
                           sizeof(js_point_funcs) / sizeof(js_point_funcs[0]));
```

### JSCFunctionListEntry {#JSCFunctionListEntry}

```c
typedef struct JSCFunctionListEntry {
    const char *name;
    uint8_t prop_flags;
    uint8_t def_type;
    int16_t magic;
    union {
        struct {
            uint8_t length;
            uint8_t cproto;
            JSCFunctionType cfunc;
        } func;
        struct {
            JSCFunctionType get;
            JSCFunctionType set;
        } getset;
        struct {
            const JSClassID *class_id;
            JSCFunctionType set;
        } field;
        struct {
            const char *name;
            int base;
        } alias;
        struct {
            const struct JSCFunctionListEntry *tab;
            int len;
        } prop_list;
        const char *str;
        int32_t i32;
        int64_t i64;
        uint64_t u64;
        double f64;
    } u;
} JSCFunctionListEntry;
```

One entry of a property list. Write entries with these macros and not by hand:

| Macro | Defines |
|---|---|
| `JS_CFUNC_DEF(name, length, func)` | A method |
| `JS_CFUNC_DEF2(name, length, func, prop_flags)` | A method with your own attributes |
| `JS_CFUNC_MAGIC_DEF(name, length, func, magic)` | A method with a `magic` number |
| `JS_CFUNC_SPECIAL_DEF(name, length, cproto, func)` | A function of another kind. `cproto` is written without `JS_CFUNC_`, as in `f_f` |
| `JS_ITERATOR_NEXT_DEF(name, length, func, magic)` | The `next()` method of an iterator |
| `JS_CGETSET_DEF(name, getter, setter)` | An accessor. Either function may be `NULL` |
| `JS_CGETSET_DEF2(name, getter, setter, prop_flags)` | An accessor with your own attributes |
| `JS_CGETSET_MAGIC_DEF(name, getter, setter, magic)` | An accessor with a `magic` number |
| `JS_CGETSET_MAGIC_DEF2(name, getter, setter, magic, prop_flags)` | An accessor with a `magic` number and your own attributes |
| `JS_FIELD_DEF(name, class_id, offset, type)` | A getter that reads a C field, see [`JS_NewFieldGetter()`](#JS_NewFieldGetter) |
| `JS_FIELD_DEF2(name, class_id, offset, type, setter)` | The same with a setter in C |
| `JS_PROP_STRING_DEF(name, str, prop_flags)` | A string |
| `JS_PROP_INT32_DEF(name, val, prop_flags)` | A number from an `int32_t` |
| `JS_PROP_INT64_DEF(name, val, prop_flags)` | A number from an `int64_t` |
| `JS_PROP_DOUBLE_DEF(name, val, prop_flags)` | A number from a `double` |
| `JS_PROP_U2D_DEF(name, val, prop_flags)` | A number from the 64 bits of a `double` |
| `JS_PROP_BOOL_DEF(name, val, prop_flags)` | A boolean |
| `JS_PROP_UNDEFINED_DEF(name, prop_flags)` | `undefined` |
| `JS_PROP_SYMBOL_DEF(name, val, prop_flags)` | A well-known symbol, given as an atom of the engine |
| `JS_OBJECT_DEF(name, tab, len, prop_flags)` | An object with a property list of its own |
| `JS_ALIAS_DEF(name, from)` | The same function as the property `from` |
| `JS_ALIAS_BASE_DEF(name, from, base)` | The same, taken from a built-in object of the engine |
