---
description: Objects with internal fields, templates, and hooks for property access.
outline: [2, 3]
---

# Host objects

Host objects have memory that the host lays out: internal fields that hold values or pointers. A template says how the objects made from it look and behave.

Declared in `quickjs-embed.h`. Needs `-DQJS_EMBED=ON`. See the [rules](./) for safepoints and badges.

## Kinds of host objects

### QJS_CLASS_* {#QJS_CLASS_HOST}

The class ids of host objects.

| Class | Objects |
|---|---|
| [`QJS_CLASS_HOST`](#QJS_CLASS_HOST) | With internal fields |
| `QJS_CLASS_HOST_EXOTIC` | With internal fields and interceptors |
| `QJS_CLASS_HOST_DATA` | With one pointer and no fields, from [`JS_NewHostData()`](#JS_NewHostData) |
| `QJS_CLASS_HOST_FUNCTION` | Functions from [`JS_NewHostFunction()`](./functions#JS_NewHostFunction) |
| `QJS_CLASS_HOST_CALLABLE` | As [`QJS_CLASS_HOST`](#QJS_CLASS_HOST), and can be called |
| `QJS_CLASS_HOST_CALLABLE_EXOTIC` | As `QJS_CLASS_HOST_EXOTIC`, and can be called |

### QJS_OBJECT_* offsets {#QJS_OBJECT_LAYOUT}

Where things are in an object, in bytes from the address that is the value of the object.

| Constant | Meaning |
|---|---|
| `QJS_OBJECT_CLASS_ID_OFFSET` | The class id, a `uint16_t`, in builds whose objects have 40 bytes; elsewhere it is that of the shape: use `qjs_class_id` |
| `QJS_OBJECT_DATA_OFFSET` | The start of the class data |
| `QJS_OBJECT_SIZE` | The size of an object without fields and properties |

### Layout of the fields {#QJS_FIELD_LAYOUT}

The class data of an object with internal fields starts at `QJS_OBJECT_DATA_OFFSET`:

| Offset | Content |
|---|---|
| `0` | Bits 0–7: the number of fields. Bits 8–15: the value bits of fields 0–7. Bits 16–63: a pointer of the host |
| `8`, `16` | Fields 0 and 1 |
| `24` and up | The other fields |
| After them | The `const QJSHostTemplate *` |
| After that, with more than 8 fields | The value bits of all fields, one 64-bit word for each 64 fields |

A field whose value bit is set holds a counted value that the collector marks. At first all fields are `undefined` and their value bits are clear. These objects never move.

### qjs_is_object {#qjs_is_object}

```c
static inline bool qjs_is_object(JSValueConst v);
```

<Badge type="info" text="not a safepoint" />

Checks whether a value is an object.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for an object.

### qjs_class_id {#qjs_class_id}

```c
static inline unsigned qjs_class_id(JSValueConst obj);
```

<Badge type="info" text="not a safepoint" />

Returns the class id of an object.

| Parameter | Description |
|---|---|
| `obj` | The object. It must be one. |

**Returns** The class id, such as [`QJS_CLASS_HOST`](#QJS_CLASS_HOST).

### qjs_is_host_object {#qjs_is_host_object}

```c
static inline bool qjs_is_host_object(JSValueConst v);
```

<Badge type="info" text="not a safepoint" />

Checks whether a value is an object with internal fields.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** `true` for the classes with fields, `false` for all else.

## Making host objects

### QJSHostTemplate {#QJSHostTemplate}

```c
typedef struct QJSHostTemplate {
    uint32_t depth;
    int32_t n_fields;
    const struct QJSHostTemplate *const *chain;
    const struct QJSInterceptors *interceptors;
    void *host;
    const struct QJSHostFn *call;
} QJSHostTemplate;
```

Describes objects of one kind. Its address is its identity: it never moves, and once something was made from it, it has to live until the runtime is freed.

| Field | Description |
|---|---|
| `depth` | The number of ancestors. |
| `n_fields` | The number of internal fields, at most 255. |
| `chain` | The ancestors, starting with the oldest. `chain[depth]` is the template itself. |
| `interceptors` | Hooks for property access, or `NULL`. |
| `host` | A pointer of the host. |
| `call` | Makes the objects callable: `typeof` gives `"function"`, and a call or `new` runs this function with the object as `this`. `NULL` when they cannot be called. The owner of the template counts `call->data`. |

### JS_NewHostObject {#JS_NewHostObject}

```c
JSValue JS_NewHostObject(
    JSContext *ctx,
    const QJSHostTemplate *t,
    JSValueConst proto
);
```

Creates an object with internal fields.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `t` | The template. |
| `proto` | The prototype. |

**Returns** The object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### qjs_host_template {#qjs_host_template}

```c
static inline const QJSHostTemplate *qjs_host_template(JSValueConst obj);
```

<Badge type="info" text="not a safepoint" />

Returns the template of an object with internal fields.

| Parameter | Description |
|---|---|
| `obj` | The object. [`qjs_is_host_object()`](#qjs_is_host_object) must be true for it. |

**Returns** The template.

### JS_SetHostFieldValue {#JS_SetHostFieldValue}

```c
void JS_SetHostFieldValue(JSContext *ctx, JSValueConst obj, int i, JSValue v);
```

Puts a value in a field, sets its value bit and frees what was there.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `i` | The index of the field. |
| `v` | The value. Consumed. |

### JS_SetHostFieldPointer {#JS_SetHostFieldPointer}

```c
void JS_SetHostFieldPointer(JSContext *ctx, JSValueConst obj, int i, void *p);
```

Puts a pointer in a field, clears its value bit and frees what was there.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `i` | The index of the field. |
| `p` | The pointer. |

### JS_NewHostData {#JS_NewHostData}

```c
JSValue JS_NewHostData(JSContext *ctx, void *payload, JSValueConst proto);
```

Creates a small object that carries one pointer. It has room for two more words of the host.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `payload` | The pointer. |
| `proto` | The prototype, or `JS_NULL`. |

**Returns** The object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

## Cleaning up

### QJSHostHooks {#QJSHostHooks}

```c
typedef struct QJSHostHooks {
    void (*finalize)(JSRuntime *rt, JSValueConst obj, int class_id);
    void (*mark)(JSRuntime *rt, JSValueConst obj, int class_id,
                 JS_MarkFunc *mark_func);
} QJSHostHooks;
```

Called for all host objects but functions. The hooks run inside a collection: they may only call [`JS_FreeValueRT()`](../values#JS_FreeValueRT), [`JS_MarkValue()`](../memory#JS_MarkValue) and [`js_free_rt()`](../memory#js_free_rt), and may not touch the slots.

| Field | Description |
|---|---|
| `finalize` | Called when an object is freed. Its class data can still be read. May be `NULL`. |
| `mark` | Reports values that the host holds for an object with [`JS_MarkValue()`](../memory#JS_MarkValue). May be `NULL`. |

The engine itself marks and frees the fields that hold values.

### JS_SetHostHooks {#JS_SetHostHooks}

```c
void JS_SetHostHooks(JSRuntime *rt, const QJSHostHooks *hooks);
```

Sets the hooks of the runtime.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `hooks` | The hooks. They are not copied, so they have to stay valid as long as the runtime. |

## Interceptors

### QJSInterceptors {#QJSInterceptors}

```c
typedef struct QJSInterceptors {
    int (*get)(JSContext *ctx, JSValueConst holder, JSAtom name,
               JSValueConst receiver, JSValue *out);
    int (*set)(JSContext *ctx, JSValueConst holder, JSAtom name,
               JSValueConst value, JSValueConst receiver, bool strict);
    int (*query)(JSContext *ctx, JSValueConst holder, JSAtom name, int *flags);
    int (*descriptor)(JSContext *ctx, JSValueConst holder, JSAtom name,
                      JSPropertyDescriptor *out);
    int (*define)(JSContext *ctx, JSValueConst holder, JSAtom name,
                  JSValueConst value, JSValueConst getter, JSValueConst setter,
                  int flags);
    int (*remove)(JSContext *ctx, JSValueConst holder, JSAtom name, bool strict);
    int (*names)(JSContext *ctx, JSValueConst holder, JSPropertyEnum **tab,
                 uint32_t *len);
} QJSInterceptors;
```

Hooks that are asked before the properties of the object itself. Each may be `NULL`. They run code of the host, and may run code of the program.

| Field | Description |
|---|---|
| `get` | Reads a property and puts it in `*out`, as a new reference. |
| `set` | Writes a property. |
| `query` | Tells whether there is a property, and puts its `JS_PROP_WRITABLE`, `JS_PROP_ENUMERABLE` and `JS_PROP_CONFIGURABLE` flags in `*flags`. |
| `descriptor` | Describes a property in `*out`, with new references. |
| `define` | Defines a property. `flags` are those of [`JS_DefineProperty()`](../objects#JS_DefineProperty), with `JS_PROP_THROW` when a refusal will throw. |
| `remove` | Deletes a property. |
| `names` | Lists names in addition to those of the object. `*tab` is allocated with [`js_malloc()`](../memory#js_malloc), and its atoms are owned. `is_enumerable` tells whether `Object.keys()` and `for...in` show the name. |

They return:

| Result | Meaning |
|---|---|
| `0` | Not handled. The engine goes on as for any object |
| `1` | Handled |
| `2` | `set`, `define` and `remove` only: refused. That is a `TypeError` in strict code and for `Object.defineProperty()`, and `false` from `Reflect` |
| `-1` | An exception is pending |

## Going around interceptors

These functions work on the properties that an object really has. With a private symbol, those for own properties work on a proxy itself and run none of its traps.

### JS_GetRealProperty {#JS_GetRealProperty}

```c
int JS_GetRealProperty(
    JSContext *ctx,
    JSValueConst obj,
    JSAtom name,
    JSValue *out,
    int *flags
);
```

<Badge type="warning" text="runs user code" />

Reads a property of an object or its prototypes without asking any interceptor. A getter is called.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `name` | The name. |
| `out` | Receives the value. Free it with [`JS_FreeValue()`](../values#JS_FreeValue). |
| `flags` | Receives the `JS_PROP_*` flags. May be `NULL`. |

**Returns** `1` when it was found, `0` when there is none, `-1` with an exception.

### JS_GetRealOwnProperty {#JS_GetRealOwnProperty}

```c
int JS_GetRealOwnProperty(
    JSContext *ctx,
    JSPropertyDescriptor *desc,
    JSValueConst obj,
    JSAtom name
);
```

Describes an own property without asking an interceptor.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `desc` | Receives the description, as for [`JS_GetOwnProperty()`](../objects#JS_GetOwnProperty). |
| `obj` | The object. |
| `name` | The name. |

**Returns** `1` when it was found, `0` when there is none, `-1` with an exception.

### JS_DefineRealProperty {#JS_DefineRealProperty}

```c
int JS_DefineRealProperty(
    JSContext *ctx,
    JSValueConst obj,
    JSAtom name,
    JSValueConst value,
    JSValueConst getter,
    JSValueConst setter,
    int flags
);
```

Works like [`JS_DefineProperty()`](../objects#JS_DefineProperty) without asking an interceptor.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `name` | The name. |
| `value` | The value, for a data property. |
| `getter` | The getter, for an accessor. |
| `setter` | The setter, for an accessor. |
| `flags` | The [`JS_PROP_*` flags](../objects#JS_PROP), with `JS_PROP_HAS_*` for what is given. |

**Returns** `1` on success, `0` when it was refused, `-1` with an exception.

### JS_DeleteRealProperty {#JS_DeleteRealProperty}

```c
int JS_DeleteRealProperty(JSContext *ctx, JSValueConst obj, JSAtom name);
```

Deletes an own property without asking an interceptor.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `name` | The name. |

**Returns** `1` when it is gone or was not there, `0` when it was refused, `-1` with an exception.

## Writing as sloppy code

### JS_SetPropertySloppy {#JS_SetPropertySloppy}

```c
int JS_SetPropertySloppy(JSContext *ctx, JSValueConst obj, JSAtom name, JSValue v);
```

<Badge type="warning" text="runs user code" />

Writes a property the way code outside of strict mode does, where a refusal is no error.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `name` | The name. |
| `v` | The value. Consumed. |

**Returns** `1` when it was set, `0` when it was refused, `-1` with an exception.

### JS_SetIndexSloppy {#JS_SetIndexSloppy}

```c
int JS_SetIndexSloppy(JSContext *ctx, JSValueConst obj, uint32_t index, JSValue v);
```

<Badge type="warning" text="runs user code" />

Writes an element the way code outside of strict mode does.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `index` | The index. |
| `v` | The value. Consumed. |

**Returns** `1` when it was set, `0` when it was refused, `-1` with an exception.
