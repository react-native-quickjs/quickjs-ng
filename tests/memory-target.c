/* The memory target (JS_SetMemoryTarget), the question to the host when memory runs out (JS_SetMemoryHandler), and what a script can catch.
   memory-target-test [-v] [MODE [PART]]: numbers; without them all, one after the other */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../quickjs.h"

#define MB ((size_t)1 << 20)
static int bad, tests, verbose;
static const char *what, *mode;
#define CHECK(x, ...) do { tests++; if (!(x)) { bad++; printf("FAIL %s (%s), line %d: %s: ", what, mode, __LINE__, #x); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* the most that was in use, and what is */
static size_t most, used;
static void *count(void *p, size_t size)
{
    if (p != NULL) {
        *(size_t *)p = size;
        used += size;
        if (used > most)
            most = used;
        return (char *)p + 16;
    }
    return NULL;
}
static void *m_malloc(void *o, size_t size) { return count(malloc(size + 16), size); }
static void *m_calloc(void *o, size_t n, size_t size) { return count(calloc(1, n * size + 16), n * size); }
static void m_free(void *o, void *p) { if (p) { used -= *(size_t *)((char *)p - 16); free((char *)p - 16); } }
static void *m_realloc(void *o, void *p, size_t size)
{
    size_t old = p ? *(size_t *)((char *)p - 16) : 0;
    void *q = realloc(p ? (char *)p - 16 : NULL, size + 16);

    if (q == NULL)
        return NULL;
    used -= old;
    return count(q, size);
}
static size_t m_size(const void *p) { return p ? *(size_t *)((char *)p - 16) : 0; }

typedef struct Asked { int n; JSMemoryAction action; size_t step, last_used, last_limit; void *cache; int most; } Asked;
static JSMemoryAction asked(JSRuntime *rt, size_t in_use, size_t *limit, void *opaque)
{
    Asked *a = opaque;

    a->n++;
    a->last_used = in_use;
    a->last_limit = *limit;
    if (a->most != 0 && a->n > a->most)
        return JS_MEMORY_STOP;
    if (a->action == JS_MEMORY_RAISE)
        *limit += a->step;
    if (a->action == JS_MEMORY_RETRY && a->cache != NULL) {
        js_free_rt(rt, a->cache);
        a->cache = NULL;
    }
    return a->action;
}

static int pieces, deferred, bounded;
static JSContext *start(size_t target, size_t limit)
{
    static const JSMallocFunctions mf = { m_calloc, m_malloc, m_free, m_realloc, m_size };
    JSRuntime *rt;

    used = most = 0;
    rt = JS_NewRuntime2(&mf, NULL);
    if (rt == NULL)
        abort();
    if (pieces)
        JS_SetGCPieces(rt, pieces);     /* the stack VM refuses */
    if (deferred)
        JS_SetGCDeferred(rt, true, 0);
    if (bounded)
        JS_SetGCBound(rt, true);
    JS_SetMemoryTarget(rt, target);
    JS_SetMemoryLimit(rt, limit);
    return JS_NewContext(rt);
}
static void end(JSContext *ctx)
{
    JSRuntime *rt = JS_GetRuntime(ctx);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    CHECK(used == 0, "%zu bytes are left", used);
}
/* The result as a number; -1: an error that the script could not catch, -2: another one */
static double run(JSContext *ctx, const char *src)
{
    JSValue v = JS_Eval(ctx, src, strlen(src), "test.js", JS_EVAL_TYPE_GLOBAL);
    double d = -3;

    if (JS_IsException(v)) {
        JSValue e = JS_GetException(ctx);
        const char *s = JS_ToCString(ctx, e);

        d = JS_IsUncatchableError(e) || JS_IsNull(e) ? -1 : -2;
        if (verbose || d == -2)
            printf("  %s (%s): %s\n", what, mode, s ? s : "?");
        JS_FreeCString(ctx, s);
        JS_FreeValue(ctx, e);
    } else {
        JS_ToFloat64(ctx, &d, v);
        JS_FreeValue(ctx, v);
    }
    return d;
}

