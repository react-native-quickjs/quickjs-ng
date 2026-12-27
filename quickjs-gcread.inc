/* A measurement, off unless QJS_GC_READ is set: what a thread that only reads the heap would do to find garbage in cycles, run here in one stop so that its
   parts can be timed. The walk reads the heap and writes only its own tables; what it suggests is checked with the counts, and freed.

   The walk: each object of the heap has a word in a side table, its count less the references that were found in the heap. What has some left is held from
   outside and lives, and so does what it reaches. The rest is split into groups that hang together.
   The check trusts nothing of that: a group is garbage if the references its members have to each other are all there are to them.
   What another thread cannot read (what a host object holds, and the kinds of the engine that have no simple layout) is copied to a table before the walk.

   QJS_GC_READ: how much the heap grows before a walk, in percent. QJS_GC_READ_HOST: 1 all is read, 2 what host objects hold is not looked at, 3 it is copied,
   as is what the other special kinds hold. */

static int gcr_grow, gcr_host = 1, gcr_floor = 8;
static int gcr_batch = 1000;            /* QJS_GC_READ_BATCH: so many members are checked and freed at a time */
static int gcr_cold = 512;              /* QJS_GC_READ_COLD: so many KB are read between the walk and the check, as the walk would run on another core */
static int gcr_each;                    /* QJS_GC_READ_EACH: find the longest call of a mark function; the copying takes longer then */

#define GCR_NODE (1u << 31)
#define GCR_LIVE (1u << 30)
#define GCR_DEAD (1u << 29)             /* the rest is its place in `dead` */
#define GCR_REST (GCR_DEAD - 1)
#define GCR_RING 32
#define GCR_CHUNK_BITS 16
#define GCR_WORDS (1u << (GCR_CHUNK_BITS - 4))  /* blocks begin at multiples of 16 */

typedef struct GCRCopy { JSGCObjectHeader *p; size_t at; } GCRCopy;     /* the index of what was copied: made by the walk */
enum { GCR_T_WALK, GCR_T_CHECK, GCR_T_FREE, GCR_T_HOST, GCR_T_KINDS, GCR_T_OFF, GCR_T_N };

static struct {
    /* the side table: pages of words by the upper bits of the address */
    uintptr_t *key; uint32_t **page; uint32_t key_cap, key_n;
    uint32_t *pool; size_t pool_n, pool_cap;
    uintptr_t last; uint32_t *last_page;
    JSGCObjectHeader **order, **stk, **dead, **res;
    size_t n, order_cap, sp, stk_cap, dead_n, dead_cap, res_cap;
    uint32_t *up, *size, *start, *group;        /* of the dead: which hang together */
    uint32_t groups;
    uint32_t *ring[GCR_RING]; JSGCObjectHeader *ring_p[GCR_RING]; uint32_t ring_n;
    uint32_t cur;
    /* what was copied */
    GCRCopy *copy; size_t copy_cap, copy_n; void **held; size_t held_n, held_cap;   /* `held`: an object, how much it holds, and that, one after the other */
    uint8_t *cold;
    int32_t *rc, *out; uint32_t *of; size_t m_cap;
    uint32_t check_a, check_n, check_g;
    /* when, and what came of it */
    size_t base; uint64_t base_t;
    int fd;
    uint64_t t[GCR_T_N], most[GCR_T_N], stop, stop_most, tsc_walk;
    uint64_t rounds, looked, found, suggested, refused, refused_n, groups_all, hosts, kinds, copied;
    uint32_t group_most, big, mark_most_n; uint64_t mark_most;
    size_t tables, est;
    uint64_t by_size[4], by_kind[8];
} gcr;

static void *gcr_grown(void *t, size_t *cap, size_t need, size_t size)
{
    if (need <= *cap)
        return t;
    *cap = need > *cap * 2 ? need : *cap * 2;
    if (*cap < 4096)
        *cap = 4096;
    t = __builtin_realloc(t, *cap * size);
    if (t == NULL)
        abort();
    return t;
}

