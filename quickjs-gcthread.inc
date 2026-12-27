/* A second thread finds the garbage in cycles, and the JS thread checks and frees it (JS_SetGCReader).

   The reader only reads the heap, while the program goes on and changes it. What it reads can be out of date, half written or no object any more, so
   nothing it finds is believed: it suggests groups of objects, and the JS thread frees a group only if the references that its members have to each other
   are all the references there are, counted anew in a reconcile, with the registers pinned (gcw_check). Garbage that was there when a walk began is not
   changed by anyone, so all of it is read right and suggested.

   The JS thread never waits for the reader. It wakes it, and looks at `state` when it reconciles anyway:

     GCW_IDLE    nothing runs                                                         the JS thread begins a walk when the heap has grown
     GCW_WALK    the reader lists the objects and counts the references it can read
     GCW_COPY    the JS thread copies, a few at a time, what the objects hold of whose class only a mark function knows (those of the host, Map, ...)
     GCW_REST    the reader takes those in, and finds what is not held from outside
     GCW_READY   the JS thread checks the groups and frees them, a few at a time

   Where the reader may look. Everything it follows is first looked up: it has to lie in a region of the allocator, in a block too large for one, or in the
   nursery's range. During a walk such memory is used again but not given back to the system (js_mem_drop); it goes when the walk has ended. A block that
   is no object has the type JS_GC_OBJ_NONE, which is written when it is freed. */

#define GCW_OBJ_BITS 28                         /* of a word of the side table: the count, or the place among the dead */
#define GCW_NODE (1u << 31)
#define GCW_LIVE (1u << 30)
#define GCW_DEAD (1u << 29)
#define GCW_REST_MASK ((1u << GCW_OBJ_BITS) - 1)
#define GCW_RING 32
#define GCW_WORDS (1u << 12)                    /* for 64 KB: blocks begin at multiples of 16 */
#define GCW_BATCH 1000                          /* so many members are checked and freed at a time */

enum { GCW_IDLE, GCW_WALK, GCW_COPY, GCW_REST, GCW_READY };

typedef struct GCWCopy { uintptr_t p; size_t at; } GCWCopy;

struct JSGCReader {
    int state, cancel, quit, refs;              /* atomic */
    sem_t wake;
    /* what a walk begins with, written by the JS thread */
    uintptr_t *reg; uint32_t reg_cap;           /* the regions, by a hash of their address; the lowest bit: one of arenas */
    GCWHuge *huge; uint32_t huge_n;
    uint8_t *special; uint32_t special_n;       /* by class: only a mark function knows what such an object holds */
    void **root; size_t root_n, root_cap;       /* what the registers held */
    void *nursery; uint32_t chunks;
    /* the side table: pages of words, by the upper bits of the address */
    uintptr_t *key; uint32_t **page; uint32_t key_cap, key_n;
    uint32_t **block; size_t block_n, block_cap, pool_n;
    uintptr_t last; uint32_t *last_page;
    uintptr_t last_reg;
    void **node; size_t node_n, node_cap;
    void **stk; size_t sp, stk_cap;
    void **dead; size_t dead_n, dead_cap;
    int32_t *rest; uint32_t *up, *size, *group; size_t dead_room;
    uint32_t *ring[GCW_RING]; void *ring_p[GCW_RING]; uint32_t ring_n, cur;
    bool failed;                                /* no memory */
    void **spec; size_t spec_n, spec_cap;       /* for the JS thread: whose references to copy */
    GCWCopy *copy; size_t copy_cap;
    /* what the JS thread copied: an object, how much it holds, and that, one after the other */
    void **held; size_t held_n, held_cap, held_objs;
    /* the suggestion */
    void **res; uint32_t *start; uint32_t groups;
    uint64_t cycles, walk_most, walk_all;
    /* of the JS thread alone */
    void *kept; size_t kept_n, kept_now, kept_most;     /* memory that goes when the walk has ended, linked through its first word */
    size_t base, size0, spec_at; uint32_t group_at;     /* in use after the last walk, and when this one began */
    int32_t *rc, *out; uint32_t *of; size_t m_cap; uint32_t check_g;
    int grow, floor;                            /* a walk begins when the heap has grown by so many percent and MB */
    uint64_t t_done, t_seen, took[6];           /* when a part ended and the next began, and what each part of all walks took: see gcw_stats */
    uint64_t t0, walks, looked, suggested, found, refused, refused_n, copied;
};
typedef struct JSGCReader JSGCReader;

/* Whether memory has to stay: from the begin of a walk until its suggestions are done with, which are addresses. */
static bool gcw_reads(JSRuntime *rt)
{
    return rt->gcw != NULL && __atomic_load_n(&rt->gcw->state, __ATOMIC_RELAXED) != GCW_IDLE;
}

static bool gcw_keep(JSRuntime *rt, void *p, size_t size)
{
    JSGCReader *w = rt->gcw;

    if (!gcw_reads(rt))
        return false;
    *(void **)p = w->kept;
    w->kept = p;
    w->kept_now += size;
    return true;
}

static bool gcw_grow(void *pt, size_t *cap, size_t need, size_t size)
{
    size_t n = need > *cap * 2 ? need : *cap * 2;
    void *t;

    if (n < 1024)
        n = 1024;
    t = __builtin_realloc(*(void **)pt, n * size);
    if (t == NULL)
        return false;
    *(void **)pt = t;
    *cap = n;
    return true;
}

/* ---- the reader ---- */

/* The JS thread writes what is read here at the same time. That is meant: each word is read once, whole, and every use of it holds for any value. ThreadSanitizer
   would report each such pair, so these few functions, and no others, are not instrumented. */
#if defined(__SANITIZE_THREAD__) || (defined(__has_feature) && __has_feature(thread_sanitizer))
#define GCW_RACY __attribute__((no_sanitize("thread")))
#define GCW_INLINE no_inline
#else
#define GCW_RACY
#define GCW_INLINE inline __attribute__((always_inline))
#endif

