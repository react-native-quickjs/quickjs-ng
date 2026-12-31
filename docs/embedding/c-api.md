# C API

This guide explains how to use TurboJS from C: how values work, how to run code, and how to give JavaScript your own functions, classes and modules. Everything here is in `quickjs.h`.

For one function at a time, with its parameters and return value, use the [API reference](../api/). Hosts such as browsers and servers, which need more control, find it in [Deep embedding](./deep-embedding).

## Runtimes and contexts

```c
JSRuntime *rt = JS_NewRuntime();
JSContext *ctx = JS_NewContext(rt);

/* ... run code ... */

JS_FreeContext(ctx);
JS_FreeRuntime(rt);
```

- A **runtime** ([`JSRuntime`](../api/runtime#JSRuntime)) has the heap, the garbage collector and the compiled code. A program can have several. They share nothing, so an object of one runtime must never reach another.
- A **context** ([`JSContext`](../api/context#JSContext)) has a global object with its own `Object`, `Array`, `Promise` and so on, like a page in a browser. Contexts of the same runtime can use each other's objects.

Free all values first, then the contexts, then the runtime. [`JS_NewRuntime()`](../api/runtime#JS_NewRuntime) and [`JS_NewContext()`](../api/context#JS_NewContext) return `NULL` if there is not enough memory.

API: [Runtime](../api/runtime), [Contexts](../api/context)

### Threads

Only one thread at a time may use a runtime and what belongs to it. For JavaScript on several threads, give each its own runtime. To move a runtime to another thread, make sure the old thread no longer uses it, then call [`JS_UpdateStackTop()`](../api/runtime#JS_UpdateStackTop) on the new one.

A few functions can be called from any thread. The reference marks them with the badge *any thread*.

## Values

A [`JSValue`](../api/values#JSValue) is any JavaScript value: a number, a string, an object. Strings and objects are counted: each `JSValue` you own keeps them alive until you free it.

| You have | What to do |
|---|---|
| A `JSValue` that a function returned | It is yours. Free it with [`JS_FreeValue()`](../api/values#JS_FreeValue) |
| A [`JSValueConst`](../api/values#JSValueConst) parameter, such as `argv[0]` | It is borrowed. Don't free it |
| A borrowed value that you want to keep | Make it yours with [`JS_DupValue()`](../api/values#JS_DupValue) |
| A value you pass to a parameter of type `JSValue` | The function takes it, also when it fails. Don't free it |
| A value you pass to a parameter of type `JSValueConst` | It stays yours |

[`JS_SetPropertyStr()`](../api/objects#JS_SetPropertyStr) is a function that takes its value:

```c
JSValue obj = JS_NewObject(ctx);
JSValue name = JS_NewString(ctx, "box");

JS_SetPropertyStr(ctx, obj, "name", JS_DupValue(ctx, name)); /* takes the copy */
JS_SetPropertyStr(ctx, obj, "size", JS_NewInt32(ctx, 3));    /* takes the number */

JS_FreeValue(ctx, name); /* the original is still ours */
JS_FreeValue(ctx, obj);
```

Numbers, booleans, `null` and `undefined` need no counting, but you can free them like any other value.

### Convert between C and JavaScript

| C type | To JavaScript | From JavaScript |
|---|---|---|
| `bool` | [`JS_NewBool()`](../api/values#JS_NewBool) | [`JS_ToBool()`](../api/values#JS_ToBool) |
| `int32_t` | [`JS_NewInt32()`](../api/values#JS_NewInt32) | [`JS_ToInt32()`](../api/values#JS_ToInt32) |
| `int64_t` | [`JS_NewInt64()`](../api/values#JS_NewInt64) | [`JS_ToInt64()`](../api/values#JS_ToInt64) |
| `double` | [`JS_NewFloat64()`](../api/values#JS_NewFloat64) | [`JS_ToFloat64()`](../api/values#JS_ToFloat64) |
| `int64_t` as `BigInt` | [`JS_NewBigInt64()`](../api/values#JS_NewBigInt64) | [`JS_ToBigInt64()`](../api/values#JS_ToBigInt64) |
| `char *` (UTF-8) | [`JS_NewString()`](../api/strings#JS_NewString), [`JS_NewStringLen()`](../api/strings#JS_NewStringLen) | [`JS_ToCString()`](../api/strings#JS_ToCString), [`JS_ToCStringLen()`](../api/strings#JS_ToCStringLen) |
| bytes | [`JS_NewArrayBufferCopy()`](../api/buffers#JS_NewArrayBufferCopy) | [`JS_GetArrayBuffer()`](../api/buffers#JS_GetArrayBuffer) |

- The functions for numbers write to a pointer and return `-1` if the conversion threw an error.
- `JS_ToCString()` returns `NULL` on error. Free its result with [`JS_FreeCString()`](../api/strings#JS_FreeCString).
- To test a value without converting it, use [`JS_IsNumber()`](../api/values#JS_IsNumber), [`JS_IsString()`](../api/values#JS_IsString), [`JS_IsObject()`](../api/values#JS_IsObject), [`JS_IsFunction()`](../api/functions#JS_IsFunction) and so on.

API: [Values](../api/values), [Strings](../api/strings), [Objects](../api/objects), [Buffers](../api/buffers)

### Finding leaks

A value you forgot to free keeps its memory until the runtime is freed. In a build with `-DQJS_ENABLE_DUMPS`, set the flag [`JS_DUMP_LEAKS`](../api/runtime#JS_DUMP), and [`JS_FreeRuntime()`](../api/runtime#JS_FreeRuntime) prints what is left:

```c
JS_SetDumpFlags(rt, JS_DUMP_LEAKS);
```

## Evaluating code and handling exceptions

A function that can fail returns [`JS_EXCEPTION`](../api/values#special-values), or `-1` if it returns an `int`, or `NULL` if it returns a pointer. The error itself waits in the context until you take it with [`JS_GetException()`](../api/errors#JS_GetException):

```c
const char *code = "JSON.parse('{invalid}')";
JSValue val = JS_Eval(ctx, code, strlen(code), "input.js", JS_EVAL_TYPE_GLOBAL);

if (JS_IsException(val)) {
    JSValue exc = JS_GetException(ctx);
    const char *str = JS_ToCString(ctx, exc);
    fprintf(stderr, "Uncaught %s\n", str ? str : "<exception>");
    JS_FreeCString(ctx, str);

    JSValue stack = JS_GetPropertyStr(ctx, exc, "stack");
    if (!JS_IsUndefined(stack)) {
        const char *st = JS_ToCString(ctx, stack);
        if (st) fprintf(stderr, "%s\n", st);
        JS_FreeCString(ctx, st);
    }
    JS_FreeValue(ctx, stack);
    JS_FreeValue(ctx, exc);
} else {
    /* use val */
    JS_FreeValue(ctx, val);
}
```

- The text must have a zero byte after its last character, although you also pass the length.
- [`JS_EVAL_TYPE_GLOBAL`](../api/eval#JS_EVAL) runs a classic script and returns the value of its last expression.
- `JS_EVAL_TYPE_MODULE` runs an ES module and returns a promise. See [Promises and the event loop](#promises-and-the-event-loop).
- In your own C function, don't take the error. Return `JS_EXCEPTION`, and the JavaScript caller gets it.

To throw an error yourself, use [`JS_ThrowTypeError()`](../api/errors#JS_ThrowTypeError), [`JS_ThrowRangeError()`](../api/errors#JS_ThrowRangeError) and similar functions. They return `JS_EXCEPTION`:

```c
if (argc < 1)
    return JS_ThrowTypeError(ctx, "expected %d argument", 1);
```

API: [Evaluating code](../api/eval), [Errors](../api/errors), [flags of `JS_Eval`](../api/eval#JS_EVAL)

### Calling a JavaScript function

```c
JSValue global = JS_GetGlobalObject(ctx);
JSValue func = JS_GetPropertyStr(ctx, global, "onMessage");

JSValue arg = JS_NewString(ctx, "hello");
JSValue ret = JS_Call(ctx, func, JS_UNDEFINED, 1, (JSValueConst *)&arg);
if (JS_IsException(ret)) {
    /* handle the error as above */
}

JS_FreeValue(ctx, ret);
JS_FreeValue(ctx, arg);
JS_FreeValue(ctx, func);
JS_FreeValue(ctx, global);
```

The arguments stay yours. Keep `func` as long as you like, for example to call it when an event arrives, and free it before the context.

### Running precompiled bytecode

Bytecode starts faster because nothing has to be parsed. Make it with [`qjsc`](../guide/cli#qjsc-compile-to-bytecode-or-c), or with [`JS_WriteObject()`](../api/eval#JS_WriteObject):

```c
JSValue func = JS_ReadObject(ctx, buf, len, JS_READ_OBJ_BYTECODE);
JSValue val = JS_IsException(func) ? func : JS_EvalFunction(ctx, func);
```

[`JS_EvalFunction()`](../api/eval#JS_EvalFunction) takes `func`. If it is a module, call [`JS_ResolveModule()`](../api/modules#JS_ResolveModule) before it. A program that only runs bytecode can leave the parser out with `-DQJS_DISABLE_PARSER=ON`.

::: danger Only load bytecode you made yourself
Bytecode fits only the version of TurboJS and the VM it was made with. It is not checked against attacks: loading foreign bytecode is like running a foreign program.
:::

## Exposing C functions

A C function gets the context, the `this` value and its arguments. The arguments are borrowed, and the returned value belongs to the caller:

```c
static JSValue js_add(JSContext *ctx, JSValueConst this_val,
                      int argc, JSValueConst *argv) {
    double a, b;
    if (JS_ToFloat64(ctx, &a, argv[0]) || JS_ToFloat64(ctx, &b, argv[1]))
        return JS_EXCEPTION;
    return JS_NewFloat64(ctx, a + b);
}
```

```c
JSValue global = JS_GetGlobalObject(ctx);
JS_SetPropertyStr(ctx, global, "add", JS_NewCFunction(ctx, js_add, "add", 2));
JS_FreeValue(ctx, global);
```

The last argument of [`JS_NewCFunction()`](../api/functions#JS_NewCFunction) is the number of parameters. If the caller passes fewer, the missing ones are `undefined`, so `argv[0]` and `argv[1]` are always safe to read here. `argc` is the number that was really passed.

### Many functions at once

A table saves code when an object has several functions, getters or constants:

```c
static const JSCFunctionListEntry math_funcs[] = {
    JS_CFUNC_DEF("add", 2, js_add),
    JS_PROP_INT32_DEF("VERSION", 1, JS_PROP_CONFIGURABLE),
};

static int add_math(JSContext *ctx, JSValueConst obj) {
    return JS_SetPropertyFunctionList(ctx, obj, math_funcs,
                                      sizeof(math_funcs) / sizeof(math_funcs[0]));
}
```

The table must stay in memory as long as the runtime, so make it `static`.

### Functions with their own data

A function that needs more than its arguments can carry values with it. Use [`JS_NewCFunctionData()`](../api/functions#JS_NewCFunctionData) for JavaScript values and [`JS_NewCClosure()`](../api/functions#JS_NewCClosure) for a C pointer.

API: [Functions](../api/functions)

## Native JS classes

A class connects a C struct with JavaScript objects. This example makes `new Box(2, 3).area()` work:

```c
typedef struct {
    double width;
    double height;
    bool visible;
} Box;

static JSClassID js_box_class_id;

/* runs when the object is freed */
static void js_box_finalizer(JSRuntime *rt, JSValueConst val) {
    Box *b = JS_GetOpaque(val, js_box_class_id);
    js_free_rt(rt, b);
}

static const JSClassDef js_box_class = {
    .class_name = "Box",
    .finalizer = js_box_finalizer,
};

static JSValue js_box_ctor(JSContext *ctx, JSValueConst new_target,
                           int argc, JSValueConst *argv) {
    Box *b = js_mallocz(ctx, sizeof(*b));
    if (!b)
        return JS_EXCEPTION;
    if (JS_ToFloat64(ctx, &b->width, argv[0]) ||
        JS_ToFloat64(ctx, &b->height, argv[1]))
        goto fail;
    b->visible = true;

    /* the prototype comes from new_target, so that JS classes can extend Box */
    JSValue proto = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(proto))
        goto fail;
    JSValue obj = JS_NewObjectProtoClass(ctx, proto, js_box_class_id);
    JS_FreeValue(ctx, proto);
    if (JS_IsException(obj))
        goto fail;
    JS_SetOpaque(obj, b);
    return obj;
fail:
    js_free(ctx, b);
    return JS_EXCEPTION;
}

static JSValue js_box_area(JSContext *ctx, JSValueConst this_val,
                           int argc, JSValueConst *argv) {
    Box *b = JS_GetOpaque2(ctx, this_val, js_box_class_id);
    if (!b)
        return JS_EXCEPTION; /* `this` is not a Box; the error is already thrown */
    return JS_NewFloat64(ctx, b->width * b->height);
}

static const JSCFunctionListEntry js_box_proto_funcs[] = {
    JS_CFUNC_DEF("area", 0, js_box_area),
};

int add_box_class(JSContext *ctx) {
    JSRuntime *rt = JS_GetRuntime(ctx);

    /* once per runtime */
    JS_NewClassID(rt, &js_box_class_id);
    if (!JS_IsRegisteredClass(rt, js_box_class_id) &&
        JS_NewClass(rt, js_box_class_id, &js_box_class) < 0)
        return -1;

    /* once per context */
    JSValue proto = JS_NewObject(ctx);
    JS_SetPropertyFunctionList(ctx, proto, js_box_proto_funcs, 1);
    JSValue ctor = JS_NewCFunction2(ctx, js_box_ctor, "Box", 2,
                                    JS_CFUNC_constructor, 0);
    JS_SetConstructor(ctx, ctor, proto);
    JS_SetClassProto(ctx, js_box_class_id, proto); /* takes proto */

    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "Box", ctor);   /* takes ctor */
    JS_FreeValue(ctx, global);
    return 0;
}
```

- **`js_box_class_id`** starts as `0`. [`JS_NewClassID()`](../api/classes#JS_NewClassID) fills it in and leaves it alone on later calls. An ID belongs to one runtime. If your program has several runtimes, register the classes in the same order in each, or keep the IDs in a struct per runtime.
- **The finalizer** frees the C data. It must not run JavaScript, and the pointer is `NULL` if [`JS_SetOpaque()`](../api/classes#JS_SetOpaque) was never called.
- **[`JS_GetOpaque2()`](../api/classes#JS_GetOpaque2)** checks the class and throws a `TypeError` for other objects. [`JS_GetOpaque()`](../api/classes#JS_GetOpaque) only returns `NULL`.
- **`gc_mark`** is needed if your struct owns a [`JSValue`](../api/values#JSValue). Call [`JS_MarkValue()`](../api/memory#JS_MarkValue) for each of them there, and free them in the finalizer. Without it, objects that refer to each other are never freed.

API: [Classes](../api/classes), [`JSClassDef`](../api/classes#JSClassDef)

### Direct C struct field accessors (`JS_FIELD_DEF`)

A getter that only returns a field of the struct needs no C function. Describe the field in the table, and the engine reads it by itself:

```c
static const JSCFunctionListEntry box_proto_funcs[] = {
    JS_FIELD_DEF("width",   js_box_class_id, offsetof(Box, width),   JS_FIELD_FLOAT64),
    JS_FIELD_DEF("height",  js_box_class_id, offsetof(Box, height),  JS_FIELD_FLOAT64),
    JS_FIELD_DEF("visible", js_box_class_id, offsetof(Box, visible), JS_FIELD_BOOL),
};
```

This is faster than a getter in C, because the interpreter does not leave its loop and the JIT compiles the read to a few instructions.

- Field types: [`JS_FIELD_BOOL`](../api/functions#JS_NewFieldGetter), `JS_FIELD_INT8`, `JS_FIELD_UINT8`, `JS_FIELD_INT16`, `JS_FIELD_UINT16`, `JS_FIELD_INT32`, `JS_FIELD_UINT32`, `JS_FIELD_FLOAT32` and `JS_FIELD_FLOAT64`.
- The offset must be less than 65536.
- For a property that can also be set, use `JS_FIELD_DEF2(name, class_id, offset, type, setter)` with a setter in C.
- `JS_NewFieldGetter()` makes such a getter without a table.
- The pointer given to [`JS_SetOpaque()`](../api/classes#JS_SetOpaque) must stay valid as long as the object lives. If it is `NULL`, reading throws a `TypeError`.
- Change the field only on the thread of the runtime.

## Native ES modules

A module in C is a list of names and a function that fills them in when the module is first imported:

```c
static int js_math_init(JSContext *ctx, JSModuleDef *m) {
    return JS_SetModuleExport(ctx, m, "add",
                              JS_NewCFunction(ctx, js_add, "add", 2));
}

JSModuleDef *add_math_module(JSContext *ctx) {
    JSModuleDef *m = JS_NewCModule(ctx, "app:math", js_math_init);
    if (m)
        JS_AddModuleExport(ctx, m, "add");
    return m;
}
```

After `add_math_module(ctx)`, scripts can write `import { add } from "app:math"`. Declare each name with [`JS_AddModuleExport()`](../api/modules#JS_AddModuleExport) first; the init function then sets its value.

To put a module in a shared library that `qjs` can load, export a function `js_init_module`. The files `examples/fib.c` and `examples/point.c` in the repository do this.

### Loading modules from files

The engine does not read files. For other names in `import`, it asks the loader you set with [`JS_SetModuleLoaderFunc2()`](../api/modules#JS_SetModuleLoaderFunc2). With the [standard library](../reference/stdlib#use-it-in-a-c-program), use its ready-made loader:

```c
JS_SetModuleLoaderFunc2(rt, NULL, js_module_loader,
                        js_module_check_attributes, NULL);
```

Your own loader gets the full name of the module, compiles its text with `JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY`, and returns the module:

```c
static JSModuleDef *load_module(JSContext *ctx, const char *name, void *opaque) {
    size_t len;
    char *text = read_module_text(name, &len); /* yours; with a zero at the end */
    if (!text) {
        JS_ThrowReferenceError(ctx, "cannot find module '%s'", name);
        return NULL;
    }
    JSValue func = JS_Eval(ctx, text, len, name,
                           JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    free(text);
    if (JS_IsException(func))
        return NULL;
    JSModuleDef *m = JS_VALUE_GET_PTR(func);
    JS_FreeValue(ctx, func); /* the context keeps the module */
    return m;
}
```

Set it with [`JS_SetModuleLoaderFunc(rt, NULL, load_module, NULL)`](../api/modules#JS_SetModuleLoaderFunc). The second argument can be a function that turns a relative name into a full one. `NULL` handles names that start with `./` and `../`.

API: [Modules](../api/modules)

## Promises and the event loop

`await` and `promise.then()` create **jobs**. The engine never runs them by itself: your program does, after it has called into JavaScript.

```c
JSContext *job_ctx;
int r;
while ((r = JS_ExecutePendingJob(rt, &job_ctx)) != 0) {
    if (r < 0) {
        JSValue exc = JS_GetException(job_ctx);
        /* report the error */
        JS_FreeValue(job_ctx, exc);
    }
}
```

- **With the standard library**, [`js_std_loop()`](../api/libc#js_std_loop) runs jobs, timers and file handlers until there is nothing left to do.
- **With an event loop of your own**, run the loop above after each callback into JavaScript.
- **To look at a promise** in C, use [`JS_PromiseState()`](../api/promises#JS_PromiseState) and [`JS_PromiseResult()`](../api/promises#JS_PromiseResult).
- **To make a promise** that C fulfills later, use [`JS_NewPromiseCapability()`](../api/promises#JS_NewPromiseCapability). It gives you the promise and the two functions that settle it.
- **To hear about rejected promises** that nobody handles, set [`JS_SetHostPromiseRejectionTracker()`](../api/promises#JS_SetHostPromiseRejectionTracker). Without it, such errors are lost silently, also the errors of an ES module.

API: [Promises and jobs](../api/promises)

## Limits and interrupts

| You want to | Function |
|---|---|
| Limit the memory of a runtime | [`JS_SetMemoryLimit()`](../api/runtime#JS_SetMemoryLimit) |
| Limit the depth of calls | [`JS_SetMaxStackSize()`](../api/runtime#JS_SetMaxStackSize) |
| Stop a script that runs too long | [`JS_SetInterruptHandler()`](../api/runtime#JS_SetInterruptHandler) |
| Use your own `malloc` | [`JS_NewRuntime2()`](../api/runtime#JS_NewRuntime2) |
| Choose the source of random numbers | [`JS_SetRandomSource()`](../api/runtime#JS_SetRandomSource) |

**Memory.** At the limit, allocations fail and the script gets an out-of-memory error. [Memory and garbage collection](../performance/memory) has the options for the collector.

**Stack.** By default the limit follows the real stack of the thread, up to 64 MB. `0` turns the check off, and a script with endless recursion then crashes the program.

**Interrupts.** The engine calls your handler now and then while JavaScript runs. If it returns a value other than `0`, the script ends with an error that `try`/`catch` cannot catch:

```c
static int on_interrupt(JSContext *ctx, void *opaque) {
    const clock_t *deadline = opaque;
    return clock() > *deadline;
}
```

```c
clock_t deadline = clock() + 2 * CLOCKS_PER_SEC;
JS_SetInterruptHandler(rt, on_interrupt, &deadline);
```

**Allocator.** `JS_NewRuntime2()` returns `NULL` if the addresses of your allocator do not fit into a value of 64 bits. That can happen with allocators that mark pointers in their top bits, as on [Android](../api/#android).

API: [Runtime](../api/runtime), [Memory](../api/memory)
