---
description: Wrap C structures in JavaScript objects.
outline: [2, 3]
---

# Classes

A class connects a JavaScript object with a C structure through an opaque pointer. Register it once for each runtime, and set its prototype once for each context.

```c
static JSClassID point_class_id;

static void point_finalizer(JSRuntime *rt, JSValueConst val)
{
    js_free_rt(rt, JS_GetOpaque(val, point_class_id));
}

static const JSClassDef point_class = {
    .class_name = "Point",
    .finalizer = point_finalizer,
};

JS_NewClassID(rt, &point_class_id);
JS_NewClass(rt, point_class_id, &point_class);
JS_SetClassProto(ctx, point_class_id, proto);

JSValue obj = JS_NewObjectClass(ctx, point_class_id);
JS_SetOpaque(obj, point);
```

Declared in `quickjs.h`.

## Registering a class

### JSClassID {#JSClassID}

```c
typedef uint32_t JSClassID;
```

The number of a class in a runtime. `JS_INVALID_CLASS_ID`, which is `0`, stands for none.

### JS_NewClassID {#JS_NewClassID}

```c
JSClassID JS_NewClassID(JSRuntime *rt, JSClassID *pclass_id);
```

Gives a class its number.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `pclass_id` | Where the number is kept, usually a `static` variable that starts at `0`. Any other number in it is kept. |

**Returns** The number, also written to `*pclass_id`.

When several runtimes share the variable, set it before a second thread is started.

### JS_NewClass {#JS_NewClass}

```c
int JS_NewClass(JSRuntime *rt, JSClassID class_id, const JSClassDef *class_def);
```