static GCW_INLINE GCW_RACY uint64_t gcw_u64(const void *p) { return *(const volatile uint64_t *)p; }
static GCW_INLINE GCW_RACY uint8_t gcw_u8(const void *p) { return *(const volatile uint8_t *)p; }
static GCW_INLINE GCW_RACY uint16_t gcw_u16(const void *p) { return *(const volatile uint16_t *)p; }
static GCW_INLINE GCW_RACY uint32_t gcw_u32(const void *p) { return *(const volatile uint32_t *)p; }
static GCW_INLINE GCW_RACY JSValue gcw_value(const JSValue *p)
{
    union { JSValue v; uint64_t w[(sizeof(JSValue) + 7) / 8]; } u;
    size_t i;

    for (i = 0; i < countof(u.w); i++)
        u.w[i] = ((const volatile uint64_t *)p)[i];
    return u.v;
}
static GCW_INLINE GCW_RACY void gcw_words(void *to, const void *from, size_t size)
{
    size_t i;

    for (i = 0; i < size / 8; i++)
        ((uint64_t *)to)[i] = ((const volatile uint64_t *)from)[i];
}

static inline uint32_t gcw_hash(uintptr_t k) { return (uint32_t)(k * 0x9E3779B1u) ^ (uint32_t)(k >> 7); }

/* The entry for the region that `a` is in, or 0. */
static inline uintptr_t gcw_region(const JSGCReader *w, uintptr_t a)
{
    uintptr_t base = a & ~(uintptr_t)(JS_REGION_SIZE - 1);
    uint32_t i;

    for (i = gcw_hash(base >> 21) & (w->reg_cap - 1); w->reg[i] != 0; i = (i + 1) & (w->reg_cap - 1))
        if ((w->reg[i] & ~(uintptr_t)1) == base)
            return w->reg[i];
    return 0;
}

/* Whether `size` bytes from `a` can be read. */
static inline bool gcw_ok(JSGCReader *w, uintptr_t a, size_t size)
{
    uintptr_t base = a & ~(uintptr_t)(JS_REGION_SIZE - 1);
    uint32_t i;

    if (unlikely((a & 7) != 0))
        return false;
    if (a - (uintptr_t)Y_BASE < Y_REGION_SZ)
        return size <= Y_REGION_SZ - (a - (uintptr_t)Y_BASE);
    if (likely(a - base + size <= JS_REGION_SIZE)) {
        if (likely(base == w->last_reg))
            return true;
        if (gcw_region(w, a) != 0) {
            w->last_reg = base;
            return true;
        }
    }
    for (i = 0; i < w->huge_n; i++)
        if (a - w->huge[i].p < w->huge[i].size && size <= w->huge[i].size - (a - w->huge[i].p))
            return true;
    return false;
}

static uint32_t *gcw_page(JSGCReader *w, uintptr_t k, bool make)
{
    uint32_t i;

    if (unlikely(w->key_n * 2 >= w->key_cap)) {
        uint32_t cap = w->key_cap ? w->key_cap * 2 : 1024, j;
        uintptr_t *key = __builtin_calloc(cap, sizeof(*key));
        uint32_t **page = __builtin_calloc(cap, sizeof(*page));

        if (key == NULL || page == NULL) {
            __builtin_free(key);
            __builtin_free(page);
            w->failed = true;
            return NULL;
        }
        for (i = 0; i < w->key_cap; i++) {
            if (w->key[i] == 0)
                continue;
            for (j = gcw_hash(w->key[i]) & (cap - 1); key[j] != 0; j = (j + 1) & (cap - 1));
            key[j] = w->key[i];
            page[j] = w->page[i];
        }
        __builtin_free(w->key);
        __builtin_free(w->page);
        w->key = key;
        w->page = page;
        w->key_cap = cap;
    }
    for (i = gcw_hash(k) & (w->key_cap - 1); w->key[i] != 0; i = (i + 1) & (w->key_cap - 1))
        if (w->key[i] == k)
            return w->page[i];
    if (!make)
        return NULL;
    if ((w->pool_n & 63) == 0 && w->pool_n / 64 == w->block_n) {
        if (w->block_n == w->block_cap && !gcw_grow(&w->block, &w->block_cap, w->block_n + 1, sizeof(*w->block))) {
            w->failed = true;
            return NULL;
        }
        w->block[w->block_n] = __builtin_calloc(64, GCW_WORDS * sizeof(uint32_t));
        if (w->block[w->block_n] == NULL) {
            w->failed = true;
            return NULL;
        }
        w->block_n++;
    }
    w->key[i] = k;
    w->key_n++;
    w->page[i] = w->block[w->pool_n / 64] + (w->pool_n & 63) * GCW_WORDS;
    w->pool_n++;
    return w->page[i];
}

static inline uint32_t *gcw_word(JSGCReader *w, uintptr_t p, bool make)
{
    uintptr_t k = p >> 16;

    if (k != w->last) {
        uint32_t *page = gcw_page(w, k, make);

        if (page == NULL)
            return NULL;
        w->last = k;
        w->last_page = page;
    }
    return &w->last_page[(p >> 4) & (GCW_WORDS - 1)];
}

static inline bool gcw_push(JSGCReader *w, void ***t, size_t *n, size_t *cap, void *p)
{
    if (unlikely(*n == *cap) && !gcw_grow(t, cap, *n + 1, sizeof(void *))) {
        w->failed = true;
        return false;
    }
    (*t)[(*n)++] = p;
    return true;
}

typedef void GCWRef(JSGCReader *w, void *p);

