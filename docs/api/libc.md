---
description: Add the qjs:std and qjs:os modules, an event loop and a module loader to a host.
outline: [2, 3]
---

# Standard library helpers

`quickjs-libc.h` has what the `qjs` program is built from: the modules `qjs:std`, `qjs:os` and `qjs:bjson`, an event loop, and a loader that reads modules from files. It is a library of its own, `qjs-libc`, or part of the engine with `-DQJS_BUILD_LIBC=ON`.

```c
JSRuntime *rt = JS_NewRuntime();
js_std_init_handlers(rt);
JS_SetModuleLoaderFunc2(rt, NULL, js_module_loader, js_module_check_attributes, NULL);

JSContext *ctx = JS_NewContext(rt);
js_init_module_std(ctx, "qjs:std");
js_init_module_os(ctx, "qjs:os");
js_std_add_helpers(ctx, argc, argv);

/* evaluate the program */

js_std_loop(ctx);
JS_FreeContext(ctx);
js_std_free_handlers(rt);
JS_FreeRuntime(rt);
```

What scripts can do with the modules is described in the [standard library](../reference/stdlib).

## Setting up

### js_std_init_handlers {#js_std_init_handlers}

```c
void js_std_init_handlers(JSRuntime *rt);
```

Prepares a runtime for the modules and the event loop. Call it before anything else of this header.

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

It ends the process when there is not enough memory.

### js_std_free_handlers {#js_std_free_handlers}

```c
void js_std_free_handlers(JSRuntime *rt);
```

