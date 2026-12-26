// Memory that buffers share and modules of WebAssembly, through quickjs-embed.h. Returns 1 when something is wrong.
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../quickjs-embed.h"

static int failed;
#define CHECK(x) do { if (!(x)) { failed = 1; fprintf(stderr, "embed_mem.c:%d: %s\n", __LINE__, #x); } } while (0)

static JSValue run(JSContext *ctx, const char *src)
{
    JSValue v = JS_Eval(ctx, src, strlen(src), "<test>", 0);

    if (JS_IsException(v)) {
        JSValue e = JS_GetException(ctx);
        const char *s = JS_ToCString(ctx, e);

        failed = 1;
        fprintf(stderr, "exception: %s\n  in: %s\n", s ? s : "?", src);
        JS_FreeCString(ctx, s);
        JS_FreeValue(ctx, e);
        return JS_UNDEFINED;
    }
    return v;
}

static double num(JSContext *ctx, const char *src)
{
    JSValue v = run(ctx, src);
    double d = NAN;

    JS_ToFloat64(ctx, &d, v);
    JS_FreeValue(ctx, v);
    return d;
}

// The name and the text of the pending exception.
static bool threw(JSContext *ctx, const char *want)
{
    JSValue e = JS_GetException(ctx);
    const char *s = JS_ToCString(ctx, e);
    bool ok = s != NULL && strstr(s, want) != NULL;

    if (!ok)
        fprintf(stderr, "threw %s, not %s\n", s ? s : "?", want);
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, e);
    return ok;
}

static void global(JSContext *ctx, const char *name, JSValueConst v)
{
    JSValue g = JS_GetGlobalObject(ctx);

    JS_SetPropertyStr(ctx, g, name, JS_DupValue(ctx, v));
    JS_FreeValue(ctx, g);
}

// ---- buffers

static int nfreed;
static void freed(void *data, size_t len, void *opaque)
{
    CHECK(len == 16 && opaque == &nfreed);
    __atomic_fetch_add(&nfreed, 1, __ATOMIC_SEQ_CST);
    free(data);
}

static void *let_go(void *s)
{
    JS_StoreUnref(s);
    return NULL;
}

static void on_thread(void *(*fn)(void *), void *arg)
{
    pthread_t t;

    CHECK(pthread_create(&t, NULL, fn, arg) == 0);
    pthread_join(t, NULL);
}

static int nreal;
static void *own_realloc(JSRuntime *rt, void *opaque, void *ptr, size_t size)
{
    CHECK(opaque == &nreal);
    if (size == 0) {
        nreal++;
        free(ptr);
        return NULL;
    }
    return realloc(ptr, size);
}

