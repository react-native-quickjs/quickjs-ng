---
description: Follow which scripts are compiled, find where they can stop, and attach a debugger later.
outline: [2, 3]
---

# Scripts and breakpoints

Everything that is compiled gets a number: a script, a module, the text given to `eval()` or `new Function()`, and a file of bytecode. Numbers start at 1 and are not used twice in a runtime.

Declared in `quickjs.h`.

## Following scripts

### JS_SetDebugScriptHandler {#JS_SetDebugScriptHandler}

```c
void JS_SetDebugScriptHandler(JSRuntime *rt, JSDebugScriptFunc *cb, void *opaque);
```

Sets a function that hears of each script after it was compiled and before it runs, and of those that cannot be compiled.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `cb` | The handler, or `NULL` to remove it. |
| `opaque` | Passed to the callback unchanged. |

While a handler is set, a line `//# sourceURL=NAME` in the text gives a script its name.

### JSDebugScriptFunc {#JSDebugScriptFunc}

```c
typedef void JSDebugScriptFunc(const JSDebugScript *script, void *opaque);
```

Called for a script.

| Parameter | Description |
|---|---|
| `script` | The script. It is valid only during the call. |
| `opaque` | The pointer given with the handler. |

### JSDebugScript {#JSDebugScript}

```c
typedef struct JSDebugScript {
    uint32_t id;
    JSContext *ctx;
    const char *source;
    size_t source_len;
    const char *filename;
    bool named_by_source;
    int line, col;
    bool is_module, is_eval, failed;
    const char *given_name;
    const uint8_t *wasm;
    size_t wasm_len;
    bool wasm_stops;
    uint32_t *known_as;
    bool older;
} JSDebugScript;
```

Describes a script. The pointers are borrowed.

