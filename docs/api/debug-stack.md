---
description: Read the call stack, look at and change variables, and evaluate code in a frame.
outline: [2, 3]
---

# Stack frames and variables

Use these functions while the program is stopped, in one of the [debugger hooks](./debug-hooks). `level` counts the frames from the innermost one, which is `0`.

Declared in `quickjs.h`.

## Frames

### JS_GetStackDepth {#JS_GetStackDepth}

```c
int JS_GetStackDepth(JSContext *ctx);
```

Counts the frames on the stack.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** The number of frames, `0` when nothing runs.

### JS_GetFrameInfoAtLevel {#JS_GetFrameInfoAtLevel}

```c
int JS_GetFrameInfoAtLevel(JSContext *ctx, int level, JSDebugFrameInfo *info);
```

Describes a frame. It never throws.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `level` | The stack frame: `0` is the innermost one, `1` its caller, and so on. |
| `info` | Receives the description. |

**Returns** `0`, or `-1` when there is no such frame. `info` is cleared then.

### JSDebugFrameInfo {#JSDebugFrameInfo}

```c
typedef struct JSDebugFrameInfo {
    JSAtom filename;
    JSAtom func_name;
    int line;
    int col;
    bool is_native;
    bool is_strict;
    JSContext *realm;
    uint32_t script_id;
    int func_line, func_col;
    int func_end_line, func_end_col;
    const void *activation;
    bool is_awaited;
} JSDebugFrameInfo;
```

Describes a frame. Everything in it is borrowed and valid as long as the frame.

