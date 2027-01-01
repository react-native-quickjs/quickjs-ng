/*
 * JIT for the register VM: code memory.
 *
 * One address range is reserved per runtime, near the engine's own code if the system allows it. Space is handed out in 64 KB regions, one
 * list for baseline code and one for optimized code, in blocks of 32 bytes with free lists by size. No page is writable and executable at
 * the same time: a write goes between js_jit_mem_begin and js_jit_mem_end, which switch the pages it touches.
 */
#include "cutils.h"
#include "quickjs-jit.h"

#if QJS_JIT || QJS_WASM
#include <stdlib.h>
#if defined(_WIN32)
#include "quickjs-jit-win.h"
#else
#include <unistd.h>
#include <sys/mman.h>
#endif
#if defined(__APPLE__)
#include <pthread.h>
#include <libkern/OSCacheControl.h>
#endif
/* macOS on arm64 gives memory that a thread switches between writing and running. The systems of phones have none of it: there the plain way is
   tried, which a device refuses, so only code that is part of the program runs. */
#if defined(__APPLE__) && defined(__aarch64__) && !TARGET_OS_IPHONE
#define MEM_SWITCHED 1
#else
#define MEM_SWITCHED 0
#endif
#include "quickjs.h"
#include "quickjs-jit-ir.h"

static void host_uses(JSJitHost *h, size_t *counted, size_t now)
{
    if (h == NULL || now == *counted)
        return;
    h->in_use += now - *counted;
    *counted = now;
    if (h->used != NULL)
        h->used(h->opaque, h->in_use);
}

#if QJS_JIT
#define MEM_RESERVE   ((size_t)64 << 20)
#define MEM_REGION    ((size_t)64 << 10)
#define MEM_ALIGN     32
#define MEM_BINS      64
#define MEM_VENEERS   512          /* jumps to functions a direct call does not reach */
#define VENEER_SIZE   16

typedef struct MemFree { struct MemFree *next; uint32_t off, size; } MemFree;

struct JSJitMem {
    JSJitHost *host;
    size_t counted;
    uint8_t *base;
    size_t reserve, page;
    size_t top;                    /* end of the regions handed out */
    size_t limit, used;
    struct { size_t cur, end; } reg[2];
    /* The free lists are kept outside the code, which is not writable. */
    MemFree *bin[2][MEM_BINS];     /* the last one holds every larger size */
    MemFree *spare;
    uint8_t *wr_start;
    size_t wr_len;
    int depth;
    uint8_t kind[MEM_RESERVE / MEM_REGION];   /* the list each region belongs to */
    uint32_t nveneers;
    const void *veneer[MEM_VENEERS];
    uint8_t veneer_reg[MEM_VENEERS];
};

/* What is noted beside the code. */
static void *mem_note(JSJitHost *h, size_t size) { return h != NULL ? js_malloc_rt(h->rt, size) : malloc(size); }
static void mem_note_free(JSJitHost *h, void *p)
{
    if (h != NULL)
        js_free_rt(h->rt, p);
    else
        free(p);
}

static void mem_unmap(JSJitHost *h, void *p, size_t size)
{
    if (h != NULL)
        h->release(h->opaque, p, size, 1);
    else
        munmap(p, size);
}

