// What a host can ask of the engine and give it. embed.c, with the defines and the library the engine was built with.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../quickjs.h"
#ifdef QJS_EMBED
#include "../quickjs-embed.h"
#endif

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

static JSValue eval(JSContext *ctx, const char *src)
{
    JSValue v = JS_Eval(ctx, src, strlen(src), "<test>", 0);

    assert(!JS_IsException(v));
    return v;
}

// a host's function that puts a new object, made as `magic` says, into one that is old
static JSValue put(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    JSValue v = magic ? JS_CallConstructor(ctx, argv[1], argc - 2, argv + 2) : JS_Call(ctx, argv[1], JS_UNDEFINED, argc - 2, argv + 2);

    if (JS_IsException(v))
        return v;
    JS_SetPropertyStr(ctx, argv[0], "last", v);
    return JS_UNDEFINED;
}

// What the public functions return is the host's until it frees it, also when it is kept where the engine does not look, or only by an old object.
static void held(JSRuntime *rt)
{
    static const char setup[] =
        "globalThis.old = {}; globalThis.C = class { constructor(n) { this.n = n; } }; globalThis.F = function (n) { this.n = n; };"
        "globalThis.make = (n) => ({ n }); globalThis.o = { get g() { return { n: 5 }; }, m(n) { return [n]; } };"
        "globalThis.churn = () => { let a = []; for (let i = 0; i < 4000; i++) { a.push({ i }, [i]); if (i % 500 == 0) a = []; } return a.length; };"
        "for (let i = 0; i < 3000; i++) { new C(i); new F(i); make(i); o.g; o.m(i); }"
        "globalThis.putBoth = () => { put(old, make, 6); churn(); let a = old.last.n; construct(old, C, 7); churn(); let b = old.last.n;"
        "construct(old, F, 8); churn(); return a * 100 + b * 10 + old.last.n; }";
    enum { KINDS = 11, MANY = 40 };
    JSContext *ctx = JS_NewContext(rt);
    JSValue g = JS_GetGlobalObject(ctx), churn, c, f, make, o, old, n, v;
    JSValue *kept = malloc(sizeof(JSValue) * KINDS * MANY);
    int i, k, round, got;
    char name[16];

    JS_SetPropertyStr(ctx, g, "put", JS_NewCFunctionMagic(ctx, put, "put", 3, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, g, "construct", JS_NewCFunctionMagic(ctx, put, "construct", 3, JS_CFUNC_generic_magic, 1));
    JS_FreeValue(ctx, eval(ctx, setup));
    churn = JS_GetPropertyStr(ctx, g, "churn"); c = JS_GetPropertyStr(ctx, g, "C"); f = JS_GetPropertyStr(ctx, g, "F");
    make = JS_GetPropertyStr(ctx, g, "make"); o = JS_GetPropertyStr(ctx, g, "o"); old = JS_GetPropertyStr(ctx, g, "old");
    for (round = 0; round < 4; round++) {
        for (i = 0; i < MANY; i++) {
            JSValue *a = kept + i * KINDS;
            JSAtom m = JS_NewAtom(ctx, "m");

            n = JS_NewInt32(ctx, i);
            a[0] = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, a[0], "n", JS_NewInt32(ctx, i));
            a[1] = JS_NewArray(ctx);
            JS_SetPropertyUint32(ctx, a[1], 0, JS_NewInt32(ctx, i));
            a[2] = JS_CallConstructor(ctx, c, 1, (JSValueConst *)&n);
            a[3] = JS_CallConstructor(ctx, f, 1, (JSValueConst *)&n);
            a[4] = JS_Call(ctx, make, JS_UNDEFINED, 1, (JSValueConst *)&n);
            a[5] = JS_GetPropertyStr(ctx, o, "g");
            a[6] = JS_Invoke(ctx, o, m, 1, (JSValueConst *)&n);
            a[7] = eval(ctx, "({ n: 3 })");
            a[8] = eval(ctx, "[4]");
            a[9] = JS_ParseJSON(ctx, "{\"n\":9}", 7, "<test>");
            a[10] = JS_NewObjectProto(ctx, a[0]);       // and this one holds a[0] once more
            JS_FreeAtom(ctx, m);
            // half of them only in an old object
            for (k = 0; k < KINDS; k++) {
                assert(JS_IsObject(a[k]));
                if (i % 2) {
                    snprintf(name, sizeof(name), "p%d", i * KINDS + k);
                    if (k % 2)
                        JS_DefinePropertyValueStr(ctx, old, name, a[k], JS_PROP_C_W_E);
                    else
                        JS_SetPropertyStr(ctx, old, name, a[k]);
                }
            }
            if (i % 4 == 3) {
                v = JS_Call(ctx, churn, JS_UNDEFINED, 0, NULL);
                assert(!JS_IsException(v));
                JS_FreeValue(ctx, v);
            }
        }
        if (round == 2)
            JS_RunGC(rt);
        for (i = 0; i < MANY * KINDS; i++) {
            static const int want[KINDS] = { -1, -1, -1, -1, -1, 5, -1, 3, 4, 9, -1 };

            k = i % KINDS;
            snprintf(name, sizeof(name), "p%d", i);
            v = i / KINDS % 2 ? JS_GetPropertyStr(ctx, old, name) : kept[i];
            n = k == 1 || k == 6 || k == 8 ? JS_GetPropertyUint32(ctx, v, 0) : JS_GetPropertyStr(ctx, v, "n");
            assert(JS_IsNumber(n) && !JS_ToInt32(ctx, &got, n) && got == (want[k] < 0 ? i / KINDS : want[k]));
            JS_FreeValue(ctx, v);
        }
        v = eval(ctx, "putBoth()");
        assert(!JS_ToInt32(ctx, &got, v) && got == 678);
    }
    free(kept);
    JS_FreeValue(ctx, churn); JS_FreeValue(ctx, c); JS_FreeValue(ctx, f); JS_FreeValue(ctx, make); JS_FreeValue(ctx, o); JS_FreeValue(ctx, old);
    JS_FreeValue(ctx, g);
    JS_FreeContext(ctx);
}