/* What `p` holds, as far as it can be read. True: there is more, which only a mark function knows. */
static inline __attribute__((always_inline)) bool gcw_held(JSGCReader *w, void *gp, GCWRef *f)
{
    union { JSMallocBlockHeader h; uint64_t w; } h;
    union { JSObject o; uint64_t w[sizeof(JSObject) / 8]; } o;
    uint32_t i, n, mask;
    JSShape *sh;
    JSShapeProperty *pr;
    bool more = false;

    h.w = gcw_u64((uint8_t *)gp - offsetof(JSMallocBlockHeader, user_data));
    switch (h.h.gc_obj_type) {
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        break;
    case JS_GC_OBJ_TYPE_VAR_REF: {
        JSVarRef *vr = gp;

        if (gcw_u8(&vr->is_detached)) {
            JSValue v = gcw_value(&vr->value);

            if (JS_VALUE_HAS_REF_COUNT(v) && JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT)
                f(w, JS_VALUE_GET_PTR(v));
        }
        return false;
    }
    case JS_GC_OBJ_TYPE_SHAPE: {
        void *t;

        sh = gp;
        if ((t = (void *)(uintptr_t)gcw_u64(&sh->proto)) != NULL)
            f(w, t);
        if ((t = (void *)(uintptr_t)gcw_u64(&sh->parent)) != NULL)
            f(w, t);
        return false;
    }
    default:
        return h.h.gc_obj_type == JS_GC_OBJ_TYPE_ASYNC_FUNCTION;
    }
    gcw_words(&o, gp, sizeof(o));
    sh = o.o.shape;
    if (o.o.has_weak_ref || o.o.class_id >= w->special_n || w->special[o.o.class_id])
        more = true;
    if (!gcw_ok(w, (uintptr_t)sh, sizeof(*sh)))
        return more;
    f(w, sh);
    n = gcw_u32(&sh->prop_count);
    mask = gcw_u32(&sh->prop_hash_mask);
    if (n != 0 && n < (1u << 24) && mask < (1u << 26)) {
        pr = (JSShapeProperty *)((uint32_t *)sh->hash_table + (size_t)mask + 1);
        if (gcw_ok(w, (uintptr_t)pr & ~(uintptr_t)7, n * sizeof(*pr) + 8) && gcw_ok(w, (uintptr_t)o.o.prop, n * sizeof(JSProperty)) &&
            gcw_u64(&((JSObject *)gp)->shape) == (uintptr_t)sh) {
            for (i = 0; i < n; i++, pr++) {
                union { JSShapeProperty p; uint32_t w[2]; } e;
                JSProperty *q = &o.o.prop[i];

                e.w[0] = gcw_u32(pr);
                e.w[1] = gcw_u32((uint32_t *)pr + 1);
                if (e.p.atom == JS_ATOM_NULL)
                    continue;
                if (likely(!(e.p.flags & JS_PROP_TMASK))) {
                    JSValue v = gcw_value(&q->u.value);

                    if (JS_VALUE_HAS_REF_COUNT(v) && JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT)
                        f(w, JS_VALUE_GET_PTR(v));
                } else if ((e.p.flags & JS_PROP_TMASK) == JS_PROP_VARREF) {
                    f(w, (void *)(uintptr_t)gcw_u64(&q->u.var_ref));
                } else if ((e.p.flags & JS_PROP_TMASK) == JS_PROP_GETSET) {
                    more = true;        /* see gcw_copy_one */
                }
            }
        }
    }
    if (o.o.class_id == JS_CLASS_BYTECODE_FUNCTION) {
        JSFunctionBytecode *b = o.o.u.func.function_bytecode;

        if (o.o.u.func.home_object)
            f(w, o.o.u.func.home_object);
        if (o.o.u.func.var_refs != NULL && gcw_ok(w, (uintptr_t)b, sizeof(*b))) {
            int count;

            count = (int)gcw_u16(&b->closure_var_count);
            if (count > 0 && count < 65536 && gcw_ok(w, (uintptr_t)o.o.u.func.var_refs, (size_t)count * sizeof(void *)))
                for (i = 0; i < (uint32_t)count; i++) {
                    void *vr = (void *)(uintptr_t)gcw_u64(&o.o.u.func.var_refs[i]);

                    if (vr != NULL)
                        f(w, vr);
                }
        }
    } else if (o.o.class_id == JS_CLASS_ARRAY && JS_ARR_GENERIC(&o.o)) {
        JSValue *e = o.o.u.array.u.values;

        n = js_array_held(&o.o);
        if (n != 0 && gcw_ok(w, (uintptr_t)e, (size_t)n * sizeof(*e)))
            for (i = 0; i < n; i++) {
                JSValue v = gcw_value(&e[i]);

                if (JS_VALUE_HAS_REF_COUNT(v) && JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT)
                    f(w, JS_VALUE_GET_PTR(v));
            }
    }
    return more;
}

static inline GCWCopy *gcw_copy_of(const JSGCReader *w, uintptr_t p)
{
    size_t i = gcw_hash(p >> 4) & (w->copy_cap - 1);

    while (w->copy[i].p != 0 && w->copy[i].p != p)
        i = (i + 1) & (w->copy_cap - 1);
    return &w->copy[i];
}

/* All of it: also what the JS thread copied. */
static inline __attribute__((always_inline)) void gcw_held_all(JSGCReader *w, void *p, GCWRef *f)
{
    if (unlikely(gcw_held(w, p, f)) && w->copy_cap != 0) {
        GCWCopy *c = gcw_copy_of(w, (uintptr_t)p);

        if (c->p != 0) {
            size_t i, n = (size_t)w->held[c->at + 1];

            for (i = 0; i < n; i++)
                f(w, w->held[c->at + 2 + i]);
        }
    }
}

/* A reference is looked at when its word has had time to come into the cache. */
static inline __attribute__((always_inline)) void gcw_soon(JSGCReader *w, void *p, void (*now)(JSGCReader *w, uint32_t *word, void *p))
{
    uint32_t k, *word, *old;
    void *old_p;

    if (unlikely((uintptr_t)p & 7) || (word = gcw_word(w, (uintptr_t)p, false)) == NULL)
        return;
    k = w->ring_n++ & (GCW_RING - 1);
    old = w->ring[k];
    old_p = w->ring_p[k];
    __builtin_prefetch(word, 1);
    w->ring[k] = word;
    w->ring_p[k] = p;
    if (old != NULL)
        now(w, old, old_p);
}
static inline bool gcw_flush(JSGCReader *w, void (*now)(JSGCReader *w, uint32_t *word, void *p))
{
    bool some = false;
    uint32_t k;

    for (k = 0; k < GCW_RING; k++) {
        uint32_t *word = w->ring[k];

        if (word == NULL)
            continue;
        w->ring[k] = NULL;
        now(w, word, w->ring_p[k]);
        some = true;
    }
    return some;
}

static inline void gcw_count_now(JSGCReader *w, uint32_t *word, void *p) { if ((*word & GCW_NODE) && (*word & GCW_REST_MASK)) --*word; }
static void gcw_count(JSGCReader *w, void *p) { gcw_soon(w, p, gcw_count_now); }

static inline void gcw_live_now(JSGCReader *w, uint32_t *word, void *p)
{
    if ((*word & (GCW_NODE | GCW_LIVE)) == GCW_NODE) {
        *word |= GCW_LIVE;
        __builtin_prefetch(p);
        gcw_push(w, &w->stk, &w->sp, &w->stk_cap, p);
    }
}
static void gcw_live(JSGCReader *w, void *p) { gcw_soon(w, p, gcw_live_now); }

static inline bool gcw_cancelled(JSGCReader *w) { return w->failed || __atomic_load_n(&w->cancel, __ATOMIC_RELAXED); }