| Field | Description |
|---|---|
| `id` | The number of the script. |
| `ctx` | The context. |
| `source` | The text as it was given, in UTF-8, or `NULL` for bytecode. |
| `source_len` | The length of the text in bytes. |
| `filename` | The name that errors show. |
| `named_by_source` | Whether the name comes from a `sourceURL`. |
| `line` | The line from 1 where the text starts in its file. `col` is the column. |
| `is_module` | Whether it is a module. |
| `is_eval` | Whether it is the text of an `eval()`. |
| `failed` | Whether it could not be compiled. The error is thrown after the call. |
| `given_name` | The name before a `sourceURL` changed it. |
| `wasm` | The bytes of a WebAssembly module, which has no source and no name, else `NULL`. |
| `wasm_len` | The length of those bytes. |
| `wasm_stops` | Whether the program can stop in the WebAssembly module, see [`JS_SetDebugWasm()`](#JS_SetDebugWasm). |
| `known_as` | For a WebAssembly module: where the handler can put the number of an earlier one with the same bytes. |
| `older` | Whether the script is older than the trace handler. The program cannot stop in it before [`JS_AddDebugStops()`](#JS_AddDebugStops). |

## Attaching later

### JS_KeepScripts {#JS_KeepScripts}

```c
void JS_KeepScripts(JSRuntime *rt, bool on);
```

Makes the runtime remember its scripts with their text, so that a debugger can attach at any time. The program runs at full speed until then.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `on` | `true` to remember them. Call it before the first script. It is off by default. |

Scripts that no function is left of are forgotten when there are many of them or they are large.

### JS_KeepsScripts {#JS_KeepsScripts}

```c
bool JS_KeepsScripts(JSRuntime *rt);
```

Checks whether scripts are remembered.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** `true` after [`JS_KeepScripts()`](#JS_KeepScripts) with `true`.

### JS_ListKeptScripts {#JS_ListKeptScripts}

```c
void JS_ListKeptScripts(JSContext *ctx, JSDebugScriptFunc *cb, void *opaque);
```

Tells of the remembered scripts of a context, in their order, and of its WebAssembly modules that no handler has heard of.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `cb` | Called for each of them. It must not compile anything. |
| `opaque` | Passed to the callback unchanged. |

### JS_GetDebugLiveScripts {#JS_GetDebugLiveScripts}

```c
void JS_GetDebugLiveScripts(
    JSRuntime *rt,
    void (*cb)(uint32_t script, void *opaque),
    void *opaque
);
```

Finds the scripts that still have functions.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `cb` | Called with the number of the script of each function, so often several times with the same one. |
| `opaque` | Passed to the callback unchanged. |

## Places to stop

### JS_GetDebugStops {#JS_GetDebugStops}

```c
int JS_GetDebugStops(JSContext *ctx, uint32_t script, JSDebugStop **stops);
```

Lists the places in a script where the program can stop, in the order of the text. There are some only in code that was compiled while a trace handler was set.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `script` | The number of the script. |
| `stops` | Receives the list. Free it with [`js_free()`](./memory#js_free). |

**Returns** The number of places, or `-1` with an exception.

### JSDebugStop {#JSDebugStop}

```c
typedef struct JSDebugStop {
    int line, col;
    int kind;
    int func_line, func_col;
    bool first;
    int func_end_line, func_end_col;
    bool turn;
} JSDebugStop;
```

A place where the program can stop.

| Field | Description |
|---|---|
| `line` | The line from 1. `col` is the column. |
| `kind` | `0` for a statement, or one of the [`JS_DEBUG_TRACE_*` flags](./debug-hooks#JS_DEBUG_TRACE). |
| `func_line` | The line where the function around it starts. `func_col` is the column. |
| `first` | Whether it is the first one at this position that is reached. |
| `func_end_line` | The line of the last `}` of the function, or `0`. `func_end_col` is the column. |
| `turn` | Whether it is at the variable of a `for...of` or `for...in` loop, which is reached in every turn. |

### JS_AddDebugStops {#JS_AddDebugStops}

```c
int JS_AddDebugStops(JSContext *ctx, uint32_t script, JSDebugStop **stops);
```

Adds stops to a remembered script that was compiled without a trace handler, by compiling its functions again. Call it with a trace handler set, and not while an instruction of the program is running.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `script` | The number of the script. |
| `stops` | Receives the places, as from [`JS_GetDebugStops()`](#JS_GetDebugStops). Free the list with [`js_free()`](./memory#js_free). |

**Returns** The number of places, or `-1` when there is no such script or it cannot be compiled. No exception is thrown.

A function that is running or waiting goes on with its old code, and stops when it is called again.

### JS_DropDebugStops {#JS_DropDebugStops}

```c
void JS_DropDebugStops(JSContext *ctx);
```

Takes the stops out of all remembered scripts of a context, so that the JIT can compile them again. Call it when no trace handler is set.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

### JS_SetDebugWasm {#JS_SetDebugWasm}

```c
void JS_SetDebugWasm(JSRuntime *rt, bool on);
```

Lets the program stop in WebAssembly too. The trace handler is then called in front of each instruction, with line 1 and the offset in the module plus one as the column. The modules are interpreted as long as this is on.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `on` | `true` to turn it on. |

Modules that are there already change as soon as none of their functions runs, provided a [`JSDebugScriptFunc`](#JSDebugScriptFunc) was told of them.

## Positions and numbers

### JS_SetNextScriptColumn {#JS_SetNextScriptColumn}

```c
void JS_SetNextScriptColumn(JSRuntime *rt, int col);
```

Sets the column where the next text to be compiled starts.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `col` | The column from 1. |

### JS_SetNextScriptId {#JS_SetNextScriptId}

```c
uint32_t JS_SetNextScriptId(JSRuntime *rt, uint32_t id);
```

Sets the number of the next script. A debugger uses it for code of its own.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `id` | The number. Use `JS_DEBUG_OWN_SCRIPTS` or more for code of the debugger. |

**Returns** The number that the script would have had. Set it back afterwards.

### JS_GetDebugStackPlace {#JS_GetDebugStackPlace}

```c
void JS_GetDebugStackPlace(JSRuntime *rt, uint32_t script_id, int *line, int *col);
```

Converts a position in a file to the one that stack traces show. They differ in a script that a `sourceURL` names, whose lines count from its own start.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `script_id` | The number of the script. |
| `line` | The line, which is changed in place. |
| `col` | The column, which is changed in place. |
