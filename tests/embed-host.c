/* The interface for programs that embed the engine (quickjs-embed.h), from the side of such a program. Each part prints its failed checks; the
   result is 0 when there are none. QJS_EMBED_TEST=NAME runs one part. */
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../quickjs.h"
#include "../quickjs-embed.h"

static int bad;
static const char *part;
static JSRuntime *rt;
static JSContext *ctx;
static JSValue slots[4096];
static QJSHostState hs;

#define CHECK(c) do { if (!(c)) { printf("FAIL %s, line %d: %s\n", part, __LINE__, #c); bad++; } } while (0)

static void show(const char *what)
{
    JSValue e = JS_GetException(ctx);
    const char *s = JS_ToCString(ctx, e);

    printf("FAIL %s: %s: %s\n", part, what, s ? s : "?");
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, e);
    bad++;
}
static QJSSource source(const char *text)
{
    return (QJSSource) { .text = text, .len = strlen(text), .name = JS_UNDEFINED, .source_map_url = JS_UNDEFINED, .host_data = JS_UNDEFINED };
}
static JSValue run(JSContext *c, const char *src)
{
    QJSSource s = source(src);
    JSValue f = JS_CompileScript(c, &s, NULL, 0), v = JS_IsException(f) ? f : JS_RunScript(c, f);

    if (!JS_IsException(f))
        JS_FreeValue(c, f);
    return v;
}
static void is_text(JSContext *c, JSValue v, const char *want, int line)
{
    const char *s;

    if (JS_IsException(v)) {
        JSValue e = JS_GetException(c);
        s = JS_ToCString(c, e);
        JS_FreeValue(c, e);
    } else {
        s = JS_ToCString(c, v);
        JS_FreeValue(c, v);
    }
    if (!s || strcmp(s, want)) {
        printf("FAIL %s, line %d:\n  have %s\n  want %s\n", part, line, s ? s : "(none)", want);
        bad++;
    }
    JS_FreeCString(c, s);
}
#define IS(v, want) is_text(ctx, (v), want, __LINE__)
#define RUN(src, want) IS(run(ctx, src), want)
static void global(const char *name, JSValue v)
{
    JSValue g = JS_GetGlobalObject(ctx);

    JS_SetPropertyStr(ctx, g, name, v);
    JS_FreeValue(ctx, g);
}
static int number(JSValue v)
{
    int n = -1;

    JS_ToInt32(ctx, &n, v);
    JS_FreeValue(ctx, v);
    return n;
}

/* What the stack VM does in another way: a frame does not tell what `this` was, and interceptors are not asked for a property that the object has */
#if QJS_REGVM
#define STACK_VM(regvm, stack) regvm
#else
#define STACK_VM(regvm, stack) stack
#endif

/* ---- host objects ---- */

static int finalized;
static void on_finalize(JSRuntime *r, JSValueConst obj, int class_id) { finalized++; }
static const QJSHostHooks host_hooks = { on_finalize, NULL };

static QJSHostTemplate base = { .depth = 0, .n_fields = 2 }, derived = { .depth = 1, .n_fields = 12 }, other = { .depth = 0, .n_fields = 1 };
static const QJSHostTemplate *base_chain[] = { &base }, *derived_chain[] = { &base, &derived }, *other_chain[] = { &other };

static void objects(void)
{
    JSValue o, p;
    int i;

    o = JS_NewHostObject(ctx, &derived, JS_NULL);
    CHECK(qjs_is_host_object(o) && qjs_host_template(o) == &derived);
    CHECK(JS_GetKind(o) == QJS_KIND_HOST);
    for (i = 0; i < 12; i++)
        JS_SetHostFieldValue(ctx, o, i, i % 3 == 0 ? JS_NewStringLatin1(ctx, (const uint8_t *)"a field", 7) : JS_NewObject(ctx));
    JS_SetHostFieldPointer(ctx, o, 1, &base);
    JS_RunGC(rt);
    finalized = 0;
    p = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, p, "back", JS_DupValue(ctx, o));
    JS_SetHostFieldValue(ctx, o, 11, p); /* a cycle through a field */
    JS_FreeValue(ctx, o);
    JS_RunGC(rt);
    CHECK(finalized == 1);
    o = JS_NewHostData(ctx, &base, JS_NULL);
    CHECK(JS_GetKind(o) == QJS_KIND_HOST_DATA && qjs_class_id(o) == QJS_CLASS_HOST_DATA);
    JS_FreeValue(ctx, o);
    JS_RunGC(rt);
    CHECK(finalized == 2);
}

/* ---- host functions ---- */

static void cb_sum(const QJSHostCall *info)
{
    double s = 0, d;
    uint64_t i;

    for (i = 0; i < info->argc; i++) {
        if (JS_ToFloat64(ctx, &d, info->argv[i])) {
            info->implicit[0] = JS_EXCEPTION;
            return;
        }
        s += d;
    }
    info->implicit[0] = JS_NewFloat64(ctx, s);
}
static void cb_throw(const QJSHostCall *info) { JS_ThrowRangeError(ctx, "from the host"); info->implicit[0] = JS_EXCEPTION; }
/* f(g, x): g(x) + 1, through the slots */
static void cb_call(const QJSHostCall *info)
{
    JSValue *top = hs.top, r;

    top[0] = JS_UNDEFINED;
    top[1] = info->argc > 1 ? info->argv[1] : JS_UNDEFINED;
    hs.top = top + 2;
    r = JS_CallFromHost(ctx, info->argv[0], 1, top + 1);
    hs.top = top;
    if (JS_IsException(r)) {
        info->implicit[0] = r;
        return;
    }
    info->implicit[0] = JS_NewFloat64(ctx, 1 + (JS_IsNumber(r) ? (double)number(r) : 0));
}
static void cb_new(const QJSHostCall *info)
{
    if (JS_IsUndefined(info->implicit[1])) {
        JS_ThrowTypeError(ctx, "not without new");
        info->implicit[0] = JS_EXCEPTION;
        return;
    }
    JS_SetHostFieldValue(ctx, info->argv[-1], 0, JS_NewInt32(ctx, (int)info->argc));
}
static void cb_field(const QJSHostCall *info)
{
    /* data word 1 is field 0 */
    info->implicit[0] = JS_NewInt32(ctx, JS_VALUE_GET_INT(*(JSValue *)((char *)JS_VALUE_GET_PTR(info->argv[-1]) + QJS_OBJECT_DATA_OFFSET + 8)));
}

static JSValue make_fn(QJSHostFn *fn, const char *name, int length)
{
    JSValue owner = JS_NewHostData(ctx, fn, JS_NULL), f;
    JSAtom a = JS_NewAtom(ctx, name);

    f = JS_NewHostFunction(ctx, fn, owner, a, length);
    JS_FreeAtom(ctx, a);
    JS_FreeValue(ctx, owner);
    return f;
}

static void functions(void)
{
    static QJSHostFn sum = { .cb = cb_sum }, thrower = { .cb = cb_throw }, caller = { .cb = cb_call }, none = { 0 };
    static QJSHostFn ctor = { .cb = cb_new, .instance = &base }, field = { .cb = cb_field, .receiver = &base };
    JSValue f, proto;

    global("sum", make_fn(&sum, "sum", 2));
    global("thrower", make_fn(&thrower, "thrower", 0));
    global("caller", make_fn(&caller, "caller", 2));
    global("none", make_fn(&none, "none", 0));
    RUN("sum(1, 2, 3.5) + ' ' + sum() + ' ' + sum.name + ' ' + sum.length + ' ' + typeof none() + ' ' + ('prototype' in sum)", "6.5 0 sum 2 undefined false");
    RUN("sum.apply(null, [1, 2, 3]) + sum.call(1, 2) + Reflect.apply(sum, 0, [5]) + [1, 2].map(sum).length", "15");
    RUN("try { thrower() } catch (e) { e.name + e.message }", "RangeErrorfrom the host");
    RUN("try { new sum() } catch (e) { e.name + ': ' + e.message }", "TypeError: sum is not a constructor");
    RUN("caller((x) => x * 2, 20)", "41");
    RUN("caller((x) => caller((y) => caller(sum, y), x), 1)", "4");
    RUN("try { caller(() => { throw new Error('through') }) } catch (e) { e.message }", "through");
    RUN("(function f() { return caller(f) }) instanceof Function; let deep = 0; try { (function f() { deep++; return caller(f) })() } catch (e) { e.name }", "RangeError");
    RUN("let n = 0; for (let i = 0; i < 200000; i++) n += sum(i, 1); n", "20000100000");
    f = make_fn(&ctor, "Point", 0);
    proto = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, proto, "count", make_fn(&field, "count", 0));
    JS_SetConstructor(ctx, f, proto);
    JS_FreeValue(ctx, proto);
    global("Point", f);
    RUN("new Point(1, 2, 3).count() + '|' + (new Point instanceof Point)", "3|true");
    RUN("class P extends Point { constructor() { super(1, 2); this.x = 1 } }; const p = new P(); p.count() + p.x + (p instanceof P)", "4");
    RUN("try { Point.prototype.count.call({}) } catch (e) { e.name + ': ' + e.message }", "TypeError: Illegal invocation");
    RUN("try { Point() } catch (e) { e.message }", "not without new");
    CHECK(hs.top == hs.base);
}