Frees the timers and handlers of a runtime. Call it before [`JS_FreeRuntime()`](./runtime#JS_FreeRuntime).

| Parameter | Description |
|---|---|
| `rt` | The runtime. |

### js_std_add_helpers {#js_std_add_helpers}

```c
void js_std_add_helpers(JSContext *ctx, int argc, char **argv);
```

Adds `console.log()` and `print()` to the global object, and the arguments of the program as `scriptArgs`.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `argc` | Number of arguments, or `-1` to leave `scriptArgs` out. |
| `argv` | The arguments of the program. |

## Modules

### js_init_module_std {#js_init_module_std}

```c
JSModuleDef *js_init_module_std(JSContext *ctx, const char *module_name);
```

Adds the module with files, environment variables and formatted output.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `module_name` | The name to import it by, usually `"qjs:std"`. |

**Returns** The module, or `NULL` with an exception.

### js_init_module_os {#js_init_module_os}

```c
JSModuleDef *js_init_module_os(JSContext *ctx, const char *module_name);
```

Adds the module with processes, signals, timers and workers.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `module_name` | The name to import it by, usually `"qjs:os"`. |

**Returns** The module, or `NULL` with an exception.

### js_init_module_bjson {#js_init_module_bjson}

```c
JSModuleDef *js_init_module_bjson(JSContext *ctx, const char *module_name);
```

Adds the module that reads and writes values in the binary format of [`JS_WriteObject()`](./eval#JS_WriteObject).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `module_name` | The name to import it by, usually `"qjs:bjson"`. |

**Returns** The module, or `NULL` with an exception.

## Event loop

### js_std_loop {#js_std_loop}

```c
int js_std_loop(JSContext *ctx);
```

Runs jobs, timers and input handlers until nothing is left to wait for.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0`, or `1` when it ended with an exception, which is still pending.

### js_std_loop_once {#js_std_loop_once}

```c
int js_std_loop_once(JSContext *ctx);
```

Runs all jobs that are ready and at most one timer, and returns without waiting. Use it inside an event loop of your own.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

**Returns** `0` when there is more to do now, the milliseconds until the next timer, `-1` when nothing is left, or `-2` after an exception.

### js_std_poll_io {#js_std_poll_io}

```c
int js_std_poll_io(JSContext *ctx, int timeout_ms);
```

Waits for files that can be read or written and runs the handlers that `os.setReadHandler()` and `os.setWriteHandler()` set for them. It runs no timers.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `timeout_ms` | How long to wait in milliseconds. `0` to only look, `-1` to wait without a limit. |

**Returns** `0`, `-1` when waiting failed, or `-2` when a handler threw an exception.

### js_std_await {#js_std_await}

```c
JSValue js_std_await(JSContext *ctx, JSValue obj);
```

Runs the event loop until a promise is settled.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `obj` | The promise. Any other value is returned as it is. Consumed. |

**Returns** The value of the promise, or `JS_EXCEPTION` when it was rejected. Free it with [`JS_FreeValue()`](./values#JS_FreeValue).

## Loading files

### js_load_file {#js_load_file}

```c
uint8_t *js_load_file(JSContext *ctx, size_t *pbuf_len, const char *filename);
```

Reads a whole file and adds a terminating zero, which [`JS_Eval()`](./eval#JS_Eval) needs.

| Parameter | Description |
|---|---|
| `ctx` | The context, or `NULL` to allocate with `malloc()`. |
| `pbuf_len` | Receives the length in bytes, without that zero. |
| `filename` | The path of the file. |

**Returns** The contents, or `NULL`. Free them with [`js_free()`](./memory#js_free), or with `free()` when `ctx` is `NULL`.

### js_module_loader {#js_module_loader}

```c
JSModuleDef *js_module_loader(
    JSContext *ctx,
    const char *module_name,
    void *opaque,
    JSValueConst attributes
);
```

Loads modules from files: JavaScript, JSON, text and bytes, and native modules from shared libraries. Give it to [`JS_SetModuleLoaderFunc2()`](./modules#JS_SetModuleLoaderFunc2).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `module_name` | The path of the file. |
| `opaque` | Passed to the callback unchanged. |
| `attributes` | The import attributes, or `JS_UNDEFINED`. |

**Returns** The module, or `NULL` with an exception.

### js_module_load {#js_module_load}

```c
JSModuleDef *js_module_load(
    JSContext *ctx,
    const char *module_name,
    void *opaque,
    JSValueConst attributes,
    JSLoadFileFunc *load_file
);
```

Works like [`js_module_loader()`](#js_module_loader) with a function of your own that reads the files. It loads no shared libraries.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `module_name` | The name of the module. |
| `opaque` | Not used. |
| `attributes` | The import attributes, or `JS_UNDEFINED`. |
| `load_file` | Reads a file. |

**Returns** The module, or `NULL` with an exception.

### JSLoadFileFunc {#JSLoadFileFunc}

```c
typedef uint8_t *JSLoadFileFunc(JSContext *ctx, size_t *pbuf_len,
                                const char *filename);
```

Reads a file for [`js_module_load()`](#js_module_load).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `pbuf_len` | Receives the length in bytes. |
| `filename` | The name of the module. |

**Returns** The contents with a terminating zero, allocated with [`js_malloc()`](./memory#js_malloc), or `NULL`.

### js_module_check_attributes {#js_module_check_attributes}

```c
int js_module_check_attributes(
    JSContext *ctx,
    void *opaque,
    JSValueConst attributes
);
```

Accepts the import attribute `type` and refuses all others. Give it to [`JS_SetModuleLoaderFunc2()`](./modules#JS_SetModuleLoaderFunc2).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `opaque` | Not used. |
| `attributes` | The import attributes. |

**Returns** `0`, or `-1` with an exception.

### js_module_set_import_meta {#js_module_set_import_meta}

```c
int js_module_set_import_meta(
    JSContext *ctx,
    JSValueConst func_val,
    bool use_realpath,
    bool is_main
);
```

Sets `import.meta.url` and `import.meta.main` of a module.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `func_val` | The compiled module. |
| `use_realpath` | `true` to resolve symbolic links in the path. Not for modules without a file. |
| `is_main` | The value of `import.meta.main`. |

**Returns** `0`, or `-1` with an exception.

## Running bytecode

### js_std_eval_binary {#js_std_eval_binary}

```c
void js_std_eval_binary(
    JSContext *ctx,
    const uint8_t *buf,
    size_t buf_len,
    int flags
);
```

Runs bytecode made by `qjsc`. When that fails, it prints the error and ends the process with status 1.

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `buf` | The bytecode. |
| `buf_len` | The length in bytes. |
| `flags` | `0` to run it, `1` to only load it, as for a module that another one imports. |

## Errors

### js_std_dump_error {#js_std_dump_error}

```c
void js_std_dump_error(JSContext *ctx);
```

Takes the pending exception and prints it to the standard error output, with its stack trace.

| Parameter | Description |
|---|---|
| `ctx` | The context. |

### js_std_promise_rejection_tracker {#js_std_promise_rejection_tracker}

```c
void js_std_promise_rejection_tracker(
    JSContext *ctx,
    JSValueConst promise,
    JSValueConst reason,
    bool is_handled,
    void *opaque
);
```

Reports rejected promises that nobody handles. Give it to [`JS_SetHostPromiseRejectionTracker()`](./promises#JS_SetHostPromiseRejectionTracker).

| Parameter | Description |
|---|---|
| `ctx` | The context. |
| `promise` | The promise. |
| `reason` | The reason. |
| `is_handled` | Whether the promise has a handler now. |
| `opaque` | Not used. |

The event loop prints the error and ends the process when a rejection is still not handled after all jobs have run.

## Workers

These functions do nothing in builds without workers. Call them before the first worker is started.

### js_std_set_worker_new_runtime_func {#js_std_set_worker_new_runtime_func}

```c
void js_std_set_worker_new_runtime_func(JSRuntime *(*func)(void));
```

Sets how a worker makes its runtime. The default is [`JS_NewRuntime()`](./runtime#JS_NewRuntime).

| Parameter | Description |
|---|---|
| `func` | Returns a new runtime. |

### js_std_set_worker_new_context_func {#js_std_set_worker_new_context_func}

```c
void js_std_set_worker_new_context_func(JSContext *(*func)(JSRuntime *rt));
```

Sets how a worker makes its context. The default is [`JS_NewContext()`](./context#JS_NewContext).

| Parameter | Description |
|---|---|
| `func` | Returns a new context for the runtime. |

## Internal

### js_std_cmd {#js_std_cmd}

```c
uintptr_t js_std_cmd(int cmd, ...);
```

<Badge type="danger" text="internal" />

Connects `quickjs-libc.c` with the engine. It is declared in `quickjs.h` and is not for hosts.

| Parameter | Description |
|---|---|
| `cmd` | What to do. |
| `...` | Depends on `cmd`. |

**Returns** Depends on `cmd`.