#if defined(__linux__)
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <sys/mman.h>
#include <unistd.h>
static uint64_t gcr_clock(void)         /* cycles of this thread in user mode, as perf stat counts them */
{
    uint64_t v = 0;

    if (gcr.fd == 0) {
        struct perf_event_attr a = { .type = PERF_TYPE_HARDWARE, .size = sizeof(a), .config = PERF_COUNT_HW_CPU_CYCLES, .exclude_kernel = 1, .exclude_hv = 1 };

        gcr.fd = (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
    }
    if (gcr.fd < 0 || read(gcr.fd, &v, sizeof(v)) != sizeof(v))
        return js_cycles();
    return v;
}
#else
static uint64_t gcr_clock(void) { return js_cycles(); }
#endif

static uint32_t *gcr_page(uintptr_t k, bool make)
{
    uint32_t i;

    if (unlikely(gcr.key_n * 2 >= gcr.key_cap)) {
        uintptr_t *key = gcr.key;
        uint32_t **page = gcr.page, cap = gcr.key_cap;

        gcr.key_cap = cap ? cap * 2 : 4096;
        gcr.key = __builtin_calloc(gcr.key_cap, sizeof(*key));
        gcr.page = __builtin_calloc(gcr.key_cap, sizeof(*page));
        if (gcr.key == NULL || gcr.page == NULL)
            abort();
        for (i = 0; i < cap; i++) {
            uint32_t j;

            if (key[i] == 0)
                continue;
            for (j = (uint32_t)(key[i] * 0x9E3779B1u) & (gcr.key_cap - 1); gcr.key[j] != 0; j = (j + 1) & (gcr.key_cap - 1));
            gcr.key[j] = key[i];
            gcr.page[j] = page[i];
        }
        __builtin_free(key);
        __builtin_free(page);
    }
    for (i = (uint32_t)(k * 0x9E3779B1u) & (gcr.key_cap - 1); gcr.key[i] != 0; i = (i + 1) & (gcr.key_cap - 1))
        if (gcr.key[i] == k)
            return gcr.page[i];
    if (!make)
        return NULL;
    if (gcr.pool_n == gcr.pool_cap) {
        gcr.pool_cap = 256;
        gcr.pool_n = 0;
        gcr.pool = __builtin_calloc(gcr.pool_cap, GCR_WORDS * sizeof(uint32_t));
        if (gcr.pool == NULL)
            abort();
    }
    gcr.key[i] = k;
    gcr.key_n++;
    return gcr.page[i] = gcr.pool + gcr.pool_n++ * GCR_WORDS;
}

/* The word of `p`; NULL: no object of the heap is near it. */
static inline uint32_t *gcr_word(const void *p, bool make)
{
    uintptr_t k = (uintptr_t)p >> GCR_CHUNK_BITS;

    if (k != gcr.last) {
        uint32_t *page = gcr_page(k, make);

        if (page == NULL)
            return NULL;
        gcr.last = k;
        gcr.last_page = page;
    }
    return &gcr.last_page[((uintptr_t)p >> 4) & (GCR_WORDS - 1)];
}

/* ---- what an object holds ---- */

static inline bool gcr_is_host(const JSObject *p) { return p->class_id >= JS_CLASS_INIT_COUNT; }

/* Whether part of what `gp` holds is found by a mark function that another thread could not run. */
static inline bool gcr_special(JSRuntime *rt, JSGCObjectHeader *gp)
{
    JSObject *p = (JSObject *)gp;

    if (JS_GC_TYPE(gp) != JS_GC_OBJ_TYPE_JS_OBJECT)
        return JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_ASYNC_FUNCTION;
    if (p->has_weak_ref)
        return true;
    return p->class_id != JS_CLASS_OBJECT && p->class_id != JS_CLASS_ARRAY && p->class_id != JS_CLASS_BYTECODE_FUNCTION && p->class_id != JS_CLASS_C_FUNCTION &&
           rt->class_array[p->class_id].gc_mark != NULL;
}

static void gcr_special_held(JSRuntime *rt, JSGCObjectHeader *gp, JS_MarkFunc *f)
{
    JSObject *p = (JSObject *)gp;

    if (JS_GC_TYPE(gp) != JS_GC_OBJ_TYPE_JS_OBJECT) {
        mark_children(rt, gp, f);
        return;
    }
    if (p->has_weak_ref)
        mark_weak_map_value(rt, weak_head(rt, p), f);
    if (p->class_id != JS_CLASS_OBJECT && rt->class_array[p->class_id].gc_mark != NULL)
        rt->class_array[p->class_id].gc_mark(rt, JS_MKPTR(JS_TAG_OBJECT, p), f);
}

static inline GCRCopy *gcr_copy_of(const void *p)
{
    size_t i = ((uintptr_t)p >> 4) * 0x9E3779B1u & (gcr.copy_cap - 1);

    while (gcr.copy[i].p != NULL && gcr.copy[i].p != p)
        i = (i + 1) & (gcr.copy_cap - 1);
    return &gcr.copy[i];
}

static inline __attribute__((always_inline)) void gcr_held(JSRuntime *rt, JSGCObjectHeader *gp, JS_MarkFunc *f)
{
    JSObject *p = (JSObject *)gp;

    if (likely(mark_children_as(rt, gp, f, true)))
        return;
    if (!gcr_special(rt, gp)) {
        mark_children(rt, gp, f);
        return;
    }
    if (JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_JS_OBJECT) {
        JSShapeProperty *pr = get_shape_prop(p->shape);
        int i;

        f(rt, &p->shape->header);
        for (i = 0; i < p->shape->prop_count; i++, pr++) {
            if (pr->atom == JS_ATOM_NULL)
                continue;
            if (pr->flags & JS_PROP_TMASK)
                mark_prop_special(rt, &p->prop[i], pr, f);
            else
                JS_MarkValue(rt, p->prop[i].u.value, f);
        }
        if (gcr_host == 2 && gcr_is_host(p))
            return;
    }
    if (gcr_host == 3) {
        size_t i, at = gcr_copy_of(gp)->at, n = (size_t)gcr.held[at + 1];

        for (i = 0; i < n; i++)
            f(rt, gcr.held[at + 2 + i]);
        return;
    }
    gcr_special_held(rt, gp, f);
}

static void gcr_copy_one(JSRuntime *rt, JSGCObjectHeader *p)
{
    if (unlikely(gcr.held_n == gcr.held_cap))
        gcr.held = gcr_grown(gcr.held, &gcr.held_cap, gcr.held_n + 1, sizeof(*gcr.held));
    gcr.held[gcr.held_n++] = p;
}

/* Copies what the special objects hold: those of the host, or the others. */
static void gcr_copy(JSRuntime *rt, JSGCObjectHeader **list, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        size_t at = gcr.held_n;
        uint64_t t = unlikely(gcr_each) ? js_cycles() : 0;

        if (i + 8 < n)
            __builtin_prefetch(list[i + 8]);
        gcr_copy_one(rt, list[i]);
        gcr_copy_one(rt, NULL);
        gcr_special_held(rt, list[i], gcr_copy_one);
        gcr.held[at + 1] = (void *)(gcr.held_n - at - 2);
        if (unlikely(gcr_each) && (t = js_cycles() - t) > gcr.mark_most) {
            gcr.mark_most = t;
            gcr.mark_most_n = (uint32_t)(gcr.held_n - at - 2);
        }
    }
}

