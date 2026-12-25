/*
 * A program that never ends has to be stopped by the interrupt handler, soon, whichever way it goes on: a loop of its own, short loops in a long
 * one, a loop that calls, recursion without depth, tail calls. Link it with the engine; QJS_WASM_LAZY says how functions run in debug builds.
 */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../../quickjs.h"

static double now(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}
static double start;
static int asked, late;
static int stop(JSContext *ctx, void *opaque)
{
    double d = now() - start;

    (void)ctx;
    (void)opaque;
    asked++;
    if (d < 100)
        return 0;
    late = d > 1000;
    return 1;
}

/* the bodies of functions of type [] -> [] , all but the last with one local of 32 bits */
static const struct { const char *name, *code; } tests[] = {
    { "a loop", "0,3,64,12,0,11" },
    { "a loop with work", "1,1,127,3,64,32,0,65,3,106,33,0,12,0,11" },
    /* loop { i = 900; loop { i -= 1; br_if i } br 0 } */
    { "short loops in a loop", "1,1,127,3,64,65,132,7,33,0,3,64,32,0,65,1,107,34,0,13,0,11,12,0,11" },
    { "a loop that calls", "0,3,64,16,1,12,0,11" },
    { "tail calls", "0,18,0" },
    /* a function that calls itself twice, with one less */
    { "recursion", "0,65,40,16,2" },
};

int main(void)
{
    unsigned i;
    int bad = 0;

    for (i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
        JSRuntime *rt = JS_NewRuntime();
        JSContext *ctx = JS_NewContext(rt);
        char src[1024];
        JSValue v;

        JS_SetInterruptHandler(rt, stop, NULL);
        /* function 1 is empty and too large to be built into its callers, function 2 is the recursive one */
        snprintf(src, sizeof(src),
                 "const s = (id, b) => [id, b.length & 127 | 128, b.length >> 7, ...b], f = b => [b.length & 127 | 128, b.length >> 7, ...b];"
                 "const m = new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0, ...s(1, [2, 96,0,0, 96,1,127,0]), ...s(3, [3, 0, 0, 1]), ...s(7, [1, 1, 102, 0, 0]),"
                 "...s(10, [3, ...f([%s,11]), ...f([0, ...Array(100).fill(1), 11]),"
                 "...f([0, 32,0,4,64, 32,0,65,1,107,16,2, 32,0,65,1,107,16,2, 11, ...Array(100).fill(1), 11])])]));"
                 "new WebAssembly.Instance(m).exports.f()", tests[i].code);
        asked = late = 0;
        start = now();
        v = JS_Eval(ctx, src, strlen(src), "test", JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(v)) {
            JSValue e = JS_GetException(ctx);
            const char *s = JS_ToCString(ctx, e);

            if (s == NULL || strstr(s, "interrupted") == NULL || late) {
                printf("FAILED %s: %s after %.0f ms\n", tests[i].name, s, now() - start);
                bad = 1;
            } else {
                printf("%s: stopped after %.0f ms, asked %d times\n", tests[i].name, now() - start, asked);
            }
            JS_FreeCString(ctx, s);
            JS_FreeValue(ctx, e);
        } else {
            printf("FAILED %s: it ended\n", tests[i].name);
            bad = 1;
        }
        JS_FreeValue(ctx, v);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
    return bad;
}