Registers a class with a runtime.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `class_id` | The number from [`JS_NewClassID()`](#JS_NewClassID). |
| `class_def` | The description of the class. |

**Returns** `0`, or `-1` when there is not enough memory or the number is taken in this runtime.

### JSClassDef {#JSClassDef}

```c
typedef struct JSClassDef {
    const char *class_name;
    JSClassFinalizer *finalizer;
    JSClassGCMark *gc_mark;
    JSClassCall *call;
    JSClassExoticMethods *exotic;
} JSClassDef;
```

Describes a class.

| Field | Description |
|---|---|
| `class_name` | The name, in ASCII. |
| `finalizer` | Frees what an object holds. May be `NULL`. |
| `gc_mark` | Tells the collector which values an object holds. Needed when the C structure keeps a [`JSValue`](./values#JSValue). May be `NULL`. |
| `call` | Makes the objects callable. May be `NULL`. |
| `exotic` | Takes over access to properties. May be `NULL`. |

### JS_IsRegisteredClass {#JS_IsRegisteredClass}

```c
bool JS_IsRegisteredClass(JSRuntime *rt, JSClassID class_id);
```

Checks whether a class is registered with a runtime.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `class_id` | The class. |

**Returns** `true` when it is.

### JS_GetClassName {#JS_GetClassName}

```c
JSAtom JS_GetClassName(JSRuntime *rt, JSClassID class_id);
```

Returns the name of a class.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `class_id` | The class. |

**Returns** The name as an atom, or `JS_ATOM_NULL` when there is no such class. Free it with [`JS_FreeAtomRT()`](./strings#JS_FreeAtomRT).

### JS_GetClassID {#JS_GetClassID}

```c
JSClassID JS_GetClassID(JSValueConst v);
```

Returns the class of an object.

| Parameter | Description |
|---|---|
| `v` | The value. |

**Returns** The class, or `JS_INVALID_CLASS_ID` when `v` is no object.

## Prototype

### JS_SetClassProto {#JS_SetClassProto}

```c
void JS_SetClassProto(JSContext *ctx, JSClassID class_id, JSValue obj);
```

Sets the prototype of new objects of a class in one context.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `class_id` | The class. It has to be registered. |
| `obj` | The prototype object. Consumed. |

### JS_GetClassProto {#JS_GetClassProto}

```c
JSValue JS_GetClassProto(JSContext *ctx, JSClassID class_id);
```

Returns the prototype set with [`JS_SetClassProto()`](#JS_SetClassProto).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `class_id` | The class. It has to be registered. |

**Returns** The prototype, or `JS_NULL` when none was set. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Opaque pointer

### JS_SetOpaque {#JS_SetOpaque}

```c
int JS_SetOpaque(JSValueConst obj, void *opaque);
```

Connects an object with a C pointer.

| Parameter | Description |
|---|---|
| `obj` | An object of a class of yours. Built-in objects are refused. |
| `opaque` | The pointer. |

**Returns** `0`, or `-1` when `obj` is no such object. No exception is thrown.

### JS_GetOpaque {#JS_GetOpaque}

```c
void *JS_GetOpaque(JSValueConst obj, JSClassID class_id);
```

Reads the C pointer of an object.

| Parameter | Description |
|---|---|
| `obj` | The object. |
| `class_id` | The class that the object should have. |

**Returns** The pointer, or `NULL` when `obj` is of another class or its pointer is unset. No exception is thrown.

### JS_GetOpaque2 {#JS_GetOpaque2}

```c
void *JS_GetOpaque2(JSContext *ctx, JSValueConst obj, JSClassID class_id);
```

Reads the C pointer of an object and throws when there is none. Use it for `this` in methods.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The object. |
| `class_id` | The class that the object should have. |

**Returns** The pointer, or `NULL` with a `TypeError` when `obj` is of another class or its pointer is unset.

### JS_GetAnyOpaque {#JS_GetAnyOpaque}

```c
void *JS_GetAnyOpaque(JSValueConst obj, JSClassID *class_id);
```

Reads the C pointer of an object of any class.

| Parameter | Description |
|---|---|
| `obj` | The object. |
| `class_id` | Receives the class, or `JS_INVALID_CLASS_ID` when `obj` is no object. Must not be `NULL`. |

**Returns** The pointer, or `NULL`. For a built-in object it points to data of the engine, so check the class first.

## Callbacks

### JSClassFinalizer {#JSClassFinalizer}

```c
typedef void JSClassFinalizer(JSRuntime *rt, JSValueConst val);
```

Frees what an object holds, when the object is freed. It must not run JavaScript.

| Parameter | Description |
|---|---|
| `rt` | The runtime. Use the `_rt` functions to free memory and values. |
| `val` | The object. |

### JSClassGCMark {#JSClassGCMark}

```c
typedef void JSClassGCMark(JSRuntime *rt, JSValueConst val,
                           JS_MarkFunc *mark_func);
```

Tells the collector which values an object holds. Call [`JS_MarkValue()`](./memory#JS_MarkValue) for each of them.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `val` | The object. |
| `mark_func` | Pass it on to [`JS_MarkValue()`](./memory#JS_MarkValue). |

### JSClassCall {#JSClassCall}

```c
typedef JSValue JSClassCall(JSContext *ctx, JSValueConst func_obj,
                            JSValueConst this_val, int argc,
                            JSValueConst *argv, int flags);
```

Runs when an object of the class is called.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func_obj` | The object that is called. |
| `this_val` | The value of `this`, or `new.target` for a constructor call. |
| `argc` | The number of arguments. |
| `argv` | The arguments. Do not free them. |
| `flags` | `JS_CALL_FLAG_CONSTRUCTOR` is set for a call with `new`. Those only happen after [`JS_SetConstructorBit()`](./functions#JS_SetConstructorBit). |

**Returns** A value that the caller owns, or `JS_EXCEPTION` after throwing an error.

### JSClassExoticMethods {#JSClassExoticMethods}

```c
typedef struct JSClassExoticMethods {
    int (*get_own_property)(JSContext *ctx, JSPropertyDescriptor *desc,
                             JSValueConst obj, JSAtom prop);
    int (*get_own_property_names)(JSContext *ctx, JSPropertyEnum **ptab,
                                  uint32_t *plen, JSValueConst obj);
    int (*delete_property)(JSContext *ctx, JSValueConst obj, JSAtom prop);
    int (*define_own_property)(JSContext *ctx, JSValueConst this_obj,
                               JSAtom prop, JSValueConst val,
                               JSValueConst getter, JSValueConst setter,
                               int flags);
    int (*has_property)(JSContext *ctx, JSValueConst obj, JSAtom atom);
    JSValue (*get_property)(JSContext *ctx, JSValueConst obj, JSAtom atom,
                            JSValueConst receiver);
    int (*set_property)(JSContext *ctx, JSValueConst obj, JSAtom atom,
                        JSValueConst value, JSValueConst receiver, int flags);
} JSClassExoticMethods;
```

Takes over access to the properties of the objects of a class. Each member may be `NULL`. The last three can be built from the others, so they are rarely needed.

| Field | Description |
|---|---|
| `get_own_property` | Finds an own property and fills in `desc` unless it is `NULL`. Returns `1`, `0` when there is none, or `-1` with an exception. |
| `get_own_property_names` | Lists the names in an array made with [`js_malloc()`](./memory#js_malloc). Returns `0`, or `-1` with an exception. |
| `delete_property` | Deletes a property. Returns `1`, `0` when it is refused, or a negative number with an exception. |
| `define_own_property` | Defines a property. Returns `1`, `0` when it is refused, or a negative number with an exception. |
| `has_property` | Checks for a property. Returns `1`, `0`, or a negative number with an exception. |
| `get_property` | Reads a property. `receiver` is the object that the script used. |
| `set_property` | Writes a property. Returns `1`, `0` when it is refused, or a negative number with an exception. |