/* The block with the header `h`, whose user part is `p`, if it is an object. */
static inline void gcw_enter(JSGCReader *w, JSMallocBlockHeader h, void *p)
{
    uint32_t *word;

    if (h.gc_obj_type == JS_GC_OBJ_TYPE_VAR_REF) {
        JSVarRef *vr = p;

        if (!gcw_u8(&vr->is_detached) && !gcw_u8(&vr->is_coro))
            return;                             /* no object: its frame has it */
    } else if (h.gc_obj_type != JS_GC_OBJ_TYPE_JS_OBJECT && h.gc_obj_type != JS_GC_OBJ_TYPE_SHAPE && h.gc_obj_type != JS_GC_OBJ_TYPE_ASYNC_FUNCTION) {
        return;                                 /* what others hold is held from outside */
    }
    word = gcw_word(w, (uintptr_t)p, true);
    if (word == NULL || !gcw_push(w, &w->node, &w->node_n, &w->node_cap, p))
        return;
    /* what is parked or in the table of a search has no count of its own: it counts as held */
    *word = GCW_NODE | (h.ref_count <= 0 || h.in_zct || h.enrolled || h.mark ? GCW_REST_MASK : (uint32_t)h.ref_count & GCW_REST_MASK);
}

static void gcw_enter_all(JSGCReader *w)
{
    uint32_t r, i, k;

    for (r = 0; r < w->reg_cap; r++) {
        uintptr_t base = w->reg[r] & ~(uintptr_t)1;
        uint32_t n;

        if (!(w->reg[r] & 1))
            continue;
        n = gcw_u32(&((JSArenaRegion *)base)->n_fresh);
        if (n > JS_REGION_ARENAS)
            n = JS_REGION_ARENAS;
        for (i = 0; i < n; i++) {
            JSArena *ar = (JSArena *)(base + 64 + (size_t)i * JS_REGION_STRIDE);
            uint32_t bsi = gcw_u8(&ar->block_size_idx), size, m;

            if (bsi >= JS_ARENA_BLOCK_SIZE_COUNT)
                continue;
            size = arena_block_sizes[bsi];
            m = (JS_ARENA_SIZE - sizeof(JSArena)) / size;
            for (k = 0; k < m; k++) {
                union { JSMallocBlockHeader h; uint64_t w; } h;
                uint8_t *b = ar->blocks + (size_t)k * size;

                h.w = gcw_u64(b);
                if (h.h.gc_obj_type != JS_GC_OBJ_NONE)
                    gcw_enter(w, h.h, b + offsetof(JSMallocBlockHeader, user_data));
            }
        }
        if (gcw_cancelled(w))
            return;
    }
    for (r = 0; r < w->chunks; r++) {
        YChunk *c = (YChunk *)(uintptr_t)(Y_BASE + (uint64_t)r * y_chunk_sz);
        uint32_t stride;

        if ((void *)(uintptr_t)gcw_u64(&c->nur) != w->nursery || (stride = gcw_u32(&c->stride)) < Y_CELL_MIN)
            continue;
        for (k = 0; k < Y_OCC_WORDS; k++) {
            uint64_t bits = gcw_u64(&Y_OCC_OF(c)[k]);

            for (; bits != 0; bits &= bits - 1) {
                size_t at = 64 + ((size_t)k * 64 + ctz64(bits)) * stride;
                union { JSMallocBlockHeader h; uint64_t w; } h;

                if (at + stride > y_chunk_sz)
                    break;
                h.w = gcw_u64((uint8_t *)c + at);
                gcw_enter(w, h.h, (uint8_t *)c + at + offsetof(JSMallocBlockHeader, user_data));
            }
        }
        if (gcw_cancelled(w))
            return;
    }
}

static void gcw_clear(JSGCReader *w)
{
    size_t i;

    w->last = 0;
    for (i = 0; i < w->node_n; i++)
        *gcw_word(w, (uintptr_t)w->node[i], false) = 0;
    w->node_n = 0;
    memset(w->ring, 0, sizeof(w->ring));
}

/* First part: the objects and the references that can be read. */
static void gcw_walk(JSGCReader *w)
{
    size_t i;

    w->node_n = w->spec_n = w->sp = w->dead_n = 0;
    w->last = w->last_reg = 0;
    w->groups = 0;
    memset(w->ring, 0, sizeof(w->ring));
    gcw_enter_all(w);
    for (i = 0; i < w->node_n; i++) {
        if (unlikely((i & 1023) == 0) && gcw_cancelled(w))
            return;
        if (i + 6 < w->node_n)
            __builtin_prefetch((uint8_t *)w->node[i + 6] + 24);
        if (gcw_held(w, w->node[i], gcw_count))
            gcw_push(w, &w->spec, &w->spec_n, &w->spec_cap, w->node[i]);
    }
    gcw_flush(w, gcw_count_now);
}

static uint32_t gcw_root(JSGCReader *w, uint32_t i)
{
    while (w->up[i] != i)
        i = w->up[i] = w->up[w->up[i]];
    return i;
}

/* The place of `p` among the dead, or -1. */
static inline int64_t gcw_dead_at(JSGCReader *w, void *p)
{
    uint32_t *word;

    if (((uintptr_t)p & 7) || (word = gcw_word(w, (uintptr_t)p, false)) == NULL || (*word & (GCW_NODE | GCW_DEAD)) != (GCW_NODE | GCW_DEAD))
        return -1;
    return *word & GCW_REST_MASK;
}
static void gcw_count_dead(JSGCReader *w, void *p)
{
    int64_t i = gcw_dead_at(w, p);

    if (i >= 0)
        w->rest[i]--;
}
static void gcw_live_dead(JSGCReader *w, void *p)
{
    int64_t i = gcw_dead_at(w, p);

    if (i >= 0 && w->rest[i] == 0) {
        w->rest[i] = 1;
        gcw_push(w, &w->stk, &w->sp, &w->stk_cap, p);
    }
}
static void gcw_join(JSGCReader *w, void *p)
{
    int64_t i = gcw_dead_at(w, p);
    uint32_t a, b;

    if (i < 0 || w->rest[i] != 0)
        return;
    a = gcw_root(w, w->cur);
    b = gcw_root(w, (uint32_t)i);
    if (a < b)
        w->up[b] = a;
    else
        w->up[a] = b;
}

/* Second part: what is held from outside, and what that reaches. The rest is looked at once more, with the counts of now, and split into groups that
   hang together. */
