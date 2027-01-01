#ifdef NDEBUG
#undef NDEBUG
#endif
#include <stddef.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#ifndef _WIN32
#include <sys/mman.h>
#endif
#include <string.h>
#if defined(__linux__) || defined(__APPLE__)
#include <errno.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include "quickjs.h"
#include "quickjs-libc.h"
#include "cutils.h"

#ifndef QJS_EMBED
#define QJS_EMBED 0
#endif

static JSRuntime *new_runtime(void)
{
    JSRuntime *rt = JS_NewRuntime();

    if (rt)
        JS_SetDumpFlags(rt, JS_ABORT_ON_LEAKS);
    return rt;
}

static JSValue eval(JSContext *ctx, const char *code)
{
    return JS_Eval(ctx, code, strlen(code), "<input>", JS_EVAL_TYPE_GLOBAL);
}

static JSValue cfunc_callback(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv)
{
    return JS_ThrowTypeError(ctx, "from cfunc");
}

static JSValue cfuncdata_callback(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv,
                                  int magic, JSValueConst *func_data)
{
    return JS_ThrowTypeError(ctx, "from cfuncdata");
}

static JSValue cclosure_callback(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv,
                                 int magic, void *func_data)
{
  return JS_ThrowTypeError(ctx, "from cclosure");
}

static bool closure_finalized = false;

static void cclosure_opaque_finalize(void *opaque)
{
    if ((intptr_t)opaque == 12)
        closure_finalized = true;
}

#if QJS_EMBED // as V8 writes it, with the error in front
#define NATIVE_STACK(name) "TypeError: from " name "\n    at " name " (<anonymous>)\n    at <input>:1:1"
#else
#define NATIVE_STACK(name) "    at " name " (native)\n    at <eval> (<input>:1:1)\n"
#endif

static void cfunctions(void)
{
    uint32_t length;
    const char *s;
    JSValue ret, stack;

    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue cfunc = JS_NewCFunction(ctx, cfunc_callback, "cfunc", 42);
    JSValue cfuncdata =
        JS_NewCFunctionData2(ctx, cfuncdata_callback, "cfuncdata",
                             /*length*/1337, /*magic*/0, /*data_len*/0, NULL);
    JSValue cclosure =
        JS_NewCClosure(ctx, cclosure_callback, "cclosure", cclosure_opaque_finalize,
                       /*length*/0xC0DE, /*magic*/11, /*opaque*/(void*)12);
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "cfunc", cfunc);
    JS_SetPropertyStr(ctx, global, "cfuncdata", cfuncdata);
    JS_SetPropertyStr(ctx, global, "cclosure", cclosure);
    JS_FreeValue(ctx, global);

    ret = eval(ctx, "cfunc.name");
    assert(!JS_IsException(ret));
    assert(JS_IsString(ret));
    s = JS_ToCString(ctx, ret);
    JS_FreeValue(ctx, ret);
    assert(s);
    assert(!strcmp(s, "cfunc"));
    JS_FreeCString(ctx, s);
    ret = eval(ctx, "cfunc.length");
    assert(!JS_IsException(ret));
    assert(JS_IsNumber(ret));
    assert(0 == JS_ToUint32(ctx, &length, ret));
    assert(length == 42);

    ret = eval(ctx, "cfuncdata.name");
    assert(!JS_IsException(ret));
    assert(JS_IsString(ret));
    s = JS_ToCString(ctx, ret);
    JS_FreeValue(ctx, ret);
    assert(s);
    assert(!strcmp(s, "cfuncdata"));
    JS_FreeCString(ctx, s);
    ret = eval(ctx, "cfuncdata.length");
    assert(!JS_IsException(ret));
    assert(JS_IsNumber(ret));
    assert(0 == JS_ToUint32(ctx, &length, ret));
    assert(length == 1337);

    ret = eval(ctx, "cclosure.name");
    assert(!JS_IsException(ret));
    assert(JS_IsString(ret));
    s = JS_ToCString(ctx, ret);
    JS_FreeValue(ctx, ret);
    assert(s);
    assert(!strcmp(s, "cclosure"));
    JS_FreeCString(ctx, s);
    ret = eval(ctx, "cclosure.length");
    assert(!JS_IsException(ret));
    assert(JS_IsNumber(ret));
    assert(0 == JS_ToUint32(ctx, &length, ret));
    assert(length == 0xC0DE);

    ret = eval(ctx, "cfunc()");
    assert(JS_IsException(ret));
    ret = JS_GetException(ctx);
    assert(JS_IsError(ret));
    stack = JS_GetPropertyStr(ctx, ret, "stack");
    assert(JS_IsString(stack));
    s = JS_ToCString(ctx, stack);
    JS_FreeValue(ctx, stack);
    assert(s);
    assert(!strcmp(s, NATIVE_STACK("cfunc")));
    JS_FreeCString(ctx, s);
    s = JS_ToCString(ctx, ret);
    JS_FreeValue(ctx, ret);
    assert(s);
    assert(!strcmp(s, "TypeError: from cfunc"));
    JS_FreeCString(ctx, s);

    ret = eval(ctx, "cfuncdata()");
    assert(JS_IsException(ret));
    ret = JS_GetException(ctx);
    assert(JS_IsError(ret));
    stack = JS_GetPropertyStr(ctx, ret, "stack");
    assert(JS_IsString(stack));
    s = JS_ToCString(ctx, stack);
    JS_FreeValue(ctx, stack);
    assert(s);
    assert(!strcmp(s, NATIVE_STACK("cfuncdata")));
    JS_FreeCString(ctx, s);
    s = JS_ToCString(ctx, ret);
    JS_FreeValue(ctx, ret);
    assert(s);
    assert(!strcmp(s, "TypeError: from cfuncdata"));
    JS_FreeCString(ctx, s);

    ret = eval(ctx, "cclosure()");
    assert(JS_IsException(ret));
    ret = JS_GetException(ctx);
    assert(JS_IsError(ret));
    stack = JS_GetPropertyStr(ctx, ret, "stack");
    assert(JS_IsString(stack));
    s = JS_ToCString(ctx, stack);
    JS_FreeValue(ctx, stack);
    assert(s);
    assert(!strcmp(s, NATIVE_STACK("cclosure")));
    JS_FreeCString(ctx, s);
    s = JS_ToCString(ctx, ret);
    JS_FreeValue(ctx, ret);
    assert(s);
    assert(!strcmp(s, "TypeError: from cclosure"));
    JS_FreeCString(ctx, s);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);

    assert(closure_finalized);
}

#define MAX_TIME 10

static int timeout_interrupt_handler(JSContext *ctx, void *opaque)
{
    int *time = (int *)opaque;
    return (*time)++ > MAX_TIME;
}

