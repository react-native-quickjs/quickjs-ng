// What a host can ask of the engine and give it. embed.c, with the defines and the library the engine was built with.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../quickjs.h"

static int asked;

static void fill(void *opaque, void *buf, size_t len)
{
    asked++;
    memset(buf, *(int *)opaque, len);
}

static double number(JSRuntime *rt, const char *src)
{
    JSContext *ctx = JS_NewContext(rt);
    double d = -1;
    JSValue v;

    assert(ctx != NULL);
    v = JS_Eval(ctx, src, strlen(src), "<test>", 0);
    assert(!JS_IsException(v));
    JS_ToFloat64(ctx, &d, v);
    JS_FreeValue(ctx, v);
    JS_FreeContext(ctx);
    return d;
}

// The functions of one realm find the keys in a Map of another: the hash of a key does not depend on who asks.
static void maps(JSRuntime *rt)
{
    static const char make[] = "new Map([[1, 'one'], ['a key', 'text'], [1.5, 'half'], [10n ** 30n, 'large']])";
    static const char find[] = "[1, 'a key', 1.5, 10n ** 30n].map((k) => Map.prototype.get.call(other, k)).join()";
    JSContext *a = JS_NewContext(rt), *b = JS_NewContext(rt);
    JSValue map = JS_Eval(a, make, strlen(make), "<test>", 0), global = JS_GetGlobalObject(b), v;
    const char *str;

    JS_SetPropertyStr(b, global, "other", map);
    JS_FreeValue(b, global);
    v = JS_Eval(b, find, strlen(find), "<test>", 0);
    str = JS_ToCString(b, v);
    assert(str != NULL && !strcmp(str, "one,text,half,large"));
    JS_FreeCString(b, str);
    JS_FreeValue(b, v);
    JS_FreeContext(a);
    JS_FreeContext(b);
}

int main(void)
{
    int byte = 7;
    double a, b;
    JSRuntime *rt;

    // the keys of the hashes come from the source as well, before the first name is made
    JS_SetRandomSource(fill, &byte);
    rt = JS_NewRuntime();
    assert(rt != NULL && asked == 1);
    a = number(rt, "Math.random()");
    b = number(rt, "Math.random()");
    assert(asked == 3 && a == b && a >= 0 && a < 1);
    byte = 8;
    assert(number(rt, "Math.random()") != a);
    // even with keys that are all zero every name is found, slowly
    assert(number(rt, "const o = {}; for (let i = 0; i < 2000; i++) o['k' + i] = i; let s = 0; for (let i = 0; i < 2000; i++) s += o['k' + i]; s") == 1999000);
    // the system's bytes
    JS_SetRandomSource(NULL, NULL);
    a = number(rt, "Math.random()");
    b = number(rt, "Math.random()");
    assert(asked == 5 && a != b);
    maps(rt);

#if defined(QJS_JIT) && QJS_JIT
#if QJS_JIT_AHEAD
    assert(JS_GetJITMode(rt) == JS_JIT_OFF);
#else
    assert(JS_GetJITMode(rt) == JS_JIT_FULL);
    JS_SetJITMode(rt, JS_JIT_BASELINE);
    assert(JS_GetJITMode(rt) == JS_JIT_BASELINE);
    JS_SetJITMode(rt, JS_JIT_FULL);
    assert(JS_GetJITMode(rt) == JS_JIT_FULL);
#endif
    JS_SetJITMode(rt, JS_JIT_AHEAD);        // there is no saved code
    assert(JS_GetJITMode(rt) == JS_JIT_OFF && JS_GetJITUnitState(rt) == 0);
#endif
    JS_FreeRuntime(rt);
    puts("embed: ok");
    return 0;
}