#ifdef QJS_EMBED
// JS_IsDenseArray: a plain value for each index below the length, and nothing runs to find out
static void dense(JSRuntime *rt)
{
    static const struct { const char *src; bool want; } cases[] = {
        { "[]", true }, { "[1, 2, 3]", true }, { "[1.5, 2.5]", true }, { "[1, 'a', {}, undefined, null]", true },
        { "Array.from({ length: 1000 }, (_, i) => i)", true }, { "Object.assign([1, 2], { name: 1 })", true },
        { "Object.freeze([1, 'a'])", true }, { "[1, 2, 3].slice(1)", true }, { "new (class extends Array {})(1, 2)", true },
        { "[1, , 3]", false }, { "new Array(5)", false }, { "(() => { const a = [1, 2]; a.length = 5; return a; })()", false },
        { "(() => { const a = [1, 2, 3]; delete a[1]; return a; })()", false },
        { "Object.defineProperty([1, 2], 0, { get() { ran = 1; return 1; } })", false },
        { "new Proxy([1, 2], { get() { ran = 1; }, getOwnPropertyDescriptor() { ran = 1; } })", false },
        { "({ length: 1, 0: 1 })", false }, { "new Uint8Array(3)", false }, { "(function () { return arguments; })(1, 2)", false },
        { "'abc'", false }, { "5", false }, { "null", false },
    };
    JSContext *ctx = JS_NewContext(rt);

    eval(ctx, "globalThis.ran = 0; 0");
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        JSValue v = eval(ctx, cases[i].src);

        if (JS_IsDenseArray(v) != cases[i].want) {
            fprintf(stderr, "JS_IsDenseArray(%s) is not %d\n", cases[i].src, cases[i].want);
            abort();
        }
        JS_FreeValue(ctx, v);
    }
    assert(JS_VALUE_GET_INT(eval(ctx, "ran")) == 0);
    JS_FreeContext(ctx);
}

static JSValue end_job(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JS_EndJob(JS_GetRuntime(ctx));
    return JS_UNDEFINED;
}

static JSValue collect(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JS_RunGC(JS_GetRuntime(ctx));
    return JS_UNDEFINED;
}

static void gone(JSContext *ctx, const char *name, int want)
{
    char src[96];
    JSValue v;
    int is;

    JS_RunGC(JS_GetRuntime(ctx));
    snprintf(src, sizeof(src), "%s.deref() === undefined ? 1 : 0", name);
    v = eval(ctx, src);
    assert(JS_ToInt32(ctx, &is, v) == 0);
    if (is != want) {
        fprintf(stderr, "%s: %s\n", name, is ? "gone too early" : "still there");
        abort();
    }
}

