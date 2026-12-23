/* lowering-code.sh builds and runs this. The register code of functions that a script makes at run time is the code that compiling the script ahead of time gives them. */
#include "../quickjs.c"

#if QJS_REGVM
static int errors, checked, written, grown;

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

    /* the first time can give a baseline program, which the second time replaces if a call has run it */
    for (i = 0; i < 2 && late->is_lazy; i++) {
        if (js_materialize_function_body(ctx, late))
            break;
        if (js_has_baseline(late))
            ((JSBaselineBlock *)late->late_block)->started = true;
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

typedef struct {
    uint8_t *buf;
    size_t size;
} Blob;

static JSFunctionBytecode *writes;  /* the function that is written */
static JSFunctionBytecode *runs;    /* the function that calls write_caller */
static Blob while_it_runs[2];       /* in plain and in packed form */

static void write_forms(JSContext *ctx, JSFunctionBytecode *b, Blob *out)
{
    int i;

    for (i = 0; i < 2; i++) {
        out[i].buf = JS_WriteObject(ctx, &out[i].size, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b), JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE | (i ? JS_WRITE_OBJ_PACK : 0));
        if (!out[i].buf) {
            printf("not written\n");
            errors++;
            JS_FreeValue(ctx, JS_GetException(ctx));
        }
    }
}

static JSValue write_caller(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const uint8_t *code = runs->regvm_code;

    if (!js_has_baseline(runs)) {
        printf("the function that calls does not run its baseline program\n");
        errors++;
    }
    write_forms(ctx, writes, while_it_runs);
    if (!js_has_baseline(runs) || runs->regvm_code != code) {
        printf("writing changed the program that runs\n");
        errors++;
    }
    return JS_UNDEFINED;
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

/* What is written while the baseline program of `src`, or of the function `sub` in it, runs is what is written if `src` is compiled ahead of
   time. */
static void check_written(JSContext *ctx, const char *src, int sub, const char *want)
{
    JSValue ahead = JS_Eval(ctx, src, strlen(src), "x.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    JSValue f = JS_Eval(ctx, src, strlen(src), "x.js", JS_EVAL_TYPE_GLOBAL), g, r;
    JSValue args[2] = { JS_NewInt32(ctx, 1), JS_NewCFunction(ctx, write_caller, "w", 0) };
    Blob want_written[2];
    int i, k, n_const;

    writes = JS_VALUE_GET_OBJ(f)->u.func.function_bytecode;
    runs = sub < 0 ? writes : inner(writes, sub);
    n_const = writes->cpool_count;
    memset(while_it_runs, 0, sizeof(while_it_runs));
    expect(ctx, "first call", JS_Call(ctx, f, JS_UNDEFINED, 2, args), want);
    expect(ctx, "second call", JS_Call(ctx, f, JS_UNDEFINED, 1, args), want);
    grown += writes->cpool_count > n_const;
    if (writes->is_lazy || runs->is_lazy) {
        printf("the second call did not replace the baseline program\n");
        errors++;
    }
    write_forms(ctx, inner(JS_VALUE_GET_PTR(ahead), 0), want_written);
    if (want_written[0].size == want_written[1].size) {
        printf("the second form is not packed\n");
        errors++;
    }
    for (i = 0; i < 2; i++) {
        if (!while_it_runs[i].buf || !want_written[i].buf || while_it_runs[i].size != want_written[i].size ||
            memcmp(while_it_runs[i].buf, want_written[i].buf, want_written[i].size)) {
            printf("%s: form %d: %d bytes written while it ran, %d ahead of time, or their contents differ\n", src, i, (int)while_it_runs[i].size, (int)want_written[i].size);
            errors++;
        }
        if (while_it_runs[i].buf) {
            r = JS_ReadObject(ctx, while_it_runs[i].buf, while_it_runs[i].size, JS_READ_OBJ_BYTECODE);
            if (JS_VALUE_GET_TAG(r) != JS_TAG_FUNCTION_BYTECODE) {
                expect(ctx, "read", r, "a function");
            } else {
                g = js_closure(ctx, r, NULL, NULL);
                for (k = 0; k < 2; k++)
                    expect(ctx, "written while it ran", JS_Call(ctx, g, JS_UNDEFINED, 1, args), want);
                JS_FreeValue(ctx, g);
            }
        }
        js_free(ctx, while_it_runs[i].buf);
        js_free(ctx, want_written[i].buf);
        written++;
    }
    JS_FreeValue(ctx, args[1]);
    JS_FreeValue(ctx, ahead);
    JS_FreeValue(ctx, f);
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
                  -1, "{\"a\":1,\"b\":[1,2],\"e\":\"TypeError\"}6");
    /* the optimized program has constants that the function did not have: the arrays */
    check_written(ctx, "(function (a, w) { const c = [1, 2.5, 3, 4]; if (w) w(); return c.concat([5, 6, 7, 8]).join() + a })", -1, "1,2.5,3,4,5,6,7,81");
    /* in a loop: at a turn that runs the baseline program, and at one after the call moved to the program that begins at the loop head */
    check_written(ctx, "(function (a, w) { let s = a, t = ''; for (let i = 0; i < 9000; i++) { s = (s + i) | 0; if (i % 1000 == 0) t += i; if (i == 10 && w) w() } return s + t })",
                  -1, "40495501010002000300040005000600070008000");
    check_written(ctx, "(function (a, w) { let s = a, t = ''; for (let i = 0; i < 9000; i++) { s = (s + i) | 0; if (i % 1000 == 0) t += i; if (i == 8000 && w) w() } return s + t })",
                  -1, "40495501010002000300040005000600070008000");
    /* both the function and one in it run their baseline programs */
    check_written(ctx, "(function (a, w) { const o = { z: a }; function g(n) { const p = { n, o: o.z }; if (w) w(); return p.n * 2.5 + p.o } return g(4) + o.z })", 0, "12");
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    if (grown != 1) {
        printf("%d functions with new constants, not 1\n", grown);
        errors++;
    }
    printf("%d functions compared, %d written, %d errors\n", checked, written, errors);
    return errors != 0;
}
#else
int main(void)
{
    puts("no register code in this build");
    return 0;
}
#endif