/* Garbage in cycles, far more than the target, with live data that fits */
#define GARBAGE "globalThis.live = []; for (let i = 0; i < %d; i++) live.push({ i, s: 'live' + i });" \
    "let n = 0; for (let i = 0; i < 400000; i++) { const a = { i }, b = { a, t: [i] }; a.b = b; n += b.t[0] === i; } n"
static void garbage(size_t target, int objects, double times)
{
    char src[400];
    JSContext *ctx = start(target, 0);

    what = "garbage";
    snprintf(src, sizeof(src), GARBAGE, objects);
    CHECK(run(ctx, src) == 400000, "ended early");
    if (verbose)
        printf("  %s (%s): target %.1f MB, most %.2f MB, stage %d\n", what, mode, target / 1e6, most / 1e6, JS_GetMemoryStage(JS_GetRuntime(ctx)));
    CHECK(most < target * times, "%zu in use, target %zu", most, target);
    end(ctx);
}

#define GROWS "globalThis.all = []; let r = 0, z = 0; try { for (let i = 0; i < 300; i++) { const t = []; for (let j = 0; j < 1000; j++) t.push({ i, a: [i, j] }); all.push(t); r += t.length; } } catch { z = 7; } finally { z += 0; } r + z"
#define AFTER "globalThis.all = null; let s = 0; for (const x of [1, 2, 3].map(x => ({ x }))) s += x.x; s"
/* At the limit nothing can be compiled: the host has to raise it first. */
static void after(JSContext *ctx, bool target)
{
    if (!target)
        JS_SetMemoryLimit(JS_GetRuntime(ctx), JS_GetMallocSize(JS_GetRuntime(ctx)) + MB);
    CHECK(run(ctx, AFTER) == 6, "the runtime cannot be used any more");
}
/* Live data that does not fit: it ends, does not hang, and the runtime can be used again */
static void grows(bool target)
{
    size_t mb = 6 * MB;
    Asked a = { 0 };
    JSContext *ctx;
    JSRuntime *rt;

    what = target ? "grows past the target" : "grows past the limit";
    ctx = start(target ? mb : 0, target ? 0 : mb);
    CHECK(run(ctx, GROWS) == -1, "it goes on");
    CHECK(most < mb * 2, "%zu in use", most);
    after(ctx, target);
    end(ctx);

    ctx = start(target ? mb : 0, target ? 0 : mb); rt = JS_GetRuntime(ctx);
    a.action = JS_MEMORY_STOP;
    JS_SetMemoryHandler(rt, asked, &a);
    CHECK(run(ctx, GROWS) == -1, "it goes on");
    CHECK(a.n >= 1 && a.last_limit == mb, "asked %d times, limit %zu", a.n, a.last_limit);
    after(ctx, target);
    end(ctx);

    memset(&a, 0, sizeof(a));
    ctx = start(target ? mb : 0, target ? 0 : mb); rt = JS_GetRuntime(ctx);
    a.action = JS_MEMORY_RAISE; a.step = 4 * MB;
    JS_SetMemoryHandler(rt, asked, &a);
    CHECK(run(ctx, GROWS) == 3e5, "it does not go on");
    CHECK(a.n >= 2 && a.n < 40, "asked %d times", a.n);
    after(ctx, target);
    end(ctx);

    /* the cache is freed once, and nothing the second time */
    memset(&a, 0, sizeof(a));
    ctx = start(target ? mb : 0, target ? 0 : mb); rt = JS_GetRuntime(ctx);
    a.action = JS_MEMORY_RETRY; a.cache = js_malloc_rt(rt, 2 * MB);
    JS_SetMemoryHandler(rt, asked, &a);
    CHECK(run(ctx, GROWS) == -1, "it goes on");
    CHECK(a.n >= 2 && a.cache == NULL, "asked %d times", a.n);
    after(ctx, target);
    end(ctx);

    /* raised once: the script ends at the second question */
    memset(&a, 0, sizeof(a));
    ctx = start(target ? mb : 0, target ? 0 : mb); rt = JS_GetRuntime(ctx);
    a.action = JS_MEMORY_RAISE; a.step = MB; a.most = 1;
    JS_SetMemoryHandler(rt, asked, &a);
    CHECK(run(ctx, GROWS) == -1, "it goes on");
    CHECK(a.n >= 2, "asked %d times", a.n);
    end(ctx);
}

