# Off-thread compilation

A [`JSRuntime`](../api/runtime#JSRuntime) is bound to one thread, but parsing and compiling a large JavaScript bundle doesn't have to block your main/UI thread. You can spin up a temporary `JSRuntime` on a worker thread, compile the script into serialized bytecode, hand the byte buffer over to your main thread, and let the register VM deserialize functions lazily on first call.

<OffThreadCompileDiagram />

| You want | Use |
|---|---|
| To keep the bytecode for the next start of the app | [Strategy 1](#strategy-1-eager-off-thread-compilation-js-eval-flag-for-write) |
| To run a script soon after it was downloaded | [Strategy 2](#strategy-2-fast-off-thread-handoff-js-write-obj-waiting) |
| To compile while building the app | [`qjsc`](../guide/cli#qjsc-compile-to-bytecode-or-c) |

The functions and all flags are in [Evaluating code](../api/eval). Strategy 2 needs the register VM.

## Strategy 1: Eager off-thread compilation (`JS_EVAL_FLAG_FOR_WRITE`)

This is the right choice when you are **caching bytecode on disk for future launches**, or when the script arrives well before the main thread needs to run it.

### On the worker thread

Compile the script without executing it, serialize it to bytecode, copy the buffer out of the worker's runtime allocator, and tear down the temporary runtime:

```c
JSRuntime *rt = JS_NewRuntime();
JSContext *ctx = JS_NewContext(rt);
size_t len = 0;
uint8_t *bytes = NULL;
uint8_t *out = NULL;

/* Note: text[text_len] must be '\0' */
JSValue code = JS_Eval(
    ctx, text, text_len, "app.js",
    JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY | JS_EVAL_FLAG_FOR_WRITE
);

if (!JS_IsException(code)) {
    bytes = JS_WriteObject(ctx, &len, code, JS_WRITE_OBJ_BYTECODE);
}
if (bytes) {
    /* Copy out with system malloc so the worker runtime can be freed immediately */
    out = malloc(len);
    if (out)
        memcpy(out, bytes, len);
    js_free(ctx, bytes);
}

JS_FreeValue(ctx, code);
JS_FreeContext(ctx);
JS_FreeRuntime(rt);
```

### On the main (JS) thread

Hand the buffer directly to [`JS_ReadObjectOwned`](../api/eval#JS_ReadObjectOwned) with [`JS_READ_OBJ_LAZY`](../api/eval#JS_READ_OBJ)—zero copies, and TurboJS calls your free callback once no unread functions remain:

```c
static void free_code(JSRuntime *rt, void *opaque, const uint8_t *buf) {
    free((void *)buf);
}

JSValue code = JS_ReadObjectOwned(
    ctx, out, len,
    JS_READ_OBJ_BYTECODE | JS_READ_OBJ_LAZY,
    free_code, NULL
);
JSValue result = JS_IsException(code) ? code : JS_EvalFunction(ctx, code);
```

### Important details

- **Why [`JS_EVAL_FLAG_FOR_WRITE`](../api/eval#JS_EVAL) matters:** Without it, inner functions are left uncompiled during [`JS_Eval`](../api/eval#JS_Eval) and have to be compiled individually during [`JS_WriteObject`](../api/eval#JS_WriteObject), which is slower.
- **Zero-copy vs. copying reads:**
  - [`JS_ReadObjectOwned(..., JS_READ_OBJ_BYTECODE | JS_READ_OBJ_LAZY, free_fn, opaque)`](../api/eval#JS_ReadObjectOwned) avoids copying the buffer and frees it automatically as soon as no unmaterialized functions still reference it (at the latest in [`JS_FreeRuntime`](../api/runtime#JS_FreeRuntime)).
  - [`JS_ReadObject(..., JS_READ_OBJ_BYTECODE | JS_READ_OBJ_LAZY)`](../api/eval#JS_ReadObject) copies the buffer internally so you can free yours immediately.
  - Adding [`JS_READ_OBJ_BORROW`](../api/eval#JS_READ_OBJ) to `JS_ReadObject` avoids the copy too, but you must keep the buffer alive until `JS_FreeRuntime`.
- **Syntax errors:** Any syntax error is thrown inside the worker runtime; forward the error message to the main thread (or re-parse on the main thread when reporting errors).
- **ES modules:** Use `JS_EVAL_TYPE_MODULE` on the worker thread, and call [`JS_ResolveModule(ctx, code)`](../api/modules#JS_ResolveModule) on the main thread before [`JS_EvalFunction`](../api/eval#JS_EvalFunction).
- **Trust boundary:** Only read bytecode produced by the exact same TurboJS version and VM mode. Bytecode is not hardened against untrusted input.

### How much main-thread time it saves

Measured in milliseconds on an x86-64 desktop (best of 7 runs, interpreter build without JIT). First-call materialization cost for lazy functions is paid only when a function is actually invoked:

| Bundle | Source size | Compile on main thread | Compile + serialize off-thread | Bytecode size | Lazy read (copy) | Lazy read (zero-copy) |
|---|---:|---:|---:|---:|---:|---:|
| `react-dom` | 0.6 MB | 6.2 ms | 28 ms | 1.0 MB | 0.33 ms | 0.09 ms |
| `transformers.js` | 2.1 MB | 40 ms | 164 ms | 6.0 MB | 1.7 ms | 0.85 ms |
| Inspector payload | 2.0 MB | 32 ms | 156 ms | 5.7 MB | 1.3 ms | 0.52 ms |
| `jsdom` + `d3` | 4.4 MB | 41 ms | 312 ms | 19.7 MB | 4.0 ms | 1.6 ms |
| TypeScript | 8.7 MB | 113 ms | 506 ms | 29.1 MB | 13 ms | 2.1 ms |
| Babylon.js | 8.4 MB | 167 ms | 844 ms | 46.0 MB | 31 ms | 4.0 ms |

With zero-copy lazy reading, **only 1.5% to 4%** of the compilation time remains on the JS thread.

## Strategy 2: Fast off-thread handoff (`JS_WRITE_OBJ_WAITING`)

Notice in the table above that eager off-thread compilation takes 4×–8× longer on the worker thread than compiling in place on the main thread. That's because normal in-place evaluation skips compiling inner functions until they are first called, whereas [`JS_EVAL_FLAG_FOR_WRITE`](../api/eval#JS_EVAL) compiles every function up front.

If you need the script **soon** (for example, right after fetching it over the network, rather than caching it for the next app launch), you can get the best of both worlds with [`JS_WRITE_OBJ_WAITING`](../api/eval#JS_WRITE_OBJ). The worker thread validates syntax and compiles only the top-level script, embedding a single copy of the source text inside the buffer so inner functions stay deferred until first call on the main thread.

### On the worker thread

Omit [`JS_EVAL_FLAG_FOR_WRITE`](../api/eval#JS_EVAL) and pass [`JS_WRITE_OBJ_WAITING`](../api/eval#JS_WRITE_OBJ) to [`JS_WriteObject`](../api/eval#JS_WriteObject):

```c
JSValue code = JS_Eval(
    ctx, text, text_len, "app.js",
    JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY
);

if (!JS_IsException(code)) {
    bytes = JS_WriteObject(
        ctx, &len, code,
        JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_WAITING
    );
}
```

### On the main thread

Nothing changes on the reading side—call [`JS_ReadObjectOwned`](../api/eval#JS_ReadObjectOwned) with `JS_READ_OBJ_BYTECODE | JS_READ_OBJ_LAZY` followed by [`JS_EvalFunction`](../api/eval#JS_EvalFunction), and free the original source string on the worker thread whenever you like.

### Trade-offs and rules for `JS_WRITE_OBJ_WAITING`

- **Buffer lifetime:** Because deferred functions compile directly from the embedded source text inside `out`, [`JS_ReadObjectOwned`](../api/eval#JS_ReadObjectOwned) keeps the buffer alive until `free_code` fires (once every function referencing that source text has been collected). With [`JS_READ_OBJ_BORROW`](../api/eval#JS_READ_OBJ), keep the buffer alive until [`JS_FreeRuntime`](../api/runtime#JS_FreeRuntime).
- **Full fidelity:** Syntax errors are still caught completely on the worker thread, and stack traces, error positions, and `Function.prototype.toString()` match normal in-place evaluation.
- **Incompatible flags:** [`JS_WRITE_OBJ_WAITING`](../api/eval#JS_WRITE_OBJ) is ignored (falling back to eager compilation) if combined with `JS_WRITE_OBJ_STRIP_SOURCE`, `JS_WRITE_OBJ_STRIP_DEBUG`, `JS_WRITE_OBJ_PACK`, `JS_WRITE_OBJ_REFERENCE`, `JS_WRITE_OBJ_SAB`, or on stack-VM builds.

### Comparison: eager vs. waiting vs. in-place

Measured on the same machine (milliseconds, best of 7; "Start" = zero-copy read + top-level evaluation):

| Bundle | Off-thread (eager) | Off-thread (waiting) | Bytes (eager) | Bytes (waiting) | Main start (eager) | Main start (waiting) | Main start (in-place) |
|---|---:|---:|---:|---:|---:|---:|---:|
| `react-dom` | 23 ms | 6.0 ms | 1.0 MB | 0.7 MB | 0.7 ms | 0.8 ms | 5.7 ms |
| TypeScript | 369 ms | 99 ms | 29.1 MB | 11.2 MB | 19 ms | 20 ms | 94 ms |
| `jsdom` + `d3` | 325 ms | 44 ms | 19.7 MB | 4.8 MB | 25 ms | 69 ms | 106 ms |

**Rule of thumb:**
- Use **[`JS_WRITE_OBJ_WAITING`](../api/eval#JS_WRITE_OBJ)** for just-in-time background compilation (3×–7× faster worker turnaround and much smaller buffers).
- Use **[`JS_EVAL_FLAG_FOR_WRITE`](../api/eval#JS_EVAL)** for persistent bytecode caches reused across app launches (especially for bundles like `jsdom` that call hundreds of functions during startup).
