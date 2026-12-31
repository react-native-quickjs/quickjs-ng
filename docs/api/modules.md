---
description: Load JavaScript modules, answer dynamic imports and write modules in C.
outline: [2, 3]
---

# ES modules

Declared in `quickjs.h`.

## Loading modules

### JS_SetModuleLoaderFunc {#JS_SetModuleLoaderFunc}

```c
void JS_SetModuleLoaderFunc(
    JSRuntime *rt,
    JSModuleNormalizeFunc *module_normalize,
    JSModuleLoaderFunc *module_loader,
    void *opaque
);
```

Sets how `import` finds and loads modules.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `module_normalize` | Turns a specifier into a full name. `NULL` for the built-in one, which resolves relative paths. |
| `module_loader` | Loads the module with that name. |
| `opaque` | Passed to the callback unchanged. |

### JS_SetModuleLoaderFunc2 {#JS_SetModuleLoaderFunc2}

```c
void JS_SetModuleLoaderFunc2(
    JSRuntime *rt,
    JSModuleNormalizeFunc *module_normalize,
    JSModuleLoaderFunc2 *module_loader,
    JSModuleCheckSupportedImportAttributes *module_check_attrs,
    void *opaque
);
```

Works like [`JS_SetModuleLoaderFunc()`](#JS_SetModuleLoaderFunc) with support for import attributes, as in `with { type: "json" }`.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `module_normalize` | Turns a specifier into a full name. `NULL` for the built-in one. |
| `module_loader` | Loads the module with that name. |
| `module_check_attrs` | Checks the attributes. `NULL` to accept all. |
| `opaque` | Passed to the callback unchanged. |

### JS_SetModuleNormalizeFunc2 {#JS_SetModuleNormalizeFunc2}

```c
void JS_SetModuleNormalizeFunc2(
    JSRuntime *rt,
    JSModuleNormalizeFunc2 *module_normalize
);
```

Sets a function that turns a specifier into a full name and sees the import attributes. Call it after [`JS_SetModuleLoaderFunc2()`](#JS_SetModuleLoaderFunc2).

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `module_normalize` | The function. |

### JSModuleNormalizeFunc {#JSModuleNormalizeFunc}

```c
typedef char *JSModuleNormalizeFunc(JSContext *ctx,
                                    const char *module_base_name,
                                    const char *module_name, void *opaque);
```

Turns a module specifier into a full name. Two specifiers with the same full name load the same module.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `module_base_name` | The full name of the module with the `import`. |
| `module_name` | The specifier as it is written. |
| `opaque` | The pointer given to [`JS_SetModuleLoaderFunc()`](#JS_SetModuleLoaderFunc). |

**Returns** The name, allocated with [`js_malloc()`](./memory#js_malloc), or `NULL` with an exception.

### JSModuleNormalizeFunc2 {#JSModuleNormalizeFunc2}

```c
typedef char *JSModuleNormalizeFunc2(JSContext *ctx,
                                     const char *module_base_name,
                                     const char *module_name,
                                     JSValueConst attributes,
                                     void *opaque);
```

Like [`JSModuleNormalizeFunc`](#JSModuleNormalizeFunc), with the import attributes.

| Parameter | Description |
|---|---|
| `attributes` | An object with the attributes, or `JS_UNDEFINED`. |

**Returns** The name, allocated with [`js_malloc()`](./memory#js_malloc), or `NULL` with an exception.

### JSModuleLoaderFunc {#JSModuleLoaderFunc}

```c
typedef JSModuleDef *JSModuleLoaderFunc(JSContext *ctx,
                                        const char *module_name, void *opaque);
```

Loads a module.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `module_name` | The full name. |
| `opaque` | The pointer given to [`JS_SetModuleLoaderFunc()`](#JS_SetModuleLoaderFunc). |

**Returns** The module, or `NULL` with an exception. Get it by compiling the source with `JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY` and reading [`JS_VALUE_GET_PTR()`](./values#JS_VALUE_GET_PTR) of the result, or from [`JS_NewCModule()`](#JS_NewCModule).

### JSModuleLoaderFunc2 {#JSModuleLoaderFunc2}

```c
typedef JSModuleDef *JSModuleLoaderFunc2(JSContext *ctx,
                                         const char *module_name, void *opaque,
                                         JSValueConst attributes);
```

Like [`JSModuleLoaderFunc`](#JSModuleLoaderFunc), with the import attributes.

| Parameter | Description |
|---|---|
| `attributes` | An object with the attributes, or `JS_UNDEFINED`. |

**Returns** The module, or `NULL` with an exception.

### JSModuleCheckSupportedImportAttributes {#JSModuleCheckSupportedImportAttributes}

```c
typedef int JSModuleCheckSupportedImportAttributes(JSContext *ctx, void *opaque,
                                                   JSValueConst attributes);
```

Checks the attributes of an import before anything is loaded.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `opaque` | The pointer given to [`JS_SetModuleLoaderFunc2()`](#JS_SetModuleLoaderFunc2). |
| `attributes` | An object with the attributes, or `JS_UNDEFINED`. |

**Returns** `0` to accept them, or `-1` with an exception.

### JS_ResolveModule {#JS_ResolveModule}

```c
int JS_ResolveModule(JSContext *ctx, JSValueConst obj);
```

Loads everything that a module imports. Call it for a module that came from [`JS_ReadObject()`](./eval#JS_ReadObject), before [`JS_EvalFunction()`](./eval#JS_EvalFunction).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The module. Any other value is ignored. |

**Returns** `0`, or `-1` with an exception.

### JS_LoadModule {#JS_LoadModule}

```c
JSValue JS_LoadModule(
    JSContext *ctx,
    const char *basename,
    const char *filename,
    JSValueConst attributes
);
```

Loads and runs a module, like `import(filename)`. Do not call it from inside a module loader.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `basename` | The name of the module that asks for it, which a relative `filename` starts from. |
| `filename` | The specifier. |
| `attributes` | An object with import attributes, or `JS_UNDEFINED`. |

**Returns** A promise for the namespace of the module, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Dynamic import

### JS_SetDynamicImportFunc {#JS_SetDynamicImportFunc}

```c
void JS_SetDynamicImportFunc(
    JSRuntime *rt,
    JSDynamicImportFunc *func,
    void *opaque
);
```

Sets a function that answers `import()` in the host's own time. Use it when loading takes a while, as over a network.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `func` | The function, or `NULL` to load with the module loader. |
| `opaque` | Passed to the callback unchanged. |

These are the steps:

1. A script calls `import()`. The attributes are checked, and the script gets a promise.
2. A job calls `func`.
3. The host loads what is needed, now or later, and calls [`JS_LoadModule()`](#JS_LoadModule).
4. The host hands the promise from there to [`JS_FinishDynamicImport()`](#JS_FinishDynamicImport).

### JSDynamicImportFunc {#JSDynamicImportFunc}

```c
typedef void JSDynamicImportFunc(JSContext *ctx, const char *basename,
                                 const char *filename, JSValue token,
                                 JSValueConst attributes, void *opaque);
```

Called for each `import()`. The strings and `attributes` are valid only during the call, so copy what you need later.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `basename` | The name of the module or script with the `import()`. |
| `filename` | The specifier. |
| `token` | Stands for this import. It is yours, and has to be given to [`JS_FinishDynamicImport()`](#JS_FinishDynamicImport). |
| `attributes` | An object with the attributes, or `JS_UNDEFINED`. |
| `opaque` | The pointer given to [`JS_SetDynamicImportFunc()`](#JS_SetDynamicImportFunc). |

### JS_FinishDynamicImport {#JS_FinishDynamicImport}

```c
int JS_FinishDynamicImport(
    JSContext *ctx,
    JSValue token,
    JSValue promise,
    JSValue exception
);
```

Answers a dynamic import. Call it exactly once for each token, also after an error, or the token leaks.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `token` | The token that the callback was given. Consumed. |
| `promise` | The promise from [`JS_LoadModule()`](#JS_LoadModule), or `JS_EXCEPTION` when loading failed. Consumed. |
| `exception` | The error when loading failed, otherwise `JS_UNDEFINED`. Consumed. |

**Returns** `0`, or `-1` with an exception.

## Reading a module

### JSModuleDef {#JSModuleDef}

```c
typedef struct JSModuleDef JSModuleDef;
```

A module. It belongs to its context, so there is nothing to free.

### JS_GetModuleName {#JS_GetModuleName}

```c
JSAtom JS_GetModuleName(JSContext *ctx, JSModuleDef *m);
```

Returns the full name of a module.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |

**Returns** The name as an atom. Free it with [`JS_FreeAtom()`](./strings#JS_FreeAtom).

### JS_GetModuleNamespace {#JS_GetModuleNamespace}

```c
JSValue JS_GetModuleNamespace(JSContext *ctx, JSModuleDef *m);
```

Returns the namespace of a module, the object that `import * as ns` gives.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |

**Returns** The object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetImportMeta {#JS_GetImportMeta}

```c
JSValue JS_GetImportMeta(JSContext *ctx, JSModuleDef *m);
```

Returns the `import.meta` object of a module. Set properties such as `url` on it before the module runs.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |

**Returns** The object, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_SetModulePrivateValue {#JS_SetModulePrivateValue}

```c
int JS_SetModulePrivateValue(JSContext *ctx, JSModuleDef *m, JSValue val);
```

Attaches a value to a module, which scripts cannot see.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |
| `val` | The value. Consumed. |

**Returns** `0`.

### JS_GetModulePrivateValue {#JS_GetModulePrivateValue}

```c
JSValue JS_GetModulePrivateValue(JSContext *ctx, JSModuleDef *m);
```

Returns the value set with [`JS_SetModulePrivateValue()`](#JS_SetModulePrivateValue).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |

**Returns** The value, or `JS_UNDEFINED` when none was set. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetScriptOrModuleName {#JS_GetScriptOrModuleName}

```c
JSAtom JS_GetScriptOrModuleName(JSContext *ctx, int n_stack_levels);
```

Returns the file name of the code that is running.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `n_stack_levels` | How many frames to go up. `0` is the innermost one, which is the C function when you call this from one. |

**Returns** The name as an atom, or `JS_ATOM_NULL` when the frame is not JavaScript or does not exist. Free it with [`JS_FreeAtom()`](./strings#JS_FreeAtom).

## Modules in C

```c
static int js_math_init(JSContext *ctx, JSModuleDef *m)
{
    return JS_SetModuleExport(ctx, m, "add",
                              JS_NewCFunction(ctx, js_add, "add", 2));
}

JSModuleDef *m = JS_NewCModule(ctx, "my:math", js_math_init);
JS_AddModuleExport(ctx, m, "add");
```

### JS_NewCModule {#JS_NewCModule}

```c
JSModuleDef *JS_NewCModule(
    JSContext *ctx,
    const char *name_str,
    JSModuleInitFunc *func
);
```

Makes a module in C. Scripts can then import it by its name.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `name_str` | The name, in UTF-8. |
| `func` | Called when the module is first imported, to set the values of its exports. |

**Returns** The module, or `NULL` with an exception.

### JSModuleInitFunc {#JSModuleInitFunc}

```c
typedef int JSModuleInitFunc(JSContext *ctx, JSModuleDef *m);
```

Sets the values of the exports of a C module with [`JS_SetModuleExport()`](#JS_SetModuleExport) or [`JS_SetModuleExportList()`](#JS_SetModuleExportList).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |

**Returns** `0`, or `-1` with an exception.

### JS_AddModuleExport {#JS_AddModuleExport}

```c
int JS_AddModuleExport(JSContext *ctx, JSModuleDef *m, const char *name_str);
```

Declares an export of a C module. Call it right after [`JS_NewCModule()`](#JS_NewCModule).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |
| `name_str` | The name of the export, in UTF-8. |

**Returns** `0`, or `-1` with an exception.

### JS_AddModuleExportList {#JS_AddModuleExportList}

```c
int JS_AddModuleExportList(
    JSContext *ctx,
    JSModuleDef *m,
    const JSCFunctionListEntry *tab,
    int len
);
```

Declares an export for each entry of a property list. Call it right after [`JS_NewCModule()`](#JS_NewCModule).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |
| `tab` | The list, see [`JSCFunctionListEntry`](./functions#JSCFunctionListEntry). |
| `len` | The number of entries. |

**Returns** `0`, or `-1` with an exception.

### JS_SetModuleExport {#JS_SetModuleExport}

```c
int JS_SetModuleExport(
    JSContext *ctx,
    JSModuleDef *m,
    const char *export_name,
    JSValue val
);
```

Sets the value of an export. Call it in the init function or later.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |
| `export_name` | The name, declared before with [`JS_AddModuleExport()`](#JS_AddModuleExport). |
| `val` | The value. Consumed. |

**Returns** `0`, or `-1` when there is no such export.

### JS_SetModuleExportList {#JS_SetModuleExportList}

```c
int JS_SetModuleExportList(
    JSContext *ctx,
    JSModuleDef *m,
    const JSCFunctionListEntry *tab,
    int len
);
```

Sets the values of the exports of a property list. Call it in the init function.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |
| `tab` | The list given to [`JS_AddModuleExportList()`](#JS_AddModuleExportList). |
| `len` | The number of entries. |

**Returns** `0`, or `-1` on failure.