/* The memory goes up and down around each border */
static void stages(void)
{
    static const char fill[] = "{ const t = []; for (let i = 0; i < 2000; i++) t.push({ i, a: [i] }); all.push(t); } all.length", less[] = "all.pop(); all.length";
    JSContext *ctx = start(16 * MB, 0);
    JSRuntime *rt = JS_GetRuntime(ctx);
    int stage = 0, seen = 0, turns = 0, i, round;

    what = "stages";
    run(ctx, "globalThis.all = []; 0");
    CHECK(JS_GetMemoryStage(rt) == 0, "stage %d", JS_GetMemoryStage(rt));
    for (round = 0; round < 2; round++) {
        for (i = 0; i < 400 && JS_GetMemoryStage(rt) < 3; i++) {
            if (run(ctx, fill) < 0)
                break;
            seen |= 1 << JS_GetMemoryStage(rt);
            turns += JS_GetMemoryStage(rt) != stage;
            stage = JS_GetMemoryStage(rt);
        }
        CHECK(stage == 3, "stage %d after %d", stage, i);
        for (i = 0; i < 400 && run(ctx, less) > 0; i++) {
            JS_RunGC(rt);
            turns += JS_GetMemoryStage(rt) != stage;
            stage = JS_GetMemoryStage(rt);
        }
        CHECK(stage == 0, "stage %d after it was let go", stage);
    }
    CHECK(turns <= 12, "%d changes", turns);
    JS_SetMemoryTarget(rt, 0);
    CHECK(run(ctx, "for (let i = 0; i < 2e5; i++) all.push({ i, a: [i] }); all.length") == 2e5, "stopped without a target");
    CHECK(JS_GetMemoryStage(rt) == 0, "stage %d", JS_GetMemoryStage(rt));
    end(ctx);
}

/* One request that is too large, where a little is left */
static void large(bool target)
{
    static const char *const src[] = {
        "'x'.repeat(5e7) + 'y'", "new ArrayBuffer(5e7)", "new Array(2e7).fill(0)", "'ab'.repeat(3e6).split('').join('cdefghi')", "Array.from({ length: 1e7 }, () => 1)",
        "let s = '\\u1234'; for (;;) s = s + s + 'x'", "const a = []; for (;;) a.push(1)", "JSON.stringify('\\u0001'.repeat(8e6))", "new Uint8Array(4e7)",
        "new ArrayBuffer(100, { maxByteLength: 6e7 }).resize(5e7)", "new ArrayBuffer(1000).transfer(5e7)", "Uint8Array.fromBase64('AAAA'.repeat(4e6))",
    };
    char s[400];
    size_t i;

    what = target ? "a large request, target" : "a large request, limit";
    for (i = 0; i < sizeof(src) / sizeof(src[0]); i++) {
        JSContext *ctx = start(target ? 16 * MB : 0, target ? 24 * MB : 16 * MB);
        double r;

        snprintf(s, sizeof(s), "globalThis.keep = 'kept'; (() => { try { %s; return 1; } catch (e) { return e instanceof RangeError ? 2 : 3; } })()", src[i]);
        r = run(ctx, s);
        CHECK(r == 2, "%s: %g", src[i], r);
        CHECK(run(ctx, "keep === 'kept' && [1, 2].map(x => x * 2)[1]") == 4, "%s: afterwards", src[i]);
        end(ctx);
    }
}

/* Compiled code goes and comes back while it makes objects: the memory in use passes the borders again and again */
#define COMPILED "class A { constructor(i) { this.i = i; } get() { return this.i + 1; } } class B extends A { constructor(i) { super(i); this.b = i; } }" \
    "const C = A.bind(null); let n = 0, all = [];" \
    "for (let i = 0; i < 360000; i++) { const x = i %% 3 ? new C(i) : new B(i); n += x.get() - i; all.push(x); if (all.length > %d) all = []; } n"
