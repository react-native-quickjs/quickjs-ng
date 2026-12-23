/* lowering-code.sh builds and runs this. The register code of functions that a script makes at run time is the code that compiling the script ahead of time gives them. */
#include "../quickjs.c"

#if QJS_REGVM
static int errors, checked;

static JSFunctionBytecode *inner(JSFunctionBytecode *b, int n)
{
    int i;

    for (i = 0; i < b->cpool_count; i++) {
        if (JS_VALUE_GET_TAG(b->cpool[i]) == JS_TAG_FUNCTION_BYTECODE && n-- == 0)
            return JS_VALUE_GET_PTR(b->cpool[i]);
    }
    return NULL;
}

static void compare(JSContext *ctx, const char *what, JSFunctionBytecode *ahead, JSFunctionBytecode *late)
{
    JSFunctionBytecode *a, *b;
    int i;

    /* the first time can give a baseline program, which the second time replaces */
    for (i = 0; i < 2 && late->is_lazy; i++) {
        if (js_materialize_function_body(ctx, late))
            break;
    }
    if (late->is_lazy) {
        printf("%s: not lowered\n", what);
        errors++;
        return;
    }
    checked++;
    if (ahead->regvm_len != late->regvm_len || ahead->regvm_reg_count != late->regvm_reg_count ||
        memcmp(ahead->regvm_code, late->regvm_code, ahead->regvm_len)) {
        printf("%s: %d bytes of code ahead of time, %d at run time, or their contents differ\n", what, (int)ahead->regvm_len, (int)late->regvm_len);
        errors++;
    }
    for (i = 0; (a = inner(ahead, i)) != NULL; i++) {
        b = inner(late, i);
        if (!b) {
            printf("%s: a function is missing\n", what);
            errors++;
            return;
        }
        compare(ctx, what, a, b);
    }
}

/* `src` evaluates to a function, the first one that it contains. */
static void check(JSContext *ctx, const char *src)
{
    JSValue ahead = JS_Eval(ctx, src, strlen(src), "x.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    JSValue f = JS_Eval(ctx, src, strlen(src), "x.js", JS_EVAL_TYPE_GLOBAL);
    JSFunctionBytecode *a;

    if (JS_IsException(ahead) || !JS_IsFunction(ctx, f) || !(a = inner(JS_VALUE_GET_PTR(ahead), 0))) {
        printf("%s: not a function\n", src);
        errors++;
    } else {
        compare(ctx, src, a, JS_VALUE_GET_OBJ(f)->u.func.function_bytecode);
    }
    JS_FreeValue(ctx, ahead);
    JS_FreeValue(ctx, f);
}

static JSFunctionBytecode *writes;  /* the function that calls write_caller */
static JSValue written;             /* what the reader made of it */
static int written_len;             /* the length of its program */

/* Writes the function that is running and reads it back. */
static JSValue write_caller(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    size_t size;
    uint8_t *buf;

    if (!js_has_baseline(writes)) {
        printf("the function that is written does not run its baseline program\n");
        errors++;
    }
    buf = JS_WriteObject(ctx, &size, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, writes), JS_WRITE_OBJ_BYTECODE);
    if (!buf)
        return JS_EXCEPTION;
    written_len = writes->regvm_len;
    written = JS_ReadObject(ctx, buf, size, JS_READ_OBJ_BYTECODE);
    js_free(ctx, buf);
    return JS_IsException(written) ? JS_EXCEPTION : JS_UNDEFINED;
}

static void expect(JSContext *ctx, const char *what, JSValue v, const char *want)
{
    const char *s;

    if (JS_IsException(v))
        v = JS_GetException(ctx);
    s = JS_ToCString(ctx, v);
    if (!s || strcmp(s, want)) {
        printf("%s: %s, not %s\n", what, s ? s : "?", want);
        errors++;
    }
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, v);
}

/* A function that is written while its baseline program runs is an ordinary function where it is read. Returns the
   length of the program that was written. */