static void gcr_copy_index(void)
{
    size_t at, cap;

    for (cap = 4096; cap < gcr.copy_n * 2; cap *= 2);
    if (cap > gcr.copy_cap) {
        __builtin_free(gcr.copy);
        gcr.copy = __builtin_malloc(cap * sizeof(*gcr.copy));
        if (gcr.copy == NULL)
            abort();
        gcr.copy_cap = cap;
    }
    memset(gcr.copy, 0, gcr.copy_cap * sizeof(*gcr.copy));
    for (at = 0; at < gcr.held_n; at += 2 + (size_t)gcr.held[at + 1]) {
        GCRCopy *c = gcr_copy_of(gcr.held[at]);

        c->p = gcr.held[at];
        c->at = at;
    }
}

/* ---- the walk ---- */

/* A reference is looked at when its word had time to come into the cache. */
static inline __attribute__((always_inline)) void gcr_soon(JSGCObjectHeader *c, void (*now)(uint32_t *w, JSGCObjectHeader *c))
{
    uint32_t k, *w = gcr_word(c, false), *old;
    JSGCObjectHeader *old_p;

    if (w == NULL)
        return;
    k = gcr.ring_n++ & (GCR_RING - 1);
    old = gcr.ring[k];
    old_p = gcr.ring_p[k];
    __builtin_prefetch(w, 1);
    gcr.ring[k] = w;
    gcr.ring_p[k] = c;
    if (old != NULL)
        now(old, old_p);
}
static inline bool gcr_flush(void (*now)(uint32_t *w, JSGCObjectHeader *c))
{
    bool some = false;
    uint32_t k;

    for (k = 0; k < GCR_RING; k++) {
        uint32_t *w = gcr.ring[k];

        if (w == NULL)
            continue;
        gcr.ring[k] = NULL;
        now(w, gcr.ring_p[k]);
        some = true;
    }
    return some;
}