static void compiled(void)
{
    char src[800];
    size_t mb;
    int questions = 0, n;

    what = "compiled";
    /* how many objects are as large as the target depends on the build: more of them until one comes near */
    for (n = 11000; n <= 29000 && questions == 0; n += 6000) for (mb = 2; mb <= 8; mb += 2) {
        JSContext *ctx = start(mb * MB, 0);
        Asked a = { 0, JS_MEMORY_RAISE, 64 << 10 };         /* so that the target stays near what is in use */

        JS_SetMemoryHandler(JS_GetRuntime(ctx), asked, &a);
        snprintf(src, sizeof(src), COMPILED, (int)mb * n);
        CHECK(run(ctx, src) == 360000, "target %d MB", (int)mb);
        questions += a.n;
        end(ctx);
    }
    CHECK(questions > 0, "none came near its target");
}

/* Data that repeats its values takes less while memory is tight, and is the same data. `wide`: the text has a character of 16 bits. */
#define ROWS "globalThis.read = JSON.parse('[' + Array.from({ length: 4000 }, (_, i) => `{\"id\":${i},\"state\":\"active\",\"kind\":\"customer\",\"city\":\"Rotterdam\",\"one\":\"%s\"}`).join() + ']'); read.length"
static size_t rows(bool tight, bool wide)
{
    JSContext *ctx = start(tight ? 32 * MB : 0, 0);
    JSRuntime *rt = JS_GetRuntime(ctx);
    char src[500];
    size_t before, after;

    run(ctx, "globalThis.fill = new ArrayBuffer(28.5 * 2 ** 20); 0");
    JS_RunGC(rt);
    CHECK(JS_GetMemoryStage(rt) == (tight ? 2 : 0), "stage %d", JS_GetMemoryStage(rt));
    before = used;
    snprintf(src, sizeof(src), ROWS, wide ? "\\u20ac" : "e");
    CHECK(run(ctx, src) == 4000, "ended early");
    JS_RunGC(rt);
    after = used;
    CHECK(run(ctx, "let ok = 0; for (const [i, x] of read.entries()) { x.city += '!'; ok += x.id === i && x.state === 'active' && x.kind === 'customer' && "
              "x.city === 'Rotterdam!' && (x.one === 'e' || x.one === '\\u20ac'); } ok") == 4000, "other data");
    end(ctx);
    return after - before;
}
static void repeats(void)
{
    int wide;

    what = "repeated values";
    for (wide = 0; wide < 2; wide++) {
        size_t all = rows(false, wide), shared = rows(true, wide);

        if (verbose)
            printf("  %s (%s): %zu bytes, tight %zu\n", what, mode, all, shared);
        CHECK(shared + 4000 * 3 * 24 < all, "%zu bytes, tight %zu", all, shared);
    }
}

int main(int argc, char **argv)
{
    static const struct { const char *name; int pieces, deferred, bounded; } modes[] = {
        { "in one stop", 0, 0, 0 }, { "pieces", 1000, 0, 0 }, { "deferred", 0, 1, 0 }, { "bounded", 0, 0, 1 }, { "pieces, bounded", 300, 0, 1 },
    };
    size_t i;
    int part = 0, only = -1;

    setvbuf(stdout, NULL, _IOLBF, 1000);
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    if (argc > 1 + verbose)
        only = atoi(argv[1 + verbose]);
    if (argc > 2 + verbose)
        part = atoi(argv[2 + verbose]);
    for (i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
        if (only >= 0 && i != (size_t)only)
            continue;
        mode = modes[i].name; pieces = modes[i].pieces; deferred = modes[i].deferred; bounded = modes[i].bounded;
        if (!deferred && (part == 0 || part == 1)) {                    /* nothing is collected while the script runs */
            garbage(6 * MB, 10000, 1.45);      /* where there is no nursery, all of it is on the heap while a search is under way */
            garbage(16 * MB, 40000, 1.35);
            garbage(100 * MB, 40000, 1.35);
        }
        if (part == 0 || part == 2)
            grows(true);
        if (part == 0 || part == 3)
            grows(false);
        if (part == 0 || part == 4)
            stages();
        if (part == 0 || part == 5)
            large(true);
        if (part == 0 || part == 6)
            large(false);
        if (part == 0 || part == 7)
            compiled();
        if (part == 0 || part == 8)
            repeats();
    }
    printf("%d checks, %d failed\n", tests, bad);
    return bad != 0;
}
