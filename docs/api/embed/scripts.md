---
description: Compile once and run in many contexts, cache code, and drive modules step by step.
outline: [2, 3]
---

# Scripts and modules

Declared in `quickjs-embed.h`. Needs `-DQJS_EMBED=ON`. See the [rules](./) for safepoints and badges.

## Compiling and running

### JS_CompileScript {#JS_CompileScript}

```c
JSValue JS_CompileScript(
    JSContext *ctx,
    const QJSSource *src,
    QJSCode *code,
    int eval_flags
);
```

Compiles a script. The result belongs to no context, so it can run in every context of the runtime, as often as you want.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `src` | The source. |
| `code` | Code from [`JS_WriteCode()`](#JS_WriteCode) to use instead of compiling, or `NULL`. |
| `eval_flags` | The [`JS_EVAL_*` flags](../eval#JS_EVAL), or `0`. |

**Returns** The script, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_RunScript {#JS_RunScript}

```c
JSValue JS_RunScript(JSContext *ctx, JSValueConst script);
```

<Badge type="warning" text="runs user code" />

Runs a compiled script in a context.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `script` | The script from [`JS_CompileScript()`](#JS_CompileScript). |

**Returns** The value of the script, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_CompileFunctionWithParams {#JS_CompileFunctionWithParams}

```c
JSValue JS_CompileFunctionWithParams(
    JSContext *ctx,
    const QJSSource *src,
    QJSCode *code,
    int n_params,
    const JSAtom *params,
    int n_scopes,
    JSValueConst *scopes,
    int eval_flags
);
```

Compiles the body of a function with the given parameters.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `src` | The source of the body. |
| `code` | Code from [`JS_WriteCode()`](#JS_WriteCode) to use instead of compiling, or `NULL`. |
| `n_params` | The number of parameters. |
| `params` | Their names. |
| `n_scopes` | The number of scope objects. |
| `scopes` | Objects whose properties the code sees as variables, as with nested `with` statements. |
| `eval_flags` | The [`JS_EVAL_*` flags](../eval#JS_EVAL), or `0`. |

**Returns** The function, which belongs to `ctx`, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### QJSSource {#QJSSource}

```c
typedef struct QJSSource {
    const char *text;
    size_t len;
    JSFreeBytecodeFunc *free_func;
    void *free_opaque;
    JSValueConst name;
    JSValueConst source_map_url;
    JSValueConst host_data;
    int line_offset;
    int column_offset;
    uint32_t host_hash;
} QJSSource;
```

The text to compile and what is known about it.

| Field | Description |
|---|---|
| `text` | The text in UTF-8. `text[len]` must be `0`. |
| `len` | The length in bytes. |
| `free_func` | Called once with `text` when it is no longer needed, also on failure. `NULL` to have the text copied. |
| `free_opaque` | Passed to `free_func`. |
| `name` | The name of the script. Any value, or `JS_UNDEFINED`. |
| `source_map_url` | The address of the source map, or `JS_UNDEFINED`. |
| `host_data` | A value for the [`QJSImportHook`](#QJSImportHook). |
| `line_offset` | The line of the first character, from 0. |
| `column_offset` | The column of the first character, from 0. |
| `host_hash` | A number that is kept with the script and that the engine does not look at. |

## Caching code

### JS_WriteCode {#JS_WriteCode}

```c
uint8_t *JS_WriteCode(JSContext *ctx, size_t *len, JSValueConst v);
```

Turns compiled code into bytes that you can store. They have line numbers but not the source, which has to be given again.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `len` | Receives the length in bytes. |
| `v` | The script, function or module. |

**Returns** The bytes, or `NULL` on failure. Free them with [`js_free()`](../memory#js_free).

### QJSCode {#QJSCode}

```c
typedef struct QJSCode { const uint8_t *data; size_t len; bool rejected; } QJSCode;
```

Stored code to give to a compile function.

| Field | Description |
|---|---|
| `data` | The bytes from [`JS_WriteCode()`](#JS_WriteCode). |
| `len` | The length in bytes. |
| `rejected` | Set to `true` when the code did not fit the source, the flags or this build of the engine. The source is compiled then. |

## Finding scripts

### QJSScriptInfo {#QJSScriptInfo}

```c
typedef struct QJSScriptInfo {
    int id;
    JSValueConst name, source_url, source_map_url, host_data;
    int line_offset, column_offset;
    uint32_t host_hash;
    bool is_module;
} QJSScriptInfo;
```

What is known about a script. It is borrowed, and valid while the script lives.

| Field | Description |
|---|---|
| `id` | The number of the script. |
| `name` | The name from the [`QJSSource`](#QJSSource). |
| `source_url` | The name from a `sourceURL` comment, or `JS_UNDEFINED`. |
| `source_map_url` | The address of the source map, or `JS_UNDEFINED`. |
| `host_data` | The value from the [`QJSSource`](#QJSSource). |
| `line_offset` | The line of the first character, from 0. |
| `column_offset` | The column of the first character, from 0. |
| `host_hash` | The number from the [`QJSSource`](#QJSSource). |
| `is_module` | Whether it is a module. |

### JS_GetScriptInfo {#JS_GetScriptInfo}

```c
bool JS_GetScriptInfo(JSContext *ctx, JSValueConst v, QJSScriptInfo *out);
```

<Badge type="info" text="not a safepoint" />

Finds the script that a value belongs to.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `v` | A script, module or function. |
| `out` | Receives the description. |

**Returns** `true`, or `false` when it has none.

### JS_GetScriptInfoById {#JS_GetScriptInfoById}

```c
bool JS_GetScriptInfoById(JSContext *ctx, int script_id, QJSScriptInfo *out);
```

<Badge type="info" text="not a safepoint" />

Finds a script by its number.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `script_id` | The number. |
| `out` | Receives the description. |

**Returns** `true`, or `false` when no script that is still alive has this number.

### JS_GetScriptSource {#JS_GetScriptSource}

```c
JSValue JS_GetScriptSource(JSContext *ctx, int script_id);
```

Returns the source of a script.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `script_id` | The number. |

**Returns** A string, `JS_UNDEFINED` when there is no such script or it has no source, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

## Hooks

### JS_SetImportHooks {#JS_SetImportHooks}

```c
void JS_SetImportHooks(
    JSRuntime *rt,
    QJSImportHook *import,
    QJSImportMetaHook *meta,
    void *opaque
);
```

Sets what `import()` and `import.meta` do.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `import` | Called for `import()`. |
| `meta` | Called to fill `import.meta`. |
| `opaque` | Passed to the callback unchanged. |

### QJSImportHook {#QJSImportHook}

```c
typedef JSValue QJSImportHook(JSContext *ctx, const QJSScriptInfo *importer,
                              JSValueConst specifier, int phase,
                              JSValueConst attributes, void *opaque);
```

Loads a module for `import()`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `importer` | The script that has the `import()`. |
| `specifier` | What is imported. |
| `phase` | `0` for `import.source()`, `1` for `import()`, `2` for `import.defer()`. |
| `attributes` | The import attributes. |
| `opaque` | The pointer given to [`JS_SetImportHooks()`](#JS_SetImportHooks). |

**Returns** A promise, which the engine takes over, or `JS_EXCEPTION`.

### QJSImportMetaHook {#QJSImportMetaHook}

```c
typedef void QJSImportMetaHook(JSContext *ctx, JSModuleDef *m,
                               JSValueConst meta, void *opaque);
```

Fills `import.meta` of a module.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |
| `meta` | The object to add properties to. |
| `opaque` | The pointer given to [`JS_SetImportHooks()`](#JS_SetImportHooks). |

### JS_SetCodegenHook {#JS_SetCodegenHook}

```c
void JS_SetCodegenHook(JSRuntime *rt, QJSCodegenHook *hook, void *opaque);
```

Sets a function that decides whether `eval()` and `Function()` may compile a text.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `hook` | The function, or `NULL` to allow all. |
| `opaque` | Passed to the callback unchanged. |

### QJSCodegenHook {#QJSCodegenHook}

```c
typedef int QJSCodegenHook(JSContext *ctx, JSValueConst source,
                           bool is_code_like, JSValue *replacement,
                           void *opaque);
```

Decides whether a text may be compiled.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `source` | The text. |
| `is_code_like` | Whether `source` is no string, but may become one. |
| `replacement` | May be set to a string that is compiled instead. The engine takes it over. |
| `opaque` | The pointer given to [`JS_SetCodegenHook()`](#JS_SetCodegenHook). |

**Returns** `1` to allow it, `0` to refuse it with an `EvalError`, `-1` with an exception.

## Loading modules

A module goes through these steps: compile it, find the modules that it asks for, link it, and evaluate it.

### JS_CompileModule {#JS_CompileModule}

```c
JSValue JS_CompileModule(
    JSContext *ctx,
    const QJSSource *src,
    QJSCode *code,
    int eval_flags
);
```

Compiles a module.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `src` | The source. |
| `code` | Code from [`JS_WriteCode()`](#JS_WriteCode) to use instead of compiling, or `NULL`. |
| `eval_flags` | The [`JS_EVAL_*` flags](../eval#JS_EVAL), or `0`. |

**Returns** The module, a value with the tag `JS_TAG_MODULE`, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_ModuleRequestCount {#JS_ModuleRequestCount}

```c
int JS_ModuleRequestCount(JSModuleDef *m);
```

Counts the modules that a module asks for.

| Parameter | Description |
|---|---|
| `m` | The module. |

**Returns** The number of requests.

### JS_GetModuleRequest {#JS_GetModuleRequest}

```c
void JS_GetModuleRequest(JSModuleDef *m, int i, QJSModuleRequest *out);
```

Returns one of the requests of a module.

| Parameter | Description |
|---|---|
| `m` | The module. |
| `i` | The index of the request. |
| `out` | Receives the request. |

### QJSModuleRequest {#QJSModuleRequest}

```c
typedef struct QJSModuleRequest {
    JSValueConst specifier;
    int phase;
    int n_attributes;
    const JSValue *attributes;
    int position;
    int line, column;
} QJSModuleRequest;
```

A request for another module. It is borrowed from the module.

| Field | Description |
|---|---|
| `specifier` | What is imported. |
| `phase` | `0` for the source, `1` for an ordinary import, `2` for a deferred one. |
| `n_attributes` | The number of import attributes. |
| `attributes` | The attributes as key, value, key, value and so on: twice `n_attributes` strings. |
| `position` | The offset in the source. |
| `line` | The line from 0. `column` is the column from 0. |

### JS_LinkModule {#JS_LinkModule}

```c
int JS_LinkModule(
    JSContext *ctx,
    JSModuleDef *m,
    QJSResolveHook *resolve,
    void *opaque
);
```

Connects a module and all that it asks for.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |
| `resolve` | Finds the module for each request. |
| `opaque` | Passed to the callback unchanged. |

**Returns** `0` on success or when it is linked already, `-1` with an exception.

### QJSResolveHook {#QJSResolveHook}

```c
typedef JSModuleDef *QJSResolveHook(JSContext *ctx, JSModuleDef *referrer,
                                    int request, void *opaque);
```

Finds the module for a request.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `referrer` | The module that asks. |
| `request` | The index of the request. |
| `opaque` | The pointer given to [`JS_LinkModule()`](#JS_LinkModule). |

**Returns** The module, or `NULL` with an exception.

### JS_EvaluateModule {#JS_EvaluateModule}

```c
JSValue JS_EvaluateModule(JSContext *ctx, JSModuleDef *m);
```

<Badge type="warning" text="runs user code" />

Runs a linked module and all that it asks for.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |

**Returns** A promise that settles when all is done, or `JS_EXCEPTION`, as when the module is not linked. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

## Asking about modules

### JS_GetModuleStatus {#JS_GetModuleStatus}

```c
QJSModuleStatus JS_GetModuleStatus(JSModuleDef *m);
```

Tells how far a module is.

| Parameter | Description |
|---|---|
| `m` | The module. |

**Returns** A [`QJSModuleStatus`](#QJSModuleStatus).

### QJSModuleStatus {#QJSModuleStatus}

```c
typedef enum QJSModuleStatus {
    QJS_MODULE_UNINSTANTIATED, QJS_MODULE_INSTANTIATING,
    QJS_MODULE_INSTANTIATED, QJS_MODULE_EVALUATING, QJS_MODULE_EVALUATED,
    QJS_MODULE_ERRORED,
} QJSModuleStatus;
```

The steps of a module.

| Value | Description |
|---|---|
| `QJS_MODULE_UNINSTANTIATED` | It was compiled. |
| `QJS_MODULE_INSTANTIATING` | It is being linked. |
| `QJS_MODULE_INSTANTIATED` | It was linked. |
| `QJS_MODULE_EVALUATING` | It is running. |
| `QJS_MODULE_EVALUATED` | It has run. |
| `QJS_MODULE_ERRORED` | It threw an error. |

### JS_GetModuleError {#JS_GetModuleError}

```c
JSValue JS_GetModuleError(JSContext *ctx, JSModuleDef *m);
```

Returns the error that a module threw.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |

**Returns** The error, or `JS_UNDEFINED` when there is none. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### JS_ModuleHasTopLevelAwait {#JS_ModuleHasTopLevelAwait}

```c
bool JS_ModuleHasTopLevelAwait(JSModuleDef *m);
```

Checks whether a module itself has an `await` at the top level.

| Parameter | Description |
|---|---|
| `m` | The module. |

**Returns** `true` when it has.

### JS_ModuleGraphIsAsync {#JS_ModuleGraphIsAsync}

```c
bool JS_ModuleGraphIsAsync(JSModuleDef *m);
```

Checks whether a module or any that it asks for has an `await` at the top level. Call it after linking.

| Parameter | Description |
|---|---|
| `m` | The module. |

**Returns** `true` when one has.

### JS_GetStalledAwaits {#JS_GetStalledAwaits}

```c
int JS_GetStalledAwaits(JSContext *ctx, JSModuleDef *m, QJSStalled **out);
```

Finds the modules whose top-level `await` never ended, to explain why a program did nothing.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module that was evaluated. |
| `out` | Receives the list. Free it with [`js_free()`](../memory#js_free). |

**Returns** The number of modules, or `-1` with an exception.

### QJSStalled {#QJSStalled}

```c
typedef struct QJSStalled { JSModuleDef *module; int line, column; } QJSStalled;
```

A module that still waits.

| Field | Description |
|---|---|
| `module` | The module. It is borrowed. |
| `line` | The line of the `await`, from 0. `column` is the column from 0. |

### JS_ModuleOffsetToPlace {#JS_ModuleOffsetToPlace}

```c
bool JS_ModuleOffsetToPlace(JSModuleDef *m, int offset, int *line, int *column);
```

<Badge type="info" text="not a safepoint" />

Converts an offset in the source of a module to a line and a column.

| Parameter | Description |
|---|---|
| `m` | The module. |
| `offset` | The offset, such as `position` of a [`QJSModuleRequest`](#QJSModuleRequest). |
| `line` | Receives the line from 0. |
| `column` | Receives the column from 0. |

**Returns** `true`, or `false` when it is not known.

## Modules made by the host

### JS_NewSyntheticModule {#JS_NewSyntheticModule}

```c
JSValue JS_NewSyntheticModule(
    JSContext *ctx,
    JSValueConst name,
    int n_exports,
    const JSAtom *exports,
    QJSSyntheticSteps *steps,
    void *opaque
);
```

Creates a module whose exports are set from C.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `name` | The name. |
| `n_exports` | The number of exports. |
| `exports` | Their names. |
| `steps` | Called when the module is evaluated. It sets the exports. |
| `opaque` | Passed to the callback unchanged. |

**Returns** The module, a value with the tag `JS_TAG_MODULE`, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](../values#JS_FreeValue).

### QJSSyntheticSteps {#QJSSyntheticSteps}

```c
typedef JSValue QJSSyntheticSteps(JSContext *ctx, JSModuleDef *m, void *opaque);
```

Evaluates a module from [`JS_NewSyntheticModule()`](#JS_NewSyntheticModule).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |
| `opaque` | The pointer given to [`JS_NewSyntheticModule()`](#JS_NewSyntheticModule). |

**Returns** Any value or a promise, which the engine takes over, or `JS_EXCEPTION`.

### JS_SetSyntheticExport {#JS_SetSyntheticExport}

```c
int JS_SetSyntheticExport(JSContext *ctx, JSModuleDef *m, JSAtom name, JSValue v);
```

Sets an export of a module from [`JS_NewSyntheticModule()`](#JS_NewSyntheticModule).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `m` | The module. |
| `name` | The name of the export. |
| `v` | The value. Consumed. |

**Returns** `0`, or `-1` with a `ReferenceError` when there is no such export.