static void gcw_finish(JSGCReader *w)
{
    size_t i, at, cap;

    for (cap = 1024; cap < w->held_objs * 2; cap *= 2);
    if (cap > w->copy_cap) {
        __builtin_free(w->copy);
        w->copy_cap = 0;
        w->copy = __builtin_malloc(cap * sizeof(*w->copy));
        if (w->copy == NULL) {
            w->failed = true;
            return;
        }
        w->copy_cap = cap;
    }
    memset(w->copy, 0, w->copy_cap * sizeof(*w->copy));
    for (at = 0; at < w->held_n; at += 2 + (size_t)w->held[at + 1]) {
        GCWCopy *c = gcw_copy_of(w, (uintptr_t)w->held[at]);

        c->p = (uintptr_t)w->held[at];
        c->at = at;
        for (i = 0; i < (size_t)w->held[at + 1]; i++)
            gcw_count(w, w->held[at + 2 + i]);
    }
    gcw_flush(w, gcw_count_now);
    for (i = 0; i < w->root_n; i++)
        gcw_live(w, w->root[i]);
    gcw_flush(w, gcw_live_now);
    for (i = 0; i < w->node_n; i++) {
        uint32_t *word = gcw_word(w, (uintptr_t)w->node[i], false);

        if (unlikely((i & 1023) == 0) && gcw_cancelled(w))
            return;
        if (!(*word & GCW_LIVE) && (*word & GCW_REST_MASK))
            gcw_live_now(w, word, w->node[i]);
        while (w->sp != 0)
            gcw_held_all(w, w->stk[--w->sp], gcw_live);
    }
    while (gcw_flush(w, gcw_live_now) || w->sp != 0)
        while (w->sp != 0)
            gcw_held_all(w, w->stk[--w->sp], gcw_live);
    if (gcw_cancelled(w))
        return;

    for (i = 0; i < w->node_n; i++) {
        uint32_t *word = gcw_word(w, (uintptr_t)w->node[i], false);

        if (*word & GCW_LIVE)
            continue;
        if (w->dead_n >= GCW_REST_MASK || !gcw_push(w, &w->dead, &w->dead_n, &w->dead_cap, w->node[i]))
            return;
        *word = GCW_NODE | GCW_DEAD | (uint32_t)(w->dead_n - 1);
    }
    if (w->dead_n == 0)
        return;
    if (w->dead_n > w->dead_room) {
        size_t n = w->dead_n + w->dead_n / 2;

        __builtin_free(w->rest);
        __builtin_free(w->up);
        __builtin_free(w->size);
        __builtin_free(w->group);
        __builtin_free(w->start);
        __builtin_free(w->res);
        w->rest = __builtin_malloc(n * 4);
        w->up = __builtin_malloc(n * 4);
        w->size = __builtin_malloc(n * 4);
        w->group = __builtin_malloc(n * 4);
        w->start = __builtin_malloc((n + 1) * 4);
        w->res = __builtin_malloc(n * sizeof(void *));
        w->dead_room = n;
        if (!w->rest || !w->up || !w->size || !w->group || !w->start || !w->res) {
            w->dead_room = 0;
            w->failed = true;
            return;
        }
    }
    for (i = 0; i < w->dead_n; i++) {
        union { JSMallocBlockHeader h; uint64_t w; } h;

        if (i + 12 < w->dead_n)
            __builtin_prefetch((uint8_t *)w->dead[i + 12] - 8);
        h.w = gcw_u64((uint8_t *)w->dead[i] - offsetof(JSMallocBlockHeader, user_data));
        w->rest[i] = h.h.gc_obj_type == JS_GC_OBJ_NONE || h.h.ref_count <= 0 || h.h.in_zct || h.h.enrolled || h.h.mark ? 1 << 30 : h.h.ref_count;
    }
    for (i = 0; i < w->dead_n; i++) {
        if (i + 6 < w->dead_n)
            __builtin_prefetch((uint8_t *)w->dead[i + 6] + 24);
        gcw_held_all(w, w->dead[i], gcw_count_dead);
    }
    for (i = 0; i < w->dead_n; i++) {
        if (w->rest[i] == 0)
            continue;
        gcw_push(w, &w->stk, &w->sp, &w->stk_cap, w->dead[i]);
        while (w->sp != 0)
            gcw_held_all(w, w->stk[--w->sp], gcw_live_dead);
    }
    if (gcw_cancelled(w))
        return;
    for (i = 0; i < w->dead_n; i++) {
        w->up[i] = (uint32_t)i;
        w->size[i] = 0;
    }
    for (i = 0; i < w->dead_n; i++) {
        if (w->rest[i] != 0)
            continue;
        w->cur = (uint32_t)i;
        gcw_held_all(w, w->dead[i], gcw_join);
    }
    for (i = 0; i < w->dead_n; i++) {           /* the root of a group is its first member */
        uint32_t r;

        if (w->rest[i] != 0)
            continue;
        r = gcw_root(w, (uint32_t)i);
        if (r == i)
            w->group[i] = w->groups++;
        w->size[w->group[r]]++;
        w->up[i] = r;
    }
    w->start[0] = 0;
    for (i = 0; i < w->groups; i++)
        w->start[i + 1] = w->start[i] + w->size[i];
    memset(w->size, 0, w->groups * sizeof(*w->size));
    for (i = 0; i < w->dead_n; i++) {
        uint32_t g;

        if (w->rest[i] != 0)
            continue;
        g = w->group[w->up[i]];
        w->res[w->start[g] + w->size[g]++] = w->dead[i];
    }
}

static void js_mem_free_kept(void *p)
{
    while (p != NULL) {
        void *next = *(void **)p;

        __builtin_free(p);
        p = next;
    }
}

/* The last of the two threads takes it away. */
static void gcw_unref(JSGCReader *w)
{
    size_t i;

    if (__atomic_sub_fetch(&w->refs, 1, __ATOMIC_ACQ_REL) != 0)
        return;
    js_mem_free_kept(w->kept);
    for (i = 0; i < w->block_n; i++)
        __builtin_free(w->block[i]);
    sem_destroy(&w->wake);
    {
        void *t[] = { w->reg, w->huge, w->special, w->root, w->key, w->page, w->block, w->node, w->stk, w->dead, w->rest, w->up, w->size, w->group, w->spec,
                      w->copy, w->held, w->res, w->start, w->rc, w->out, w->of };

        for (i = 0; i < countof(t); i++)
            __builtin_free(t[i]);
    }
    __builtin_free(w);
}