/* ---- interceptors ---- */

static int hook_get(JSContext *c, JSValueConst holder, JSAtom name, JSValueConst receiver, JSValue *out)
{
    const char *s = JS_AtomToCString(c, name);
    int r = 0;

    if (s && !strncmp(s, "x_", 2))
        *out = JS_NewString(c, s + 2), r = 1;
    else if (s && !strcmp(s, "boom"))
        JS_ThrowTypeError(c, "boom"), r = -1;
    JS_FreeCString(c, s);
    return r;
}
static int hook_query(JSContext *c, JSValueConst holder, JSAtom name, int *flags)
{
    const char *s = JS_AtomToCString(c, name);
    int r = s && !strncmp(s, "x_", 2);

    if (r)
        *flags = JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE;
    JS_FreeCString(c, s);
    return r;
}
static int hook_set(JSContext *c, JSValueConst holder, JSAtom name, JSValueConst value, JSValueConst receiver, bool strict)
{
    const char *s = JS_AtomToCString(c, name);
    int r = s && !strncmp(s, "ro_", 3) ? 2 : s && !strncmp(s, "eat_", 4) ? 1 : 0;

    JS_FreeCString(c, s);
    return r;
}
static int hook_remove(JSContext *c, JSValueConst holder, JSAtom name, bool strict)
{
    const char *s = JS_AtomToCString(c, name);
    int r = s && !strncmp(s, "x_", 2) ? 2 : 0;

    JS_FreeCString(c, s);
    return r;
}
static int hook_names(JSContext *c, JSValueConst holder, JSPropertyEnum **tab, uint32_t *len)
{
    *tab = js_malloc(c, sizeof(**tab) * 2);
    (*tab)[0].atom = JS_NewAtom(c, "x_one");
    (*tab)[0].is_enumerable = true;
    (*tab)[1].atom = JS_NewAtom(c, "x_two");
    (*tab)[1].is_enumerable = false;
    *len = 2;
    return 1;
}
static const QJSInterceptors hooks = { .get = hook_get, .set = hook_set, .query = hook_query, .remove = hook_remove, .names = hook_names };
static QJSHostTemplate hooked = { .n_fields = 0, .interceptors = &hooks };
static const QJSHostTemplate *hooked_chain[] = { &hooked };

static void interceptors(void)
{
    JSValue o = JS_NewHostObject(ctx, &hooked, JS_NULL), v = JS_UNDEFINED;
    JSAtom a = JS_NewAtom(ctx, "x_one");
    int flags;

    global("h", JS_DupValue(ctx, o));
    RUN("h.own = 1; [h.x_abc, h.own, 'x_q' in h, 'q' in h, h.nothing].join()", "abc,1,true,false,");
    RUN("Object.keys(h).sort() + '|' + Object.getOwnPropertyNames(h).sort()", "own,x_one|own,x_one,x_two");
    RUN("h.eat_a = 1; h.ro_a = 1; [h.eat_a, h.ro_a, Reflect.set(h, 'ro_b', 1)].join()", ",,false");
    RUN("try { (function () { 'use strict'; h.ro_a = 1 })() } catch (e) { e.name }", "TypeError");
    RUN("[delete h.x_one, delete h.own, h.own].join()", "false,true,");
    RUN("try { h.boom } catch (e) { e.message }", "boom");
    RUN("const kid = Object.create(h); [kid.x_far, kid.other, 'x_far' in kid].join()", "far,,true");
    RUN("let t = 0; for (let i = 0; i < 1000; i++) t += h.x_ab.length; t", "2000");
    CHECK(JS_GetRealProperty(ctx, o, a, &v, &flags) == 0);
    JS_DefineRealProperty(ctx, o, a, JS_NewInt32(ctx, 5), JS_UNDEFINED, JS_UNDEFINED, JS_PROP_C_W_E | JS_PROP_HAS_VALUE | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_ENUMERABLE);
    CHECK(JS_GetRealProperty(ctx, o, a, &v, &flags) == 1 && number(v) == 5 && flags == JS_PROP_C_W_E);
    RUN("h.x_one", STACK_VM("one", "5"));
    CHECK(JS_DeleteRealProperty(ctx, o, a) == 1 && JS_GetRealProperty(ctx, o, a, &v, NULL) == 0);
    JS_FreeAtom(ctx, a);
    JS_FreeValue(ctx, o);
}

/* ---- jobs and promises ---- */

static int events[8], n_events, n_errors;
static void on_reject(JSContext *c, JSValueConst promise, QJSPromiseEvent event, JSValueConst value, void *opaque) { if (n_events < 8) events[n_events++] = event; }
static void on_job_error(JSContext *c, JSValue e, void *opaque) { n_errors++; JS_FreeValue(c, e); }
static void count_job(void *opaque) { ++*(int *)opaque; }

static void jobs(void)
{
    QJSJobQueue *q = JS_NewJobQueue(rt);
    JSValue f, p;
    int n = 0;

    RUN("var log = []; Promise.resolve(1).then((x) => log.push(x)); log.length", "0");
    f = run(ctx, "(() => { log.push('job'); throw new Error('in a job') })");
    JS_EnqueueFunction(ctx, NULL, f);
    JS_FreeValue(ctx, f);
    JS_EnqueueCallback(ctx, NULL, count_job, &n);
    CHECK(JS_RunJobs(rt, NULL, on_job_error, NULL) >= 0);
    CHECK(n == 1 && n_errors == 1);
    RUN("log.join()", "1,job");

    JS_SetContextJobQueue(ctx, q);
    RUN("Promise.resolve().then(() => log.push('second queue')); 0", "0");
    JS_RunJobs(rt, NULL, NULL, NULL);
    RUN("log.length", "2");
    JS_RunJobs(rt, q, NULL, NULL);
    RUN("log.length", "3");
    JS_SetContextJobQueue(ctx, NULL);
    JS_FreeJobQueue(rt, q);

    JS_SetPromiseRejectHook(rt, on_reject, NULL);
    RUN("var rejected = Promise.reject(1); 0", "0");
    RUN("rejected.catch(() => 0); new Promise((a, b) => { a(1); b(2); a(3) }); 0", "0");
    CHECK(n_events == 4 && events[0] == QJS_REJECT_WITH_NO_HANDLER && events[1] == QJS_HANDLER_ADDED_AFTER_REJECT &&
          events[2] == QJS_REJECT_AFTER_RESOLVED && events[3] == QJS_RESOLVE_AFTER_RESOLVED);
    JS_SetPromiseRejectHook(rt, NULL, NULL);

    p = JS_NewPendingPromise(ctx);
    CHECK(!JS_PromiseHasHandler(p));
    global("pending", JS_DupValue(ctx, p));
    RUN("pending.then((x) => log.push('settled ' + x)); 0", "0");
    CHECK(JS_PromiseHasHandler(p));
    JS_SettlePromise(ctx, p, JS_NewInt32(ctx, 7), false);
    JS_SettlePromise(ctx, p, JS_NewInt32(ctx, 8), false);
    JS_RunJobs(rt, NULL, NULL, NULL);
    RUN("log.at(-1)", "settled 7");
    JS_FreeValue(ctx, p);

    JS_SetContinuationData(rt, JS_NewInt32(ctx, 11));
    RUN("Promise.resolve().then(() => 0); 0", "0");
    JS_SetContinuationData(rt, JS_UNDEFINED);
    CHECK(JS_IsUndefined(JS_GetContinuationData(rt)));
    JS_RunJobs(rt, NULL, NULL, NULL);
    CHECK(JS_IsUndefined(JS_GetContinuationData(rt)));

    JSValue ph[4] = { run(ctx, "((p, parent) => log2.push('init'))"), run(ctx, "(() => log2.push('before'))"), run(ctx, "(() => log2.push('after'))"), run(ctx, "(() => log2.push('resolve'))") };
    JSValueConst off[4] = { JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED };
    RUN("var log2 = []; 0", "0");
    JS_SetContextPromiseHooks(ctx, (JSValueConst *)ph);
    RUN("Promise.resolve(1).then(() => 2); 0", "0");
    JS_RunJobs(rt, NULL, NULL, NULL);
    JS_SetContextPromiseHooks(ctx, off);
    RUN("log2.join()", "init,resolve,init,before,resolve,after");
    for (n = 0; n < 4; n++)
        JS_FreeValue(ctx, ph[n]);
}

