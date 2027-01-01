// Memory that buffers share, fast entries of host functions and modules of WebAssembly, through quickjs-embed.h. Returns 1 when something is wrong.
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../quickjs-embed.h"

#if defined(_WIN32) || (defined(QJS_JIT_TEST_HOST) && QJS_JIT_TEST_HOST && defined(__x86_64__))
#define FAST_CALLS_OFF 1
#else
#define FAST_CALLS_OFF 0
#endif

static int failed;
#define CHECK(x) do { if (!(x)) { failed = 1; fprintf(stderr, "embed-mem.c:%d: %s\n", __LINE__, #x); } } while (0)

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

// An allocator that knows its blocks: memory of the C library given back to it, or the other way around, does not pass.
typedef struct {
    size_t bytes, blocks, most;
    size_t left; // of the requests until one is refused; 0: none is
} OwnMem;
typedef struct {
    OwnMem *mem;
    size_t size;
} OwnHead;

static void *own_malloc(void *opaque, size_t size)
{
    OwnMem *mem = opaque;
    OwnHead *h;

    if (mem->left != 0 && --mem->left == 0)
        return NULL;
    h = malloc(sizeof(*h) + size);
    if (h == NULL)
        return NULL;
    h->mem = mem;
    h->size = size;
    mem->blocks++;
    mem->bytes += size;
    if (mem->bytes > mem->most)
        mem->most = mem->bytes;
    return h + 1;
}
static void *own_calloc(void *opaque, size_t count, size_t size)
{
    void *p = own_malloc(opaque, count * size);

    return p != NULL ? memset(p, 0, count * size) : NULL;
}
static void own_free(void *opaque, void *ptr)
{
    OwnMem *mem = opaque;
    OwnHead *h;

    if (ptr == NULL)
        return;
    h = (OwnHead *)ptr - 1;
    CHECK(h->mem == mem);
    mem->blocks--;
    mem->bytes -= h->size;
    h->mem = NULL;
    free(h);
}
static void *own_resize(void *opaque, void *ptr, size_t size)
{
    void *p = own_malloc(opaque, size);

    if (ptr != NULL && p != NULL) {
        size_t old = ((OwnHead *)ptr - 1)->size;

        memcpy(p, ptr, old < size ? old : size);
        own_free(opaque, ptr);
    }
    return p;
}
static size_t own_size(const void *ptr)
{
    return ptr != NULL ? ((const OwnHead *)ptr - 1)->size : 0;
}

// Written code is whole or not there, whichever request for memory is refused.
static void written_or_not(void)
{
    static const JSMallocFunctions mf = { own_calloc, own_malloc, own_free, own_resize, own_size };
    static const char text[] = "function f(a) { let t = 'one'; for (const x of a) t += x.name + `<${x.size}>`; return t } class A { m(b) { return b?.c } } f([])";
    OwnMem mem = { 0, 0, 0, 0 };
    JSRuntime *rt = JS_NewRuntime2(&mf, &mem);
    JSContext *ctx = JS_NewContext(rt);
    JSValue v = JS_Eval(ctx, text, sizeof(text) - 1, "written.js", JS_EVAL_FLAG_COMPILE_ONLY);
    size_t size = 0, whole_size, at, refused = 0;
    uint8_t *whole, *b;

    CHECK(!JS_IsException(v));
    js_free(ctx, JS_WriteObject(ctx, &size, v, JS_WRITE_OBJ_BYTECODE)); // compiles what waits for its first call
    whole = JS_WriteObject(ctx, &whole_size, v, JS_WRITE_OBJ_BYTECODE);
    CHECK(whole != NULL);
    for (at = 1;; at++) {
        bool all;

        mem.left = at;
        b = JS_WriteObject(ctx, &size, v, JS_WRITE_OBJ_BYTECODE);
        all = mem.left != 0;
        mem.left = 0;
        if (b != NULL)
            CHECK(size == whole_size && memcmp(b, whole, size) == 0);
        else
            JS_FreeValue(ctx, JS_GetException(ctx));
        js_free(ctx, b);
        if (all)
            break;
        refused += b == NULL;
    }
    CHECK(refused > 2);
    js_free(ctx, whole);
    JS_FreeValue(ctx, v);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    CHECK(mem.blocks == 0);
}