static void buffers(void)
{
    JSRuntime *rt = JS_NewRuntime(), *rt2 = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt), *ctx2 = JS_NewContext(rt2);
    QJSStore *s, *s2;
    QJSBufferInfo bi;
    QJSViewInfo vi;
    JSValue a, b, c, v, k;
    uint8_t *data;

    // two buffers over one store
    s = JS_NewStore(calloc(1, 16), 16, 0, false, freed, &nfreed);
    a = JS_NewArrayBufferFromStore(ctx, s);
    b = JS_NewArrayBufferFromStore(ctx, s);
    JS_StoreUnref(s);
    global(ctx, "a", a);
    global(ctx, "b", b);
    CHECK(num(ctx, "new Uint8Array(a)[3] = 42; new Uint8Array(b)[3]") == 42);
    s2 = JS_GetArrayBufferStore(ctx, b);
    CHECK(s2 == s && JS_StoreLength(s) == 16 && JS_StoreMaxLength(s) == 16 && !JS_StoreIsShared(s) && !JS_StoreIsResizable(s));
    CHECK(num(ctx, "const t = a.transfer(); a.detached && b.byteLength === 16 && new Uint8Array(t)[3] === 42 ? 1 : 0") == 1);
    // another length: a copy
    CHECK(num(ctx, "const t2 = b.transfer(20); new Uint8Array(t2)[3] + new Uint8Array(t2)[19] + t2.byteLength") == 62);
    CHECK(((uint8_t *)JS_StoreData(s))[3] == 42);
    JS_StoreUnref(s2);
    JS_FreeValue(ctx, a);
    JS_FreeValue(ctx, b);

    // the engine's own memory outlives the buffer, the runtime and the thread
    a = run(ctx, "globalThis.own = new ArrayBuffer(8); new Uint8Array(own).fill(7); own");
    data = JS_StoreData(s = JS_GetArrayBufferStore(ctx, a));
    JS_GetBufferInfo(a, &bi);
    CHECK(bi.data == data && bi.length == 8 && !bi.detached && bi.detachable && !bi.shared);
    JS_FreeValue(ctx, a);

    // keys
    k = JS_NewString(ctx, "key");
    JS_SetDetachKey(ctx, a = run(ctx, "globalThis.keyed = new ArrayBuffer(4)"), k);
    CHECK(JS_DetachWithKey(ctx, a, JS_UNDEFINED) < 0 && threw(ctx, "TypeError"));
    CHECK(num(ctx, "try { keyed.transfer(); 0 } catch (e) { e instanceof TypeError && !keyed.detached ? 1 : 0 }") == 1);
    JS_RunGC(rt);
    CHECK(JS_DetachWithKey(ctx, a, k) == 0 && num(ctx, "keyed.detached ? 1 : 0") == 1);
    JS_GetBufferInfo(a, &bi);
    CHECK(bi.detached && bi.data == NULL && bi.length == 0 && JS_GetArrayBufferStore(ctx, a) == NULL);
    JS_FreeValue(ctx, a);
    JS_FreeValue(ctx, k);
    // a key that refers to the buffer is a cycle
    a = run(ctx, "globalThis.cyc = new ArrayBuffer(4); globalThis.key = { cyc }; cyc");
    k = run(ctx, "key");
    JS_SetDetachKey(ctx, a, k);
    JS_FreeValue(ctx, a);
    JS_FreeValue(ctx, k);
    JS_FreeValue(ctx, run(ctx, "delete globalThis.cyc; delete globalThis.key"));
    JS_RunGC(rt);

    // views
    a = run(ctx, "globalThis.rab = new ArrayBuffer(16, { maxByteLength: 64 })");
    v = JS_NewTypedArrayView(ctx, a, 4, 2, JS_TYPED_ARRAY_INT32);
    JS_GetViewInfo(v, &vi);
    CHECK(vi.offset == 4 && vi.byte_length == 8 && vi.type == JS_TYPED_ARRAY_INT32 && vi.buffer == a && !JS_IsViewLengthTracking(v));
    b = JS_NewTrackingView(ctx, a, 4, JS_TYPED_ARRAY_UINT8);
    c = JS_NewTrackingView(ctx, a, 8, -1);
    CHECK(JS_IsViewLengthTracking(b) && JS_IsViewLengthTracking(c) && !JS_IsViewLengthTracking(a) && !JS_IsViewLengthTracking(JS_NULL));
    JS_FreeValue(ctx, run(ctx, "rab.resize(32)"));
    JS_GetViewInfo(b, &vi);
    CHECK(vi.byte_length == 28);
    JS_GetViewInfo(c, &vi);
    CHECK(vi.byte_length == 24 && vi.type == -1);
    JS_FreeValue(ctx, run(ctx, "rab.resize(6)"));
    JS_GetViewInfo(v, &vi);
    CHECK(vi.byte_length == 0 && vi.data == NULL);
    JS_GetViewInfo(c, &vi);
    CHECK(vi.byte_length == 0 && vi.data == NULL);
    s2 = JS_GetArrayBufferStore(ctx, a);
    CHECK(JS_StoreIsResizable(s2) && JS_StoreLength(s2) == 6 && JS_StoreMaxLength(s2) == 64);
    data = JS_StoreData(s2);
    JS_FreeValue(ctx, run(ctx, "new Uint8Array(rab)[5] = 9; rab.resize(5); rab.resize(64)"));
    CHECK(JS_StoreData(s2) == data && JS_StoreLength(s2) == 64 && data[5] == 0);
    JS_StoreUnref(s2);
    JS_FreeValue(ctx, v);
    v = JS_NewTypedArrayView(ctx, a, 1, 1, JS_TYPED_ARRAY_INT32);
    CHECK(JS_IsException(v) && threw(ctx, "RangeError"));
    v = JS_NewTypedArrayView(ctx, a, 0, 17, JS_TYPED_ARRAY_INT32);
    CHECK(JS_IsException(v) && threw(ctx, "RangeError"));
    v = JS_NewTypedArrayView(ctx, JS_UNDEFINED, 0, 1, JS_TYPED_ARRAY_INT32);
    CHECK(JS_IsException(v) && threw(ctx, "TypeError"));
    JS_FreeValue(ctx, a);
    JS_FreeValue(ctx, b);
    JS_FreeValue(ctx, c);

    CHECK(num(ctx, "const z = new ArrayBuffer(0, { maxByteLength: 0 }); z.resize(0); z.resizable && z.maxByteLength === 0 && z.slice(0).byteLength === 0 ? 1 : 0") == 1);

    // no bytes at all
    s2 = JS_NewStore(NULL, 0, 0, false, NULL, NULL);
    global(ctx, "none", a = JS_NewArrayBufferFromStore(ctx, s2));
    CHECK(num(ctx, "none.byteLength + (none.detached ? 1 : 0) + new Uint8Array(none).length") == 0);
    JS_FreeValue(ctx, a);
    JS_StoreUnref(s2);

    // memory with a function of the program: called once, by the last one
    a = JS_NewArrayBuffer(ctx, calloc(1, 8), 8, 0, own_realloc, &nreal, false);
    s2 = JS_GetArrayBufferStore(ctx, a);
    CHECK(JS_StoreLength(s2) == 8);
    JS_FreeValue(ctx, a);
    JS_RunGC(rt);
    CHECK(nreal == 0);
    JS_StoreUnref(s2);
    CHECK(nreal == 1);

    // a shared one in two runtimes, which grows in both
    a = run(ctx, "globalThis.sab = new SharedArrayBuffer(8, { maxByteLength: 32 }); globalThis.su = new Uint8Array(sab); sab");
    s2 = JS_GetArrayBufferStore(ctx, a);
    CHECK(JS_StoreIsShared(s2));
    b = JS_NewArrayBufferFromStore(ctx2, s2);
    global(ctx2, "sab", b);
    JS_FreeValue(ctx2, b);
    CHECK(num(ctx2, "sab.grow(24); new Uint8Array(sab)[20] = 5; sab.byteLength") == 24);
    JS_GetBufferInfo(a, &bi);
    CHECK(bi.length == 24 && bi.shared && !bi.detachable);
    CHECK(num(ctx, "sab.byteLength + su.length + su[20]") == 53);
    CHECK(num(ctx, "try { sab.grow(20); 0 } catch (e) { e instanceof RangeError ? 1 : 0 }") == 1);
    CHECK(num(ctx, "let n = 0; for (let i = 0; i < 100000; i++) n += sab.byteLength; n") == 2400000);
    JS_FreeValue(ctx, a);
    JS_StoreUnref(s2);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    CHECK(num(ctx2, "new Uint8Array(sab)[20]") == 5);
    JS_FreeContext(ctx2);
    JS_FreeRuntime(rt2);
    CHECK(((uint8_t *)JS_StoreData(s))[7] == 7);
    on_thread(let_go, s);
    CHECK(nfreed == 1);
}