static int check_written(JSContext *ctx, const char *src, const char *want)
{
    JSValue f = JS_Eval(ctx, src, strlen(src), "x.js", JS_EVAL_TYPE_GLOBAL), g;
    JSValue args[2] = { JS_NewInt32(ctx, 1), JS_NewCFunction(ctx, write_caller, "w", 0) };
    JSFunctionBytecode *b;
    int i;

    writes = JS_VALUE_GET_OBJ(f)->u.func.function_bytecode;
    written = JS_UNDEFINED;
    expect(ctx, "first call", JS_Call(ctx, f, JS_UNDEFINED, 2, args), want);
    if (JS_VALUE_GET_TAG(written) != JS_TAG_FUNCTION_BYTECODE) {
        printf("nothing was read\n");
        errors++;
    } else {
        b = JS_VALUE_GET_PTR(written);
        if (b->is_lazy || b->is_late || b->regvm_len != written_len) {
            printf("the function that was read waits, or has another program\n");
            errors++;
        }
        g = js_closure(ctx, written, NULL, NULL);
        for (i = 0; i < 3; i++)
            expect(ctx, "written while it ran", JS_Call(ctx, g, JS_UNDEFINED, 1, args), want);
        JS_FreeValue(ctx, g);
    }
    expect(ctx, "second call", JS_Call(ctx, f, JS_UNDEFINED, 1, args), want);
    if (writes->is_lazy) {
        printf("the second call did not replace the baseline program\n");
        errors++;
    }
    JS_FreeValue(ctx, args[1]);
    JS_FreeValue(ctx, f);
    return written_len;
}

int main(void)
{
    /* The first ones stand in a program without a loop, the last ones in a program with one. */
    static const char *const src[] = {
        "(function (a, b) { return a + b * 5 })",
        "(function (n) { let s = 0; for (let i = 0; i < n; i++) s += i * 2 + 1; return s })",
        "(function (o) { return o.a.b + o.a.c * 3 })",
        "(function (a) { let t = 0; for (const x of a) { if (x & 1) continue; t = (t << 1) ^ x } return () => t + a.length })",
        "(function* (n) { for (let i = 0; i < n; i++) yield i * i })",
        "(async function (p) { try { return await p } catch (e) { return e.message } finally { p = null } })",
        "(class { constructor(x) { this.x = x; this.y = 1 } len() { return Math.sqrt(this.x * this.x + this.y * this.y) } })",
        "for (var i = 0; i < 3; i++); (function (a, b) { return a + b * 5 })",
        "for (var i = 0; i < 3; i++); (function (n) { let s = 0; while (n--) s += n; return s })",
    };
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx;
    size_t i;
    int len;

    JS_SetCompileMode(rt, JS_COMPILE_OPTIMIZE);
    ctx = JS_NewContext(rt);
    for (i = 0; i < countof(src); i++)
        check(ctx, src[i]);
    check_written(ctx, "(function (a, w) { let o = { a, b: [a, 2] }; if (w) w(); try { o.c.d } catch (e) { o.e = e.name } return JSON.stringify(o) + ((x) => x + a)(5) })",
                  "{\"a\":1,\"b\":[1,2],\"e\":\"TypeError\"}6");
    /* in a loop: at a turn that runs the baseline program, and at one after the call moved to the program that begins at the loop head */
    len = check_written(ctx, "(function (a, w) { let s = a, t = ''; for (let i = 0; i < 9000; i++) { s = (s + i) | 0; if (i % 1000 == 0) t += i; if (i == 10 && w) w() } return s + t })",
                  "40495501010002000300040005000600070008000");
    if (len == check_written(ctx, "(function (a, w) { let s = a, t = ''; for (let i = 0; i < 9000; i++) { s = (s + i) | 0; if (i % 1000 == 0) t += i; if (i == 8000 && w) w() } return s + t })",
                  "40495501010002000300040005000600070008000")) {
        printf("the call did not move\n");
        errors++;
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    printf("%d functions compared, %d errors\n", checked, errors);
    return errors != 0;
}
#else
int main(void)
{
    puts("no register code in this build");
    return 0;
}
#endif