static inline void gcr_count_now(uint32_t *w, JSGCObjectHeader *c) { if ((*w & GCR_NODE) && (*w & GCR_REST)) --*w; }
static void gcr_count(JSRuntime *rt, JSGCObjectHeader *c) { gcr_soon(c, gcr_count_now); }

static inline void gcr_push(JSGCObjectHeader *p)
{
    if (unlikely(gcr.sp == gcr.stk_cap))
        gcr.stk = gcr_grown(gcr.stk, &gcr.stk_cap, gcr.sp + 1, sizeof(*gcr.stk));
    __builtin_prefetch(p);
    gcr.stk[gcr.sp++] = p;
}
static inline void gcr_live_now(uint32_t *w, JSGCObjectHeader *c)
{
    if ((*w & (GCR_NODE | GCR_LIVE)) == GCR_NODE) {
        *w |= GCR_LIVE;
        gcr_push(c);
    }
}
static void gcr_live(JSRuntime *rt, JSGCObjectHeader *c) { gcr_soon(c, gcr_live_now); }

static uint32_t gcr_root(uint32_t i)
{
    while (gcr.up[i] != i)
        i = gcr.up[i] = gcr.up[gcr.up[i]];
    return i;
}
static void gcr_join(JSRuntime *rt, JSGCObjectHeader *c)
{
    uint32_t *w = gcr_word(c, false), a, b;

    if (w == NULL || (*w & (GCR_NODE | GCR_DEAD)) != (GCR_NODE | GCR_DEAD))
        return;
    a = gcr_root(gcr.cur);
    b = gcr_root(*w & GCR_REST);
    if (a < b)
        gcr.up[b] = a;
    else
        gcr.up[a] = b;
}

