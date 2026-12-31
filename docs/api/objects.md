---
description: Create objects, arrays, proxies and dates, and read, write and define their properties.
outline: [2, 3]
---

# Objects and properties

Declared in `quickjs.h`.

Properties can be named with an atom, a C string, an integer or a value. The versions that take an atom are the fastest when you use the same name again and again.

## Creating objects

### JS_NewObject {#JS_NewObject}

```c
JSValue JS_NewObject(JSContext *ctx);
```

Makes an empty object, like `{}`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** The object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewObjectProto {#JS_NewObjectProto}

```c
JSValue JS_NewObjectProto(JSContext *ctx, JSValueConst proto);
```

Makes an empty object with a prototype of your choice, like `Object.create(proto)`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `proto` | An object, or `JS_NULL` for no prototype. |

**Returns** The object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewObjectClass {#JS_NewObjectClass}

```c
JSValue JS_NewObjectClass(JSContext *ctx, JSClassID class_id);
```

Makes an object of a [class](./classes). Its prototype is the one set with [`JS_SetClassProto()`](./classes#JS_SetClassProto).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `class_id` | The class. |

**Returns** The object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

Its opaque pointer is still unset. Set it with [`JS_SetOpaque()`](./classes#JS_SetOpaque).

### JS_NewObjectProtoClass {#JS_NewObjectProtoClass}

```c
JSValue JS_NewObjectProtoClass(
    JSContext *ctx,
    JSValueConst proto,
    JSClassID class_id
);
```

Makes an object of a [class](./classes) with a prototype of your choice.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `proto` | An object, or `JS_NULL` for no prototype. |
| `class_id` | The class. |

**Returns** The object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewObjectFrom {#JS_NewObjectFrom}

```c
JSValue JS_NewObjectFrom(
    JSContext *ctx,
    int count,
    const JSAtom *props,
    const JSValue *values
);
```

Makes an object with the given properties. They are writable, enumerable and configurable.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `count` | The number of properties. |
| `props` | The names. You keep them. |
| `values` | The values. All of them are consumed, also when the function fails. |

**Returns** The object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewObjectFromStr {#JS_NewObjectFromStr}

```c
JSValue JS_NewObjectFromStr(
    JSContext *ctx,
    int count,
    const char **props,
    const JSValue *values
);
```

Makes an object with the given properties, named with C strings.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `count` | The number of properties. |
| `props` | The names in UTF-8. |
| `values` | The values. All of them are consumed, also when the function fails. |

**Returns** The object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

```c
const char *names[] = { "x", "y" };
JSValue values[] = { JS_NewInt32(ctx, 1), JS_NewInt32(ctx, 2) };
JSValue point = JS_NewObjectFromStr(ctx, 2, names, values);
```

### JS_ToObject {#JS_ToObject}

```c
JSValue JS_ToObject(JSContext *ctx, JSValueConst val);
```

Converts a value to an object: a primitive value is wrapped, and an object is returned as it is.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** The object, or `JS_EXCEPTION` for `null` and `undefined`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_ToObjectString {#JS_ToObjectString}

```c
JSValue JS_ToObjectString(JSContext *ctx, JSValueConst val);
```

Returns what `Object.prototype.toString.call(val)` returns, for example `"[object Array]"`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |

**Returns** The string, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Reading properties

A getter can run user code, and so can a proxy.

### JS_GetProperty {#JS_GetProperty}

```c
JSValue JS_GetProperty(JSContext *ctx, JSValueConst this_obj, JSAtom prop);
```

Reads the property named by an atom.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object, or a primitive value. |
| `prop` | The name. You keep it. |

**Returns** The value, `JS_UNDEFINED` when there is no such property, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetPropertyStr {#JS_GetPropertyStr}

```c
JSValue JS_GetPropertyStr(JSContext *ctx, JSValueConst this_obj, const char *prop);
```

Reads the property named by a C string.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object, or a primitive value. |
| `prop` | The name in UTF-8. |

**Returns** The value, `JS_UNDEFINED` when there is no such property, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetPropertyUint32 {#JS_GetPropertyUint32}

```c
JSValue JS_GetPropertyUint32(JSContext *ctx, JSValueConst this_obj, uint32_t idx);
```

Reads an element by its index.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object, or a primitive value. |
| `idx` | The index. |

**Returns** The value, `JS_UNDEFINED` when there is no such element, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetPropertyInt64 {#JS_GetPropertyInt64}

```c
JSValue JS_GetPropertyInt64(JSContext *ctx, JSValueConst this_obj, int64_t idx);
```

Reads an element by an index of 64 bits.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object, or a primitive value. |
| `idx` | The index. |

**Returns** The value, `JS_UNDEFINED` when there is no such element, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetPropertyValue {#JS_GetPropertyValue}

```c
JSValue JS_GetPropertyValue(JSContext *ctx, JSValueConst this_obj, JSValue prop);
```

Reads the property named by a value, like `this_obj[prop]`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object, or a primitive value. |
| `prop` | The name. Consumed. |

**Returns** The value, `JS_UNDEFINED` when there is no such property, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_HasProperty {#JS_HasProperty}

```c
int JS_HasProperty(JSContext *ctx, JSValueConst this_obj, JSAtom prop);
```

Checks whether an object or one of its prototypes has a property, like `prop in obj`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object. |
| `prop` | The name. You keep it. |

**Returns** `1` when it has, `0` when not, `-1` with an exception.

## Writing properties

These functions assign like `obj.name = value` in strict code. They run setters, and throw a `TypeError` when the property cannot be written.

### JS_SetProperty {#JS_SetProperty}

```c
int JS_SetProperty(JSContext *ctx, JSValueConst this_obj, JSAtom prop, JSValue val);
```

Assigns to the property named by an atom.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object. |
| `prop` | The name. You keep it. |
| `val` | The value. Consumed. |

**Returns** `1`, or `-1` with an exception.

### JS_SetPropertyStr {#JS_SetPropertyStr}

```c
int JS_SetPropertyStr(
    JSContext *ctx,
    JSValueConst this_obj,
    const char *prop,
    JSValue val
);
```

Assigns to the property named by a C string.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object. |
| `prop` | The name in UTF-8. |
| `val` | The value. Consumed. |

**Returns** `1`, or `-1` with an exception.

```c
JSValue global = JS_GetGlobalObject(ctx);
JS_SetPropertyStr(ctx, global, "answer", JS_NewInt32(ctx, 42));
JS_FreeValue(ctx, global);
```

### JS_SetPropertyUint32 {#JS_SetPropertyUint32}

```c
int JS_SetPropertyUint32(
    JSContext *ctx,
    JSValueConst this_obj,
    uint32_t idx,
    JSValue val
);
```

Assigns to an element by its index.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object. |
| `idx` | The index. |
| `val` | The value. Consumed. |

**Returns** `1`, or `-1` with an exception.

### JS_SetPropertyInt64 {#JS_SetPropertyInt64}

```c
int JS_SetPropertyInt64(
    JSContext *ctx,
    JSValueConst this_obj,
    int64_t idx,
    JSValue val
);
```

Assigns to an element by an index of 64 bits.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object. |
| `idx` | The index. |
| `val` | The value. Consumed. |

**Returns** `1`, or `-1` with an exception.

### JS_SetPropertyValue {#JS_SetPropertyValue}

```c
int JS_SetPropertyValue(
    JSContext *ctx,
    JSValueConst this_obj,
    JSValue prop,
    JSValue val,
    int flags
);
```

Assigns to the property named by a value. You choose what happens when the write is refused.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object. |
| `prop` | The name. Consumed. |
| `val` | The value. Consumed. |
| `flags` | `JS_PROP_THROW` to throw when the write is refused, `JS_PROP_THROW_STRICT` to throw only in strict code, or `0`. |

**Returns** `1` when it was written, `0` when it was refused without an exception, `-1` with an exception.

## Defining properties

These functions create or change an own property, like `Object.defineProperty()`. They run no setters. `flags` is a combination of [`JS_PROP_*` flags](#JS_PROP).

### JS_DefinePropertyValue {#JS_DefinePropertyValue}

```c
int JS_DefinePropertyValue(
    JSContext *ctx,
    JSValueConst this_obj,
    JSAtom prop,
    JSValue val,
    int flags
);
```

Defines a property with a value.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object. |
| `prop` | The name. You keep it. |
| `val` | The value. Consumed. |
| `flags` | The attributes, often `JS_PROP_C_W_E`. Add `JS_PROP_THROW` to throw when the definition is refused. |

**Returns** `1` when it was defined, `0` when it was refused, `-1` with an exception.

### JS_DefinePropertyValueStr {#JS_DefinePropertyValueStr}

```c
int JS_DefinePropertyValueStr(
    JSContext *ctx,
    JSValueConst this_obj,
    const char *prop,
    JSValue val,
    int flags
);
```

Defines a property named by a C string, with a value.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object. |
| `prop` | The name in UTF-8. |
| `val` | The value. Consumed. |
| `flags` | The attributes, often `JS_PROP_C_W_E`. Add `JS_PROP_THROW` to throw when the definition is refused. |

**Returns** `1` when it was defined, `0` when it was refused, `-1` with an exception.

### JS_DefinePropertyValueUint32 {#JS_DefinePropertyValueUint32}

```c
int JS_DefinePropertyValueUint32(
    JSContext *ctx,
    JSValueConst this_obj,
    uint32_t idx,
    JSValue val,
    int flags
);
```

Defines an element with a value.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object. |
| `idx` | The index. |
| `val` | The value. Consumed. |
| `flags` | The attributes, often `JS_PROP_C_W_E`. Add `JS_PROP_THROW` to throw when the definition is refused. |

**Returns** `1` when it was defined, `0` when it was refused, `-1` with an exception.

### JS_DefinePropertyGetSet {#JS_DefinePropertyGetSet}

```c
int JS_DefinePropertyGetSet(
    JSContext *ctx,
    JSValueConst this_obj,
    JSAtom prop,
    JSValue getter,
    JSValue setter,
    int flags
);
```

Defines a property with a getter and a setter.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object. |
| `prop` | The name. You keep it. |
| `getter` | A function, or `JS_UNDEFINED`. Consumed. |
| `setter` | A function, or `JS_UNDEFINED`. Consumed. |
| `flags` | `JS_PROP_CONFIGURABLE` and `JS_PROP_ENUMERABLE`. Add `JS_PROP_THROW` to throw when the definition is refused. |

**Returns** `1` when it was defined, `0` when it was refused, `-1` with an exception.

### JS_DefineProperty {#JS_DefineProperty}

```c
int JS_DefineProperty(
    JSContext *ctx,
    JSValueConst this_obj,
    JSAtom prop,
    JSValueConst val,
    JSValueConst getter,
    JSValueConst setter,
    int flags
);
```

Defines a property and says exactly which parts of it change. The other functions of this group are built on it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The object. |
| `prop` | The name. You keep it. |
| `val` | The value. Used with `JS_PROP_HAS_VALUE`. |
| `getter` | The getter. Used with `JS_PROP_HAS_GET`. |
| `setter` | The setter. Used with `JS_PROP_HAS_SET`. |
| `flags` | The attributes, and a `JS_PROP_HAS_*` flag for each part that is given. |

**Returns** `1` when it was defined, `0` when it was refused, `-1` with an exception.

### JS_PROP_* flags {#JS_PROP}

| Flag | Meaning |
|---|---|
| `JS_PROP_CONFIGURABLE` | The property can be deleted and defined again |
| `JS_PROP_WRITABLE` | The value can be changed |
| `JS_PROP_ENUMERABLE` | `for...in` and `Object.keys()` list the property |
| `JS_PROP_C_W_E` | All three |
| `JS_PROP_GETSET` | In a descriptor: the property has a getter and a setter |
| `JS_PROP_HAS_CONFIGURABLE` | `JS_PROP_CONFIGURABLE` is given, set or not |
| `JS_PROP_HAS_WRITABLE` | `JS_PROP_WRITABLE` is given, set or not |
| `JS_PROP_HAS_ENUMERABLE` | `JS_PROP_ENUMERABLE` is given, set or not |
| `JS_PROP_HAS_VALUE` | A value is given |
| `JS_PROP_HAS_GET` | A getter is given |
| `JS_PROP_HAS_SET` | A setter is given |
| `JS_PROP_THROW` | Throw a `TypeError` instead of returning `0` |
| `JS_PROP_THROW_STRICT` | Throw a `TypeError` instead of returning `0`, in strict code |

## Deleting properties

### JS_DeleteProperty {#JS_DeleteProperty}

```c
int JS_DeleteProperty(JSContext *ctx, JSValueConst obj, JSAtom prop, int flags);
```

Deletes a property, like `delete obj.name`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `prop` | The name. You keep it. |
| `flags` | `JS_PROP_THROW` to throw when the property cannot be deleted, `JS_PROP_THROW_STRICT` to throw only in strict code, or `0`. |

**Returns** `1` when the property is gone or was not there, `0` when it cannot be deleted, `-1` with an exception.

## Listing own properties

### JS_GetOwnPropertyNames {#JS_GetOwnPropertyNames}

```c
int JS_GetOwnPropertyNames(
    JSContext *ctx,
    JSPropertyEnum **ptab,
    uint32_t *plen,
    JSValueConst obj,
    int flags
);
```

Lists the names of the own properties of an object.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `ptab` | Receives an array of names. Free it with [`JS_FreePropertyEnum()`](#JS_FreePropertyEnum). |
| `plen` | Receives the number of names. |
| `obj` | The object. Anything else throws a `TypeError`. |
| `flags` | A combination of [`JS_GPN_*` flags](#JS_GPN). |

**Returns** `0`, or `-1` with an exception.

```c
JSPropertyEnum *tab;
uint32_t len;
if (JS_GetOwnPropertyNames(ctx, &tab, &len, obj,
                           JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0)
    return JS_EXCEPTION;
for (uint32_t i = 0; i < len; i++) {
    const char *name = JS_AtomToCString(ctx, tab[i].atom);
    /* ... */
    JS_FreeCString(ctx, name);
}
JS_FreePropertyEnum(ctx, tab, len);
```

### JS_GPN_* flags {#JS_GPN}

| Flag | Meaning |
|---|---|
| `JS_GPN_STRING_MASK` | List names that are strings |
| `JS_GPN_SYMBOL_MASK` | List names that are symbols |
| `JS_GPN_PRIVATE_MASK` | List private names |
| `JS_GPN_ENUM_ONLY` | List enumerable properties only |
| `JS_GPN_SET_ENUM` | Fill in `is_enumerable` of each [`JSPropertyEnum`](#JSPropertyEnum) |

### JSPropertyEnum {#JSPropertyEnum}

```c
typedef struct JSPropertyEnum {
    bool is_enumerable;
    JSAtom atom;
} JSPropertyEnum;
```

One name from [`JS_GetOwnPropertyNames()`](#JS_GetOwnPropertyNames).

| Field | Description |
|---|---|
| `is_enumerable` | Whether the property is enumerable. Valid with `JS_GPN_SET_ENUM`. |
| `atom` | The name. [`JS_FreePropertyEnum()`](#JS_FreePropertyEnum) frees it. |

### JS_FreePropertyEnum {#JS_FreePropertyEnum}

```c
void JS_FreePropertyEnum(JSContext *ctx, JSPropertyEnum *tab, uint32_t len);
```

Frees a list of names, with the atoms in it.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `tab` | The list. |
| `len` | The number of names. |

### JS_GetOwnProperty {#JS_GetOwnProperty}

```c
int JS_GetOwnProperty(
    JSContext *ctx,
    JSPropertyDescriptor *desc,
    JSValueConst obj,
    JSAtom prop
);
```

Describes an own property, like `Object.getOwnPropertyDescriptor()`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `desc` | Receives the description. `NULL` to only check whether the property is there. |
| `obj` | The object. Anything else throws a `TypeError`. |
| `prop` | The name. You keep it. |

**Returns** `1` when the property exists, `0` when not, `-1` with an exception.

After `1`, free `value`, `getter` and `setter` of the description with [`JS_FreeValue()`](./values#JS_FreeValue).

### JSPropertyDescriptor {#JSPropertyDescriptor}

```c
typedef struct JSPropertyDescriptor {
    int flags;
    JSValue value;
    JSValue getter;
    JSValue setter;
} JSPropertyDescriptor;
```

Describes a property.

| Field | Description |
|---|---|
| `flags` | A combination of [`JS_PROP_*` flags](#JS_PROP). `JS_PROP_GETSET` is set for a property with a getter and a setter. |
| `value` | The value, or `JS_UNDEFINED` for a property with a getter and a setter. |
| `getter` | The getter, or `JS_UNDEFINED`. |
| `setter` | The setter, or `JS_UNDEFINED`. |

## Prototype and integrity

### JS_GetPrototype {#JS_GetPrototype}

```c
JSValue JS_GetPrototype(JSContext *ctx, JSValueConst val);
```

Returns the prototype of a value, like `Object.getPrototypeOf()`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The object, or a primitive value. |

**Returns** The prototype, `JS_NULL` when there is none, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_SetPrototype {#JS_SetPrototype}

```c
int JS_SetPrototype(JSContext *ctx, JSValueConst obj, JSValueConst proto_val);
```

Changes the prototype of an object, like `Object.setPrototypeOf()`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `proto_val` | An object, or `JS_NULL`. |

**Returns** `1`, or `-1` with an exception.

### JS_IsExtensible {#JS_IsExtensible}

```c
int JS_IsExtensible(JSContext *ctx, JSValueConst obj);
```

Checks whether properties can be added to an object.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |

**Returns** `1` when they can, `0` when not or when `obj` is no object, `-1` with an exception.

### JS_PreventExtensions {#JS_PreventExtensions}

```c
int JS_PreventExtensions(JSContext *ctx, JSValueConst obj);
```

Stops new properties from being added to an object.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |

**Returns** `1` on success, `0` when it is refused or `obj` is no object, `-1` with an exception.

### JS_SealObject {#JS_SealObject}

```c
int JS_SealObject(JSContext *ctx, JSValueConst obj);
```

Seals an object, like `Object.seal()`: properties can be neither added nor deleted.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |

**Returns** `1`, or `-1` with an exception.

### JS_FreezeObject {#JS_FreezeObject}

```c
int JS_FreezeObject(JSContext *ctx, JSValueConst obj);
```

Freezes an object, like `Object.freeze()`: properties can be neither added, deleted nor changed.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |

**Returns** `1`, or `-1` with an exception.

### JS_IsInstanceOf {#JS_IsInstanceOf}

```c
int JS_IsInstanceOf(JSContext *ctx, JSValueConst val, JSValueConst obj);
```

Checks whether a value is an instance of a class, like `val instanceof obj`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `val` | The value. |
| `obj` | The constructor. |

**Returns** `1` when it is, `0` when not, `-1` with an exception.

### JS_SetIsHTMLDDA {#JS_SetIsHTMLDDA}

```c
void JS_SetIsHTMLDDA(JSContext *ctx, JSValueConst obj);
```

Makes an object behave like `document.all` in a browser: `typeof` gives `"undefined"`, and it is loosely equal to `null`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. Anything else is ignored. |

## Arrays

### JS_NewArray {#JS_NewArray}

```c
JSValue JS_NewArray(JSContext *ctx);
```

Makes an empty array.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** The array, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_NewArrayFrom {#JS_NewArrayFrom}

```c
JSValue JS_NewArrayFrom(JSContext *ctx, int count, const JSValue *values);
```

Makes an array from a list of values.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `count` | The number of values. |
| `values` | The values. All of them are consumed, also when the function fails. |

**Returns** The array, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_IsArray {#JS_IsArray}

```c
bool JS_IsArray(JSValueConst val);
```

Checks whether a value is an array.

| Parameter | Description |
|---|---|
| `val` | The value. |

**Returns** `true` for an array, `false` for a proxy of one. Look behind a proxy with [`JS_GetProxyTarget()`](#JS_GetProxyTarget).

### JS_GetLength {#JS_GetLength}

```c
int JS_GetLength(JSContext *ctx, JSValueConst obj, int64_t *pres);
```

Reads the `length` property and converts it to an integer. Works for every object that has one.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `pres` | Receives the length. |

**Returns** `0`, or `-1` with an exception.

### JS_SetLength {#JS_SetLength}

```c
int JS_SetLength(JSContext *ctx, JSValueConst obj, int64_t len);
```

Assigns to the `length` property.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `len` | The new length. |

**Returns** `1`, or `-1` with an exception.

## Proxies

### JS_NewProxy {#JS_NewProxy}

```c
JSValue JS_NewProxy(JSContext *ctx, JSValueConst target, JSValueConst handler);
```

Makes a proxy, like `new Proxy(target, handler)`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `target` | The object behind the proxy. |
| `handler` | The object with the traps. |

**Returns** The proxy, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_IsProxy {#JS_IsProxy}

```c
bool JS_IsProxy(JSValueConst val);
```

Checks whether a value is a proxy. Scripts cannot find that out.

| Parameter | Description |
|---|---|
| `val` | The value. |

**Returns** `true` for a proxy.

### JS_GetProxyTarget {#JS_GetProxyTarget}

```c
JSValue JS_GetProxyTarget(JSContext *ctx, JSValueConst proxy);
```

Returns the object behind a proxy, which can be a proxy again.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `proxy` | The proxy. |

**Returns** The target, or `JS_EXCEPTION` when the value is no proxy or was revoked. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetProxyHandler {#JS_GetProxyHandler}

```c
JSValue JS_GetProxyHandler(JSContext *ctx, JSValueConst proxy);
```

Returns the object with the traps of a proxy.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `proxy` | The proxy. |

**Returns** The handler, or `JS_EXCEPTION` when the value is no proxy or was revoked. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Dates

### JS_NewDate {#JS_NewDate}

```c
JSValue JS_NewDate(JSContext *ctx, double epoch_ms);
```

Makes a `Date`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `epoch_ms` | Milliseconds since the start of 1970 in UTC. `NaN` gives an invalid date. |

**Returns** The date, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_IsDate {#JS_IsDate}

```c
bool JS_IsDate(JSValueConst v);
```

Checks whether a value is a `Date`.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for a `Date`.

## Testing for built-in objects

Tests for functions, errors, promises and buffers are on their own pages: [`JS_IsFunction()`](./functions#JS_IsFunction), [`JS_IsError()`](./errors#JS_IsError), [`JS_IsPromise()`](./promises#JS_IsPromise), [`JS_IsArrayBuffer()`](./buffers#JS_IsArrayBuffer) and [`JS_IsDataView()`](./buffers#JS_IsDataView).

### JS_IsRegExp {#JS_IsRegExp}

```c
bool JS_IsRegExp(JSValueConst val);
```

Checks whether a value is a `RegExp`.

| Parameter | Description |
|---|---|
| `val` | The value. |

**Returns** `true` for a `RegExp`.

### JS_IsMap {#JS_IsMap}

```c
bool JS_IsMap(JSValueConst val);
```

Checks whether a value is a `Map`.

| Parameter | Description |
|---|---|
| `val` | The value. |

**Returns** `true` for a `Map`.

### JS_IsSet {#JS_IsSet}

```c
bool JS_IsSet(JSValueConst val);
```

Checks whether a value is a `Set`.

| Parameter | Description |
|---|---|
| `val` | The value. |

**Returns** `true` for a `Set`.

### JS_IsWeakMap {#JS_IsWeakMap}

```c
bool JS_IsWeakMap(JSValueConst val);
```

Checks whether a value is a `WeakMap`.

| Parameter | Description |
|---|---|
| `val` | The value. |

**Returns** `true` for a `WeakMap`.

### JS_IsWeakSet {#JS_IsWeakSet}

```c
bool JS_IsWeakSet(JSValueConst val);
```

Checks whether a value is a `WeakSet`.

| Parameter | Description |
|---|---|
| `val` | The value. |

**Returns** `true` for a `WeakSet`.

### JS_IsWeakRef {#JS_IsWeakRef}

```c
bool JS_IsWeakRef(JSValueConst val);
```

Checks whether a value is a `WeakRef`.

| Parameter | Description |
|---|---|
| `val` | The value. |

**Returns** `true` for a `WeakRef`.

## JSON

### JS_ParseJSON {#JS_ParseJSON}

```c
JSValue JS_ParseJSON(
    JSContext *ctx,
    const char *buf,
    size_t buf_len,
    const char *filename
);
```

Parses JSON text.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buf` | The text in UTF-8. `buf[buf_len]` has to be zero. |
| `buf_len` | The length in bytes, without that zero. |
| `filename` | File name shown in error messages and stack traces. |

**Returns** The value, or `JS_EXCEPTION` with a `SyntaxError`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_ParseJSONText {#JS_ParseJSONText}

```c
JSValue JS_ParseJSONText(JSContext *ctx, JSValueConst text, int flags);
```

Parses the JSON text in a string value, like `JSON.parse()`. The text is read where it is, without a copy.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `text` | The text. Other values are converted to a string. |
| `flags` | `0`, or `JS_PARSE_JSON_SHARE`: a string value that is at least half of the text is no copy, it keeps the text in memory. This saves memory when one large value (a document, encrypted data) is most of the text. A runtime with a [memory target](../performance/memory#a-memory-target-js_setmemorytarget) always does this. |

**Returns** The value, or `JS_EXCEPTION` with a `SyntaxError`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_JSONStringify {#JS_JSONStringify}

```c
JSValue JS_JSONStringify(
    JSContext *ctx,
    JSValueConst obj,
    JSValueConst replacer,
    JSValueConst space0
);
```

Converts a value to JSON text, like `JSON.stringify()`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The value. |
| `replacer` | A function or an array of names, or `JS_UNDEFINED`. |
| `space0` | The indentation, a number or a string, or `JS_UNDEFINED`. |

**Returns** The string, `JS_UNDEFINED` when the value has no JSON form, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).
