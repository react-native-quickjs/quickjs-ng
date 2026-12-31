---
description: Compile and run JavaScript source, and save and load compiled bytecode.
outline: [2, 3]
---

# Evaluating code and bytecode

Declared in `quickjs.h`.

## Running source

### JS_Eval {#JS_Eval}

```c
JSValue JS_Eval(
    JSContext *ctx,
    const char *input,
    size_t input_len,
    const char *filename,
    int eval_flags
);
```

Compiles and runs JavaScript source.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `input` | The source in UTF-8. `input[input_len]` has to be zero. |
| `input_len` | The length in bytes, without that zero. |
| `filename` | File name shown in error messages and stack traces. |
| `eval_flags` | A type and a combination of [`JS_EVAL_*` flags](#JS_EVAL). |

**Returns** The value of the last statement for a script, or a promise for a module. With `JS_EVAL_FLAG_COMPILE_ONLY`, the compiled code. `JS_EXCEPTION` on failure. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

```c
const char *src = "1 + 2";
JSValue val = JS_Eval(ctx, src, strlen(src), "sum.js", JS_EVAL_TYPE_GLOBAL);
```

### JS_Eval2 {#JS_Eval2}

```c
JSValue JS_Eval2(
    JSContext *ctx,
    const char *input,
    size_t input_len,
    JSEvalOptions *options
);
```

Works like [`JS_Eval()`](#JS_Eval) and takes its options in a structure, which adds the first line number.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `input` | The source in UTF-8. `input[input_len]` has to be zero. |
| `input_len` | The length in bytes, without that zero. |
| `options` | The options. |

**Returns** As [`JS_Eval()`](#JS_Eval).

### JS_EvalThis {#JS_EvalThis}

```c
JSValue JS_EvalThis(
    JSContext *ctx,
    JSValueConst this_obj,
    const char *input,
    size_t input_len,
    const char *filename,
    int eval_flags
);
```

Works like [`JS_Eval()`](#JS_Eval) with another value for `this`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The value of `this` at the top level. |
| `input` | The source in UTF-8. `input[input_len]` has to be zero. |
| `input_len` | The length in bytes, without that zero. |
| `filename` | File name shown in error messages and stack traces. |
| `eval_flags` | A type and a combination of [`JS_EVAL_*` flags](#JS_EVAL). |

**Returns** As [`JS_Eval()`](#JS_Eval).

### JS_EvalThis2 {#JS_EvalThis2}

```c
JSValue JS_EvalThis2(
    JSContext *ctx,
    JSValueConst this_obj,
    const char *input,
    size_t input_len,
    JSEvalOptions *options
);
```

Works like [`JS_EvalThis()`](#JS_EvalThis) and takes its options in a structure.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `this_obj` | The value of `this` at the top level. |
| `input` | The source in UTF-8. `input[input_len]` has to be zero. |
| `input_len` | The length in bytes, without that zero. |
| `options` | The options. |

**Returns** As [`JS_Eval()`](#JS_Eval).

### JS_EvalOwned {#JS_EvalOwned}

```c
JSValue JS_EvalOwned(
    JSContext *ctx,
    const char *input,
    size_t input_len,
    const char *filename,
    int eval_flags,
    JSFreeBytecodeFunc *free_func,
    void *opaque
);
```

Works like [`JS_Eval()`](#JS_Eval) without copying the source. Functions keep pointing into `input` for their text.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `input` | The source in UTF-8. `input[input_len]` has to be zero. It has to stay unchanged until `free_func` is called. |
| `input_len` | The length in bytes, without that zero. |
| `filename` | File name shown in error messages and stack traces. |
| `eval_flags` | A type and a combination of [`JS_EVAL_*` flags](#JS_EVAL). |
| `free_func` | Called with `input` when no function needs it any more. That can be before this call returns, and is at the latest in [`JS_FreeRuntime()`](./runtime#JS_FreeRuntime). |
| `opaque` | Passed to the callback unchanged. |

**Returns** As [`JS_Eval()`](#JS_Eval).

### JSEvalOptions {#JSEvalOptions}

```c
typedef struct JSEvalOptions {
  int version;
  int eval_flags;
  const char *filename;
  int line_num;
} JSEvalOptions;
```

Options for [`JS_Eval2()`](#JS_Eval2) and [`JS_EvalThis2()`](#JS_EvalThis2).

| Field | Description |
|---|---|
| `version` | Set it to `JS_EVAL_OPTIONS_VERSION`. |
| `eval_flags` | A type and a combination of [`JS_EVAL_*` flags](#JS_EVAL). |
| `filename` | File name shown in error messages and stack traces. |
| `line_num` | The number of the first line. |

### JSFreeBytecodeFunc {#JSFreeBytecodeFunc}

```c
typedef void JSFreeBytecodeFunc(JSRuntime *rt, void *opaque, const uint8_t *buf);
```

Frees a buffer that the engine was given to keep.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `opaque` | The pointer given together with the function. |
| `buf` | The buffer. |

### JS_DetectModule {#JS_DetectModule}

```c
bool JS_DetectModule(const char *input, size_t input_len);
```

Guesses whether a source is a module, by compiling it as one. A classic script can pass too, so prefer `JS_EVAL_FLAG_TRY_MODULE`.

| Parameter | Description |
|---|---|
| `input` | The source in UTF-8. `input[input_len]` has to be zero. |
| `input_len` | The length in bytes, without that zero. |

**Returns** `true` when it compiles as a module. Always `false` in builds with `QJS_DISABLE_PARSER`.

### JS_EVAL_* flags {#JS_EVAL}

Choose one type:

| Type | Meaning |
|---|---|
| `JS_EVAL_TYPE_GLOBAL` | A classic script. This is the default |
| `JS_EVAL_TYPE_MODULE` | An ES module |

And any of these flags:

| Flag | Meaning |
|---|---|
| `JS_EVAL_FLAG_STRICT` | Treat the code as strict |
| `JS_EVAL_FLAG_COMPILE_ONLY` | Compile without running. Run the result with [`JS_EvalFunction()`](#JS_EvalFunction) |
| `JS_EVAL_FLAG_BACKTRACE_BARRIER` | Leave the frames below this call out of stack traces |
| `JS_EVAL_FLAG_ASYNC` | Allow `await` at the top level of a script. The result is a promise |
| `JS_EVAL_FLAG_OPTIMIZE` | Compile slower to faster bytecode. For code that is saved or runs long |
| `JS_EVAL_FLAG_FAST_COMPILE` | Compile several times faster to slower bytecode |
| `JS_EVAL_FLAG_FOR_WRITE` | With `COMPILE_ONLY`: compile every function now, as the result is meant for [`JS_WriteObject()`](#JS_WriteObject) |
| `JS_EVAL_FLAG_TRY_MODULE` | With `TYPE_MODULE`: return `undefined` without an exception when the source does not parse as a module |
| `JS_EVAL_FLAG_REPL` | Let `let`, `const` and `class` declare a name again. For consoles |

Without `OPTIMIZE` or `FAST_COMPILE`, the mode set with [`JS_SetCompileMode()`](#JS_SetCompileMode) is used.

## Compile mode

### JS_SetCompileMode {#JS_SetCompileMode}

```c
void JS_SetCompileMode(JSRuntime *rt, int mode);
```

Sets how source is compiled when the call does not say so. This includes `eval()` and `new Function()`.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |
| `mode` | `JS_COMPILE_FAST`, the default, or `JS_COMPILE_OPTIMIZE`. |

### JS_GetCompileMode {#JS_GetCompileMode}

```c
int JS_GetCompileMode(JSRuntime *rt);
```

Reads the mode set with [`JS_SetCompileMode()`](#JS_SetCompileMode).

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

**Returns** `JS_COMPILE_FAST` or `JS_COMPILE_OPTIMIZE`.

## Running compiled code

### JS_EvalFunction {#JS_EvalFunction}

```c
JSValue JS_EvalFunction(JSContext *ctx, JSValue fun_obj);
```

Runs code that was compiled with `JS_EVAL_FLAG_COMPILE_ONLY` or loaded with [`JS_ReadObject()`](#JS_ReadObject).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `fun_obj` | The compiled script or module. Consumed. |

**Returns** The value of the last statement for a script, a promise for a module, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

Load the imports of a module that came from [`JS_ReadObject()`](#JS_ReadObject) with [`JS_ResolveModule()`](./modules#JS_ResolveModule) first.

## Saving bytecode

### JS_WriteObject {#JS_WriteObject}

```c
uint8_t *JS_WriteObject(JSContext *ctx, size_t *psize, JSValueConst obj, int flags);
```

Turns a value or compiled code into bytes.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `psize` | Receives the length in bytes. |
| `obj` | The value. |
| `flags` | A combination of [`JS_WRITE_OBJ_*` flags](#JS_WRITE_OBJ). |

**Returns** The bytes, or `NULL` with an exception. Free them with [`js_free()`](./memory#js_free).

### JS_WriteObject2 {#JS_WriteObject2}

```c
uint8_t *JS_WriteObject2(
    JSContext *ctx,
    size_t *psize,
    JSValueConst obj,
    int flags,
    JSSABTab *psab_tab
);
```

Works like [`JS_WriteObject()`](#JS_WriteObject) and also lists the shared memory in the value.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `psize` | Receives the length in bytes. |
| `obj` | The value. |
| `flags` | A combination of [`JS_WRITE_OBJ_*` flags](#JS_WRITE_OBJ). |
| `psab_tab` | Receives the memory of the `SharedArrayBuffer` objects. May be `NULL`. |

**Returns** The bytes, or `NULL` with an exception. Free them with [`js_free()`](./memory#js_free).

### JSSABTab {#JSSABTab}

```c
typedef struct JSSABTab {
    uint8_t **tab;
    size_t len;
} JSSABTab;
```

Lists the memory of the `SharedArrayBuffer` objects in serialized data. Take a reference to each while the data is on its way to another thread.

| Field | Description |
|---|---|
| `tab` | The start of each block. Free the array with [`js_free()`](./memory#js_free). |
| `len` | The number of blocks. |

### JS_WRITE_OBJ_* flags {#JS_WRITE_OBJ}

| Flag | Meaning |
|---|---|
| `JS_WRITE_OBJ_BYTECODE` | Allow functions and modules |
| `JS_WRITE_OBJ_SAB` | Allow `SharedArrayBuffer` |
| `JS_WRITE_OBJ_REFERENCE` | Allow objects that refer to each other in any way |
| `JS_WRITE_OBJ_STRIP_SOURCE` | Leave out the source text |
| `JS_WRITE_OBJ_STRIP_DEBUG` | Leave out line numbers and other debug information |
| `JS_WRITE_OBJ_PACK` | Write bytecode in about a third of the space. Needs `BYTECODE` and `STRIP_SOURCE`, and no `REFERENCE` or `SAB` |
| `JS_WRITE_OBJ_WAITING` | Write functions that were not called yet as source text, to be compiled at their first call. Needs `BYTECODE`, the source and the debug information |

`WAITING` makes a file ready three to seven times sooner, which suits a script that is compiled on another thread because it is wanted soon. `JS_EVAL_FLAG_FOR_WRITE` leaves nothing to compile later, which suits a file that is kept and started often. See [Off-thread compilation](../embedding/compile-off-thread).

## Loading bytecode

::: danger
Load bytecode only from a source you trust. It is not checked, and a crafted file can corrupt memory. Data with a `SharedArrayBuffer` holds an address and works only in the process that wrote it.
:::

### JS_ReadObject {#JS_ReadObject}

```c
JSValue JS_ReadObject(
    JSContext *ctx,
    const uint8_t *buf,
    size_t buf_len,
    int flags
);
```

Reads bytes made by [`JS_WriteObject()`](#JS_WriteObject).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buf` | The bytes. |
| `buf_len` | The length in bytes. |
| `flags` | A combination of [`JS_READ_OBJ_*` flags](#JS_READ_OBJ). |

**Returns** The value or compiled code, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue), or run it with [`JS_EvalFunction()`](#JS_EvalFunction).

```c
JSValue code = JS_ReadObject(ctx, buf, len, JS_READ_OBJ_BYTECODE);
if (JS_IsException(code))
    return -1;
JSValue val = JS_EvalFunction(ctx, code);
```

### JS_ReadObject2 {#JS_ReadObject2}

```c
JSValue JS_ReadObject2(
    JSContext *ctx,
    const uint8_t *buf,
    size_t buf_len,
    int flags,
    JSSABTab *psab_tab
);
```

Works like [`JS_ReadObject()`](#JS_ReadObject) and also lists the shared memory in the value.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buf` | The bytes. |
| `buf_len` | The length in bytes. |
| `flags` | A combination of [`JS_READ_OBJ_*` flags](#JS_READ_OBJ). |
| `psab_tab` | Receives the memory of the `SharedArrayBuffer` objects. May be `NULL`. |

**Returns** The value or compiled code, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_ReadObjectOwned {#JS_ReadObjectOwned}

```c
JSValue JS_ReadObjectOwned(
    JSContext *ctx,
    const uint8_t *buf,
    size_t buf_len,
    int flags,
    JSFreeBytecodeFunc *free_func,
    void *opaque
);
```

Works like [`JS_ReadObject()`](#JS_ReadObject) without copying the bytes. With a mapped file, only the parts that the program uses are read from disk.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buf` | The bytes. They have to stay unchanged until `free_func` is called. |
| `buf_len` | The length in bytes. |
| `flags` | A combination of [`JS_READ_OBJ_*` flags](#JS_READ_OBJ). |
| `free_func` | Called with `buf` when it is no longer needed, also when reading fails. Without `JS_READ_OBJ_LAZY` that is before this call returns, otherwise at the latest in [`JS_FreeRuntime()`](./runtime#JS_FreeRuntime). |
| `opaque` | Passed to the callback unchanged. |

**Returns** The value or compiled code, or `JS_EXCEPTION`. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

### JS_READ_OBJ_* flags {#JS_READ_OBJ}

| Flag | Meaning |
|---|---|
| `JS_READ_OBJ_BYTECODE` | Allow functions and modules |
| `JS_READ_OBJ_SAB` | Allow `SharedArrayBuffer` |
| `JS_READ_OBJ_REFERENCE` | Allow objects that refer to each other in any way |
| `JS_READ_OBJ_LAZY` | Read each function at its first call, which makes the start faster. Needs `BYTECODE`, and no `REFERENCE` or `SAB` |
| `JS_READ_OBJ_BORROW` | With `LAZY`: do not copy `buf`. It has to stay unchanged until everything made from it is freed |