| Field | Description |
|---|---|
| `filename` | The name of the file, or `JS_ATOM_NULL`. |
| `func_name` | The name of the function, or `JS_ATOM_NULL`. |
| `line` | The line from 1, or `-1`. |
| `col` | The column from 1, or `-1`. |
| `is_native` | Whether it is a C function. |
| `is_strict` | Whether the function is in strict mode. |
| `realm` | The context to evaluate code of this frame in, or `NULL` for a C function. |
| `script_id` | The number of the script, as in [`JSDebugScript`](./debug-scripts#JSDebugScript), or `0`. |
| `func_line` | The line where the function starts. `func_col` is its column. |
| `func_end_line` | The line of the last `}` of the function, or `0`. `func_end_col` is its column. |
| `activation` | Stands for this run of the function as long as it lasts, also while an async function or a generator waits. `NULL` when there is none. |
| `is_awaited` | Whether the frame was asked for with [`JS_AwaitDebugActivation()`](#JS_AwaitDebugActivation) or [`JS_GetDebugAwaiter()`](#JS_GetDebugAwaiter). It tells this run from a later one at the same address. |

### JS_GetDebugFrameName {#JS_GetDebugFrameName}

```c
JSValue JS_GetDebugFrameName(JSContext *ctx, int level);
```

Returns the name to show for a frame: the `name` property of the function if it is a string, else its name in the source.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `level` | The stack frame: `0` is the innermost one, `1` its caller, and so on. |

**Returns** A string or `JS_UNDEFINED`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_HoldDebugStack {#JS_HoldDebugStack}

```c
void JS_HoldDebugStack(JSContext *ctx, bool on);
```

Makes it cheap to read many frames of a deep stack one after the other. Call it with `true` before and with `false` after.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `on` | `true` to begin, `false` to end. The calls can be nested. |

The function that runs at the first call must not return before the last one.

## Async functions

### JS_AwaitDebugActivation {#JS_AwaitDebugActivation}

```c
const void *JS_AwaitDebugActivation(JSContext *ctx, int level);
```

Marks the async function or generator of a frame, so that you know it again when it goes on.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `level` | The stack frame: `0` is the innermost one, `1` its caller, and so on. |

**Returns** The `activation` that its frames will have, or `NULL` when the function is neither.

### JS_GetDebugAwaiter {#JS_GetDebugAwaiter}

```c
const void *JS_GetDebugAwaiter(JSContext *ctx, int level);
```

Finds the async function that waits for the one of a frame.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `level` | The stack frame: `0` is the innermost one, `1` its caller, and so on. |

**Returns** The `activation` of its frames, or `NULL` when none waits.

## Local variables

### JS_GetLocalVariablesAtLevel {#JS_GetLocalVariablesAtLevel}

```c
int JS_GetLocalVariablesAtLevel(
    JSContext *ctx,
    int level,
    JSDebugLocalVar **pvars,
    int *pcount
);
```

Lists the variables of a frame: arguments first, then local variables, then those captured from around the function.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `level` | The stack frame: `0` is the innermost one, `1` its caller, and so on. |
| `pvars` | Receives the list, or `NULL` when there are no variables. Free it with [`JS_FreeLocalVariables()`](#JS_FreeLocalVariables). |
| `pcount` | Receives the number of variables. |

**Returns** `0`, or `-1` with an exception.

A variable that has no value any more reads as `undefined`. So does one that is only in a register, which happens in functions that were compiled without a trace handler.

### JSDebugLocalVar {#JSDebugLocalVar}

```c
typedef struct JSDebugLocalVar {
    const char *name;
    JSValue value;
    bool is_arg;
    bool is_closure;
    int scope_level;
} JSDebugLocalVar;
```

A variable from [`JS_GetLocalVariablesAtLevel()`](#JS_GetLocalVariablesAtLevel).

| Field | Description |
|---|---|
| `name` | The name. |
| `value` | The value. |
| `is_arg` | Whether it is an argument. |
| `is_closure` | Whether it was captured from around the function. |
| `scope_level` | How deep the block is that declares it. |

### JS_FreeLocalVariables {#JS_FreeLocalVariables}

```c
void JS_FreeLocalVariables(JSContext *ctx, JSDebugLocalVar *vars, int count);
```

Frees a list from [`JS_GetLocalVariablesAtLevel()`](#JS_GetLocalVariablesAtLevel).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `vars` | The list. |
| `count` | The number of variables. |

### JS_SetVariableAtLevel {#JS_SetVariableAtLevel}

```c
int JS_SetVariableAtLevel(
    JSContext *ctx,
    int level,
    const char *name,
    JSValue value
);
```

Changes a variable of a frame. Compiled code goes on in the interpreter with the new value.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `level` | The stack frame: `0` is the innermost one, `1` its caller, and so on. |
| `name` | The name. |
| `value` | The new value. Consumed. |

**Returns** `0` on success, `-1` when there is no such variable or it is not kept, `-2` when it is a constant, `-3` for wrong arguments.

### JS_EvalInStackFrame {#JS_EvalInStackFrame}

```c
JSValue JS_EvalInStackFrame(
    JSContext *ctx,
    int level,
    const char *input,
    size_t input_len,
    const char *filename
);
```

Evaluates an expression with the variables of a frame.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `level` | The stack frame: `0` is the innermost one, `1` its caller, and so on. |
| `input` | The expression in UTF-8. |
| `input_len` | The length in bytes. |
| `filename` | File name shown in error messages and stack traces. |

**Returns** The value, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

Assigning to a variable in the expression does not reliably change the frame. Use [`JS_SetVariableAtLevel()`](#JS_SetVariableAtLevel) for that.

### JS_GetDebugThis {#JS_GetDebugThis}

```c
JSValue JS_GetDebugThis(JSContext *ctx, int level);
```

Returns the value of `this` in a frame.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `level` | The stack frame: `0` is the innermost one, `1` its caller, and so on. |

**Returns** The value, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Scopes

Scopes show the variables the way a debugger does, grouped by the block or function that declares them.

### JS_GetDebugScopes {#JS_GetDebugScopes}

```c
int JS_GetDebugScopes(
    JSContext *ctx,
    int level,
    JSValueConst func,
    JSDebugScope **scopes
);
```

Lists the scopes that are visible in a frame or in a function, from the inside out.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `level` | The stack frame, or `-1` to look at `func`. |
| `func` | A function. Used when `level` is `-1`. |
| `scopes` | Receives the list. Free it with [`JS_FreeDebugScopes()`](#JS_FreeDebugScopes). |

**Returns** The number of scopes, or `-1` on failure.

### JSDebugScope {#JSDebugScope}

```c
typedef struct JSDebugScope {
    const char *kind;
    JSAtom name;
    JSValue object;
    int line, col, end_line, end_col;
    uint32_t script;
    enum { JS_DEBUG_SCOPE_EMPTY, JS_DEBUG_SCOPE_UNAVAILABLE, JS_DEBUG_SCOPE_AVAILABLE } variables;
} JSDebugScope;
```

A scope from [`JS_GetDebugScopes()`](#JS_GetDebugScopes).

| Field | Description |
|---|---|
| `kind` | `"local"`, `"closure"`, `"block"`, `"catch"`, `"with"`, `"eval"`, `"module"`, `"script"` or `"global"`. |
| `name` | The name of the function that the scope is part of. |
| `object` | An object with the variables as properties. For `"with"` and `"global"` it is the object of the program, for all others it was made for you. |
| `line` | The first line of its text, or `0`. `col` is the column. |
| `end_line` | The last line of its text, or `0`. `end_col` is the column. |
| `script` | The number of the script that has the text. |
| `variables` | Whether any variable can be read now. |

### JS_FreeDebugScopes {#JS_FreeDebugScopes}

```c
void JS_FreeDebugScopes(JSContext *ctx, JSDebugScope *scopes, int count);
```

Frees a list from [`JS_GetDebugScopes()`](#JS_GetDebugScopes).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `scopes` | The list. |
| `count` | The number of scopes. |

### JS_IsDebugUnavailable {#JS_IsDebugUnavailable}

```c
bool JS_IsDebugUnavailable(JSValueConst getter);
```

Checks whether a variable has no value yet. Such a variable is an accessor in the object of its scope.

| Parameter | Description |
|---|---|
| `getter` | The getter of the property. |

**Returns** `true` when the variable has no value yet.

### JS_SetDebugScopeVariable {#JS_SetDebugScopeVariable}

```c
int JS_SetDebugScopeVariable(
    JSContext *ctx,
    int level,
    JSValueConst func,
    int scope,
    const char *name,
    JSValue value
);
```

Changes a variable in one scope.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `level` | The stack frame, or `-1` to look at `func`. |
| `func` | A function. Used when `level` is `-1`. |
| `scope` | The index of the scope in the list from [`JS_GetDebugScopes()`](#JS_GetDebugScopes). |
| `name` | The name. |
| `value` | The new value. Consumed. |

**Returns** `0` on success, `-1` when there is no such variable or it is not kept, `-2` when it is a constant, `-3` for wrong arguments.

### JS_EvalInDebugScope {#JS_EvalInDebugScope}

```c
JSValue JS_EvalInDebugScope(
    JSContext *ctx,
    int level,
    int scope,
    const char *input,
    size_t input_len,
    const char *filename
);
```

Works like [`JS_EvalInStackFrame()`](#JS_EvalInStackFrame), but sees only the scopes from one of them outwards.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `level` | The stack frame: `0` is the innermost one, `1` its caller, and so on. |
| `scope` | The index of the innermost scope to use. |
| `input` | The expression in UTF-8. |
| `input_len` | The length in bytes. |
| `filename` | File name shown in error messages and stack traces. |

**Returns** The value, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_GetGlobalLexicalNames {#JS_GetGlobalLexicalNames}

```c
JSValue JS_GetGlobalLexicalNames(JSContext *ctx);
```

Lists the names that `let`, `const` and `class` declare at the top level of scripts.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** An array of strings, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Restarting a frame

### JS_CanRestartFrame {#JS_CanRestartFrame}

```c
bool JS_CanRestartFrame(JSContext *ctx, int level);
```

Checks whether a frame can be started again.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `level` | The stack frame: `0` is the innermost one, `1` its caller, and so on. |

**Returns** `true` when it can.

### JS_RestartFrame {#JS_RestartFrame}

```c
int JS_RestartFrame(JSContext *ctx, int level);
```

Leaves a frame and all it has called, and calls its function again with its current arguments.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `level` | The stack frame: `0` is the innermost one, `1` its caller, and so on. |

**Returns** `0`, or `-1` when it is not possible, as for a constructor or when a generator or async function would be left.

Nothing happens before the handler returns. The handler has to throw an error that cannot be caught.