static void gcw_thread(void *opaque)
{
    JSGCReader *w = opaque;

    for (;;) {
        uint64_t t;
        int s;

        while (sem_wait(&w->wake) != 0);
        if (__atomic_load_n(&w->quit, __ATOMIC_ACQUIRE))
            break;
        s = __atomic_load_n(&w->state, __ATOMIC_ACQUIRE);
        if (s != GCW_WALK && s != GCW_REST)
            continue;
        t = gcr_clock();
        if (s == GCW_WALK) {
            w->failed = false;
            gcw_walk(w);
            s = GCW_COPY;
        } else {
            gcw_finish(w);
            s = GCW_READY;
        }
        if (gcw_cancelled(w)) {
            w->groups = 0;
            w->spec_n = 0;
            s = GCW_READY;
        }
        if (s == GCW_READY) {
            w->walk_all = w->node_n;
            gcw_clear(w);
        }
        w->cycles += gcr_clock() - t;
        w->t_done = js_cycles();
        __atomic_store_n(&w->state, s, __ATOMIC_RELEASE);
    }
    gcw_unref(w);
}

/* ---- the JS thread ---- */

/* `p`, which the reader named: is it an object now? Exact, for memory that the program uses. */
static bool gcw_is_object(JSRuntime *rt, JSGCReader *w, void *p)
{
    const JSMallocBlockHeader *b = container_of(p, JSMallocBlockHeader, user_data);
    uintptr_t a = (uintptr_t)b;
    JSGCObjectHeader *h = p;

    if (a - (uintptr_t)Y_BASE < Y_REGION_SZ) {
        YChunk *c = Y_CHUNK_OF(p);
        uint32_t i;

        if (c->nur != rt->nursery || c->stride < Y_CELL_MIN || (a & (y_chunk_sz - 1)) < 64)
            return false;
        i = (uint32_t)((a & (y_chunk_sz - 1)) - 64) / c->stride;
        if ((uintptr_t)c + 64 + (size_t)i * c->stride != a || !(Y_OCC_OF(c)[i / 64] >> (i % 64) & 1))
            return false;
    } else {
        uintptr_t r = gcw_region(w, a);
        JSArena *ar;
        uint32_t i, size;

        if (!(r & 1))
            return false;
        r &= ~(uintptr_t)1;
        if (a < r + 64)
            return false;
        ar = (JSArena *)(r + 64 + (a - r - 64) / JS_REGION_STRIDE * JS_REGION_STRIDE);
        if (a < (uintptr_t)ar->blocks || ar->block_size_idx >= JS_ARENA_BLOCK_SIZE_COUNT)
            return false;
        size = arena_block_sizes[ar->block_size_idx];
        i = (uint32_t)(a - (uintptr_t)ar->blocks) / size;
        if (i >= (JS_ARENA_SIZE - sizeof(JSArena)) / size || (uintptr_t)ar->blocks + (size_t)i * size != a)
            return false;
    }
    if (JS_REF_COUNT(h) <= 0 || JS_REF_COUNT(h) >= GCL_MEMBER || JS_GC_IN_ZCT(h) || JS_GC_MARK(h) || JS_GC_ENROLLED(h))
        return false;
    switch (JS_GC_TYPE(h)) {
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        return ((JSObject *)h)->shape != NULL;
    case JS_GC_OBJ_TYPE_VAR_REF:
        return ((JSVarRef *)h)->is_detached || ((JSVarRef *)h)->is_coro;
    case JS_GC_OBJ_TYPE_SHAPE:
    case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
        return true;
    default:
        return false;
    }
}

static void gcw_copy_one(JSRuntime *rt, JSGCObjectHeader *p)
{
    JSGCReader *w = rt->gcw;

    if (unlikely(w->held_n == w->held_cap) && !gcw_grow(&w->held, &w->held_cap, w->held_n + 1, sizeof(void *))) {
        w->failed = true;
        return;
    }
    w->held[w->held_n++] = p;
}

/* What the reader could not read of `p`: what its class or a weak reference to it holds, and its accessors. */
static void gcw_copy_object(JSRuntime *rt, JSGCReader *w, void *gp)
{
    size_t at = w->held_n;
    JSObject *p = gp;

    gcw_copy_one(rt, gp);
    gcw_copy_one(rt, NULL);
    if (JS_GC_TYPE(&p->header) == JS_GC_OBJ_TYPE_JS_OBJECT) {
        JSShapeProperty *pr = get_shape_prop(p->shape);
        int i;

        for (i = 0; i < p->shape->prop_count; i++, pr++)
            if (pr->atom != JS_ATOM_NULL && (pr->flags & JS_PROP_TMASK) == JS_PROP_GETSET)
                mark_prop_special(rt, &p->prop[i], pr, gcw_copy_one);
        if (p->has_weak_ref)
            mark_weak_map_value(rt, weak_head(rt, p), gcw_copy_one);
        if (p->class_id >= w->special_n || w->special[p->class_id])
            if (rt->class_array[p->class_id].gc_mark != NULL)
                rt->class_array[p->class_id].gc_mark(rt, JS_MKPTR(JS_TAG_OBJECT, p), gcw_copy_one);
    } else if (JS_GC_TYPE(&p->header) == JS_GC_OBJ_TYPE_ASYNC_FUNCTION) {
        mark_children(rt, &p->header, gcw_copy_one);
    }
    if (likely(!w->failed)) {
        w->held[at + 1] = (void *)(w->held_n - at - 2);
        w->held_objs++;
    }
}

static void gcw_check_edge(JSRuntime *rt, JSGCObjectHeader *c)
{
    JSGCReader *w = rt->gcw;
    uint32_t k;

    if (JS_REF_COUNT(c) < GCL_MEMBER)
        return;
    k = (uint32_t)JS_REF_COUNT(c) - GCL_MEMBER;
    if (w->of[k] == w->check_g)
        w->out[k]--;
}