// All that a runtime needs comes from the allocator it was given, and goes back there.
static void own_allocator(void)
{
    static const JSMallocFunctions mf = { own_calloc, own_malloc, own_free, own_resize, NULL };
    OwnMem mem = { 0, 0, 0, 0 };
    JSMallocFunctions sized = mf;
    JSRuntime *rt;
    JSContext *ctx;
    QJSStore *s;
    JSValue v;
    size_t before;
    int nursery;

    sized.js_malloc_usable_size = own_size;
    for (nursery = 0; nursery < 2; nursery++) {
        rt = JS_NewRuntime2(nursery ? &mf : &sized, &mem);
        CHECK(rt != NULL && JS_SetNursery(rt, nursery) == 0);
        ctx = JS_NewContext(rt);
        // buffers, large and small, those that are kept for the next one too
        before = mem.bytes;
        v = run(ctx, "var large = new ArrayBuffer(4 << 20); large");
        CHECK(mem.bytes >= before + (4 << 20));
        s = JS_GetArrayBufferStore(ctx, v);
        CHECK(s != NULL && JS_StoreLength(s) == 4 << 20);
        JS_StoreUnref(s);
        JS_FreeValue(ctx, v);
        CHECK(num(ctx, "large = null; let n = 0; for (let i = 0; i < 2000; i++) n += new Uint8Array(i % 300).length; n") > 0);
        CHECK(num(ctx, "let b = new ArrayBuffer(8, { maxByteLength: 1 << 20 }); b.resize(1 << 19); b.transfer(100).byteLength") == 100);
        // a match that needs a deep stack
        mem.most = mem.bytes;
        before = mem.bytes;
        CHECK(num(ctx, "/^(?:(a)|(b))*$/.exec('ab'.repeat(1 << 15) + 'c') === null ? 1 : 0") == 1);
        CHECK(mem.most >= before + (1 << 20));
        // collections of many objects in circles, some of which stay
        CHECK(num(ctx, "let kept = []; for (let i = 0; i < 200000; i++) { let a = { i }, b = { a }; a.b = b; if (i % 10 == 0) kept.push(a); } kept.length") == 20000);
        JS_RunGC(rt);
        CHECK(num(ctx, "kept.every((a, i) => a.i == i * 10 && a.b.a == a) ? 1 : 0") == 1);
        // calls from the host need slots
        v = run(ctx, "(a) => a + 1");
        JS_FreeValue(ctx, v);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        CHECK(mem.blocks == 0 && mem.bytes == 0);
    }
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
    CHECK(vi.offset == 4 && vi.byte_length == 8 && vi.type == JS_TYPED_ARRAY_INT32 && JS_VALUE_GET_PTR(vi.buffer) == JS_VALUE_GET_PTR(a) && !JS_IsViewLengthTracking(v));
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

// Garbage that only a collection finds does not end a program that has room for what it uses, with a collector that works in pieces or not.
static void garbage_near_limit(void)
{
    static const char *const live[] = { "[1, 2, 3, 4, 5]", "new Float64Array(256)" };
    static const char *const garbage[] = { "[1, 2, 3, 4, 5, 6, 7, 8]", "new Uint8Array(20000)", "'x'.repeat(3000)" };
    static const int bytes[] = { 300, 20000, 3000 };
    size_t i, j, k;

    for (i = 0; i < 2 * 2 * 3; i++) {
        JSRuntime *rt = JS_NewRuntime();
        JSContext *ctx = JS_NewContext(rt);
        JSMemoryUsage use;
        char src[300];

        j = i / 2 % 2;
        k = i / 4;
        if (i % 2)
            JS_SetGCPieces(rt, 1000);
        snprintf(src, sizeof(src), "var kept = []; for (let i = 0; i < %d; i++) kept.push(%s); kept.length", j ? 6000 : 80000, live[j]);
        CHECK(num(ctx, src) == (j ? 6000 : 80000));
        JS_RunGC(rt);
        JS_ComputeMemoryUsage(rt, &use);
        JS_SetMemoryLimit(rt, (size_t)use.malloc_size * 5 / 4);
        snprintf(src, sizeof(src), "var n = 0; for (let i = 0; i < %d; i++) { const a = { d: %s }; a.b = { a }; n++ } n", (64 << 20) / bytes[k], garbage[k]);
        CHECK(num(ctx, src) == (64 << 20) / bytes[k]);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
}

// ---- fast entries

typedef struct Str { const char *data; uint32_t length; } Str;
static uint32_t nslow, nfast;
// Compiled code made `n` calls, all by the fast entry where there are fast calls.
static bool only_fast(uint32_t n) { return FAST_CALLS_OFF ? nslow == n && nfast == 0 : nslow == 0 && nfast == n; }
static QJSHostState state;
static JSValue slots[4096];
static JSContext *cur;
static const void *the_data;

static double arg(const QJSHostCall *c, unsigned i)
{
    double d = 0;

    if (i < c->argc)
        JS_ToFloat64(cur, &d, c->argv[i]);
    return d;
}

static void slow_sum(const QJSHostCall *c)
{
    nslow++;
    CHECK(c->data == the_data);
    c->implicit[0] = JS_NewFloat64(cur, arg(c, 0) + arg(c, 1) + arg(c, 2) + arg(c, 3) + arg(c, 4));
}
static double fast_sum(JSValue *self, int32_t a, uint32_t b, double d, float f, int64_t l, QJSFastOptions *o)
{
    nfast++;
    if (!JS_IsObject(*self) || o->host_state != &state || o->data != the_data || state.ctx != cur)
        failed = 1;
    return a + (double)b + d + f + l;
}
static double fast_sum2(JSValue *self, double a, double b) { nfast++; return a + b; }

static void slow_kind(const QJSHostCall *c)
{
    size_t n = 0;
    const char *s = JS_ToCStringLen(cur, &n, c->argv[0]);

    nslow++;
    c->implicit[0] = JS_NewInt32(cur, (int)n * 1000 + (n ? (unsigned char)s[n - 1] : 0) + (JS_ToBool(cur, c->argv[1]) ? 500 : 0));
    JS_FreeCString(cur, s);
}
static int32_t fast_kind(JSValue *self, const Str *s, bool b)
{
    nfast++;
    return (int)s->length * 1000 + (s->length ? (unsigned char)s->data[s->length - 1] : 0) + (b ? 500 : 0);
}

static int payload = 77;
// a slot holds its value without a count
static void result(const QJSHostCall *c, JSValue v) { c->implicit[0] = v; qjs_uncount(JS_GetRuntime(cur), v); }
static void slow_ptr(const QJSHostCall *c) { nslow++; c->implicit[0] = JS_NewInt32(cur, JS_IsObject(c->argv[0]) ? payload : -1); }
static uint32_t fast_ptr(JSValue *self, int *p) { nfast++; return (uint32_t)*p; }

// the results that do not fit an int, and the smallest type
static void slow_u32(const QJSHostCall *c) { nslow++; c->implicit[0] = JS_NewFloat64(cur, arg(c, 0) + 4294967000.0); }
static uint32_t fast_u32(JSValue *self, uint8_t a) { nfast++; return a + 4294967000u; }
static void slow_u64(const QJSHostCall *c) { nslow++; c->implicit[0] = JS_NewFloat64(cur, arg(c, 0) + 18446744073709549568.0); }
static uint64_t fast_u64(JSValue *self, uint64_t a) { nfast++; return a + 18446744073709549568ull; }
static void slow_i64(const QJSHostCall *c) { nslow++; c->implicit[0] = JS_NewFloat64(cur, 0 - arg(c, 0)); }
static int64_t fast_i64(JSValue *self, int64_t a) { nfast++; return -a; }
static void slow_f32(const QJSHostCall *c) { nslow++; c->implicit[0] = JS_NewFloat64(cur, (float)arg(c, 0)); }
static float fast_f32(JSValue *self, float a) { nfast++; return a; }
static void slow_not(const QJSHostCall *c) { nslow++; c->implicit[0] = JS_NewBool(cur, !JS_ToBool(cur, c->argv[0])); }
static bool fast_not(JSValue *self, bool a) { nfast++; return !a; }
// values of both kinds in another order than their registers
static double mix(double a, int32_t b, double c, int64_t d, bool e, float f) { return a - 2.0 * b + c / 2 - 4.0 * d + (e ? 5 : 0) + 6 * f; }
static void slow_mix(const QJSHostCall *c) { nslow++; c->implicit[0] = JS_NewFloat64(cur, mix(arg(c, 0), arg(c, 1), arg(c, 2), arg(c, 3), JS_ToBool(cur, c->argv[4]), arg(c, 5))); }
static double fast_mix(JSValue *self, double a, int32_t b, double c, int64_t d, bool e, float f)
{
    nfast++;
    if (!JS_IsObject(*self) || state.ctx != cur || state.ctx_slot != JS_GetContextHostSlot(cur))
        failed = 1;
    return mix(a, b, c, d, e, f);
}
static void slow_inc(const QJSHostCall *c) { nslow++; c->implicit[0] = JS_NewInt32(cur, (int32_t)((uint32_t)arg(c, 0) + 1)); }
static int32_t fast_inc(JSValue *self, int32_t a) { nfast++; return (int32_t)((uint32_t)a + 1); }
// bytes that the program has in a buffer
static uint8_t shared_bytes[8];
static void slow_poke(const QJSHostCall *c) { nslow++; shared_bytes[0] = (uint8_t)arg(c, 0); }
static void fast_poke(JSValue *self, int32_t a) { nfast++; shared_bytes[0] = (uint8_t)a; }
// the value itself
static void slow_is(const QJSHostCall *c) { nslow++; c->implicit[0] = JS_NewBool(cur, arg(c, 0) == 3 && JS_IsObject(c->argv[1])); }
static bool fast_is(JSValue *self, int32_t a, JSValue *v) { nfast++; return a == 3 && JS_IsObject(*v); }
static void slow_nothing(const QJSHostCall *c) { nslow++; }
static void fast_nothing(JSValue *self) { nfast++; }

// more arguments than there are registers, of every kind, in an order that puts each kind on the stack; the results differ for every mistake
#define MANY_ARGS double a, int32_t b, double c, int64_t d, bool e, float f, int32_t g, double h, uint32_t i, double j, uint8_t k, double l, double m, float n, double o, float p, int32_t q, bool r, int64_t s
static double many(MANY_ARGS)
{
    return a + 2.0 * b + 3 * c + 4.0 * d + (e ? 5 : 0) + 6 * f + 7.0 * g + 8 * h + 9.0 * i + 10 * j + 11.0 * k + 12 * l + 13 * m + 14 * n + 15 * o + 16 * p + 17.0 * q + (r ? 18 : 0) + 19.0 * s;
}
static void slow_many(const QJSHostCall *c)
{
    nslow++;
    c->implicit[0] = JS_NewFloat64(cur, many(arg(c, 0), arg(c, 1), arg(c, 2), arg(c, 3), JS_ToBool(cur, c->argv[4]), arg(c, 5), arg(c, 6), arg(c, 7), arg(c, 8), arg(c, 9), arg(c, 10), arg(c, 11),
                                                  arg(c, 12), arg(c, 13), arg(c, 14), arg(c, 15), arg(c, 16), JS_ToBool(cur, c->argv[17]), arg(c, 18)));
}
static double fast_many(JSValue *self, MANY_ARGS, JSValue *v, QJSFastOptions *opt)
{
    nfast++;
    if (!JS_IsObject(*self) || !JS_IsObject(*v) || opt->host_state != &state || JS_VALUE_GET_INT(*opt->data) != 1234)
        failed = 1;
    return many(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q, r, s);
}
// integers, the last ones and a string and a pointer on the stack
static int32_t ints(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f, int32_t g, bool h, int32_t i) { return a - 2 * b + 3 * c - 4 * d + 5 * e - 6 * f + 7 * g - (h ? 8 : 0) + 9 * i; }
static void slow_ints(const QJSHostCall *c)
{
    size_t n = 0;
    const char *s = JS_ToCStringLen(cur, &n, c->argv[9]);

    nslow++;
    JS_FreeCString(cur, s);
    c->implicit[0] = JS_NewInt32(cur, ints(arg(c, 0), arg(c, 1), arg(c, 2), arg(c, 3), arg(c, 4), arg(c, 5), arg(c, 6), JS_ToBool(cur, c->argv[7]), arg(c, 8)) + (int)n * 1000 + payload);
}
static int32_t fast_ints(JSValue *self, int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f, int32_t g, bool h, int32_t i, const Str *s, int *p)
{
    nfast++;
    return ints(a, b, c, d, e, f, g, h, i) + (int)s->length * 1000 + *p;
}
// 64-bit integers that are BigInts in JS
static void slow_big(const QJSHostCall *c)
{
    int64_t v = 0;

    nslow++;
    if (JS_ToBigInt64(cur, &v, c->argv[0]) == 0)
        result(c, JS_NewBigInt64(cur, v));
    else
        JS_FreeValue(cur, JS_GetException(cur));
}
static int64_t fast_big(JSValue *self, int64_t v) { nfast++; return v; }
static void slow_ubig(const QJSHostCall *c)
{
    int64_t v = 0;

    nslow++;
    if (JS_ToBigInt64(cur, &v, c->argv[0]) == 0)
        result(c, JS_NewBigUint64(cur, (uint64_t)v));
    else
        JS_FreeValue(cur, JS_GetException(cur));
}
static uint64_t fast_ubig(JSValue *self, uint64_t v) { nfast++; return v; }
// pointers as results
static int numbers[4] = { 5, 6, 7, 8 };
static void slow_at(const QJSHostCall *c)
{
    int i = (int)arg(c, 0);

    nslow++;
    result(c, i < 0 ? JS_NULL : JS_NewHostData(cur, &numbers[i & 3], JS_NULL));
}
static void slow_deref(const QJSHostCall *c) { nslow++; c->implicit[0] = JS_NewInt32(cur, **(int **)((char *)JS_VALUE_GET_PTR(c->argv[0]) + QJS_OBJECT_DATA_OFFSET)); }
static int *fast_at(JSValue *self, int32_t i) { nfast++; return i < 0 ? NULL : &numbers[i & 3]; }

#define T(...) (const uint8_t[]){ QJS_FAST_VALUE, ##__VA_ARGS__ }
#define ENTRY(f, r, ...) { (const void *)f, QJS_FAST_##r, sizeof(T(__VA_ARGS__)), false, T(__VA_ARGS__) }

static const QJSHostTemplate base_t, derived_t, other_t;
static const QJSHostTemplate *const base_chain[] = { &base_t }, *const derived_chain[] = { &base_t, &derived_t }, *const other_chain[] = { &other_t };
static const QJSHostTemplate base_t = { 0, 1, base_chain }, derived_t = { 1, 5, derived_chain }, other_t = { 0, 1, other_chain };

static void def(JSContext *ctx, const char *name, QJSHostFn *fn)
{
    JSValue owner = JS_NewHostData(ctx, fn, JS_NULL), f;
    JSAtom a = JS_NewAtom(ctx, name);

    fn->data = JS_UNDEFINED;
    f = JS_NewHostFunction(ctx, fn, owner, a, 0);
    CHECK(!JS_IsException(f));
    global(ctx, name, f);
    JS_FreeValue(ctx, f);
    JS_FreeValue(ctx, owner);
    JS_FreeAtom(ctx, a);
}

// Runs `body` as a hot function until compiled code has taken the fast entry, and compares what it gives with `want` each time.
static void hot(JSContext *ctx, const char *body, double want, bool compiled)
{
    char src[1024];
    int i;

    nslow = nfast = 0;
    snprintf(src, sizeof(src), "globalThis.h = function (n) { let r = 0; for (let i = 0; i < n; i++) r = %s; return r; }; 0", body);
    JS_FreeValue(ctx, run(ctx, src));
    for (i = 0; i < 400 && !(nfast > 0 && i > 20); i++) {
        double d = num(ctx, "h(3000)");

        if (d != want && !(isnan(d) && isnan(want))) {
            fprintf(stderr, "%s: %.17g, not %.17g (%u slow, %u fast)\n", body, d, want, nslow, nfast);
            failed = 1;
            return;
        }
    }
    /* where C functions are called through a routine that changes the calling convention, there are only ordinary calls */
    if (compiled && nfast == 0 && !FAST_CALLS_OFF) {
        fprintf(stderr, "%s: the fast entry was never taken\n", body);
        failed = 1;
    }
}

static void fast(void)
{
    const QJSFastFn sum[] = {
        ENTRY(fast_sum, FLOAT64, QJS_FAST_INT32, QJS_FAST_UINT32, QJS_FAST_FLOAT64, QJS_FAST_FLOAT32, QJS_FAST_INT64, QJS_FAST_OPTIONS),
        ENTRY(fast_sum2, FLOAT64, QJS_FAST_FLOAT64, QJS_FAST_FLOAT64),
    }, kind[] = { ENTRY(fast_kind, INT32, QJS_FAST_ONE_BYTE_STRING, QJS_FAST_BOOL) }, ptr[] = { ENTRY(fast_ptr, UINT32, QJS_FAST_POINTER) },
        u32[] = { ENTRY(fast_u32, UINT32, QJS_FAST_UINT8) }, u64[] = { ENTRY(fast_u64, UINT64, QJS_FAST_UINT64) }, i64[] = { ENTRY(fast_i64, INT64, QJS_FAST_INT64) },
        f32[] = { ENTRY(fast_f32, FLOAT32, QJS_FAST_FLOAT32) }, not[] = { ENTRY(fast_not, BOOL, QJS_FAST_BOOL) }, nothing[] = { ENTRY(fast_nothing, VOID) }, inc[] = { ENTRY(fast_inc, INT32, QJS_FAST_INT32) },
        poke[] = { ENTRY(fast_poke, VOID, QJS_FAST_INT32) }, is[] = { ENTRY(fast_is, BOOL, QJS_FAST_INT32, QJS_FAST_VALUE) },
        mixed[] = { ENTRY(fast_mix, FLOAT64, QJS_FAST_FLOAT64, QJS_FAST_INT32, QJS_FAST_FLOAT64, QJS_FAST_INT64, QJS_FAST_BOOL, QJS_FAST_FLOAT32) };
    QJSHostFn fns[] = {
        { slow_sum, JS_UNDEFINED, sum, 2 }, { slow_kind, JS_UNDEFINED, kind, 1 }, { slow_ptr, JS_UNDEFINED, ptr, 1 }, { slow_u32, JS_UNDEFINED, u32, 1 }, { slow_u64, JS_UNDEFINED, u64, 1 }, { slow_i64, JS_UNDEFINED, i64, 1 },
        { slow_f32, JS_UNDEFINED, f32, 1 }, { slow_not, JS_UNDEFINED, not, 1 }, { slow_nothing, JS_UNDEFINED, nothing, 1 }, { slow_i64, JS_UNDEFINED, i64, 1, &base_t },
        { slow_mix, JS_UNDEFINED, mixed, 1 }, { slow_inc, JS_UNDEFINED, inc, 1 }, { slow_is, JS_UNDEFINED, is, 1 }, { slow_poke, JS_UNDEFINED, poke, 1 },
    };
    static const char *const names[] = { "sum", "kind", "ptr", "u32", "u64", "i64", "f32", "not", "nothing", "method", "mix", "inc", "is", "poke" };
    JSRuntime *rt = JS_NewRuntime();
    const char *why = NULL;
    JSContext *ctx;
    JSValue v;
    bool jit;
    double want = 0;
    size_t i;
    int pass;

    state.top = state.base = slots + 2;
    state.limit = slots + 4096;
    JS_SetHostState(rt, &state);
    cur = ctx = JS_NewContext(rt);
    the_data = &fns[0].data;
    jit = JS_JITIsRunning(rt, &why);
    CHECK(jit ? why == NULL : why != NULL);
    for (i = 0; i < sizeof(fns) / sizeof(fns[0]); i++)
        def(ctx, names[i], &fns[i]);
    global(ctx, "bytes", v = JS_NewUint8Array(ctx, shared_bytes, sizeof(shared_bytes), NULL, NULL, false));
    JS_FreeValue(ctx, v);
    global(ctx, "ext", v = JS_NewHostData(ctx, &payload, JS_NULL));
    JS_FreeValue(ctx, v);
    global(ctx, "o1", v = JS_NewHostObject(ctx, &base_t, JS_NULL));
    JS_FreeValue(ctx, v);
    global(ctx, "o5", v = JS_NewHostObject(ctx, &derived_t, JS_NULL));
    JS_FreeValue(ctx, v);
    global(ctx, "bad", v = JS_NewHostObject(ctx, &other_t, JS_NULL));
    JS_FreeValue(ctx, v);

    for (i = 0; i < 3000; i++)
        want = mix((double)i / 2, (int)i + 1, want, i, i > 5, 0.25f);
    // a host that knows no context yet, and one that knows this one
    for (pass = 0; pass < 2; pass++) {
        state.ctx = pass ? ctx : NULL;
        state.ctx_slot = pass ? JS_GetContextHostSlot(ctx) : NULL;
        hot(ctx, "sum(-1, 4000000000, 0.5, 0.25, 9007199254740000 - 1)", 9007203254739998.75, jit);
        hot(ctx, "sum(1, 2, 3, 4, 5)", 15, jit);
        hot(ctx, "sum(1.5, 2)", 3.5, jit);
        hot(ctx, "sum(NaN, i)", NAN, jit);
        // values without the type go the ordinary way, in the same code
        hot(ctx, "i === n - 1 ? sum('10', 2.5, 3, 4, 5) : sum(1, 2, 3, 4, 5)", 24.5, jit);
        hot(ctx, "i === n - 1 ? sum(2 ** 31, -1, 3, 4, 5.5) : sum(1, 2, 3, 4, 5)", 2147483659.5, jit);
        hot(ctx, "sum(1)", 1, false);
        CHECK(nfast == 0);
        hot(ctx, "sum(4e-320, 0)", 4e-320, false);
        hot(ctx, "kind('abc', true)", 3599, jit);
        hot(ctx, "kind('', false)", 0, jit);
        hot(ctx, "kind(['x\\u20ac', 'caf\\u00e9'.slice(0, 3), 'abcdefghijklmnopqrstuvwxyz'.slice(1, 20), 'ab' + 'c'][i & 3], false)", 3099, jit);
        hot(ctx, "ptr(ext)", 77, jit);
        hot(ctx, "ptr(i === n - 1 ? null : ext)", -1, jit);
        hot(ctx, "ptr(i === n - 1 ? {} : ext)", 77, jit);
        hot(ctx, "u32(255)", 4294967255.0, jit);
        hot(ctx, "u32(i === n - 1 ? 256 : 1)", 4294967256.0, jit);
        hot(ctx, "u64(0)", 18446744073709549568.0, jit);
        hot(ctx, "u64(i === n - 1 ? 2 ** 60 : 0) > 0 ? 1 : 0", 1, jit);
        hot(ctx, "i64(5)", -5, jit);
        hot(ctx, "i64(1e15)", -1e15, jit);
        hot(ctx, "1 / i64(0)", INFINITY, jit && false);
        hot(ctx, "f32(0.1)", (float)0.1, jit);
        hot(ctx, "f32(NaN)", NAN, jit);
        hot(ctx, "f32(0)", 0, jit);
        hot(ctx, "not(i < n) ? 1 : 2", 2, jit);
        hot(ctx, "nothing() === undefined ? 1 : 0", 1, jit);
        JS_FreeValue(ctx, run(ctx, "for (const o of [o1, o5, bad]) o.m = method"));
        hot(ctx, "o1.m(3)", -3, jit);
        hot(ctx, "o5.m(3)", -3, jit);
        hot(ctx, "(() => { try { return (i === n - 1 ? bad : o5).m(3) } catch (e) { return e instanceof TypeError ? 9 : 8 } })()", 9, false);
        hot(ctx, "(() => { try { return method(3) } catch (e) { return e instanceof TypeError ? 9 : 8 } })()", 9, false);
        CHECK(nfast == 0);
        hot(ctx, "mix(i / 2, i + 1, r, i, i > 5, 0.25)", want, jit);
        CHECK(state.top == state.base);
        hot(ctx, "mix(i / 2, i + 1, r, i, i > 5, i === n - 1 ? '0.25' : 0.25)", want, jit);
        hot(ctx, "inc(r)", 3000, jit);
        hot(ctx, "inc(i === 2999 ? 2 ** 31 - 1 : i)", INT32_MIN, jit);
        hot(ctx, "nothing.call(o1) === undefined && inc.call(null, i) > i ? 1 : 0", 1, false);
        hot(ctx, "(bytes[0] = 1, bytes[0]) + (poke(i & 7), bytes[0])", 8, jit);
        hot(ctx, "is(3, o1) && !is(3, i) && !is(i | 4, o1) ? 1 : 0", 1, jit);
        CHECK(state.ctx == (pass ? ctx : NULL));
    }
    CHECK(state.top == state.base);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

#define BIG_ENTRY(f, r, ...) { (const void *)f, QJS_FAST_##r, sizeof(T(__VA_ARGS__)), true, T(__VA_ARGS__) }

// Arguments on the stack, BigInts, and pointers as results.
static void fast_wide(void)
{
    const QJSFastFn many_e[] = { ENTRY(fast_many, FLOAT64, QJS_FAST_FLOAT64, QJS_FAST_INT32, QJS_FAST_FLOAT64, QJS_FAST_INT64, QJS_FAST_BOOL, QJS_FAST_FLOAT32, QJS_FAST_INT32, QJS_FAST_FLOAT64, QJS_FAST_UINT32,
        QJS_FAST_FLOAT64, QJS_FAST_UINT8, QJS_FAST_FLOAT64, QJS_FAST_FLOAT64, QJS_FAST_FLOAT32, QJS_FAST_FLOAT64, QJS_FAST_FLOAT32, QJS_FAST_INT32, QJS_FAST_BOOL, QJS_FAST_INT64, QJS_FAST_VALUE, QJS_FAST_OPTIONS) },
        ints_e[] = { ENTRY(fast_ints, INT32, QJS_FAST_INT32, QJS_FAST_INT32, QJS_FAST_INT32, QJS_FAST_INT32, QJS_FAST_INT32, QJS_FAST_INT32, QJS_FAST_INT32, QJS_FAST_BOOL, QJS_FAST_INT32,
        QJS_FAST_ONE_BYTE_STRING, QJS_FAST_POINTER) },
        big_e[] = { BIG_ENTRY(fast_big, INT64, QJS_FAST_INT64) }, ubig_e[] = { BIG_ENTRY(fast_ubig, UINT64, QJS_FAST_UINT64) }, at_e[] = { ENTRY(fast_at, POINTER, QJS_FAST_INT32) },
        ptr_e[] = { ENTRY(fast_ptr, UINT32, QJS_FAST_POINTER) };
    QJSHostFn fns[] = { { slow_many, JS_UNDEFINED, many_e, 1 }, { slow_ints, JS_UNDEFINED, ints_e, 1 }, { slow_big, JS_UNDEFINED, big_e, 1 }, { slow_ubig, JS_UNDEFINED, ubig_e, 1 }, { slow_at, JS_UNDEFINED, at_e, 1 }, { slow_deref, JS_UNDEFINED, ptr_e, 1 } };
    static const char *const names[] = { "many", "ints", "big", "ubig", "at", "ptr" };
    static const char *const small[] = { "0n", "-1n", "140737488355327n", "-140737488355328n" }, *const large[] = { "140737488355328n", "-140737488355329n", "9223372036854775807n", "-9223372036854775808n" };
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx;
    JSValue v;
    char src[256];
    bool jit;
    size_t i;

    state.top = state.base = slots + 2;
    JS_SetHostState(rt, &state);
    cur = ctx = JS_NewContext(rt);
    state.ctx = ctx;
    state.ctx_slot = JS_GetContextHostSlot(ctx);
    jit = JS_JITIsRunning(rt, NULL);
    for (i = 0; i < sizeof(fns) / sizeof(fns[0]); i++)
        def(ctx, names[i], &fns[i]);
    fns[0].data = JS_NewInt32(ctx, 1234);
    global(ctx, "ext", v = JS_NewHostData(ctx, &payload, JS_NULL));
    JS_FreeValue(ctx, v);
    global(ctx, "o1", v = JS_NewHostObject(ctx, &base_t, JS_NULL));
    JS_FreeValue(ctx, v);

    // types known when it is compiled, values that say theirs, and one value at the end that has another
#define REST ", 5, i > 5, 0.25, -6, i / 4, 4000000000, 0.75, 200, 1.5, -2.5, 0.5, i / 8, -0.25, -7, true, "
    hot(ctx, "many(i / 2, i + 1, 1.25" REST "i, o1)", many(1499.5, 3000, 1.25, 5, true, 0.25f, -6, 749.75, 4000000000u, 0.75, 200, 1.5, -2.5, 0.5f, 374.875, -0.25f, -7, true, 2999), jit);
    JS_FreeValue(ctx, run(ctx, "globalThis.mix = [0.5, 3, 1.25, -4]; 0"));
    hot(ctx, "many(mix[0], mix[1], mix[2]" REST "mix[3], o1)", many(0.5, 3, 1.25, 5, true, 0.25f, -6, 749.75, 4000000000u, 0.75, 200, 1.5, -2.5, 0.5f, 374.875, -0.25f, -7, true, -4), jit);
    hot(ctx, "many(mix[0], mix[1], mix[2]" REST "i === n - 1 ? '9' : mix[3], o1)", many(0.5, 3, 1.25, 5, true, 0.25f, -6, 749.75, 4000000000u, 0.75, 200, 1.5, -2.5, 0.5f, 374.875, -0.25f, -7, true, 9), jit);
    hot(ctx, "ints(i, 2, 3, 4, 5, 6, 7, i > 5, mix[1], 'abc', ext)", ints(2999, 2, 3, 4, 5, 6, 7, true, 3) + 3077, jit);
    hot(ctx, "ints(i, 2, 3, 4, 5, 6, 7, i > 5, mix[1], i === n - 1 ? '\\u20acx' : 'abc', ext)", ints(2999, 2, 3, 4, 5, 6, 7, true, 3) + 4077, jit);

    for (i = 0; i < 4; i++) {
        snprintf(src, sizeof(src), "globalThis.s = %s; globalThis.w = %s; 0", small[i], large[i]);
        JS_FreeValue(ctx, run(ctx, src));
        hot(ctx, "big(s) === s && typeof big(s) === 'bigint' ? 1 : 0", 1, jit);
        hot(ctx, "big(w) === w ? 1 : 0", 1, jit);
        hot(ctx, "ubig(s) === BigInt.asUintN(64, s) && ubig(w) === BigInt.asUintN(64, w) ? 1 : 0", 1, false);
    }
    hot(ctx, "big(BigInt(i) * 3037000500n) === BigInt(i) * 3037000500n ? 1 : 0", 1, jit);
    JS_FreeValue(ctx, run(ctx, "globalThis.u = [0n, 1n << 47n, (1n << 63n) - 1n, 1n << 63n, (1n << 64n) - 1n]; 0"));
    hot(ctx, "ubig(u[i % 5]) === u[i % 5] ? 1 : 0", 1, jit);
    CHECK(nslow == 0 || !jit || nfast != 0 || FAST_CALLS_OFF);
    // what is no BigInt with 64 bits goes the ordinary way
    hot(ctx, "big(i === n - 1 ? (1n << 64n) + 5n : 5n) === 5n ? 1 : 0", 1, jit);
    hot(ctx, "big(i === n - 1 ? 1n << 63n : -(1n << 63n)) === -(1n << 63n) ? 1 : 0", 1, jit);
    hot(ctx, "ubig(i === n - 1 ? 1n << 64n : 0n) === 0n ? 1 : 0", 1, jit);
    hot(ctx, "ubig(i === n - 1 ? -1n : (1n << 64n) - 1n) === (1n << 64n) - 1n ? 1 : 0", 1, jit);
    hot(ctx, "big(i === n - 1 ? 5 : 5n) === undefined ? 1 : 0", 1, false);

    hot(ctx, "ptr(at(i & 3))", 8, jit);
    hot(ctx, "at(-1 - i) === null ? 1 : 0", 1, jit);
    hot(ctx, "at(0) !== at(0) ? 1 : 0", 1, jit);
    // the objects are made while others are alive only in the compiled code, and are collected
    JS_SetGCThreshold(rt, 4096);
    hot(ctx, "(() => { const a = at(i), b = { x: i, y: big((1n << 60n) + BigInt(i)) }, c = at(i + 1); return ptr(a) + ptr(c) * 10 + (b.x === i && b.y === (1n << 60n) + BigInt(i) ? 100 : 0) })()", 8 + 50 + 100, jit);
    // one that cannot be made is an exception of the call
    JS_SetGCThreshold(rt, 1 << 20);
    hot(ctx, "at(i) === null ? 1 : 0", 0, jit);
    {
        JSMemoryUsage use;

        static const char fill[] = "fill(4e5)";

        // the script may not catch that one
        JS_FreeValue(ctx, run(ctx, "globalThis.fill = function (n) { const a = new Array(n).fill(null); for (let i = 0; i < n; i++) a[i] = at(i); return a.length; }; fill(4e5)"));
        JS_RunGC(rt);
        JS_ComputeMemoryUsage(rt, &use);
        JS_SetMemoryLimit(rt, (size_t)use.malloc_size + (8 << 20));
        nslow = nfast = 0;
        v = JS_Eval(ctx, fill, sizeof(fill) - 1, "<test>", 0);
        JS_SetMemoryLimit(rt, 0);
        CHECK(JS_IsException(v) && JS_HasException(ctx));
        CHECK(!jit || ((nfast > 1000 || FAST_CALLS_OFF) && nslow + nfast < 400000));
        JS_FreeValue(ctx, JS_GetException(ctx));
        CHECK(num(ctx, "ptr(at(2))") == 7);
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

// Code compiled ahead: the functions are other ones then, and so may be their entries.
static double fast_sum_other(JSValue *self, double a, int32_t b) { nfast++; return a + b; }

static void fast_saved(void)
{
#if defined(QJS_JIT) && QJS_JIT
    static const char path[] = "embed-mem.code", links[] = "embed-mem.code.links";
    static const char src[] = "globalThis.f = function (n) { let r = 0; for (let i = 0; i < n; i++) r += sum(i, 0.5); return r; };"
        "globalThis.g = function (n) { let r = 0; for (let i = 0; i < n; i++) r += ptr(at(i & 3)) + (big(1n << 50n) === 1n << 50n ? 1 : 0); return r; };"
        "globalThis.h = function (n) { let r = 0; for (let i = 0; i < n; i++) r += o1.m(i); return r; }; o1.m = m; for (let i = 0; i < 60; i++) f(1000), g(1000), h(1000); 0";
    const QJSFastFn sum_e[] = { ENTRY(fast_sum2, FLOAT64, QJS_FAST_FLOAT64, QJS_FAST_FLOAT64) }, sum_o[] = { ENTRY(fast_sum_other, FLOAT64, QJS_FAST_FLOAT64, QJS_FAST_INT32) },
        big_e[] = { BIG_ENTRY(fast_big, INT64, QJS_FAST_INT64) }, at_e[] = { ENTRY(fast_at, POINTER, QJS_FAST_INT32) }, ptr_e[] = { ENTRY(fast_ptr, UINT32, QJS_FAST_POINTER) },
        m_e[] = { ENTRY(fast_inc, INT32, QJS_FAST_INT32) };
    int pass;

    // 0: learn; 1: the same functions, in another place; 2: `sum` has another entry; 3: it has none, and `m` wants no template
    for (pass = 0; pass < 4; pass++) {
        QJSHostFn fns[] = { { slow_sum, JS_UNDEFINED, pass == 2 ? sum_o : sum_e, pass != 3 }, { slow_big, JS_UNDEFINED, big_e, 1 }, { slow_at, JS_UNDEFINED, at_e, 1 }, { slow_deref, JS_UNDEFINED, ptr_e, 1 }, { slow_inc, JS_UNDEFINED, m_e, 1, pass == 3 ? NULL : &base_t } };
        static const char *const names[] = { "sum", "big", "at", "ptr", "m" };
        JSRuntime *rt = JS_NewRuntime();
        JSContext *ctx;
        JSValue v;
        size_t i;

        if (pass == 0 ? JS_StartJITTraining(rt, NULL) != 0 : JS_LoadJITCode(rt, path) != 0) {
#ifndef _WIN32 // there code cannot be saved from inside a program
            CHECK(pass == 0 && !JS_JITIsRunning(rt, NULL));
#endif
            JS_FreeRuntime(rt);
            break;
        }
        state.top = state.base = slots + 2;
        JS_SetHostState(rt, &state);
        cur = ctx = JS_NewContext(rt);
        state.ctx = ctx;
        state.ctx_slot = JS_GetContextHostSlot(ctx);
        for (i = 0; i < sizeof(fns) / sizeof(fns[0]); i++)
            def(ctx, names[i], &fns[i]);
        the_data = &fns[0].data;
        global(ctx, "o1", v = JS_NewHostObject(ctx, &base_t, JS_NULL));
        JS_FreeValue(ctx, v);
        JS_FreeValue(ctx, run(ctx, src));
        nslow = nfast = 0;
        CHECK(num(ctx, "f(1000)") == 500000);
        printf("saved %d: sum %u slow, %u fast", pass, nslow, nfast);
        CHECK(pass < 2 ? only_fast(1000) : nslow == 1000 && nfast == 0);
        nslow = nfast = 0;
        CHECK(num(ctx, "g(1000)") == 7500);
        printf("; pointers and BigInts %u slow, %u fast", nslow, nfast);
        CHECK(only_fast(3000));
        nslow = nfast = 0;
        CHECK(num(ctx, "h(1000)") == 500500);
        printf("; a method %u slow, %u fast\n", nslow, nfast);
        CHECK(pass < 3 ? only_fast(1000) : nslow == 1000 && nfast == 0);
        if (pass == 0)
            CHECK(JS_WriteJITCode(rt, path) == 0);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
    remove(path);
    remove(links);
#endif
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

        // a shared one: its store makes the memory again, here and in another runtime, but only with what it was made with
        {
            static uint8_t bytes[65536];
            QJSStore *sh, *sh2, *fake;
            struct { int64_t max; bool wide; } wrong[] = { { -1, false }, { 0, false }, { 2, false }, { 4, false }, { 65536, false }, { INT64_MAX, false },
                                                           { INT64_MIN, false }, { 3 + (1LL << 32), false }, { 3, true } };

            v = run(ctx, "globalThis.shm = new WebAssembly.Memory({ initial: 1, maximum: 3, shared: true }); new Int32Array(shm.buffer)[5] = 55; shm");
            CHECK(JS_GetWasmMemoryInfo(v, &max, &wide) && max == 3 && !wide);
            JS_FreeValue(ctx, v);
            v = run(ctx, "shm.buffer");
            sh = JS_GetArrayBufferStore(ctx, v);
            sh2 = JS_GetArrayBufferStore(ctx, v);
            JS_GetBufferInfo(v, &bi);
            CHECK(sh != NULL && sh == sh2 && JS_StoreIsShared(sh) && JS_StoreLength(sh) == 65536 && bi.shared && !bi.detachable && bi.data == JS_StoreData(sh));
            JS_StoreUnref(sh2);
            JS_FreeValue(ctx, v);
            for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
                w = JS_NewWasmMemoryObject(ctx2, sh, wrong[i].max, wrong[i].wide);
                CHECK(JS_IsException(w) && threw(ctx2, "TypeError"));
            }
            // no other store will do, also not one that says it has the same bytes
            fake = JS_NewStore(JS_StoreData(sh), 65536, 0, true, NULL, NULL);
            CHECK(JS_IsException(JS_NewWasmMemoryObject(ctx2, fake, 3, false)) && threw(ctx2, "TypeError"));
            JS_StoreUnref(fake);
            fake = JS_NewStore(bytes, sizeof(bytes), 0, true, NULL, NULL);
            CHECK(JS_IsException(JS_NewWasmMemoryObject(ctx2, fake, 3, false)) && threw(ctx2, "TypeError"));
            JS_StoreUnref(fake);
            CHECK(JS_IsException(JS_NewWasmMemoryObject(ctx2, NULL, 3, false)) && threw(ctx2, "TypeError"));
            CHECK(JS_IsException(JS_NewWasmMemoryObject(ctx, s, -1, false)) && threw(ctx, "TypeError"));

            global(ctx2, "shm", w = JS_NewWasmMemoryObject(ctx2, sh, 3, false));
            CHECK(JS_GetWasmMemoryInfo(w, &max, &wide) && max == 3 && !wide);
            JS_FreeValue(ctx2, w);
            CHECK(num(ctx2, "shm instanceof WebAssembly.Memory && shm.buffer instanceof SharedArrayBuffer && Object.isFrozen(shm.buffer) ? new Int32Array(shm.buffer)[5]++ : 0") == 55);
            CHECK(num(ctx, "new Int32Array(shm.buffer)[5]") == 56);
            // it grows for both, and the store of the shorter buffer makes one of the present size
            CHECK(num(ctx2, "shm.grow(1)") == 1 && num(ctx, "shm.buffer.byteLength") == 131072);
            CHECK(num(ctx, "try { shm.grow(2); 0 } catch (e) { e instanceof RangeError ? 1 : 0 }") == 1);
            w = JS_NewWasmMemoryObject(ctx2, sh, 3, false);
            CHECK(!JS_IsException(w));
            global(ctx2, "again", w);
            JS_FreeValue(ctx2, w);
            JS_StoreUnref(sh);
            CHECK(num(ctx2, "again.buffer.byteLength") == 131072 && num(ctx2, "new Int32Array(again.buffer)[5]") == 56);
        }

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
    own_allocator();
    written_or_not();
    buffers();
    no_memory();
    garbage_near_limit();
    fast();
    fast_wide();
    fast_saved();
    wasm();
    puts(failed ? "embed-mem: FAILED" : "embed-mem: ok");
    return failed;
}