/* ---- contexts ---- */

static int global_get(JSContext *c, JSValueConst holder, JSAtom name, JSValueConst receiver, JSValue *out)
{
    const char *s = JS_AtomToCString(c, name);
    int r = s && !strcmp(s, "fromHost");

    if (r)
        *out = JS_NewInt32(c, 42);
    JS_FreeCString(c, s);
    return r;
}
static const QJSInterceptors global_hooks = { .get = global_get };
static QJSHostTemplate global_t = { .n_fields = 1, .interceptors = &global_hooks }, plain_t = { .n_fields = 1 };
static const QJSHostTemplate *global_chain[] = { &global_t }, *plain_chain[] = { &plain_t };

static void contexts(void)
{
    JSContext *a = JS_NewContextWithGlobal(rt, &global_t), *b = JS_NewContextWithGlobal(rt, &plain_t);
    JSValue g, g2, v;

    CHECK(a && b);
    is_text(a, run(a, "var y = 1; let z = 2; [fromHost, y, z, typeof Array, typeof nothing, globalThis.y].join()"), "42,1,2,function,undefined,1", __LINE__);
    is_text(a, run(a, "try { nothing } catch (e) { e.message }"), "nothing is not defined", __LINE__);
    is_text(b, run(b, "var y = 5; function f() { return y } let s = 0; for (let i = 0; i < 1000; i++) s += f(); s"), "5000", __LINE__);
    v = run(b, "({})");
    CHECK(JS_GetObjectContext(v) == b);
    JS_FreeValue(b, v);
    v = run(ctx, "(function () {})");
    CHECK(JS_GetObjectContext(v) == ctx);
    JS_FreeValue(ctx, v);
    g = JS_GetGlobalObject(b);
    CHECK(JS_GetObjectContext(g) == b);
    CHECK(JS_DetachGlobalObject(b) == 0);
    JS_FreeContext(b);
    b = JS_NewContextReusingGlobal(rt, &plain_t, g);
    CHECK(b != NULL);
    g2 = JS_GetGlobalObject(b);
    CHECK(JS_IsStrictEqual(b, g, g2));
    is_text(b, run(b, "typeof y + typeof Array + (globalThis instanceof Object)"), "undefinedfunctiontrue", __LINE__);
    JS_FreeValue(b, g);
    JS_FreeValue(b, g2);
    JS_SetContextHostValue(a, JS_NewObject(a));
    CHECK(JS_IsObject(*JS_GetContextHostSlot(a)));
    JS_FreeContext(a);
    JS_FreeContext(b);
}

/* ---- other threads ---- */

static int interrupts;
static void on_interrupt(JSContext *c, void *opaque) { interrupts++; }
static void *ask(void *opaque) { usleep(20000); JS_RequestInterrupt(rt, on_interrupt, NULL); usleep(20000); JS_TerminateExecution(rt); return NULL; }

static void threads(void)
{
    static const char *const loops[] = { "for (;;) ;", "for (;;) try { for (;;) ; } catch (e) {} finally { continue }", "Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0)", "[1, 2].map(function f() { for (;;) f.x = 1 })",
        /* (module (memory 1 1 shared) (func (export "w") (result i32) (memory.atomic.wait32 (i32.const 0) (i32.const 0) (i64.const -1)))) */
        "if (typeof WebAssembly === 'object') new WebAssembly.Instance(new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,2,1,0,5,4,1,3,1,1,7,5,1,1,119,0,0,10,14,1,12,0,65,0,65,0,66,127,254,1,2,0,11]))).exports.w(); for (;;) ;" };
    pthread_t t;
    JSValue v;
    int i;

    JS_SetCanBlock(rt, true);
    for (i = 0; i < (int)(sizeof(loops) / sizeof(loops[0])); i++) {
        interrupts = 0;
        pthread_create(&t, NULL, ask, NULL);
        v = run(ctx, loops[i]);
        pthread_join(t, NULL);
        CHECK(JS_IsException(v) && JS_IsTerminating(rt) && interrupts == 1);
        JS_FreeValue(ctx, JS_GetException(ctx));
        JS_EndTermination(rt);
        CHECK(!JS_IsTerminating(rt));
        RUN("1 + 1", "2");
    }
    JS_TerminateExecution(rt);
    JS_CancelTerminate(rt);
    RUN("2 + 2", "4");
}

/* ---- the engine's own functions stop too ---- */

static volatile int stop_now;
static int stop_handler(JSContext *c, void *opaque) { return stop_now; }
static void *ask_to_stop(void *by_handler) { usleep(10000); if (by_handler) stop_now = 1; else JS_TerminateExecution(rt); return NULL; }

static void stops(void)
{
    /* what is made before, and what then takes longer than anyone waits: one call that does, or a loop of calls that each do much */
    static const char *const scripts[][2] = {
        { "", "Array.prototype.fill.call({ length: 2 ** 53 - 1 }, 1)" },
        { "", "Array.prototype.reverse.call({ length: 2 ** 53 - 1 })" },
        { "", "Array.prototype.indexOf.call({ length: 2 ** 53 - 1 }, 1)" },
        { "", "Array.prototype.concat.call(Array(4e9), Array(4e9))" },
        { "var a = Array.from({ length: 2e5 }, (_, i) => i * 7919 % 2e5)", "for (;;) a.toSorted((x, y) => x - y)" },
        { "var t = 'a'.repeat(1e6), a = Array.from({ length: 1e5 }, (_, i) => t.slice(i % 7919))", "a.sort()" },
        { "var a = new Float64Array(2e6)", "for (;;) a.fill(1)" },
        { "var s = 'a'.repeat(2e7), t = 'a'.repeat(4e6) + 'b' + 'a'.repeat(4e6)", "s.indexOf(t)" },
        { "var s = 'a'.repeat(4e6)", "for (;;) s.includes('b')" },
        { "var s = 'a' + '\\u0323\\u0300'.repeat(1e6)", "s.normalize()" },
        { "var s = 'a'.repeat(40) + 'b'", "/(a+)+$/.test(s)" },
        { "var s = 'a'.repeat(1e5) + 'b'", "/(a*)\\1c|(a*)\\2d/.test(s)" },
        { "var s = '[\\\\u{1}-\\\\u{10ffff}]'.repeat(1e5)", "new RegExp(s, 'iu')" },
        { "var b = 7n ** 350000n", "for (;;) b.toString(7)" },
        { "var s = '[' + '{\"a\":[1]},'.repeat(1e5) + '1]'", "for (;;) JSON.parse(s)" },
        { "var s = 'function f() { g(1) }'.repeat(1e5)", "for (;;) (0, eval)(s)" },
    };
    pthread_t t;
    JSValue v;
    int i, by_handler;

    for (by_handler = 0; by_handler < 2; by_handler++) {
        JS_SetInterruptHandler(rt, by_handler ? stop_handler : NULL, NULL);
        for (i = 0; i < (int)(sizeof(scripts) / sizeof(scripts[0])); i++) {
            v = run(ctx, scripts[i][0]);
            CHECK(!JS_IsException(v));
            JS_FreeValue(ctx, v);
            pthread_create(&t, NULL, ask_to_stop, by_handler ? &t : NULL);
            v = run(ctx, scripts[i][1]);
            pthread_join(t, NULL);
            stop_now = 0;
            if (!JS_IsException(v))
                printf("ended by itself: %s\n", scripts[i][1]);
            CHECK(JS_IsException(v) && JS_IsTerminating(rt) == !by_handler);
            JS_FreeValue(ctx, v);
            v = JS_GetException(ctx);
            CHECK(JS_IsUncatchableError(v) || !by_handler);
            JS_FreeValue(ctx, v);
            JS_EndTermination(rt);
            RUN("a = b = s = t = 0; 1 + 1", "2");
        }
    }
}

