/* aot-two-runtimes.sh builds and runs this. Two runtimes that both register the bytecode of one source find each their own function by its digest. */
#include "../quickjs.c"

/* a unit without functions */
const JSAotEntry qjs_aot_table[1];
const uint32_t qjs_aot_count = 0;

static JSFunctionBytecode *make(JSContext *ctx, JSValue *pf)
{
    static const char src[] = "(function f(a) { return a + 1 })";

    *pf = JS_Eval(ctx, src, sizeof(src) - 1, "x.js", JS_EVAL_TYPE_GLOBAL);
    return JS_VALUE_GET_OBJ(*pf)->u.func.function_bytecode;
}

int main(void)
{
    static const uint8_t digest[16] = { 1, 2, 3 };
    JSRuntime *rt[2];
    JSContext *ctx[2];
    JSValue f[2];
    JSFunctionBytecode *b[2];
    int i, errors = 0;

    for (i = 0; i < 2; i++) {
        rt[i] = JS_NewRuntime();
        ctx[i] = JS_NewContext(rt[i]);
        b[i] = make(ctx[i], &f[i]);
        rbc_add(digest, b[i]);
    }
    for (i = 0; i < 2; i++) {
        if (rat_bc(rt[i], digest) != b[i]) {
            printf("runtime %d finds %s\n", i, rat_bc(rt[i], digest) ? "the function of the other one" : "nothing");
            errors++;
        }
    }
    rbc_del(b[0]);
    if (rat_bc(rt[0], digest) || rat_bc(rt[1], digest) != b[1]) {
        puts("a removed function is found, or the other one is lost");
        errors++;
    }
    for (i = 0; i < 2; i++) {
        JS_FreeValue(ctx[i], f[i]);
        JS_FreeContext(ctx[i]);
        JS_FreeRuntime(rt[i]);
    }
    printf("%d errors\n", errors);
    return errors != 0;
}