static no_inline void gcr_walk(JSRuntime *rt)
{
    struct list_head *el;
    size_t i;

    gcr.n = gcr.sp = gcr.dead_n = 0;
    gcr.last = 0;
    if (gcr_host == 3)
        gcr_copy_index();
    list_for_each(el, &rt->gc_obj_list) {
        JSGCObjectHeader *p = list_entry(el, JSGCObjectHeader, link);

        __builtin_prefetch(el->next);
        if (unlikely(gcr.n == gcr.order_cap))
            gcr.order = gcr_grown(gcr.order, &gcr.order_cap, gcr.n + 1, sizeof(*gcr.order));
        gcr.order[gcr.n++] = p;
        /* a parked one has no count: the next reconcile frees it */
        *gcr_word(p, true) = GCR_NODE | (JS_GC_IN_ZCT(p) || JS_REF_COUNT(p) <= 0 ? GCR_REST : (uint32_t)JS_REF_COUNT(p) & GCR_REST);
    }
    for (i = 0; i < gcr.n; i++) {
        if (i + 6 < gcr.n)
            __builtin_prefetch((uint8_t *)gcr.order[i + 6] + 24);
        gcr_held(rt, gcr.order[i], gcr_count);
    }
    gcr_flush(gcr_count_now);
    for (i = 0; i < gcr.n; i++) {
        uint32_t *w = gcr_word(gcr.order[i], false);

        if ((*w & GCR_LIVE) || !(*w & GCR_REST))
            continue;
        *w |= GCR_LIVE;
        gcr_push(gcr.order[i]);
        do {
            while (gcr.sp != 0)
                gcr_held(rt, gcr.stk[--gcr.sp], gcr_live);
        } while (gcr.sp != 0 || (i + 1 == gcr.n && gcr_flush(gcr_live_now)));
    }
    while (gcr_flush(gcr_live_now) || gcr.sp != 0)
        while (gcr.sp != 0)
            gcr_held(rt, gcr.stk[--gcr.sp], gcr_live);
    /* the dead, and which of them hang together */
    for (i = 0; i < gcr.n; i++) {
        uint32_t *w = gcr_word(gcr.order[i], false);

        if (*w & GCR_LIVE)
            continue;
        if (unlikely(gcr.dead_n == gcr.dead_cap))
            gcr.dead = gcr_grown(gcr.dead, &gcr.dead_cap, gcr.dead_n + 1, sizeof(*gcr.dead));
        *w = GCR_NODE | GCR_DEAD | (uint32_t)gcr.dead_n;
        gcr.dead[gcr.dead_n++] = gcr.order[i];
    }
    gcr.groups = 0;
    if (gcr.dead_n != 0) {
        if (gcr.dead_n + 1 > gcr.res_cap) {
            size_t cap = gcr.res_cap;

            gcr.res = gcr_grown(gcr.res, &cap, gcr.dead_n + 1, sizeof(*gcr.res));
            gcr.up = __builtin_realloc(gcr.up, cap * 4);
            gcr.size = __builtin_realloc(gcr.size, cap * 4);
            gcr.start = __builtin_realloc(gcr.start, cap * 4);
            gcr.group = __builtin_realloc(gcr.group, cap * 4);
            if (!gcr.up || !gcr.size || !gcr.start || !gcr.group)
                abort();
            gcr.res_cap = cap;
        }
        for (i = 0; i < gcr.dead_n; i++) {
            gcr.up[i] = (uint32_t)i;
            gcr.size[i] = 0;
        }
        for (i = 0; i < gcr.dead_n; i++) {
            if (i + 6 < gcr.dead_n)
                __builtin_prefetch((uint8_t *)gcr.dead[i + 6] + 24);
            gcr.cur = (uint32_t)i;
            gcr_held(rt, gcr.dead[i], gcr_join);
        }
        for (i = 0; i < gcr.dead_n; i++) {      /* the root of a group is its first member */
            uint32_t r = gcr_root((uint32_t)i);

            if (r == i)
                gcr.group[i] = gcr.groups++;
            gcr.size[gcr.group[r]]++;
            gcr.up[i] = r;
        }
        gcr.start[0] = 0;
        for (i = 0; i < gcr.groups; i++)
            gcr.start[i + 1] = gcr.start[i] + gcr.size[i];
        for (i = 0; i < gcr.dead_n; i++)
            gcr.size[i] = 0;
        for (i = 0; i < gcr.dead_n; i++) {
            uint32_t g = gcr.group[gcr.up[i]];

            gcr.res[gcr.start[g] + gcr.size[g]++] = gcr.dead[i];
        }
    }
    for (i = 0; i < gcr.n; i++)
        *gcr_word(gcr.order[i], false) = 0;
}

/* ---- the check ---- */

static void gcr_check_edge(JSRuntime *rt, JSGCObjectHeader *c)
{
    uint32_t k;

    if (JS_REF_COUNT(c) < GCL_MEMBER)
        return;
    k = (uint32_t)JS_REF_COUNT(c) - GCL_MEMBER;
    if (gcr.of[k] == gcr.check_g)
        gcr.out[k]--;
}