/* ---- weak cells and memory ---- */

static int deaths;
static void on_death(JSRuntime *r, QJSWeakCell *cell) { deaths++; }
static int gcs;
static void on_gc(JSRuntime *r, void *opaque) { gcs++; }
static size_t on_limit(JSRuntime *r, size_t limit, void *opaque) { ++*(int *)opaque; return limit; }

/* Objects in cycles that each keep much outside of the engine. */
static int holders, most_holders;
static void holder_finalizer(JSRuntime *r, JSValueConst o) { holders--; JS_AdjustExternalMemory(r, -(1 << 20)); }
static JSClassDef holder_class = { "Holder", .finalizer = holder_finalizer };
static JSClassID holder_id;
static JSValue js_holder(JSContext *c, JSValueConst this_val, int argc, JSValueConst *argv)
{
    if (++holders > most_holders)
        most_holders = holders;
    JS_AdjustExternalMemory(JS_GetRuntime(c), 1 << 20);
    return JS_NewObjectClass(c, holder_id);
}

static void external_memory(void)
{
    JSValue g = JS_GetGlobalObject(ctx);

    JS_NewClassID(rt, &holder_id);
    JS_NewClass(rt, holder_id, &holder_class);
    JS_SetPropertyStr(ctx, g, "holder", JS_NewCFunction(ctx, js_holder, "holder", 0));
    JS_FreeValue(ctx, g);
    /* much else is alive, so the heap hardly grows by these */
    RUN("globalThis.live = Array.from({ length: 300000 }, (_, i) => ({ i }));"
        "for (let i = 0; i < 8000; i++) { const o = holder(); o.self = o; } delete globalThis.live; delete globalThis.holder; 1", "1");
    JS_RunGC(rt);
    CHECK(holders == 0);
    if (getenv("QJS_GC_PIECES"))
        return;         /* a collection in pieces does not count this memory when it decides to begin */
    if (most_holders >= 1000)
        printf("%d of 8000 at once\n", most_holders);
    CHECK(most_holders < 1000);
}

static void memory(void)
{
    QJSWeakCell cell = { 0 }, cell2 = { 0 };
    int limits = 0;
    QJSGCHooks gc = { on_gc, on_gc, on_limit, NULL, &limits }, none = { 0 };
    JSValue o = JS_NewObject(ctx);

    JS_SetDeathHook(rt, on_death);
    JS_WeakCellInit(ctx, &cell, o);
    JS_WeakCellInit(ctx, &cell2, o);
    JS_WeakCellClear(rt, &cell2);
    CHECK(JS_VALUE_GET_PTR(cell.value) == JS_VALUE_GET_PTR(o));
    JS_RunGC(rt);
    CHECK(deaths == 0);
    JS_FreeValue(ctx, o);
    JS_RunGC(rt);
    CHECK(deaths == 1 && JS_IsUninitialized(cell.value));
    JS_SetGCHooks(rt, &gc);
    JS_RunGC(rt);
    CHECK(gcs == 2);
    CHECK(JS_AdjustExternalMemory(rt, 1000) == 1000 && JS_AdjustExternalMemory(rt, -1000) == 0);
    JS_SetGCHooks(rt, &none);
    JS_ReleaseSpareMemory(rt);
    RUN("[1, 2, 3].map((x) => ({ x })).length", "3");
}

/* ---- scripts and saved code ---- */

static JSValue on_import(JSContext *c, const QJSScriptInfo *importer, JSValueConst specifier, int phase, JSValueConst attributes, void *opaque)
{
    JSValue p = JS_NewPendingPromise(c), o = JS_NewObject(c);

    JS_SetPropertyStr(c, o, "from", JS_DupValue(c, specifier));
    JS_SetPropertyStr(c, o, "data", JS_DupValue(c, importer ? importer->host_data : JS_UNDEFINED));
    JS_SettlePromise(c, p, o, false);
    JS_FreeValue(c, o);
    return p;
}
static int on_codegen(JSContext *c, JSValueConst src, bool is_code_like, JSValue *replacement, void *opaque)
{
    int *mode = opaque;

    if (*mode == 2)
        *replacement = JS_NewString(c, "'replaced'");
    return *mode != 0;
}

static void scripts(void)
{
    QJSSource s = source("var made = (made ?? 0) + 1; function named(a) { return a + made }\nnamed(10)");
    JSContext *b = JS_NewContext(rt);
    JSValue f, name = JS_NewString(ctx, "a/file.js"), v;
    QJSScriptInfo info;
    QJSCode code = { 0 };
    uint8_t *saved;
    size_t len;
    int line, column, position, mode;

    s.name = name;
    s.host_data = name;
    s.line_offset = 5;
    s.column_offset = 3;
    s.host_hash = 77;
    f = JS_CompileScript(ctx, &s, NULL, 0);
    CHECK(!JS_IsException(f));
    IS(JS_RunScript(ctx, f), "11");
    IS(JS_RunScript(ctx, f), "12");
    is_text(b, JS_RunScript(b, f), "11", __LINE__); /* and in another context */
    CHECK(JS_GetScriptInfo(ctx, f, &info) && info.line_offset == 5 && info.host_hash == 77 && !info.is_module && JS_IsString(info.name));
    v = run(ctx, "named");
    CHECK(JS_GetFunctionPlace(ctx, v, &line, &column, &position));
    CHECK(line == 5 && position == 28 && column == 3 + 28);
    CHECK(JS_GetScriptInfo(ctx, v, &info));
    IS(JS_GetScriptSource(ctx, info.id), s.text);
    CHECK(JS_GetScriptInfoById(ctx, info.id, &info) && !JS_GetScriptInfoById(ctx, 1 << 29, &info));
    JS_FreeValue(ctx, v);
    saved = JS_WriteCode(ctx, &len, f);
    CHECK(saved != NULL);
    JS_FreeValue(ctx, f);
    code.data = saved;
    code.len = len;
    f = JS_CompileScript(b, &s, &code, 0);
    CHECK(!code.rejected);
    is_text(b, JS_RunScript(b, f), "12", __LINE__);
    is_text(b, run(b, "named.toString()"), "function named(a) { return a + made }", __LINE__);
    JS_FreeValue(b, f);
    s.text = "2";
    s.len = 1;
    f = JS_CompileScript(b, &s, &code, 0);
    CHECK(code.rejected);
    is_text(b, JS_RunScript(b, f), "2", __LINE__);
    JS_FreeValue(b, f);
    js_free(ctx, saved);

    JSAtom params[2] = { JS_NewAtom(ctx, "p"), JS_NewAtom(ctx, "q") };
    JSValue scope = run(ctx, "({ inScope: 100 })"), args[2] = { JS_NewInt32(ctx, 1), JS_NewInt32(ctx, 2) };
    s = source("return p + q + inScope + (() => arguments.length)()");
    f = JS_CompileFunctionWithParams(ctx, &s, NULL, 2, params, 1, (JSValueConst *)&scope, 0);
    IS(JS_Call(ctx, f, JS_UNDEFINED, 2, (JSValueConst *)args), "105");
    JS_FreeValue(ctx, f);
    JS_FreeValue(ctx, scope);
    s = source("}, function () {");
    f = JS_CompileFunctionWithParams(ctx, &s, NULL, 0, NULL, 0, NULL, 0);
    CHECK(JS_IsException(f));
    JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeAtom(ctx, params[0]);
    JS_FreeAtom(ctx, params[1]);

    JS_SetImportHooks(rt, on_import, NULL, NULL);
    s = source("var got; import('some:module').then((m) => got = m.from + '|' + m.data); 0");
    s.host_data = name;
    f = JS_CompileScript(ctx, &s, NULL, 0);
    IS(JS_RunScript(ctx, f), "0");
    JS_FreeValue(ctx, f);
    JS_RunJobs(rt, NULL, NULL, NULL);
    RUN("got", "some:module|a/file.js");
    JS_SetImportHooks(rt, NULL, NULL, NULL);

    JS_SetCodegenHook(rt, on_codegen, &mode);
    mode = 0;
    RUN("try { eval('1') } catch (e) { e.name }", "EvalError");
    RUN("try { Function('1') } catch (e) { e.name }", "EvalError");
    mode = 1;
    RUN("eval('1 + 1') + Function('return 2')()", "4");
    mode = 2;
    RUN("eval('1')", "replaced");
    JS_SetCodegenHook(rt, NULL, NULL);
    JS_FreeValue(ctx, name);
    JS_FreeContext(b);
}

