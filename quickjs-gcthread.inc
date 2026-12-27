/* A second thread finds the garbage in cycles, and the JS thread checks and frees it (JS_SetGCReader).

   The reader only reads the heap, while the program goes on and changes it. What it reads can be out of date, half written or no object any more, so
   nothing it finds is believed: it suggests groups of objects, and the JS thread frees a group only if the references that its members have to each other
   are all the references there are, counted anew in a reconcile, with the registers pinned (gcw_check). Garbage that was there when a walk began is not
   changed by anyone, so all of it is read right and suggested.

   So the reader needs no exact roots either. It follows the references from the roots that it knows: the registers, the contexts, and what the last walks
   found held from outside ("learned": a handle of the host, a timer). Only for the objects that it does not come to, the suspects, it counts references:
   those that have more than the other suspects explain are held, with all that they reach, and are learned. The rest is suggested. A learned root whose
   references have all been met is held by nobody outside any more, and is forgotten.

   The JS thread never waits for the reader. It wakes it, and looks at `state` at its polls:

     GCW_IDLE    nothing runs                                               the JS thread begins a walk when the heap has grown
     GCW_WALK    the reader works
     GCW_COPY    the reader works, and the JS thread copies, a few at a time, what those objects hold of whose class only a mark function knows
     GCW_REST    they are copied, the reader works
     GCW_READY   the JS thread checks the groups and frees them, a few at a time
     GCW_DROP    the reader gives back the memory of the walk

   Where the reader may look. Everything it follows is first looked up: it has to lie in a region of the allocator, in a block of the backing allocator that
   is listed, or in the nursery's range. During a walk such memory is used again but not given back to the system (gcw_keep). A block that is no object has
   the type JS_GC_OBJ_NONE, which is written when it is freed. */

#define GCW_RING 32                             /* objects under way, so that their lines are in the cache when they are looked at; a power of two */
#define GCW_BATCH 1000                          /* so many members are checked and freed at a time */
#define GCW_HELD (1 << 30)                      /* a count that no references explain */
#define GCW_SHAPES 4096
#define GCW_TOP (1u << 17)                      /* addresses of 48 bits, by 2 GB */
#define GCW_LEAF 1024
#define GCW_RECS (JS_REGION_SIZE >> 10)
#define GCW_PLACE(a) (((uint64_t)(a) & (((uint64_t)1 << 56) - 1)) >> 21)     /* the allocator of Android has a tag in the upper byte */

enum { GCW_IDLE, GCW_WALK, GCW_COPY, GCW_REST, GCW_READY, GCW_DROP };
/* in the low bits of an address that is handed to the JS thread: how it finds out whether that is an object */
enum { GCW_IN_REGION, GCW_IN_PLAIN, GCW_LARGE, GCW_TAGS };

/* For 1 KB of heap, a bit for each 16 bytes: an object begins there; it is reached; only the JS thread knows all it holds; it is a suspect; its address is no
   multiple of 16, but of 8 (no object is smaller than 16 bytes, so there is one bit for it). A learned root is in `mark` and not in `obj`. And how many of the last two there are before. */
typedef struct GCWRec { uint64_t obj, mark, spec, susp, half; uint32_t nspec, nsusp; } GCWRec;
/* 2 MB of addresses: all of them can be read, or what is listed in `huge` */
typedef struct GCWWin { GCWRec *rec; bool whole, part; } GCWWin;
typedef struct GCWShape { uintptr_t sh; uint32_t n; bool plain, odd; } GCWShape;
typedef struct GCWRoot { uintptr_t p; int32_t met; bool used; } GCWRoot;
typedef struct GCWSpec { uintptr_t p; uint32_t i; } GCWSpec;

struct JSGCReader {
    int state, cancel, quit, refs;              /* atomic */
    sem_t wake;
    bool started, late;
    /* what a walk begins with, written by the JS thread */
    uintptr_t *reg; size_t reg_n, reg_cap;      /* the regions; the lowest bit: one of arenas */
    GCWHuge *huge; size_t huge_n, huge_cap;
    uintptr_t *large; size_t large_n, large_cap; /* the objects in large blocks */
    uint8_t *special; uint32_t special_n;       /* by class: only a mark function knows what such an object holds */
    void **root; size_t root_n, root_cap;       /* what the registers held */
    void *nursery; uint32_t chunks;
    /* What the reader writes all the time and the JS thread reads now and then: in a line of memory of its own, for `state` is read at every poll. */
    uint8_t apart[64];
    uint32_t beat;                              /* atomic: it counts on while it works */
    uint64_t cycles;                            /* atomic: it has used so many */
    uint8_t apart1[64];
    /* the reader's, for one walk */
    uint8_t *map; size_t map_size, map_at;      /* all tables by address: pages of zeros that the system gives when they are touched */
    GCWWin **top; GCWRec **recs; uintptr_t *rec_of; uint32_t rec_n;
    GCWShape *shapes;
    uintptr_t *stk; size_t sp, stk_cap;
    uintptr_t *wait; size_t wait_n, wait_cap;   /* reached, but what they hold is not copied yet */
    int32_t *rest; uint32_t *up; uint32_t cur;
    GCWRoot *lt; size_t lt_cap; size_t seen;
    bool explained;                             /* the references of all suspects are counted */
    bool failed;                                /* no memory */
    /* and from walk to walk */
    uintptr_t *learned; size_t learned_n, learned_cap;
    uintptr_t *loose; size_t loose_n, loose_cap; /* contexts that nobody outside holds: no roots */
    bool again, was_again;
    int stall;                                  /* for tests: so many ms pass before a walk begins */
    /* for the JS thread: whose references to copy; and what it copied: how much one holds, and that. `at`: where, plus 1, by the number of the object */
    GCWSpec *spec; size_t spec_n, spec_cap;
    uint32_t *at;
    void **held; size_t held_n, held_cap;
    /* the suggestion */
    uintptr_t *res; uint32_t *start; uint32_t groups;
    uint64_t walk_most, walk_all;
    struct { uint64_t table_most, learned_new, forgotten, learned, suspects; } told, tell;    /* for gcw_stats: `tell` is the reader's, `told` what it was after the last walk */
    /* of the JS thread alone */
    void *kept; size_t kept_n, kept_now, kept_most;     /* memory that goes when the walk has ended, linked through its first word */
    size_t base, size0, spec_at; uint32_t group_at;     /* what is taken to be alive after the last walk, and what was in use when this one began */
    size_t freed;                               /* bytes, of the garbage of this walk */
    uint32_t beat_seen, given_row;              /* the reader's count when it was looked at; how many walks in a row were given up */
    uint64_t beat_t, beat_look;                 /* when that count was last seen to change, and when it was last looked at */
    int32_t *rc, *out; uint32_t *of; size_t m_cap; uint32_t check_g;
    int grow, floor;                            /* a walk begins when the heap has grown by so many percent and MB */
    uint64_t t_done, t_seen, took[6];           /* when a part ended and the next began, and what each part of all walks took: see gcw_stats */
    uint64_t work[3];                           /* cycles of this thread: copying, checking, freeing */
    uint32_t by_class[256];                     /* so many were copied, by class; the last: no objects */
    uint32_t last_n;                            /* so many members were suggested last */
    uint64_t t0, walks, looked, suggested, found, refused, refused_n, copied, given_up;
};
typedef struct JSGCReader JSGCReader;