/* The groups from `a` to before `b`, whose members are together. The garbage among them goes to `garbage`, with its counts as they are. */
static void gcr_check(JSRuntime *rt, uint32_t a, uint32_t b, struct list_head *garbage)
{
    JSGCObjectHeader **m = gcr.res + gcr.start[a];
    uint32_t n = gcr.start[b] - gcr.start[a], i, g;

    if (n > gcr.m_cap) {
        gcr.m_cap = n < 8192 ? 8192 : n;
        gcr.rc = __builtin_realloc(gcr.rc, gcr.m_cap * 4);
        gcr.out = __builtin_realloc(gcr.out, gcr.m_cap * 4);
        gcr.of = __builtin_realloc(gcr.of, gcr.m_cap * 4);
        if (!gcr.rc || !gcr.out || !gcr.of)
            abort();
    }
    for (i = 0, g = a; i < n; i++) {
        while (i + gcr.start[a] >= gcr.start[g + 1])
            g++;
        if (i + 12 < n)
            __builtin_prefetch(js_rc(m[i + 12]), 1);
        gcr.of[i] = g;
        gcr.rc[i] = gcr.out[i] = JS_REF_COUNT(m[i]);
        if (gcr.rc[i] <= 0 || gcr.rc[i] >= GCL_MEMBER || JS_GC_IN_ZCT(m[i]) || JS_GC_MARK(m[i]) || JS_GC_ENROLLED(m[i]))
            gcr.out[i] = GCL_MEMBER;            /* the group is dropped */
        JS_REF_COUNT(m[i]) = GCL_MEMBER + (int32_t)i;
    }
    for (i = 0; i < n; i++) {
        if (i + 6 < n)
            __builtin_prefetch((uint8_t *)m[i + 6] + 56);
        gcr.check_g = gcr.of[i];
        if (!mark_children_fast(rt, m[i], gcr_check_edge))
            mark_children(rt, m[i], gcr_check_edge);
    }
    for (i = 0; i < n; i++) {
        if (i + 12 < n)
            __builtin_prefetch(js_rc(m[i + 12]), 1);
        JS_REF_COUNT(m[i]) = gcr.rc[i];
    }
    for (i = 0; i < n; ) {
        uint32_t end = gcr.start[gcr.of[i] + 1] - gcr.start[a], k;
        bool all = true;

        for (k = i; k < end; k++)
            all &= gcr.out[k] == 0;
        if (!all) {
            gcr.refused++;
            gcr.refused_n += end - i;
            i = end;
            continue;
        }
        gcr.found += end - i;
        for (; i < end; i++) {
            JS_GC_MARK(m[i]) = 1;
            if (JS_GC_TYPE(m[i]) == JS_GC_OBJ_TYPE_JS_OBJECT)
                ((JSObject *)m[i])->gc_cut = 0;
            list_del(&m[i]->link);
            list_add_tail(&m[i]->link, garbage);
        }
    }
}

static void gcr_print(void)
{
    static const char *const kinds[] = { "plain", "array", "function", "variable", "shape", "code", "host", "other" };
    int i;
    double m = 1e6;

    fprintf(stderr, "gc read: walks %" PRIu64 " looked %" PRIu64 " garbage %" PRIu64 " suggested %" PRIu64 " groups %" PRIu64 " refused %" PRIu64 "/%" PRIu64 " largest %u\n",
            gcr.rounds, gcr.looked, gcr.found, gcr.suggested, gcr.groups_all, gcr.refused, gcr.refused_n, gcr.group_most);
    fprintf(stderr, "gc read Mcycles: a %.0f b %.0f c %.0f d %.1f e %.1f f %.0f; most in one: a %.1f b %.1f c %.1f d %.2f e %.2f\n", gcr.t[0] / m, gcr.t[1] / m, gcr.t[2] / m, gcr.t[3] / m,
            gcr.t[4] / m, gcr.t[5] / m, gcr.most[0] / m, gcr.most[1] / m, gcr.most[2] / m, gcr.most[3] / m, gcr.most[4] / m);
    fprintf(stderr, "gc read: host objects copied %" PRIu64 " others %" PRIu64 " references %" PRIu64 "; longest mark call %.3f ms for %u; tables %zu KB; estimated most in use %zu MB\n", gcr.hosts,
            gcr.kinds, gcr.copied, (double)gcr.mark_most / 3e6, gcr.mark_most_n, gcr.tables >> 10, gcr.est >> 20);
    fprintf(stderr, "gc read groups: of 1-9 %" PRIu64 " -99 %" PRIu64 " -9999 %" PRIu64 " more %" PRIu64 "; members:", gcr.by_size[0], gcr.by_size[1], gcr.by_size[2], gcr.by_size[3]);
    for (i = 0; i < 8; i++)
        fprintf(stderr, " %s %" PRIu64, kinds[i], gcr.by_kind[i]);
    fprintf(stderr, "\n");
}