/* ---- modules ---- */

static JSModuleDef *mods[4];
static JSModuleDef *on_resolve(JSContext *c, JSModuleDef *referrer, int request, void *opaque)
{
    QJSModuleRequest r;
    const char *s;
    JSModuleDef *m = NULL;

    JS_GetModuleRequest(referrer, request, &r);
    s = JS_ToCString(c, r.specifier);
    if (s && s[0] >= '0' && s[0] < '4')
        m = mods[s[0] - '0'];
    else
        JS_ThrowReferenceError(c, "no module %s", s);
    JS_FreeCString(c, s);
    return m;
}
static JSValue synthetic_steps(JSContext *c, JSModuleDef *m, void *opaque)
{
    JSAtom a = JS_NewAtom(c, "answer");
    int r = JS_SetSyntheticExport(c, m, a, JS_NewInt32(c, 42));

    JS_FreeAtom(c, a);
    return r < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}
static void on_meta(JSContext *c, JSModuleDef *m, JSValueConst meta, void *opaque) { JS_SetPropertyStr(c, meta, "url", JS_NewString(c, "here:")); }

static void modules(void)
{
    QJSSource s = source("import { answer } from '1';\nimport * as two from '2' with { type: 'x' };\nexport const all = answer + two.later; globalThis.moduleSaw = all + import.meta.url;");
    JSValue m, two, syn, p, name = JS_NewString(ctx, "synthetic"), bad_m;
    JSAtom answer = JS_NewAtom(ctx, "answer");
    QJSModuleRequest r;
    QJSStalled *st;
    int line, column;

    JS_SetImportHooks(rt, NULL, on_meta, NULL);
    m = JS_CompileModule(ctx, &s, NULL, 0);
    s = source("export let later = 1; later = await Promise.resolve(8);");
    two = JS_CompileModule(ctx, &s, NULL, 0);
    syn = JS_NewSyntheticModule(ctx, name, 1, &answer, synthetic_steps, NULL);
    if (JS_IsException(m) || JS_IsException(two) || JS_IsException(syn)) {
        show("compile");
        return;
    }
    mods[0] = JS_VALUE_GET_PTR(m);
    mods[1] = JS_VALUE_GET_PTR(syn);
    mods[2] = JS_VALUE_GET_PTR(two);
    CHECK(JS_ModuleRequestCount(mods[0]) == 2);
    JS_GetModuleRequest(mods[0], 1, &r);
    CHECK(r.n_attributes == 1 && r.line == 1 && r.phase == 1);
    CHECK(JS_ModuleOffsetToPlace(mods[0], 28, &line, &column) && line == 1 && column == 0);
    CHECK(JS_ModuleHasTopLevelAwait(mods[2]) && !JS_ModuleHasTopLevelAwait(mods[0]));
    CHECK(JS_GetModuleStatus(mods[0]) == QJS_MODULE_UNINSTANTIATED);
    if (JS_LinkModule(ctx, mods[0], on_resolve, NULL) < 0)
        show("link");
    CHECK(JS_GetModuleStatus(mods[0]) == QJS_MODULE_INSTANTIATED && JS_ModuleGraphIsAsync(mods[0]));
    p = JS_EvaluateModule(ctx, mods[0]);
    CHECK(JS_IsObject(p) && JS_PromiseState(ctx, p) == JS_PROMISE_PENDING);
    JS_RunJobs(rt, NULL, NULL, NULL);
    CHECK(JS_PromiseState(ctx, p) == JS_PROMISE_FULFILLED);
    CHECK(JS_GetModuleStatus(mods[0]) == QJS_MODULE_EVALUATED);
    RUN("moduleSaw", "50here:");
    JS_FreeValue(ctx, p);

    s = source("globalThis.x = 1;\n  await new Promise(() => 0)");
    bad_m = JS_CompileModule(ctx, &s, NULL, 0);
    mods[3] = JS_VALUE_GET_PTR(bad_m);
    CHECK(JS_LinkModule(ctx, mods[3], on_resolve, NULL) == 0);
    p = JS_EvaluateModule(ctx, mods[3]);
    JS_RunJobs(rt, NULL, NULL, NULL);
    CHECK(JS_GetStalledAwaits(ctx, mods[3], &st) == 1 && st[0].module == mods[3] && st[0].line == 1 && st[0].column == 2);
    js_free(ctx, st);
    JS_FreeValue(ctx, p);
    JS_FreeValue(ctx, bad_m);

    s = source("throw new Error('at the top')");
    bad_m = JS_CompileModule(ctx, &s, NULL, 0);
    mods[3] = JS_VALUE_GET_PTR(bad_m);
    CHECK(JS_LinkModule(ctx, mods[3], on_resolve, NULL) == 0);
    p = JS_EvaluateModule(ctx, mods[3]);
    CHECK(JS_PromiseState(ctx, p) == JS_PROMISE_REJECTED && JS_GetModuleStatus(mods[3]) == QJS_MODULE_ERRORED);
    IS(JS_GetModuleError(ctx, mods[3]), "Error: at the top");
    JS_FreeValue(ctx, p);
    JS_FreeValue(ctx, bad_m);

    JS_SetImportHooks(rt, NULL, NULL, NULL);
    JS_FreeAtom(ctx, answer);
    JS_FreeValue(ctx, name);
    JS_FreeValue(ctx, m);
    JS_FreeValue(ctx, two);
    JS_FreeValue(ctx, syn);
}

/* ---- errors ---- */

/* The host looks at the stack in the middle of a loop, at the next place where the program can be interrupted. */
static void on_look(JSContext *c, void *opaque) { JS_FreeValue(c, run(c, "look()")); }
static void cb_look(const QJSHostCall *info) { JS_RequestInterrupt(rt, on_look, NULL); info->implicit[0] = JS_UNDEFINED; }

static void errors(void)
{
    static QJSHostFn looks = { .cb = cb_look };
    QJSSource s = source("function Foo() { this.bar() }\nFoo.prototype.bar = function bar() { null.x }\nvar e; try { new Foo() } catch (x) { e = x }\ne.stack");
    JSValue name = JS_NewString(ctx, "file.js"), f;

    s.name = name;
    f = JS_CompileScript(ctx, &s, NULL, 0);
    IS(JS_RunScript(ctx, f), "TypeError: Cannot read properties of null (reading 'x')\n    at " STACK_VM("Foo.bar", "bar") " (file.js:2:43)\n    at new Foo (file.js:1:23)\n    at file.js:3:14");
    JS_FreeValue(ctx, f);
    RUN("var u; try { u.a.b } catch (e) { e.message }", "Cannot read properties of undefined (reading 'a')");
    RUN("try { ({}).f() } catch (e) { e.message }", "(intermediate value).f is not a function");
    RUN("globalThis.tag = () => 1; try { tag`x`() } catch (e) { e.message }", "tag(...) is not a function");
    RUN("var obj = {}; try { obj.a.b() } catch (e) { e.message }", "Cannot read properties of undefined (reading 'b')");
    RUN("try { missing } catch (e) { e.name + ': ' + e.message }", "ReferenceError: missing is not defined");
    RUN("try { new RegExp('(?<g>a)(?<g>b)') } catch (e) { e.name + ': ' + e.message }", "SyntaxError: Invalid regular expression: /(?<g>a)(?<g>b)/: Duplicate capture group name");
    /* however many alternatives there are, each can have a group of the same name */
    RUN("new RegExp('(?<g>a)' + '|x'.repeat(255) + '|(?<g>c)').exec('c').groups.g", "c");
    RUN("Error.prepareStackTrace = (e, sites) => sites.map((c) => c.getFunctionName() + ':' + c.getLineNumber()).join(); (function here() { return new Error().stack })()", "here:1,null:1");
    // the one property of a small object that has the function, and a function in two of them
    RUN("delete Error.prepareStackTrace; const calls = { a: 1, run: function other() { return new Error().stack.split('\\n')[1] }, b: {} };"
        " const twice = { one: calls.run, two: calls.run }; [calls.run().includes('[as run]'), twice.one().includes('[as')].join()", "true,false");
    RUN("delete Error.prepareStackTrace; Error.stackTraceLimit = 1; const kept = (function a() { return new Error('x').stack.split('\\n').length })(); Error.stackTraceLimit = 10; kept", "2");
    /* the first variable that a condition or the body of an arrow function reads is at the last operation of the whole, as in V8 */
    RUN("['while ($ + _) {}', 'while ($.b.c) {}', 'do {} while ($ + _)', 'for (; $ + _;) {}', 'for (;; $ + _) {}', '(() => $ + _)()'].map((src) => {"
        " try { (0, eval)(src) } catch (e) { return e.stack.split('\\n')[1].match(/:(\\d+)\\)?$/)[1] } }).join()", "10,12,16,10,11,10");
    /* compiled code makes neither object; the stack names the class of the one whose method runs */
    global("interrupt", make_fn(&looks, "interrupt", 0));
    RUN("class Other { constructor(x) { this.y = x } }"
        "class Sum { constructor(x) { this.n = x } add(x, k) { const o = new Other(x); for (let i = 0; i < k; i++) this.n += o.y & i; return this.n } }"
        "const seen = new Set();"
        "function look() { const l = new Error().stack.split('\\n').find((l) => l.includes('add')); if (l) seen.add(l.trim().split(' ')[1]) }"
        "for (let i = 0; i < 20000; i++) { if ((i & 7) === 0) interrupt(); new Sum(i).add(i, 300) }"
        "[...seen].join()", STACK_VM("Sum.add", "add"));
    JS_FreeValue(ctx, name);
}