/* Whether memory has to stay: from the begin of a walk until its suggestions are done with, which are addresses. */
static bool gcw_reads(JSRuntime *rt)
{
    int s = rt->gcw != NULL ? __atomic_load_n(&rt->gcw->state, __ATOMIC_ACQUIRE) : GCW_IDLE;

    return s != GCW_IDLE && s != GCW_DROP;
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

static inline bool gcw_push(JSGCReader *w, void ***t, size_t *n, size_t *cap, void *p)
{
    if (unlikely(*n == *cap) && !gcw_grow(t, cap, *n + 1, sizeof(void *))) {
        w->failed = true;
        return false;
    }
    (*t)[(*n)++] = p;
    return true;
}


static inline GCWWin *gcw_win(const JSGCReader *w, uintptr_t a)
{
    uintptr_t i = GCW_PLACE(a);
    GCWWin *l;

    if (unlikely(i >= (uintptr_t)GCW_TOP * GCW_LEAF) || (l = w->top[i / GCW_LEAF]) == NULL)
        return NULL;
    return &l[i % GCW_LEAF];
}

static no_inline bool gcw_ok_huge(const JSGCReader *w, uintptr_t a, size_t size)
{
    size_t lo = 0, hi = w->huge_n;              /* the last that begins at or before `a` */

    while (lo < hi) {
        size_t m = (lo + hi) / 2;

        if ((w->huge[m].p & ~(uintptr_t)1) <= a)
            lo = m + 1;
        else
            hi = m;
    }
    if (lo == 0)
        return false;
    a -= w->huge[lo - 1].p & ~(uintptr_t)1;
    return a < w->huge[lo - 1].size && size <= w->huge[lo - 1].size - a;
}

/* Whether `size` bytes from `a` can be read. */
static inline bool gcw_ok(const JSGCReader *w, uintptr_t a, size_t size)
{
    GCWWin *x;

    if (unlikely((a & 7) != 0) || (x = gcw_win(w, a)) == NULL)
        return false;
    if (likely(x->whole))
        return (a & (JS_REGION_SIZE - 1)) + size <= JS_REGION_SIZE;
    return x->part && gcw_ok_huge(w, a, size);
}

static void *gcw_map_take(JSGCReader *w, size_t size)
{
    void *p = w->map + w->map_at;

    if (w->map_at + size > w->map_size) {
        w->failed = true;
        return NULL;
    }
    w->map_at += size;
    return p;
}

static GCWWin *gcw_win_new(JSGCReader *w, uintptr_t a)
{
    uintptr_t i = GCW_PLACE(a);

    if (i >= (uintptr_t)GCW_TOP * GCW_LEAF)
        return NULL;
    if (w->top[i / GCW_LEAF] == NULL && (w->top[i / GCW_LEAF] = gcw_map_take(w, GCW_LEAF * sizeof(GCWWin))) == NULL)
        return NULL;
    return &w->top[i / GCW_LEAF][i % GCW_LEAF];
}

static inline GCWRec *gcw_rec(const JSGCReader *w, uintptr_t p)
{
    GCWWin *x = gcw_win(w, p);

    return unlikely(x == NULL || x->rec == NULL) ? NULL : &x->rec[(p & (JS_REGION_SIZE - 1)) >> 10];
}
/* the address of the object with the bit `i` of the record number `k` */
#define GCW_ADDR(w, r, k, i) ((w)->rec_of[(k) / GCW_RECS] + ((k) % GCW_RECS) * 1024 + (uintptr_t)(i) * 16 + ((r)->half >> (i) & 1) * 8)
#define GCW_BIT(p) ((uint64_t)1 << (((uintptr_t)(p) >> 4) & 63))

static inline bool gcw_cancelled(JSGCReader *w)
{
    __atomic_store_n(&w->beat, w->beat + 1, __ATOMIC_RELAXED);
    return w->failed || __atomic_load_n(&w->cancel, __ATOMIC_ACQUIRE) || __atomic_load_n(&w->quit, __ATOMIC_RELAXED);
}

typedef void GCWRef(JSGCReader *w, void *p);

static inline union GCWHead { JSMallocBlockHeader h; uint64_t w; } gcw_head(const void *p)
{
    union GCWHead h;

    h.w = gcw_u64((const uint8_t *)p - offsetof(JSMallocBlockHeader, user_data));
    return h;
}

/* What a walk remembers of a shape: how many properties, whether all are plain values, and whether there are some that only the JS thread can read. */
static no_inline void gcw_shape_read(JSGCReader *w, GCWShape *e, uintptr_t p)
{
    JSShape *sh = (JSShape *)p;
    uint32_t n, mask, i;
    JSShapeProperty *pr;

    e->sh = p;
    e->n = 0;
    e->plain = true;
    e->odd = false;
    if (!gcw_ok(w, p, sizeof(*sh)))
        return;
    n = gcw_u32(&sh->prop_count);
    mask = gcw_u32(&sh->prop_hash_mask);
    if (n == 0 || n >= (1u << 24) || mask >= (1u << 26))
        return;
    pr = (JSShapeProperty *)((uint32_t *)sh->hash_table + (size_t)mask + 1);
    if (!gcw_ok(w, (uintptr_t)pr & ~(uintptr_t)7, n * sizeof(*pr) + 8))
        return;
    for (i = 0; i < n; i++, pr++) {
        union { uint32_t w; struct { uint32_t next : 26, flags : 6; } b; } u;
        uint32_t t;

        u.w = gcw_u32(pr);
        t = u.b.flags & JS_PROP_TMASK;
        if (t != 0 || gcw_u32((uint32_t *)pr + 1) == JS_ATOM_NULL)
            e->plain = false;
        if (t == JS_PROP_GETSET || t == JS_PROP_AUTOINIT)
            e->odd = true;
    }
    e->n = n;
}
static inline const GCWShape *gcw_shape(JSGCReader *w, uintptr_t p)
{
    GCWShape *e = &w->shapes[(p >> 5) & (GCW_SHAPES - 1)];

    if (unlikely(e->sh != p))
        gcw_shape_read(w, e, p);
    return e;
}

static inline __attribute__((always_inline)) void gcw_value_edge(JSGCReader *w, const JSValue *p, GCWRef *f)
{
    JSValue v = gcw_value(p);

    if (JS_VALUE_HAS_REF_COUNT(v) && (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT || JS_VALUE_GET_TAG(v) == JS_TAG_FUNCTION_BYTECODE))
        f(w, JS_VALUE_GET_PTR(v));
}

/* What `gp` holds, as far as it can be read. */
static inline __attribute__((always_inline)) void gcw_edges(JSGCReader *w, void *gp, GCWRef *f)
{
    union { JSObject o; uint64_t w[sizeof(JSObject) / 8]; } o;
    const GCWShape *e;
    uint32_t i, n;
    void *t;

    switch (gcw_head(gp).h.gc_obj_type) {
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        break;
    case JS_GC_OBJ_TYPE_VAR_REF:
        if (gcw_u8(&((JSVarRef *)gp)->is_detached))
            gcw_value_edge(w, &((JSVarRef *)gp)->value, f);
        return;
    case JS_GC_OBJ_TYPE_SHAPE:
        if ((t = (void *)(uintptr_t)gcw_u64(&((JSShape *)gp)->proto)) != NULL)
            f(w, t);
        if ((t = (void *)(uintptr_t)gcw_u64(&((JSShape *)gp)->parent)) != NULL)
            f(w, t);
        return;
    case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE: {    /* its caches hold shapes as well: see gcw_suspects */
        JSFunctionBytecode *b = gp;
        JSValue *c = (JSValue *)(uintptr_t)gcw_u64(&b->cpool);

        if ((t = (void *)(uintptr_t)gcw_u64(&b->realm)) != NULL)
            f(w, t);
        n = gcw_u32(&b->cpool_count);
        if (c != NULL && n < (1u << 24) && gcw_ok(w, (uintptr_t)c, (size_t)n * sizeof(*c)))
            for (i = 0; i < n; i++)
                gcw_value_edge(w, &c[i], f);
        return;
    }
    default:
        return;
    }
    /* the block of a plain object can be smaller than the structure: what the other classes have in `u` is in it only for them */
    gcw_words(&o, gp, offsetof(JSObject, u));
    if (o.o.class_id != JS_CLASS_OBJECT)
        gcw_words(&o.w[offsetof(JSObject, u) / 8], (uint8_t *)gp + offsetof(JSObject, u), sizeof(o) - offsetof(JSObject, u));
    f(w, o.o.shape);
    e = gcw_shape(w, (uintptr_t)o.o.shape);
    n = e->n;
    if (n != 0 && gcw_ok(w, (uintptr_t)o.o.prop, n * sizeof(JSProperty))) {
        if (likely(e->plain)) {
            for (i = 0; i < n; i++)
                gcw_value_edge(w, &o.o.prop[i].u.value, f);
        } else {
            uint32_t *pr = (uint32_t *)o.o.shape->hash_table + (size_t)gcw_u32(&o.o.shape->prop_hash_mask) + 1;

            if (gcw_ok(w, (uintptr_t)pr & ~(uintptr_t)7, n * sizeof(JSShapeProperty) + 8))
                for (i = 0; i < n; i++, pr += 2) {
                    union { uint32_t w; struct { uint32_t next : 26, flags : 6; } b; } u;

                    u.w = gcw_u32(pr);
                    if (gcw_u32(pr + 1) == JS_ATOM_NULL)
                        continue;
                    if (!(u.b.flags & JS_PROP_TMASK))
                        gcw_value_edge(w, &o.o.prop[i].u.value, f);
                    else if ((u.b.flags & JS_PROP_TMASK) == JS_PROP_VARREF)
                        f(w, (void *)(uintptr_t)gcw_u64(&o.o.prop[i].u.var_ref));
                }
        }
    }
    if (o.o.class_id == JS_CLASS_BYTECODE_FUNCTION) {
        JSFunctionBytecode *b = o.o.u.func.function_bytecode;

        f(w, b);
        if (o.o.u.func.home_object)
            f(w, o.o.u.func.home_object);
        if (o.o.u.func.var_refs != NULL && gcw_ok(w, (uintptr_t)b, sizeof(*b))) {
            n = gcw_u16(&b->closure_var_count);
            if (gcw_ok(w, (uintptr_t)o.o.u.func.var_refs, (size_t)n * sizeof(void *)))
                for (i = 0; i < n; i++)
                    if ((t = (void *)(uintptr_t)gcw_u64(&o.o.u.func.var_refs[i])) != NULL)
                        f(w, t);
        }
    } else if (o.o.class_id == JS_CLASS_ARRAY && JS_ARR_GENERIC(&o.o)) {
        JSValue *v = o.o.u.array.u.values;

        n = js_array_held(&o.o);
        if (n != 0 && gcw_ok(w, (uintptr_t)v, (size_t)n * sizeof(*v)))
            for (i = 0; i < n; i++)
                gcw_value_edge(w, &v[i], f);
    } else if ((o.o.class_id == JS_CLASS_MAP || o.o.class_id == JS_CLASS_SET) && gcw_ok(w, (uintptr_t)o.o.u.map_state, sizeof(JSMapState))) {
        const struct list_head *head = &o.o.u.map_state->records, *el = (const struct list_head *)(uintptr_t)gcw_u64(&head->next);

        /* deleted records are in the list for as long as an iterator stands on one */
        for (i = 0, n = gcw_u32(&o.o.u.map_state->record_count); el != head && i / 2 < n + 1000; i++) {
            const JSMapRecord *mr = list_entry(el, JSMapRecord, link);

            if (!gcw_ok(w, (uintptr_t)mr, sizeof(*mr)))
                break;
            gcw_value_edge(w, &mr->key, f);
            gcw_value_edge(w, &mr->value, f);
            el = (const struct list_head *)(uintptr_t)gcw_u64(&el->next);
        }
    } else if (o.o.class_id == JS_CLASS_C_FUNCTION && o.o.u.cfunc.realm != NULL) {
        f(w, o.o.u.cfunc.realm);
    }
}

/* The lines behind those of the object, which are there by now. */
static inline void gcw_ahead(JSGCReader *w, uintptr_t p)
{
    if (gcw_head((void *)p).h.gc_obj_type == JS_GC_OBJ_TYPE_JS_OBJECT) {
        const JSObject *o = (const JSObject *)p;
        uintptr_t prop = gcw_u64(&o->prop);

        if (prop - p >= 128)
            __builtin_prefetch((void *)prop);
        if (gcw_u16(&o->class_id) != JS_CLASS_OBJECT)
            __builtin_prefetch((void *)(uintptr_t)gcw_u64(&o->u.array.u.values));   /* and a function's variables */
    }
}

/* What the JS thread copied of the object with the bit `b` in `r`. */
static inline __attribute__((always_inline)) void gcw_copied(JSGCReader *w, GCWRec *r, uint64_t b, GCWRef *f)
{
    uint32_t at = w->at[r->nspec + __builtin_popcountll(r->spec & (b - 1))], i, n;

    if (at == 0)
        return;
    n = (uint32_t)(uintptr_t)w->held[at - 1];
    for (i = 0; i < n; i++)
        f(w, w->held[at + i]);
}

/* One more reference to a learned root. */
static no_inline GCWRoot *gcw_met(JSGCReader *w, uintptr_t p, int32_t n)
{
    size_t i = gcw_hash(p >> 4) & (w->lt_cap - 1);

    while (w->lt[i].p != p) {
        if (w->lt[i].p == 0)
            return NULL;
        i = (i + 1) & (w->lt_cap - 1);
    }
    w->lt[i].met += n;
    return &w->lt[i];
}

static inline __attribute__((always_inline)) void gcw_live(JSGCReader *w, void *gp)
{
    uintptr_t p = (uintptr_t)gp;
    GCWRec *r;
    uint64_t b;

    if (unlikely(p & 7) || unlikely((r = gcw_rec(w, p)) == NULL))
        return;
    b = GCW_BIT(p);
    if (r->mark & b) {
        if (unlikely(!(r->obj & b)) && !w->explained)
            gcw_met(w, p, 1);
    } else if (r->obj & b) {
        r->mark |= b;
        gcw_push(w, (void ***)&w->stk, &w->sp, &w->stk_cap, (void *)(p | ((r->spec & b) != 0)));
    }
}

/* All that the objects on the stack reach. */
static no_inline void gcw_trace(JSGCReader *w)
{
    uintptr_t ring[GCW_RING] = { 0 };
    uint32_t k = 0, idle = 0;

    while (idle <= GCW_RING) {
        uintptr_t in = 0, out = ring[k % GCW_RING], mid = ring[(k + GCW_RING / 2) % GCW_RING];

        if (w->sp != 0) {
            in = w->stk[--w->sp] ;
            __builtin_prefetch((void *)(in - 8));
            __builtin_prefetch((void *)(in + 56));
        }
        ring[k++ % GCW_RING] = in;
        if (mid != 0)
            gcw_ahead(w, mid & ~(uintptr_t)7);
        if (out == 0) {
            idle = in != 0 ? 0 : idle + 1;
            continue;
        }
        idle = 0;
        if ((++w->seen & 1023) == 0 && gcw_cancelled(w))
            return;
        if (unlikely(out & 1))
            gcw_push(w, (void ***)&w->wait, &w->wait_n, &w->wait_cap, (void *)(out & ~(uintptr_t)7));
        gcw_edges(w, (void *)(out & ~(uintptr_t)7), gcw_live);
    }
}

/* The block at `p` with the header `h` is an object, if it is one. */
static inline void gcw_enter(JSGCReader *w, JSMallocBlockHeader h, void *p)
{
    GCWRec *r = gcw_rec(w, (uintptr_t)p);
    bool spec = false;

    switch (h.gc_obj_type) {
    case JS_GC_OBJ_TYPE_JS_OBJECT: {
        union { JSObject o; uint64_t w[sizeof(JSObject) / 8]; } o;

        gcw_words(&o, p, offsetof(JSObject, shape) + 8);
        spec = o.o.has_weak_ref || o.o.class_id >= w->special_n || w->special[o.o.class_id] || gcw_shape(w, (uintptr_t)o.o.shape)->odd;
        break;
    }
    case JS_GC_OBJ_TYPE_VAR_REF:
        if (!gcw_u8(&((JSVarRef *)p)->is_detached)) {
            if (!gcw_u8(&((JSVarRef *)p)->is_coro))
                return;                         /* no object: its frame has it */
            spec = true;
        }
        break;
    case JS_GC_OBJ_TYPE_SHAPE:
        break;
    case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE:
    case JS_GC_OBJ_TYPE_WASM:
        if (h.gc_notrace)
            return;                             /* it is in no cycle */
        spec = true;
        break;
    case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
    case JS_GC_OBJ_TYPE_JS_CONTEXT:
        spec = true;
        break;
    default:
        return;
    }
    if (unlikely(r == NULL))
        return;
    r->obj |= GCW_BIT(p);
    if ((uintptr_t)p & 8)
        r->half |= GCW_BIT(p);
    if (spec)
        r->spec |= GCW_BIT(p);
}

static void gcw_enter_arena(JSGCReader *w, JSArena *ar)
{
    uint32_t bsi = gcw_u8(&ar->block_size_idx), size, m, k;

    if (bsi >= JS_ARENA_BLOCK_SIZE_COUNT)
        return;
    size = arena_block_sizes[bsi];
    m = (JS_ARENA_SIZE - sizeof(JSArena)) / size;
    for (k = 0; k < m; k++) {
        uint8_t *p = ar->blocks + (size_t)k * size + offsetof(JSMallocBlockHeader, user_data);
        union GCWHead h = gcw_head(p);

        if (h.h.gc_obj_type != JS_GC_OBJ_NONE)
            gcw_enter(w, h.h, p);
    }
}

static int gcw_huge_cmp(const void *a, const void *b)
{
    uintptr_t x = ((const GCWHuge *)a)->p, y = ((const GCWHuge *)b)->p;

    return x < y ? -1 : x > y;
}

/* A window with bits for its objects. */
static GCWWin *gcw_win_objects(JSGCReader *w, uintptr_t a)
{
    GCWWin *x = gcw_win_new(w, a);

    if (x != NULL && x->rec == NULL && (x->rec = gcw_map_take(w, GCW_RECS * sizeof(GCWRec))) != NULL) {
        w->rec_of[w->rec_n] = a & ~(uintptr_t)(JS_REGION_SIZE - 1);
        w->recs[w->rec_n++] = x->rec;
    }
    return x;
}

/* The tables, and what there is. */
static bool gcw_begin_walk(JSGCReader *w)
{
    size_t i, n = w->reg_n + w->chunks / 32 + 2 + w->large_n, k;
    GCWWin *x;

    for (i = 0; i < w->huge_n; i++)
        n += w->huge[i].size / JS_REGION_SIZE + 2;
    w->map_size = GCW_TOP * sizeof(GCWWin *) + GCW_SHAPES * sizeof(GCWShape) + n * (GCW_LEAF * sizeof(GCWWin) + GCW_RECS * sizeof(GCWRec) + 16);
    w->map_at = 0;
    w->rec_n = 0;
    w->map = mmap(NULL, w->map_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (w->map == MAP_FAILED) {
        w->map = NULL;
        return false;
    }
    w->top = gcw_map_take(w, GCW_TOP * sizeof(GCWWin *));
    w->shapes = gcw_map_take(w, GCW_SHAPES * sizeof(GCWShape));
    w->recs = gcw_map_take(w, n * 8);
    w->rec_of = gcw_map_take(w, n * 8);
    if (w->huge_n != 0)
        qsort(w->huge, w->huge_n, sizeof(*w->huge), gcw_huge_cmp);
    /* first all that can be read, then the objects, of which that is asked */
    for (i = 0; i < w->reg_n; i++)
        if ((x = (w->reg[i] & 1) ? gcw_win_objects(w, w->reg[i]) : gcw_win_new(w, w->reg[i])) != NULL)
            x->whole = true;
    for (i = 0; i < w->chunks; i += 32)
        if ((x = gcw_win_objects(w, (uintptr_t)Y_BASE + i * (size_t)y_chunk_sz)) != NULL)
            x->whole = true;
    for (i = 0; i < w->huge_n; i++) {
        uintptr_t a = w->huge[i].p & ~(uintptr_t)1, e = a + w->huge[i].size - 1;

        for (a &= ~(uintptr_t)(JS_REGION_SIZE - 1); a <= e; a += JS_REGION_SIZE)
            if ((x = (w->huge[i].p & 1) ? gcw_win_objects(w, a) : gcw_win_new(w, a)) != NULL)
                x->part = true;
    }
    for (i = 0; i < w->large_n; i++)
        gcw_win_objects(w, w->large[i]);
    if (w->failed)
        return false;
    for (i = 0; i < w->reg_n; i++) {
        uintptr_t base = w->reg[i] & ~(uintptr_t)1;

        if (!(w->reg[i] & 1))
            continue;
        n = min_uint32(gcw_u32(&((JSArenaRegion *)base)->n_fresh), JS_REGION_ARENAS);
        for (k = 0; k < n; k++)
            gcw_enter_arena(w, (JSArena *)(base + 64 + k * JS_REGION_STRIDE));
        if (gcw_cancelled(w))
            return false;
    }
    for (i = 0; i < w->huge_n; i++)
        if (w->huge[i].p & 1)
            gcw_enter_arena(w, (JSArena *)(w->huge[i].p & ~(uintptr_t)1));
    for (i = 0; i < w->large_n; i++)
        gcw_enter(w, gcw_head((void *)w->large[i]).h, (void *)w->large[i]);
    for (i = 0; i < w->chunks; i++) {
        YChunk *c = (YChunk *)(uintptr_t)(Y_BASE + (uint64_t)i * y_chunk_sz);
        uint32_t stride;

        if ((void *)(uintptr_t)gcw_u64(&c->nur) != w->nursery || (stride = gcw_u32(&c->stride)) < Y_CELL_MIN)
            continue;
        for (k = 0; k < Y_OCC_WORDS; k++) {
            uint64_t bits = gcw_u64(&Y_OCC_OF(c)[k]);

            for (; bits != 0; bits &= bits - 1) {
                size_t at = 64 + (k * 64 + ctz64(bits)) * stride;
                uint8_t *p = (uint8_t *)c + at + offsetof(JSMallocBlockHeader, user_data);

                if (at + stride > y_chunk_sz)
                    break;
                gcw_enter(w, gcw_head(p).h, p);
            }
        }
    }
    return !gcw_cancelled(w);
}

/* `p` as the JS thread wants it, with how to find out whether it is an object. */
static inline uintptr_t gcw_tagged(JSGCReader *w, uintptr_t p)
{
    if (gcw_head((void *)p).h.block_size_idx >= JS_ARENA_BLOCK_SIZE_COUNT)
        return p | GCW_LARGE;
    return p | (gcw_win(w, p)->whole ? GCW_IN_REGION : GCW_IN_PLAIN);
}

#define GCW_FOR_BITS(w, word, p, r, k, m) \
    for (k = 0; k < (size_t)(w)->rec_n * GCW_RECS; k++) \
        for (r = &(w)->recs[k / GCW_RECS][k % GCW_RECS], m = r->word; m != 0 && (p = GCW_ADDR(w, r, k, ctz64(m)), true); m &= m - 1)

static bool gcw_ask(JSGCReader *w, uintptr_t p, GCWRec *r)
{
    if (w->spec_n == w->spec_cap && !gcw_grow(&w->spec, &w->spec_cap, w->spec_n + 1, sizeof(*w->spec))) {
        w->failed = true;
        return false;
    }
    w->spec[w->spec_n].p = gcw_tagged(w, p);
    w->spec[w->spec_n++].i = r->nspec + __builtin_popcountll(r->spec & (GCW_BIT(p) - 1));
    return true;
}

/* The JS thread is to copy what those in `spec` hold. */
static void gcw_ask_send(JSGCReader *w)
{
    if (w->spec_n == 0 || gcw_cancelled(w))
        return;
    w->t_done = js_cycles();
    __atomic_store_n(&w->state, GCW_COPY, __ATOMIC_RELEASE);
}
static bool gcw_ask_done(JSGCReader *w)
{
    while (!gcw_cancelled(w)) {
        if (__atomic_load_n(&w->state, __ATOMIC_ACQUIRE) != GCW_COPY)
            return true;
        while (sem_wait(&w->wake) != 0);
    }
    return false;
}

static int gcw_ptr_cmp(const void *a, const void *b)
{
    uintptr_t x = *(const uintptr_t *)a, y = *(const uintptr_t *)b;

    return x < y ? -1 : x > y;
}

static void gcw_root(JSGCReader *w, uintptr_t p)
{
    GCWRec *r = gcw_rec(w, p);

    gcw_push(w, (void ***)&w->stk, &w->sp, &w->stk_cap, (void *)(p | (r->spec & GCW_BIT(p) ? 1 : 0)));
}

static void gcw_wait_done(JSGCReader *w)
{
    while (w->wait_n != 0 && !gcw_cancelled(w)) {
        uintptr_t p = w->wait[--w->wait_n];

        gcw_copied(w, gcw_rec(w, p), GCW_BIT(p), gcw_live);
        if (w->sp >= 64 || w->wait_n == 0)
            gcw_trace(w);
    }
}

/* First what lives, from the roots that are known. */
static bool gcw_reach(JSGCReader *w)
{
    size_t i, k, n = 0;
    uint64_t m;
    uintptr_t p;
    GCWRec *r;

    for (k = 0; k < (size_t)w->rec_n * GCW_RECS; k++) {
        r = &w->recs[k / GCW_RECS][k % GCW_RECS];
        r->nspec = (uint32_t)n;
        n += __builtin_popcountll(r->spec);
    }
    w->at = __builtin_calloc(n + 1, sizeof(*w->at));
    if (w->at == NULL)
        return false;
    /* what bytecode holds is read here, but for its caches, which only matter if it is a suspect */
    GCW_FOR_BITS(w, spec, p, r, k, m)
        if (gcw_head((void *)p).h.gc_obj_type != JS_GC_OBJ_TYPE_FUNCTION_BYTECODE && !gcw_ask(w, p, r))
            return false;
    gcw_ask_send(w);

    /* the learned ones and the contexts */
    for (i = 0; i < w->large_n; i++)
        if (gcw_head((void *)w->large[i]).h.gc_obj_type == JS_GC_OBJ_TYPE_JS_CONTEXT &&
            (w->loose_n == 0 || bsearch(&w->large[i], w->loose, w->loose_n, sizeof(p), gcw_ptr_cmp) == NULL))
            gcw_push(w, (void ***)&w->learned, &w->learned_n, &w->learned_cap, (void *)w->large[i]);
    for (w->lt_cap = 64; w->lt_cap < w->learned_n * 2; w->lt_cap *= 2);
    w->lt = __builtin_calloc(w->lt_cap, sizeof(*w->lt));
    if (w->lt == NULL || w->failed)
        return false;
    for (i = n = 0; i < w->learned_n; i++) {
        p = w->learned[i];
        r = gcw_rec(w, p);
        if (r == NULL || !(r->obj & GCW_BIT(p)))
            continue;                           /* it is gone, or it is listed twice */
        r->obj &= ~GCW_BIT(p);
        r->mark |= GCW_BIT(p);
        for (k = gcw_hash(p >> 4) & (w->lt_cap - 1); w->lt[k].p != 0; k = (k + 1) & (w->lt_cap - 1));
        w->lt[k].p = p;
        w->learned[n++] = p;
    }
    w->learned_n = n;
    for (i = 0; i < w->root_n; i++) {
        p = (uintptr_t)w->root[i];
        r = gcw_rec(w, p);
        if (r != NULL && !(r->obj & GCW_BIT(p)) && (r->mark & GCW_BIT(p)))
            gcw_met(w, p, -GCW_HELD);           /* a register is no counted reference */
        else
            gcw_live(w, (void *)p);
    }
    gcw_trace(w);
    for (i = 0; i < w->learned_n; i++) {
        size_t before = w->seen;

        gcw_root(w, w->learned[i]);
        if (w->learned_n < 256 || (i & 63) == 63 || i == w->learned_n - 1) {   /* one at a time only if they are few */
            gcw_trace(w);
            if (w->seen - before > 10000)
                gcw_met(w, w->learned[i], 0)->used = true;
        }
    }
    if (!gcw_ask_done(w))
        return false;
    gcw_wait_done(w);
    return !gcw_cancelled(w);
}

static uint32_t gcw_first(JSGCReader *w, uint32_t i)
{
    while (w->up[i] != i)
        i = w->up[i] = w->up[w->up[i]];
    return i;
}
static inline void gcw_join(JSGCReader *w, uint32_t a, uint32_t b)
{
    a = gcw_first(w, a);
    b = gcw_first(w, b);
    if (a < b)
        w->up[b] = a;
    else
        w->up[a] = b;
}
static inline uint32_t gcw_index(const GCWRec *r, uint64_t b) { return r->nsusp + __builtin_popcountll(r->susp & (b - 1)); }

/* A reference of the suspect `cur`. */
static inline __attribute__((always_inline)) void gcw_explain(JSGCReader *w, void *gp)
{
    uintptr_t p = (uintptr_t)gp;
    uint64_t b = GCW_BIT(p);
    GCWRec *r;

    if (unlikely(p & 7) || (r = gcw_rec(w, p)) == NULL)
        return;
    if (r->susp & b) {
        uint32_t i = gcw_index(r, b);

        w->rest[i]--;
        gcw_join(w, w->cur, i);
    } else if (unlikely((r->mark & b) && !(r->obj & b))) {
        gcw_met(w, p, 1);
    }
}
/* The same among those that turned out to be garbage. */
static inline __attribute__((always_inline)) void gcw_bind(JSGCReader *w, void *gp)
{
    uintptr_t p = (uintptr_t)gp;
    uint64_t b = GCW_BIT(p);
    GCWRec *r;

    if (!(p & 7) && (r = gcw_rec(w, p)) != NULL && (r->susp & b) && !(r->mark & b))
        gcw_join(w, w->cur, gcw_index(r, b));
}

/* All suspects, or those that nothing was found to hold: their references, with `f`. The objects come in time into the cache. */
static inline __attribute__((always_inline)) bool gcw_each(JSGCReader *w, bool dead, GCWRef *f)
{
    struct { uintptr_t p; GCWRec *r; uint32_t i; } ring[GCW_RING];
    uint32_t in = 0, out = 0, i = 0;
    uint64_t m = 0;
    size_t k = 0;
    GCWRec *r = NULL;

    for (;;) {
        while (in - out < GCW_RING) {
            while (m == 0 && k < (size_t)w->rec_n * GCW_RECS) {
                r = &w->recs[k / GCW_RECS][k % GCW_RECS];
                m = r->susp;
                k++;
            }
            if (m == 0)
                break;
            if (!dead || !(r->mark & (m & -m))) {
                uintptr_t p = GCW_ADDR(w, r, k - 1, ctz64(m));

                ring[in % GCW_RING].p = p;
                ring[in % GCW_RING].r = r;
                ring[in++ % GCW_RING].i = i;
                __builtin_prefetch((void *)(p - 8));
                __builtin_prefetch((void *)(p + 56));
            }
            m &= m - 1;
            i++;
        }
        if (in == out)
            return true;
        if (in - out > GCW_RING / 2)
            gcw_ahead(w, ring[(out + GCW_RING / 2) % GCW_RING].p);
        if ((out & 1023) == 0 && gcw_cancelled(w))
            return false;
        {
            uintptr_t p = ring[out % GCW_RING].p;

            r = ring[out % GCW_RING].r;
            w->cur = ring[out++ % GCW_RING].i;
            if (gcw_head((void *)p).h.gc_obj_type == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE)
                gcw_copied(w, r, GCW_BIT(p), f);    /* that is all of it */
            else {
                gcw_edges(w, (void *)p, f);
                if (unlikely(r->spec & GCW_BIT(p)))
                    gcw_copied(w, r, GCW_BIT(p), f);
            }
            /* the walk over the bits goes on where it was */
            r = k != 0 ? &w->recs[(k - 1) / GCW_RECS][(k - 1) % GCW_RECS] : NULL;
        }
    }
}

/* Then the others: their counts are compared with the references that they have to each other. */
static bool gcw_suspects(JSGCReader *w)
{
    uint32_t n = 0, i, g;
    bool some = false;
    size_t old, old0, before, tried = 0;
    uintptr_t p;
    uint64_t m;
    GCWRec *r;
    size_t k;

    for (k = 0; k < (size_t)w->rec_n * GCW_RECS; k++) {
        r = &w->recs[k / GCW_RECS][k % GCW_RECS];
        r->susp = r->obj & ~r->mark;
        r->nsusp = n;
        n += __builtin_popcountll(r->susp);
    }
    w->tell.suspects += n;
    w->walk_all = w->seen + n;
    if (n == 0)
        return true;
    /* The caches of bytecode are copied for the suspects alone: they are few. */
    w->spec_n = 0;
    GCW_FOR_BITS(w, susp, p, r, k, m)
        if ((r->spec & GCW_BIT(p)) && gcw_head((void *)p).h.gc_obj_type == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE && !gcw_ask(w, p, r))
            return false;
    gcw_ask_send(w);
    if (!gcw_ask_done(w))
        return false;

    w->rest = __builtin_malloc(((size_t)n + 1) * 4);
    w->up = __builtin_malloc((size_t)n * 4);
    if (w->rest == NULL || w->up == NULL)
        return false;
    i = 0;
    GCW_FOR_BITS(w, susp, p, r, k, m) {
        union GCWHead h = gcw_head((void *)p);

        /* what is parked or in the table of a search has no count of its own: it counts as held */
        w->rest[i] = h.h.gc_obj_type == JS_GC_OBJ_NONE || h.h.ref_count <= 0 || h.h.ref_count >= GCW_HELD / 2 || h.h.in_zct || h.h.enrolled || h.h.mark ? GCW_HELD : h.h.ref_count;
        w->up[i] = i;
        i++;
    }
    if (!gcw_each(w, false, gcw_explain))
        return false;
    w->explained = true;
    old = old0 = w->learned_n;
    before = w->seen;
    i = 0;
    GCW_FOR_BITS(w, susp, p, r, k, m) {
        if (w->rest[i] != 0) {
            some = true;
            if (w->rest[i] > 0 && w->rest[i] < GCW_HELD / 2)
                gcw_push(w, (void ***)&w->learned, &w->learned_n, &w->learned_cap, (void *)p);
            gcw_live(w, (void *)p);
            /* Worth to be learned are those that much hangs on. The others are mostly held by what is newer than this walk, and cost little as suspects. */
            if (++tried % 64 == 0) {
                gcw_trace(w);
                if (w->seen - before < 64 * 50)
                    w->learned_n = old;
                old = w->learned_n;
                before = w->seen;
            }
        }
        i++;
    }
    if (some) {
        gcw_trace(w);
        gcw_wait_done(w);
        if (tried > 64 && w->seen - before < 64 * 50)
            w->learned_n = old;
        w->tell.learned_new += w->learned_n - old0;
        if (gcw_cancelled(w))
            return false;
        /* the groups again, without what is held */
        for (i = 0; i < n; i++)
            w->up[i] = i;
        if (!gcw_each(w, true, gcw_bind))
            return false;
    }
    /* `rest` is now how many are in the group that begins with i, then the number of that group */
    memset(w->rest, 0, (size_t)n * 4);
    i = g = 0;
    GCW_FOR_BITS(w, susp, p, r, k, m) {
        if (!(r->mark & GCW_BIT(p))) {
            w->up[i] = gcw_first(w, i);
            g += w->up[i] == i;
            w->rest[w->up[i]]++;
        }
        i++;
    }
    if (g == 0)
        return true;
    w->start = __builtin_malloc(((size_t)g + 2) * 4);
    if (w->start == NULL)
        return false;
    w->groups = g;
    w->start[0] = w->start[1] = 0;
    for (i = g = 0; i < n; i++)
        if (w->rest[i] != 0) {
            w->start[g + 2] = w->start[g + 1] + (uint32_t)w->rest[i];
            w->rest[i] = (int32_t)g++;
        }
    w->res = __builtin_malloc((size_t)w->start[w->groups + 1] * sizeof(*w->res));
    if (w->res == NULL)
        return false;
    i = 0;
    GCW_FOR_BITS(w, susp, p, r, k, m) {
        if (!(r->mark & GCW_BIT(p)))
            w->res[w->start[w->rest[w->up[i]] + 1]++] = gcw_tagged(w, p);
        i++;
    }
    return true;
}

/* Which roots stay: those with references that were not met. */
static void gcw_learn(JSGCReader *w)
{
    size_t i, n = 0, l = 0;
    bool much = false;

    for (i = 0; i < w->loose_n; i++) {          /* still a suspect, and not held */
        GCWRec *r = gcw_rec(w, w->loose[i]);

        if (r != NULL && (r->obj & GCW_BIT(w->loose[i])) && !(r->mark & GCW_BIT(w->loose[i])))
            w->loose[l++] = w->loose[i];
    }
    w->loose_n = l;
    for (i = 0; i < w->learned_n; i++) {
        uintptr_t p = w->learned[i];
        union GCWHead h = gcw_head((void *)p);
        GCWRoot *t = gcw_met(w, p, 0);

        if (h.h.gc_obj_type == JS_GC_OBJ_NONE)
            continue;
        if (t != NULL && h.h.ref_count > 0 && h.h.ref_count <= t->met) {
            much |= t->used;
            w->tell.forgotten++;
            if (h.h.gc_obj_type == JS_GC_OBJ_TYPE_JS_CONTEXT)
                gcw_push(w, (void ***)&w->loose, &w->loose_n, &w->loose_cap, (void *)p);
            continue;
        }
        if (h.h.gc_obj_type != JS_GC_OBJ_TYPE_JS_CONTEXT)
            w->learned[n++] = p;
    }
    w->learned_n = n;
    if (w->loose_n != 0)
        qsort(w->loose, w->loose_n, sizeof(*w->loose), gcw_ptr_cmp);
    w->again = much && !w->was_again;           /* what hung on it is found by the next walk, which begins at once */
    w->was_again = w->again;
}

static void gcw_walk(JSGCReader *w)
{
    bool ok;

    w->failed = false;
    w->spec_n = w->sp = w->wait_n = w->seen = 0;
    w->groups = 0;
    w->again = false;
    w->explained = false;
    ok = gcw_begin_walk(w) && gcw_reach(w) && gcw_suspects(w);
    if (ok)
        gcw_learn(w);
    else
        w->groups = 0;
    if (w->map_at > w->tell.table_most)
        w->tell.table_most = w->map_at;
    if (w->map != NULL)
        munmap(w->map, w->map_size);
    w->map = NULL;
    __builtin_free(w->rest);
    __builtin_free(w->up);
    __builtin_free(w->lt);
    w->rest = NULL;
    w->up = NULL;
    w->lt = NULL;
}

static void js_mem_free_kept(void *p)
{
    while (p != NULL) {
        void *next = *(void **)p;

        __builtin_free(p);
        p = next;
    }
}

/* What a walk needed and what was kept for it. */
static void gcw_drop(JSGCReader *w)
{
    js_mem_free_kept(w->kept);
    __builtin_free(w->res);
    __builtin_free(w->start);
    __builtin_free(w->at);
    __builtin_free(w->held);
    __builtin_free(w->spec);
    __builtin_free(w->stk);
    __builtin_free(w->wait);
    w->kept = NULL;
    w->res = NULL;
    w->start = w->at = NULL;
    w->held = NULL;
    w->spec = NULL;
    w->stk = w->wait = NULL;
    w->held_cap = w->spec_cap = w->stk_cap = w->wait_cap = 0;
}

/* The last of the two threads takes it away. */
static void gcw_unref(JSGCReader *w)
{
    size_t i;

    if (__atomic_sub_fetch(&w->refs, 1, __ATOMIC_ACQ_REL) != 0)
        return;
    gcw_drop(w);
    sem_destroy(&w->wake);
    {
        void *t[] = { w->reg, w->huge, w->large, w->special, w->root, w->learned, w->loose, w->rc, w->out, w->of };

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
        if (s != GCW_WALK && s != GCW_DROP)
            continue;
        t = gcr_clock();
        if (s == GCW_WALK) {
            if (unlikely(w->stall != 0))
                usleep((useconds_t)w->stall * 1000);
            gcw_walk(w);
            s = GCW_READY;
        } else {
            gcw_drop(w);
            s = GCW_IDLE;
        }
        __atomic_fetch_add(&w->cycles, gcr_clock() - t, __ATOMIC_RELAXED);
        w->tell.learned = w->learned_n;
        w->t_done = js_cycles();
        __atomic_store_n(&w->state, s, __ATOMIC_RELEASE);
    }
    gcw_unref(w);
}

/* ---- the JS thread ---- */

/* `t`, which the reader named: is it an object now? Exact: its memory is kept, so the arena that it was in is one still, or its memory is that of a region,
   which may be cut in another way by now. */
static bool gcw_is_object(JSRuntime *rt, uintptr_t t)
{
    JSGCObjectHeader *h = (JSGCObjectHeader *)(t & ~(uintptr_t)7);
    uintptr_t a = (uintptr_t)container_of(h, JSMallocBlockHeader, user_data);

    if (a - (uintptr_t)Y_BASE < Y_REGION_SZ) {
        YChunk *c = Y_CHUNK_OF(h);
        uint32_t i;

        if (c->nur != rt->nursery || c->stride < Y_CELL_MIN || (a & (y_chunk_sz - 1)) < 64)
            return false;
        i = (uint32_t)((a & (y_chunk_sz - 1)) - 64) / c->stride;
        if ((uintptr_t)c + 64 + (size_t)i * c->stride != a || !(Y_OCC_OF(c)[i / 64] >> (i % 64) & 1))
            return false;
    } else if ((t & 7) == GCW_LARGE) {
        if (!js_large_has(&rt->arena_state, (uintptr_t)h))
            return false;
    } else if ((t & 7) == GCW_IN_REGION) {
        uintptr_t r = a & ~(uintptr_t)(JS_REGION_SIZE - 1);
        JSArena *ar = (JSArena *)(r + 64 + (a - r - 64) / JS_REGION_STRIDE * JS_REGION_STRIDE);
        uint32_t i, size;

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
    case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE:
    case JS_GC_OBJ_TYPE_WASM:
        return !JS_GC_NOTRACE(h);
    case JS_GC_OBJ_TYPE_SHAPE:
    case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
    case JS_GC_OBJ_TYPE_JS_CONTEXT:
        return true;
    default:
        return false;
    }
}

static void gcw_copy_one(JSRuntime *rt, JSGCObjectHeader *p)
{
    JSGCReader *w = rt->gcw;

    if (unlikely(w->held_n == w->held_cap) && !gcw_grow(&w->held, &w->held_cap, w->held_n + 1, sizeof(void *))) {
        __atomic_store_n(&w->cancel, 1, __ATOMIC_RELEASE);
        return;
    }
    w->held[w->held_n++] = p;
}

/* What the reader could not read of `gp`: what its class or a weak reference to it holds, and properties that are no values. */
static void gcw_copy_object(JSRuntime *rt, JSGCReader *w, const GCWSpec *s)
{
    JSObject *p = (JSObject *)(s->p & ~(uintptr_t)7);
    size_t at = w->held_n;

    w->by_class[JS_GC_TYPE(&p->header) != JS_GC_OBJ_TYPE_JS_OBJECT || p->class_id > 254 ? 255 : p->class_id]++;
    gcw_copy_one(rt, NULL);
    if (JS_GC_TYPE(&p->header) == JS_GC_OBJ_TYPE_JS_OBJECT) {
        JSShapeProperty *pr = get_shape_prop(p->shape);
        int i;

        for (i = 0; i < p->shape->prop_count; i++, pr++)
            if (pr->atom != JS_ATOM_NULL && ((pr->flags & JS_PROP_TMASK) == JS_PROP_GETSET || (pr->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT))
                mark_prop_special(rt, &p->prop[i], pr, gcw_copy_one);
        if (p->has_weak_ref)
            mark_weak_map_value(rt, weak_head(rt, p), gcw_copy_one);
        if (p->class_id >= w->special_n || w->special[p->class_id])
            if (rt->class_array[p->class_id].gc_mark != NULL)
                rt->class_array[p->class_id].gc_mark(rt, JS_MKPTR(JS_TAG_OBJECT, p), gcw_copy_one);
    } else {
        mark_children(rt, &p->header, gcw_copy_one);
    }
    if (w->held_n > at) {
        w->held[at] = (void *)(w->held_n - at - 1);
        w->at[s->i] = (uint32_t)at + 1;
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
    uintptr_t t;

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
        t = (uintptr_t)m[i];
        m[i] = (JSGCObjectHeader *)(t & ~(uintptr_t)7);
        if (unlikely(!gcw_is_object(rt, t))) {              /* the group is dropped */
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
    js_thread_t t;
    uint32_t i;

    if (s->reg_lost)
        return;
    if (!w->started) {                          /* a program that stays small never has the thread */
        w->refs = 2;
        if (js_thread_create(&t, gcw_thread, w, JS_THREAD_CREATE_DETACHED) != 0) {
            w->refs = 1;
            w->late = true;                     /* then this thread looks for it alone */
            return;
        }
        w->started = true;
    }
    if ((s->reg_n > w->reg_cap && !gcw_grow(&w->reg, &w->reg_cap, s->reg_n, sizeof(*w->reg))) ||
        (s->huge_n > w->huge_cap && !gcw_grow(&w->huge, &w->huge_cap, s->huge_n, sizeof(*w->huge))) ||
        (s->large_n > w->large_cap && !gcw_grow(&w->large, &w->large_cap, s->large_n, sizeof(*w->large))))
        return;
    for (i = 0; i < s->reg_n; i++)
        s->reg[i] &= ~JS_SINCE;
    for (i = 0; i < s->huge_n; i++)
        s->huge[i].p &= ~JS_SINCE;
    if (s->reg_n != 0)
        memcpy(w->reg, s->reg, s->reg_n * sizeof(*w->reg));
    w->reg_n = s->reg_n;
    if (s->huge_n != 0)
        memcpy(w->huge, s->huge, s->huge_n * sizeof(*w->huge));
    w->huge_n = s->huge_n;
    w->large_n = 0;
    for (i = 0; i < s->large_cap; i++)
        if (s->large[i] != 0)
            w->large[w->large_n++] = s->large[i];
    if (w->special_n != (uint32_t)rt->class_count) {
        uint8_t *x = __builtin_realloc(w->special, rt->class_count);

        if (x == NULL)
            return;
        w->special = x;
        w->special_n = rt->class_count;
    }
    for (i = 0; i < w->special_n; i++)
        w->special[i] = rt->class_array[i].gc_mark != NULL && i != JS_CLASS_ARRAY && i != JS_CLASS_BYTECODE_FUNCTION && i != JS_CLASS_C_FUNCTION &&
            i != JS_CLASS_MAP && i != JS_CLASS_SET;
    w->root_n = 0;
    w->failed = false;
    regvm_for_each_root_range(rt, gcw_root_range, w);
    if (ss_n != 0)
        gcw_root_range(w, ss_vec, ss_n);
    if (w->failed)
        return;
    w->nursery = rt->nursery;
    w->chunks = rt->nursery != NULL ? JS_RELAXED_LOAD(y_region_next) : 0;
    w->held_n = w->spec_at = w->freed = 0;
    w->group_at = 0;
    w->t0 = w->beat_t = w->beat_look = js_cycles();
    w->beat_seen = __atomic_load_n(&w->beat, __ATOMIC_RELAXED);
    w->size0 = rt->malloc_state.malloc_size;
    w->walks++;
    s->walking = true;
    __atomic_store_n(&w->cancel, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&w->state, GCW_WALK, __ATOMIC_RELEASE);
    sem_post(&w->wake);
}

/* The suggestions are done with: the reader gives the memory back. */
static void gcw_end(JSRuntime *rt, JSGCReader *w)
{
    rt->arena_state.walking = false;
    w->kept_now = w->given_row = 0;
    w->looked += w->walk_all;
    w->told = w->tell;
    size_t now = rt->malloc_state.malloc_size, live = w->size0 > w->freed ? w->size0 - w->freed : 0;

    rt->gc_full_after = now;
    /* What is in use now has all that was thrown away since the walk began. Of what is new since then as large a part counts as turned out to live of the rest:
       all of it in a program that only grows. */
    w->base = now > live && w->size0 != 0 ? live + (size_t)((double)(now - live) * (double)live / (double)w->size0) : now;
    js_gc_limit_alive(rt, w->base);
    __atomic_store_n(&w->state, GCW_DROP, __ATOMIC_RELEASE);
    sem_post(&w->wake);
}

/* Whether the JS thread has something to do for it. */
static bool gcw_open(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;
    int s = w != NULL ? __atomic_load_n(&w->state, __ATOMIC_ACQUIRE) : GCW_IDLE;

    return s == GCW_READY || (s == GCW_COPY && !__atomic_load_n(&w->cancel, __ATOMIC_RELAXED));
}

/* The size of the heap at which the next walk begins. */
static inline size_t gcw_next(const JSGCReader *w)
{
    return w->again ? 0 : w->base + w->base / 100 * (size_t)w->grow + ((size_t)w->floor << 20);
}

/* The heap has doubled and the reader is not done. If it has done nothing for a tenth of a second it gets no time of a processor: it is told to stop, which
   nobody waits for, and this thread looks for garbage by itself, a piece at a time. That is slower than a reader that works, so one that does is never
   given up. When nobody looked for a while, the whole process may have stood still: the time counts from now on. */
static bool gcw_late(JSRuntime *rt) { return rt->gcw->late; }
static bool gcw_overdue(JSRuntime *rt, JSGCReader *w)
{
    size_t size = rt->malloc_state.malloc_size;
    uint32_t beat;
    uint64_t t;

    if (w->late || size <= w->size0 * 2 + ((size_t)w->floor << 21))
        return false;
    beat = __atomic_load_n(&w->beat, __ATOMIC_RELAXED);
    t = js_cycles();
    if (beat != w->beat_seen || t - w->beat_look > 150000000) {
        w->beat_seen = beat;
        w->beat_t = t;
    }
    w->beat_look = t;
    return t - w->beat_t > 300000000;
}

/* At a poll or when the program is idle: whether this thread has something to do now, for the reader has ended a part or the heap has grown enough for a walk. The
   reader does not tell; this looks at one word of its state. */
static inline bool gcw_wants(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;
    int s;

    if (likely(w == NULL))
        return false;
    s = __atomic_load_n(&w->state, __ATOMIC_ACQUIRE);
    if (s != GCW_IDLE)
        return gcw_open(rt) || (s != GCW_DROP && gcw_overdue(rt, w));
    return !w->late && rt->malloc_state.malloc_size > gcw_next(w) && rt->gcp.phase == GCP_IDLE && gcp_able(rt) && !rt->gc_deferred && !rt->arena_state.reg_lost;
}

/* A part of what the reader asked for. Every reference that an object holds is counted, so this can be done at any point where nothing else is under way. */
static void gcw_copy_some(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    uint64_t t = js_cycles();

    if (w->spec_at == 0) {
        w->t_seen = js_cycles();
        w->took[0] += w->t_done - w->t0;
        w->took[1] += w->t_seen - w->t_done;
    }
    for (; w->spec_at < w->spec_n; w->spec_at++) {
        if ((w->spec_at & 15) == 15 && gcp_over(rt)) {
            w->work[0] += js_cycles() - t;
            return;
        }
        if (w->spec_at + 8 < w->spec_n)
            __builtin_prefetch((uint8_t *)w->spec[w->spec_at + 8].p - 8);
        if (gcw_is_object(rt, w->spec[w->spec_at].p))
            gcw_copy_object(rt, w, &w->spec[w->spec_at]);
    }
    w->copied += w->spec_n;
    w->work[0] += js_cycles() - t;
    w->spec_at = 0;                             /* it may ask a second time */
    w->took[2] += js_cycles() - w->t_seen;
    w->t_seen = js_cycles();
    {
        int was = GCW_COPY;                     /* a reader that had to end its walk meanwhile has moved on */

        __atomic_compare_exchange_n(&w->state, &was, GCW_REST, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
    }
    sem_post(&w->wake);
}

static bool gcw_copies(JSRuntime *rt)
{
    return rt->gcw != NULL && __atomic_load_n(&rt->gcw->state, __ATOMIC_ACQUIRE) == GCW_COPY && !__atomic_load_n(&rt->gcw->cancel, __ATOMIC_RELAXED);
}
/* The whole heap was collected in one stop: so much is alive. */
static void gcw_collected(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    if (w != NULL) {
        w->base = w->size0 = rt->malloc_state.malloc_size;
        w->freed = 0;
        if (rt->arena_state.walking) {          /* what was freed goes back when the walk has ended: that is to be soon */
            __atomic_store_n(&w->cancel, 1, __ATOMIC_RELEASE);
            sem_post(&w->wake);
        }
    }
}
/* Whether the reader waits and there is work for it: then this thread does its part sooner. */
static bool gcw_hurry(JSRuntime *rt) { return gcw_open(rt) && rt->malloc_state.malloc_size > rt->gcw->size0 + (rt->gcw->size0 >> 2); }

/* In a reconcile, the registers pinned and nothing parked. */
static void gcw_in_reconcile(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;
    int state;
    size_t size = rt->malloc_state.malloc_size;

    if (w->kept_now > w->kept_most)
        w->kept_most = w->kept_now;
    state = __atomic_load_n(&w->state, __ATOMIC_ACQUIRE);       /* once: it changes at any time */
    switch (state) {
    case GCW_IDLE:
        /* A reader that was given up and has answered has a processor again: the search on this thread is left. Not when that happens again and again, or
           nothing would ever be found. */
        if (w->late && w->started && w->given_row == 1)
            gcp_give_up(rt);
        if (rt->gcp.phase != GCP_IDLE)
            break;
        w->late = !w->started && w->late;       /* the search on this thread has ended */
        if (size < w->base)
            w->base = size;
        if (gcp_able(rt) && !rt->gc_deferred && !w->late && (size > gcw_next(w) || gcp_check_on > 0))
            gcw_begin(rt, w);
        break;
    case GCW_READY: {
        struct list_head garbage, parked;
        uint64_t t = js_cycles(), t1;
        size_t had;
        uint32_t a, b;

        if (w->t0 != 0) {                       /* the first time after the walk */
            w->last_n = w->groups != 0 ? w->start[w->groups] : 0;
            w->suggested += w->last_n;
            if (js_cycles() - w->t0 > w->walk_most)
                w->walk_most = js_cycles() - w->t0;
            if (w->t_seen < w->t0)              /* nothing was copied */
                w->took[0] += w->t_done - w->t0;
            else
                w->took[3] += w->t_done - w->t_seen;
            w->t_seen = js_cycles();
            w->took[4] += w->t_seen - w->t_done;
            w->t0 = 0;
        }
        init_list_head(&parked);
        list_splice_tail_init(&rt->gc_zero_ref_count_list, &parked);
        for (a = w->group_at; a < w->groups; a = b) {   /* one batch at least */
            for (b = a + 1; b < w->groups && w->start[b + 1] - w->start[a] <= GCW_BATCH; b++);
            init_list_head(&garbage);
            gcw_check(rt, a, b, &garbage);
            t1 = js_cycles();
            w->work[1] += t1 - t;
            init_list_head(&rt->tmp_obj_list);
            init_list_head(&rt->tmp_pure_list);
            init_list_head(&rt->gc_shape_list);
            list_splice_tail_init(&garbage, &rt->tmp_obj_list);
            had = rt->malloc_state.malloc_size;
            rt->gcw_frees = true;
            gc_free_cycles(rt);
            rt->gcw_frees = false;
            if (had > rt->malloc_state.malloc_size)
                w->freed += had - rt->malloc_state.malloc_size;
            t = js_cycles();
            w->work[2] += t - t1;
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
    case GCW_DROP:
        break;
    default:
#ifdef QJS_GC_READ_RACE
        usleep(300);
#endif
        if (state == GCW_COPY && !__atomic_load_n(&w->cancel, __ATOMIC_RELAXED)) {
            gcw_copy_some(rt);
        } else if (gcw_overdue(rt, w)) {
            w->late = true;
            w->given_up++;
            w->given_row++;
            __atomic_store_n(&w->cancel, 1, __ATOMIC_RELEASE);
            sem_post(&w->wake);
        }
        break;
    }
}

static void gcw_stats(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    fprintf(stderr, "gc thread: walks %" PRIu64 " looked %" PRIu64 " garbage %" PRIu64 " suggested %" PRIu64 " refused %" PRIu64 "/%" PRIu64 " copied %" PRIu64
            " longest walk %.1f ms kept %zu KB, reader Mcycles %.0f, learned %zu (+%" PRIu64 " -%" PRIu64 ") given up %" PRIu64 " tables %zu KB, suspects %" PRIu64 "\n",
            w->walks, w->looked, w->found, w->suggested, w->refused, w->refused_n, w->copied, (double)w->walk_most / 3e6, w->kept_most >> 10, (double)__atomic_load_n(&w->cycles, __ATOMIC_RELAXED) / 1e6, (size_t)w->told.learned, w->told.learned_new, w->told.forgotten, w->given_up, (size_t)w->told.table_most >> 10, w->told.suspects);
    if (w->walks != 0)
        fprintf(stderr, "gc thread ms a walk: walk %.1f unseen %.1f copy %.1f rest %.1f unseen %.1f free %.1f\n", w->took[0] / 3e6 / w->walks, w->took[1] / 3e6 / w->walks,
                w->took[2] / 3e6 / w->walks, w->took[3] / 3e6 / w->walks, w->took[4] / 3e6 / w->walks, w->took[5] / 3e6 / w->walks);
    fprintf(stderr, "gc thread JS Mcycles: copy %.0f check %.0f free %.0f; copied by class", w->work[0] / 1e6, w->work[1] / 1e6, w->work[2] / 1e6);
    for (int i = 0; i < 256; i++)
        if (w->by_class[i] * 50ull > w->copied)
            fprintf(stderr, " %d:%u", i, w->by_class[i]);
    fprintf(stderr, "\n");
}

#ifdef QJS_GC_TRACE
/* A program that ends without freeing its runtime tells its numbers as well. */
static JSRuntime *gcw_last;
static void gcw_at_exit(void)
{
    if (gcw_last != NULL)
        gcw_stats(gcw_last);
}
#endif

/* To be called before there are objects that it should know: those in large blocks and in memory of the backing allocator are listed from here on. */
int JS_SetGCReader(JSRuntime *rt, int grow)
{
    JSGCReader *w;
    struct list_head *el;
    int i;

    if (rt->gcw != NULL || grow <= 0 || !rt->gcp.on || !rt->arena_state.regions_on)
        return -1;
    w = __builtin_calloc(1, sizeof(*w));
    if (w == NULL)
        return -1;
    w->grow = grow;
    w->floor = js_env("QJS_GC_READ_MB") ? atoi(js_env("QJS_GC_READ_MB")) : 8;
    w->stall = js_env("QJS_GC_READ_STALL") ? atoi(js_env("QJS_GC_READ_STALL")) : 0;
    w->refs = 1;
    if (sem_init(&w->wake, 0, 0) != 0) {
        __builtin_free(w);
        return -1;
    }
#ifdef QJS_GC_TRACE
    if (js_env("QJS_GC_STATS")) {
        gc_stat_init();
        gcw_last = rt;
        atexit(gcw_at_exit);
    }
#endif
    rt->gcw = w;
    rt->arena_state.listed = true;
    for (i = 0; i < JS_ARENA_BLOCK_SIZE_COUNT; i++)
        list_for_each(el, &rt->arena_state.arena_list[i]) {
            JSArena *ar = list_entry(el, JSArena, link);

            if (!ar->in_region)
                js_huge_add(&rt->arena_state, (uint8_t *)ar + 1, JS_ARENA_SIZE);
        }
    list_for_each(el, &rt->gc_obj_list)
        js_large_note(rt, list_entry(el, JSGCObjectHeader, link));
    rt->gcl.on = true;                          /* whatever is due by the size of the heap is up to the reader */
    rt->gcl.fixed = true;
    rt->gcl.notes = false;
    js_gc_near_limit(rt, rt->malloc_state.malloc_size);
    return 0;
}

/* The runtime goes. It does not wait: whoever is last takes the shared part away. */
static void gcw_stop(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    if (w == NULL)
        return;
    __atomic_store_n(&w->cancel, 1, __ATOMIC_RELEASE);
#ifdef QJS_GC_TRACE
    if (gcw_last == rt)
        gcw_last = NULL;
#endif
    __atomic_store_n(&w->quit, 1, __ATOMIC_RELEASE);
    sem_post(&w->wake);
}

#ifdef QJS_GC_TRACE
/* For tests (QJS_GC_READ_SETTLE), before a full collection: walks until three in a row find nothing. The collection then has to find nothing either: what it
   does find is out of the reader's sight, and would never be freed. */
static uint32_t gcw_left[16];
static void gcw_tell(JSRuntime *rt, bool after)
{
    uint32_t n[16] = { 0 }, i;
    struct list_head *el;

    list_for_each(el, &rt->gc_obj_list)
        n[JS_GC_TYPE(list_entry(el, JSGCObjectHeader, link))]++;
    if (after) {
        fprintf(stderr, "gc settle: the collection still found");
        for (i = 0; i < 7; i++)
            fprintf(stderr, " %s %d", (const char *[]){ "objects", "code", "shapes", "variables", "async", "contexts", "wasm" }[i], (int)(gcw_left[i] - n[i]));
        fprintf(stderr, "\n");
    }
    memcpy(gcw_left, n, sizeof(n));
}
static void gcw_settle(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;
    int none = 0, i, k;

    for (i = 0; i < 100 && none < 3; i++) {
        uint64_t walks = w->walks, found = w->found;

        for (k = 0; k < 20000 && (w->walks == walks || __atomic_load_n(&w->state, __ATOMIC_ACQUIRE) != GCW_IDLE); k++) {
            if (w->walks == walks && __atomic_load_n(&w->state, __ATOMIC_ACQUIRE) == GCW_IDLE)
                w->again = true;
            if (!JS_RunGCPieces(rt, 1000))
                usleep(100);
        }
        for (k = 0; k < 100000 && JS_RunGCPieces(rt, 1000); k++);
        if (js_drc_pin(rt)) {                   /* what only the registers and the parked list still have */
            js_drc_reconcile_locked(rt);
            js_drc_unpin(rt);
        }
        fprintf(stderr, "gc settle: walk %d looked at %zu, reached %zu, learned %zu, suggested %u, freed %d\n", i, (size_t)w->walk_all, w->seen, w->learned_n, w->last_n, (int)(w->found - found));
        none = w->found == found ? none + 1 : 0;
    }
    if (none < 3)
        fprintf(stderr, "gc settle: no end\n");
    gcw_tell(rt, false);
}
#endif
