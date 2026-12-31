/* A runtime in one region of memory that the host hands over: the allocator of docs/performance/memory.md, and scripts that use up what there
   is. On Linux with glibc it also counts what the engine asks the system for besides: with "none" that is a failure.
   fixed-memory [-v] [KB] [none] */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "quickjs.h"

#if defined(__GLIBC__) && defined(__x86_64__) && !defined(__SANITIZE_ADDRESS__)
#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define NO_COUNT
#endif
#endif
#ifndef NO_COUNT
#define COUNT 1
#endif
#endif

static int inside, outside;     /* the engine runs; what it asked the system for */
static size_t outside_bytes;

#ifdef COUNT
extern void *__libc_malloc(size_t), *__libc_calloc(size_t, size_t), *__libc_realloc(void *, size_t), *__libc_memalign(size_t, size_t);
static void note(size_t size, void *from)
{
    if (inside) {
        inside = 0;
        if (outside++ < 20 && getenv("SAY"))
            fprintf(stderr, "%zu bytes from the system by %p\n", size, from);
        outside_bytes += size;
        inside = 1;
    }
}
void *malloc(size_t size) { note(size, __builtin_return_address(0)); return __libc_malloc(size); }
void *calloc(size_t n, size_t size) { note(n * size, __builtin_return_address(0)); return __libc_calloc(n, size); }
void *realloc(void *p, size_t size) { note(size, __builtin_return_address(0)); return __libc_realloc(p, size); }
int posix_memalign(void **p, size_t align, size_t size) { note(size, __builtin_return_address(0)); *p = __libc_memalign(align, size); return *p ? 0 : 12; }
#endif

/* The allocator. A block has its size in front of it; free ones are in a list by address, and neighbours become one. */
typedef struct Block { size_t size; struct Block *next; } Block;
typedef struct Region { Block *free; size_t used, most; } Region;
#define UNIT 16

static void *region_malloc(void *opaque, size_t size)
{
    Region *r = opaque;
    Block **at, *b, *best = NULL, **best_at = NULL;

    size = (size + UNIT + UNIT - 1) & ~(size_t)(UNIT - 1);
    if (size < sizeof(Block) + UNIT)
        size = (sizeof(Block) + UNIT + UNIT - 1) & ~(size_t)(UNIT - 1);
    for (at = &r->free; (b = *at) != NULL; at = &b->next)
        if (b->size >= size && (best == NULL || b->size < best->size))
            best = b, best_at = at;
    if (best == NULL) {
        if (getenv("SAY"))
            fprintf(stderr, "no block of %zu bytes, %zu in use\n", size, r->used);
        return NULL;
    }
    if (best->size - size >= 4 * UNIT) {
        b = (Block *)((char *)best + size);
        b->size = best->size - size;
        b->next = best->next;
        best->size = size;
        *best_at = b;
    } else {
        *best_at = best->next;
    }
    r->used += best->size;
    if (r->used > r->most)
        r->most = r->used;
    return (char *)best + UNIT;
}

static void region_free(void *opaque, void *p)
{
    Region *r = opaque;
    Block *b, *before = NULL, *after = r->free;

    if (p == NULL)
        return;
    b = (Block *)((char *)p - UNIT);
    r->used -= b->size;
    while (after != NULL && after < b)
        before = after, after = after->next;
    b->next = after;
    if (after != NULL && (char *)b + b->size == (char *)after)
        b->size += after->size, b->next = after->next;
    if (before == NULL) {
        r->free = b;
    } else if ((char *)before + before->size == (char *)b) {
        before->size += b->size;
        before->next = b->next;
    } else {
        before->next = b;
    }
}

static size_t region_usable(const void *p)
{
    return p ? ((const Block *)((const char *)p - UNIT))->size - UNIT : 0;
}

static void *region_calloc(void *opaque, size_t n, size_t size)
{
    void *p = size != 0 && n > SIZE_MAX / size ? NULL : region_malloc(opaque, n * size);

    if (p != NULL)
        memset(p, 0, n * size);
    return p;
}

static void *region_realloc(void *opaque, void *p, size_t size)
{
    size_t have = region_usable(p);
    void *q;

    if (p != NULL && size <= have && size >= have / 2)
        return p;
    q = region_malloc(opaque, size);
    if (q != NULL && p != NULL) {
        memcpy(q, p, size < have ? size : have);
        region_free(opaque, p);
    }
    return q;
}

static const JSMallocFunctions region_functions = { region_calloc, region_malloc, region_free, region_realloc, region_usable };

