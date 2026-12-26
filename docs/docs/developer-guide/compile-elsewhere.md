---
sidebar_position: 5
---

# Compiling a script on another thread

A runtime belongs to one thread, but a script can be compiled in a second runtime on another thread, and only the result handed over. With the
register VM the thread that runs the script then does very little: the functions of the result are read when they are first called.

On the other thread, compile without running and write the result:

```c
JSRuntime *rt = JS_NewRuntime();
JSContext *ctx = JS_NewContext(rt);
size_t len = 0;
uint8_t *bytes = NULL, *out = NULL;
/* text[text_len] has to be 0 */
JSValue code = JS_Eval(ctx, text, text_len, "app.js",
                       JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY | JS_EVAL_FLAG_FOR_WRITE);

if (!JS_IsException(code))
    bytes = JS_WriteObject(ctx, &len, code, JS_WRITE_OBJ_BYTECODE);
if (bytes) {
    out = malloc(len); /* `bytes` belongs to this runtime */
    if (out)
        memcpy(out, bytes, len);
    js_free(ctx, bytes);
}
JS_FreeValue(ctx, code);
JS_FreeContext(ctx);
JS_FreeRuntime(rt);
```

On the thread that runs the script:

```c
static void free_code(JSRuntime *rt, void *opaque, const uint8_t *buf)
{
    free((void *)buf);
}

JSValue code = JS_ReadObjectOwned(ctx, out, len, JS_READ_OBJ_BYTECODE | JS_READ_OBJ_LAZY, free_code, NULL);
JSValue result = JS_IsException(code) ? code : JS_EvalFunction(ctx, code);
```

- `JS_EVAL_FLAG_FOR_WRITE` compiles every function at once. Without it the functions wait, and are compiled at the write, which takes longer.
- `JS_ReadObjectOwned` copies nothing and frees the bytes when no function needs them any more. `JS_ReadObject` with `JS_READ_OBJ_LAZY` copies them;
  with `JS_READ_OBJ_BORROW` as well, it does not, and they have to stay until the runtime is freed.
- A syntax error is thrown on the other thread, in its runtime. Hand over its text, or compile the script again where it is needed.
- Read only bytes that this version of the engine wrote for you. The format does not resist a hostile writer.
- For a module use `JS_EVAL_TYPE_MODULE`, and call `JS_ResolveModule` on what was read before it is run.

## What it saves

Milliseconds on an x86-64 PC that did other work too, the best of seven, in a build without the JIT. Compare the columns with each other rather than
with another machine. The first calls of functions are not in them: they take longer after a lazy read.

| script | text | compiled where it runs | compiled and written elsewhere | bytes | read with a copy | read without |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| react-dom | 0.6 MB | 6.2 | 28 | 1.0 MB | 0.33 | 0.09 |
| transformers.js | 2.1 MB | 40 | 164 | 6.0 MB | 1.7 | 0.85 |
| inspector payload | 2.0 MB | 32 | 156 | 5.7 MB | 1.3 | 0.52 |
| jsdom and d3 | 4.4 MB | 41 | 312 | 19.7 MB | 4.0 | 1.6 |
| typescript | 8.7 MB | 113 | 506 | 29.1 MB | 13 | 2.1 |
| Babylon.js | 8.4 MB | 167 | 844 | 46.0 MB | 31 | 4.0 |

Read without a copy, 1.5 to 4% of the time stays on the thread that runs the script.

Compiling elsewhere takes four to eight times as long as compiling where the script runs, because there functions wait for their first call. So this
pays when the text is there well before the thread is free, or when the bytes are kept for the next start. When the script is wanted at once,
compile it where it runs.