static void *mem_map(JSJitHost *h, void *hint, size_t size)
{
    int prot = PROT_NONE, flags = MAP_PRIVATE | MAP_ANONYMOUS;
    void *p;

    if (h != NULL)
        return h->reserve(h->opaque, hint, size, 1);
#if MEM_SWITCHED
    prot = PROT_READ | PROT_WRITE | PROT_EXEC;
    flags |= MAP_JIT;
#elif defined(MAP_NORESERVE)
    flags |= MAP_NORESERVE;
#endif
    p = mmap(hint, size, prot, flags, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}

static int mem_reaches(const uint8_t *base, size_t size, const void *addr)
{
#if defined(__x86_64__)
    int64_t max = ((int64_t)1 << 31) - 4096;
#else
    int64_t max = ((int64_t)1 << 27) - 4096;
#endif
    int64_t d0 = (int64_t)((intptr_t)addr - (intptr_t)base), d1 = d0 - (int64_t)size;
    return d0 < max && d0 > -max && d1 < max && d1 > -max;
}

JSJitMem *js_jit_mem_new(size_t limit, const void *near_addr, JSJitHost *host)
{
    JSJitMem *m = mem_note(host, sizeof(*m));
    int64_t step = (int64_t)16 << 20;
    int k;

    if (m == NULL)
        return NULL;
    memset(m, 0, sizeof(*m));
    m->host = host;
    m->page = (size_t)sysconf(_SC_PAGESIZE);
#if QJS_JIT_DEBUG
    if (js_env("QJS_JIT_FAR") != NULL)      /* as in a process with no room near the engine: every helper is called through the table */
        near_addr = (const void *)((uintptr_t)near_addr + ((uintptr_t)4 << 30));
#endif
    m->reserve = MEM_RESERVE;
    /* hints on both sides of the engine; the system may ignore them, and then calls go through the table of jumps */
    for (k = 1; k <= 24 && m->base == NULL; k++) {
        int64_t d = (k & 1 ? 1 : -1) * (int64_t)((k + 1) / 2) * step + (k & 1 ? 0 : -(int64_t)MEM_RESERVE);
        void *hint = (void *)(((intptr_t)near_addr + d) & ~(intptr_t)(MEM_REGION - 1));
        uint8_t *p = mem_map(host, hint, m->reserve);

        if (p == NULL)
            break;
        if (mem_reaches(p, m->reserve, near_addr) || k == 24)
            m->base = p;
        else
            mem_unmap(host, p, m->reserve);
    }
    if (m->base == NULL)
        m->base = mem_map(host, NULL, m->reserve);
    if (m->base == NULL) {
        mem_note_free(host, m);
        return NULL;
    }
    m->limit = limit;
    /* the table of jumps comes first; probing it also tells whether the system lets this process make memory executable */
    m->top = (MEM_VENEERS * VENEER_SIZE + MEM_REGION - 1) & ~(MEM_REGION - 1);
#if !MEM_SWITCHED
    if (mprotect(m->base, m->top, PROT_READ | PROT_WRITE) != 0 || mprotect(m->base, m->top, PROT_READ | PROT_EXEC) != 0) {
        mem_unmap(host, m->base, m->reserve);
        mem_note_free(host, m);
        return NULL;
    }
#endif
    host_uses(host, &m->counted, m->top);
    return m;
}

void js_jit_mem_free_all(JSJitMem *m)
{
    MemFree *f, *next;
    int r, b;

    if (m == NULL)
        return;
    for (r = 0; r < 2; r++)
        for (b = 0; b < MEM_BINS; b++)
            for (f = m->bin[r][b]; f != NULL; f = next) {
                next = f->next;
                mem_note_free(m->host, f);
            }
    for (f = m->spare; f != NULL; f = next) {
        next = f->next;
        mem_note_free(m->host, f);
    }
    mem_unmap(m->host, m->base, m->reserve);
    host_uses(m->host, &m->counted, 0);
    mem_note_free(m->host, m);
}

void js_jit_mem_span(const JSJitMem *m, uintptr_t *lo, uintptr_t *hi)
{
    *lo = (uintptr_t)m->base;
    *hi = *lo + m->reserve;
}

size_t js_jit_mem_used(const JSJitMem *m) { return m->used; }
void js_jit_mem_set_limit(JSJitMem *m, size_t limit) { m->limit = limit; }

static int mem_bin(size_t size)
{
    size_t k = size / MEM_ALIGN;
    return k >= MEM_BINS ? MEM_BINS - 1 : (int)k;
}

static void mem_put(JSJitMem *m, int r, size_t off, size_t size)
{
    MemFree *f = m->spare;
    int b = mem_bin(size);

    if (size < MEM_ALIGN)
        return;
    if (f != NULL)
        m->spare = f->next;
    else if ((f = mem_note(m->host, sizeof(*f))) == NULL)
        return;                     /* the block is lost until the runtime ends */
    f->off = (uint32_t)off;
    f->size = (uint32_t)size;
    f->next = m->bin[r][b];
    m->bin[r][b] = f;
}

static int mem_cmp(const void *a, const void *b)
{
    uint32_t x = (*(MemFree *const *)a)->off, y = (*(MemFree *const *)b)->off;
    return x < y ? -1 : x > y;
}

/* Join free blocks that touch. Only done when there is no room otherwise: freeing stays cheap. */
static int mem_merge(JSJitMem *m, int r)
{
    MemFree *f, **v;
    size_t n = 0, i, k;
    int b, joined = 0;

    for (b = 0; b < MEM_BINS; b++)
        for (f = m->bin[r][b]; f != NULL; f = f->next)
            n++;
    if (n < 2 || (v = mem_note(m->host, n * sizeof(*v))) == NULL)
        return 0;
    for (b = 0, i = 0; b < MEM_BINS; b++) {
        for (f = m->bin[r][b]; f != NULL; f = f->next)
            v[i++] = f;
        m->bin[r][b] = NULL;
    }
    qsort(v, n, sizeof(*v), mem_cmp);
    for (i = 0; i < n; i = k) {
        f = v[i];
        for (k = i + 1; k < n && v[k]->off == f->off + f->size; k++) {
            f->size += v[k]->size;
            v[k]->next = m->spare;
            m->spare = v[k];
            joined = 1;
        }
        b = mem_bin(f->size);
        f->next = m->bin[r][b];
        m->bin[r][b] = f;
    }
    mem_note_free(m->host, v);
    return joined;
}

/* `size` bytes of a free block, or NULL. */
static void *mem_take(JSJitMem *m, size_t size, int r)
{
    int b;

    for (b = mem_bin(size); b < MEM_BINS; b++) {
        MemFree **pf = &m->bin[r][b], *f;

        while ((f = *pf) != NULL) {
            if (f->size >= size) {
                size_t off = f->off, rest = f->size - size;

                *pf = f->next;
                f->next = m->spare;
                m->spare = f;
                mem_put(m, r, off + size, rest);
                m->used += size;
                return m->base + off;
            }
            pf = &f->next;
        }
    }
    return NULL;
}

void *js_jit_mem_alloc(JSJitMem *m, size_t size, int r)
{
    void *p;

    size = (size + MEM_ALIGN - 1) & ~(size_t)(MEM_ALIGN - 1);
    if (m->used + size > m->limit)
        return NULL;
    if ((p = mem_take(m, size, r)) != NULL)
        return p;
    if (m->reg[r].cur + size > m->reg[r].end) {
        size_t need = (size + MEM_REGION - 1) & ~(MEM_REGION - 1);

        if (m->top + need > m->reserve)
            return mem_merge(m, r) ? mem_take(m, size, r) : NULL;
        if (m->reg[r].end > m->reg[r].cur)
            mem_put(m, r, m->reg[r].cur, m->reg[r].end - m->reg[r].cur);
        m->reg[r].cur = m->top;
        m->reg[r].end = m->top + need;
        memset(&m->kind[m->top / MEM_REGION], r, need / MEM_REGION);
        m->top += need;
        host_uses(m->host, &m->counted, m->top);
    }
    {
        size_t off = m->reg[r].cur;

        m->reg[r].cur += size;
        m->used += size;
        return m->base + off;
    }
}

void js_jit_mem_free(JSJitMem *m, void *p, size_t size)
{
    size_t off = (size_t)((uint8_t *)p - m->base);

    size = (size + MEM_ALIGN - 1) & ~(size_t)(MEM_ALIGN - 1);
    m->used -= size;
    mem_put(m, m->kind[off / MEM_REGION], off, size);
}

/* Make [p, p + size) and the table of jumps writable. Nested calls widen nothing: the outer range has to cover the inner one, or the inner
   call switches its own pages and they go back with the outer end. */
int js_jit_mem_begin(JSJitMem *m, void *p, size_t size)
{
    uint8_t *s = (uint8_t *)((uintptr_t)p & ~(uintptr_t)(m->page - 1));
    uint8_t *e = (uint8_t *)(((uintptr_t)p + size + m->page - 1) & ~(uintptr_t)(m->page - 1));

#if MEM_SWITCHED
    if (m->depth++ == 0)
        pthread_jit_write_protect_np(0);
    if (m->wr_start == NULL || s < m->wr_start) {
        if (m->wr_start != NULL && m->wr_start + m->wr_len > e)
            e = m->wr_start + m->wr_len;
        m->wr_start = s;
        m->wr_len = (size_t)(e - s);
    } else if (e > m->wr_start + m->wr_len) {
        m->wr_len = (size_t)(e - m->wr_start);
    }
    return 0;
#else
    if (m->depth != 0) {
        /* one range that covers both */
        if (s > m->wr_start)
            s = m->wr_start;
        if (e < m->wr_start + m->wr_len)
            e = m->wr_start + m->wr_len;
    }
    if (mprotect(s, (size_t)(e - s), PROT_READ | PROT_WRITE) != 0)
        return -1;
    if (m->depth == 0 && mprotect(m->base, m->top < MEM_REGION ? m->top : MEM_REGION, PROT_READ | PROT_WRITE) != 0) {
        mprotect(s, (size_t)(e - s), PROT_READ | PROT_EXEC);
        return -1;
    }
    m->wr_start = s;
    m->wr_len = (size_t)(e - s);
    m->depth++;
    return 0;
#endif
}

void js_jit_mem_end(JSJitMem *m)
{
    if (--m->depth != 0)
        return;
#if MEM_SWITCHED
    pthread_jit_write_protect_np(1);
    sys_icache_invalidate(m->wr_start, m->wr_len);
    sys_icache_invalidate(m->base, MEM_REGION);
#else
#if defined(__aarch64__)
    __builtin___clear_cache((char *)m->wr_start, (char *)m->wr_start + m->wr_len);
    __builtin___clear_cache((char *)m->base, (char *)m->base + MEM_REGION);
#endif
    /* A page that cannot be made executable again would make the next jump into it fail: nothing can go on from there. */
    if (mprotect(m->wr_start, m->wr_len, PROT_READ | PROT_EXEC) != 0 ||
        mprotect(m->base, MEM_REGION, PROT_READ | PROT_EXEC) != 0)
        abort();
#endif
    m->wr_start = NULL;
    m->wr_len = 0;
}

/* The register of arm64 that a jump of the table loses. Code of the C compiler expects that of x16 and x17 only. The optimizer's calls have
   operands in both (ja_call_keep), and nothing in x15, its JR_S2. */
enum { VENEER_C = 16, VENEER_OPT = 15 };

/* The jump to `target` in the table at the start of the range. The caller has the memory open for writing. */
static uint8_t *mem_veneer(JSJitMem *m, const void *target, int reg)
{
    uint32_t i;
    uint8_t *v;

    for (i = 0; i < m->nveneers; i++)
        if (m->veneer[i] == target && m->veneer_reg[i] == reg)
            return m->base + i * VENEER_SIZE;
    if (m->nveneers == MEM_VENEERS)
        return NULL;
    v = m->base + m->nveneers * VENEER_SIZE;
    m->veneer_reg[m->nveneers] = (uint8_t)reg;
    m->veneer[m->nveneers++] = target;
#if defined(__x86_64__)
    v[0] = 0xff; v[1] = 0x25;                       /* jmp [rip + 0] */
    memset(v + 2, 0, 4);
    memcpy(v + 6, &target, 8);
#else
    {
        uint32_t code[2] = { 0x58000040u | (uint32_t)reg, 0xd61f0000u | (uint32_t)reg << 5 };  /* ldr reg, #8 ; br reg */

        memcpy(v, code, 8);
        memcpy(v + 8, &target, 8);
    }
#endif
    return v;
}

static int mem_link(JSJitMem *m, uint8_t *at, const void *target, int call, int reg)
{
    int tries;

    for (tries = 0; tries < 2; tries++) {
#if defined(__x86_64__)
        /* `at` is the 32-bit displacement of a call or jump */
        int64_t d = (int64_t)((intptr_t)target - (intptr_t)(at + 4));

        (void)call;
        if (d == (int32_t)d) {
            int32_t d32 = (int32_t)d;

            memcpy(at, &d32, 4);
            return 0;
        }
#else
        int64_t d = (int64_t)((intptr_t)target - (intptr_t)at);

        if (d >= -((int64_t)1 << 27) && d < ((int64_t)1 << 27)) {
            uint32_t w = (call ? 0x94000000u : 0x14000000u) | ((uint32_t)(d >> 2) & 0x3ffffffu);

            memcpy(at, &w, 4);
            return 0;
        }
#endif
        target = mem_veneer(m, target, reg);
        if (target == NULL)
            return -1;
    }
    return -1;
}

int js_jit_link_call(JSJitMem *m, uint8_t *at, const void *target) { return mem_link(m, at, target, 1, VENEER_C); }
int js_jit_link_jump(JSJitMem *m, uint8_t *at, const void *target) { return mem_link(m, at, target, 0, VENEER_C); }
int js_jit_link_helper(JSJitMem *m, uint8_t *at, const void *target, int tail) { return mem_link(m, at, target, !tail, VENEER_OPT); }

#endif /* QJS_JIT */

/* ---- the optimizer's memory, which the reader of WebAssembly uses too ---- */

int jj_arena_init(JJArena *a, JSJitHost *host) { return jj_arena_init_cap(a, JJ_ARENA_CAP, host); }

int jj_arena_init_cap(JJArena *a, size_t cap, JSJitHost *host)
{
    void *p;

    memset(a, 0, sizeof(*a));
    if (host != NULL) {
        p = host->reserve(host->opaque, NULL, cap, 0);
        if (p == NULL)
            return -1;
    } else {
        p = mmap(NULL, cap, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED)
            return -1;
    }
    a->host = host;
    a->base = p;
    a->cap = a->top = a->low = cap;
    return 0;
}

void jj_arena_free(JJArena *a)
{
    if (a->base != NULL && a->host != NULL) {
        host_uses(a->host, &a->counted, 0);
        a->host->release(a->host->opaque, a->base, a->cap, 0);
    } else if (a->base != NULL) {
        munmap(a->base, a->cap);
    }
    a->base = NULL;
}

void jj_arena_count(JJArena *a)
{
    if (a->base != NULL)
        host_uses(a->host, &a->counted, (a->used > a->dirty ? a->used : a->dirty) + (a->cap - a->low));
}

/* Ready for the next compile. The pages stay, so a compile neither maps memory nor takes a page fault for it. What was used is cleared where it is
   handed out again: that is mostly on the thread that compiles, while this runs on the one that asks for the code. */
void jj_arena_reset(JJArena *a)
{
    if (a->used > a->dirty)
        a->dirty = a->used;
    a->used = 0;
    a->top = a->cap;
    a->oom = 0;
}

/* Memory whose content is not defined, for tables that are written before they are read. */
void *jj_alloc_raw(JJArena *a, size_t n)
{
    n = (n + 15) & ~(size_t)15;
    if (a->oom || a->used + n > a->top) {
        a->oom = 1;
        return NULL;
    }
    a->top -= n;
    if (a->top < a->low)
        a->low = a->top;
    return a->base + a->top;
}

void *jj_alloc(JJArena *a, size_t n)
{
    void *p;

    n = (n + 15) & ~(size_t)15;
    if (a->oom || a->used + n > a->top) {
        a->oom = 1;
        return NULL;
    }
    p = a->base + a->used;          /* zero when it is fresh from the system */
    if (a->used < a->dirty)         /* but for what an earlier compile used */
        memset(p, 0, a->used + n < a->dirty ? n : a->dirty - a->used);
    if (a->used + n > a->low)       /* or got from jj_alloc_raw */
        memset(a->base + (a->used > a->low ? a->used : a->low), 0, a->used + n - (a->used > a->low ? a->used : a->low));
    a->used += n;
    return p;
}

int jj_grow(JJArena *a, void *vec, size_t elem, uint32_t need)
{
    struct { void *v; uint32_t n, cap; } *w = vec;
    uint32_t cap = w->cap ? w->cap * 2 : 32;
    void *p;

    if (cap < need)
        cap = need;
    if (w->cap != 0) {
        /* what was handed out last goes on where it is */
        size_t was = ((size_t)w->cap * elem + 15) & ~(size_t)15;

        if ((uint8_t *)w->v + was == a->base + a->used && jj_alloc(a, (((size_t)cap * elem + 15) & ~(size_t)15) - was) != NULL) {
            w->cap = cap;
            return 1;
        }
    }
    p = jj_alloc(a, (size_t)cap * elem);
    if (p == NULL)
        return 0;
    if (w->n)
        memcpy(p, w->v, (size_t)w->n * elem);
    w->v = p;
    w->cap = cap;
    return 1;
}
#endif /* QJS_JIT || QJS_WASM */