static void gcr_env(void)
{
    if (js_env("QJS_GC_READ") == NULL || gcr_grow != 0)
        return;
    gcr_grow = atoi(js_env("QJS_GC_READ"));
    if (js_env("QJS_GC_READ_HOST"))
        gcr_host = atoi(js_env("QJS_GC_READ_HOST"));
    if (js_env("QJS_GC_READ_MB"))
        gcr_floor = atoi(js_env("QJS_GC_READ_MB"));
    if (js_env("QJS_GC_READ_BATCH"))
        gcr_batch = atoi(js_env("QJS_GC_READ_BATCH"));
    if (js_env("QJS_GC_READ_COLD"))
        gcr_cold = atoi(js_env("QJS_GC_READ_COLD"));
    gcr_each = js_env("QJS_GC_READ_EACH") != NULL;
    if (js_env("QJS_GC_STATS"))
        atexit(gcr_print);
}

/* What the JS thread has in its own caches goes, for it would not have there what another core has read. */
static no_inline void gcr_make_cold(void)
{
    size_t i, n = (size_t)gcr_cold << 10;
    uint8_t x = 0;

    if (gcr.cold == NULL && (gcr.cold = __builtin_calloc(1, n + 64)) == NULL)
        abort();
    for (i = 0; i < n; i += 64)
        x += ((volatile uint8_t *)gcr.cold)[i];
    gcr.cold[n] = x;
}

static uint64_t gcr_part(int i, uint64_t t)
{
    uint64_t now = gcr_clock(), d = now - t;

    gcr.t[i] += d;
    if (d > gcr.most[i])
        gcr.most[i] = d;
    return now;
}