/* The groups from `a` to before `b`. Those whose members have no references but each other's go to `garbage`, with their counts as they are. */
static void gcw_check(JSRuntime *rt, uint32_t a, uint32_t b, struct list_head *garbage)
{
    JSGCReader *w = rt->gcw;
    JSGCObjectHeader **m = (JSGCObjectHeader **)w->res + w->start[a];
    uint32_t n = w->start[b] - w->start[a], i, g;

    if (n > w->m_cap) {
        size_t cap = n < GCW_BATCH * 2 ? GCW_BATCH * 2 : n;
        int32_t *rc = __builtin_malloc(cap * 4), *out = __builtin_malloc(cap * 4);
        uint32_t *of = __builtin_malloc(cap * 4);

        if (!rc || !out || !of) {
            __builtin_free(rc);
            __builtin_free(out);
            __builtin_free(of);
            return;
        }
        __builtin_free(w->rc);
        __builtin_free(w->out);
        __builtin_free(w->of);
        w->rc = rc;
        w->out = out;
        w->of = of;
        w->m_cap = cap;
    }
    for (i = 0, g = a; i < n; i++) {
        while (i + w->start[a] >= w->start[g + 1])
            g++;
        w->of[i] = g;
        if (i + 12 < n)
            __builtin_prefetch((uint8_t *)m[i + 12] - 8, 1);
        if (unlikely(!gcw_is_object(rt, w, m[i]))) {        /* the group is dropped */
            w->rc[i] = -1;
            w->out[i] = GCL_MEMBER;
            continue;
        }
        w->rc[i] = w->out[i] = JS_REF_COUNT(m[i]);
        JS_REF_COUNT(m[i]) = GCL_MEMBER + (int32_t)i;
    }
    for (i = 0; i < n; i++) {
        if (i + 6 < n)
            __builtin_prefetch((uint8_t *)m[i + 6] + 56);
        if (unlikely(w->rc[i] < 0))
            continue;
        w->check_g = w->of[i];
        if (!mark_children_fast(rt, m[i], gcw_check_edge))
            mark_children(rt, m[i], gcw_check_edge);
    }
    for (i = 0; i < n; i++)
        if (likely(w->rc[i] >= 0))
            JS_REF_COUNT(m[i]) = w->rc[i];
    for (i = 0; i < n; ) {
        uint32_t end = w->start[w->of[i] + 1] - w->start[a], k;
        bool all = true;

        for (k = i; k < end; k++)
            all &= w->out[k] == 0;
        if (!all) {
            w->refused++;
            w->refused_n += end - i;
            i = end;
            continue;
        }
        w->found += end - i;
        for (; i < end; i++) {
            JS_GC_MARK(m[i]) = 1;
            if (JS_GC_TYPE(m[i]) == JS_GC_OBJ_TYPE_JS_OBJECT)
                ((JSObject *)m[i])->gc_cut = 0;
            list_del(&m[i]->link);
            list_add_tail(&m[i]->link, garbage);
        }
    }
}

static void gcw_root_range(void *opaque, JSValue *regs, uint32_t n)
{
    JSGCReader *w = opaque;
    uint32_t i;

    for (i = 0; i < n; i++)
        if (JS_VALUE_HAS_REF_COUNT(regs[i]) && JS_VALUE_GET_TAG(regs[i]) == JS_TAG_OBJECT)
            gcw_push(w, &w->root, &w->root_n, &w->root_cap, JS_VALUE_GET_PTR(regs[i]));
}

/* With the registers pinned and the nursery empty. */
static no_inline void gcw_begin(JSRuntime *rt, JSGCReader *w)
{
    JSArenaState *s = &rt->arena_state;
    uint32_t i, j, cap;

    if (s->reg_lost)
        return;
    for (cap = 64; cap < s->reg_n * 2 + 2; cap *= 2);
    if (cap > w->reg_cap) {
        uintptr_t *t = __builtin_malloc(cap * sizeof(*t));

        if (t == NULL)
            return;
        __builtin_free(w->reg);
        w->reg = t;
        w->reg_cap = cap;
    }
    memset(w->reg, 0, w->reg_cap * sizeof(*w->reg));
    for (i = 0; i < s->reg_n; i++) {
        uintptr_t base = s->reg[i] & ~(uintptr_t)1;

        for (j = gcw_hash(base >> 21) & (w->reg_cap - 1); w->reg[j] != 0; j = (j + 1) & (w->reg_cap - 1));
        w->reg[j] = s->reg[i];
    }
    if (s->huge_n != 0) {
        GCWHuge *t = __builtin_realloc(w->huge, s->huge_n * sizeof(*t));

        if (t == NULL)
            return;
        w->huge = t;
        memcpy(t, s->huge, s->huge_n * sizeof(*t));
    }
    w->huge_n = s->huge_n;
    if (w->special_n != (uint32_t)rt->class_count) {
        uint8_t *t = __builtin_realloc(w->special, rt->class_count);

        if (t == NULL)
            return;
        w->special = t;
        w->special_n = rt->class_count;
    }
    for (i = 0; i < w->special_n; i++)
        w->special[i] = rt->class_array[i].gc_mark != NULL && i != JS_CLASS_ARRAY && i != JS_CLASS_BYTECODE_FUNCTION && i != JS_CLASS_C_FUNCTION;
    w->root_n = 0;
    w->failed = false;
    regvm_for_each_root_range(rt, gcw_root_range, w);
    if (ss_n != 0)
        gcw_root_range(w, ss_vec, ss_n);
    if (w->failed)
        return;
    w->nursery = rt->nursery;
    w->chunks = rt->nursery != NULL ? JS_RELAXED_LOAD(y_region_next) : 0;
    w->held_n = w->held_objs = w->spec_at = 0;
    w->group_at = 0;
    w->cancel = 0;
    w->t0 = js_cycles();
    w->size0 = rt->malloc_state.malloc_size;
    w->walks++;
    __atomic_store_n(&w->state, GCW_WALK, __ATOMIC_RELEASE);
    sem_post(&w->wake);
}

/* The walk has ended: the memory it could have read goes. */
static void gcw_end(JSRuntime *rt, JSGCReader *w)
{
    js_mem_free_kept(w->kept);
    w->kept = NULL;
    w->kept_now = 0;
    w->looked += w->walk_all;
    w->base = rt->gc_full_after = rt->malloc_state.malloc_size;
    __atomic_store_n(&w->state, GCW_IDLE, __ATOMIC_RELAXED);
}

/* Whether the JS thread has something to do for it. */
static bool gcw_open(JSRuntime *rt)
{
    int s = rt->gcw != NULL ? __atomic_load_n(&rt->gcw->state, __ATOMIC_RELAXED) : GCW_IDLE;

    return s == GCW_COPY || s == GCW_READY;
}

/* The size of the heap at which the next walk begins. */
static inline size_t gcw_next(const JSGCReader *w) { return w->base + w->base / 100 * (size_t)w->grow + ((size_t)w->floor << 20); }