static const char *const scripts[] = {
    "let a = []; for (let i = 0; i < 1000; i++) a.push({ i, s: 'item ' + i, f: () => i }); a = a.map(x => x.f()); a.length === 1000",
    "let n = 0; for (let i = 0; i < 200; i++) { const o = { i }; o.o = o; n += JSON.parse(JSON.stringify({ i, t: 'x'.repeat(500) })).i; } n === 19900",
    "class P { #x = 1; get x() { return this.#x; } } function* g() { for (let i = 0; i < 99; i++) yield new P().x; } [...g()].length === 99 && /(\\d+)-(\\w+)/u.exec('ab 12-cd')[2] === 'cd'",
    "const m = new Map(); for (let i = 0; i < 500; i++) m.set('k' + i, new Uint8Array(20).fill(i)); m.size === 500 && (2n ** 200n).toString().length === 61 && [3, 1, 2].sort().join('') === '123'",
    "async function f(i) { await null; return i; } Promise.all([1, 2, 3].map(f)).then(v => { globalThis.done = v.length; }); true",
};

static const char again[] = "[...Array(300)].map((x, i) => ({ i, s: 'x' + i })).length === 300";
static const char too_much[] = "(() => { const all = []; for (;;) all.push({ a: [] }); })()";

int main(int argc, char **argv)
{
    size_t kb = 1024, k, round;
    int verbose = argc > 1 && !strcmp(argv[1], "-v"), bad = 0;
    char *memory;
    Region r;

    if (argc > 1 + verbose)
        kb = strtoul(argv[1 + verbose], NULL, 10);
    memory = malloc(kb << 10);
    for (round = 0; round < 2; round++) {
        JSRuntime *rt;
        JSContext *ctx;
        JSValue v;

        /* all that the runtime has, and it leaves the region as it was */
        r.free = (Block *)memory;
        r.free->size = kb << 10;
        r.free->next = NULL;
        r.used = r.most = 0;
        inside = 1;
        rt = JS_NewRuntime2(&region_functions, &r);
        if (rt != NULL)
            JS_SetNursery(rt, false);       /* it is in memory of its own */
        ctx = rt ? JS_NewContext(rt) : NULL;
        if (ctx == NULL) {
            fprintf(stderr, "%zu KB are not enough to begin with\n", kb);
            return 1;
        }
        if (verbose && round == 0)
            printf("a runtime with a context: %zu KB\n", r.used >> 10);
        JS_SetMemoryTarget(rt, (kb << 10) - (kb << 10) / 8);
        for (k = 0; k < sizeof(scripts) / sizeof(scripts[0]); k++) {
            JSContext *job;

            v = JS_Eval(ctx, scripts[k], strlen(scripts[k]), "script", k == 0 ? 0 : JS_EVAL_FLAG_STRICT);
            if (!JS_IsBool(v) || !JS_VALUE_GET_BOOL(v)) {
                JSValue e = JS_GetException(ctx);
                const char *s = JS_ToCString(ctx, e);

                fprintf(stderr, "script %zu: %s\n", k, s ? s : "?");
                JS_FreeCString(ctx, s);
                JS_FreeValue(ctx, e);
                bad++;
            }
            JS_FreeValue(ctx, v);
            while (JS_ExecutePendingJob(rt, &job) > 0)
                ;
            if (verbose && round == 0) {
                size_t before = r.used;

                JS_RunGC(rt);
                printf("script %zu: %zu KB, %zu of them live\n", k, before >> 10, r.used >> 10);
            }
        }
        /* more than there is: the script ends, and the next one runs */
        v = JS_Eval(ctx, too_much, strlen(too_much), "script", 0);
        assert(JS_IsException(v));
        JS_FreeValue(ctx, JS_GetException(ctx));
        JS_RunGC(rt);
        v = JS_Eval(ctx, again, strlen(again), "script", 0);
        if (!JS_IsBool(v)) {
            fprintf(stderr, "nothing runs after the end of memory\n");
            bad++;
        }
        JS_FreeValue(ctx, v);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        inside = 0;
        if (verbose)
            printf("%zu KB at most, %zu bytes left, %d requests to the system of %zu bytes\n", r.most >> 10, r.used, outside, outside_bytes);
        if (r.used != 0)
            fprintf(stderr, "%zu bytes were not given back\n", r.used), bad++;
    }
    if (outside != 0 && argc > 1 && !strcmp(argv[argc - 1], "none"))
        bad++;
    free(memory);
    return bad != 0;
}