// the host says where a job ends: several calls, compiled code and the engine's own jobs among them; the target of a WeakRef stays until then
static void jobs(JSRuntime *rt)
{
    static const char make[] =
        "globalThis.make = () => { const o = {}; o.self = o; return new WeakRef(o); };"     // only the collector frees such an object
        "globalThis.hot = () => { let n = 0; for (let i = 0; i < 20000; i++) n = (n + i) | 0; return n; };"
        "globalThis.steps = function* () { yield 1; hot(); yield 2; }(); 0";

    for (int i = 0; i < 40; i++) {
        JSContext *ctx = JS_NewContext(rt), *job;
        JSValue global = JS_GetGlobalObject(ctx), v;

        JS_SetPropertyStr(ctx, global, "endJob", JS_NewCFunction(ctx, end_job, "endJob", 0));
        JS_SetPropertyStr(ctx, global, "gc", JS_NewCFunction(ctx, collect, "gc", 0));
        JS_FreeValue(ctx, global);
        JS_SetHostEndsJobs(rt, true);
        eval(ctx, make);

        // made in one call, asked for in later ones, with calls, a generator, an async function and promise jobs in between
        eval(ctx, "globalThis.ref = make(); 0");
        gone(ctx, "ref", 0);
        JS_FreeValue(ctx, eval(ctx, "hot()"));
        gone(ctx, "ref", 0);
        eval(ctx, "steps.next(); 0");
        eval(ctx, "steps.next(); 0");
        gone(ctx, "ref", 0);
        eval(ctx, "globalThis.done = 0; (async () => { await null; hot(); await null; done = 1; })(); 0");
        while (JS_ExecutePendingJob(rt, &job) > 0)
            continue;
        v = eval(ctx, "done");
        assert(JS_VALUE_GET_INT(v) == 1);
        gone(ctx, "ref", 0);
        JS_EndJob(rt);
        gone(ctx, "ref", 1);

        // the end of a job with JS on the stack: what that code holds stays, what only the list held goes
        v = eval(ctx, "(() => { const a = make(), b = make(), o = b.deref(); endJob(); gc(); return (a.deref() === undefined) + 2 * (o.self === o && b.deref() === o); })()");
        assert(JS_VALUE_GET_INT(v) == 3);
        JS_EndJob(rt);
        JS_EndJob(rt);

        // switched off: what was kept until then goes with the next call that returns; and on again: it stays
        eval(ctx, "globalThis.ref = make(); 0");
        JS_SetHostEndsJobs(rt, false);
        eval(ctx, "0");
        gone(ctx, "ref", 1);
        JS_SetHostEndsJobs(rt, true);
        eval(ctx, "globalThis.ref = make(); 0");
        gone(ctx, "ref", 0);
        JS_EndJob(rt);
        gone(ctx, "ref", 1);
        JS_SetHostEndsJobs(rt, false);
        JS_FreeContext(ctx);
    }
}
#endif

int main(void)
{
    int byte = 7;
    double a, b;
    JSRuntime *rt;

    // the keys of the hashes come from the source as well, before the first name is made
    JS_SetRandomSource(fill, &byte);
    rt = JS_NewRuntime();
#ifdef QJS_EMBED
    enum { KEYS = 2 }; // the identity hashes of a host's objects have a key too
#else
    enum { KEYS = 1 };
#endif
    assert(rt != NULL && asked == KEYS);
    a = number(rt, "Math.random()");
    b = number(rt, "Math.random()");
    assert(asked == KEYS + 2 && a == b && a >= 0 && a < 1);
    byte = 8;
    assert(number(rt, "Math.random()") != a);
    // even with keys that are all zero every name is found, slowly
    assert(number(rt, "const o = {}; for (let i = 0; i < 2000; i++) o['k' + i] = i; let s = 0; for (let i = 0; i < 2000; i++) s += o['k' + i]; s") == 1999000);
    // the system's bytes
    JS_SetRandomSource(NULL, NULL);
    a = number(rt, "Math.random()");
    b = number(rt, "Math.random()");
    assert(asked == KEYS + 4 && a != b);
    maps(rt);
    held(rt);
#ifdef QJS_EMBED
    jobs(rt);
    dense(rt);
#endif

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