/* A part of what the reader asked for. Every reference that an object holds is counted, so this can be done at any point where nothing else is under way. */
static void gcw_copy_some(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    if (w->spec_at == 0) {
        w->t_seen = js_cycles();
        w->took[0] += w->t_done - w->t0;
        w->took[1] += w->t_seen - w->t_done;
    }
    for (; w->spec_at < w->spec_n; w->spec_at++) {
        void *p = w->spec[w->spec_at];

        if ((w->spec_at & 15) == 15 && gcp_over(rt))
            return;
        if (w->spec_at + 8 < w->spec_n)
            __builtin_prefetch((uint8_t *)w->spec[w->spec_at + 8] - 8);
        if (gcw_is_object(rt, w, p))
            gcw_copy_object(rt, w, p);
    }
    w->copied += w->held_n;
    w->took[2] += js_cycles() - w->t_seen;
    w->t_seen = js_cycles();
    if (w->failed)
        __atomic_store_n(&w->cancel, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&w->state, GCW_REST, __ATOMIC_RELEASE);
    sem_post(&w->wake);
}

/* At a poll or when the program is idle: whether this thread has something to do now, for the reader has ended a part or the heap has grown enough for a walk. The
   reader does not tell; this looks at one word of its state. */
static inline bool gcw_wants(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;
    int s;

    if (likely(w == NULL))
        return false;
    s = __atomic_load_n(&w->state, __ATOMIC_RELAXED);
    if (s != GCW_IDLE)
        return s == GCW_COPY || s == GCW_READY;
    return rt->malloc_state.malloc_size > gcw_next(w) && gcp_able(rt) && !rt->gc_deferred && !rt->arena_state.reg_lost;
}

static bool gcw_copies(JSRuntime *rt) { return rt->gcw != NULL && __atomic_load_n(&rt->gcw->state, __ATOMIC_ACQUIRE) == GCW_COPY; }
/* Whether the reader waits and there is work for it: then this thread does its part sooner. */
static bool gcw_hurry(JSRuntime *rt) { return gcw_open(rt) && rt->malloc_state.malloc_size > rt->gcw->size0 + (rt->gcw->size0 >> 2); }

/* In a reconcile, the registers pinned and nothing parked. */
static void gcw_in_reconcile(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;
    size_t size = rt->malloc_state.malloc_size;

    if (w->kept_now > w->kept_most)
        w->kept_most = w->kept_now;
    switch (__atomic_load_n(&w->state, __ATOMIC_ACQUIRE)) {
    case GCW_IDLE:
        if (size < w->base)
            w->base = size;
        if (gcp_able(rt) && !rt->gc_deferred && (size > gcw_next(w) || gcp_check_on > 0))
            gcw_begin(rt, w);
        break;
    case GCW_COPY:
        gcw_copy_some(rt);
        break;
    case GCW_READY: {
        struct list_head garbage, parked;
        uint32_t a, b;

        if (w->t0 != 0) {                       /* the first time after the walk */
            w->suggested += w->groups != 0 ? w->start[w->groups] : 0;
            if (js_cycles() - w->t0 > w->walk_most)
                w->walk_most = js_cycles() - w->t0;
            w->t0 = 0;
            w->took[3] += w->t_done - w->t_seen;
            w->t_seen = js_cycles();
            w->took[4] += w->t_seen - w->t_done;
        }
        init_list_head(&parked);
        list_splice_tail_init(&rt->gc_zero_ref_count_list, &parked);
        for (a = w->group_at; a < w->groups; a = b) {   /* one batch at least */
            for (b = a + 1; b < w->groups && w->start[b + 1] - w->start[a] <= GCW_BATCH; b++);
            init_list_head(&garbage);
            gcw_check(rt, a, b, &garbage);
            init_list_head(&rt->tmp_obj_list);
            init_list_head(&rt->tmp_pure_list);
            init_list_head(&rt->gc_shape_list);
            list_splice_tail_init(&garbage, &rt->tmp_obj_list);
            gc_free_cycles(rt);
            w->group_at = b;
            if (gcp_over(rt))
                break;
        }
        list_splice_tail_init(&parked, &rt->gc_zero_ref_count_list);
        if (w->group_at >= w->groups) {
            js_arena_trim(rt);
            w->took[5] += js_cycles() - w->t_seen;
            gcw_end(rt, w);
        }
        break;
    }
    default:
        break;
    }
}

static void gcw_stats(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    fprintf(stderr, "gc thread: walks %" PRIu64 " looked %" PRIu64 " garbage %" PRIu64 " suggested %" PRIu64 " refused %" PRIu64 "/%" PRIu64 " copied %" PRIu64
            " longest walk %.1f ms kept %zu KB, reader Mcycles %.0f\n",
            w->walks, w->looked, w->found, w->suggested, w->refused, w->refused_n, w->copied, (double)w->walk_most / 3e6, w->kept_most >> 10, (double)w->cycles / 1e6);
    if (w->walks != 0)
        fprintf(stderr, "gc thread ms a walk: walk %.1f unseen %.1f copy %.1f rest %.1f unseen %.1f free %.1f\n", w->took[0] / 3e6 / w->walks, w->took[1] / 3e6 / w->walks,
                w->took[2] / 3e6 / w->walks, w->took[3] / 3e6 / w->walks, w->took[4] / 3e6 / w->walks, w->took[5] / 3e6 / w->walks);
}

int JS_SetGCReader(JSRuntime *rt, int grow)
{
    JSGCReader *w;
    js_thread_t t;

    if (rt->gcw != NULL || grow <= 0 || !rt->gcp.on || !rt->arena_state.regions_on)
        return -1;
    w = __builtin_calloc(1, sizeof(*w));
    if (w == NULL)
        return -1;
    w->grow = grow;
    w->floor = js_env("QJS_GC_READ_MB") ? atoi(js_env("QJS_GC_READ_MB")) : 8;
    w->refs = 2;
    if (sem_init(&w->wake, 0, 0) != 0) {
        __builtin_free(w);
        return -1;
    }
    if (js_thread_create(&t, gcw_thread, w, JS_THREAD_CREATE_DETACHED) != 0) {
        sem_destroy(&w->wake);
        __builtin_free(w);
        return -1;
    }
    rt->gcw = w;
    rt->arena_state.all_regions = true;
    rt->gcl.on = true;                          /* whatever is due by the size of the heap is up to the reader */
    rt->gcl.fixed = true;
    rt->gcl.notes = false;
    return 0;
}

/* The runtime goes. It does not wait: whoever is last takes the shared part away. */
static void gcw_stop(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    if (w == NULL)
        return;
    __atomic_store_n(&w->cancel, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&w->quit, 1, __ATOMIC_RELEASE);
    sem_post(&w->wake);
}