/* ---- values ---- */

static int lazies;
static JSValue make_lazy(JSContext *c, JSValueConst obj, JSAtom name, JSValueConst data, void *opaque) { lazies++; return JS_DupValue(c, data); }
static JSValue native_get(JSContext *c, JSValueConst obj, JSAtom name, JSValueConst data, void *opaque) { return JS_NewInt32(c, *(int *)opaque); }
static int native_set(JSContext *c, JSValueConst obj, JSAtom name, JSValueConst value, JSValueConst data, void *opaque) { JS_ToInt32(c, opaque, value); return 1; }

/* To a program, a property that reads and writes through functions of the host is data: what a definition leaves out stays as it is. */
static void host_data(void)
{
    static const int all = JS_PROP_C_W_E;
    JSAtom y = JS_NewAtom(ctx, "y"), z = JS_NewAtom(ctx, "z"), w = JS_NewAtom(ctx, "w"), n = JS_NewAtom(ctx, "n");
    int ny = 1, nz = 2, nw = 3, nn = 4;
    JSValue o = JS_NewObject(ctx);

    JS_FreeValue(ctx, run(ctx, "'use strict'; var D = k => { const d = Object.getOwnPropertyDescriptor(data, k); return d.get ? 'accessor' : String(d.value) + (d.writable ? 'w' : '-') +"
                               "(d.enumerable ? 'e' : '-') + (d.configurable ? 'c' : '-'); };"
                               "var def = (k, d) => Reflect.defineProperty(data, k, d);"
                               "var put = (o, k, v) => { 'use strict'; try { o[k] = v; return 'set'; } catch (e) { return e.name; } };"));
    global("data", JS_DupValue(ctx, o));
#define HOST_DATA(name, set, room, flags) CHECK(JS_DefineNativeDataProperty(ctx, o, name, native_get, set, JS_UNDEFINED, &room, flags) >= 0)
    HOST_DATA(y, native_set, ny, all);

    /* only the attributes change: the host's functions stay */
    RUN("[def('y', { writable: false }), D('y'), put(data, 'y', 5), D('y')].join()", "true,1-ec,TypeError,1-ec");
    ny = 11;
    RUN("[data.y, def('y', { writable: true }), D('y'), put(data, 'y', 12), D('y')].join()", "11,true,11wec,set,12wec");
    CHECK(ny == 12);
    RUN("[def('y', { enumerable: false }), D('y'), def('y', { writable: true }), D('y')].join()", "true,12w-c,true,12w-c");

    /* a value goes to the host, also when a program cannot assign to it */
    RUN("[def('y', { value: 13 }), D('y')].join()", "true,13w-c");
    CHECK(ny == 13);
    RUN("[def('y', { value: 14, writable: false, enumerable: true }), D('y'), def('y', { value: 15 }), D('y')].join()", "true,14-ec,true,15-ec");
    CHECK(ny == 15);

    /* one that is not configurable can still become read-only, and nothing else then */
    RUN("[def('y', { writable: true, configurable: false }), def('y', { value: 16 }), D('y'), def('y', { enumerable: false }), def('y', { get() {} })].join()", "true,true,16we-,false,false");
    CHECK(ny == 16);
    RUN("[def('y', { writable: false }), D('y'), def('y', { writable: true }), def('y', { value: 17 }), def('y', { value: 16 }), def('y', {}), D('y')].join()",
        "true,16-e-,false,false,true,true,16-e-");
    CHECK(ny == 16);

    /* without a function for the value it becomes ordinary data, as it was */
    HOST_DATA(z, NULL, nz, all);
    RUN("[def('z', { value: 21 }), D('z')].join()", "true,21wec");
    nz = 22;
    RUN("data.z", "21");
    HOST_DATA(w, NULL, nw, JS_PROP_WRITABLE);
    RUN("[D('w'), put(data, 'w', 31), D('w'), put(data, 'w', 32), D('w')].join()", "3w--,set,31w--,set,32w--");
    CHECK(nw == 3);

    /* an object that inherits it gets a property of its own */
    HOST_DATA(z, native_set, nz, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
    RUN("var heir = Object.create(data); [put(heir, 'z', 'mine'), JSON.stringify(Object.getOwnPropertyDescriptor(heir, 'z')), D('z')].join()",
        "set,{\"value\":\"mine\",\"writable\":true,\"enumerable\":true,\"configurable\":true},22w-c");
    RUN("var own = { __proto__: data, put(v) { 'use strict'; try { super.z = v; return 'set'; } catch (e) { return e.name; } } };"
        "[own.put(5), own.z, Object.defineProperty(own, 'z', { writable: false }).put(6), own.z, Object.defineProperty(own, 'z', { get() { return 7; } }).put(8), own.z, D('z')].join()",
        "set,5,TypeError,5,TypeError,7,22w-c");
    RUN("[def('z', { writable: false }), put(Object.create(data), 'z', 1), D('z')].join()", "true,TypeError,22--c");
    CHECK(nz == 22);

    /* an accessor of the program has nothing of it */
    RUN("[def('z', { get() { return 'got'; } }), D('z'), typeof Object.getOwnPropertyDescriptor(data, 'z').set, data.z].join()", "true,accessor,undefined,got");

    /* a frozen object: the host goes on giving the values */
    HOST_DATA(n, native_set, nn, JS_PROP_WRITABLE | JS_PROP_ENUMERABLE);
    HOST_DATA(z, native_set, nz, all);
    CHECK(JS_FreezeObject(ctx, o) == true);
    nn = 41;
    nz = 23;
    RUN("[D('n'), D('z'), D('y'), Object.isFrozen(data), put(data, 'n', 1), put(data, 'z', 1), data.n, data.z].join()", "41-e-,23-e-,16-e-,true,TypeError,TypeError,41,23");
    CHECK(nn == 41 && nz == 23);
    JS_FreeValue(ctx, o);

    /* the same for an object of which nothing else is special: it is frozen by its shape */
    o = JS_NewObject(ctx);
    global("data", JS_DupValue(ctx, o));
    HOST_DATA(y, native_set, ny, all);
    RUN("[Object.isSealed(Object.seal(data)), Object.isFrozen(data), D('y'), put(data, 'y', 18)].join()", "true,false,16we-,set");
    RUN("[Object.isFrozen(Object.freeze(data)), D('y'), put(data, 'y', 19)].join()", "true,18-e-,TypeError");
    CHECK(ny == 18);
#undef HOST_DATA
    JS_FreeValue(ctx, o);
    JS_FreeAtom(ctx, y);
    JS_FreeAtom(ctx, z);
    JS_FreeAtom(ctx, w);
    JS_FreeAtom(ctx, n);
}

static void values(void)
{
    static const struct { const char *src; QJSKind kind; } kinds[] = {
        { "1", QJS_KIND_NONE }, { "({})", QJS_KIND_OBJECT }, { "[]", QJS_KIND_ARRAY }, { "(() => 0)", QJS_KIND_FUNCTION }, { "(async () => 0)", QJS_KIND_ASYNC_FUNCTION },
        { "(function* () {})", QJS_KIND_GENERATOR_FUNCTION }, { "(function* () {})()", QJS_KIND_GENERATOR }, { "new Error", QJS_KIND_ERROR }, { "new Date", QJS_KIND_DATE },
        { "/a/", QJS_KIND_REGEXP }, { "new Map", QJS_KIND_MAP }, { "new Set().values()", QJS_KIND_SET_ITERATOR }, { "new Proxy({}, {})", QJS_KIND_PROXY },
        { "new Uint8Array", QJS_KIND_TYPED_ARRAY }, { "new DataView(new ArrayBuffer(1))", QJS_KIND_DATA_VIEW }, { "Promise.resolve()", QJS_KIND_PROMISE }, { "Object('')", QJS_KIND_STRING },
    };
    static const uint64_t words[] = { 5, 7 };
    uint64_t w[3];
    JSValue v, a, b, o;
    JSAtom x = JS_NewAtom(ctx, "x"), y = JS_NewAtom(ctx, "y");
    void *chars;
    uint32_t len;
    bool flag, wide;
    int i, native = 3, h;

    for (i = 0; i < (int)(sizeof(kinds) / sizeof(kinds[0])); i++) {
        v = run(ctx, kinds[i].src);
        if (JS_GetKind(v) != kinds[i].kind) {
            printf("FAIL values: the kind of %s is %d\n", kinds[i].src, JS_GetKind(v));
            bad++;
        }
        JS_FreeValue(ctx, v);
    }
    IS(JS_GetConstructorName(ctx, v = run(ctx, "class Tree {}; new Tree")), "Tree");
    h = JS_GetIdentityHash(ctx, v);
    JS_RunGC(rt);
    CHECK(h > 0 && h < 1 << 30 && JS_GetIdentityHash(ctx, v) == h);
    JS_FreeValue(ctx, v);
    a = run(ctx, "'some' + 'thing'.repeat(300)");
    b = run(ctx, "'some' + 'thing'.repeat(299) + 'thing'");
    CHECK(JS_GetIdentityHash(ctx, a) == JS_GetIdentityHash(ctx, b));
    JS_FreeValue(ctx, a);
    JS_FreeValue(ctx, b);

    v = run(ctx, "var it = new Map([[1, 2], [3, 4]]).entries(); it.next(); it");
    IS(JS_PreviewEntries(ctx, v, &flag), "3,4");
    CHECK(flag);
    JS_FreeValue(ctx, v);
    v = run(ctx, "new Set([1, 2])");
    IS(JS_PreviewEntries(ctx, v, &flag), "1,2");
    CHECK(!flag);
    JS_FreeValue(ctx, v);

    o = JS_NewObject(ctx);
    global("lazy", JS_DupValue(ctx, o));
    CHECK(JS_DefineLazyProperty(ctx, o, x, make_lazy, JS_NewString(ctx, "made"), NULL, JS_PROP_C_W_E) >= 0);
    JS_RunGC(rt);
    RUN("Object.keys(lazy).join() + ('x' in lazy)", "xtrue");
    CHECK(lazies == 0);
    RUN("lazy.x + lazy.x + JSON.stringify(Object.getOwnPropertyDescriptor(lazy, 'x'))", "mademade{\"value\":\"made\",\"writable\":true,\"enumerable\":true,\"configurable\":true}");
    CHECK(lazies == 1);
    CHECK(JS_DefineLazyProperty(ctx, o, x, make_lazy, JS_NewObject(ctx), NULL, JS_PROP_C_W_E) >= 0); /* never read */
    CHECK(JS_DefineNativeDataProperty(ctx, o, y, native_get, native_set, JS_UNDEFINED, &native, JS_PROP_C_W_E) >= 0);
    RUN("var before = lazy.y; lazy.y = 9; before + ' ' + lazy.y + JSON.stringify(Object.getOwnPropertyDescriptor(lazy, 'y'))", "3 9{\"value\":9,\"writable\":true,\"enumerable\":true,\"configurable\":true}");
    CHECK(native == 9);
    CHECK(JS_DefineNativeDataProperty(ctx, o, y, native_get, NULL, JS_UNDEFINED, &native, JS_PROP_C_W_E) >= 0);
    RUN("before = lazy.y; lazy.y = 1; before + ' ' + lazy.y", "9 1");
    CHECK(JS_SetImmutablePrototype(ctx, o) == 0);
    RUN("[Reflect.setPrototypeOf(lazy, {}), Reflect.setPrototypeOf(lazy, Object.prototype)].join()", "false,true");
    RUN("try { new (class extends Object { constructor() { super(); super() } }) } catch (e) { String(e) }", "ReferenceError: Super constructor may only be called once");
    RUN("try { Object.setPrototypeOf(lazy, null) } catch (e) { e.name }", "TypeError");
    /* only that object is fixed, and it stays so when memory is collected */
    RUN("var refused = 0; for (let i = 0; i < 5000; i++) if (!Reflect.setPrototypeOf({ a: i }, { b: i })) refused++; refused", "0");
    JS_RunGC(rt);
    RUN("Reflect.setPrototypeOf(lazy, {})", "false");
    JS_FreeValue(ctx, o);

    a = JS_NewStringLatin1(ctx, (const uint8_t *)"caf\xe9", 4);
    b = JS_NewStringUninitialized(ctx, 2, true, &chars);
    memcpy(chars, (uint16_t[]) { 0x263a, 'z' }, 4);
    v = JS_ConcatStrings(ctx, a, b);
    CHECK(JS_StringLength(v) == 6 && JS_StringIsWide(v) && !JS_StringIsWide(a));
    chars = (void *)JS_FlatString(ctx, v, &len, &wide);
    CHECK(len == 6 && wide && ((uint16_t *)chars)[3] == 0xe9 && ((uint16_t *)chars)[4] == 0x263a);
    IS(v, "caf\xc3\xa9\xe2\x98\xbaz");
    JS_FreeValue(ctx, a);
    JS_FreeValue(ctx, b);
    v = run(ctx, "'a' + 'bcd'.repeat(500)");
    chars = (void *)JS_FlatString(ctx, v, &len, &wide);
    CHECK(len == 1501 && !wide && ((char *)chars)[1500] == 'd');
    JS_FreeValue(ctx, v);
    v = JS_InternString(ctx, JS_NewStringLatin1(ctx, (const uint8_t *)"internThis", 10));
    x = (JS_FreeAtom(ctx, x), JS_KeyToAtom(ctx, v));
    CHECK(qjs_atom_of(v) == x);
    JS_FreeValue(ctx, v);

    a = JS_NewString(ctx, "described");
    v = JS_NewSymbolValue(ctx, a, false);
    IS(JS_GetSymbolDescription(ctx, v), "described");
    CHECK(!JS_IsPrivateSymbol(v) && qjs_atom_of(v) != 0);
    JS_FreeValue(ctx, v);
    v = JS_NewSymbolValue(ctx, a, true);
    CHECK(JS_IsPrivateSymbol(v));
    JS_FreeValue(ctx, v);
    v = JS_NewSymbolValue(ctx, JS_UNDEFINED, false);
    IS(JS_GetSymbolDescription(ctx, v), "undefined");
    JS_FreeValue(ctx, v);
    v = JS_SymbolFor(ctx, a);
    global("sym", v);
    RUN("sym === Symbol.for('described')", "true");
    global("sym", JS_GetWellKnownSymbol(ctx, "iterator"));
    RUN("sym === Symbol.iterator", "true");
    JS_FreeValue(ctx, a);

    v = JS_NewBigIntWords(ctx, true, 2, words);
    CHECK(JS_BigIntWordCount(v) == 2);
    JS_GetBigIntWords(v, &flag, 3, w);
    CHECK(flag && w[0] == 5 && w[1] == 7 && w[2] == 0);
    CHECK(JS_BigIntLow64(v, true, &flag) == (uint64_t)-5 && !flag);
    IS(v, "-129127208515966861317");
    v = JS_NewBigIntWords(ctx, false, 1, (uint64_t[]) { UINT64_MAX });
    CHECK(JS_BigIntLow64(v, false, &flag) == UINT64_MAX && flag);
    CHECK(JS_BigIntLow64(v, true, &flag) == UINT64_MAX && !flag);
    IS(v, "18446744073709551615");
    v = run(ctx, "-(2n ** 63n)");
    CHECK(JS_BigIntLow64(v, true, &flag) == (uint64_t)INT64_MIN && flag);
    JS_FreeValue(ctx, v);
    v = JS_NewBigIntWords(ctx, false, 0, NULL);
    CHECK(JS_BigIntWordCount(v) == 0);
    IS(v, "0");

    v = run(ctx, "var target = () => 1; var bound = target.bind(0); bound");
    b = JS_GetBoundTarget(ctx, v);
    global("found", b);
    RUN("found === target", "true");
    JS_FreeValue(ctx, v);
    v = run(ctx, "var px = new Proxy({}, {}); px");
    CHECK(JS_RevokeProxy(ctx, v) == 0);
    RUN("try { px.a } catch (e) { e.name }", "TypeError");
    JS_FreeValue(ctx, v);
    JS_FreeAtom(ctx, x);
    JS_FreeAtom(ctx, y);
}

/* embed-host-test FILE runs a script as a host does, with console.log. */
static void cb_print(const QJSHostCall *info)
{
    uint64_t i;

    for (i = 0; i < info->argc; i++) {
        const char *s = JS_ToCString(ctx, info->argv[i]);

        printf("%s%s", i ? " " : "", s ? s : "?");
        JS_FreeCString(ctx, s);
    }
    printf("\n");
}

static void run_file(const char *file)
{
    static QJSHostFn print = { .cb = cb_print };
    static char text[1 << 20];
    FILE *f = fopen(file, "rb");
    JSValue console = JS_NewObject(ctx), name = JS_NewString(ctx, file), code, v;
    QJSSource s;

    if (!f)
        exit(2);
    text[fread(text, 1, sizeof(text) - 1, f)] = 0;
    fclose(f);
    JS_SetPropertyStr(ctx, console, "log", make_fn(&print, "log", 0));
    global("console", console);
    s = source(text);
    s.name = name;
    code = JS_CompileScript(ctx, &s, NULL, 0);
    v = JS_IsException(code) ? JS_EXCEPTION : JS_RunScript(ctx, code);
    if (JS_IsException(v))
        show(file);
    JS_FreeValue(ctx, v);
    JS_FreeValue(ctx, code);
    JS_FreeValue(ctx, name);
    JS_RunJobs(rt, NULL, NULL, NULL);
}

/* ---- what waits ---- */

static void cb_set_kept(const QJSHostCall *info) { JS_SetContinuationData(rt, JS_DupValue(ctx, info->argv[0])); }
static void cb_get_kept(const QJSHostCall *info) { info->implicit[0] = JS_GetContinuationData(rt); }

/* `await f()` makes a promise only where somebody can see it, and goes on without a job where none waits. Neither shows in what the host keeps with
   a continuation, nor in the callers that a trace names: both are as in the same function with the promise in a variable. */
static void awaited(void)
{
    static QJSHostFn set = { .cb = cb_set_kept }, get = { .cb = cb_get_kept };

    global("setKept", make_fn(&set, "setKept", 1));
    global("getKept", make_fn(&get, "getKept", 0));
    RUN("var out = [], callees = {"
        "  returns: async () => 1,"
        "  sets: async () => { setKept('callee'); },"
        "  waits: async () => { await null; out.push(getKept()); },"
        "  setsAndWaits: async () => { setKept('before'); await null; out.push(getKept()); setKept('after'); await 1; out.push(getKept()); },"
        "  waitsLong: async () => { setKept('long'); await new Promise((f) => Promise.resolve().then(f)); out.push(getKept()); setKept('end'); },"
        "  throwsAtOnce: async () => { setKept('thrown'); throw new Error('at once'); },"
        "  throwsLater: async () => { await null; throw new Error('later'); },"
        "  nested: async () => { setKept('outer'); await callees.setsAndWaits(); out.push(getKept()); await callees.throwsLater(); },"
        "  plain: () => { setKept('plain'); return 5; },"
        "  promise: () => { setKept('promise'); return Promise.resolve(5); } };"
        "async function direct(f) { setKept('caller'); try { await f(); } catch (e) { out.push(e.stack); } out.push(getKept()); await 0; out.push(getKept()); }"
        "async function apart(f) { setKept('caller'); try { const p = f(); await p; } catch (e) { out.push(e.stack); } out.push(getKept()); await 0; out.push(getKept()); }"
        "var ways = [direct, apart], results = [[], []]; 0", "0");
    RUN("var names = Object.keys(callees); 0", "0");
    /* one after the other, where each may go on at once, and all at the same time */
    for (int turn = 0; turn < 400; turn++) {
        for (int way = 0; way < 2; way++) {
            char text[200];

            if (turn & 1)
                snprintf(text, sizeof(text), "out = results[%d]; for (const name of names) ways[%d](callees[name]); 0", way, way);
            else
                snprintf(text, sizeof(text), "out = results[%d]; ways[%d](callees[names[%d %% names.length]]); 0", way, way, turn / 2);
            RUN(text, "0");
            JS_SetContinuationData(rt, JS_UNDEFINED);
            CHECK(JS_RunJobs(rt, NULL, on_job_error, NULL) >= 0);
            CHECK(JS_IsUndefined(JS_GetContinuationData(rt)));
        }
    }
    RUN("var one = results[0].map((x) => String(x).replaceAll('direct', 'way').replace(/:\\d+:\\d+/g, '')), two = results[1].map((x) => String(x).replaceAll('apart', 'way').replace(/:\\d+:\\d+/g, ''));"
        "var at = one.findIndex((x, i) => x !== two[i]); one.length > 1000 && one.length === two.length && at < 0 ? 'same' : at + ': ' + one[at] + ' / ' + two[at]", "same");
    RUN("one.find((x) => x.includes('later') && x.includes('nested'))", "Error: later\n    at " STACK_VM("Object.throwsLater", "throwsLater") " (<anonymous>)\n    at async nested (<anonymous>)\n    at async Array.way (<anonymous>)");
}

static int names_asked;
static int name_hook(JSContext *c, JSAtom name)
{
    const char *s = JS_AtomToCString(c, name);
    bool late = s && !strcmp(s, "Late");

    names_asked++;
    JS_FreeCString(c, s);
    if (s && !late)
        return 0;
    JSValue global = JS_GetGlobalObject(c);
    int r = s ? JS_DefinePropertyValueStr(c, global, "Late", JS_NewInt32(c, 7), JS_PROP_C_W_E) : -1;
    JS_FreeValue(c, global);
    return r;
}
static void global_names(void)
{
    JS_SetGlobalNameHook(rt, name_hook);
    RUN("var g = globalThis, r = []; for (let i = 0; i < 300; i++) r.push(g.hasOwnProperty('Never')); String(r.includes(true))", "false");
    CHECK(names_asked == 300);
    RUN("({}).hasOwnProperty('Late')", "false");
    CHECK(names_asked == 300);
    RUN("g.hasOwnProperty('Late')", "true");
    RUN("delete g.Late; Object.hasOwn(g, 'Late')", "true");
    RUN("delete g.Late; Object.getOwnPropertyDescriptor(g, 'Late').value", "7");
    RUN("delete g.Late; g.propertyIsEnumerable('Late')", "true");
    RUN("g.Late", "7");
    JS_SetGlobalNameHook(rt, NULL);
    RUN("delete g.Late; g.hasOwnProperty('Late')", "false");
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*run)(void); } parts[] = {
        { "objects", objects }, { "functions", functions }, { "interceptors", interceptors }, { "jobs", jobs }, { "contexts", contexts },
        { "threads", threads }, { "stops", stops }, { "memory", memory }, { "external memory", external_memory }, { "scripts", scripts }, { "modules", modules }, { "errors", errors }, { "values", values }, { "host-data", host_data }, { "awaited", awaited }, { "global names", global_names },
    };
    const char *only = getenv("QJS_EMBED_TEST");
    int i;

    base.chain = base_chain;
    derived.chain = derived_chain;
    other.chain = other_chain;
    hooked.chain = hooked_chain;
    global_t.chain = global_chain;
    plain_t.chain = plain_chain;
    for (i = 0; i < (int)(sizeof(parts) / sizeof(parts[0])); i++) {
        if (only && strcmp(only, parts[i].name))
            continue;
        part = parts[i].name;
        if (argc == 1)
            printf("%s\n", part);
        fflush(stdout);
        rt = JS_NewRuntime();
        hs = (QJSHostState) { .top = slots, .base = slots, .limit = slots + 4096 - 256 };
        JS_SetHostState(rt, &hs);
        JS_SetHostHooks(rt, &host_hooks);
        ctx = JS_NewContext(rt);
        if (argc > 1)
            run_file(argv[1]);
        else
            parts[i].run();
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        if (argc > 1)
            return bad != 0;
    }
    printf(bad ? "%d failed\n" : "all passed\n", bad);
    return bad != 0;
}