/* At the end of a reconcile, the registers pinned: if the heap has grown enough, all of it. */
static no_inline void gcr_round(JSRuntime *rt)
{
    size_t size = rt->malloc_state.malloc_size, i, tables, cap;
    struct list_head garbage, parked;
    uint64_t t, c;
    uint32_t a, b;

    if (size < gcr.base)
        gcr.base = size;
    if (size < gcr.base + gcr.base / 100 * (size_t)gcr_grow + ((size_t)gcr_floor << 20) || !gcp_able(rt))
        return;
    js_look_release(rt);
    t = gcr_clock();
    if (gcr_host == 3) {
        /* lists of these objects would be kept while the program runs: neither that nor finding them here is part of the times */
        JSGCObjectHeader **list = NULL, **list2 = NULL;
        size_t n = 0, cap1 = 0, n2 = 0, cap2 = 0;
        struct list_head *el;

        list_for_each(el, &rt->gc_obj_list) {
            JSGCObjectHeader *p = list_entry(el, JSGCObjectHeader, link);

            if (likely(!gcr_special(rt, p)))
                continue;
            if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT && gcr_is_host((JSObject *)p)) {
                list = gcr_grown(list, &cap1, n + 1, sizeof(*list));
                list[n++] = p;
            } else {
                list2 = gcr_grown(list2, &cap2, n2 + 1, sizeof(*list2));
                list2[n2++] = p;
            }
        }
        gcr.held_n = 0;
        gcr_make_cold();
        t = gcr_part(GCR_T_OFF, t);
        gcr_copy(rt, list, n);
        t = gcr_part(GCR_T_HOST, t);
        gcr_copy(rt, list2, n2);
        t = gcr_part(GCR_T_KINDS, t);
        gcr.copy_n = n + n2;
        gcr.hosts += n;
        gcr.kinds += n2;
        gcr.copied += gcr.held_n - 2 * (n + n2);
        __builtin_free(list);
        __builtin_free(list2);
    }
    t = gcr_part(GCR_T_OFF, t);

    c = js_cycles();
    gcr_walk(rt);
    t = gcr_part(GCR_T_WALK, t);
    c = js_cycles() - c;
    /* the heap would have grown on as it did since the last walk */
    if (gcr.base_t != 0 && js_cycles() > gcr.base_t + c) {
        size_t est = size + (size_t)((double)(size - gcr.base) * (double)c / (double)(js_cycles() - c - gcr.base_t));

        if (est > gcr.est)
            gcr.est = est;
    }
    if (size > gcr.est)
        gcr.est = size;
    tables = gcr.key_cap * 16ul + gcr.key_n * GCR_WORDS * 4ul + gcr.n * 8 + gcr.stk_cap * 8 + gcr.dead_n * (8 + 8 + 16) + gcr.held_n * 8 + (gcr_host == 3 ? gcr.copy_cap * sizeof(*gcr.copy) : 0);
    if (tables > gcr.tables)
        gcr.tables = tables;
    gcr.rounds++;
    gcr.looked += gcr.n;
    gcr.suggested += gcr.dead_n;
    gcr.groups_all += gcr.groups;
    for (i = 0; i < gcr.groups; i++) {
        uint32_t n = gcr.start[i + 1] - gcr.start[i];

        gcr.by_size[n < 10 ? 0 : n < 100 ? 1 : n < 10000 ? 2 : 3]++;
        if (n > gcr.group_most)
            gcr.group_most = n;
    }
    for (i = 0; i < gcr.dead_n; i++) {
        JSObject *p = (JSObject *)gcr.dead[i];
        int k = JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_VAR_REF ? 3 : JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_SHAPE ? 4 : JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE ? 5 :
                JS_GC_TYPE(p) != JS_GC_OBJ_TYPE_JS_OBJECT ? 7 : p->class_id == JS_CLASS_OBJECT ? 0 : p->class_id == JS_CLASS_ARRAY ? 1 :
                p->class_id == JS_CLASS_BYTECODE_FUNCTION ? 2 : gcr_is_host(p) ? 6 : 7;

        gcr.by_kind[k]++;
    }

    init_list_head(&parked);
    list_splice_tail_init(&rt->gc_zero_ref_count_list, &parked);
    c = gcr.refused;
    gcr_make_cold();
    t = gcr_part(GCR_T_OFF, t);
    for (a = 0; a < gcr.groups; a = b) {        /* checked and freed while it is in the cache */
        for (b = a + 1; b < gcr.groups && gcr.start[b + 1] - gcr.start[a] <= (uint32_t)gcr_batch; b++);
        init_list_head(&garbage);
        gcr_check(rt, a, b, &garbage);
        t = gcr_part(GCR_T_CHECK, t);
        init_list_head(&rt->tmp_obj_list);
        init_list_head(&rt->tmp_pure_list);
        init_list_head(&rt->gc_shape_list);
        list_splice_tail_init(&garbage, &rt->tmp_obj_list);
        gc_free_cycles(rt);
        t = gcr_part(GCR_T_FREE, t);
    }
    if (gcr.refused != c) {                     /* nothing ran since the walk, so that was wrong */
        fprintf(stderr, "gc read: a group that the walk suggested is no garbage\n");
        abort();
    }
    list_splice_tail_init(&parked, &rt->gc_zero_ref_count_list);
    js_arena_trim(rt);
    gcr_part(GCR_T_FREE, t);
    gcr.base = rt->gc_full_after = rt->malloc_state.malloc_size;
    gcr.base_t = js_cycles();
}