static void sync_call(void)
{
    static const char code[] =
"(function() { \
    try { \
        while (true) {} \
    } catch (e) {} \
})();";

    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    int time = 0;
    JS_SetInterruptHandler(rt, timeout_interrupt_handler, &time);
    JSValue ret = eval(ctx, code);
    assert(time > MAX_TIME);
    assert(JS_IsException(ret));
    JS_FreeValue(ctx, ret);
    assert(JS_HasException(ctx));
    JSValue e = JS_GetException(ctx);
    assert(JS_IsUncatchableError(e));
    JS_FreeValue(ctx, e);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void async_call(void)
{
    static const char code[] =
"(async function() { \
    const loop = async () => { \
        await Promise.resolve(); \
        while (true) {} \
    }; \
    await loop().catch(() => {}); \
})();";

    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    int time = 0;
    JS_SetInterruptHandler(rt, timeout_interrupt_handler, &time);
    JSValue ret = eval(ctx, code);
    assert(!JS_IsException(ret));
    JS_FreeValue(ctx, ret);
    assert(JS_IsJobPending(rt));
    int r = 0;
    while (JS_IsJobPending(rt)) {
        r = JS_ExecutePendingJob(rt, &ctx);
    }
    assert(time > MAX_TIME);
    assert(r == -1);
    assert(JS_HasException(ctx));
    JSValue e = JS_GetException(ctx);
    assert(JS_IsUncatchableError(e));
    JS_FreeValue(ctx, e);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void std_eval_interrupt_handler(void)
{
    static const char code[] =
        "import * as std from 'std'; std.evalScript('for(;;){}')";
    JSRuntime *rt = new_runtime();
    js_std_init_handlers(rt);
    JSContext *ctx = JS_NewContext(rt);
    js_init_module_std(ctx, "std");
    int time = 0;
    JS_SetInterruptHandler(rt, timeout_interrupt_handler, &time);
    JSValue ret =
        JS_Eval(ctx, code, strlen(code), "<input>", JS_EVAL_TYPE_MODULE);
    ret = js_std_await(ctx, ret);
    assert(time > MAX_TIME);
    assert(JS_IsException(ret));
    ret = JS_GetException(ctx);
    assert(JS_IsError(ret));
    // uncatchable "interrupted" exception is turned into a regular exception
    assert(!JS_IsUncatchableError(ret));
    const char *str = JS_ToCString(ctx, ret);
    assert(str != NULL);
    assert(strstr(str, "InternalError: interrupted"));
    JS_FreeCString(ctx, str);
    JS_FreeValue(ctx, ret);
    uintptr_t interrupt_handler = js_std_cmd(/*GetInterruptHandler*/5, rt);
    uintptr_t interrupt_opaque = js_std_cmd(/*GetInterruptOpaque*/6, rt);
    assert(interrupt_handler == (uintptr_t)timeout_interrupt_handler);
    assert(interrupt_opaque == (uintptr_t)&time);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static JSValue save_value(JSContext *ctx, JSValueConst this_val,
                          int argc, JSValueConst *argv)
{
    assert(argc == 1);
    JSValue *p = (JSValue *)JS_GetContextOpaque(ctx);
    *p = JS_DupValue(ctx, argv[0]);
    return JS_UNDEFINED;
}

static void async_call_stack_overflow(void)
{
    static const char code[] =
"(async function() { \
    const f = () => f(); \
    try { \
        await Promise.resolve(); \
        f(); \
    } catch (e) { \
        save_value(e); \
    } \
})();";

    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue value = JS_UNDEFINED;
    JS_SetContextOpaque(ctx, &value);
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "save_value", JS_NewCFunction(ctx, save_value, "save_value", 1));
    JS_FreeValue(ctx, global);
    JSValue ret = eval(ctx, code);
    assert(!JS_IsException(ret));
    JS_FreeValue(ctx, ret);
    assert(JS_IsJobPending(rt));
    int r = 0;
    while (JS_IsJobPending(rt)) {
        r = JS_ExecutePendingJob(rt, &ctx);
    }
    assert(r == 1);
    assert(!JS_HasException(ctx));
    assert(JS_IsError(value)); // stack overflow should be caught
    JS_FreeValue(ctx, value);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

// https://github.com/quickjs-ng/quickjs/issues/914
static void raw_context_global_var(void)
{
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContextRaw(rt);
    JS_AddIntrinsicEval(ctx);
    {
        JSValue ret = eval(ctx, "globalThis");
        assert(JS_IsException(ret));
        JS_FreeValue(ctx, ret);
    }
    {
        JSValue ret = eval(ctx, "var x = 42");
        assert(JS_IsUndefined(ret));
        JS_FreeValue(ctx, ret);
    }
    {
        JSValue ret = eval(ctx, "function f() {}");
        assert(JS_IsUndefined(ret));
        JS_FreeValue(ctx, ret);
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void is_array(void)
{
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    {
        JSValue ret = eval(ctx, "[]");
        assert(!JS_IsException(ret));
        assert(JS_IsArray(ret));
        JS_FreeValue(ctx, ret);
    }
    {
        JSValue ret = eval(ctx, "new Proxy([], {})");
        assert(!JS_IsException(ret));
        assert(!JS_IsArray(ret));
        assert(JS_IsProxy(ret));
        JSValue handler = JS_GetProxyHandler(ctx, ret);
        JSValue target = JS_GetProxyTarget(ctx, ret);
        assert(!JS_IsException(handler));
        assert(!JS_IsException(target));
        assert(!JS_IsProxy(handler));
        assert(!JS_IsProxy(target));
        assert(JS_IsObject(handler));
        assert(JS_IsArray(target));
        JS_FreeValue(ctx, handler);
        JS_FreeValue(ctx, target);
        JS_FreeValue(ctx, ret);
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static int loader_calls;

static JSModuleDef *loader(JSContext *ctx, const char *name, void *opaque)
{
    loader_calls++;
    assert(!strcmp(name, "b"));
    static const char code[] = "export function f(x){}";
    JSValue ret = JS_Eval(ctx, code, strlen(code), "b",
                          JS_EVAL_TYPE_MODULE|JS_EVAL_FLAG_COMPILE_ONLY);
    assert(!JS_IsException(ret));
    JSModuleDef *m = JS_VALUE_GET_PTR(ret);
    assert(m);
    JS_FreeValue(ctx, ret);
    return m;
}

static void module_serde(void)
{
    JSRuntime *rt = new_runtime();
    //JS_SetDumpFlags(rt, JS_DUMP_MODULE_RESOLVE);
    JS_SetModuleLoaderFunc(rt, NULL, loader, NULL);
    JSContext *ctx = JS_NewContext(rt);
    static const char code[] = "import {f} from 'b'; f()";
    assert(loader_calls == 0);
    JSValue mod = JS_Eval(ctx, code, strlen(code), "a",
                          JS_EVAL_TYPE_MODULE|JS_EVAL_FLAG_COMPILE_ONLY);
    assert(loader_calls == 1);
    assert(!JS_IsException(mod));
    assert(JS_IsModule(mod));
    size_t len = 0;
    uint8_t *buf = JS_WriteObject(ctx, &len, mod,
                                  JS_WRITE_OBJ_BYTECODE|JS_WRITE_OBJ_REFERENCE);
    assert(buf);
    assert(len > 0);
    JS_FreeValue(ctx, mod);
    assert(loader_calls == 1);
    mod = JS_ReadObject(ctx, buf, len, JS_READ_OBJ_BYTECODE);
    js_free(ctx, buf);
    assert(loader_calls == 1); // 'b' is returned from cache
    assert(!JS_IsException(mod));
    JSValue ret = JS_EvalFunction(ctx, mod);
    assert(!JS_IsException(ret));
    assert(JS_IsPromise(ret));
    JSValue result = JS_PromiseResult(ctx, ret);
    assert(!JS_IsException(result));
    assert(JS_IsUndefined(result));
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, ret);
    JS_FreeValue(ctx, mod);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

struct rejection_counts {
    int reject_count;
    int handle_count;
};

static void rejection_counter(JSContext *ctx, JSValueConst promise,
                              JSValueConst reason, bool is_handled, void *opaque)
{
    struct rejection_counts *c = opaque;
    if (is_handled)
        c->handle_count++;
    else
        c->reject_count++;
}

// A synchronous module that throws at top level must surface exactly one unhandled rejection
static void module_unhandled_rejection(void)
{
    struct rejection_counts c = {0, 0};
    JSRuntime *rt = new_runtime();
    JS_SetHostPromiseRejectionTracker(rt, rejection_counter, &c);
    JSContext *ctx = JS_NewContext(rt);

    static const char code[] = "throw new Error('Nuke the entire site from orbit. It\\'s the only way to be sure.')";
    JSValue v = JS_Eval(ctx, code, strlen(code), "<m>", JS_EVAL_TYPE_MODULE);
    JS_FreeValue(ctx, v);

    JSContext *c1;
    while (JS_ExecutePendingJob(rt, &c1) > 0)
        ;

    // net unhandled rejections == (2 rejects - 1 handled)
    assert(c.reject_count == 2);
    assert(c.handle_count == 1);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void promise_mark_as_handled(void)
{
    struct rejection_counts c = {0, 0};
    JSRuntime *rt = new_runtime();
    JS_SetHostPromiseRejectionTracker(rt, rejection_counter, &c);
    JSContext *ctx = JS_NewContext(rt);
    JSContext *c1;

    // marking an already-rejected promise notifies the tracker exactly once
    static const char code[] = "Promise.reject('kaboom')";
    JSValue promise = JS_Eval(ctx, code, strlen(code), "<t>", JS_EVAL_TYPE_GLOBAL);
    assert(JS_IsPromise(promise));
    while (JS_ExecutePendingJob(rt, &c1) > 0)
        ;
    assert(c.reject_count == 1);
    assert(c.handle_count == 0);
    JS_PromiseMarkAsHandled(ctx, promise);
    assert(c.handle_count == 1);
    JS_PromiseMarkAsHandled(ctx, promise);
    assert(c.handle_count == 1);
    JS_FreeValue(ctx, promise);

    // marking a pending promise suppresses the report when it later rejects
    JSValue resolving_funcs[2];
    JSValue promise2 = JS_NewPromiseCapability(ctx, resolving_funcs);
    JS_PromiseMarkAsHandled(ctx, promise2);
    JSValue reason = JS_NewString(ctx, "unseen");
    JSValue ret = JS_Call(ctx, resolving_funcs[1], JS_UNDEFINED, 1,
                          (JSValueConst *)&reason);
    while (JS_ExecutePendingJob(rt, &c1) > 0)
        ;
    assert(c.reject_count == 1);
    assert(c.handle_count == 1);
    JS_FreeValue(ctx, ret);
    JS_FreeValue(ctx, reason);
    JS_FreeValue(ctx, resolving_funcs[0]);
    JS_FreeValue(ctx, resolving_funcs[1]);
    JS_FreeValue(ctx, promise2);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void promise_then(void)
{
    const char *s;
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    JSContext *c1;
    JSValue got = JS_UNDEFINED;
    JS_SetContextOpaque(ctx, &got);

    // the result promise is intrinsic: neither an overridden then() nor
    // Symbol.species is consulted
    static const char code[] =
        "class P extends Promise {"
        "  static get [Symbol.species]() { throw new Error('species'); }"
        "  then() { throw new Error('then'); }"
        "}"
        "P.resolve('ok')";
    JSValue promise = eval(ctx, code);
    assert(JS_IsPromise(promise));
    JSValue on_fulfilled = JS_NewCFunction(ctx, save_value, "onFulfilled", 1);
    JSValue result = JS_PromiseThen(ctx, promise, on_fulfilled, JS_UNDEFINED);
    assert(JS_IsPromise(result));
    while (JS_ExecutePendingJob(rt, &c1) > 0)
        ;
    s = JS_ToCString(ctx, got);
    assert(s);
    assert(!strcmp(s, "ok"));
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, got);
    assert(JS_PromiseState(ctx, result) == JS_PROMISE_FULFILLED);
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, on_fulfilled);
    JS_FreeValue(ctx, promise);

    // rejection handler receives the reason when the promise rejects later
    JSValue resolving_funcs[2];
    JSValue promise2 = JS_NewPromiseCapability(ctx, resolving_funcs);
    JSValue on_rejected = JS_NewCFunction(ctx, save_value, "onRejected", 1);
    JSValue result2 = JS_PromiseThen(ctx, promise2, JS_UNDEFINED, on_rejected);
    assert(JS_IsPromise(result2));
    got = JS_UNDEFINED;
    JSValue reason = JS_NewString(ctx, "boom");
    JSValue ret = JS_Call(ctx, resolving_funcs[1], JS_UNDEFINED, 1,
                          (JSValueConst *)&reason);
    while (JS_ExecutePendingJob(rt, &c1) > 0)
        ;
    s = JS_ToCString(ctx, got);
    assert(s);
    assert(!strcmp(s, "boom"));
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, got);
    assert(JS_PromiseState(ctx, result2) == JS_PROMISE_FULFILLED);
    JS_FreeValue(ctx, ret);
    JS_FreeValue(ctx, reason);
    JS_FreeValue(ctx, result2);
    JS_FreeValue(ctx, on_rejected);
    JS_FreeValue(ctx, resolving_funcs[0]);
    JS_FreeValue(ctx, resolving_funcs[1]);
    JS_FreeValue(ctx, promise2);

    // a non-promise argument is a TypeError
    JSValue bad = JS_PromiseThen(ctx, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED);
    assert(JS_IsException(bad));
    JSValue exc = JS_GetException(ctx);
    JS_FreeValue(ctx, exc);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void runtime_cstring_free(void)
{
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    // string -> cstring + JS_FreeCStringRT
    {
        JSValue ret = eval(ctx, "\"testStringPleaseIgnore\"");
        assert(JS_IsString(ret));
        const char *s = JS_ToCString(ctx, ret);
        assert(s);
        assert(strcmp(s, "testStringPleaseIgnore") == 0);
        JS_FreeCStringRT(rt, s);
        JS_FreeValue(ctx, ret);
    }
    // string -> cstring + JS_FreeCStringRT, destroying the source value first
    {
        JSValue ret = eval(ctx, "\"testStringPleaseIgnore\"");
        assert(JS_IsString(ret));
        const char *s = JS_ToCString(ctx, ret);
        assert(s);
        JS_FreeValue(ctx, ret);
        assert(strcmp(s, "testStringPleaseIgnore") == 0);
        JS_FreeCStringRT(rt, s);
    }
    // number -> cstring + JS_FreeCStringRT
    {
        JSValue ret = eval(ctx, "123987");
        assert(JS_IsNumber(ret));
        const char *s = JS_ToCString(ctx, ret);
        assert(s);
        assert(strcmp(s, "123987") == 0);
        JS_FreeCStringRT(rt, s);
        JS_FreeValue(ctx, ret);
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

/* The engine built with QJS_EMBED has the texts of V8 (`v8`). */
static bool says(const char *text, const char *ours, const char *v8)
{
    return strstr(text, ours) != NULL || strstr(text, v8) != NULL;
}

static void utf16_string(void)
{
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    {
        JSValue v = JS_NewStringUTF16(ctx, NULL, 0);
        assert(!JS_IsException(v));
        const char *s = JS_ToCString(ctx, v);
        assert(s);
        assert(!strcmp(s, ""));
        JS_FreeCString(ctx, s);
        JS_FreeValue(ctx, v);
    }
    {
        JSValue v = JS_NewStringUTF16(ctx, (uint16_t[]){'o','k'}, 2);
        assert(!JS_IsException(v));
        const char *s = JS_ToCString(ctx, v);
        assert(s);
        assert(!strcmp(s, "ok"));
        JS_FreeCString(ctx, s);
        size_t n;
        const uint16_t *u = JS_ToCStringLenUTF16(ctx, &n, v);
        assert(u);
        assert(n == 2);
        assert(u[0] == 'o');
        assert(u[1] == 'k');
        JS_FreeCStringUTF16(ctx, u);
        JS_FreeValue(ctx, v);
    }
    {
        JSValue v = JS_NewStringUTF16(ctx, (uint16_t[]){0xD800}, 1);
        assert(!JS_IsException(v));
        const char *s = JS_ToCString(ctx, v);
        assert(s);
        // questionable but surrogates don't map to UTF-8 without WTF-8
        assert(!strcmp(s, "\xED\xA0\x80"));
        JS_FreeCString(ctx, s);
        size_t n;
        const uint16_t *u = JS_ToCStringLenUTF16(ctx, &n, v);
        assert(u);
        assert(n == 1);
        assert(u[0] == 0xD800);
        JS_FreeCStringUTF16(ctx, u);
        JS_FreeValue(ctx, v);
    }
    {
        JSValue v = JS_NewStringLen(ctx, "ok", 2); // ascii -> ucs
        assert(!JS_IsException(v));
        size_t n;
        const uint16_t *u = JS_ToCStringLenUTF16(ctx, &n, v);
        assert(u);
        assert(n == 2);
        assert(u[0] == 'o');
        assert(u[1] == 'k');
        JS_FreeCStringUTF16(ctx, u);
        JS_FreeValue(ctx, v);
    }
    {
        JSValue v = JS_NewStringUTF16(ctx, NULL, (size_t)INT_MAX + 1);
        assert(JS_IsException(v));
        JSValue e = JS_GetException(ctx);
        assert(JS_IsError(e));
        const char *s = JS_ToCString(ctx, e);
        assert(s);
        assert(says(s, "invalid string length", "Invalid string length"));
        JS_FreeCString(ctx, s);
        JS_FreeValue(ctx, e);
    }
    {
        // create wide char slice string, see JS_STRING_SLICE_LEN_MAX
        JSValue v = eval(ctx, "`\\uD800\\uDC00`.repeat(8192).slice(0, -1)");
        assert(!JS_IsException(v));
        size_t n;
        const uint16_t *u = JS_ToCStringLenUTF16(ctx, &n, v);
        assert(u);
        assert(n == 2*8192-1);
        assert(u[0] == 0xD800);
        assert(u[1] == 0xDC00);
        JS_FreeCStringUTF16(ctx, u);
        JS_FreeValue(ctx, v);
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void weak_map_gc_check(void)
{
    static const char init_code[] =
"const map = new WeakMap(); \
function addItem() { \
    const k = { \
        text: 'a', \
    }; \
    map.set(k, {k}); \
}";
    static const char test_code[] = "addItem()";

    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);

    JSValue ret = eval(ctx, init_code);
    assert(!JS_IsException(ret));

    /* The first read of map.set creates the method, the second enters it in the
       inline cache of addItem, which is allocated then. From then on a call
       leaves nothing behind. */
    JSValue ret_test = eval(ctx, test_code);
    assert(!JS_IsException(ret_test));
    JS_FreeValue(ctx, ret_test);
    ret_test = eval(ctx, test_code);
    assert(!JS_IsException(ret_test));
    /* in a build for hosts, what the last call left can wait for a second collection */
    /* twice: what the last call left can wait for the second collection */
    JS_RunGC(rt);
    JS_RunGC(rt);
    if (QJS_EMBED)
        JS_RunGC(rt);
    JSMemoryUsage memory_usage;
    JS_ComputeMemoryUsage(rt, &memory_usage);

    for (int i = 0; i < 3; i++) {
        JSValue ret_test2 = eval(ctx, test_code);
        assert(!JS_IsException(ret_test2));
        JS_RunGC(rt);
        if (QJS_EMBED)
            JS_RunGC(rt);
        JS_RunGC(rt);
        JSMemoryUsage memory_usage2;
        JS_ComputeMemoryUsage(rt, &memory_usage2);

        assert(memory_usage.memory_used_count == memory_usage2.memory_used_count);
        assert(memory_usage.memory_used_size == memory_usage2.memory_used_size);
        JS_FreeValue(ctx, ret_test2);
    }

    JS_FreeValue(ctx, ret);
    JS_FreeValue(ctx, ret_test);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

struct {
    int hook_type_call_count[4];
} promise_hook_state;

static void promise_hook_cb(JSContext *ctx, JSPromiseHookType type,
                            JSValueConst promise, JSValueConst parent_promise,
                            void *opaque)
{
    assert(type == JS_PROMISE_HOOK_INIT ||
           type == JS_PROMISE_HOOK_BEFORE ||
           type == JS_PROMISE_HOOK_AFTER ||
           type == JS_PROMISE_HOOK_RESOLVE);
    promise_hook_state.hook_type_call_count[type]++;
    assert(opaque == (void *)&promise_hook_state);
    if (!JS_IsUndefined(parent_promise)) {
        JSValue global_object = JS_GetGlobalObject(ctx);
        JS_SetPropertyStr(ctx, global_object, "actual",
                          JS_DupValue(ctx, parent_promise));
        JS_FreeValue(ctx, global_object);
    }
}

static void promise_hook(void)
{
    int *cc = promise_hook_state.hook_type_call_count;
    JSContext *unused;
    JSRuntime *rt = new_runtime();
    //JS_SetDumpFlags(rt, JS_DUMP_PROMISE);
    JS_SetPromiseHook(rt, promise_hook_cb, &promise_hook_state);
    JSContext *ctx = JS_NewContext(rt);
    JSValue global_object = JS_GetGlobalObject(ctx);
    {
        // empty module; creates an outer and inner module promise;
        // JS_Eval returns the outer promise
        JSValue ret = JS_Eval(ctx, "", 0, "<input>", JS_EVAL_TYPE_MODULE);
        assert(!JS_IsException(ret));
        assert(JS_IsPromise(ret));
        assert(JS_PROMISE_FULFILLED == JS_PromiseState(ctx, ret));
        JS_FreeValue(ctx, ret);
        assert(2 == cc[JS_PROMISE_HOOK_INIT]);
        assert(0 == cc[JS_PROMISE_HOOK_BEFORE]);
        assert(0 == cc[JS_PROMISE_HOOK_AFTER]);
        assert(2 == cc[JS_PROMISE_HOOK_RESOLVE]);
        assert(!JS_IsJobPending(rt));
    }
    memset(&promise_hook_state, 0, sizeof(promise_hook_state));
    {
        // module with unresolved promise; the outer and inner module promises
        // are resolved but not the user's promise
        static const char code[] = "new Promise(() => {})";
        JSValue ret = JS_Eval(ctx, code, strlen(code), "<input>", JS_EVAL_TYPE_MODULE);
        assert(!JS_IsException(ret));
        assert(JS_IsPromise(ret));
        assert(JS_PROMISE_FULFILLED == JS_PromiseState(ctx, ret)); // outer module promise
        JS_FreeValue(ctx, ret);
        assert(3 == cc[JS_PROMISE_HOOK_INIT]);
        assert(0 == cc[JS_PROMISE_HOOK_BEFORE]);
        assert(0 == cc[JS_PROMISE_HOOK_AFTER]);
        assert(2 == cc[JS_PROMISE_HOOK_RESOLVE]); // outer and inner module promise
        assert(!JS_IsJobPending(rt));
    }
    memset(&promise_hook_state, 0, sizeof(promise_hook_state));
    {
        // module with resolved promise
        static const char code[] = "new Promise((resolve,reject) => resolve())";
        JSValue ret = JS_Eval(ctx, code, strlen(code), "<input>", JS_EVAL_TYPE_MODULE);
        assert(!JS_IsException(ret));
        assert(JS_IsPromise(ret));
        assert(JS_PROMISE_FULFILLED == JS_PromiseState(ctx, ret)); // outer module promise
        JS_FreeValue(ctx, ret);
        assert(3 == cc[JS_PROMISE_HOOK_INIT]);
        assert(0 == cc[JS_PROMISE_HOOK_BEFORE]);
        assert(0 == cc[JS_PROMISE_HOOK_AFTER]);
        assert(3 == cc[JS_PROMISE_HOOK_RESOLVE]);
        assert(!JS_IsJobPending(rt));
    }
    memset(&promise_hook_state, 0, sizeof(promise_hook_state));
    {
        // module with rejected promise
        static const char code[] = "new Promise((resolve,reject) => reject())";
        JSValue ret = JS_Eval(ctx, code, strlen(code), "<input>", JS_EVAL_TYPE_MODULE);
        assert(!JS_IsException(ret));
        assert(JS_IsPromise(ret));
        assert(JS_PROMISE_FULFILLED == JS_PromiseState(ctx, ret)); // outer module promise
        JS_FreeValue(ctx, ret);
        assert(3 == cc[JS_PROMISE_HOOK_INIT]);
        assert(0 == cc[JS_PROMISE_HOOK_BEFORE]);
        assert(0 == cc[JS_PROMISE_HOOK_AFTER]);
        assert(2 == cc[JS_PROMISE_HOOK_RESOLVE]);
        assert(!JS_IsJobPending(rt));
    }
    memset(&promise_hook_state, 0, sizeof(promise_hook_state));
    {
        // module with promise chain
        static const char code[] =
            "globalThis.count = 0;"
            "globalThis.actual = undefined;" // set by promise_hook_cb
            "globalThis.expected = new Promise(resolve => resolve());"
            "expected.then(_ => count++)";
        JSValue ret = JS_Eval(ctx, code, strlen(code), "<input>", JS_EVAL_TYPE_MODULE);
        assert(!JS_IsException(ret));
        assert(JS_IsPromise(ret));
        assert(JS_PROMISE_FULFILLED == JS_PromiseState(ctx, ret)); // outer module promise
        JS_FreeValue(ctx, ret);
        assert(4 == cc[JS_PROMISE_HOOK_INIT]);
        assert(0 == cc[JS_PROMISE_HOOK_BEFORE]);
        assert(0 == cc[JS_PROMISE_HOOK_AFTER]);
        assert(3 == cc[JS_PROMISE_HOOK_RESOLVE]);
        JSValue v = JS_GetPropertyStr(ctx, global_object, "count");
        assert(!JS_IsException(v));
        int32_t count;
        assert(0 == JS_ToInt32(ctx, &count, v));
        assert(0 == count);
        JS_FreeValue(ctx, v);
        assert(JS_IsJobPending(rt));
        assert(1 == JS_ExecutePendingJob(rt, &unused));
        assert(!JS_HasException(ctx));
        assert(4 == cc[JS_PROMISE_HOOK_INIT]);
        assert(0 == cc[JS_PROMISE_HOOK_BEFORE]);
        assert(0 == cc[JS_PROMISE_HOOK_AFTER]);
        assert(4 == cc[JS_PROMISE_HOOK_RESOLVE]);
        assert(!JS_IsJobPending(rt));
        v = JS_GetPropertyStr(ctx, global_object, "count");
        assert(!JS_IsException(v));
        assert(0 == JS_ToInt32(ctx, &count, v));
        assert(1 == count);
        JS_FreeValue(ctx, v);
        JSValue actual = JS_GetPropertyStr(ctx, global_object, "actual");
        JSValue expected = JS_GetPropertyStr(ctx, global_object, "expected");
        assert(!JS_IsException(actual));
        assert(!JS_IsException(expected));
        assert(JS_IsSameValue(ctx, actual, expected));
        JS_FreeValue(ctx, actual);
        JS_FreeValue(ctx, expected);
    }
    memset(&promise_hook_state, 0, sizeof(promise_hook_state));
    {
        // module with thenable; fires before and after hooks
        static const char code[] =
            "new Promise(resolve => resolve({then(resolve){ resolve() }}))";
        JSValue ret = JS_Eval(ctx, code, strlen(code), "<input>", JS_EVAL_TYPE_MODULE);
        assert(!JS_IsException(ret));
        assert(JS_IsPromise(ret));
        assert(JS_PROMISE_FULFILLED == JS_PromiseState(ctx, ret)); // outer module promise
        JS_FreeValue(ctx, ret);
        assert(3 == cc[JS_PROMISE_HOOK_INIT]);
        assert(0 == cc[JS_PROMISE_HOOK_BEFORE]);
        assert(0 == cc[JS_PROMISE_HOOK_AFTER]);
        assert(2 == cc[JS_PROMISE_HOOK_RESOLVE]);
        assert(JS_IsJobPending(rt));
        assert(1 == JS_ExecutePendingJob(rt, &unused));
        assert(!JS_HasException(ctx));
        assert(3 == cc[JS_PROMISE_HOOK_INIT]);
        assert(1 == cc[JS_PROMISE_HOOK_BEFORE]);
        assert(1 == cc[JS_PROMISE_HOOK_AFTER]);
        assert(3 == cc[JS_PROMISE_HOOK_RESOLVE]);
        assert(!JS_IsJobPending(rt));
    }
    JS_FreeValue(ctx, global_object);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void dump_memory_usage(void)
{
    JSMemoryUsage stats;

    JSRuntime *rt = NULL;
    JSContext *ctx = NULL;

    rt = new_runtime();
    ctx = JS_NewContext(rt);

    //JS_SetDumpFlags(rt, JS_DUMP_PROMISE);

    static const char code[] =
    "globalThis.count = 0;"
    "globalThis.actual = undefined;" // set by promise_hook_cb
    "globalThis.expected = new Promise(resolve => resolve());"
    "expected.then(_ => count++)";

    JSValue evalVal = JS_Eval(ctx, code, strlen(code), "<input>", 0);
    JS_FreeValue(ctx, evalVal);

    FILE *temp = tmpfile();
    assert(temp != NULL);
    JS_ComputeMemoryUsage(rt, &stats);
    JS_DumpMemoryUsage(temp, &stats, rt);
    // JS_DumpMemoryUsage(stdout, &stats, rt);
    fclose(temp);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void new_errors(void)
{
    typedef struct {
        const char name[16];
        JSValue (*func)(JSContext *, const char *, ...);
    } Entry;
    static const Entry entries[] = {
        {"Error",           JS_NewPlainError},
        {"InternalError",   JS_NewInternalError},
        {"RangeError",      JS_NewRangeError},
        {"ReferenceError",  JS_NewReferenceError},
        {"SyntaxError",     JS_NewSyntaxError},
        {"TypeError",       JS_NewTypeError},
    };
    const Entry *e;

    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    for (e = entries; e < endof(entries); e++) {
        JSValue obj = (*e->func)(ctx, "the %s", "needle");
        assert(!JS_IsException(obj));
        assert(JS_IsObject(obj));
        assert(JS_IsError(obj));
        const char *haystack = JS_ToCString(ctx, obj);
        char needle[256];
        snprintf(needle, sizeof(needle), "%s: the needle", e->name);
        assert(strstr(haystack, needle));
        JS_FreeCString(ctx, haystack);
        JSValue stack = JS_GetPropertyStr(ctx, obj, "stack");
        assert(!JS_IsException(stack));
        assert(JS_IsString(stack));
        JS_FreeValue(ctx, stack);
        JS_FreeValue(ctx, obj);
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

// JS_NewContext() already installs DOMException by way of
// JS_AddIntrinsicAToB(), so a host that also calls JS_AddIntrinsicDOMException()
// explicitly installs it twice. The second install must release the prototype
// the first one left in ctx->class_proto[] instead of overwriting the slot;
// new_runtime() aborts at JS_FreeRuntime() if it does not.
static void dom_exception_added_twice(void)
{
    JSValue ret;
    const char *s;
    int i;

    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);

#if QJS_EMBED
    assert(JS_AddIntrinsicAToB(ctx) == 0); // left to the host
#endif
    // the implicit install left a working DOMException behind
    ret = eval(ctx, "DOMException.prototype === "
                    "Object.getPrototypeOf(new DOMException)");
    assert(JS_ToBool(ctx, ret) == true);
    JS_FreeValue(ctx, ret);

    // installing it again, repeatedly, must not leak the previous prototype
    for (i = 0; i < 3; i++)
        assert(JS_AddIntrinsicDOMException(ctx) == 0);

    // and the class prototype still matches the global constructor, i.e. the
    // slot tracks the newest install rather than a freed or stale object
    ret = eval(ctx, "DOMException.prototype === "
                    "Object.getPrototypeOf(new DOMException)");
    assert(JS_ToBool(ctx, ret) == true);
    JS_FreeValue(ctx, ret);

    ret = eval(ctx, "new DOMException('m', 'InvalidCharacterError').name");
    assert(!JS_IsException(ret));
    s = JS_ToCString(ctx, ret);
    assert(s);
    assert(!strcmp(s, "InvalidCharacterError"));
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, ret);

    // the internally thrown DOMExceptions pick up the current prototype too
    ret = eval(ctx, "try { atob('a') } catch (e) { "
                    "  e instanceof DOMException && e.name } ");
    assert(!JS_IsException(ret));
    s = JS_ToCString(ctx, ret);
    assert(s);
    assert(!strcmp(s, "InvalidCharacterError"));
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, ret);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void backtrace_oom_callsite_array(void)
{
    static const char setup_code[] =
        "Error.prepareStackTrace = (e, frames) => frames;\n"
        "globalThis.f = () => new Error();\n";
    JSValue global_object, func, ret;
    JSMemoryUsage stats;
    uint32_t headroom;
    JSRuntime *rt;
    JSContext *ctx;

    rt = new_runtime();
    ctx = JS_NewContext(rt);
    global_object = JS_GetGlobalObject(ctx);

    ret = eval(ctx, setup_code);
    assert(!JS_IsException(ret));
    JS_FreeValue(ctx, ret);

    func = JS_GetPropertyStr(ctx, global_object, "f");
    assert(JS_IsFunction(ctx, func));

    for (headroom = 0; headroom < 2048; headroom++) {
        JS_ComputeMemoryUsage(rt, &stats);
        JS_SetMemoryLimit(rt, (size_t)stats.malloc_size + headroom);
        ret = JS_Call(ctx, func, JS_UNDEFINED, 0, NULL);
        JS_SetMemoryLimit(rt, 0);
        JS_FreeValue(ctx, ret);
        JS_FreeValue(ctx, JS_GetException(ctx));
    }

    JS_FreeValue(ctx, func);
    JS_FreeValue(ctx, global_object);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void large_allocation_accounting(void)
{
    static const size_t block_size = 1024 * 1024;
    JSMemoryUsage before, after;
    JSValue ret, exception;
    JSRuntime *rt;
    JSContext *ctx;
    const char *str;

    rt = new_runtime();
    ctx = JS_NewContext(rt);

    JS_ComputeMemoryUsage(rt, &before);
    ret = eval(ctx, "globalThis.a = new Uint8Array(1024 * 1024)");
    assert(!JS_IsException(ret));
    JS_FreeValue(ctx, ret);
    JS_ComputeMemoryUsage(rt, &after);
    assert(after.malloc_size - before.malloc_size >= (int64_t)block_size);

    JS_ComputeMemoryUsage(rt, &before);
    JS_SetMemoryLimit(rt, (size_t)before.malloc_size + 4 * block_size + block_size / 2);
    // only the memory of a buffer is missing: the program can catch that and goes on
    ret = eval(ctx, "globalThis.a = [];\n"
                    "globalThis.missing = 0;\n"
                    "for (let i = 0; i < 64; i++) {\n"
                    "    try {\n"
                    "        a.push(new Uint8Array(1024 * 1024));\n"
                    "    } catch (e) {\n"
                    "        if (!(e instanceof RangeError)) throw e;\n"
                    "        missing++;\n"
                    "    }\n"
                    "}\n"
                    "a.length > 0 && a.length < 8 && a.length + missing === 64");
    assert(!JS_IsException(ret));
    assert(JS_IsBool(ret) && JS_VALUE_GET_BOOL(ret));
    JS_ComputeMemoryUsage(rt, &after);
    assert(after.malloc_size - before.malloc_size < (int64_t)(8 * block_size));

    // nor is one long string the end of it
    ret = eval(ctx, "try { 'x'.repeat(16 * 1024 * 1024); false } catch (e) { e instanceof RangeError && e.message === 'out of memory' }");
    assert(JS_IsBool(ret) && JS_VALUE_GET_BOOL(ret));

    // where nothing is left it is not a program's to catch
    ret = eval(ctx, "try { for (;;) a.push({ a: [1] }) } catch (e) { throw 'unexpected exception' }");
    assert(JS_IsException(ret));
    JS_SetMemoryLimit(rt, 0);
    exception = JS_GetException(ctx);
    assert(JS_IsError(exception));
    str = JS_ToCString(ctx, exception);
    assert(str);
    assert(!strcmp(str, "InternalError: out of memory"));
    JS_FreeCString(ctx, str);
    JS_FreeValue(ctx, exception);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void backtrace_oom_current_exception(void)
{
    static const char setup_code[] =
        "globalThis.f = function() { missing; };\n"
        "Object.defineProperty(f, 'name', { value: 'x'.repeat(2 * 1024 * 1024) });";
    JSMemoryUsage stats;
    JSValue ret, exception;
    JSRuntime *rt;
    JSContext *ctx;

    rt = new_runtime();
    ctx = JS_NewContext(rt);

    ret = eval(ctx, setup_code);
    assert(!JS_IsException(ret));
    JS_FreeValue(ctx, ret);

    JS_ComputeMemoryUsage(rt, &stats);
    JS_SetMemoryLimit(rt, (size_t)stats.malloc_size + 128 * 1024);

    ret = eval(ctx, "f()");
    assert(JS_IsException(ret));
    assert(JS_HasException(ctx));
    exception = JS_GetException(ctx);
    JS_FreeValue(ctx, exception);
    JS_SetMemoryLimit(rt, 0);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void proxy_own_keys_huge_length(void)
{
    static const char setup_code[] =
        "globalThis.p = new Proxy({}, {\n"
        "    ownKeys() { return { length: 0x20000000 }; },\n"
        "});";
    JSMemoryUsage stats;
    JSValue ret, exception;
    JSRuntime *rt;
    JSContext *ctx;
    const char *str;

    rt = new_runtime();
    ctx = JS_NewContext(rt);

    ret = eval(ctx, setup_code);
    assert(!JS_IsException(ret));
    JS_FreeValue(ctx, ret);

    JS_ComputeMemoryUsage(rt, &stats);
    JS_SetMemoryLimit(rt, (size_t)stats.malloc_size + 128 * 1024);

    ret = eval(ctx, "Object.keys(p)");
    assert(JS_IsException(ret));
    JS_FreeValue(ctx, ret);
    exception = JS_GetException(ctx);
    str = JS_ToCString(ctx, exception);
    assert(str);
    /* the trap result has no index 0, so the first key must be rejected */
    assert(says(str, "TypeError: proxy: properties must be strings or symbols", " is not a valid property name"));
    JS_FreeCString(ctx, str);
    JS_FreeValue(ctx, exception);
    JS_SetMemoryLimit(rt, 0);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static int gop_get_own_property(JSContext *ctx, JSPropertyDescriptor *desc,
                                JSValueConst obj, JSAtom prop)
{
    const char *name;
    int found;

    found = 0;
    name = JS_AtomToCString(ctx, prop);
    if (!name)
        return -1;
    if (!strcmp(name, "answer")) {
        found = 1;
        *desc = (JSPropertyDescriptor){
            .value = JS_NewInt32(ctx, 42),
            .flags = JS_PROP_C_W_E | JS_PROP_HAS_VALUE,
        };
    }
    JS_FreeCString(ctx, name);
    return found;
}

static void global_object_prototype(void)
{
    static const char code[] = "answer";
    JSValue global_object, proto, ret;
    JSClassID class_id;
    JSRuntime *rt;
    JSContext *ctx;
    int32_t answer;
    int res;

    {
        rt = new_runtime();
        ctx = JS_NewContext(rt);
        proto = JS_NewObject(ctx);
        assert(JS_IsObject(proto));
        JSCFunctionListEntry prop = JS_PROP_INT32_DEF("answer", 42, JS_PROP_C_W_E);
        JS_SetPropertyFunctionList(ctx, proto, &prop, 1);
        global_object = JS_GetGlobalObject(ctx);
        res = JS_SetPrototype(ctx, global_object, proto);
        assert(res == true);
        JS_FreeValue(ctx, global_object);
        JS_FreeValue(ctx, proto);
        ret = eval(ctx, code);
        assert(!JS_IsException(ret));
        assert(JS_IsNumber(ret));
        res = JS_ToInt32(ctx, &answer, ret);
        assert(res == 0);
        assert(answer == 42);
        JS_FreeValue(ctx, ret);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
    {
        JSClassExoticMethods exotic = (JSClassExoticMethods){
            .get_own_property = gop_get_own_property,
        };
        JSClassDef def = (JSClassDef){
            .class_name = "Global Object",
            .exotic = &exotic,
        };
        rt = new_runtime();
        class_id = 0;
        JS_NewClassID(rt, &class_id);
        res = JS_NewClass(rt, class_id, &def);
        assert(res == 0);
        ctx = JS_NewContext(rt);
        proto = JS_NewObjectClass(ctx, class_id);
        assert(JS_IsObject(proto));
        global_object = JS_GetGlobalObject(ctx);
        res = JS_SetPrototype(ctx, global_object, proto);
        assert(res == true);
        JS_FreeValue(ctx, global_object);
        JS_FreeValue(ctx, proto);
        ret = eval(ctx, code);
        assert(!JS_IsException(ret));
        assert(JS_IsNumber(ret));
        res = JS_ToInt32(ctx, &answer, ret);
        assert(res == 0);
        assert(answer == 42);
        JS_FreeValue(ctx, ret);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
}

// https://github.com/quickjs-ng/quickjs/issues/1178
static void slice_string_tocstring(void)
{
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue ret = eval(ctx, "'.'.repeat(16384).slice(1, -1)");
    assert(!JS_IsException(ret));
    assert(JS_IsString(ret));
    const char *str = JS_ToCString(ctx, ret);
    assert(strlen(str) == 16382);
    JS_FreeCString(ctx, str);
    JS_FreeValue(ctx, ret);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void immutable_array_buffer(void)
{
    JSValue obj, ret;
    bool immutable;
    char buf[96];
    int i, v;

    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    for (i = 0; i < 2; i++) {
        obj = JS_NewObject(ctx);
        immutable = (i == 0);
        assert(-1 == JS_IsImmutableArrayBuffer(JS_NULL));
        assert(-1 == JS_IsImmutableArrayBuffer(JS_UNDEFINED));
        assert(-1 == JS_IsImmutableArrayBuffer(obj));
        assert(-1 == JS_SetImmutableArrayBuffer(JS_NULL, immutable));
        assert(-1 == JS_SetImmutableArrayBuffer(JS_UNDEFINED, immutable));
        assert(-1 == JS_SetImmutableArrayBuffer(obj, immutable));
        JS_FreeValue(ctx, obj);
    }
    obj = eval(ctx, "globalThis.ab = new ArrayBuffer(1)");
    assert(!JS_IsException(obj));
    assert(JS_IsArrayBuffer(obj));
    assert(!JS_IsImmutableArrayBuffer(obj));
    for (i = 1; i <= 3; i++) {
        immutable = (i == 2);
        if (i > 1)
            JS_SetImmutableArrayBuffer(obj, immutable);
        assert(immutable == JS_IsImmutableArrayBuffer(obj));
        snprintf(buf, sizeof(buf),
                 "var ta = new Uint8Array(ab); ta[0] = %d; ta[0]", i);
        ret = eval(ctx, buf);
        assert(!JS_IsException(ret));
        assert(JS_IsNumber(ret));
        assert(0 == JS_ToInt32(ctx, &v, ret));
        JS_FreeValue(ctx, ret);
        if (immutable) {
            assert(v != i);
        } else {
            assert(v == i);
        }
    }
    JS_FreeValue(ctx, obj);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void *sab_test_alloc(void *opaque, size_t size)
{
    return malloc(size);
}

static void sab_test_free(void *opaque, void *ptr)
{
    free(ptr);
}

static void shared_array_buffer_growth(void)
{
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue ret, exception;

    ret = eval(ctx, "new SharedArrayBuffer(16)");
    assert(!JS_IsException(ret));
    JS_FreeValue(ctx, ret);

    ret = eval(ctx,
               "const sab = new SharedArrayBuffer(16, { maxByteLength: 16 });"
               "sab.grow(16);"
               "sab.byteLength === 16 && sab.maxByteLength === 16");
    assert(!JS_IsException(ret));
    assert(JS_IsBool(ret));
    assert(JS_VALUE_GET_BOOL(ret));
    JS_FreeValue(ctx, ret);

#if defined(QJS_EMBED) && QJS_EMBED
    // the engine has memory for shared buffers of its own
    ret = eval(ctx, "new SharedArrayBuffer(16, { maxByteLength: 16384 }).grow(16384)");
    assert(!JS_IsException(ret));
    (void)exception;
#else
    ret = eval(ctx, "new SharedArrayBuffer(16, { maxByteLength: 16384 })");
    assert(JS_IsException(ret));
    assert(JS_HasException(ctx));
    exception = JS_GetException(ctx);
    assert(JS_IsError(exception));
    JS_FreeValue(ctx, exception);
#endif

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);

    JSSharedArrayBufferFunctions funcs = {
        .sab_alloc = sab_test_alloc,
        .sab_free = sab_test_free,
        .sab_dup = NULL,
        .sab_opaque = NULL,
    };

    rt = new_runtime();
    JS_SetSharedArrayBufferFunctions(rt, &funcs);
    ctx = JS_NewContext(rt);
    ret = eval(ctx,
               "const sab = new SharedArrayBuffer(16, { maxByteLength: 16384 });"
               "const u8 = new Uint8Array(sab);"
               "sab.grow(16384);"
               "u8[1024] === 0 && u8.byteLength === 16384");
    assert(!JS_IsException(ret));
    assert(JS_IsBool(ret));
    assert(JS_VALUE_GET_BOOL(ret));
    JS_FreeValue(ctx, ret);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void get_uint8array(void)
{
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue val;
    uint8_t *p;
    size_t size;
    uint8_t buf[3] = { 1, 2, 3 };

    val = eval(ctx, "new Uint8Array(0)");
    assert(!JS_IsException(val));
    p = JS_GetUint8Array(ctx, &size, val);
    assert(p != NULL);
    assert(size == 0);
    JS_FreeValue(ctx, val);

    val = JS_NewUint8Array(ctx, NULL, 0, NULL, NULL, false);
    assert(!JS_IsException(val));
    p = JS_GetUint8Array(ctx, &size, val);
    assert(p != NULL);
    assert(size == 0);
    JS_FreeValue(ctx, val);

    val = JS_NewUint8ArrayCopy(ctx, NULL, 0);
    assert(!JS_IsException(val));
    p = JS_GetUint8Array(ctx, &size, val);
    assert(p != NULL);
    assert(size == 0);
    JS_FreeValue(ctx, val);

    val = JS_NewUint8ArrayCopy(ctx, buf, sizeof(buf));
    assert(!JS_IsException(val));
    p = JS_GetUint8Array(ctx, &size, val);
    assert(p != NULL);
    assert(size == 3);
    assert(p[0] == 1 && p[1] == 2 && p[2] == 3);
    JS_FreeValue(ctx, val);

    val = eval(ctx, "new Uint8Array([4, 5, 6])");
    assert(!JS_IsException(val));
    p = JS_GetUint8Array(ctx, &size, val);
    assert(p != NULL);
    assert(size == 3);
    assert(p[0] == 4 && p[1] == 5 && p[2] == 6);
    JS_FreeValue(ctx, val);

    val = eval(ctx, "new Int32Array(4)");
    assert(!JS_IsException(val));
    p = JS_GetUint8Array(ctx, &size, val);
    assert(p == NULL);
    assert(size == 0);
    JS_FreeValue(ctx, val);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void new_symbol(void)
{
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue sym, ret;

    /* Local symbol with NULL description -> Symbol() */
    sym = JS_NewSymbol(ctx, NULL, false);
    assert(!JS_IsException(sym));
    assert(JS_IsSymbol(sym));
    JS_SetPropertyStr(ctx, global, "sym_local_null", sym);

    ret = eval(ctx, "typeof sym_local_null === 'symbol' && sym_local_null.description === undefined && Symbol.keyFor(sym_local_null) === undefined");
    assert(JS_IsBool(ret));
    assert(JS_VALUE_GET_BOOL(ret));
    JS_FreeValue(ctx, ret);

    /* Global symbol with NULL description -> Symbol.for() -> Symbol.for('undefined') */
    sym = JS_NewSymbol(ctx, NULL, true);
    assert(!JS_IsException(sym));
    assert(JS_IsSymbol(sym));
    JS_SetPropertyStr(ctx, global, "sym_global_null", sym);

    ret = eval(ctx, "typeof sym_global_null === 'symbol' && sym_global_null.description === 'undefined' && Symbol.keyFor(sym_global_null) === 'undefined'");
    assert(JS_IsBool(ret));
    assert(JS_VALUE_GET_BOOL(ret));
    JS_FreeValue(ctx, ret);

    /* Local symbol with description -> Symbol('test_local') */
    sym = JS_NewSymbol(ctx, "test_local", false);
    assert(!JS_IsException(sym));
    assert(JS_IsSymbol(sym));
    JS_SetPropertyStr(ctx, global, "sym_local_str", sym);

    ret = eval(ctx, "sym_local_str.description === 'test_local' && Symbol.keyFor(sym_local_str) === undefined");
    assert(JS_IsBool(ret));
    assert(JS_VALUE_GET_BOOL(ret));
    JS_FreeValue(ctx, ret);

    /* Global symbol with description -> Symbol.for('test_global') */
    sym = JS_NewSymbol(ctx, "test_global", true);
    assert(!JS_IsException(sym));
    assert(JS_IsSymbol(sym));
    JS_SetPropertyStr(ctx, global, "sym_global_str", sym);

    ret = eval(ctx, "sym_global_str.description === 'test_global' && Symbol.keyFor(sym_global_str) === 'test_global'");
    assert(JS_IsBool(ret));
    assert(JS_VALUE_GET_BOOL(ret));
    JS_FreeValue(ctx, ret);

    JS_FreeValue(ctx, global);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void bulk_free_macros(void) {
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);

    JSValue val0 = JS_NewObject(ctx);
    JSValue val1 = JS_NewArray(ctx);
    JSValue val2 = JS_NewDate(ctx, 0.0);
    
    JSMemoryUsage mem_usage;
    JS_ComputeMemoryUsage(rt, &mem_usage);
    int obj_count = mem_usage.obj_count;

    JS_FreeValues(ctx, val0, val1);
    JS_FreeValuesRT(rt, val2);

    // silly atoms to ensure qjs doesn't find built-ins that match
    JSAtom atom0 = JS_NewAtom(ctx, "ALL!!");
    JSAtom atom1 = JS_NewAtom(ctx, "YOUR!!");
    JSAtom atom2 = JS_NewAtom(ctx, "ATOMS!!");
    JSAtom atom3 = JS_NewAtom(ctx, "ARE!!");
    JSAtom atom4 = JS_NewAtom(ctx, "BELONG!!");
    JSAtom atom5 = JS_NewAtom(ctx, "TO US!!");

    /* COLLECT BEFORE COUNTING.  This assertion requires three freed objects to
       have LEFT the object count, and under the tracing collector releasing the
       last reference does not reclaim -- deferred reclamation is the entire
       point of it, and a promise of synchronous accounting would forbid every
       mechanism built on top of it, the minor cycle included.  So the frees are
       followed by a collection and the requirement stays EXACT: after the GC
       the count must be lower by EXACTLY three, not "at most" three and not
       "within a tolerance".  On the reference-counted build the GC is a no-op
       for this purpose -- the objects were already gone -- so the arm that
       always passed still passes for the same reason it did before. */
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &mem_usage);
    assert((obj_count - 3) == mem_usage.obj_count);
    int atom_count = mem_usage.atom_count;

    JS_FreeAtoms(ctx, atom1, atom3, atom4);
    JS_FreeAtomsRT(rt, atom0, atom2, atom5);

    /* an atom leaves the count at the next collection, like an object */
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &mem_usage);
    assert((atom_count - 6) == mem_usage.atom_count);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static int detach_free_count;

static void *detach_realloc_func(JSRuntime *rt, void *opaque, void *ptr,
                                 size_t size)
{
    if (size == 0) {
        detach_free_count++;
        free(ptr);
        return NULL;
    }
    return realloc(ptr, size);
}

static void detach_array_buffer_free_once(void)
{
    JSValue obj;
    uint8_t *buf;

    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);

    detach_free_count = 0;
    buf = malloc(8);
    obj = JS_NewArrayBuffer(ctx, buf, 8, /*max_len*/0, detach_realloc_func,
                            NULL, false);
    assert(JS_IsArrayBuffer(obj));

    /* detaching releases the backing store exactly once */
    JS_DetachArrayBuffer(ctx, obj);
    assert(detach_free_count == 1);

    /* finalizing the detached buffer must not release it a second time */
    JS_FreeValue(ctx, obj);
    JS_RunGC(rt);
    assert(detach_free_count == 1);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void *realloc_array_buffer_data(JSRuntime *rt, void *opaque, void *ptr,
                                       size_t size)
{
    if (size == 0) {
        free(ptr);
        return NULL;
    }
    return realloc(ptr, size);
}

static void typed_array_sort_index_overflow(void)
{
    const size_t len = 0x40000010; /* 2**30 + 16 */
    JSMemoryUsage stats;
    JSValue global, buffer, ret;
    JSRuntime *rt;
    JSContext *ctx;
    uint8_t *buf;

    /* the data is never read, but keep it real memory so a regression
       corrupts the heap in a way ASan can see rather than segfaulting */
    buf = calloc(1, len);
    rt = new_runtime();
    ctx = JS_NewContext(rt);

    buffer = JS_NewArrayBuffer(ctx, buf, len, /*max_len*/0,
                               realloc_array_buffer_data, NULL, false);
    assert(JS_IsArrayBuffer(buffer));
    global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "buf", buffer);
    JS_FreeValue(ctx, global);

    /* Cap memory so that the correctly computed 4 GB index array also
       fails to allocate on 64 bit platforms; the undersized allocation a
       32 bit platform computes fits well within the cap. */
    JS_ComputeMemoryUsage(rt, &stats);
    JS_SetMemoryLimit(rt, (size_t)stats.malloc_size + 1024 * 1024);

    ret = eval(ctx, "new Uint8Array(buf).sort((a, b) => a - b)");
    assert(JS_IsException(ret));
    assert(JS_HasException(ctx));
    JS_FreeValue(ctx, ret);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static int transfer_free_count;
static int transfer_realloc_count;

static void *transfer_realloc_func(JSRuntime *rt, void *opaque, void *ptr,
                                   size_t size)
{
    if (size == 0) {
        transfer_free_count++;
        free(ptr);
        return NULL;
    }
    transfer_realloc_count++;
    return realloc(ptr, size);
}

/* a realloc function that can only free, never resize */
static void *failing_realloc_func(JSRuntime *rt, void *opaque, void *ptr,
                                  size_t size)
{
    if (size == 0) {
        transfer_free_count++;
        free(ptr);
    }
    return NULL;
}

static JSValue make_external_ab(JSContext *ctx, uint8_t **pbuf, size_t len,
                                size_t max_len,
                                JSReallocArrayBufferDataFunc *realloc_func)
{
    uint8_t *buf = malloc(max_len > len ? max_len : len);
    memset(buf, 0xAB, len);
    JSValue obj = JS_NewArrayBuffer(ctx, buf, len, max_len, realloc_func, NULL,
                                    /*is_shared*/false);
    assert(JS_IsArrayBuffer(obj));
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "ab", JS_DupValue(ctx, obj));
    JS_FreeValue(ctx, global);
    *pbuf = buf;
    return obj;
}

static void transfer_external_array_buffer(void)
{
    JSValue obj, ret, exc, det;
    const char *s;
    uint8_t *buf, *p;
    size_t i, size;

    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);

    // same-length transfer succeeds and reuses the backing store; each variant
    // detaches the source, so use a fresh buffer per iteration
    {
        static const char *const exprs[] = {
            "ab.transfer()", "ab.transfer(8)", "ab.transferToFixedLength()",
            "ab.transferToFixedLength(8)", "ab.transferToImmutable()",
        };
        for (i = 0; i < countof(exprs); i++) {
            transfer_free_count = 0;
            transfer_realloc_count = 0;
            obj = make_external_ab(ctx, &buf, 8, /*max_len*/0,
                                   transfer_realloc_func);

            ret = eval(ctx, exprs[i]);
            assert(!JS_IsException(ret));
            assert(JS_IsArrayBuffer(ret));
            assert(transfer_realloc_count == 0);
            p = JS_GetArrayBuffer(ctx, &size, ret);
            assert(p == buf);
            assert(size == 8);
            assert(p[0] == 0xAB && p[7] == 0xAB);
            det = eval(ctx, "ab.detached");
            assert(JS_IsBool(det));
            assert(JS_VALUE_GET_BOOL(det));
            JS_FreeValue(ctx, det);
            JS_RunGC(rt);
            assert(transfer_free_count == 0);
            JS_FreeValue(ctx, ret);
            JS_RunGC(rt);
            assert(transfer_free_count == 1);

            ret = eval(ctx, "globalThis.ab = undefined");
            JS_FreeValue(ctx, ret);
            JS_FreeValue(ctx, obj);
            JS_RunGC(rt);
            assert(transfer_free_count == 1);
        }
    }

    // a length-changing transfer resizes the external store through the
    // realloc function and hands it over to the new ArrayBuffer
    {
        static const struct {
            const char *code;
            size_t len;
        } cases[] = {
            { "ab.transfer(4)", 4 },
            { "ab.transfer(16)", 16 },
            { "ab.transferToFixedLength(4)", 4 },
            { "ab.transferToImmutable(16)", 16 },
        };
        for (i = 0; i < countof(cases); i++) {
            transfer_free_count = 0;
            transfer_realloc_count = 0;
            obj = make_external_ab(ctx, &buf, 8, /*max_len*/0,
                                   transfer_realloc_func);

            ret = eval(ctx, cases[i].code);
            assert(!JS_IsException(ret));
            assert(JS_IsArrayBuffer(ret));
            assert(transfer_realloc_count == 1);
            assert(transfer_free_count == 0);
            p = JS_GetArrayBuffer(ctx, &size, ret);
            assert(size == cases[i].len);
            assert(p[0] == 0xAB && p[3] == 0xAB);
            if (cases[i].len > 8)
                assert(p[8] == 0 && p[15] == 0); // the grown tail is zeroed
            det = eval(ctx, "ab.detached");
            assert(JS_IsBool(det));
            assert(JS_VALUE_GET_BOOL(det));
            JS_FreeValue(ctx, det);

            // the source handed the store over; releasing the new AB frees it
            JS_FreeValue(ctx, ret);
            JS_RunGC(rt);
            assert(transfer_free_count == 1);

            ret = eval(ctx, "globalThis.ab = undefined");
            JS_FreeValue(ctx, ret);
            JS_FreeValue(ctx, obj);
            JS_RunGC(rt);
            assert(transfer_free_count == 1);
        }
    }

    // a transfer that fails to realloc throws and leaves the source alone
    {
        transfer_free_count = 0;
        obj = make_external_ab(ctx, &buf, 8, /*max_len*/0,
                               failing_realloc_func);

        ret = eval(ctx, "ab.transfer(16)");
        assert(JS_IsException(ret));
        JS_FreeValue(ctx, ret);
        exc = JS_GetException(ctx);
        assert(JS_IsError(exc));
        s = JS_ToCString(ctx, exc);
        assert(s);
        assert(strstr(s, "RangeError: Array buffer allocation failed"));
        JS_FreeCString(ctx, s);
        JS_FreeValue(ctx, exc);

        det = eval(ctx, "ab.detached");
        assert(JS_IsBool(det));
        assert(!JS_VALUE_GET_BOOL(det));
        JS_FreeValue(ctx, det);
        p = JS_GetArrayBuffer(ctx, &size, obj);
        assert(p == buf && size == 8 && p[0] == 0xAB);
        assert(transfer_free_count == 0);

        ret = eval(ctx, "globalThis.ab = undefined");
        JS_FreeValue(ctx, ret);
        JS_FreeValue(ctx, obj);
        JS_RunGC(rt);
        assert(transfer_free_count == 1);
    }

    // transfer(0) changes the length but doesn't realloc: it detaches the
    // source (freeing the external store) and yields a fresh empty AB
    {
        transfer_free_count = 0;
        transfer_realloc_count = 0;
        obj = make_external_ab(ctx, &buf, 8, /*max_len*/0,
                               transfer_realloc_func);

        ret = eval(ctx, "ab.transfer(0)");
        assert(!JS_IsException(ret));
        assert(JS_IsArrayBuffer(ret));
        p = JS_GetArrayBuffer(ctx, &size, ret);
        assert(size == 0);
        assert(transfer_free_count == 1);
        JS_FreeValue(ctx, ret);

        det = eval(ctx, "ab.detached");
        assert(JS_IsBool(det));
        assert(JS_VALUE_GET_BOOL(det));
        JS_FreeValue(ctx, det);

        ret = eval(ctx, "globalThis.ab = undefined");
        JS_FreeValue(ctx, ret);
        JS_FreeValue(ctx, obj);
        JS_RunGC(rt);
        assert(transfer_free_count == 1);
    }

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void resize_external_array_buffer(void)
{
    JSValue obj, global, ret, exc, det;
    const char *s;
    uint8_t *buf, *p;
    size_t size;

    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);

    transfer_free_count = 0;
    transfer_realloc_count = 0;
    obj = make_external_ab(ctx, &buf, 8, /*max_len*/16, transfer_realloc_func);

    ret = eval(ctx, "ab.resizable && ab.maxByteLength === 16");
    assert(JS_IsBool(ret));
    assert(JS_VALUE_GET_BOOL(ret));
    JS_FreeValue(ctx, ret);

    // growing reallocs through the callback and zeroes the new tail
    ret = eval(ctx, "ab.resize(16), ab.byteLength");
    assert(!JS_IsException(ret));
    assert(JS_VALUE_GET_INT(ret) == 16);
    JS_FreeValue(ctx, ret);
    assert(transfer_realloc_count == 1);
    p = JS_GetArrayBuffer(ctx, &size, obj);
    assert(size == 16);
    assert(p[0] == 0xAB && p[7] == 0xAB);
    assert(p[8] == 0 && p[15] == 0);

    // and so does shrinking
    ret = eval(ctx, "ab.resize(4), ab.byteLength");
    assert(!JS_IsException(ret));
    assert(JS_VALUE_GET_INT(ret) == 4);
    JS_FreeValue(ctx, ret);
    assert(transfer_realloc_count == 2);
    p = JS_GetArrayBuffer(ctx, &size, obj);
    assert(size == 4);
    assert(p[0] == 0xAB && p[3] == 0xAB);

    // resizing past maxByteLength still throws, without calling the callback
    ret = eval(ctx, "ab.resize(17)");
    assert(JS_IsException(ret));
    JS_FreeValue(ctx, ret);
    exc = JS_GetException(ctx);
    s = JS_ToCString(ctx, exc);
    assert(s);
    assert(says(s, "invalid array buffer length", "Invalid length parameter"));
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, exc);
    assert(transfer_realloc_count == 2);

    // a resizable external AB carries its maxByteLength across a transfer
    ret = eval(ctx, "ab.transfer(8)");
    assert(!JS_IsException(ret));
    assert(transfer_realloc_count == 3);
    det = eval(ctx, "ab.detached");
    assert(JS_IsBool(det));
    assert(JS_VALUE_GET_BOOL(det));
    JS_FreeValue(ctx, det);
    global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "ab2", ret);
    JS_FreeValue(ctx, global);
    ret = eval(ctx, "ab2.resizable && ab2.maxByteLength === 16");
    assert(JS_IsBool(ret));
    assert(JS_VALUE_GET_BOOL(ret));
    JS_FreeValue(ctx, ret);
    ret = eval(ctx, "ab2.resize(16), ab2.byteLength");
    assert(!JS_IsException(ret));
    assert(JS_VALUE_GET_INT(ret) == 16);
    JS_FreeValue(ctx, ret);
    assert(transfer_realloc_count == 4);

    assert(transfer_free_count == 0);
    ret = eval(ctx, "globalThis.ab = globalThis.ab2 = undefined");
    JS_FreeValue(ctx, ret);
    JS_FreeValue(ctx, obj);
    JS_RunGC(rt);
    assert(transfer_free_count == 1);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

/* hands the buffer over to the runtime allocator, the way quickjs manages the
   memory of ArrayBuffers it allocates itself */
static void *runtime_realloc_func(JSRuntime *rt, void *opaque, void *ptr,
                                  size_t size)
{
    return js_realloc_rt(rt, ptr, size);
}

static void transfer_default_managed_array_buffer(void)
{
    JSValue obj, global, ret, det;
    uint8_t *buf, *p;
    size_t size;

    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);

    buf = js_malloc(ctx, 8);
    memset(buf, 0xAB, 8);
    obj = JS_NewArrayBuffer(ctx, buf, 8, /*max_len*/0,
                            runtime_realloc_func, NULL, false);
    assert(JS_IsArrayBuffer(obj));
    global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "ab", JS_DupValue(ctx, obj));
    JS_FreeValue(ctx, global);

    ret = eval(ctx, "ab.transfer(16)");
    assert(!JS_IsException(ret));
    assert(JS_IsArrayBuffer(ret));
    p = JS_GetArrayBuffer(ctx, &size, ret);
    assert(size == 16);
    assert(p[0] == 0xAB && p[7] == 0xAB);
    assert(p[8] == 0 && p[15] == 0);
    det = eval(ctx, "ab.detached");
    assert(JS_IsBool(det));
    assert(JS_VALUE_GET_BOOL(det));
    JS_FreeValue(ctx, det);
    JS_FreeValue(ctx, ret);
    ret = eval(ctx, "globalThis.ab = undefined");
    JS_FreeValue(ctx, ret);
    JS_FreeValue(ctx, obj);

    buf = js_malloc(ctx, 8);
    memset(buf, 0xCD, 8);
    obj = JS_NewArrayBuffer(ctx, buf, 8, /*max_len*/0,
                            runtime_realloc_func, NULL, false);
    global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "ab", JS_DupValue(ctx, obj));
    JS_FreeValue(ctx, global);

    ret = eval(ctx, "ab.transferToFixedLength(4)");
    assert(!JS_IsException(ret));
    p = JS_GetArrayBuffer(ctx, &size, ret);
    assert(size == 4);
    assert(p[0] == 0xCD && p[3] == 0xCD);
    JS_FreeValue(ctx, ret);
    ret = eval(ctx, "globalThis.ab = undefined");
    JS_FreeValue(ctx, ret);
    JS_FreeValue(ctx, obj);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void get_class_name(void)
{
    static const struct {
        const char *code;
        const char *name;
    } builtins[] = {
        { "({})",               "Object" },
        { "[]",                 "Array" },
        { "new Error()",        "Error" },
        { "new Date()",         "Date" },
        { "/re/",               "RegExp" },
        { "new Map()",          "Map" },
        { "new ArrayBuffer(0)", "ArrayBuffer" },
        { "new Uint8Array(0)",  "Uint8Array" },
        { "(function(){})",     "Function" },
    };
    JSClassDef def = (JSClassDef){ .class_name = "MyClass" };
    JSClassID class_id, unregistered_class_id;
    JSAtom atom, expected;
    JSRuntime *rt;
    JSContext *ctx;
    const char *s;
    JSValue obj;
    size_t i;

    rt = new_runtime();
    class_id = 0;
    JS_NewClassID(rt, &class_id);
    assert(0 == JS_NewClass(rt, class_id, &def));

    /* handed out by JS_NewClassID() but never passed to JS_NewClass() */
    unregistered_class_id = 0;
    JS_NewClassID(rt, &unregistered_class_id);

    ctx = JS_NewContext(rt);

    /* the name of a class registered from C, not its class id */
    expected = JS_NewAtom(ctx, "MyClass");
    atom = JS_GetClassName(rt, class_id);
    assert(atom == expected);
    s = JS_AtomToCString(ctx, atom);
    assert(s);
    assert(!strcmp(s, "MyClass"));
    JS_FreeCString(ctx, s);
    JS_FreeAtom(ctx, atom);
    JS_FreeAtom(ctx, expected);

    /* the names of the built-in classes */
    for (i = 0; i < countof(builtins); i++) {
        obj = eval(ctx, builtins[i].code);
        assert(!JS_IsException(obj));
        atom = JS_GetClassName(rt, JS_GetClassID(obj));
        assert(atom != JS_ATOM_NULL);
        s = JS_AtomToCString(ctx, atom);
        assert(s);
        assert(!strcmp(s, builtins[i].name));
        JS_FreeCString(ctx, s);
        JS_FreeAtom(ctx, atom);
        JS_FreeValue(ctx, obj);
    }

    /* class ids without a registered class have no name */
    assert(JS_ATOM_NULL == JS_GetClassName(rt, JS_INVALID_CLASS_ID));
    assert(JS_ATOM_NULL == JS_GetClassName(rt, unregistered_class_id));
    assert(JS_ATOM_NULL == JS_GetClassName(rt, class_id + 4096));

    /* the caller owns the returned atom; the class keeps its own reference,
       so releasing it repeatedly doesn't free the name out from under it */
    for (i = 0; i < 64; i++)
        JS_FreeAtom(ctx, JS_GetClassName(rt, class_id));
    atom = JS_GetClassName(rt, class_id);
    s = JS_AtomToCString(ctx, atom);
    assert(s);
    assert(!strcmp(s, "MyClass"));
    JS_FreeCString(ctx, s);
    JS_FreeAtom(ctx, atom);

    /* every registered class has a name, and it is a name rather than a
       number: returning the class id instead produced a valid-looking atom,
       either an unrelated predefined one for a small id or the id spelled out
       in decimal for a large one, so check the whole table rather than the
       handful of classes spelled out above */
    {
        JSClassID id;
        int registered = 0;

        for (id = 1; id < class_id + 16; id++) {
            char decimal[32];
            if (!JS_IsRegisteredClass(rt, id))
                continue;
            registered++;
            atom = JS_GetClassName(rt, id);
            assert(atom != JS_ATOM_NULL);
            s = JS_AtomToCString(ctx, atom);
            assert(s);
            // a few internal classes are deliberately unnamed, but none is
            // named after a number
            snprintf(decimal, sizeof(decimal), "%u", (unsigned)id);
            assert(strcmp(s, decimal));
            assert(s[0] < '0' || s[0] > '9');
            JS_FreeCString(ctx, s);
            JS_FreeAtom(ctx, atom);
        }
        /* the built-ins alone are far more than this */
        assert(registered > 20);
    }

    /* two classes sharing a name share the interned atom, and the name does
       not depend on which context asks */
    {
        JSClassDef def2 = (JSClassDef){ .class_name = "MyClass" };
        JSClassID class_id2 = 0;
        JSContext *ctx2;
        JSAtom a1, a2;

        JS_NewClassID(rt, &class_id2);
        assert(0 == JS_NewClass(rt, class_id2, &def2));
        assert(class_id2 != class_id);

        a1 = JS_GetClassName(rt, class_id);
        a2 = JS_GetClassName(rt, class_id2);
        assert(a1 == a2);
        JS_FreeAtom(ctx, a1);
        JS_FreeAtom(ctx, a2);

        ctx2 = JS_NewContext(rt);
        a1 = JS_GetClassName(rt, class_id);
        a2 = JS_GetClassName(rt, class_id);
        assert(a1 == a2);
        JS_FreeAtom(ctx2, a1);
        JS_FreeAtom(ctx2, a2);
        JS_FreeContext(ctx2);
    }

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

void object_from(void)
{
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue t0 = JS_NewObject(ctx);
    assert(!JS_IsException(t0));
    assert(JS_IsObject(t0));
    JSAtom prop = JS_NewAtomLen(ctx, "prop", 4);
    assert(prop != JS_ATOM_NULL);
    JSValue val = JS_NULL;
    JSValue t1 = JS_NewObjectFrom(ctx, 1, &prop, &val);
    assert(!JS_IsException(t1));
    assert(JS_IsObject(t1));
    uint32_t old_shape_hash_count = js_std_cmd(/*GetShapeHashCount*/4, rt);
    JSValue t2 = JS_NewObjectFrom(ctx, 1, &prop, &val);
    assert(!JS_IsException(t2));
    assert(JS_IsObject(t2));
    uint32_t new_shape_hash_count = js_std_cmd(/*GetShapeHashCount*/4, rt);
    assert(old_shape_hash_count == new_shape_hash_count);
    JS_FreeAtom(ctx, prop);
    JS_FreeValue(ctx, t2);
    JS_FreeValue(ctx, t1);
    JS_FreeValue(ctx, t0);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

void add_intrinsic_bigint(void)
{
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContextRaw(rt);
    JS_AddIntrinsicBaseObjects(ctx);
    JS_AddIntrinsicBigInt(ctx);
    assert(!JS_HasException(ctx));
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

void new_typed_array(void)
{
    JSValueConst argv[4];
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    uint8_t *buf = js_malloc(ctx, 8);
    JSValue ab = JS_NewArrayBuffer(ctx, buf, 8, /*max_len*/0, NULL, NULL, false);
    assert(JS_IsArrayBuffer(ab));
    for (int argc = 0; argc < (int)countof(argv); argc++) {
        JSValue ret = JS_NewTypedArray(ctx, argc, argv, JS_TYPED_ARRAY_UINT8);
        assert(!JS_IsException(ret));
        assert(JS_IsObject(ret));
        JS_FreeValue(ctx, ret);
        argv[argc] = JS_UNDEFINED;
        argv[0] = ab;
    }
    JS_FreeValue(ctx, ab);
    js_free(ctx, buf);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

void private_symbols(void)
{
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue pub = JS_NewSymbol(ctx, "public", /*is_global*/false);
    JSValue priv = JS_NewPrivateSymbol(ctx, "private");
    assert(JS_IsSymbol(pub));
    assert(JS_IsSymbol(priv));
    JSValue obj = JS_NewObject(ctx);
    assert(JS_IsObject(obj));
    assert(true == JS_SetPropertyValue(ctx, obj, pub, JS_TRUE, JS_PROP_C_W_E));
    assert(true == JS_SetPropertyValue(ctx, obj, priv, JS_FALSE, JS_PROP_C_W_E));
    JSValue global_object = JS_GetGlobalObject(ctx);
    assert(true == JS_SetPropertyStr(ctx, global_object, "o", JS_DupValue(ctx, obj)));
    JS_FreeValue(ctx, global_object);
    JSValue result = eval(ctx, "Object.getOwnPropertySymbols(o)");
    assert(JS_IsArray(result));
    int64_t length = -1;
    assert(0 == JS_GetLength(ctx, result, &length));
    assert(length == 1);
    JSValue item = JS_GetPropertyUint32(ctx, result, 0);
    assert(JS_IsSymbol(item));
    assert(JS_IsSameValue(ctx, item, pub));
    JS_FreeValue(ctx, item);
    JS_FreeValue(ctx, result);
    result = JS_GetPropertyValue(ctx, obj, JS_DupValue(ctx, pub));
    assert(JS_IsBool(result));
    assert(JS_IsSameValue(ctx, result, JS_TRUE));
    result = JS_GetPropertyValue(ctx, obj, JS_DupValue(ctx, priv));
    assert(JS_IsBool(result));
    assert(JS_IsSameValue(ctx, result, JS_FALSE));
    JS_FreeValue(ctx, obj);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

// https://github.com/quickjs-ng/quickjs/issues/1181
// JS_NewContext() must fail cleanly, not crash or leak, whichever of its
// allocations runs out of memory.
static void new_context_low_memory(void)
{
    JSMemoryUsage stats;
    size_t base, headroom;
    JSRuntime *rt;
    JSContext *ctx;
    int all, ok;

    all = ok = 0;
    rt = new_runtime();
    JS_ComputeMemoryUsage(rt, &stats);
    base = (size_t)stats.malloc_size;
    // Small steps first, so that each of the first allocations gets its turn
    // to fail, then bigger ones until a few contexts fit.
    for (headroom = 0; ok < 4 && headroom < 4 * 1024 * 1024;
         headroom += headroom < 8192 ? 8 : 1024) {
        JS_SetMemoryLimit(rt, base + headroom);
        ctx = JS_NewContext(rt); // expected to fail, not to crash
        if (ctx) {
            JS_FreeContext(ctx);
            ok++;
        }
        all++;
    }
    JS_SetMemoryLimit(rt, 0);
    JS_FreeRuntime(rt);
    assert(ok > 0);     // expect some successes...
    assert(ok < all);   // ...but not all
}

// running out of memory in JSON.stringify must not leak the array element
// that was being converted
static void json_stringify_oom(void)
{
    static const char setup_code[] =
        "globalThis.f = () => JSON.stringify([{}]);\n"
        "f();\n"; // JSON.stringify is set up on first access, do it now
    JSValue global_object, func, ret;
    JSMemoryUsage stats;
    uint32_t headroom;
    JSRuntime *rt;
    JSContext *ctx;

    rt = new_runtime();
    ctx = JS_NewContext(rt);
    global_object = JS_GetGlobalObject(ctx);

    ret = eval(ctx, setup_code);
    assert(!JS_IsException(ret));
    JS_FreeValue(ctx, ret);

    func = JS_GetPropertyStr(ctx, global_object, "f");
    assert(JS_IsFunction(ctx, func));

    for (headroom = 0; headroom < 2048; headroom++) {
        JS_ComputeMemoryUsage(rt, &stats);
        JS_SetMemoryLimit(rt, (size_t)stats.malloc_size + headroom);
        ret = JS_Call(ctx, func, JS_UNDEFINED, 0, NULL);
        JS_SetMemoryLimit(rt, 0);
        JS_FreeValue(ctx, ret);
        JS_FreeValue(ctx, JS_GetException(ctx));
    }

    JS_FreeValue(ctx, func);
    JS_FreeValue(ctx, global_object);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

struct dynamic_import_state {
    int import_calls;
    int attribute_calls;
    bool defer;
    char *basename;
    char *filename;
    JSValue token;
    JSValue attributes;
};

static JSModuleDef *dynamic_import_loader(JSContext *ctx, const char *name,
                                          void *opaque, JSValueConst attributes)
{
    struct dynamic_import_state *s = opaque;
    if (!strcmp(name, "missing")) {
        JS_ThrowReferenceError(ctx, "no such module");
        return NULL;
    }
    if (JS_IsObject(attributes)) {
        JSValue type = JS_GetPropertyStr(ctx, attributes, "type");
        const char *str = JS_ToCString(ctx, type);
        assert(str);
        assert(!strcmp(str, "x"));
        JS_FreeCString(ctx, str);
        JS_FreeValue(ctx, type);
        s->attribute_calls++;
    }
    static const char code[] = "export const v = 42";
    JSValue ret = JS_Eval(ctx, code, strlen(code), name,
                          JS_EVAL_TYPE_MODULE|JS_EVAL_FLAG_COMPILE_ONLY);
    assert(!JS_IsException(ret));
    JSModuleDef *m = JS_VALUE_GET_PTR(ret);
    JS_FreeValue(ctx, ret);
    return m;
}

static void dynamic_import_func(JSContext *ctx, const char *basename,
                                const char *filename, JSValue token,
                                JSValueConst attributes, void *opaque)
{
    struct dynamic_import_state *s = opaque;
    s->import_calls++;
    if (s->defer) {
        s->basename = strdup(basename);
        s->filename = strdup(filename);
        assert(s->basename);
        assert(s->filename);
        s->token = token;
        s->attributes = JS_DupValue(ctx, attributes);
        return;
    }
    JSValue exception = JS_UNDEFINED;
    JSValue promise = JS_LoadModule(ctx, basename, filename, attributes);
    if (JS_IsException(promise))
        exception = JS_GetException(ctx);
    assert(0 == JS_FinishDynamicImport(ctx, token, promise, exception));
}

static JSRuntime *dynamic_import_runtime(struct dynamic_import_state *s)
{
    JSRuntime *rt = new_runtime();
    JS_SetModuleLoaderFunc2(rt, NULL, dynamic_import_loader, NULL, s);
    JS_SetDynamicImportFunc(rt, dynamic_import_func, s);
    return rt;
}

static void dynamic_import_drain_jobs(JSRuntime *rt)
{
    JSContext *ctx;
    while (JS_ExecutePendingJob(rt, &ctx) > 0)
        ;
}

static void dynamic_import_assert_namespace(JSContext *ctx, JSValueConst promise)
{
    assert(JS_PROMISE_FULFILLED == JS_PromiseState(ctx, promise));
    JSValue ns = JS_PromiseResult(ctx, promise);
    JSValue v = JS_GetPropertyStr(ctx, ns, "v");
    assert(JS_IsNumber(v));
    assert(42 == JS_VALUE_GET_INT(v));
    JS_FreeValue(ctx, v);
    JS_FreeValue(ctx, ns);
}

static void dynamic_import_sync_ok(void)
{
    struct dynamic_import_state s = {0};
    JSRuntime *rt = dynamic_import_runtime(&s);
    JSContext *ctx = JS_NewContext(rt);
    JSValue promise = eval(ctx, "import('dep', {with: {type: 'x'}})");
    assert(JS_PROMISE_PENDING == JS_PromiseState(ctx, promise));
    dynamic_import_drain_jobs(rt);
    assert(1 == s.import_calls);
    assert(1 == s.attribute_calls);
    dynamic_import_assert_namespace(ctx, promise);
    JS_FreeValue(ctx, promise);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void dynamic_import_sync_missing(void)
{
    struct dynamic_import_state s = {0};
    JSRuntime *rt = dynamic_import_runtime(&s);
    JSContext *ctx = JS_NewContext(rt);
    JSValue promise = eval(ctx, "import('missing')");
    dynamic_import_drain_jobs(rt);
    assert(1 == s.import_calls);
    assert(JS_PROMISE_REJECTED == JS_PromiseState(ctx, promise));
    JSValue reason = JS_PromiseResult(ctx, promise);
    assert(JS_IsError(reason));
    JS_FreeValue(ctx, reason);
    JS_FreeValue(ctx, promise);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void dynamic_import_deferred(void)
{
    struct dynamic_import_state s = {.defer = true};
    JSRuntime *rt = dynamic_import_runtime(&s);
    JSContext *ctx = JS_NewContext(rt);
    JSValue promise = eval(ctx, "import('dep', {with: {type: 'x'}})");
    dynamic_import_drain_jobs(rt);
    assert(1 == s.import_calls);
    assert(0 == s.attribute_calls);
    assert(JS_PROMISE_PENDING == JS_PromiseState(ctx, promise));
    // token and attributes must survive a collection while the import is parked
    JS_RunGC(rt);
    JSValue module_promise = JS_LoadModule(ctx, s.basename, s.filename,
                                           s.attributes);
    assert(!JS_IsException(module_promise));
    assert(0 == JS_FinishDynamicImport(ctx, s.token, module_promise,
                                       JS_UNDEFINED));
    JS_FreeValue(ctx, s.attributes);
    free(s.basename);
    free(s.filename);
    dynamic_import_drain_jobs(rt);
    assert(1 == s.attribute_calls);
    dynamic_import_assert_namespace(ctx, promise);
    JS_FreeValue(ctx, promise);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void dynamic_import_deferred_reject(void)
{
    struct dynamic_import_state s = {.defer = true};
    JSRuntime *rt = dynamic_import_runtime(&s);
    JSContext *ctx = JS_NewContext(rt);
    JSValue promise = eval(ctx, "import('dep')");
    dynamic_import_drain_jobs(rt);
    assert(JS_PROMISE_PENDING == JS_PromiseState(ctx, promise));
    JSValue error = JS_NewError(ctx);
    assert(1 == JS_SetPropertyStr(ctx, error, "tag", JS_NewInt32(ctx, 7)));
    assert(0 == JS_FinishDynamicImport(ctx, s.token, JS_EXCEPTION, error));
    JS_FreeValue(ctx, s.attributes);
    free(s.basename);
    free(s.filename);
    dynamic_import_drain_jobs(rt);
    assert(JS_PROMISE_REJECTED == JS_PromiseState(ctx, promise));
    JSValue reason = JS_PromiseResult(ctx, promise);
    JSValue tag = JS_GetPropertyStr(ctx, reason, "tag");
    assert(7 == JS_VALUE_GET_INT(tag));
    JS_FreeValue(ctx, tag);
    JS_FreeValue(ctx, reason);
    JS_FreeValue(ctx, promise);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

// the names in a program compiled from source are released with the function, and a function that outlives the eval keeps them
static void compiled_program_atoms(void)
{
    int mode, i;

    for (mode = 0; mode < 2; mode++) {
        JSRuntime *rt = JS_NewRuntime();
        JS_SetCompileMode(rt, mode ? JS_COMPILE_OPTIMIZE : JS_COMPILE_FAST);
        JSContext *ctx = JS_NewContext(rt);
        JSMemoryUsage stats;
        int64_t count = 0;
        JSValue keep = JS_UNDEFINED;

        for (i = 0; i < 300; i++) {
            char src[400];
            // names in reads, stores, templates, calls, globals, and in a function that never runs
            snprintf(src, sizeof(src),
                     "(function (o) { const t = { a%d: 1, b%d: o.c%d }; o.d%d = t; o.e%d?.(typeof f%d); function g%d() { return h%d.i%d; } "
                     "return () => Object.keys(o.d%d).join() + (typeof f%d) + `j%d`; })({})", i, i, i, i, i, i, i, i, i, i, i, i);
            JSValue ret = eval(ctx, src);
            assert(JS_IsFunction(ctx, ret));
            if (i == 100) {
                keep = ret; // called for the first time after the others are gone
            } else {
                JSValue str = JS_Call(ctx, ret, JS_UNDEFINED, 0, NULL);
                assert(JS_IsString(str));
                JS_FreeValue(ctx, str);
                JS_FreeValue(ctx, ret);
            }
            if (i == 101 || i == 299) {
                JS_RunGC(rt);
                JS_ComputeMemoryUsage(rt, &stats);
                if (i == 101)
                    count = stats.atom_count;
                assert(stats.atom_count <= count);
            }
        }
        JSValue str = JS_Call(ctx, keep, JS_UNDEFINED, 0, NULL);
        const char *s = JS_ToCString(ctx, str);
        assert(s && !strcmp(s, "a100,b100undefinedj100"));
        JS_FreeCString(ctx, s);
        JS_FreeValue(ctx, str);
        JS_FreeValue(ctx, keep);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
}

// compiling a source leaves nothing behind once its functions are gone
static void compiled_program_memory(void)
{
    int mode, i;

    for (mode = 0; mode < 2; mode++) {
        JSRuntime *rt = JS_NewRuntime();
        JS_SetCompileMode(rt, mode ? JS_COMPILE_OPTIMIZE : JS_COMPILE_FAST);
        JSContext *ctx = JS_NewContext(rt);
        JSMemoryUsage stats;
        int64_t count = 0;

        for (i = 0; i < 300; i++) {
            // names taken from around, functions declared in blocks, calls of a function by its name
            JSValue ret = eval(ctx, "(function () { let a = 1, b = 2; const c = () => a + b; function d(x) { return x + c(); } "
                                    "{ function e() { return d(a); } } var e; return d(1) + d(2) + e(); })()");
            assert(JS_VALUE_GET_INT(ret) == 13);
            if (i == 100 || i == 299) {
                JS_RunGC(rt);
                JS_ComputeMemoryUsage(rt, &stats);
                if (i == 100)
                    count = stats.malloc_count;
                // the heap may have grown by a block; one allocation left behind by each program would be 199
                assert(stats.malloc_count < count + 100);
            }
        }
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
}

// the product inside `a * b + c` is a value of its own when it is a big integer: it is released
static void fused_product_release(void)
{
    JSRuntime *rt = JS_NewRuntime();
    JS_SetCompileMode(rt, JS_COMPILE_OPTIMIZE);
    JSContext *ctx = JS_NewContext(rt);
    JSMemoryUsage stats;
    int64_t count;

    JSValue ret = eval(ctx, "function f(s, n) { let r = 0n; for (let i = 0; i < n; i++) { r = s * s + s; r = s * s - s; r = s + s * s; r = s - s * s; } return r; }"
                            "const big = 3n ** 4000n; f(big, 2); 1");
    JS_FreeValue(ctx, ret);
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &stats);
    count = stats.malloc_count;
    ret = eval(ctx, "f(big, 500) === big - big * big");
    assert(JS_IsBool(ret) && JS_VALUE_GET_BOOL(ret));
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &stats);
    assert(stats.malloc_count < count + 200);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

// a loop compares with its constant again after a call went on in a loop inside it, or behind a finally body whose edge writes the register
static void loop_constant_kept(void)
{
    static const char *const sources[] = {
        "var s = 0; function f(n) { for (var r = 0; r < 5; r++) for (var i = 0; i < n; i++) s = r; } f(4000); s === 4",
        "var g = 0; function f() { var b = 1; try { b = 2 } finally { g = 1 } for (let i = 0; i < 700; i++); var k = 0; do { k++; var j = 0; "
        "while (j != 2) { j++; if (j > 9) return false; try { b = 70000 } finally { g = 0.5 } } } while (k != 30); return true } f()",
    };
    int i, mode;

    for (i = 0; i < countof(sources); i++) {
        for (mode = 0; mode < 2; mode++) {
            JSRuntime *rt = JS_NewRuntime();
            JS_SetCompileMode(rt, mode ? JS_COMPILE_OPTIMIZE : JS_COMPILE_FAST);
            JSContext *ctx = JS_NewContext(rt);
            JSValue ret = eval(ctx, sources[i]);
            assert(JS_IsBool(ret) && JS_VALUE_GET_BOOL(ret));
            JS_FreeContext(ctx);
            JS_FreeRuntime(rt);
        }
    }
}

static int allocs_left = -1; /* allocations until one fails, negative: none fails */
static int allocs_failed;

static bool fail_this_alloc(void)
{
    if (allocs_left < 0 || allocs_left-- > 0)
        return false;
    allocs_failed++;
    return true;
}

static void *countdown_calloc(void *opaque, size_t count, size_t size)
{
    return fail_this_alloc() ? NULL : calloc(count, size);
}

static void *countdown_malloc(void *opaque, size_t size)
{
    return fail_this_alloc() ? NULL : malloc(size);
}

static void countdown_free(void *opaque, void *ptr)
{
    free(ptr);
}

static void *countdown_realloc(void *opaque, void *ptr, size_t size)
{
    return size && fail_this_alloc() ? NULL : realloc(ptr, size);
}

/* JS_WriteObject with each of its allocations failing in turn: it returns the bytes it returns with enough memory, or NULL and an exception. */
// a failed allocation must not touch the buffer that is only made for text beyond ASCII
static void change_case_oom(void)
{
    static const JSMallocFunctions mf = { countdown_calloc, countdown_malloc, countdown_free, countdown_realloc, NULL };
    static const char *const texts[] = { "t.toUpperCase()", "t.toLowerCase()", "wide.toUpperCase()" };
    static const char setup[] = "var t = 'aB'.repeat(50000), wide = t + '\\u4e00'; wide.length";
    size_t i;

    for (i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        JSRuntime *rt = JS_NewRuntime2(&mf, NULL);
        JSContext *ctx = JS_NewContext(rt);
        JSValue v;
        int n;

        v = JS_Eval(ctx, setup, strlen(setup), "a", 0);
        assert(!JS_IsException(v));
        for (n = 0; ; n++) {
            assert(n < 10000);
            allocs_failed = 0;
            allocs_left = n;
            v = JS_Eval(ctx, texts[i], strlen(texts[i]), "a", 0);
            allocs_left = -1;
            if (JS_IsException(v)) {
                assert(allocs_failed > 0);
                JS_FreeValue(ctx, JS_GetException(ctx));
            }
            JS_FreeValue(ctx, v);
            if (!allocs_failed)
                break;
        }
        assert(n > 1);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
}

// code that used the objects of a context keeps nothing of it once they are gone
static void sites_of_a_freed_context(void)
{
    static const char *const uses[] = {
        "o => o.a", "o => o.up", "o => o.f()", "o => { o.a = 2 }", "o => { o.b = 2 }", "o => o.list.length", "o => o.list.map(x => x)",
        "o => { for (const x of o.list); }", "o => { for (const x in o); }", "o => new o.K", "o => class extends o.K { y = 2 }",
        "o => new class extends o.K { y = 2 }", "o => { try { o.none.x } catch {} }", "o => 'x'.replace('x', o.f)",
    };
    static const char made[] =
        "class P { f() { return 'x' } get up() { return 3 } } class O extends P { a = 1; list = [1, 2]; K = class { x = 1 } }; new O";
    static const char go[] = "globalThis.seen = new WeakRef(Object.getPrototypeOf(o)); for (let i = 0; i < 100; i++) use(o); delete globalThis.o; 0";
    static const char look[] = "seen.deref() === undefined && use({ f() {}, list: [], K: Object, a: 1 }) !== 'no'";
    size_t i;

    for (i = 0; i < sizeof(uses) / sizeof(uses[0]); i++) {
        JSRuntime *rt = JS_NewRuntime();
        JSContext *one = JS_NewContext(rt), *two = JS_NewContext(rt);
        JSValue global = JS_GetGlobalObject(one), v;

        JS_SetPropertyStr(one, global, "use", JS_Eval(one, uses[i], strlen(uses[i]), "a", 0));
        v = JS_Eval(two, made, strlen(made), "b", 0);
        assert(!JS_IsException(v));
        JS_SetPropertyStr(one, global, "o", v);
        v = JS_Eval(one, go, strlen(go), "a", 0);
        assert(!JS_IsException(v));
        JS_FreeContext(two);
        while (JS_IsJobPending(rt))
            JS_ExecutePendingJob(rt, &two);
        JS_RunGCWithoutSiteCaches(rt);
        JS_RunGCWithoutSiteCaches(rt);      /* what was still in the nursery goes with the second */
        v = JS_Eval(one, look, strlen(look), "a", 0);
        if (JS_VALUE_GET_TAG(v) != JS_TAG_BOOL || !JS_VALUE_GET_BOOL(v))
            printf("kept by: %s\n", uses[i]);
        assert(JS_VALUE_GET_TAG(v) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(v));
        JS_FreeValue(one, global);
        JS_FreeContext(one);
        JS_FreeRuntime(rt);
    }
}

static void write_object_oom(void)
{
    static const JSMallocFunctions mf = { countdown_calloc, countdown_malloc, countdown_free, countdown_realloc, NULL };
    static const struct { const char *src; int eval, write; } cases[] = {
        { "function outer(argument) { let captured = argument.property; class Named { #field = captured; method() { return this.#field; } }"
          " return [new Named().method(), { first: 1, second: captured }, (parameter) => parameter + captured]; } outer({ property: 'text' });",
          JS_EVAL_FLAG_COMPILE_ONLY, JS_WRITE_OBJ_BYTECODE },
        { "import { f as local } from 'b'; export const exported = local; export default function named() { return exported; }",
          JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY, JS_WRITE_OBJ_BYTECODE },
        { "({ first: 1, second: 'text', third: { fourth: [1, 2.5, null], fifth: new Date(0) }, long: 'text'.repeat(500) })", 0, 0 },
    };
    size_t i, k;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        JSRuntime *rt = JS_NewRuntime2(&mf, NULL);
        JSContext *ctx = JS_NewContext(rt);
        JSValue obj;
        uint8_t *want, *got = NULL;
        size_t want_len, len;
        int n;

        JS_SetModuleLoaderFunc(rt, NULL, loader, NULL);
        obj = JS_Eval(ctx, cases[i].src, strlen(cases[i].src), "a", cases[i].eval);
        assert(!JS_IsException(obj));
        want = JS_WriteObject(ctx, &want_len, obj, cases[i].write);
        assert(want);
        for (n = 0; !got; n++) {
            assert(n < 10000);
            if (n % 2) { /* its functions wait: the write gives them their programs */
                JS_FreeValue(ctx, obj);
                obj = JS_Eval(ctx, cases[i].src, strlen(cases[i].src), "a", cases[i].eval);
                assert(!JS_IsException(obj));
            }
            allocs_failed = 0;
            allocs_left = n;
            got = JS_WriteObject(ctx, &len, obj, cases[i].write);
            allocs_left = -1;
            if (!got) {
                assert(allocs_failed > 0);
                assert(len == 0);
                assert(JS_HasException(ctx));
                JS_FreeValue(ctx, JS_GetException(ctx));
            } else {
                assert(len == want_len && !memcmp(got, want, len));
                assert(!JS_HasException(ctx));
                if (allocs_failed) { /* done without the memory that was refused */
                    js_free(ctx, got);
                    got = NULL;
                }
            }
        }
        assert(n > 1);
        for (k = 0; k < 2; k++) {
            JSValue v = JS_ReadObject(ctx, got, len, cases[i].write ? JS_READ_OBJ_BYTECODE : 0);
            assert(!JS_IsException(v));
            JS_FreeValue(ctx, v);
        }
        js_free(ctx, got);
        js_free(ctx, want);
        JS_FreeValue(ctx, obj);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
}

/* A name that is or begins like `using` does not make the functions around it compile at once. */
static void names_like_using(void)
{
    static const char *const calls[] = { "await v(i);", "await u(i);", "await usingX(i);", "x(i);", "using(i);", "using = i;" };
    char src[8000];
    int64_t size[countof(calls)];
    size_t i, k;

    for (i = 0; i < countof(calls); i++) {
        JSRuntime *rt = JS_NewRuntime();
        JSContext *ctx = JS_NewContext(rt);
        JSMemoryUsage before, after;
        JSValue v;
        size_t n = snprintf(src, sizeof(src), "function around() { async function f(i) {");

        for (k = 0; k < 300; k++)
            n += snprintf(src + n, sizeof(src) - n, "%s", calls[i]);
        snprintf(src + n, sizeof(src) - n, "} }");
        JS_ComputeMemoryUsage(rt, &before);
        v = JS_Eval(ctx, src, strlen(src), "<names>", JS_EVAL_FLAG_COMPILE_ONLY);
        assert(!JS_IsException(v));
        JS_ComputeMemoryUsage(rt, &after);
        size[i] = after.malloc_size - before.malloc_size - (int64_t)strlen(src);
        JS_FreeValue(ctx, v);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        assert(size[i] < size[0] + 2000);
    }
}

/* The functions of a source that is only compiled wait for their first call. Written while they do, a second time, or after some
   have run, the program loads and runs. */
static void write_waiting_functions(int mode)
{
    static const char src[] =
        "var log = []; function tag(s) { return s.raw.length; }"
        " function used(a) { const list = ['a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i']; let o = { x: a, y: [a] }; if (a > 1) o.x += list.length; return o.x; }"
        " function unused(a) { class C { #p = a; get p() { return this.#p; } static s = 1; } return new C().p + tag`x${a}y`; }"
        " function* gen(n) { try { for (let i = 0; i < n; i++) yield () => i; } finally { log.push('end'); } }"
        " function around(v) { return eval('v + used(v)'); }"
        " function named() { return typeof named; }"
        " const arrow = ([a, b = 2] = [1], ...rest) => a + b + rest.length;"
        " log.push(used(3), arrow()); log.push([...gen(3)].map((f) => f()).join('-'));"
        " globalThis.late = () => [unused(5), around(4), named(), /x+/.exec('axx')[0]].join(); log.join() + (globalThis.go ? ';' + late() : '')";
    static const char want[] = "12,3,end,0-1-2;7,17,function,xx";
    static const int forms[] = { 0, JS_WRITE_OBJ_STRIP_SOURCE, JS_WRITE_OBJ_STRIP_SOURCE | JS_WRITE_OBJ_PACK };
    size_t i, k, len, len2;
    uint8_t *buf, *buf2;

    for (i = 0; i < sizeof(forms) / sizeof(forms[0]); i++) {
        for (k = 0; k < 3; k++) { /* written at once, after a run, after a run that calls every function */
            JSRuntime *rt = JS_NewRuntime();
            JSContext *ctx = JS_NewContext(rt), *ctx1;
            JSValue v = JS_Eval(ctx, src, strlen(src), "a", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY | mode), r, global;
            const char *str;

            assert(!JS_IsException(v));
            if (k > 0) {
                global = JS_GetGlobalObject(ctx);
                JS_SetPropertyStr(ctx, global, "go", JS_NewBool(ctx, k > 1));
                JS_FreeValue(ctx, global);
                r = JS_EvalFunction(ctx, JS_DupValue(ctx, v));
                assert(!JS_IsException(r));
                JS_FreeValue(ctx, r);
            }
            buf = JS_WriteObject(ctx, &len, v, JS_WRITE_OBJ_BYTECODE | forms[i]);
            buf2 = JS_WriteObject(ctx, &len2, v, JS_WRITE_OBJ_BYTECODE | forms[i]);
            assert(buf && buf2 && len == len2 && !memcmp(buf, buf2, len2));
            js_free(ctx, buf2);
            JS_FreeValue(ctx, v);

            ctx1 = JS_NewContext(rt);
            global = JS_GetGlobalObject(ctx1);
            JS_SetPropertyStr(ctx1, global, "go", JS_NewBool(ctx1, true));
            JS_FreeValue(ctx1, global);
            v = JS_ReadObject(ctx1, buf, len, JS_READ_OBJ_BYTECODE);
            assert(!JS_IsException(v));
            r = JS_EvalFunction(ctx1, v);
            assert(!JS_IsException(r));
            str = JS_ToCString(ctx1, r);
            if (!str || strcmp(str, want))
                fprintf(stderr, "write_waiting_functions: %s\n", str ? str : "?");
            assert(str && !strcmp(str, want));
            JS_FreeCString(ctx1, str);
            JS_FreeValue(ctx1, r);
            JS_FreeContext(ctx1);
            js_free(ctx, buf);
            JS_FreeContext(ctx);
            JS_FreeRuntime(rt);
        }
    }
}

/* what is read from bytecode is what was compiled: the frozen strings of a tagged template, and functions with more registers than an operand
   reaches or than the packed form can describe */
static void large_functions_from_bytecode(void)
{
    static const int counts[] = { 3, 4096, 5000, 40000 };
    static const int forms[] = { 0, JS_WRITE_OBJ_STRIP_SOURCE, JS_WRITE_OBJ_STRIP_SOURCE | JS_WRITE_OBJ_PACK };
    static const int modes[] = { 0, JS_READ_OBJ_LAZY };
    static const int compile[] = { 0, JS_EVAL_FLAG_FAST_COMPILE };
    static const char head[] =
        "function tag(s) { const f = (o) => Object.isFrozen(o) + ',' + Object.getOwnPropertyDescriptor(o, 'length').writable; return f(s) + ',' + f(s.raw); }"
        " function count() { return arguments.length + arguments[arguments.length - 1]; } function big(k) { return count(";
    static const char tail[] = "); } tag`a${1}b` + ',' + big(1)";
    size_t i, j, k, n;

    for (n = 0; n < sizeof(counts) / sizeof(counts[0]) * 2; n++) {
        int count = counts[n / 2];
        JSRuntime *rt = new_runtime();
        JSContext *ctx = JS_NewContext(rt);
        char want[64], *code = malloc(sizeof(head) + sizeof(tail) + 10 * count);
        size_t at = sizeof(head) - 1;
        JSValue v;

        assert(code);
        memcpy(code, head, at);
        for (i = 0; i < (size_t)count; i++)
            at += sprintf(code + at, "%sk+%d", i ? "," : "", (int)i);
        memcpy(code + at, tail, sizeof(tail));
        snprintf(want, sizeof(want), "true,false,true,false,%d", 2 * count);
        v = JS_Eval(ctx, code, strlen(code), "a", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY | compile[n % 2]);
        assert(!JS_IsException(v));
        for (j = 0; j < sizeof(forms) / sizeof(forms[0]); j++) {
            size_t len;
            uint8_t *buf = JS_WriteObject(ctx, &len, v, JS_WRITE_OBJ_BYTECODE | forms[j]);

            if (!buf) { /* the packed form may refuse a function; qjsc then writes the plain one */
                assert((forms[j] & JS_WRITE_OBJ_PACK) && count == 40000);
                JS_FreeValue(ctx, JS_GetException(ctx));
                continue;
            }
            for (k = 0; k < sizeof(modes) / sizeof(modes[0]); k++) {
                JSContext *ctx1 = JS_NewContext(rt);
                const char *str;
                JSValue r = JS_ReadObject(ctx1, buf, len, JS_READ_OBJ_BYTECODE | modes[k]);

                assert(!JS_IsException(r));
                r = JS_EvalFunction(ctx1, r);
                assert(!JS_IsException(r));
                str = JS_ToCString(ctx1, r);
                assert(str && !strcmp(str, want));
                JS_FreeCString(ctx1, str);
                JS_FreeValue(ctx1, r);
                JS_FreeContext(ctx1);
            }
            js_free(ctx, buf);
        }
        JS_FreeValue(ctx, v);
        free(code);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
}

static void free_owned(JSRuntime *rt, void *opaque, const uint8_t *buf)
{
    ++*(int *)opaque;
    free((void *)buf);
}

/* a function read lazily gets its body at its first call; an accessor or a comparator that is asked for before that behaves the same */
/* compiling a source again and again leaves nothing behind, also for a function that uses many variables of the ones around it */
static void compile_leaves_nothing(void)
{
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    char source[8192];
    JSMemoryUsage m;
    int64_t before = 0;
    int i, n = 0;

    n += snprintf(source + n, sizeof(source) - n, "(function () { var v0 = 0");
    for (i = 1; i < 200; i++)
        n += snprintf(source + n, sizeof(source) - n, ", v%d = %d", i, i);
    n += snprintf(source + n, sizeof(source) - n, "; return (function () { return (() => 0");
    for (i = 0; i < 200; i++)
        n += snprintf(source + n, sizeof(source) - n, " + v%d", i);
    n += snprintf(source + n, sizeof(source) - n, ")(); })(); })()");
    assert(n < (int)sizeof(source));
    for (i = 0; i < 40; i++) {
        JSValue v = JS_Eval(ctx, source, n, "a", JS_EVAL_TYPE_GLOBAL);
        int32_t sum;

        assert(!JS_ToInt32(ctx, &sum, v) && sum == 19900);
        JS_RunGC(rt);
        JS_ComputeMemoryUsage(rt, &m);
        if (i == 19)
            before = m.malloc_count;
    }
    assert(m.malloc_count <= before + 2);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

/* the parser skims the body of a constructor, but not the code in front of it that sets the fields */
static void constructor_leaves_nothing(void)
{
    static const char source[] = "{ class A { constructor() { this.x = 1; } } class B extends A { constructor() { super(); } } new B().x; }";
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    JSMemoryUsage m;
    int64_t before = 0;
    int i;

    for (i = 0; i < 40; i++) {
        JSValue v = JS_Eval(ctx, source, strlen(source), "a", JS_EVAL_TYPE_GLOBAL);

        assert(!JS_IsException(v));
        JS_FreeValue(ctx, v);
        JS_RunGC(rt);
        JS_ComputeMemoryUsage(rt, &m);
        if (i == 19)
            before = m.malloc_count;
    }
    assert(m.malloc_count == before);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

/* the first program of a runtime needs a stack and room to be compiled, but little of either */
static void small_start(void)
{
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx;
    JSMemoryUsage before, after;

    JS_SetNursery(rt, false);
    ctx = JS_NewContext(rt);
    JS_ComputeMemoryUsage(rt, &before);
    JS_FreeValue(ctx, eval(ctx, "globalThis.n = 1 + 1"));
    JS_ComputeMemoryUsage(rt, &after);
    assert(after.malloc_size - before.malloc_size < 40000);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static size_t asked[16];
static int asked_n;

static void *asked_malloc(void *opaque, size_t size)
{
    if (size >= 500 && asked_n < (int)countof(asked))
        asked[asked_n++] = size;
    return malloc(size);
}

static void *asked_calloc(void *opaque, size_t count, size_t size)
{
    return calloc(count, size);
}

static void asked_free(void *opaque, void *ptr)
{
    free(ptr);
}

static void *asked_realloc(void *opaque, void *ptr, size_t size)
{
    return realloc(ptr, size);
}

/* the first arenas of a block size are small, and each leaves room for what the allocator adds to a power of two */
static void small_arenas(void)
{
    static const JSMallocFunctions mf = { asked_calloc, asked_malloc, asked_free, asked_realloc, NULL };
    JSRuntime *rt = JS_NewRuntime2(&mf, NULL);
    void *blocks[32];
    int i;

    asked_n = 0;
    for (i = 0; i < (int)countof(blocks); i++)
        assert((blocks[i] = js_malloc_rt(rt, 500)) != NULL);
    assert(asked_n > 4);
    for (i = 0; i < asked_n; i++)
        assert(asked[i] <= (i < 2 ? 1024 : i < 4 ? 2048 : 4096) - 16);
    for (i = 0; i < (int)countof(blocks); i++)
        js_free_rt(rt, blocks[i]);
    JS_FreeRuntime(rt);
}

static size_t min_step_most;

static void min_step_look(JSRuntime *rt)
{
    size_t size = JS_GetMallocSize(rt);

    min_step_most = size > min_step_most ? size : min_step_most;
}

static JSValue min_step_seen(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    min_step_look(JS_GetRuntime(ctx));
    return JS_UNDEFINED;
}

/* a small heap whose garbage is in circles stays small when the host asks for it */
static void gc_min_step(void)
{
    JSRuntime *rt;
    JSContext *ctx;
    JSValue global;
    size_t before;

    if (getenv("QJS_GC_PIECES") != NULL)
        return;         /* the collector in pieces has a pace of its own */
    rt = JS_NewRuntime();
    JS_SetGCMinStep(rt, 256 << 10);
    ctx = JS_NewContext(rt);
    global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "look", JS_NewCFunction(ctx, min_step_seen, "look", 0));
    JS_FreeValue(ctx, global);
    before = JS_GetMallocSize(rt);
    JS_FreeValue(ctx, eval(ctx, "for (let i = 0; i < 100000; i++) { const m = new Map(); m.set(1, m); if (i % 100 == 0) look(); }"));
    assert(min_step_most < before + (2 << 20));
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

/* a source that is given away comes back once: when the last of its functions is gone, or at once if there is none or it is no program */
static void owned_source(void)
{
    static const struct { const char *text; bool kept, throws; } t[] = {
        { "globalThis.f = function (a) { return (function g() { return a + 1; })(); }; f(1); ", true, false },
        { "globalThis.f = function (a) { return a + 1; }", true, false }, /* it has no function that is in another */
        { "1 + 1", false, false },
        { "", false, false },
        { "function f( { ", false, true },
        { "(function () { throw 1; })()", false, true },
    };
    size_t i;

    for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        JSRuntime *rt = new_runtime();
        JSContext *ctx = JS_NewContext(rt);
        JSValue v, f, g = JS_GetGlobalObject(ctx);
        const char *str;
        char *own = strdup(t[i].text);
        int freed = 0;

        v = JS_EvalOwned(ctx, own, strlen(own), "a", JS_EVAL_TYPE_GLOBAL, free_owned, &freed);
        assert(JS_IsException(v) == t[i].throws);
        JS_FreeValue(ctx, v);
        JS_FreeValue(ctx, JS_GetException(ctx));
        if (t[i].kept) {
            assert(freed == 0);
            v = eval(ctx, "f(1) + f.toString() + eval('(function h() { return 5; })()')");
            str = JS_ToCString(ctx, v);
            assert(str && str[0] == '2' && !strncmp(str + 1, "function (a) {", 14) && str[strlen(str) - 1] == '5');
            JS_FreeCString(ctx, str);
            JS_FreeValue(ctx, v);
            f = JS_GetPropertyStr(ctx, g, "f");
            JS_SetPropertyStr(ctx, g, "f", JS_UNDEFINED);
            JS_RunGC(rt);
            assert(freed == 0);
            JS_FreeValue(ctx, f);
        }
        JS_FreeValue(ctx, g);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        assert(freed == 1);
    }
}

/* a packed file is given back when nothing of it is left to read, and the functions keep their names, those of their variables and those in
   their code */
static void owned_file_names(void)
{
    static const char source[] =
        "globalThis.made = (function outerName(argName) { let innerName = argName;"
        " return function closureName() { if (globalThis.trace) new Error().stack; if (innerName > 5) return lateName; let lateName = { propertyName: innerName }; return lateName; }; })(1)";
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue v = JS_Eval(ctx, source, strlen(source), "file", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    size_t len;
    int freed = 0;
    uint8_t *buf, *own;
    const char *str;

    assert(!JS_IsException(v));
    buf = JS_WriteObject(ctx, &len, v, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE | JS_WRITE_OBJ_PACK);
    assert(buf);
    JS_FreeValue(ctx, v);
    JS_FreeContext(ctx);
    own = malloc(len);
    memcpy(own, buf, len);
    ctx = JS_NewContext(rt);
    js_free(ctx, buf);
    v = JS_ReadObjectOwned(ctx, own, len, JS_READ_OBJ_BYTECODE | JS_READ_OBJ_LAZY, free_owned, &freed);
    assert(!JS_IsException(v));
    v = JS_EvalFunction(ctx, v);
    assert(!JS_IsException(v));
    JS_FreeValue(ctx, v);
    assert(freed == 0); /* closureName was not called */
    v = eval(ctx, "Object.keys(made())[0] + made().propertyName + made.name");
    JS_FreeValue(ctx, eval(ctx, "globalThis.trace = true; made()"));
    JS_RunGC(rt); /* the function around it goes */
    assert(freed == 1);
    str = JS_ToCString(ctx, v);
    assert(str && !strcmp(str, "propertyName1closureName"));
    JS_FreeCString(ctx, str);
    JS_FreeValue(ctx, v);
    v = eval(ctx, "for (var i = 0; i < 100; i++) made(); made.name + Object.keys(made())");
    str = JS_ToCString(ctx, v);
    assert(str && !strcmp(str, "closureNamepropertyName"));
    JS_FreeCString(ctx, str);
    JS_FreeValue(ctx, v);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    assert(freed == 1);
}

/* a file can be written without positions in every form */
static void bytecode_without_debug(void)
{
    static const int forms[] = { 0, JS_WRITE_OBJ_STRIP_SOURCE, JS_WRITE_OBJ_STRIP_SOURCE | JS_WRITE_OBJ_PACK };
    static const char source[] = "(function f(a) {\n return [1, 2].map(function g(x) {\n return x + a; }).join(); })(1)";
    size_t i;
    int lazy;

    for (i = 0; i < sizeof(forms) / sizeof(forms[0]) * 2; i++) {
        JSRuntime *rt = new_runtime();
        JSContext *ctx = JS_NewContext(rt);
        JSValue v = JS_Eval(ctx, source, strlen(source), "a", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
        const char *str;
        uint8_t *buf;
        size_t len;

        lazy = i % 2 ? JS_READ_OBJ_LAZY : 0;
        assert(!JS_IsException(v));
        buf = JS_WriteObject(ctx, &len, v, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_DEBUG | forms[i / 2]);
        assert(buf);
        JS_FreeValue(ctx, v);
        v = JS_ReadObject(ctx, buf, len, JS_READ_OBJ_BYTECODE | lazy);
        js_free(ctx, buf);
        assert(!JS_IsException(v));
        v = JS_EvalFunction(ctx, v);
        str = JS_ToCString(ctx, v);
        assert(str && !strcmp(str, "2,3"));
        JS_FreeCString(ctx, str);
        JS_FreeValue(ctx, v);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
}

static void lazy_function_bodies(void)
{
    static const char code[] =
        "class P { #s = 4; constructor(v) { this.v = v; } get val() { return this.v; } set val(x) { this.v = x; }"
        " get sec() { return this.#s; } get up() { return this.v + 1; } }"
        " function read(o, k) { return Reflect.get(o, k); }"
        " var p = new P(3), r = [];"
        " function rest(x, ...[a, b]) { return rest.length + a + b; } r.push(rest(0, 1, 2));"
        " function outer(list) { return list.map((c) => c + 1).join('-'); } r.push(outer([1, 2]));" /* outer makes a closure, the closure calls nothing */
        " for (var i = 0; i < 3; i++) { r.push(read(p, 'val'), p.val, p.sec, read(p, 'up')); p.val = i + 7; Reflect.set(p, 'val', p.v + 1); }"
        " r.push([10, 9, 1].sort((a, b) => a - b).join('-'), [2, 10, 9].sort((a, b) => b - a).join('-'), [5].sort((a, b) => a - b)[0]);"
        " r.join()";
    static const char want[] = "4,2-3,3,3,4,4,8,8,4,9,9,9,4,10,1-9-10,10-9-2,5";
    static const int forms[] = { 0, JS_WRITE_OBJ_STRIP_SOURCE, JS_WRITE_OBJ_STRIP_SOURCE | JS_WRITE_OBJ_PACK };
    static const int modes[] = { 0, JS_READ_OBJ_LAZY, JS_READ_OBJ_LAZY | JS_READ_OBJ_BORROW };
    size_t i, k;

    for (i = 0; i < sizeof(forms) / sizeof(forms[0]); i++) {
        JSRuntime *rt = new_runtime();
        JSContext *ctx = JS_NewContext(rt);
        uint8_t *buf;
        size_t len;
        JSValue v;
        int freed[4] = { 0 };

        v = JS_Eval(ctx, code, strlen(code), "a", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
        assert(!JS_IsException(v));
        buf = JS_WriteObject(ctx, &len, v, JS_WRITE_OBJ_BYTECODE | forms[i]);
        assert(buf);
        JS_FreeValue(ctx, v);
        for (k = 0; k < sizeof(modes) / sizeof(modes[0]); k++) {
            JSContext *ctx1 = JS_NewContext(rt);
            const char *str;

            v = JS_ReadObject(ctx1, buf, len, JS_READ_OBJ_BYTECODE | modes[k]);
            assert(!JS_IsException(v));
            v = JS_EvalFunction(ctx1, v);
            assert(!JS_IsException(v));
            str = JS_ToCString(ctx1, v);
            assert(str && !strcmp(str, want));
            JS_FreeCString(ctx1, str);
            JS_FreeValue(ctx1, v);
            JS_FreeContext(ctx1);
        }
        /* a buffer that is given away comes back once, when nothing reads from it any more */
        for (k = 0; k < 4; k++) {
            JSContext *ctx1 = JS_NewContext(rt);
            uint8_t *own = malloc(len);
            const char *str;

            memcpy(own, buf, len);
            if (k == 3)
                own[0] ^= 1; /* another version */
            v = JS_ReadObjectOwned(ctx1, own, len, JS_READ_OBJ_BYTECODE | (k ? JS_READ_OBJ_LAZY : 0), free_owned, &freed[k]);
            assert(JS_IsException(v) == (k == 3));
            assert(freed[k] == (k == 0 || k == 3));
            if (k == 1 || k == 0) {
                v = JS_EvalFunction(ctx1, v);
                str = JS_ToCString(ctx1, v);
                assert(str && !strcmp(str, want));
                JS_FreeCString(ctx1, str);
            }
            JS_FreeValue(ctx1, JS_GetException(ctx1));
            JS_FreeValue(ctx1, v);
            JS_FreeContext(ctx1);
        }
        js_free(ctx, buf);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        for (k = 0; k < 4; k++)
            assert(freed[k] == 1);
    }
}

/* A module that is read from bytecode has its variables, its imports and its exports, in each form of the file. */
/* Source is compiled and its functions are called with a memory limit that rises in steps: each call gives the right text or is out of
   memory, also for the functions that are compiled at their first call. */
static void lazy_functions_oom(void)
{
    static const char head[] =
        "(function () { 'use strict'; const k = 3; let v = 2;"
        " class A { #p = 5; f = () => this.#p + k; static s(x) { return { x, k, y: [x, k] }; } }"
        " function big(a, b = () => a + k, ...rest) { { let a = v; var h = () => a++ + v; } h(); const o = { a, k, m() { return h() + v; } };"
        " let t = 0; for (let i = 0; i < 3; i++) { let j = i; rest.push(() => i + j + v); } for (const r of rest) t += r(); return o.m() + b() + t; }"
        " function* gen(n = k) { while (n--) yield (() => n + v)(); }"
        " const own = function me(d) { return d ? me(d - 1) + v : 0; };"
        " function many(x) { let r = 0;",
        block[] = " try { if (x) r += k; } catch (e) { r++; }",
        tail[] = " return r; }"
        " return () => [many(1), new A().f(), JSON.stringify(A.s(2)), big(1), [...gen()].join(), own(3)].join('|'); })()";
    static const char want[] = "300|8|{\"x\":2,\"k\":3,\"y\":[2,3]}|23|4,3,2|6";
    char source[8192];
    int complete = 0, failed = 0;

    strcpy(source, head);
    for (int i = 0; i < 100; i++)
        strcat(source, block);
    strcat(source, tail);

    for (int during_call = 0; during_call < 2; during_call++) {
        for (size_t headroom = 0; headroom < 960 * 1024 && complete < 2 * (during_call + 1); headroom += 499 + headroom / 128) {
            JSRuntime *rt = JS_NewRuntime();
            JSContext *ctx = JS_NewContext(rt);
            JSValue func = JS_UNDEFINED, ret = JS_EXCEPTION;
            JSMemoryUsage stats;
            const char *str;

            if (during_call)
                func = JS_Eval(ctx, source, strlen(source), "<input>", JS_EVAL_TYPE_GLOBAL);
            JS_ComputeMemoryUsage(rt, &stats);
            JS_SetMemoryLimit(rt, (size_t)stats.malloc_size + headroom);
            if (!during_call)
                func = JS_Eval(ctx, source, strlen(source), "<input>", JS_EVAL_TYPE_GLOBAL);
            if (!JS_IsException(func))
                ret = JS_Call(ctx, func, JS_UNDEFINED, 0, NULL);
            JS_SetMemoryLimit(rt, 0);
            if (JS_IsException(ret)) {
                failed++;
                ret = JS_GetException(ctx);
                str = JS_ToCString(ctx, ret);
                /* the error itself needs memory: there can be none for its text, or for the object, and then it is null. */
                assert(str && (!strcmp(str, "InternalError: out of memory") || !strcmp(str, "InternalError") || !strcmp(str, "null")));
            } else {
                complete++;
                str = JS_ToCString(ctx, ret);
                assert(str && !strcmp(str, want));
            }
            JS_FreeCString(ctx, str);
            JS_FreeValue(ctx, ret);
            JS_FreeValue(ctx, func);
            JS_FreeContext(ctx);
            JS_FreeRuntime(rt);
        }
    }
    assert(complete == 4 && failed > 0);
}

static int grow_count, grow_fails; // the block whose growth fails, counted from 1

static void *one_growth_fails(void *opaque, void *ptr, size_t size)
{
    if (ptr && ++grow_count == grow_fails)
        return NULL;
    return realloc(ptr, size);
}

/* The list of a function's constants cannot grow for a function that was just parsed. The parse goes on to the end of the text around it, where the
   names are proven: a function that has no place in the list must not be looked for there. */
static void function_constants_oom(void)
{
    static const JSMallocFunctions mf = { countdown_calloc, countdown_malloc, countdown_free, one_growth_fails, NULL };
    static const char head[] = "(function () { let v = 1; const c = 2;", inner[] = "f(()=>v,function(){return c});", tail[] = "})";
    char source[sizeof(head) + 150 * (sizeof(inner) - 1) + sizeof(tail)];
    int mode;

    strcpy(source, head);
    for (int i = 0; i < 150; i++)
        strcat(source, inner);
    strcat(source, tail);
    for (mode = 0; mode < 2; mode++) {
        int failed = 0;

        for (grow_fails = 1;; grow_fails++) {
            grow_count = grow_fails; // none fails while the context is made
            JSRuntime *rt = JS_NewRuntime2(&mf, NULL);
            JS_SetCompileMode(rt, mode ? JS_COMPILE_OPTIMIZE : JS_COMPILE_FAST);
            JSContext *ctx = JS_NewContext(rt);
            JSValue func;
            bool done;

            grow_count = 0;
            func = JS_Eval(ctx, source, strlen(source), "<input>", JS_EVAL_TYPE_GLOBAL);
            done = grow_count < grow_fails;
            if (JS_IsException(func)) {
                assert(!done);
                failed++;
                JS_FreeValue(ctx, JS_GetException(ctx));
            } else {
                assert(JS_IsFunction(ctx, func));
            }
            JS_FreeValue(ctx, func);
            JS_FreeContext(ctx);
            JS_FreeRuntime(rt);
            if (done)
                break;
        }
        assert(failed > 0);
    }
}

static int block_count, block_fails; // the block of the system that is refused, counted from 1

static bool refuse_block(void)
{
    return ++block_count == block_fails;
}

static void *one_block_calloc(void *opaque, size_t count, size_t size)
{
    return refuse_block() ? NULL : calloc(count, size);
}

static void *one_block_malloc(void *opaque, size_t size)
{
    return refuse_block() ? NULL : malloc(size);
}

static void *one_block_realloc(void *opaque, void *ptr, size_t size)
{
    return ptr && refuse_block() ? NULL : realloc(ptr, size);
}

/* One block after the other is refused while a source with a direct eval is compiled and run: the table of the inline caches at a first call, the
   captured variables of an eval, code that grows. The run ends with the result or an error, and the engine can be used after it. */
static void eval_one_block_oom(void)
{
    static const JSMallocFunctions mf = { one_block_calloc, one_block_malloc, countdown_free, one_block_realloc, NULL };
    char *source = malloc(1 << 16), *p = source;
    int mode;

    p += sprintf(p, "(function () {");
    for (int i = 0; i < 150; i++)
        p += sprintf(p, " let v%d = %d;", i, i);
    p += sprintf(p, " function f(o) { with (o) { return eval('(function () { let s = 0;");
    for (int i = 0; i < 150; i++)
        p += sprintf(p, " s += v%d;", i);
    p += sprintf(p, " return s; })()'); } } let o = { a: 1 }, n = 0;");
    for (int i = 0; i < 100; i++)
        p += sprintf(p, " n += o.a; o.p%d = n;", i);
    p += sprintf(p, " return f(o) + n; })()");
    for (mode = 0; mode < 2; mode++) {
        int complete = 0, failed = 0;

        for (block_fails = 1;; block_fails++) {
            JSRuntime *rt;
            JSContext *ctx;
            JSValue ret;
            bool done;
            int32_t v = 0;

            block_count = INT_MIN / 2; // none is refused here
            rt = JS_NewRuntime2(&mf, NULL);
            JS_SetCompileMode(rt, mode ? JS_COMPILE_OPTIMIZE : JS_COMPILE_FAST);
            ctx = JS_NewContext(rt);
            JS_AddIntrinsicEval(ctx);
            block_count = 0;
            ret = JS_Eval(ctx, source, strlen(source), "<input>", JS_EVAL_TYPE_GLOBAL);
            done = block_count < block_fails;
            block_count = INT_MIN / 2;
            if (JS_IsException(ret)) {
                assert(!done);
                failed++;
                JS_FreeValue(ctx, JS_GetException(ctx));
            } else {
                complete++;
                assert(!JS_ToInt32(ctx, &v, ret) && v == 150 * 149 / 2 + 100);
            }
            JS_FreeValue(ctx, ret);
            ret = eval(ctx, "[1, 2].map((x) => x + 1).join()");
            assert(JS_IsString(ret));
            JS_FreeValue(ctx, ret);
            JS_FreeContext(ctx);
            JS_FreeRuntime(rt);
            if (done)
                break;
        }
        assert(complete > 0 && failed > 0);
    }
    free(source);
}

/* The same with a memory limit that rises in small steps, which refuses the small blocks too: while a loop is parsed, whose parts are moved and
   whose first label there may be no memory for, and while an eval finds the variables around it. */
static void eval_small_block_oom(void)
{
    static const char loop[] = "(function () { for (const i of [3]) return i; })()",
        names[] = "(function () { let a = 1, b = 2; return () => eval('(function () { return a + b; })()'); })()";
    int part;

    for (part = 0; part < 4; part++) {
        bool optimize = part & 1, only_call = part & 2;
        int complete = 0, failed = 0;

        for (size_t headroom = 0; headroom < 1024 * 1024 && complete < 4; headroom += 24) {
            JSRuntime *rt = JS_NewRuntime();
            JS_SetCompileMode(rt, optimize ? JS_COMPILE_OPTIMIZE : JS_COMPILE_FAST);
            JSContext *ctx = JS_NewContext(rt);
            JSMemoryUsage stats;
            JSValue func = only_call ? eval(ctx, names) : JS_UNDEFINED, ret;
            int32_t v = 0;

            JS_ComputeMemoryUsage(rt, &stats);
            JS_SetMemoryLimit(rt, (size_t)stats.malloc_size + headroom);
            ret = only_call ? JS_Call(ctx, func, JS_UNDEFINED, 0, NULL) : eval(ctx, loop);
            JS_SetMemoryLimit(rt, 0);
            if (JS_IsException(ret)) {
                failed++;
                JS_FreeValue(ctx, JS_GetException(ctx));
            } else {
                complete++;
                assert(!JS_ToInt32(ctx, &v, ret) && v == 3);
            }
            JS_FreeValue(ctx, ret);
            JS_FreeValue(ctx, func);
            JS_FreeContext(ctx);
            JS_FreeRuntime(rt);
        }
        assert(complete == 4 && failed > 0);
    }
}

static JSModuleDef *namespace_loader(JSContext *ctx, const char *name, void *opaque)
{
    const char *code = strcmp(name, "b") ? "export * as inner from 'b';" : "export let x = 1; export function f() { return x + 1; }";
    JSValue ret = JS_Eval(ctx, code, strlen(code), name, JS_EVAL_TYPE_MODULE|JS_EVAL_FLAG_COMPILE_ONLY);
    JSModuleDef *m;

    assert(!JS_IsException(ret));
    m = JS_VALUE_GET_PTR(ret);
    JS_FreeValue(ctx, ret);
    return m;
}

/* A builtin that is made at its first use finds no memory, with a limit that rises in small steps. That use fails; without the limit the next one
   makes it. All members, their attributes, names and results must then be those of an engine that never failed, also when only some of the members
   of one object were made. */
static void lazy_builtin_oom(void)
{
    static const char all[] =
        "globalThis.all = (o, args) => Object.getOwnPropertyNames(o).concat(Object.getOwnPropertySymbols(o)).map((k) => {"
        " const d = Object.getOwnPropertyDescriptor(o, k), v = d.value; let r = '';"
        " if (typeof v === 'function') { r = Object.getOwnPropertyNames(v) + ' ' + v.name + ' ' + v.length + ' ';"
        " if (k !== 'random') try { r += String(v(...args)); } catch (e) { r += e; } } else r = typeof v;"
        " return [String(k), d.writable, d.enumerable, d.configurable, typeof d.get, r].join(' '); }).join('\\n');"
        " globalThis.F = function F(a) {};",
        module[] = "import * as ns from 'a'; globalThis.ns = ns;";
    static const struct { const char *object, *name, *result; } tests[] = {
        { "globalThis", "Math", "all(Math, [2, 3])" },
        { "Math", "floor", "all(Math, [2, 3])" },
        { "Reflect", "has", "all(Reflect, [{ a: 1 }, 'a', []])" },
        { "globalThis", "JSON", "all(JSON, ['[1]'])" },
        { "F", "prototype", "F.prototype.constructor === F && all(F.prototype, []) + all(F, []) + (new F() instanceof F)" },
        { "Array.prototype", "concat", "all(Array.prototype, []).length + [4].concat([5]).join()" },
        { "Array", "fromAsync", "Object.getOwnPropertyNames(Array.fromAsync) + Array.fromAsync.name + (Array.fromAsync([1]) instanceof Promise)" },
        { "Iterator", "zip", "Object.getOwnPropertyNames(Iterator.zip) + Iterator.zip.name + [...Iterator.zip([[1, 2], [3, 4]])].join('|')" },
        { "ns", "inner", "Object.getOwnPropertyNames(ns.inner) + ns.inner.x + ns.inner.f() + (ns.inner === ns.inner) + Object.keys(ns)" },
    };

    for (size_t i = 0; i < countof(tests); i++) {
        char *want = NULL;
        int complete = 0, failed = 0;

        for (int headroom = -1; complete < 3; headroom += headroom < 0 ? 1 : 16) {
            JSRuntime *rt = JS_NewRuntime();
            JSContext *ctx;
            JSMemoryUsage stats;
            JSValue object, ret;
            JSAtom name;
            const char *str;

            JS_SetModuleLoaderFunc(rt, NULL, namespace_loader, NULL);
            ctx = JS_NewContext(rt);
            JS_FreeValue(ctx, eval(ctx, all));
            ret = JS_Eval(ctx, module, strlen(module), "m", JS_EVAL_TYPE_MODULE);
            assert(!JS_IsException(ret));
            JS_FreeValue(ctx, ret);
            object = eval(ctx, tests[i].object);
            assert(JS_IsObject(object));
            name = JS_NewAtom(ctx, tests[i].name);
            if (headroom >= 0) {
                JS_ComputeMemoryUsage(rt, &stats);
                JS_SetMemoryLimit(rt, (size_t)stats.malloc_size + headroom);
                ret = JS_GetProperty(ctx, object, name);
                JS_SetMemoryLimit(rt, 0);
                if (JS_IsException(ret)) {
                    failed++;
                    JS_FreeValue(ctx, JS_GetException(ctx));
                } else {
                    complete++;
                }
                JS_FreeValue(ctx, ret);
                ret = JS_GetProperty(ctx, object, name);
                assert(!JS_IsException(ret) && !JS_IsUndefined(ret));
                JS_FreeValue(ctx, ret);
            }
            ret = eval(ctx, tests[i].result);
            str = JS_ToCString(ctx, ret);
            assert(str && !JS_IsException(ret));
            if (headroom < 0)
                want = strdup(str);
            else
                assert(!strcmp(str, want));
            JS_FreeCString(ctx, str);
            JS_FreeValue(ctx, ret);
            JS_FreeValue(ctx, object);
            JS_FreeAtom(ctx, name);
            JS_FreeContext(ctx);
            JS_FreeRuntime(rt);
        }
        assert(failed > 0);
        free(want);
    }
}

/* The names of the keys that JSON.parse read are gone with the objects, also those that its shape cache held. */
static void json_parse_names(void)
{
    static const char code[] =
        "for (let i = 0; i < 300; i++) { const t = `[{\"first${i}\":1,\"second${i}\":{\"inner${i}\":2}},{\"first${i}\":3}]`; JSON.parse(t); JSON.parse(t, (k, v) => v); }";
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSMemoryUsage before, after;

    JS_FreeValue(ctx, eval(ctx, "for (let i = 0; i < 3; i++) JSON.parse('[{\"a\":1}]', (k, v) => v);"));
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &before);
    JS_FreeValue(ctx, eval(ctx, code));
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &after);
    assert(after.atom_count < before.atom_count + 50);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static char *memory_module_name(JSContext *ctx, const char *base, const char *name, void *opaque)
{
    return js_strdup(ctx, name);
}

static JSModuleDef *memory_module_loader(JSContext *ctx, const char *name, void *opaque)
{
    static const struct { const char *name, *code; } modules[] = {
        { "leaf", "export let x = 1; export function f() { return x + 1; } export default class { static s = 3; }" },
        { "star", "export * from 'leaf'; export * as ns from 'leaf'; import { x } from 'leaf'; export let sum = x + 1;" },
        { "late", "import { sum } from 'star'; export const v = await Promise.resolve(sum * 10);" },
        { "twice", "import { v } from 'late'; import { v as w } from 'later'; export { v as default }; export const both = v + w;" },
        { "later", "import { v as u } from 'late'; await 0; export const v = u + 1;" },
    };

    for (size_t i = 0; i < countof(modules); i++) {
        if (!strcmp(name, modules[i].name)) {
            JSValue ret = JS_Eval(ctx, modules[i].code, strlen(modules[i].code), name, JS_EVAL_TYPE_MODULE|JS_EVAL_FLAG_COMPILE_ONLY);
            JSModuleDef *m;

            if (JS_IsException(ret))
                return NULL;
            m = JS_VALUE_GET_PTR(ret);
            JS_FreeValue(ctx, ret);
            return m;
        }
    }
    JS_ThrowReferenceError(ctx, "no module %s", name);
    return NULL;
}

/* The text of the error: what is allowed without memory is the error of missing memory, null when that error could not be made, and the stack
   that could not grow. */
static bool is_memory_error(JSContext *ctx, JSValue error)
{
    const char *str;
    bool ret;

    if (JS_IsNull(error))
        return true;
    JS_SetMemoryLimit(JS_GetRuntime(ctx), 0);
    str = JS_ToCString(ctx, error);
    ret = str && (!strcmp(str, "InternalError: out of memory") || !strcmp(str, "InternalError") ||
                  !strcmp(str, "RangeError: Maximum call stack size exceeded"));
    if (!ret)
        fprintf(stderr, "unexpected error without memory: %s\n", str ? str : "?");
    JS_FreeCString(ctx, str);
    return ret;
}

/* Runs the program and its jobs. Returns its result, which may be that of a promise, or JS_EXCEPTION with the error in *error. */
static JSValue run_with_jobs(JSContext *ctx, const char *code, JSValue *error)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    JSContext *job_ctx;
    JSValue ret = JS_Eval(ctx, code, strlen(code), "test.js", JS_EVAL_TYPE_GLOBAL), value;
    int r;

    *error = JS_UNDEFINED;
    if (JS_IsException(ret))
        *error = JS_GetException(ctx);
    while ((r = JS_ExecutePendingJob(rt, &job_ctx)) != 0) {
        if (r < 0) {
            value = JS_GetException(job_ctx);
            if (JS_IsUndefined(*error))
                *error = value;
            else
                JS_FreeValue(ctx, value);
        }
    }
    if (JS_IsUndefined(*error) && JS_PromiseState(ctx, ret) != JS_PROMISE_NOT_A_PROMISE) {
        value = JS_PromiseResult(ctx, ret);
        if (JS_PromiseState(ctx, ret) == JS_PROMISE_PENDING) {
            fprintf(stderr, "a promise waits for ever: %.60s\n", code);
            abort();
        }
        if (JS_PromiseState(ctx, ret) == JS_PROMISE_REJECTED) {
            *error = value;
        } else {
            JS_FreeValue(ctx, ret);
            ret = value;
        }
    }
    if (JS_IsUndefined(*error))
        return ret;
    JS_FreeValue(ctx, ret);
    return JS_EXCEPTION;
}

/* A program runs with a memory limit that rises in small steps, which refuses each of its allocations at some step. It gives the right result or the
   error of missing memory; when the limit is gone, the same program gives the right result, and nothing is left when the runtime is freed. */
static void memory_comes_back(void)
{
    static const char *const programs[] = {
        /* the parser: patterns, labels, templates, a class with everything */
        "(() => { const { a, b: { c = 2 } = {}, ...r } = { a: 1, d: 3 }; let [x, , y = 5, ...z] = [1, 2, undefined, 4]; const t = (s, ...v) => s.raw + v;"
        " outer: for (const i of [1, 2]) for (let j = 0;; j++) { if (j > i) continue outer; x += j; } return [a, c, r.d, x, y, z, t`p${a}q`].join(); })()",
        "(() => { class A { #p = 3; static s = 4; static { this.t = this.s + 1; } get g() { return this.#p; } set g(v) { this.#p = v; } #m() { return this.#p; }"
        " m() { return this.#m() + (#p in this); } ['c' + 1]() { return 6; } } class B extends A { constructor() { super(); this.g = 9; } m() { return super.m() + 1; } }"
        " const b = new B(); return [b.g, b.m(), B.s, B.t, b.c1()].join(); })()",
        /* names of functions around, a direct eval, a call that compiles */
        "(() => { let s = 0; function f(n, g = () => n) { { let k = n; const h = () => k + s; s += h(); } return eval('n + s + g()'); } for (let i = 0; i < 3; i++) f(i); return s + f(4); })()",
        /* generators, a finally, an iterator that is closed */
        "(() => { let log = ''; function* g(n) { try { yield* [n, n + 1]; yield 5; } finally { log += 'f'; } } for (const v of g(1)) { log += v; if (v > 1) break; } return log + [...g(3)]; })()",
        /* promises and async functions */
        "(async () => { const log = []; const p = await Promise.all([1, Promise.resolve(2), { then(r) { r(3); } }]);"
        " for (const v of await Promise.allSettled([Promise.reject(4), 5])) log.push(v.status); log.push(await Promise.any([Promise.reject(1), 6]));"
        " async function* ag() { yield 7; yield 8; } for await (const v of ag()) log.push(v); await Promise.resolve().finally(() => log.push('f')); return p + '|' + log; })()",
        "(async () => { const l = []; for await (const v of [Promise.resolve(1), 2]) l.push(v); return l + '|' + await Array.fromAsync([3, 4]) + '|' + [...Iterator.zip([[1, 2], [3, 4]])]; })()",
        /* modules */
        "import('twice').then(async (m) => { const s = await import('star'); return [m.default, m.both, s.ns.f(), s.sum, Object.keys(s), s.ns.default.s].join(); })",
        /* a function that waits for its first call and has the `arguments` of a sloppy function, for-in over inherited keys */
        "(() => { const r = []; function f(a, b) { arguments[0] = 9; const q = arguments; (() => a + b)(); a = 5; return q; } r.push(f(1, 2)[0], f(3).length);"
        " for (const k in { a: 1, __proto__: { b: 2, c: 3 } }) r.push(k); const b = f.bind(null, 1); r.push(b.name, b.length); return r.join(); })()",
        /* regular expressions, names in other scripts, weak references, descriptors */
        "(() => { const r = [/(?<year>\\d+)-[\\w\\u00e9]/u.exec('12-\\u00e9').groups.year, new RegExp('[^a-c\\\\s]+(x)?', 'gi').exec('abXY ')[0], 'a1b22'.replace(/\\d+/g, (d) => d * 2), '\\u00c5\\u0301'.normalize('NFD').length];"
        " const keys = Array.from({ length: 20 }, () => ({})), w = new WeakMap(keys.map((k, i) => [k, i])); r.push(w.get(keys[19]), new WeakRef(keys[3]).deref() === keys[3], new Map(keys.map((k) => [k, 1])).size);"
        " r.push(Object.keys(new Proxy({}, { defineProperty: (t, k, d) => Reflect.defineProperty(t, k, d) , ownKeys: () => ['p'], getOwnPropertyDescriptor: () => ({ value: 1, enumerable: true, configurable: true }) })).join());"
        " const { proxy, revoke } = Proxy.revocable({ v: 1 }, {}); r.push(proxy.v, typeof revoke, new Error('m', { cause: 7 }).cause, new AggregateError([1], 'n').errors.length); return r.join(); })()",
        /* JSON with shapes that repeat and change */
        "(() => JSON.stringify(JSON.parse('[{\"a\":1,\"b\":{\"c\":2}},{\"a\":3,\"b\":{\"d\":4}},{\"e\":5}]')) + JSON.parse('{\"x\":[1,{\"y\":null}]}', (k, v) => v === 1 ? 2 : v).x[0])()",
        /* errors, a property list, an array that shrinks */
        "(() => { const r = []; try { null.x; } catch (e) { if (e === null) throw e; r.push(e.message); } r.push(JSON.stringify({ a: [1, { b: 2 }], c: 3 }, ['a', 'b'], 1));"
        " const a = Array.from({ length: 40 }, (_, i) => i); a[100] = 1; a.length = 5; delete a[2]; r.push(a.filter((x) => x & 1), Math.max(...a.slice(3)), Object.keys(Reflect).length); return r.join(); })()",
    };
    static const int modes[] = { JS_COMPILE_FAST, JS_COMPILE_OPTIMIZE };

    for (size_t i = 0; i < countof(programs) * countof(modes); i++) {
        const char *code = programs[i / countof(modes)];
        char *want = NULL;
        int complete = 0, failed = 0;

        for (int headroom = -1; complete < 3; headroom += headroom < 0 ? 1 : 64 + headroom / 40) {
            JSRuntime *rt = JS_NewRuntime();
            JSContext *ctx;
            JSMemoryUsage stats;
            JSValue ret, error;
            const char *str;

            JS_SetCompileMode(rt, modes[i % countof(modes)]);
            JS_SetModuleLoaderFunc(rt, memory_module_name, memory_module_loader, NULL);
            ctx = JS_NewContext(rt);
            for (int pass = headroom < 0; pass < 2; pass++) {
                if (pass == 0) {
                    JS_ComputeMemoryUsage(rt, &stats);
                    JS_SetMemoryLimit(rt, (size_t)stats.malloc_size + headroom);
                }
                ret = run_with_jobs(ctx, code, &error);
                JS_SetMemoryLimit(rt, 0);
                if (JS_IsException(ret)) {
                    assert(pass == 0 && is_memory_error(ctx, error));
                    failed++;
                } else {
                    complete += pass == 0;
                    str = JS_ToCString(ctx, ret);
                    assert(str);
                    if (headroom < 0)
                        want = strdup(str);
                    else
                        assert(!strcmp(str, want));
                    JS_FreeCString(ctx, str);
                }
                JS_FreeValue(ctx, error);
                JS_FreeValue(ctx, ret);
                /* a module that failed while it ran stays failed, as the language asks for: a new context loads it again */
                if (pass == 0 && strstr(code, "import(")) {
                    JS_FreeContext(ctx);
                    ctx = JS_NewContext(rt);
                }
            }
            JS_FreeContext(ctx);
            JS_FreeRuntime(rt);
        }
        assert(failed > 0);
        free(want);
    }
}

static void module_from_bytecode(void)
{
    static const char code[] =
        "import { f } from 'b'; import * as all from 'b'; export let n = 1; export function inc() { n++; return typeof f; }"
        " export default class A { get v() { return n; } }; globalThis.r = [inc(), n, new A().v, all.f === f].join();";
    static const int forms[] = { 0, JS_WRITE_OBJ_STRIP_SOURCE, JS_WRITE_OBJ_STRIP_SOURCE | JS_WRITE_OBJ_PACK };
    size_t i;

    for (i = 0; i < sizeof(forms) / sizeof(forms[0]); i++) {
        JSRuntime *rt = new_runtime();
        JSContext *ctx = JS_NewContext(rt);
        JSContext *ctx1;
        uint8_t *buf;
        size_t len;
        JSValue v, global;
        const char *str;

        JS_SetModuleLoaderFunc(rt, NULL, loader, NULL);
        v = JS_Eval(ctx, code, strlen(code), "a", JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        assert(!JS_IsException(v));
        buf = JS_WriteObject(ctx, &len, v, JS_WRITE_OBJ_BYTECODE | forms[i]);
        assert(buf);
        JS_FreeValue(ctx, v);
        JS_FreeContext(ctx);
        while (JS_ExecutePendingJob(rt, &ctx1) > 0)
            continue;

        ctx = JS_NewContext(rt);
        v = JS_ReadObject(ctx, buf, len, JS_READ_OBJ_BYTECODE);
        assert(!JS_IsException(v));
        v = JS_EvalFunction(ctx, v);
        assert(!JS_IsException(v));
        JS_FreeValue(ctx, v);
        while (JS_ExecutePendingJob(rt, &ctx1) > 0)
            continue;
        global = JS_GetGlobalObject(ctx);
        v = JS_GetPropertyStr(ctx, global, "r");
        str = JS_ToCString(ctx, v);
        assert(str && !strcmp(str, "function,2,2,true"));
        JS_FreeCString(ctx, str);
        JS_FreeValue(ctx, v);
        JS_FreeValue(ctx, global);
        js_free(ctx, buf);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
}

#if JS_HAVE_THREADS
/* objects that live for a while among cyclic garbage: the heap is collected in young collections, several at the same time */
static void collect_young_objects(void *opaque)
{
    static const char code[] =
"let keep = [], n = 0; \
for (let i = 0; i < 20000; i++) \
    keep.push({ i, o: { i } }); \
for (let i = 0; i < 400000; i++) { \
    const a = { i }, b = { a }; \
    a.b = b; \
    if (i % 40 === 0) \
        keep.push(a); \
    if (keep.length > 25000) \
        keep = keep.slice(10000); \
    for (let k = 0; k < 10; k++) \
        n = (n + k * i) | 0; \
} \
keep.every(o => o.b === undefined || o.b.a === o)";
    JSRuntime *rt = new_runtime();
    JSContext *ctx;
    JSValue ret;

    assert(JS_SetNursery(rt, opaque != NULL) == 0);
    ctx = JS_NewContext(rt);
    ret = eval(ctx, code);
    assert(JS_IsBool(ret));
    assert(JS_VALUE_GET_BOOL(ret));
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

/* One of them has a nursery; the other two keep their young objects in the heap. */
static void collect_on_threads(void)
{
    js_thread_t threads[3];
    size_t i;

    for (i = 0; i < countof(threads); i++)
        assert(js_thread_create(&threads[i], collect_young_objects, i == 0 ? threads : NULL, 0) == 0);
    for (i = 0; i < countof(threads); i++)
        assert(js_thread_join(threads[i]) == 0);
}
#endif

/* Makes `n` rounds of small objects of every kind that has a place in the nursery. Some of each round stay, and all that is kept is looked at. */
static const char nursery_code[] =
"const kept = []; \
class P { constructor(a, b) { this.a = a; this.b = b } sum() { return this.a + this.b } } \
function bump() { this.a++ } \
function make(i) { \
    let count = i; \
    const o = { i, p: new P(i, 1), list: [i, i + 1, i + 2], next: () => ++count }; \
    o.bound = bump.bind(o.p); \
    o.long = Array.from({ length: 20 }, (_, k) => ({ k })); \
    o.m = /(\\d+)-(\\d+)/.exec(i + '-' + (i + 1)); \
    o.grown = {}; \
    for (let k = 0; k < i % 7; k++) \
        o.grown['x' + k] = [k]; \
    return o; \
} \
function good(o) { \
    const i = o.i, a = o.p.a, c = o.next(); \
    o.bound(); \
    let g = 0; \
    for (const k in o.grown) \
        g += o.grown[k][0]; \
    return o.p.sum() === a + 2 && c > i && o.next() === c + 1 && o.list[2] === i + 2 && o.long[19].k === 19 && \
        o.m[1] === String(i) && o.m[2] === String(i + 1) && g === (i % 7) * (i % 7 - 1) / 2; \
} \
function rounds(n) { \
    let ok = true; \
    for (let i = 0; i < n; i++) { \
        const o = make(i); \
        ok = ok && good(o); \
        if (i % 16 === 0) \
            kept[(i >> 4) % 300] = o; \
    } \
    return ok && kept.every(good); \
}";

static void nursery_rounds(JSContext *ctx, int n)
{
    char call[64];
    JSValue ret;

    snprintf(call, sizeof(call), "rounds(%d)", n);
    ret = eval(ctx, call);
    assert(JS_IsBool(ret));
    assert(JS_VALUE_GET_BOOL(ret));
}

static JSContext *new_nursery_program(int nursery)
{
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx;
    JSValue ret;

    if (nursery >= 0)
        assert(JS_SetNursery(rt, nursery) == 0);
    ctx = JS_NewContext(rt);
    ret = eval(ctx, nursery_code);
    assert(!JS_IsException(ret));
    JS_FreeValue(ctx, ret);
    return ctx;
}

static void free_nursery_program(JSContext *ctx)
{
    JSRuntime *rt = JS_GetRuntime(ctx);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void *counted_malloc(void *opaque, size_t size)
{
    size_t *b = malloc(size + 16);

    if (!b)
        return NULL;
    *b = size;
    *(size_t *)opaque += size;
    return b + 16 / sizeof(*b);
}

static void *counted_calloc(void *opaque, size_t count, size_t size)
{
    void *b = counted_malloc(opaque, count * size);

    return b ? memset(b, 0, count * size) : NULL;
}

static void counted_free(void *opaque, void *ptr)
{
    size_t *b = ptr;

    if (!b)
        return;
    b -= 16 / sizeof(*b);
    *(size_t *)opaque -= *b;
    free(b);
}

static void *counted_realloc(void *opaque, void *ptr, size_t size)
{
    void *b = counted_malloc(opaque, size);

    if (b && ptr) {
        size_t old = ((size_t *)ptr)[-(int)(16 / sizeof(size_t))];

        memcpy(b, ptr, old < size ? old : size);
        counted_free(opaque, ptr);
    }
    return b;
}

/* The memory for a nursery is taken with the first context: a runtime without one never has it. */
static void nursery_waits(void)
{
    static const JSMallocFunctions mf = { counted_calloc, counted_malloc, counted_free, counted_realloc, NULL };
    size_t used = 0, before;
    JSRuntime *rt = JS_NewRuntime2(&mf, &used);

    before = used;
    assert(JS_SetNursery(rt, false) == 0);
    assert(used == before);
    JS_FreeContext(JS_NewContext(rt));
    JS_FreeRuntime(rt);
    assert(used == 0);
}

/* A runtime does without a nursery when told so before its first context, and does the same then. */
static void nursery_switch(void)
{
    JSContext *a = new_nursery_program(0), *b = new_nursery_program(1);
    JSRuntime *rt;

    assert(JS_SetNursery(JS_GetRuntime(a), true) == -1);
    assert(JS_SetNursery(JS_GetRuntime(b), false) == -1);
    nursery_rounds(a, 3000);
    nursery_rounds(b, 3000);
    free_nursery_program(a);
    nursery_rounds(b, 3000);
    free_nursery_program(b);

    rt = JS_NewRuntime();
    assert(JS_SetNursery(rt, false) == 0);
    assert(JS_SetNursery(rt, false) == 0);
    assert(JS_SetNursery(rt, true) == 0);
    a = JS_NewContext(rt);
    b = JS_NewContext(rt);
    JS_FreeContext(b);
    JS_FreeContext(a);
    JS_FreeRuntime(rt);
}

/* Compiled code reads a field of an object that it has not made yet, in a runtime without a nursery. */
static void own_field_without_nursery(void)
{
    static const char code[] =
        "class P { constructor(a, b) { this.a = a; this.b = b } }"
        "function who() { return this }"
        "function make(i) { const o = { p: new P(i, 1), list: [i, i + 1], more: [i] }; o.bound = who.bind(o.p); return o }"
        "let bad = 0; for (let i = 0; i < 20000; i++) { const o = make(i); if (o.bound() !== o.p) bad++ } bad === 0";
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx;
    JSValue ret;

    assert(JS_SetNursery(rt, false) == 0);
    ctx = JS_NewContext(rt);
    ret = eval(ctx, code);
    assert(JS_IsBool(ret) && JS_VALUE_GET_BOOL(ret));
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

/* An object that compiled code makes without fields goes when nothing names it, in a runtime without a nursery as well. */
static void empty_objects_without_nursery(void)
{
    static const char code[] = "for (let i = 0; i < 50000; i++) { const o = {}; o.a = i; o.b = i }";
    JSRuntime *rt = JS_NewRuntime();
    JSMemoryUsage before, after;
    JSContext *ctx;

    assert(JS_SetNursery(rt, false) == 0);
    ctx = JS_NewContext(rt);
    JS_FreeValue(ctx, eval(ctx, "1"));
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &before);
    JS_FreeValue(ctx, eval(ctx, code));
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &after);
    assert(after.obj_count < before.obj_count + 1000);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

/* Two runtimes in turn on one thread: each has its own cells, and the one that ends takes none of the other's. */
static void nursery_in_turn(void)
{
    JSContext *a = new_nursery_program(-1), *b;
    int i;

    for (i = 0; i < 6; i++) {
        b = new_nursery_program(-1);
        nursery_rounds(a, 700);
        nursery_rounds(b, 1500);
        nursery_rounds(a, 700);
        if (i & 1)
            JS_RunGC(JS_GetRuntime(a));
        free_nursery_program(b);
        nursery_rounds(a, 700);
    }
    free_nursery_program(a);
}

/* The runtime that was there first ends, and a new one takes the chunks it gave back, while the second one goes on. */
static void nursery_first_ends(void)
{
    JSContext *a = new_nursery_program(-1), *b;
    int i;

    for (i = 0; i < 6; i++) {
        b = new_nursery_program(-1);
        nursery_rounds(a, 900);
        nursery_rounds(b, 900);
        free_nursery_program(a);
        nursery_rounds(b, 900);
        a = b;
    }
    free_nursery_program(a);
}

#if JS_HAVE_THREADS
/* runtimes that begin and end while those of the other threads work */
static void nursery_thread(void *opaque)
{
    int k = *(int *)opaque, i;

    for (i = 0; i < 6; i++) {
        JSContext *ctx = new_nursery_program(-1);

        nursery_rounds(ctx, 300 + 900 * ((i + k) % 4));
        free_nursery_program(ctx);
    }
}

static void nursery_moved_thread(void *opaque)
{
    JSContext *ctx = opaque;

    JS_UpdateStackTop(JS_GetRuntime(ctx));
    nursery_rounds(ctx, 2000);
}

/* two threads: the first runtime ends while the second one makes objects */
static void nursery_first_ends_on_threads(void)
{
    js_thread_t other;
    int i;

    for (i = 0; i < 6; i++) {
        JSContext *a = new_nursery_program(-1), *b = new_nursery_program(-1);

        nursery_rounds(a, 900);
        assert(js_thread_create(&other, nursery_moved_thread, b, 0) == 0);
        nursery_rounds(a, 300 * i);
        free_nursery_program(a);
        assert(js_thread_join(other) == 0);
        JS_UpdateStackTop(JS_GetRuntime(b));
        nursery_rounds(b, 900);
        free_nursery_program(b);
    }
}

static void nursery_on_threads(void)
{
    js_thread_t threads[4], other;
    int k[4], i;
    JSContext *ctx = new_nursery_program(-1);

    for (i = 0; i < 4; i++) {
        k[i] = i;
        assert(js_thread_create(&threads[i], nursery_thread, &k[i], 0) == 0);
    }
    /* this one goes from thread to thread meanwhile */
    for (i = 0; i < 3; i++) {
        nursery_rounds(ctx, 1000);
        assert(js_thread_create(&other, nursery_moved_thread, ctx, 0) == 0);
        assert(js_thread_join(other) == 0);
        JS_UpdateStackTop(JS_GetRuntime(ctx));
    }
    for (i = 0; i < 4; i++)
        assert(js_thread_join(threads[i]) == 0);
    nursery_rounds(ctx, 1000);
    free_nursery_program(ctx);
}
#endif

#if JS_ENABLE_DEBUGGER
static int debug_stops, debug_lost, debug_args;

/* Evaluates in every frame, and reads the position of each before and after. */
static int debug_eval_in_frames(JSContext *ctx, JSAtom filename, JSAtom funcname, int line, int col, int flags, void *opaque)
{
    static bool inside; /* what is evaluated has stops, too */
    int level, depth = JS_GetStackDepth(ctx);

    if (inside)
        return 0;
    inside = true;
    debug_stops++;
    for (level = 0; level < depth; level++) {
        JSDebugFrameInfo before, after;
        JSDebugLocalVar *vars;
        JSValue v;
        int i, count;

        assert(0 == JS_GetFrameInfoAtLevel(ctx, level, &before));
        if (before.is_native)
            continue;
        v = JS_EvalInStackFrame(ctx, level, "1 + 1", 5, "<watch>");
        assert(JS_IsNumber(v));
        JS_FreeValue(ctx, v);
        /* an argument, read, evaluated and set, in functions of all kinds */
        assert(0 == JS_GetLocalVariablesAtLevel(ctx, level, &vars, &count));
        for (i = 0; i < count; i++) {
            if (!strcmp(vars[i].name, "n") && vars[i].is_arg) {
                debug_args++;
                v = JS_EvalInStackFrame(ctx, level, "n", 1, "<watch>");
                assert(JS_IsStrictEqual(ctx, v, vars[i].value));
                assert(0 == JS_SetVariableAtLevel(ctx, level, "n", v));
            }
        }
        JS_FreeLocalVariables(ctx, vars, count);
        assert(depth == JS_GetStackDepth(ctx));
        assert(0 == JS_GetFrameInfoAtLevel(ctx, level, &after));
        debug_lost += before.line < 1 || after.line != before.line || after.col != before.col;
    }
    inside = false;
    return 0;
}

/* A frame goes on as before after an evaluation in it: also what calls and returns after it did. */
static void debugger_eval_in_frame(void)
{
    static const char code[] =
        "function leaf(n) { let k = n; debugger; return k; }\n"
        "function outer(n) { let s = 0; for (let i = 0; i < 3; i++) s += leaf(i); debugger; return s + n; }\n"
        "async function later(n) { debugger; await null; debugger; return outer(n); }\n"
        "function* gen(n) { debugger; yield outer(n); debugger; yield leaf(n); }\n"
        "var total = 0, text = [3, 1, 2].sort((a, b) => { debugger; return a - b; }).join();\n"
        "for (const v of gen(1)) total += v;\n"
        "later(10).then((v) => { debugger; total += v; });\n"
        "total += outer(100);\n";
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt), *job;
    JSValue v;
    int n;

    debug_stops = debug_lost = debug_args = 0;
    JS_SetDebugTraceHandler(ctx, debug_eval_in_frames, NULL);
    v = JS_Eval(ctx, code, sizeof(code) - 1, "<input>", JS_EVAL_TYPE_GLOBAL);
    assert(!JS_IsException(v));
    JS_FreeValue(ctx, v);
    while (JS_ExecutePendingJob(rt, &job) > 0)
        ;
    v = JS_Eval(ctx, "total === 121 && text === '1,2,3'", 33, "<input>", JS_EVAL_TYPE_GLOBAL);
    assert(JS_IsBool(v));
    assert(JS_VALUE_GET_BOOL(v));
    n = debug_stops;
    assert(n > 20);
    assert(debug_lost == 0);
    assert(debug_args > 20);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}
#endif

/* Runs `test` for each of the parts of its work, side by side where processes can be: thousands of runtimes take minutes with an address checker. */
#define PARTS 4
static void in_parts(void (*test)(int part))
{
    int i;
#if defined(__linux__) || defined(__APPLE__)
    pid_t child[PARTS];
    int status;

    fflush(NULL);
    for (i = 0; i < PARTS; i++) {
        child[i] = fork();
        assert(child[i] >= 0);
        if (child[i] == 0) {
            test(i);
            exit(0);
        }
    }
    for (i = 0; i < PARTS; i++) {
        pid_t r;

        do
            r = waitpid(child[i], &status, 0);
        while (r < 0 && errno == EINTR);
        assert(r == child[i] && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }
#else
    for (i = 0; i < PARTS; i++)
        test(i);
#endif
}

static long alloc_count, alloc_fail_at;

static bool alloc_fails(void)
{
    return alloc_fail_at && ++alloc_count == alloc_fail_at;
}

static void *failing_calloc(void *opaque, size_t count, size_t size)
{
    return alloc_fails() ? NULL : calloc(count, size);
}

static void *failing_malloc(void *opaque, size_t size)
{
    return alloc_fails() ? NULL : malloc(size);
}

static void failing_free(void *opaque, void *ptr)
{
    free(ptr);
}

static void *failing_realloc(void *opaque, void *ptr, size_t size)
{
    return alloc_fails() ? NULL : realloc(ptr, size);
}

/* An allocation that fails while a program is parsed is no syntax error, and what was made of the code is not written to. */
static void parse_out_of_memory(int part)
{
    static const JSMallocFunctions mf = { failing_calloc, failing_malloc, failing_free, failing_realloc, NULL };
    static const char warm[] = "(function () { return [1, 2].map((x) => { switch (x) { case 1: return `${x}`; default: return { x, y: [x] }; } }); })()";
    static const char tail[] =
        "class A { #n = 1; #m() { return this.#n + 1; } get() { return this.#m(); } } "
        "function pick(k) { let r = 0; for (let i = 0; i < 3; i++) { switch (k) { case 1: r += 1; break; default: r += 5; case 2: r += 2; } } return r; } "
        "return new A().get() * 1000 + pick(1) * 100 + pick(7) + pick(2); })({})";
    char code[8192];
    int k, len, pad;
    bool failed;
    long n, runs = 0;

    /* a buffer that grows is what fails, so the code before moves that along */
    for (pad = part; pad < 48; pad += PARTS) {
        len = snprintf(code, sizeof(code), "(function (p) { ");
        for (k = 0; k < pad * 3; k++)
            len += snprintf(code + len, sizeof(code) - len, "p.a = p; ");
        len += snprintf(code + len, sizeof(code) - len, "%s", tail);
        for (n = 1, failed = true; failed; n++) {
            JSRuntime *rt = JS_NewRuntime2(&mf, NULL);
            JSContext *ctx = JS_NewContext(rt);
            JSValue v;

            /* the list of values to free has its size then: the engine aborts when that cannot grow */
            for (k = 0; k < 2; k++) {
                v = JS_Eval(ctx, warm, sizeof(warm) - 1, "<input>", 0);
                assert(!JS_IsException(v));
                JS_FreeValue(ctx, v);
            }
            alloc_count = 0;
            alloc_fail_at = n;
            v = JS_Eval(ctx, code, len, "<input>", 0);
            failed = alloc_count >= n;
            alloc_fail_at = 0;
            if (JS_IsException(v)) {
                JSValue e = JS_GetException(ctx);
                const char *str = JS_ToCString(ctx, e);
                /* the error itself may not have been made */
                assert(!str || !strstr(str, "SyntaxError"));
                JS_FreeCString(ctx, str);
                JS_FreeValue(ctx, e);
            }
            JS_FreeValue(ctx, v);
            JS_FreeContext(ctx);
            JS_FreeRuntime(rt);
            runs++;
        }
    }
    assert(runs > 100);
}

/* `this` and the home object are variables that a function gets when its names are resolved. If the table cannot grow then, there is no program,
   not one without them. */
static void resolve_out_of_memory(int part)
{
    static const JSMallocFunctions mf = { failing_calloc, failing_malloc, failing_free, failing_realloc, NULL };
    char code[4096];
    int k, len, vars;
    bool failed;
    long n;

    for (vars = part; vars < 100; vars += PARTS) {
        len = snprintf(code, sizeof(code), "({ __proto__: { h: 2 }, k: 40, f() { var a");
        for (k = 0; k < vars; k++)
            len += snprintf(code + len, sizeof(code) - len, ", v%d", k);
        len += snprintf(code + len, sizeof(code) - len, "; return this.k + super.h; } }).f()");
        for (n = 1, failed = true; failed; n++) {
            JSRuntime *rt = JS_NewRuntime2(&mf, NULL);
            JSContext *ctx = JS_NewContext(rt);
            JSValue v;

            for (k = 0; k < 2; k++) { /* as in parse_out_of_memory */
                v = JS_Eval(ctx, "[1, 2].map((x) => `${x}`)", 25, "<input>", 0);
                assert(!JS_IsException(v));
                JS_FreeValue(ctx, v);
            }
            alloc_count = 0;
            alloc_fail_at = n;
            v = JS_Eval(ctx, code, len, "<input>", 0);
            failed = alloc_count >= n;
            alloc_fail_at = 0;
            if (JS_IsException(v)) {
                JSValue e = JS_GetException(ctx);
                const char *str = JS_ToCString(ctx, e);
                assert(!str || !strstr(str, "TypeError"));
                JS_FreeCString(ctx, str);
                JS_FreeValue(ctx, e);
            } else {
                int32_t result;
                assert(0 == JS_ToInt32(ctx, &result, v));
                assert(result == 42);
            }
            JS_FreeValue(ctx, v);
            JS_FreeContext(ctx);
            JS_FreeRuntime(rt);
        }
    }
}

/* Compiled code that relies on the array iterator hears of a change to it, also after another context was freed. */
static size_t gc_peak;

static JSValue note_memory(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    size_t size = JS_GetMallocSize(JS_GetRuntime(ctx));

    if (size > gc_peak)
        gc_peak = size;
    return JS_UNDEFINED;
}

/* A program that replaces the objects of a doubly linked list, whose garbage only a collection of cycles can free */
static JSContext *new_list_program(void)
{
    static const char code[] =
        "let head = null, tail = null;\n"
        "function add(i) { const o = { a: i, prev: tail, next: null }; if (tail) tail.next = o; else head = o; tail = o }\n"
        "function drop() { const o = head; head = o.next; head.prev = null; const x = { o }; o.self = x }\n"
        "function run(n) { for (let i = 0; i < n; i++) { add(i); drop(); if ((i & 1023) === 0) note() } }\n"
        "for (let i = 0; i < 20000; i++) add(i);\n";
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue global = JS_GetGlobalObject(ctx), ret;

    JS_SetPropertyStr(ctx, global, "note", JS_NewCFunction(ctx, note_memory, "note", 0));
    JS_FreeValue(ctx, global);
    ret = eval(ctx, code);
    assert(!JS_IsException(ret));
    JS_FreeValue(ctx, ret);
    return ctx;
}

static JSValue set_bound(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JS_SetGCBound(JS_GetRuntime(ctx), JS_ToBool(ctx, argv[0]));
    return JS_UNDEFINED;
}

static JSValue forget_peak(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    gc_peak = 0;
    return JS_UNDEFINED;
}

/* With JS_SetGCPieces the program goes on while garbage is looked for: with a sanitizer that takes longer. */
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define BOUND_TIMES 4
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define BOUND_TIMES 4
#endif
#endif
#ifndef BOUND_TIMES
#define BOUND_TIMES 1
#endif

/* With a bound, what waits for a collection stays in proportion to what lives, from the start or from when it is switched on. The program does the
   same with either setting. Without a bound the memory in use depends on the time that passes, so nothing is asserted about it. */
static void collection_bound(void)
{
    /* the list is walked at the end: it has its 20000 objects, and they are the last ones made */
    static const char check[] =
        "(() => { let n = 0; for (let o = head; o; o = o.next) { if (o.next && o.next.prev !== o) return -1; n++ } return n === 20000 && tail.a })()";
    static const char *const programs[] = {
        "run(600000)",                                              /* off */
        "bound(true); run(600000)",
        "run(200000); bound(true); run(1000); forget(); run(399000)",
        "bound(true); run(300000); bound(false); run(100000); bound(true); run(1000); forget(); run(199000)",
    };
    int i;

    for (i = 0; i < 8; i++) {
        JSContext *ctx = new_list_program();
        JSRuntime *rt = JS_GetRuntime(ctx);
        JSValue global = JS_GetGlobalObject(ctx), ret;
        size_t live;
        int32_t last;
        int k = i & 3;

        /* the second time in pieces; where they are refused the bound holds as without them */
        if (i >= 4) {
#if defined(QJS_REGVM) && QJS_REGVM
            assert(JS_SetGCPieces(rt, 1000) == 0);
#else
            assert(JS_SetGCPieces(rt, 1000) == -1);
#endif
        }

        JS_SetPropertyStr(ctx, global, "bound", JS_NewCFunction(ctx, set_bound, "bound", 1));
        JS_SetPropertyStr(ctx, global, "forget", JS_NewCFunction(ctx, forget_peak, "forget", 0));
        JS_FreeValue(ctx, global);
        JS_RunGC(rt);
        live = JS_GetMallocSize(rt);
        gc_peak = 0;
        ret = eval(ctx, programs[k]);
        assert(!JS_IsException(ret));
        JS_FreeValue(ctx, ret);
        /* all of the garbage is more than 90 MB; the nursery is part of the memory in use */
        if (k > 0) {
            assert(gc_peak > live);
            assert(gc_peak < (live * 3 + ((size_t)40 << 20)) * BOUND_TIMES);
        }
        ret = eval(ctx, check);
        assert(!JS_ToInt32(ctx, &last, ret));
        assert(last == (k < 2 ? 599999 : k == 2 ? 398999 : 198999));
        JS_FreeValue(ctx, ret);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
}

/* A collection that falls due while the program runs waits until the embedder calls for it, or until the memory in use reaches the ceiling. */
static JSRuntime *left_runtimes[3];

static void count_left(JSRuntime *rt, void *arg)
{
    int *n = arg;

    *n = *n * 10 + (*n == 0 ? 1 : 2);
}

/* A runtime of a process that ends: with compiled code and functions that wait for it, values that nobody freed, jobs and waits that are open. */
static void leave_runtime(void)
{
    static const char code[] =
        "function f(n) { let s = 0, o = { a: 1 }; for (let i = 0; i < n; i++) { o = { a: o.a + i % 3, o: null }; s += o.a; } return s; }\n"
        "globalThis.keep = []; for (let i = 0; i < 20000; i++) { const x = { i }; x.x = x; keep.push(x); }\n"
        "Promise.resolve(1).then(() => f(10));\n"
        "if (typeof SharedArrayBuffer === 'function' && Atomics.waitAsync) {\n"
        "    try { Atomics.waitAsync(new Int32Array(new SharedArrayBuffer(8)), 0, 0, 100000); } catch { } }\n"
        "f(200000)";
    int k;

    for (k = 0; k < (int)countof(left_runtimes); k++) {
        JSRuntime *rt = JS_NewRuntime();
        JSContext *ctx = JS_NewContext(rt);
        int n = 0;
        JSValue v;

        assert(JS_AddRuntimeFinalizer(rt, count_left, &n) == 0);
        assert(JS_AddRuntimeFinalizer(rt, count_left, &n) == 0);
        v = JS_Eval(ctx, code, strlen(code), "<input>", JS_EVAL_TYPE_GLOBAL);
        assert(!JS_IsException(v));
        left_runtimes[k] = rt;          /* a tool that looks for lost memory finds it here */
        JS_LeaveRuntime(rt);
        assert(n == 12);
    }
}

static void deferred_collection(void)
{
    JSContext *ctx = new_list_program();
    JSRuntime *rt = JS_GetRuntime(ctx);
    size_t live, full;
    JSValue ret;

    JS_RunGC(rt);
    live = JS_GetMallocSize(rt);
    assert(!JS_HasPendingGC(rt));
    JS_RunPendingGC(rt);                /* nothing to do */
    JS_SetGCDeferred(rt, true, (size_t)1 << 30);
    ret = eval(ctx, "run(300000)");
    assert(!JS_IsException(ret));
    JS_FreeValue(ctx, ret);
    full = JS_GetMallocSize(rt);
    assert(JS_HasPendingGC(rt));
    assert(full > live + ((size_t)16 << 20));
    JS_RunPendingGC(rt);
    assert(!JS_HasPendingGC(rt));
    assert(JS_GetMallocSize(rt) < full / 2);

    JS_SetGCDeferred(rt, true, live + ((size_t)24 << 20));
    gc_peak = 0;
    ret = eval(ctx, "run(600000)");
    assert(!JS_IsException(ret));
    JS_FreeValue(ctx, ret);
    assert(gc_peak < live * 3 + ((size_t)64 << 20));

    JS_SetGCDeferred(rt, false, 0);     /* runs what is pending */
    assert(!JS_HasPendingGC(rt));
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void array_iterator_two_contexts(void)
{
    static const char code[] =
        "globalThis.run = (() => {\n"
        "    const add = (a, b, c) => a + b + c, spread = (...list) => add(...list);\n"
        "    return n => { let s = 0; for (let i = 0; i < n; i++) s = spread(i, 1, 2); return s; };\n"
        "})();\n"
        "for (let k = 0; k < 300; k++) run(300);\n";
    static const char change[] =
        "Array.prototype[Symbol.iterator] = function* () { yield 10; yield 20; yield 30; };\n"
        "run(5)";
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt), *other = JS_NewContext(rt);
    JSValue ret = eval(ctx, code);
    int32_t n = 0;

    assert(!JS_IsException(ret));
    JS_FreeValue(ctx, ret);
    JS_FreeContext(other);
    JS_RunGC(rt);
    ret = eval(ctx, change);
    assert(!JS_IsException(ret));
    JS_ToInt32(ctx, &n, ret);
    assert(n == 60);
    JS_FreeValue(ctx, ret);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

typedef struct Box { double w; float f; int32_t i; uint32_t u; int16_t s; uint16_t us; int8_t b; uint8_t ub; bool on; } Box;
static JSClassID box_class_id, crate_class_id;
static int box_sets;

static JSValue box_set_w(JSContext *ctx, JSValueConst this_val, JSValueConst val)
{
    Box *b = JS_GetOpaque2(ctx, this_val, box_class_id);

    box_sets++;
    return b == NULL || JS_ToFloat64(ctx, &b->w, val) ? JS_EXCEPTION : JS_UNDEFINED;
}

static const JSCFunctionListEntry box_fields[] = {
    JS_FIELD_DEF2("w", box_class_id, offsetof(Box, w), JS_FIELD_FLOAT64, box_set_w), JS_FIELD_DEF("f", box_class_id, offsetof(Box, f), JS_FIELD_FLOAT32),
    JS_FIELD_DEF("i", box_class_id, offsetof(Box, i), JS_FIELD_INT32), JS_FIELD_DEF("u", box_class_id, offsetof(Box, u), JS_FIELD_UINT32),
    JS_FIELD_DEF("s", box_class_id, offsetof(Box, s), JS_FIELD_INT16), JS_FIELD_DEF("us", box_class_id, offsetof(Box, us), JS_FIELD_UINT16),
    JS_FIELD_DEF("b", box_class_id, offsetof(Box, b), JS_FIELD_INT8), JS_FIELD_DEF("ub", box_class_id, offsetof(Box, ub), JS_FIELD_UINT8),
    JS_FIELD_DEF("on", box_class_id, offsetof(Box, on), JS_FIELD_BOOL), JS_FIELD_DEF("odd", box_class_id, offsetof(Box, w) + 1, JS_FIELD_INT32),
};
static Box the_box;

/* change(): other values in the C structure, which nothing in the script shows */
static JSValue box_change(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    the_box = (Box){ 0.5, -1.5f, INT32_MIN, UINT32_MAX, -32768, 65535, -128, 255, true };
    return JS_UNDEFINED;
}

/* gone(o): what is behind the object is no more */
static JSValue box_gone(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JS_SetOpaque(argv[0], NULL);
    return JS_UNDEFINED;
}

// JS_FIELD_DEF: properties that are fields of a C structure, read in warm code as in cold
static void native_fields(void)
{
    static const char code[] =
        "const sum = (o, n) => { let s = 0; for (let i = 0; i < n; i++) s += o.w + o.f + o.i + o.u + o.s + o.us + o.b + o.ub + (o.on ? 1 : 0); return s; };\n"
        "const twice = (o, n) => { let s = 0; for (let i = 0; i < n; i++) { const a = o.i; if (i === n - 1) change(); s += a + o.i + o.w; } return s; };\n"
        "const get = o => o.i, put = (o, v) => { o.w = v; return o.w; }, odd = o => o.odd;\n"
        "const thrown = f => { try { f(); return 'nothing'; } catch (e) { return e instanceof TypeError ? 'TypeError' : String(e); } };\n"
        "const say = [];\n"
        "for (let k = 0; k < 300; k++) { sum(box, 100); get(box); put(box, 1.25); odd(box); }\n"
        "say.push(sum(box, 1), odd(box), put(box, 1.25), twice(box, 300));\n"
        "say.push(sum(box, 1), box.on, get(Object.create(box, {})) === undefined);\n";
    static const char more[] =
        "say.length = 0;\n"
        "say.push(box.on, 1 / box.w, typeof box.u, box.u, box.i, box.s, box.us, box.b, box.ub, box.f);\n"
        /* objects of other classes that look the same */
        "for (const o of [Object.create(Object.getPrototypeOf(box)), crate, new Proxy(box, {}), new Proxy(crate, {})]) say.push(thrown(() => get(o)));\n"
        "say.push(get({ i: 7 }), get(box));\n"
        "const d = Object.getOwnPropertyDescriptor(Object.getPrototypeOf(box), 'w');\n"
        "say.push(d.get.name, d.get.length, d.set.name, d.get.call(box), thrown(() => d.get.call(1)), thrown(() => new d.get()), d.enumerable, d.configurable);\n"
        "say.push(Reflect.get(Object.getPrototypeOf(box), 'i', box), box.w = 3, box.w, thrown(() => { 'use strict'; box.i = 1; }));\n"
        "gone(box); say.push(thrown(() => get(box)), thrown(() => sum(box, 5)));\n"
        "say.join()";
    static const char want[] =
        "true,2,number,4294967295,-2147483648,-32768,65535,-128,255,-1.5,TypeError,TypeError,TypeError,TypeError,7,-2147483648,"
        "get w,0,set w,0.5,TypeError,TypeError,false,true,-2147483648,3,3,TypeError,TypeError,TypeError";
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    JSClassDef box_def = { "Box" }, crate_def = { "Crate" };
    JSValue global = JS_GetGlobalObject(ctx), proto = JS_NewObject(ctx), o, ret, f;
    const char *s;
    int32_t n;

    JS_NewClassID(rt, &box_class_id);
    JS_NewClassID(rt, &crate_class_id);
    assert(JS_NewClass(rt, box_class_id, &box_def) == 0 && JS_NewClass(rt, crate_class_id, &crate_def) == 0);
    assert(JS_SetPropertyFunctionList(ctx, proto, box_fields, (int)(sizeof(box_fields) / sizeof(box_fields[0]))) == 0);
    the_box = (Box){ 2.5, 0.25f, 7, 3000000000u, -5, 60000, -7, 200, false };
    o = JS_NewObjectProtoClass(ctx, proto, box_class_id);
    JS_SetOpaque(o, &the_box);
    JS_SetPropertyStr(ctx, global, "box", o);
    o = JS_NewObjectProtoClass(ctx, proto, crate_class_id);
    JS_SetOpaque(o, &the_box);
    JS_SetPropertyStr(ctx, global, "crate", o);
    JS_SetPropertyStr(ctx, global, "change", JS_NewCFunction(ctx, box_change, "change", 0));
    JS_SetPropertyStr(ctx, global, "gone", JS_NewCFunction(ctx, box_gone, "gone", 1));

    ret = eval(ctx, code);
    /* the last read, of an object whose prototype is the box, fails */
    assert(JS_IsException(ret));
    JS_FreeValue(ctx, JS_GetException(ctx));
    ret = eval(ctx, "say.slice(0, 3).join() + '|' + say[3]");
    s = JS_ToCString(ctx, ret);
    assert(s != NULL && strcmp(s, "3000060196.5,0,1.25|-2147479080.75") == 0 || (printf("%s\n", s), 0));
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, ret);
    ret = eval(ctx, more);
    s = JS_ToCString(ctx, ret);
    assert(s != NULL && strcmp(s, want) == 0 || (printf("%s\n", s), 0));
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, ret);
    assert(box_sets > 300);
    /* made by hand, and what cannot be */
    f = JS_NewFieldGetter(ctx, "get x", crate_class_id, offsetof(Box, w), JS_FIELD_FLOAT64);
    o = JS_GetPropertyStr(ctx, global, "crate");
    ret = JS_Call(ctx, f, o, 0, NULL);
    assert(!JS_IsException(ret) && JS_ToInt32(ctx, &n, ret) == 0 && n == 3);
    JS_FreeValue(ctx, f);
    JS_FreeValue(ctx, o);
    ret = JS_NewFieldGetter(ctx, "get x", crate_class_id, 65536, JS_FIELD_FLOAT64);
    assert(JS_IsException(ret));
    JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, proto);
    JS_FreeValue(ctx, global);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

/* A function that waits keeps the names that the functions inside it use, and which of them they assign. Read into another runtime, each is still the
   same name: before, those that are assigned became others, and freeing them took a reference that nobody had. */
static void waiting_functions_that_assign(void)
{
    static const char names[] = "[RegExp, Math, Object, Array.prototype, String.prototype].map((o) => Object.getOwnPropertyNames(o).join()).join()";
    /* a short function is read again instead of being kept */
    static const char pad[] = "/* a comment that is only here to make the body of this function longer than the hundred and sixty bytes from which on a "
        "skim keeps what it found out about it, and a few more */";
    const size_t size = 1 << 20;
    char *src = malloc(size);
    size_t n = snprintf(src, size, "var all = {"), len;
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue v;
    uint8_t *buf, *copy;
    const char *before, *after;
    int32_t sum;
    int i, k;

    for (i = 0; i < 400; i++) {
        n += snprintf(src + n, size - n, "f%d() { let own%d = 0;", i, i);
        for (k = 0; k < 6; k++)
            n += snprintf(src + n, size - n, "function add%d() { own%d = own%d + 1 %s } add%d();", k, i, i, pad, k);
        n += snprintf(src + n, size - n, "return own%d },", i);
        assert(n < size);
    }
    n += snprintf(src + n, size - n, "}; 0");
    v = JS_Eval(ctx, src, n, "a", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    assert(!JS_IsException(v));
    buf = JS_WriteObject(ctx, &len, v, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_WAITING);
    assert(buf);
    copy = malloc(len);
    memcpy(copy, buf, len);
    js_free(ctx, buf);
    JS_FreeValue(ctx, v);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);

    rt = JS_NewRuntime();
    ctx = JS_NewContext(rt);
    v = eval(ctx, names);
    before = JS_ToCString(ctx, v);
    JS_FreeValue(ctx, v);
    v = JS_ReadObject(ctx, copy, len, JS_READ_OBJ_BYTECODE);
    assert(!JS_IsException(v));
    v = JS_EvalFunction(ctx, v);
    assert(!JS_IsException(v));
    JS_FreeValue(ctx, v);
    v = eval(ctx, "{ let sum = 0; for (const name in all) sum += all[name](); all = null; sum }");
    assert(!JS_IsException(v) && !JS_ToInt32(ctx, &sum, v) && sum == 2400);
    JS_RunGC(rt);
    v = eval(ctx, names);
    after = JS_ToCString(ctx, v);
    JS_FreeValue(ctx, v);
    assert(before && after && !strcmp(before, after));
    JS_FreeCString(ctx, before);
    JS_FreeCString(ctx, after);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    free(copy);
    free(src);
}

/* JS_WRITE_OBJ_WAITING: the functions that were not called are places in the source text of the file, and their first call gives the results, the text and
   the errors that it gives where the source was compiled. */
static void waiting_functions_from_bytecode(void)
{
    static const char src[] =
        "'use strict'; globalThis.log = []; const k = 3; let v = 2;\n"
        "class A { #p = 5; static #n = 0; constructor(a, { b } = { b: a }, ...r) { A.#n++; this.s = a + b + r.length; }\n"
        "  get #q() { return this.#p; } set #q(x) { this.#p = x; } m() { return (() => { this.#q += k; return this.#q; })(); }\n"
        "  static n(o) { return #p in o ? A.#n : -1; } dyn() { return eval('this.#p + v'); } }\n"
        "class B extends A { constructor(...a) { const f = () => super(...a); f(); } m() { return (() => super.m() + 1)(); } }\n"
        "function* gen(n = k) { while (n--) yield () => n + v; }\n"
        "function outer(x) { let { y = x, ...z } = { w: 1 }; [x, y] = [y, x + 1]; return function inner() { return [x, y, z.w, v++].join(); }; }\n"
        "function fails() {\n  return null.x; }\n"
        "const at = (f) => { try { f(); } catch (e) { return e.message + e.stack.split('\\n')[0].trim(); } };\n"
        "log.push(new B(1).m(), new A(1, { b: 2 }, 0).s, A.n(new A(1)), A.n({}), new A(4).dyn(), [...gen()].map((f) => f()).join('-'),"
        " outer(7)(), v, at(fails), String(fails), String(A).length, outer.length, A.length, gen.name); log.join('|')";
    const int reads[] = { 0, JS_READ_OBJ_LAZY, JS_READ_OBJ_LAZY | JS_READ_OBJ_BORROW };
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue v = JS_Eval(ctx, src, strlen(src), "a", JS_EVAL_TYPE_GLOBAL), ret;
    const char *str = JS_ToCString(ctx, v);
    char want[1024];
    size_t len, len2;
    uint8_t *buf, *buf2, *copy;
    unsigned i, complete = 0, failed = 0;

    assert(!JS_IsException(v) && str && strlen(str) < sizeof(want));
    strcpy(want, str);
    JS_FreeCString(ctx, str);
    JS_FreeValue(ctx, v);
    JS_FreeContext(ctx);
    ctx = JS_NewContext(rt);
    v = JS_Eval(ctx, src, strlen(src), "a", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    assert(!JS_IsException(v));
    buf = JS_WriteObject(ctx, &len, v, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_WAITING);
    assert(buf);
    buf2 = JS_WriteObject(ctx, &len2, v, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_WAITING); /* the first write changed nothing */
    assert(buf2 && len == len2 && !memcmp(buf, buf2, len));
    js_free(ctx, buf2);
    copy = malloc(len);
    memcpy(copy, buf, len);
    js_free(ctx, buf);
    JS_FreeValue(ctx, v);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);

    for (i = 0; i < 2 * (sizeof(reads) / sizeof(reads[0])); i++) {
        rt = JS_NewRuntime();
        ctx = JS_NewContext(rt);
        v = JS_ReadObject(ctx, copy, len, JS_READ_OBJ_BYTECODE | reads[i / 2]);
        assert(!JS_IsException(v));
        if (i & 1) { /* what was read can be written again before it is run */
            buf = JS_WriteObject(ctx, &len2, v, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_WAITING);
            assert(buf);
            JS_FreeValue(ctx, v);
            v = JS_ReadObject(ctx, buf, len2, JS_READ_OBJ_BYTECODE);
            js_free(ctx, buf);
        }
        ret = JS_EvalFunction(ctx, v);
        str = JS_ToCString(ctx, ret);
        assert(str && !strcmp(str, want));
        JS_FreeCString(ctx, str);
        JS_FreeValue(ctx, ret);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
    /* a damaged file */
    rt = JS_NewRuntime();
    ctx = JS_NewContext(rt);
    for (i = 0; i < 2 * len; i += 1 + len / 97) {
        const uint8_t old = copy[i % len];

        if (i < len)
            copy[i] ^= 0x41;
        v = JS_ReadObject(ctx, copy, i < len ? len : i - len, JS_READ_OBJ_BYTECODE | (i & 1 ? JS_READ_OBJ_LAZY : 0));
        assert(JS_IsException(v));
        JS_FreeValue(ctx, JS_GetException(ctx));
        copy[i % len] = old;
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    /* no memory while it is read, or while a function is compiled */
    for (size_t headroom = 0; headroom < 960 * 1024 && complete < 2; headroom += 499 + headroom / 128) {
        JSMemoryUsage stats;

        rt = JS_NewRuntime();
        ctx = JS_NewContext(rt);
        JS_ComputeMemoryUsage(rt, &stats);
        JS_SetMemoryLimit(rt, (size_t)stats.malloc_size + headroom);
        v = JS_ReadObject(ctx, copy, len, JS_READ_OBJ_BYTECODE | reads[headroom % (sizeof(reads) / sizeof(reads[0]))]);
        ret = JS_IsException(v) ? v : JS_EvalFunction(ctx, v);
        JS_SetMemoryLimit(rt, 0);
        if (JS_IsException(ret)) {
            failed++;
            JS_FreeValue(ctx, JS_GetException(ctx));
        } else {
            str = JS_ToCString(ctx, ret);
            /* the script catches an error of its own */
            if (str && !strcmp(str, want))
                complete++;
            JS_FreeCString(ctx, str);
            JS_FreeValue(ctx, ret);
        }
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
    assert(failed > 0 && complete == 2);
    free(copy);
}

static void free_overwritten(JSRuntime *rt, void *opaque, const uint8_t *buf)
{
    size_t *len = opaque;

    memset((void *)buf, 0x55, *len);
    *len = 0;
}

/* While compiled functions of a file were not read yet, its text stays for them. Those that were called point into it: a copy for each would only be more,
   also once most of the others are gone. */
static int64_t size_with_called_functions(int called)
{
    enum { COUNT = 400, TEXT = 8000 };
    char *src = malloc(COUNT * (TEXT + 100) + 100), call[200];
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    JSMemoryUsage stats;
    JSValue v;
    size_t n, len;
    uint8_t *buf, *own;
    int32_t sum;
    int i;

    /* one function around the others: they share the text of the file */
    n = sprintf(src, "!function () { globalThis.all = [];");
    for (i = 0; i < COUNT; i++) {
        /* the last ones are in parentheses, and so compiled at once */
        n += sprintf(src + n, "all.push(%sfunction (a) { /*", i < COUNT - 3 ? "" : "(");
        memset(src + n, '-', TEXT);
        n += TEXT;
        n += sprintf(src + n, "*/ return a + %d; }%s);", i, i < COUNT - 3 ? "" : ")");
    }
    n += sprintf(src + n, " }(); 0");
    v = JS_Eval(ctx, src, n, "a", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    assert(!JS_IsException(v));
    buf = JS_WriteObject(ctx, &len, v, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_WAITING);
    assert(buf);
    own = malloc(len);
    memcpy(own, buf, len);
    js_free(ctx, buf);
    JS_FreeValue(ctx, v);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);

    rt = new_runtime();
    ctx = JS_NewContext(rt);
    v = JS_ReadObject(ctx, own, len, JS_READ_OBJ_BYTECODE | JS_READ_OBJ_LAZY);
    assert(!JS_IsException(v));
    v = JS_EvalFunction(ctx, v);
    assert(!JS_IsException(v));
    JS_FreeValue(ctx, v);
    snprintf(call, sizeof(call), "{ let sum = 0; for (let i = 0; i < %d; i++) sum += all[i](1); all.splice(%d, %d); sum }", called, called, COUNT - called - 3);
    v = eval(ctx, call);
    assert(!JS_ToInt32(ctx, &sum, v) && sum == called + called * (called - 1) / 2);
    JS_FreeValue(ctx, v);
    JS_RunGC(rt);
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &stats);
    v = eval(ctx, "String(all[3]).length - String(all[all.length - 2]).length + all[all.length - 2](1)");
    assert(!JS_ToInt32(ctx, &sum, v) && sum == COUNT - 1 - 2);
    JS_FreeValue(ctx, v);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    free(own);
    free(src);
    return stats.malloc_size;
}

static void waiting_functions_share_text(void)
{
#if defined(QJS_REGVM) && QJS_REGVM /* the stack VM gives each its own text */
    int64_t few;

    size_with_called_functions(40); /* the first runtime takes more than the others */
    few = size_with_called_functions(40);
    assert(size_with_called_functions(100) - few < 60 * 8000 / 2);
#else
    size_with_called_functions(100);
#endif
}

/* The text of a function that waits is in the buffer of the file: that is given back after the last function that needs it, not before. */
static void waiting_functions_keep_buffer(void)
{
    /* one function around the others: they share the text of the file */
    static const char src[] = "!function () { globalThis.f = function (a) { return (function g(b) { return b + 1; })(a) + String(f).length; };"
        " globalThis.h = (a) => { return a * 2; };", tail[] = " }(); 0";
    static const char fill[] = " function unused(a) { return a + 'a long text that nobody needs'; }";
    char *big = malloc(sizeof(src) + sizeof(tail) + 400 * sizeof(fill));
    int i, k;

    for (i = 0; i < 2; i++) { /* 1: f and h are a small part of the text, and the register VM gives them copies */
        JSRuntime *rt = new_runtime();
        JSContext *ctx = JS_NewContext(rt);
        JSValue v, global;
        size_t len, left;
        uint8_t *buf, *own;
        int32_t n;

        strcpy(big, src);
        for (k = 0; k < (i ? 400 : 0); k++)
            strcat(big, fill);
        strcat(big, tail);
        v = JS_Eval(ctx, big, strlen(big), "a", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
        assert(!JS_IsException(v));
        buf = JS_WriteObject(ctx, &len, v, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_WAITING);
        assert(buf);
        own = malloc(len);
        memcpy(own, buf, len);
        js_free(ctx, buf);
        JS_FreeValue(ctx, v);
        left = len;
        v = JS_ReadObjectOwned(ctx, own, len, JS_READ_OBJ_BYTECODE | JS_READ_OBJ_LAZY, free_overwritten, &left);
        assert(!JS_IsException(v));
        v = JS_EvalFunction(ctx, v);
        assert(!JS_IsException(v));
        JS_FreeValue(ctx, v);
        global = JS_GetGlobalObject(ctx);
        JS_RunGC(rt);
        JS_RunGC(rt);
        if (i == 0)
            assert(left == len);
        /* the first call, which compiles the function */
        v = eval(ctx, "f(1)");
        assert(!JS_ToInt32(ctx, &n, v) && n == 2 + 80);
        JS_FreeValue(ctx, v);
        v = eval(ctx, "h(4) + String(h).length");
        assert(!JS_ToInt32(ctx, &n, v) && n == 8 + 24);
        JS_FreeValue(ctx, v);
        JS_SetPropertyStr(ctx, global, "f", JS_UNDEFINED);
        JS_SetPropertyStr(ctx, global, "h", JS_UNDEFINED);
        JS_FreeValue(ctx, global);
        JS_RunGC(rt);
        JS_RunGC(rt);
        assert(left == 0); /* and it does not stay until the runtime goes */
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        free(own);
    }
    free(big);
}

// The optimizing compiler, which makes the bytecode that a program ships, runs two operations as one instruction when nothing else reads what is
// between them. The next round of a loop reads it too.
static void optimized_loops(void)
{
    static const char *const programs[] = {
        "function f(){var x=1,y=0;for(var i=0;i<3;i++){x=x-7;y=x|0;} return x*100+y} f()",
        "function f(){var x=1,y=0;for(var i=0;i<3;i++){x-=7;y=x+1;} return x*100+y} f()",
        "function f(){var x=1,y=0;for(var i=0;i<3;i++){x=y-7;y=x&5;} return x*100+y} f()",
        "function f(a){var x=1,y=0;for(var i=0;i<3;i++){x=x<<2;y=x^a;} return x*100+y} f(3)",
        "function f(a){var x=1,y=0;for(var i=0;i<3;i++){x=x+a;y=x>>1;} return x*100+y} f(3)",
        "function f(a){var x=1,y=0;for(var i=0;i<3;i++){x=x*a;y=x+a;} return x*100+y} f(3)",
        "function f(){var x=1,y=0;for(var i=0;i<3;i++){y=x++;} return x*100+y} f()",
        "function f(a){var x=1;if(a){x=a-7;if((x|0)==5)return 0;} return x*100} f(3)",
    };
    static const int flags[] = { JS_EVAL_FLAG_FAST_COMPILE, JS_EVAL_FLAG_OPTIMIZE };
    size_t i, k;

    for (i = 0; i < countof(programs); i++) {
        int32_t res[2];
        for (k = 0; k < 2; k++) {
            JSRuntime *rt = JS_NewRuntime();
            JSContext *ctx = JS_NewContext(rt);
            JSValue v = JS_Eval(ctx, programs[i], strlen(programs[i]), "<loop>", flags[k] | JS_EVAL_FLAG_COMPILE_ONLY);
            assert(!JS_IsException(v));
            v = JS_EvalFunction(ctx, v);
            assert(!JS_ToInt32(ctx, &res[k], v));
            JS_FreeValue(ctx, v);
            JS_FreeContext(ctx);
            JS_FreeRuntime(rt);
        }
        if (res[0] != res[1])
            fprintf(stderr, "%s: %d, optimized %d\n", programs[i], res[0], res[1]);
        assert(res[0] == res[1]);
    }
}

/* The memory of a host that has 45 MB for shared buffers. */
static size_t shared_used;

static void *shared_alloc(void *opaque, size_t size)
{
    size_t *p;

    if (shared_used + size > 45 << 20 || !(p = malloc(size + 16)))
        return NULL;
    shared_used += *p = size;
    return (char *)p + 16;
}

static void shared_free(void *opaque, void *ptr)
{
    size_t *p = (size_t *)((char *)ptr - 16);

    shared_used -= *p;
    free(p);
}

/* A buffer gets the memory of those that only garbage in cycles refers to before the program is told that there is none. */
static void buffers_after_garbage(void)
{
    static const char *const make[] = {
        "new ArrayBuffer(17 << 20)",
        "new ArrayBuffer(1).transfer(17 << 20)",
        "(b => (b.resize(17 << 20), b))(new ArrayBuffer(1, { maxByteLength: 17 << 20 }))",
        "new SharedArrayBuffer(17 << 20)",
    };
    JSSharedArrayBufferFunctions sf = { .sab_alloc = shared_alloc, .sab_free = shared_free };
    size_t i;

    for (i = 0; i < sizeof(make) / sizeof(make[0]); i++) {
        JSRuntime *rt = JS_NewRuntime();
        JSContext *ctx = JS_NewContext(rt);
        char src[300];
        int32_t n;
        JSValue v;

        JS_SetSharedArrayBufferFunctions(rt, &sf);
        JS_SetMemoryLimit(rt, 45 << 20);    /* two fit: that of the last turn can still be in a register */
        JS_SetGCThreshold(rt, 256 << 20);
        snprintf(src, sizeof(src), "let n = 0; for (let i = 0; i < 10; i++) { const o = { b: %s }; o.o = o; n += o.b.byteLength >> 20; } n", make[i]);
        v = JS_Eval(ctx, src, strlen(src), "<buffers>", 0);
        if (JS_IsException(v))
            fprintf(stderr, "no memory for %s\n", make[i]);
        assert(!JS_IsException(v));
        assert(!JS_ToInt32(ctx, &n, v) && n == 170);
        JS_FreeValue(ctx, v);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        assert(shared_used == 0);
    }
}

static void waits_woken(JSRuntime *rt, int64_t delay_ns, void *opaque)
{
    if (delay_ns > 0)
        return; /* the loop asks JS_NextAsyncWait itself */
    ++*(int *)opaque;
}

/* What a host needs for Atomics.waitAsync, without a loop of its own; two runtimes share the memory. */
static void async_waits(void)
{
    static int32_t cell[4];
    JSRuntime *rt = JS_NewRuntime(), *rt2 = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt), *ctx2 = JS_NewContext(rt2), *ctx3 = JS_NewContext(rt), *c;
    int woken = 0, woken2 = 0, i;
    int64_t left;
    JSValue g, v;

    JS_SetAsyncWaitWake(rt, waits_woken, &woken);
    JS_SetAsyncWaitWake(rt2, waits_woken, &woken2);
    assert(JS_NextAsyncWait(rt) == -1 && JS_SettleAsyncWaits(rt) == 0);
    for (i = 0; i < 3; i++) {
        c = i == 0 ? ctx : i == 1 ? ctx2 : ctx3;
        g = JS_GetGlobalObject(c);
        JS_SetPropertyStr(c, g, "b", JS_NewArrayBuffer(c, (uint8_t *)cell, sizeof(cell), 0, NULL, NULL, true));
        JS_FreeValue(c, g);
        v = JS_Eval(c, "const a = new Int32Array(b), log = []; const w = (i, t) => { Atomics.waitAsync(a, i, 0, t).value.then(v => log.push(v)); }", 122, "<waits>", 0);
        assert(!JS_IsException(v));
        JS_FreeValue(c, v);
    }
#define RUN(c, src, want) do { \
        int32_t got; \
        v = JS_Eval(c, src, strlen(src), "<waits>", 0); \
        assert(!JS_IsException(v)); \
        assert(!JS_ToInt32(c, &got, v) && got == (want)); \
    } while (0)
#define JOBS(rt) do { while (JS_ExecutePendingJob(rt, &c) > 0) ; } while (0)
    RUN(ctx, "w(0), w(0), w(0), w(1, 1e9), 0", 0);
    left = JS_NextAsyncWait(rt);
    assert(left > (int64_t)9e14 && left <= (int64_t)1e15);
    RUN(ctx2, "w(0), Atomics.notify(a, 0, 1)", 1);
    /* told once until it settles, and nothing is settled by itself */
    assert(woken == 1 && woken2 == 0 && JS_NextAsyncWait(rt) == 0 && JS_NextAsyncWait(rt2) == INT64_MAX);
    JOBS(rt);
    RUN(ctx, "log.length", 0);
    RUN(ctx2, "Atomics.notify(a, 0)", 3);
    assert(woken == 1 && woken2 == 1);
    assert(JS_SettleAsyncWaits(rt) == 3 && JS_SettleAsyncWaits(rt) == 0 && JS_SettleAsyncWaits(rt2) == 1);
    JOBS(rt);
    RUN(ctx, "log.join() === 'ok,ok,ok' ? 1 : 0", 1);
    /* a timeout: nobody is woken for it */
    RUN(ctx, "w(2, 1), 0", 0);
    while ((left = JS_NextAsyncWait(rt)) != 0)
        assert(left > 0 && left <= 1000000);
    assert(woken == 1 && JS_SettleAsyncWaits(rt) == 1);
    JOBS(rt);
    RUN(ctx, "log.at(-1) === 'timed-out' ? 1 : 0", 1);
    /* a context that the host gives up lives until its promises are settled */
    RUN(ctx3, "w(3), w(3), 0", 0);
    JS_FreeContext(ctx3);
    JS_RunGC(rt);
    RUN(ctx2, "Atomics.notify(a, 3, 1)", 1);
    assert(woken == 2 && JS_SettleAsyncWaits(rt) == 1);
    JOBS(rt);
    /* and a runtime can end while some wait and one is notified but not settled */
    RUN(ctx, "w(0), w(0), 0", 0);
    RUN(ctx2, "Atomics.notify(a, 0, 1)", 1);
    assert(woken == 3);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    RUN(ctx2, "Atomics.notify(a, 0) + Atomics.notify(a, 1) + Atomics.notify(a, 3)", 0);
    assert(woken == 3);
    /* without memory at any place it throws, and nothing waits */
    RUN(ctx2, "a[0] = 0, w(0), Atomics.notify(a, 0), 0", 0);
    JS_SettleAsyncWaits(rt2);
    JOBS(rt2);
    for (i = 0; i < 1000; i += 8) {
        JSMemoryUsage stats;
        JSValue args[3], f, atomics;
        bool failed;

        g = JS_GetGlobalObject(ctx2);
        atomics = JS_GetPropertyStr(ctx2, g, "Atomics");
        f = JS_GetPropertyStr(ctx2, atomics, "waitAsync");
        args[0] = JS_Eval(ctx2, "a", 1, "<waits>", 0);
        args[1] = args[2] = JS_NewInt32(ctx2, 0);
        JS_ComputeMemoryUsage(rt2, &stats);
        JS_SetMemoryLimit(rt2, (size_t)stats.malloc_size + i);
        v = JS_Call(ctx2, f, atomics, 3, args);
        JS_SetMemoryLimit(rt2, 0);
        failed = JS_IsException(v);
        if (failed)
            JS_FreeValue(ctx2, JS_GetException(ctx2));
        JS_FreeValue(ctx2, v);
        JS_FreeValue(ctx2, args[0]);
        JS_FreeValue(ctx2, f);
        JS_FreeValue(ctx2, atomics);
        JS_FreeValue(ctx2, g);
        assert(JS_NextAsyncWait(rt2) == (failed ? -1 : INT64_MAX));
        RUN(ctx2, "Atomics.notify(a, 0)", !failed);
        assert(JS_SettleAsyncWaits(rt2) == !failed);
    }
    JS_FreeContext(ctx2);
    JS_FreeRuntime(rt2);
#undef RUN
#undef JOBS
}

static size_t counted(JSRuntime *rt)
{
    JSMemoryUsage u;

    JS_ComputeMemoryUsage(rt, &u);
    return u.malloc_size;
}

/* A block of several MB counts for what was taken for it, the same when it is made, gets another size and is freed. */
static void large_blocks_counted(void)
{
    static const uint32_t kb[] = { 3 << 10, 3500, 5 << 10, 7 << 10, 9 << 10, 5 << 10, 4500, 3 << 10, 1 << 10, 3 << 10, 64, 4 << 10, 10 << 10, 20 << 10, 15 << 10, 11 << 10,
                                   17 << 10, 2047, 2048, 2049, 16 << 10, 16385, 1, 6 << 10 };
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx;
    uint8_t *many[8], *p;
    size_t start, before, size, had, i, k;
    JSValue v;

    start = counted(rt);
    for (i = 0; i < 8; i++)                     /* enough for the runtime to use huge pages */
        assert((many[i] = js_malloc_rt(rt, 100 << 10)));
    before = counted(rt);
    for (k = 0; k < 2; k++) {
        size = 3 << 20;
        p = k ? js_mallocz_rt(rt, size) : js_malloc_rt(rt, size);
        assert(p);
        for (i = 0; i < sizeof(kb) / sizeof(kb[0]); i++) {
            size_t usable = js_malloc_usable_size_rt(rt, p);

            assert(usable >= size);
#ifndef __APPLE__ /* its realloc() leaves a block that gets smaller as it is */
            assert(usable < size + (2 << 20) + 4096);
#endif
            assert(counted(rt) - before >= usable && counted(rt) - before <= usable + 64);
            memset(p, (int)i + 1, usable);      /* all of it is there */
            had = size;
            size = (size_t)kb[i] << 10;
            assert((p = js_realloc_rt(rt, p, size)));
            if (had > size)
                had = size;
            assert(p[0] == i + 1 && p[had / 2] == i + 1 && p[had - 1] == i + 1);
        }
        js_free_rt(rt, p);
        assert(counted(rt) == before);
    }
    for (i = 0; i < 8; i++)
        js_free_rt(rt, many[i]);
    assert(counted(rt) == start);

    ctx = JS_NewContext(rt);
    JS_FreeValue(ctx, JS_Eval(ctx, "globalThis.a = []; for (let i = 0; i < 8; i++) a.push(new ArrayBuffer(100 << 10)); a = 0", 88, "<large>", 0));
    JS_RunGC(rt);
    JS_SetMemoryLimit(rt, counted(rt) + (9 << 19));     /* 4.5 MB more: a string of 3 MB fits, and what comes after it */
    v = JS_Eval(ctx, "let s = 'x'.repeat(3 << 20); let o = []; for (let i = 0; i < 100; i++) o.push({ i }); s.length + o.length", 105, "<large>", 0);
    assert(!JS_IsException(v));
    JS_FreeValue(ctx, v);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static int text_freed;

static void free_text(JSRuntime *rt, void *opaque, const char *buf)
{
    assert(opaque == &text_freed);
    text_freed++;
    free((void *)buf);
}

/* a string value of n characters in memory of its exact size */
static JSValue external_text(JSContext *ctx, const char *head, size_t n, const char *tail)
{
    size_t h = strlen(head), t = strlen(tail);
    char *p = malloc(h + n + t);

    memcpy(p, head, h);
    memset(p + h, 'x', n);
    memcpy(p + h + n, tail, t);
    text_freed = 0;
    return JS_NewStringExternal(ctx, p, h + n + t, free_text, &text_freed);
}

static void run_with(JSContext *ctx, JSValue text, const char *code)
{
    JSValue global = JS_GetGlobalObject(ctx), ret;

    JS_SetPropertyStr(ctx, global, "t", text);
    ret = eval(ctx, code);
    if (JS_IsException(ret)) {
        ret = JS_GetException(ctx);
        fprintf(stderr, "%s\n", JS_ToCString(ctx, ret));
        assert(0);
    }
    assert(JS_IsBool(ret) && JS_VALUE_GET_BOOL(ret));
    JS_FreeValue(ctx, global);
}

/* Strings whose text is in memory of the host */
static void external_strings(void)
{
    JSRuntime *rt = new_runtime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue v, w;
    const char *s;

    /* what a script does with one, also with a part of it */
    run_with(ctx, external_text(ctx, "<h\xe9>", 3000, "</h>"),
             "t.length === 3008 && t.charCodeAt(2) === 233 && t[3007] === '>' && t[3008] === undefined && t.indexOf('</h>') === 3004 &&"
             "t.slice(4, 14) === 'xxxxxxxxxx' && /x+<.h>$/.exec(t)[0].length === 3004 && t.replace('<', '[')[0] === '[' && (t + t).length === 6016 &&"
             "t.split('<').length === 3 && t === t.slice(0, 2000) + t.slice(2000) && t.slice(1, 2500).slice(3, 2400) === 'x'.repeat(2397) &&"
             "[...t].length === 3008 && t.toUpperCase().slice(-4) === '</H>' && JSON.stringify(t).length === 3010 && encodeURIComponent(t).length > 3008 &&"
             "new Map([[t, 1]]).get('<h\\xe9>' + 'x'.repeat(3000) + '</h>') === 1 && Symbol(t).description === t && t > 'a' === false");
    assert(text_freed == 0);
    /* a part keeps it, a name does not */
    v = eval(ctx, "part = t.slice(10, 2010); name = { [t]: 1, [t.slice(5, 2005)]: 2 }; t = null; part.length === 2000");
    assert(JS_IsBool(v) && JS_VALUE_GET_BOOL(v));
    JS_RunGC(rt);
    assert(text_freed == 0);
    /* RegExp.input has what was matched last */
    v = eval(ctx, "/a/.exec('a'); s = part.slice(1, 1500); part = null; s === 'x'.repeat(1499) && Object.keys(name)[0].length === 3008");
    assert(JS_IsBool(v) && JS_VALUE_GET_BOOL(v));
    JS_RunGC(rt);
    assert(text_freed == 0);
    JS_FreeValue(ctx, eval(ctx, "s = null"));
    JS_RunGC(rt);
    assert(text_freed == 1);
    v = eval(ctx, "Object.keys(name)[1] === 'x'.repeat(2000)");
    assert(JS_IsBool(v) && JS_VALUE_GET_BOOL(v));

    /* its JSON, with every kind of value at the end of the text */
    run_with(ctx, external_text(ctx, "{\"a\":[1,-2.5,true],\"b\":\"", 2000, "\",\"c\":{\"a\":null}}"),
             "o = JSON.parse(t); o.a[1] === -2.5 && o.b.length === 2000 && o.c.a === null");
    run_with(ctx, external_text(ctx, "[\"", 2000, "\",1"), "(() => { try { JSON.parse(t) } catch (e) { return e instanceof SyntaxError } })()");
    run_with(ctx, external_text(ctx, "[\"", 2000, "\",tru"), "(() => { try { JSON.parse(t) } catch (e) { return e instanceof SyntaxError } })()");
    run_with(ctx, external_text(ctx, "\"", 2000, "\\u00"), "(() => { try { JSON.parse(t) } catch (e) { return e instanceof SyntaxError } })()");
    run_with(ctx, external_text(ctx, "\"", 2000, "\""), "JSON.parse(t).length === 2000");

    JS_FreeValue(ctx, eval(ctx, "t = null"));
    JS_RunGC(rt);

    /* a large value that shares the text */
    v = external_text(ctx, "{\"data\":\"", 100000, "\",\"n\":1}");
    w = JS_ParseJSONText(ctx, v, JS_PARSE_JSON_SHARE);
    assert(JS_IsObject(w));
    JS_FreeValue(ctx, v);
    JS_RunGC(rt);
    assert(text_freed == 0);
    v = JS_GetPropertyStr(ctx, w, "data");
    s = JS_ToCString(ctx, v);
    assert(strlen(s) == 100000 && s[99999] == 'x');
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, v);
    JS_FreeValue(ctx, w);
    JS_RunGC(rt);
    assert(text_freed == 1);
    v = external_text(ctx, "{\"data\":\"", 100000, "\",\"n\":1}");
    w = JS_ParseJSONText(ctx, v, 0);
    JS_FreeValue(ctx, v);
    JS_RunGC(rt);
    assert(text_freed == 1 && JS_IsObject(w));
    JS_FreeValue(ctx, w);

    /* a short one is copied */
    v = external_text(ctx, "short", 0, "");
    assert(text_freed == 1 && JS_IsString(v));
    JS_FreeValue(ctx, v);
    v = JS_NewStringExternal(ctx, "", 0, NULL, NULL);
    assert(JS_IsString(v));
    JS_FreeValue(ctx, v);
    v = JS_NewStringExternal(ctx, "", (size_t)1 << 31, NULL, NULL);
    assert(JS_IsException(v));
    JS_FreeValue(ctx, JS_GetException(ctx));

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

/* An object that grows to thousands of names, while places in the program add and read them: the caches of these places do not keep a shape for each name. */
static void large_objects_growing(void)
{
    static const char *const program[] = {
        "(function () { let t = 'return function (o) {'; for (let i = 0; i < 2000; i++) t += `o.name${i} = ${i}; if (${i} % 7 === 0) o.name${i >> 1};`;"
        "const o = {}; new Function(t + '}')()(o); globalThis.o = o; return o.name1999; })()",
        "(function () { const o = {}; let s = 0; function count(k) { if (!(k in o)) o[k] = 0; s += ++o[k] + o.name0; }"
        "for (let i = 0; i < 4000; i++) count('name' + i % 2000); globalThis.o = o; return s; })()",
    };
    int i;

    for (i = 0; i < 2; i++) {
        JSRuntime *rt = JS_NewRuntime();
        JSContext *ctx = JS_NewContext(rt);
        JSMemoryUsage before, after;
        JSValue r;

        JS_ComputeMemoryUsage(rt, &before);
        r = JS_Eval(ctx, program[i], strlen(program[i]), "<input>", 0);
        assert(JS_VALUE_GET_TAG(r) == JS_TAG_INT && JS_VALUE_GET_INT(r) >= 1999);
        JS_ComputeMemoryUsage(rt, &after);
        /* one shape for 2000 names takes 32 KB */
        assert(after.shape_size - before.shape_size < 1 << 20);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
}

/* What JS_SetLargeStore gives the engine to keep: blocks with a number, their bytes changed so that reading them back is seen. */
typedef struct { uint8_t *p[4096]; size_t size[4096]; uint32_t n, live, gets, room; bool broken; } TextStore;

static int text_put(void *opaque, const void *data, size_t size, uint64_t *id)
{
    TextStore *s = opaque;
    uint32_t i;
    size_t k;

    if (s->live >= s->room)
        return -1;
    for (i = 0; s->p[i] != NULL; i++) {}
    assert(i < countof(s->p));
    s->p[i] = malloc(size);
    s->size[i] = size;
    for (k = 0; k < size; k++)
        s->p[i][k] = ((const uint8_t *)data)[k] ^ 0x5a;
    s->n++;
    s->live++;
    *id = i;
    return 0;
}
static int text_get(void *opaque, uint64_t id, size_t offset, void *data, size_t size)
{
    TextStore *s = opaque;
    size_t k;

    assert(s->p[id] != NULL && offset + size <= s->size[id]);
    for (k = 0; k < size; k++)
        ((uint8_t *)data)[k] = s->p[id][offset + k] ^ 0x5a;
    s->gets++;
    return s->broken ? -1 : 0;
}
static void text_drop(void *opaque, uint64_t id)
{
    TextStore *s = opaque;

    assert(s->p[id] != NULL);
    free(s->p[id]);
    s->p[id] = NULL;
    s->live--;
}

/* More text than the memory target has room for, in a store of the host */
static void large_store(void)
{
    /* twenty texts of a megabyte, made in several ways, one of them with wide characters */
    static const char make[] =
        "globalThis.sum = s => { let h = 0; for (let i = 0; i < s.length; i += 997) h = (h * 31 + s.charCodeAt(i)) | 0; return h };"
        "globalThis.texts = []; globalThis.sums = [];"
        "for (let i = 0; i < 20; i++) {"
        "  let c = 'text ' + i + ' of twenty, ', s, n = 1 << 20;"
        "  if (i % 4 === 0) s = c.repeat(n / c.length + 1).slice(0, n);"
        "  else if (i % 4 === 1) { s = ''; while (s.length < n) s += c + s.length; }"
        "  else if (i % 4 === 2) s = Array(n / c.length + 1 | 0).fill(c).join('-');"
        "  else s = c.padEnd(n >> 1, i === 3 ? '\\u0416' + c : 'x' + c);"
        "  texts.push(s); sums.push(sum(s));"
        "}";
    static const char check[] =
        "{ let bad = 0;"
        "for (let turn = 0; turn < 2; turn++) for (let i = 0; i < 20; i++) {"
        "  let s = texts[i], n = s.length, c = 'text ' + i + ' of twenty, ';"
        "  if (sum(s) !== sums[i]) bad |= 1;"
        "  if (!s.startsWith(c)) bad |= 2;"
        "  if (s.slice(70000, 70100) !== s.substring(70000, 70050) + s.substr(70050, 50)) bad |= 4;"
        "  for (let k = 65536 - 20, w; k < 65536 + 4; k++) { w = s.slice(k, k + 12); let at = s.indexOf(w, k - 3); if (at < 0 || at > k || s.slice(at, at + 12) !== w) bad |= 8; }"
        "  if (s.indexOf('nowhere') !== -1 || s.includes('nowhere') || !s.includes('twenty')) bad |= 16;"
        "  if (s[n - 1] !== s.at(-1) || s[n] !== undefined || s.charAt(n - 1) !== s[n - 1] || s.codePointAt(n - 1) !== s.charCodeAt(n - 1)) bad |= 32;"
        "  if (s !== s.slice(0, 100000) + s.slice(100000)) bad |= 64;"
        "  if (texts[(i + 1) % 20] === s || !(s < s + '!')) bad |= 128;"
        "  if (i === 7 && s.split('x').length !== s.replace(/x/g, '').length - s.length + 0 && s.split('x').length < 2) bad |= 256;"
        "  if (new Map([[s, i]]).get(s.slice(0, n - 5) + s.slice(n - 5)) !== i) bad |= 512;"
        "}"
        "bad }";
    static TextStore store;
    JSLargeStore f = { text_put, text_get, text_drop, &store };
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue r;
    int32_t bad = -1;

    store.room = countof(store.p);
    JS_SetMemoryTarget(rt, 5 << 20);      /* splitting one of them takes three */
    assert(JS_SetLargeStore(rt, &f, 1) == 0);
    r = JS_Eval(ctx, make, strlen(make), "<make>", 0);
    if (JS_IsException(r))
        js_std_dump_error(ctx);
    assert(!JS_IsException(r));
    JS_FreeValue(ctx, r);
    assert(store.live != 0);
    assert(JS_SetLargeStore(rt, NULL, 0) == -1);        /* it has something in it */
    r = JS_Eval(ctx, check, strlen(check), "<check>", 0);
    if (JS_IsException(r))
        js_std_dump_error(ctx);
    assert(JS_ToInt32(ctx, &bad, r) == 0);
    if (bad != 0)
        printf("large_store: %d\n", bad);
    assert(bad == 0 && store.gets != 0);
    /* what the store does not give back ends the script */
    store.broken = true;
    r = JS_Eval(ctx, check, strlen(check), "<check>", 0);
    assert(JS_IsException(r));
    r = JS_GetException(ctx);
    assert(JS_IsUncatchableError(r));
    JS_FreeValue(ctx, r);
    store.broken = false;
    r = JS_Eval(ctx, "sum(texts[3]) === sums[3]", 25, "<after>", 0);
    assert(JS_IsBool(r) && JS_ToBool(ctx, r));
    r = JS_Eval(ctx, "texts = null; 1", 15, "<drop>", 0);
    JS_FreeValue(ctx, r);
    JS_RunGC(rt);
    /* a store without room: the script ends at the target, as without a store */
    store.room = store.live + 40;
    r = JS_Eval(ctx, make, strlen(make), "<full>", 0);
    assert(JS_IsException(r));
    r = JS_GetException(ctx);
    assert(JS_IsUncatchableError(r));
    JS_FreeValue(ctx, r);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    assert(store.live == 0);
}

static void *plain_calloc(void *opaque, size_t count, size_t size) { (void)opaque; return calloc(count, size); }
static void *plain_malloc(void *opaque, size_t size) { (void)opaque; return malloc(size); }
static void plain_free(void *opaque, void *ptr) { (void)opaque; free(ptr); }
static void *plain_realloc(void *opaque, void *ptr, size_t size) { (void)opaque; return realloc(ptr, size); }

/* Texts that grow in place, and much else, with an allocator that does not say how large its blocks are */
static void blocks_of_unknown_size(void)
{
    static const char code[] =
        "function grow(n, c) { let s = ''; for (let i = 0; i < n; i++) s += c + i; return s }"
        "let bad = 0; for (let k = 0; k < 40; k++) for (const c of ['ab', '\u0416']) { const s = grow(700 * k, c); let at = 0;"
        "  for (let i = 0; i < 700 * k; i++) { const p = c + i; if (!s.startsWith(p, at)) { bad++; break } at += p.length } if (at !== s.length) bad++ }"
        "const all = []; for (let i = 0; i < 5000; i++) all.push({ i, t: 't' + i, a: [i, i + 1] }); for (const o of all) if (o.a[1] !== o.i + 1 || o.t !== `t${o.i}`) bad++; bad";
    static const JSMallocFunctions mf = { plain_calloc, plain_malloc, plain_free, plain_realloc, NULL };
    JSRuntime *rt = JS_NewRuntime2(&mf, NULL);
    JSContext *ctx = JS_NewContext(rt);
    JSValue r = JS_Eval(ctx, code, strlen(code), "<texts>", JS_EVAL_TYPE_GLOBAL);
    int32_t bad = -1;

    assert(JS_ToInt32(ctx, &bad, r) == 0 && bad == 0);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

/* Small parts of large texts, which with a memory target must not keep these */
static void small_parts_of_texts(void)
{
    static const char code[] =
        "let parts = [], h = 0;"
        "for (let i = 0; i < 40; i++) {"
        "  let s = ('part ' + i + (i & 1 ? ' \\u0416 ' : ' ')).repeat(80000 / (1 + (i & 1)));"
        "  parts.push(s.slice(1000, 4000), s.slice(5000).substring(7, 3000), /p(.{2000})/.exec(s)[1], s.split(' # ', 1)[0].slice(0, 2000));"
        "}"
        "for (let p of parts) h += p.length; h";
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSMemoryUsage u;
    JSValue r;
    int32_t n = 0;

    JS_SetMemoryTarget(rt, 32 << 20);
    r = JS_Eval(ctx, code, strlen(code), "<parts>", 0);
    assert(JS_ToInt32(ctx, &n, r) == 0 && n == 40 * (3000 + 2993 + 2000 + 2000));
    r = JS_Eval(ctx, "RegExp.prototype.exec.call(/a/, 'a'); 0", 39, "<last>", 0);        /* RegExp.input is another text now */
    JS_FreeValue(ctx, r);
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &u);
    assert(u.malloc_size < 4 << 20);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

#if defined(QJS_WASM) && QJS_WASM
typedef struct { size_t blocks, pages, held, most; int refused; } WasmHost;
static void *wasm_host_malloc(void *opaque, size_t size) { WasmHost *h = opaque; void *p = malloc(size); h->blocks += p != NULL; return p; }
static void *wasm_host_calloc(void *opaque, size_t count, size_t size) { WasmHost *h = opaque; void *p = calloc(count, size); h->blocks += p != NULL; return p; }
static void wasm_host_free(void *opaque, void *ptr) { WasmHost *h = opaque; h->blocks -= ptr != NULL; free(ptr); }
static void *wasm_host_realloc(void *opaque, void *ptr, size_t size)
{
    WasmHost *h = opaque;
    void *p = realloc(ptr, size);

    h->blocks += ptr == NULL && p != NULL;
    return p;
}
static void *wasm_host_reserve(void *opaque, size_t size, size_t max)
{
    WasmHost *h = opaque;

    if (h->held + size > h->most) {
        h->refused++;
        return NULL;
    }
    h->pages++;
    h->held += size;
    return calloc(1, max != 0 ? max : 1);
}
static int wasm_host_grow(void *opaque, void *base, size_t old, size_t size)
{
    WasmHost *h = opaque;

    assert(((uint8_t *)base)[old] == 0);
    if (h->held + size - old > h->most)
        return -1;
    h->held += size - old;
    return 0;
}
static void wasm_host_release(void *opaque, void *base, size_t size)
{
    WasmHost *h = opaque;

    h->pages--;
    h->held -= size;
    free(base);
}

/* What modules and memories take comes from the program's functions, and all of it goes back. */
static void wasm_memory_of_the_host(void)
{
    static const char module[] =
        "const bytes = new Uint8Array([0,97,115,109,1,0,0,0, 1,7,1,96,2,127,127,1,127, 3,2,1,0, 5,4,1,1,1,4, 7,11,2,1,109,2,0,3,97,100,100,0,0,"
        " 10,9,1,7,0,32,0,32,1,106,11]);"
        "const i = new WebAssembly.Instance(new WebAssembly.Module(bytes)).exports; let s = 0; for (let k = 0; k < 1000; k++) s = i.add(s, k);"
        "if (s !== 499500) throw 1;";
    static const char pages[] =
        "new Uint8Array(i.m.buffer)[65535] = 7; if (i.m.grow(2) !== 1 || i.m.buffer.byteLength !== 196608) throw 2;"
        "{ const u = new Uint8Array(i.m.buffer); if (u[65535] !== 7 || u[65536] !== 0) throw 3; u[196607] = 1; }"
        "let full = false; try { i.m.grow(1) } catch { full = true } if (!full) throw 4;"
        /* garbage makes room */
        "i.m = null; for (let k = 0; k < 40; k++) { const m = new WebAssembly.Memory({ initial: 0, maximum: 4 }); m.self = m; if (m.grow(0) !== 0) throw 5; }"
        "let none = false; try { new WebAssembly.Memory({ initial: 4 }) } catch (e) { none = e instanceof RangeError } if (!none) throw 6;";
    /* also for one that grows, by JavaScript or by its module */
    static const char grows[] =
        "for (let k = 0; k < 40; k++) { const m = new WebAssembly.Memory({ initial: 0, maximum: 4 }); m.self = m; if (m.grow(2) !== 0) throw 7; }"
        /* (memory 0 4) (func (export "g") (result i32) i32.const 2 memory.grow) */
        "{ const grows = new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0, 1,5,1,96,0,1,127, 3,2,1,0, 5,4,1,1,0,4, 7,5,1,1,103,0,0, 10,8,1,6,0,65,2,64,0,11]));"
        " for (let k = 0; k < 40; k++) { const g = new WebAssembly.Instance(grows).exports.g; g.self = g; if (g() !== 0) throw 8; } }";
    static const JSMallocFunctions mf = { wasm_host_calloc, wasm_host_malloc, wasm_host_free, wasm_host_realloc, NULL };
    WasmHost h = { .most = 3 * 65536 };
    const JSWasmMemoryFunctions from = { &h, wasm_host_reserve, wasm_host_grow, wasm_host_release };
    JSRuntime *rt = JS_NewRuntime2(&mf, &h);
    JSContext *ctx = JS_NewContext(rt);
    bool ours = JS_SetWasmMemoryFunctions(rt, &from) == 0;
    JSValue v = JS_Eval(ctx, module, strlen(module), "<input>", JS_EVAL_TYPE_GLOBAL);

    assert(!JS_IsException(v));
    JS_FreeValue(ctx, v);
    if (ours) {
        assert(h.pages == 1 && h.held == 65536);
        assert(JS_SetWasmMemoryFunctions(rt, NULL) == -1);
        v = JS_Eval(ctx, pages, strlen(pages), "<input>", JS_EVAL_TYPE_GLOBAL);
        assert(!JS_IsException(v));
        JS_FreeValue(ctx, v);
        assert(h.refused == 2 && h.held == 3 * 65536);
        h.most = 9 * 65536;
        v = JS_Eval(ctx, grows, strlen(grows), "<input>", JS_EVAL_TYPE_GLOBAL);
        assert(!JS_IsException(v));
        JS_FreeValue(ctx, v);
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    assert(h.blocks == 0 && h.pages == 0 && h.held == 0);
}
#endif

#if defined(QJS_JIT) && QJS_JIT
/* A program that is stopped while its compiled code has no room left for frames stays stopped: none of its handlers run. */
static int stop_handler(JSContext *ctx, void *opaque)
{
    int *polls = opaque;

    assert(*polls < 100000);    /* it goes on */
    return ++*polls > 200;
}
static void jit_keeps_the_stop(void)
{
    static const char *const endless[] = {
        "function around() { return again() } function again() { for (let i = 0; i < 10; i++) try { around() } catch (e) {} } for (;;) again()",
        "let n = 0; function a(d) { for (let i = 0; i < 10; i++) try { if (d) a(d - 1); else n++ } catch (e) {} } for (;;) a(6)",
    };
    size_t i, size;

    for (i = 0; i < sizeof(endless) / sizeof(endless[0]); i++) {
        for (size = 64 << 10; size <= 1024 << 10; size *= 2) {
            JSRuntime *rt = JS_NewRuntime();
            JSContext *ctx;
            JSValue v;
            int polls = 0;

            JS_SetNursery(rt, false);
            JS_SetMaxStackSize(rt, size);
            JS_SetInterruptHandler(rt, stop_handler, &polls);
            ctx = JS_NewContext(rt);
            v = JS_Eval(ctx, endless[i], strlen(endless[i]), "<input>", JS_EVAL_TYPE_GLOBAL);
            assert(JS_IsException(v));
            v = JS_GetException(ctx);
            assert(JS_IsUncatchableError(v));
            JS_FreeValue(ctx, v);
            JS_FreeContext(ctx);
            JS_FreeRuntime(rt);
        }
    }
}
#endif

#if defined(QJS_JIT) && QJS_JIT
/* Compiled code that makes objects in a runtime without a nursery lets go of each. */
static void jit_objects_without_a_nursery(void)
{
    static const char make[] = "let kept; function make(i) { const o = {}; kept = o; return i } for (let i = 0; i < 3000000; i++) make(i); kept = 0";
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx;
    JSMemoryUsage usage;
    JSValue v;

    JS_SetNursery(rt, false);
    ctx = JS_NewContext(rt);
    v = JS_Eval(ctx, make, strlen(make), "<input>", JS_EVAL_TYPE_GLOBAL);
    assert(!JS_IsException(v));
    JS_FreeValue(ctx, v);
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &usage);
    assert(usage.obj_count < 10000);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}
#endif

/* A part of a long string that became the name of a property lets go of the whole string when it goes. */
static void names_from_slices(void)
{
    static const char names[] =
        "const o = {}; for (let k = 0; k < 2000; k++) { const long = '9'.repeat(3000) + k; for (let i = 1; i < 5; i++) o[long.substring(i)] }";
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSMemoryUsage before, after;
    JSValue v;

    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &before);
    v = JS_Eval(ctx, names, strlen(names), "<input>", JS_EVAL_TYPE_GLOBAL);
    assert(!JS_IsException(v));
    JS_FreeValue(ctx, v);
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &after);
    assert(after.malloc_size < before.malloc_size + (2 << 20));
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

#if defined(QJS_JIT) && QJS_JIT
/* What compiled code hands to the interpreter when it throws has a parameter that was set to undefined. */
static void parameter_set_to_undefined(void)
{
    static const char code[] =
        "(() => { const f = a => { a = undefined; try { throw 1 } catch { return a } };"
        " for (let k = 0; k < 20000; k++) if (f(k) !== undefined) return k; return -1 })()";
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx;
    JSValue v;
    int32_t at;

    JS_SetJITMode(rt, 2);
    ctx = JS_NewContext(rt);
    v = JS_Eval(ctx, code, strlen(code), "<input>", JS_EVAL_TYPE_GLOBAL);
    assert(!JS_IsException(v));
    assert(JS_ToInt32(ctx, &at, v) == 0);
    assert(at == -1);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

/* A parameter that a closure captures keeps what a loop wrote when compiled code is left behind the loop. */
static void captured_parameter_when_leaving(void)
{
    static const char code[] =
        "(() => { const f = c => { try { throw 1 } catch { } finally { for (let j = 0; j < 3000; j++) c = j } const h = () => c; return c };"
        " for (let k = 0; k < 300; k++) if (f(-1) !== 2999) return k; return -1 })()";
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx;
    JSValue v;
    int32_t at;

    JS_SetJITMode(rt, 2);
    ctx = JS_NewContext(rt);
    v = JS_Eval(ctx, code, strlen(code), "<input>", JS_EVAL_TYPE_GLOBAL);
    assert(!JS_IsException(v));
    assert(JS_ToInt32(ctx, &at, v) == 0);
    assert(at == -1);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}
#endif

#if defined(QJS_JIT) && QJS_JIT && !(defined(QJS_JIT_AHEAD) && QJS_JIT_AHEAD) && !defined(_WIN32)
typedef struct { size_t held, code, in_use, most; int reserved, no_code; } JITHost;
static void *jit_host_reserve(void *opaque, void *hint, size_t size, int code)
{
    JITHost *h = opaque;
    int flags = MAP_PRIVATE | MAP_ANON;
    void *p;

    if (code && h->no_code)
        return NULL;
#ifdef MAP_JIT
    flags |= code ? MAP_JIT : 0;
    p = mmap(hint, size, PROT_READ | PROT_WRITE | (code ? PROT_EXEC : 0), flags, -1, 0);
#else
    p = mmap(hint, size, code ? PROT_NONE : PROT_READ | PROT_WRITE, flags, -1, 0);
#endif
    if (p == MAP_FAILED)
        return NULL;
    h->reserved++;
    h->held += size;
    h->code += code ? size : 0;
    return p;
}
static void jit_host_release(void *opaque, void *base, size_t size, int code)
{
    JITHost *h = opaque;

    h->reserved--;
    h->held -= size;
    h->code -= code ? size : 0;
    munmap(base, size);
}
static void *jit_host_malloc(void *opaque, size_t size) { return malloc(size); }
static void *jit_host_calloc(void *opaque, size_t count, size_t size) { return calloc(count, size); }
static void jit_host_free(void *opaque, void *p) { free(p); }
static void *jit_host_realloc(void *opaque, void *p, size_t size) { return realloc(p, size); }
static void jit_host_used(void *opaque, size_t bytes)
{
    JITHost *h = opaque;

    h->in_use = bytes;
    if (bytes > h->most)
        h->most = bytes;
}

/* What the JIT takes comes from the program's functions, and all of it goes back. Without room for code the runtime interprets. */
static void jit_memory_of_the_host(void)
{
    static const char loop[] = "let s = 0; function add(i) { s += i % 7; return s } for (let i = 0; i < 3000000; i++) add(i); s";
    static const JSMallocFunctions mf = { jit_host_calloc, jit_host_malloc, jit_host_free, jit_host_realloc, NULL };
    int how;

    for (how = 0; how < 3; how++) { /* as it is, no room for code, no functions for the JIT at all */
        JITHost h = { .no_code = how == 1 };
        const JSJITMemoryFunctions from = { &h, how == 2 ? NULL : jit_host_reserve, jit_host_release, jit_host_used };
        JSRuntime *rt = JS_NewRuntime3(&mf, NULL, &from);
        JSContext *ctx = JS_NewContext(rt);
        JSValue v = JS_Eval(ctx, loop, strlen(loop), "<input>", JS_EVAL_TYPE_GLOBAL);
        int32_t n;

        assert(JS_ToInt32(ctx, &n, v) == 0 && n == 8999994);
        assert(how == 0 ? h.code != 0 && h.most != 0 && h.most <= h.held : h.code == 0 && JS_GetJITMode(rt) <= 0);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        assert(h.reserved == 0 && h.held == 0 && h.in_use == 0);
    }
}

/* What compiles work with is given back when it is over the limit with the code: no more than that stays once they are done. */
static void jit_compiles_within_the_limit(void)
{
    static const JSMallocFunctions mf = { jit_host_calloc, jit_host_malloc, jit_host_free, jit_host_realloc, NULL };
    static const char large[] =
        "let fs = []; for (let k = 0; k < 60; k++) { let b = 'let s = 0, j = 1;';"
        " for (let j = 0; j < 40; j++) b += 'for (let i = 0; i < n; i++) s = (s + i * ' + (j + k) + ' + [i, j].length) % 1009;'; fs.push(new Function('n', b + 'return s')) }"
        " for (let r = 0; r < 150; r++) for (const f of fs) f(40);";
    static const char more[] = "for (let i = 0; i < 300000; i++); for (const f of fs) f(40)";
    const size_t limit = 1 << 20;
    JITHost h = { 0 };
    const JSJITMemoryFunctions from = { &h, jit_host_reserve, jit_host_release, jit_host_used };
    JSRuntime *rt = JS_NewRuntime3(&mf, NULL, &from);
    JSContext *ctx;
    int i;

    JS_SetJITMemoryLimit(rt, limit);
    ctx = JS_NewContext(rt);
    JS_FreeValue(ctx, JS_Eval(ctx, large, strlen(large), "<input>", JS_EVAL_TYPE_GLOBAL));
    for (i = 0; i < 1000 && (i < 5 || h.in_use > 2 * limit); i++) /* until the last of them is done */
        JS_FreeValue(ctx, JS_Eval(ctx, more, strlen(more), "<input>", JS_EVAL_TYPE_GLOBAL));
    assert(h.in_use != 0 && h.in_use <= 2 * limit);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    assert(h.reserved == 0 && h.held == 0 && h.in_use == 0);
}
#endif

#if defined(QJS_JIT) && QJS_JIT
/* The same for compiled code, for what was noted for it, and for the object it shares for the literal of a regular expression. */
static void compiled_sites_of_a_freed_context(void)
{
    static const char *const uses[] = {
        "o => o.a", "o => o.f()", "o => { o.a = 2 }", "o => new o.K", "o => o.list.length", "o => o.list.map(x => x)", "o => { for (const x of o.list); }",
        "o => class extends o.K {}", "o => o.ends('ab')",
    };
    static const char made[] =
        "class P { f() { return 'x' } ends(s) { return /b$/.test(s) } } class O extends P { a = 1; list = [1, 2]; K = class { x = 1 } }; new O";
    static const char go[] = "globalThis.seen = new WeakRef(Object.getPrototypeOf(o)); for (let i = 0; i < 20000; i++) use(o); delete globalThis.o; 0";
    static const char look[] = "for (let i = 0; i < 200000; i++); seen.deref() === undefined";
    size_t i;
    int tries, gone;

    for (i = 0; i < sizeof(uses) / sizeof(uses[0]); i++) {
        JSRuntime *rt = JS_NewRuntime();
        JSContext *one, *two;
        JSValue global, v;

        JS_SetNursery(rt, false);
        one = JS_NewContext(rt);
        two = JS_NewContext(rt);
        global = JS_GetGlobalObject(one);
        JS_SetPropertyStr(one, global, "use", JS_Eval(one, uses[i], strlen(uses[i]), "a", 0));
        v = JS_Eval(two, made, strlen(made), "b", 0);
        assert(!JS_IsException(v));
        JS_SetPropertyStr(one, global, "o", v);
        v = JS_Eval(one, go, strlen(go), "a", 0);
        assert(!JS_IsException(v));
        JS_FreeContext(two);
        while (JS_IsJobPending(rt))
            JS_ExecutePendingJob(rt, &two);
        /* a compile that is under way keeps what it was given until it ends */
        for (tries = gone = 0; !gone && tries < 2000; tries++) {
            JS_RunGCWithoutSiteCaches(rt);
            v = JS_Eval(one, look, strlen(look), "a", 0);
            gone = JS_VALUE_GET_TAG(v) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(v);
            while (JS_IsJobPending(rt))
                JS_ExecutePendingJob(rt, &two);
        }
        if (!gone)
            printf("kept by: %s\n", uses[i]);
        assert(gone);
        JS_FreeValue(one, global);
        JS_FreeContext(one);
        JS_FreeRuntime(rt);
    }
}
#endif

/* Each block has a strip after it that must stay as it is. */
#define GUARD 128

static void *guarded_malloc(void *opaque, size_t size)
{
    uint8_t *p = malloc(16 + size + GUARD);

    if (!p)
        return NULL;
    memcpy(p, &size, sizeof(size));
    memset(p + 16 + size, 0xa5, GUARD);
    return p + 16;
}

static void *guarded_calloc(void *opaque, size_t count, size_t size)
{
    void *p = guarded_malloc(opaque, count * size);

    return p ? memset(p, 0, count * size) : NULL;
}

static void guarded_free(void *opaque, void *ptr)
{
    uint8_t *p = ptr;
    size_t size, i;

    if (!p)
        return;
    memcpy(&size, p - 16, sizeof(size));
    for (i = 0; i < GUARD; i++)
        assert(p[size + i] == 0xa5);
    free(p - 16);
}

static void *guarded_realloc(void *opaque, void *ptr, size_t size)
{
    size_t old = 0;
    void *p = guarded_malloc(opaque, size);

    if (p && ptr) {
        memcpy(&old, (uint8_t *)ptr - 16, sizeof(old));
        memcpy(p, ptr, old < size ? old : size);
        guarded_free(opaque, ptr);
    }
    return p;
}

/* The first function of a runtime may need an array that the first scratch block has no room for. */
static void first_scratch_block(void)
{
    static const JSMallocFunctions mf = { guarded_calloc, guarded_malloc, guarded_free, guarded_realloc, NULL };
    static const char statement[] = "a=a+1;";
    char *source = malloc(700 * (sizeof(statement) - 1) + 16);
    int n, i;

    for (n = 560; n < 640; n++) {
        JSRuntime *rt = JS_NewRuntime2(&mf, NULL);
        JSContext *ctx = JS_NewContext(rt);
        char *p = source + sprintf(source, "var a = 1;");
        JSValue v;

        for (i = 0; i < n; i++)
            p += sprintf(p, "%s", statement);
        v = JS_Eval(ctx, source, p - source, "a", JS_EVAL_FLAG_COMPILE_ONLY);
        assert(!JS_IsException(v));
        JS_FreeValue(ctx, v);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
    free(source);
}

int main(void)
{
    large_objects_growing();
    large_store();
    small_parts_of_texts();
    blocks_of_unknown_size();
    external_strings();
    names_like_using();
    native_fields();
    optimized_loops();
    buffers_after_garbage();
    large_blocks_counted();
    async_waits();
    cfunctions();
    sync_call();
#if JS_ENABLE_DEBUGGER
    debugger_eval_in_frame();
#endif
    in_parts(parse_out_of_memory);
    in_parts(resolve_out_of_memory);
    async_call();
    async_call_stack_overflow();
    raw_context_global_var();
    is_array();
    module_serde();
    module_unhandled_rejection();
    dynamic_import_sync_ok();
    dynamic_import_sync_missing();
    dynamic_import_deferred();
    dynamic_import_deferred_reject();
    promise_mark_as_handled();
    promise_then();
    runtime_cstring_free();
    utf16_string();
    weak_map_gc_check();
    promise_hook();
    dump_memory_usage();
    new_errors();
    dom_exception_added_twice();
    large_allocation_accounting();
    backtrace_oom_current_exception();
    backtrace_oom_callsite_array();
    proxy_own_keys_huge_length();
    global_object_prototype();
    slice_string_tocstring();
    immutable_array_buffer();
    shared_array_buffer_growth();
    get_uint8array();
    new_symbol();
    bulk_free_macros();
    detach_array_buffer_free_once();
    typed_array_sort_index_overflow();
    transfer_external_array_buffer();
    resize_external_array_buffer();
    transfer_default_managed_array_buffer();
    get_class_name();
    object_from();
    add_intrinsic_bigint();
    new_typed_array();
    std_eval_interrupt_handler();
    private_symbols();
    new_context_low_memory();
    json_stringify_oom();
    write_object_oom();
    change_case_oom();
    sites_of_a_freed_context();
    write_waiting_functions(0);
    write_waiting_functions(JS_EVAL_FLAG_FOR_WRITE);
    waiting_functions_from_bytecode();
    waiting_functions_that_assign();
    waiting_functions_keep_buffer();
    waiting_functions_share_text();
    module_from_bytecode();
    lazy_function_bodies();
    owned_source();
    owned_file_names();
    bytecode_without_debug();
    small_start();
    first_scratch_block();
    small_arenas();
    compile_leaves_nothing();
    constructor_leaves_nothing();
    gc_min_step();
    lazy_functions_oom();
    function_constants_oom();
    eval_one_block_oom();
    eval_small_block_oom();
    memory_comes_back();
    json_parse_names();
    lazy_builtin_oom();
    large_functions_from_bytecode();
    compiled_program_atoms();
    compiled_program_memory();
    fused_product_release();
    loop_constant_kept();
    nursery_waits();
    nursery_switch();
    own_field_without_nursery();
    empty_objects_without_nursery();
    nursery_in_turn();
    nursery_first_ends();
#if JS_HAVE_THREADS
    collect_on_threads();
    nursery_first_ends_on_threads();
    nursery_on_threads();
#endif
    array_iterator_two_contexts();
    collection_bound();
    deferred_collection();
    leave_runtime();
#if defined(QJS_WASM) && QJS_WASM
    wasm_memory_of_the_host();
#endif
#if defined(QJS_JIT) && QJS_JIT
    jit_keeps_the_stop();
#endif
#if defined(QJS_JIT) && QJS_JIT
    jit_objects_without_a_nursery();
#endif
    names_from_slices();
#if defined(QJS_JIT) && QJS_JIT
    parameter_set_to_undefined();
    captured_parameter_when_leaving();
#endif
#if defined(QJS_JIT) && QJS_JIT && !(defined(QJS_JIT_AHEAD) && QJS_JIT_AHEAD) && !defined(_WIN32)
    jit_memory_of_the_host();
    jit_compiles_within_the_limit();
#endif
#if defined(QJS_JIT) && QJS_JIT
    compiled_sites_of_a_freed_context();
#endif
    return 0;
}
