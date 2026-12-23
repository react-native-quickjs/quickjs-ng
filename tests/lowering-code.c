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

    if (late->is_lazy && js_materialize_function_body(ctx, late)) {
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

    JS_SetCompileMode(rt, JS_COMPILE_OPTIMIZE);
    ctx = JS_NewContext(rt);
    for (i = 0; i < countof(src); i++)
        check(ctx, src[i]);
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