// Only the memory for one buffer is missing: the program goes on.
static void no_memory(void)
{
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);

    JS_SetMemoryLimit(rt, 64 << 20);
    CHECK(num(ctx, "let n = 0; for (const f of [() => new ArrayBuffer(1 << 30), () => new Uint8Array(1 << 29), () => new ArrayBuffer(8, { maxByteLength: 1 << 30 })"
                   ".resize(1 << 30), () => new ArrayBuffer(8).transfer(1 << 30)]) try { f() } catch (e) { if (e instanceof RangeError) n++; else throw e } n") == 4);
    CHECK(num(ctx, "let m = 0; for (let i = 0; i < 2000; i++) m += new ArrayBuffer(1 << 20).byteLength; m") == 2000.0 * (1 << 20));
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

// ---- WebAssembly

static int allow = 1, nasked;
static int may_compile(JSContext *ctx, void *opaque)
{
    CHECK(opaque == &allow);
    nasked++;
    if (allow < 0)
        JS_ThrowRangeError(ctx, "from the hook");
    return allow;
}

static void wasm(void)
{
    // (module (func (export "f") (result i32) i32.const 42))
    static const char bytes[] = "globalThis.bytes = new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,2,1,0,7,5,1,1,102,0,0,10,6,1,4,0,65,42,11]); 0";
    JSRuntime *rt = JS_NewRuntime(), *rt2 = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt), *ctx2 = JS_NewContext(rt2);
    QJSWasmModule *m;
    QJSBufferInfo bi;
    QJSStore *s;
    int64_t max = 0;
    bool wide = true;
    size_t len = 0;
    JSValue v, w;

    JS_FreeValue(ctx, run(ctx, bytes));
    if (num(ctx, "typeof WebAssembly === 'object' ? 1 : 0") == 1) {
        v = run(ctx, "globalThis.m = new WebAssembly.Module(bytes)");
        m = JS_GetWasmModule(ctx, v);
        CHECK(m != NULL && JS_GetWasmModule(ctx, v) == m && JS_GetWasmModule(ctx, JS_NULL) == NULL);
        JS_WasmModuleRef(m);
        CHECK(JS_WasmModuleBytes(m, &len) != NULL && len == 34);
        // the same runtime, and another one, also when the first is gone
        global(ctx, "m2", w = JS_NewWasmModuleObject(ctx, m));
        CHECK(JS_GetWasmModule(ctx, w) == m);
        JS_FreeValue(ctx, w);
        JS_FreeValue(ctx, v);
        CHECK(num(ctx, "m2 instanceof WebAssembly.Module ? new WebAssembly.Instance(m2).exports.f() : 0") == 42);

        JS_SetWasmCodegenHook(rt, may_compile, &allow);
        CHECK(num(ctx, "new WebAssembly.Instance(new WebAssembly.Module(bytes)).exports.f()") == 42 && nasked == 1);
        allow = 0;
        CHECK(num(ctx, "try { new WebAssembly.Module(bytes); 0 } catch (e) { e instanceof WebAssembly.CompileError && /disallowed/.test(e.message) ? 1 : 0 }") == 1);
        CHECK(num(ctx, "WebAssembly.validate(bytes) ? 1 : 0") == 1);
        JS_FreeValue(ctx, run(ctx, "globalThis.r = 0; WebAssembly.instantiate(bytes).catch(e => { r = e instanceof WebAssembly.CompileError ? 1 : 2 }); 0"));
        for (JSContext *c; JS_ExecutePendingJob(rt, &c) > 0;)
            ;
        CHECK(num(ctx, "r") == 1);
        allow = -1;
        CHECK(num(ctx, "try { new WebAssembly.Module(bytes); 0 } catch (e) { e instanceof RangeError ? 1 : 0 }") == 1);

        // memories
        v = run(ctx, "globalThis.mem = new WebAssembly.Memory({ initial: 1, maximum: 3 })");
        CHECK(JS_GetWasmMemoryInfo(v, &max, &wide) && max == 3 && !wide);
        JS_FreeValue(ctx, v);
        v = run(ctx, "new WebAssembly.Memory({ initial: 1 })");
        CHECK(JS_GetWasmMemoryInfo(v, &max, &wide) && max == -1 && !JS_GetWasmMemoryInfo(JS_TRUE, &max, &wide));
        JS_FreeValue(ctx, v);
        v = run(ctx, "globalThis.old = mem.buffer; new Uint8Array(old)[9] = 9; old");
        JS_GetBufferInfo(v, &bi);
        CHECK(bi.length == 65536 && !bi.detachable && JS_DetachWithKey(ctx, v, JS_UNDEFINED) < 0 && threw(ctx, "TypeError"));
        s = JS_GetArrayBufferStore(ctx, v);
        CHECK(s != NULL && JS_StoreData(s) == bi.data && JS_StoreLength(s) == 65536);
        w = JS_NewWasmMemoryObject(ctx, s, 3, false);
        CHECK(JS_IsException(w) && threw(ctx, "TypeError"));
        CHECK(num(ctx, "mem.grow(1); old.detached && mem.buffer.byteLength === 131072 ? new Uint8Array(mem.buffer)[9] : 0") == 9);
        JS_FreeValue(ctx, v);

        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        // the memory and the module live on
        CHECK(((uint8_t *)JS_StoreData(s))[9] == 9);
        JS_StoreUnref(s);
        global(ctx2, "m", v = JS_NewWasmModuleObject(ctx2, m));
        JS_FreeValue(ctx2, v);
        JS_WasmModuleUnref(m);
        CHECK(num(ctx2, "new WebAssembly.Instance(m).exports.f()") == 42);
    } else {
        CHECK(JS_GetWasmModule(ctx, JS_NULL) == NULL);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
    JS_FreeContext(ctx2);
    JS_FreeRuntime(rt2);
}

int main(void)
{
    buffers();
    no_memory();
    wasm();
    puts(failed ? "embed_mem: FAILED" : "embed_mem: ok");
    return failed;
}
