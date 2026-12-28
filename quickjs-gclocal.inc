/* Garbage in cycles is looked for where it can be, not in the whole heap (JS_SetGCLocal, with JS_SetGCPieces).

   An object becomes garbage when the last reference from outside its cycle goes. One that the heap or native code gives up is seen (gcl_drop), and what it
   named is a suspect. One that a register gives up is not: no count tells it, and looking at all of them found next to nothing. That garbage is
   left to the search of the whole heap. Nothing is noticed while little memory is in use (gcl_wake_mb).
   One search takes some suspects and what is near them, up to a limit that fits into a piece, and does a trial deletion among these members alone: the
   references members hold on one another are taken out of the counts, and what still has one is held from outside and lives, with all it reaches.
   This is right for any set of members, for what is no member counts as a holder. It is one stop, so the program changes nothing meanwhile.
   Garbage that does not fit into the limit is left for the search of the whole heap (quickjs-gcpiece.inc).
   In a reconcile only: the nursery is empty, the registers are pinned and what was parked is freed, so counts are exact.
   During a search the count of a member is in a table, and a high bit in its place says that it is one. The search of the whole heap may be open meanwhile: what is in its table is no
   member here, and holds from outside. */
#define GCL_MEMBER (1 << 30)
static int gcl_near_max = 24;   /* how far a search goes from one suspect, in objects (QJS_GC_NEAR) */
static int gcl_hub = 8;         /* what has more references than this is hardly part of a small piece of garbage, and leads everywhere (QJS_GC_HUB) */
#define GCL_WHERE_BITS 15

#define GCL_HELD (1 << 29)      /* more references than members can hold: it lives, whatever they hold */
#define GCL_BIG 200             /* a container that holds more counts as alive and is not looked through: that would take too long */

/* The kinds that can be members. Reads the first line of the object only. */
static inline bool gcl_fits(const JSGCObjectHeader *gp)
{
    const JSObject *p = (const JSObject *)gp;

    switch (JS_GC_TYPE(gp)) {
    case JS_GC_OBJ_TYPE_VAR_REF:
    case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
        return true;
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        return p->shape != NULL && p->class_id != JS_CLASS_C_FUNCTION && p->class_id != JS_CLASS_FINALIZATION_REGISTRY; /* that has any number of entries */
    default:
        return false;
    }
}

/* Whether what it holds is few enough to be looked at, and freed, in one go. */
static bool gcl_is_small(const JSGCObjectHeader *gp)
{
    const JSObject *p = (const JSObject *)gp;

    if (JS_GC_TYPE(gp) != JS_GC_OBJ_TYPE_JS_OBJECT)
        return true;
    if (p->shape->prop_count > GCL_BIG)
        return false;
    switch (p->class_id) {
    case JS_CLASS_ARRAY:
        return !JS_ARR_GENERIC(p) || js_array_held(p) <= GCL_BIG;
    case JS_CLASS_ARGUMENTS:
    case JS_CLASS_MAPPED_ARGUMENTS:
        return p->u.array.count <= GCL_BIG;
    case JS_CLASS_MAP:
    case JS_CLASS_SET:
    case JS_CLASS_WEAKMAP:
    case JS_CLASS_WEAKSET:
        return p->u.map_state == NULL || p->u.map_state->record_count <= GCL_BIG;
    default:
        return true;
    }
}

static inline uint32_t gcl_hash(const void *p) { return (uint32_t)((uintptr_t)p >> 3) * 2654435761u >> (32 - GCL_WHERE_BITS); }

#define GCL_OBJ(e) ((JSObject *)((e) & ~(uintptr_t)7))

static no_inline void gcl_suspect(JSRuntime *rt, JSObject *p, int way)
{
    if (rt->gcl.sus_n == rt->gcl.sus_cap) {
        uint32_t cap = rt->gcl.sus_cap ? rt->gcl.sus_cap * 2 : 4096;
        uintptr_t *t = __builtin_realloc(rt->gcl.sus, cap * sizeof(*t));

        if (t == NULL)
            return;                         /* the search of the whole heap finds it */
        rt->gcl.sus = t;
        rt->gcl.sus_cap = cap;
    }
    if (rt->gcl.where == NULL && (rt->gcl.where = __builtin_calloc(1u << GCL_WHERE_BITS, sizeof(uint32_t))) == NULL)
        return;
    p->gc_young = 1;
    rt->gcl.where[gcl_hash(p)] = rt->gcl.sus_n;
    rt->gcl.sus[rt->gcl.sus_n++] = (uintptr_t)p | way;
    rt->gcl.st_sus++;
}

/* A variable lost a reference: the function it holds may be all that holds it. */
static no_inline void gcl_drop_var(JSRuntime *rt, JSVarRef *vr)
{
    if (vr->is_detached)
        gcl_note(rt, vr->value, GCL_BY_FREE);
}

/* The freed object `p` is a suspect. It leaves the list if its place is still known, which it is for most, and its block is free (true); else the block
   stays until its turn comes. */
static no_inline bool gcl_shell(JSRuntime *rt, JSObject *p)
{
    uint32_t i = rt->gcl.where[gcl_hash(p)];

    if (i < rt->gcl.sus_n && GCL_OBJ(rt->gcl.sus[i]) == p) {
        rt->gcl.sus[i] = 0;
        p->gc_young = 0;
        while (rt->gcl.sus_n > rt->gcl.later_n && rt->gcl.sus[rt->gcl.sus_n - 1] == 0)
            rt->gcl.sus_n--;
        return true;
    }
    p->shape = NULL;
    JS_GC_MARK(p) = 0;                      /* no list has it any more: gcl_next frees the block */
    rt->gcl.st_shells++;
    return false;
}

/* The suspect whose turn it is, or NULL when it was freed meanwhile. */
static JSObject *gcl_next(JSRuntime *rt)
{
    JSObject *p = GCL_OBJ(rt->gcl.sus[--rt->gcl.sus_n]);

    if (p == NULL)
        return NULL;
    p->gc_young = 0;
    if (p->shape != NULL)
        return p;
    if (!JS_GC_MARK(p))                     /* else it is garbage of a collection that has yet to free the block */
        js_free_rt(rt, p);
    return NULL;
}

static void gcl_forget(JSRuntime *rt)
{
    rt->gcl.later_n = 0;
    while (rt->gcl.sus_n != 0)
        gcl_next(rt);
}

typedef struct GCLMember { JSGCObjectHeader *p; int32_t rc; uint32_t seed, first; } GCLMember;    /* its count; near which suspect; where what it holds begins */
typedef struct GCLSeed { uint32_t way, near; } GCLSeed;                 /* how it was noticed; how many members are there because of it */
typedef struct GCLWait { JSGCObjectHeader *p; uint32_t i; } GCLWait;
#define GCL_REFS 32
#define GCL_NONE UINT32_MAX
#define GCL_MORE 4096           /* no suspect begins past the limit, but those that began are looked at to their end: else their garbage would be missed */

static bool gcl_grow(void *pt, uint32_t n, size_t size)
{
    void *t = __builtin_realloc(*(void **)pt, n * size);

    if (t != NULL)
        *(void **)pt = t;
    return t != NULL;
}

static bool gcl_room(JSRuntime *rt, uint32_t need)
{
    if (need <= rt->gcl.cap)
        return true;
    if (!gcl_grow(&rt->gcl.m, need + 1, sizeof(*rt->gcl.m)) || !gcl_grow(&rt->gcl.out, need, sizeof(*rt->gcl.out)) ||
        !gcl_grow(&rt->gcl.stk, need, sizeof(*rt->gcl.stk)) || !gcl_grow(&rt->gcl.seed, need, sizeof(*rt->gcl.seed)) ||
        (rt->gcl.ref == NULL && !gcl_grow(&rt->gcl.ref, GCL_REFS, sizeof(*rt->gcl.ref))))
        return false;
    rt->gcl.cap = need;
    return true;
}

static inline bool gcl_is_member(const JSGCObjectHeader *p) { return JS_REF_COUNT(p) >= GCL_MEMBER; }

/* `p` joins, near the suspect `seed`. While it is a member its count is in the table, and in its place is where that is. */
static inline void gcl_join(JSRuntime *rt, JSGCObjectHeader *p, uint32_t seed)
{
    GCLMember *m = &rt->gcl.m[rt->gcl.n];

    m->p = p;
    m->rc = JS_REF_COUNT(p);
    m->seed = seed;
    rt->gcl.out[rt->gcl.n] = m->rc;
    JS_REF_COUNT(p) = GCL_MEMBER | (int32_t)rt->gcl.n++;
    rt->gcl.seed[seed].near++;
    __builtin_prefetch((uint8_t *)p + 56);
    if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT)
        __builtin_prefetch(((JSObject *)p)->prop);
}

static inline bool gcl_can_join(const JSGCObjectHeader *p)
{
    return JS_REF_COUNT(p) > 0 && !JS_GC_MARK(p) && !JS_GC_ENROLLED(p) && gcl_fits(p);
}

/* The member at `i` holds `p`. */
static void gcl_edge(JSRuntime *rt, uint32_t i, JSGCObjectHeader *p)
{
    uint32_t to, seed;

    if (!gcl_is_member(p)) {
        if (!gcl_can_join(p))
            return;
        seed = rt->gcl.m[i].seed;
        if (JS_REF_COUNT(p) <= gcl_hub && rt->gcl.seed[seed].near < (uint32_t)gcl_near_max && rt->gcl.n < rt->gcl.cap)
            gcl_join(rt, p, seed);
    }
    if (unlikely(rt->gcl.to_n == rt->gcl.to_cap)) {
        uint32_t cap = rt->gcl.to_cap ? rt->gcl.to_cap * 2 : 16384;

        if (!gcl_grow(&rt->gcl.to, cap, sizeof(*rt->gcl.to))) {
            rt->gcl.failed = true;
            return;
        }
        rt->gcl.to_cap = cap;
    }
    if (likely(gcl_is_member(p))) {
        to = JS_REF_COUNT(p) & (GCL_MEMBER - 1);
        rt->gcl.out[to]--;
    } else {                                    /* it may join because of another one: see the end of gcl_gather */
        if (unlikely(rt->gcl.wait_n == rt->gcl.wait_cap)) {
            uint32_t cap = rt->gcl.wait_cap ? rt->gcl.wait_cap * 2 : 4096;

            if (!gcl_grow(&rt->gcl.wait, cap, sizeof(*rt->gcl.wait))) {
                rt->gcl.failed = true;
                return;
            }
            rt->gcl.wait_cap = cap;
        }
        rt->gcl.wait[rt->gcl.wait_n].p = p;
        rt->gcl.wait[rt->gcl.wait_n++].i = rt->gcl.to_n;
        to = GCL_NONE;
    }
    rt->gcl.to[rt->gcl.to_n++] = to;
}

/* What a member holds is on its way into the cache while GCL_REFS more references are found. The references of a member stay together and in order. */
static void gcl_ref(JSRuntime *rt, JSGCObjectHeader *p)
{
    GCLWait *r = &rt->gcl.ref[rt->gcl.ref_n++ & (GCL_REFS - 1)], old = *r;

    __builtin_prefetch(js_rc(p), 1);
    r->p = p;
    r->i = rt->gcl.at;
    if (old.p != NULL) {
        if (rt->gcl.m[old.i].first == GCL_NONE)         /* none of its references was looked at yet */
            rt->gcl.m[old.i].first = rt->gcl.to_n;
        gcl_edge(rt, old.i, old.p);
    }
}
static void gcl_refs_rest(JSRuntime *rt)
{
    uint32_t k;

    for (k = 0; k < GCL_REFS; k++) {
        GCLWait *r = &rt->gcl.ref[(rt->gcl.ref_n + k) & (GCL_REFS - 1)], old = *r;

        if (old.p == NULL)
            continue;
        r->p = NULL;
        if (rt->gcl.m[old.i].first == GCL_NONE)
            rt->gcl.m[old.i].first = rt->gcl.to_n;
        gcl_edge(rt, old.i, old.p);
    }
    rt->gcl.ref_n = 0;
}

/* Frees the garbage on tmp_obj_list, as gc_free_cycles does. What it held that is no garbage of this search and has no reference left is parked or put
   aside for a later piece (js_free_value_rt_slow). */
static no_inline void gcl_free(JSRuntime *rt)
{
    struct list_head parked, shells, *el, *el1;

    init_list_head(&parked);
    init_list_head(&shells);
    list_splice_tail_init(&rt->gc_zero_ref_count_list, &parked);
    rt->gc_phase = JS_GC_PHASE_REMOVE_CYCLES;
    rt->gcl.freeing = true;
    while (!list_empty(&rt->tmp_obj_list)) {
        JSGCObjectHeader *p = list_entry(rt->tmp_obj_list.next, JSGCObjectHeader, link);

        __builtin_prefetch(p->link.next);
        if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT || JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE) {
            free_gc_object(rt, p);
        } else {                                /* goes with the last object that holds it */
            list_del(&p->link);
            list_add_tail(&p->link, &shells);
        }
    }
    rt->gc_phase = JS_GC_PHASE_NONE;
    rt->gcl.freeing = false;
    list_for_each_safe(el, el1, &rt->gc_zero_ref_count_list) {
        JSGCObjectHeader *p = list_entry(el, JSGCObjectHeader, link);

        list_del(el);
        list_add_tail(el, JS_GC_IN_ZCT(p) ? &parked : &shells);
    }
    list_splice_tail_init(&parked, &rt->gc_zero_ref_count_list);
    list_for_each_safe(el, el1, &shells) {
        JSGCObjectHeader *p = list_entry(el, JSGCObjectHeader, link);

        assert(JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT || JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE);
        if (JS_GC_TYPE(p) != JS_GC_OBJ_TYPE_JS_OBJECT || !((JSObject *)p)->gc_young || gcl_shell(rt, (JSObject *)p))
            js_free_rt(rt, p);
    }
}

/* What the search saw for each way of noticing suspects: of a way that brings little garbage for the objects looked at, fewer and fewer are looked at. */
static void gcl_judge(JSRuntime *rt)
{
    uint32_t i;

    for (i = 0; i < rt->gcl.n; i++) {
        int way = rt->gcl.seed[rt->gcl.m[i].seed].way;

        rt->gcl.way[way].seeds++;
        rt->gcl.way[way].dead += rt->gcl.out[i] == 0;
    }
    for (i = 0; i < GCL_WAYS; i++) {
        uint32_t seen = rt->gcl.way[i].seeds, dead = rt->gcl.way[i].dead, skip = rt->gcl.way[i].skip;

        if (seen < 2000)
            continue;
        if (dead * 10 >= seen)
            skip = skip >> 3;
        else if (dead * 32 < seen)
            skip = skip * 4 + 3;
        else
            skip = skip < 15 ? 15 : skip;
        rt->gcl.way[i].skip = skip > 1023 ? 1023 : skip;
        rt->gcl.st_way[i][0] += seen;
        rt->gcl.st_way[i][1] += dead;
        rt->gcl.way[i].seeds = rt->gcl.way[i].dead = 0;
    }
}

static void gcl_sleep(JSRuntime *rt)
{
    rt->gcl.notes = false;
    rt->gcl.slept = rt->malloc_state.malloc_size;
    gcl_forget(rt);
}

static void gcl_wake(JSRuntime *rt)
{
    memset(rt->gcl.way, 0, sizeof(rt->gcl.way));
    rt->gcl.seen = rt->gcl.found = 0;
    rt->gcl.notes = true;
}

/* A search of the whole heap is over, and found much garbage or not. If much, some of it can be found sooner and for less, near suspects. */
static void gcl_consider(JSRuntime *rt, bool much)
{
    if (!rt->gcl.on || rt->gcl.notes || rt->gcl.fixed || !much)
        return;
    if (rt->gcl.rest != 0) {
        rt->gcl.rest--;
        return;
    }
    gcl_wake(rt);
}

/* Of what was looked at near suspects less than an eighth was garbage: that costs more than it brings. */
static void gcl_rest(JSRuntime *rt)
{
    if (!rt->gcl.notes || rt->gcl.fixed || rt->gcl.seen < 30000)
        return;
    if (rt->gcl.found < rt->gcl.seen / 8) {
        gcl_sleep(rt);
        rt->gcl.rest = rt->gcl.nap;
        rt->gcl.nap = rt->gcl.nap < 8 ? rt->gcl.nap * 2 + 1 : 15;
        return;
    }
    if (rt->gcl.seen >= 300000) {
        rt->gcl.nap = 0;
        rt->gcl.seen = rt->gcl.found = 0;
    }
}

/* The next suspects join, a few at a time. False: there are none, or no room. */
static bool gcl_take(JSRuntime *rt, uint32_t many)
{
    bool some = false;

    while (many != 0 && rt->gcl.sus_n > rt->gcl.later_n && rt->gcl.n < rt->gcl.limit) {
        uintptr_t e = rt->gcl.sus[rt->gcl.sus_n - 1];
        JSObject *p;

        if (rt->gcl.sus_n > 12) {
            JSObject *a = GCL_OBJ(rt->gcl.sus[rt->gcl.sus_n - 12]);

            if (a != NULL)
                __builtin_prefetch(js_rc(a), 1);
        }
        p = gcl_next(rt);
        some = true;
        if (p == NULL || JS_GC_IN_ZCT(p))
            continue;
        if (JS_GC_ENROLLED(p) || JS_GC_MARK(p)) {   /* the search of the whole heap has it: its turn comes when that is over */
            p->gc_young = 1;
            rt->gcl.sus[rt->gcl.sus_n] = rt->gcl.sus[rt->gcl.later_n];
            rt->gcl.sus[rt->gcl.later_n++] = e;
            rt->gcl.sus_n++;
            continue;
        }
        if (gcl_is_member(&p->header) || !gcl_can_join(&p->header))
            continue;
        rt->gcl.seed[rt->gcl.seed_n].way = e & 7;
        rt->gcl.seed[rt->gcl.seed_n].near = 0;
        gcl_join(rt, &p->header, rt->gcl.seed_n++);
        many--;
    }
    return some;
}

/* Finds the members, breadth first from many suspects at a time, and writes down what they hold. */
static no_inline void gcl_gather(JSRuntime *rt)
{
    uint32_t i = 0, k;

    for (;;) {
        if (rt->gcl.n - i < 64)
            gcl_take(rt, 32);
        if (i == rt->gcl.n) {
            gcl_refs_rest(rt);                  /* which may bring more */
            if (i == rt->gcl.n && !gcl_take(rt, 32))
                break;
            continue;
        }
        rt->gcl.at = i;
        rt->gcl.m[i].first = GCL_NONE;
        if (unlikely(!gcl_is_small(rt->gcl.m[i].p)))
            rt->gcl.out[i] += GCL_HELD;         /* the search of the whole heap may find it */
        else if (!mark_children_as(rt, rt->gcl.m[i].p, gcl_ref, false))
            mark_children(rt, rt->gcl.m[i].p, gcl_ref);
        i++;
    }
    /* one that holds nothing begins where the next one does */
    rt->gcl.m[rt->gcl.n].first = rt->gcl.to_n;
    for (i = rt->gcl.n; i-- != 0;)
        if (rt->gcl.m[i].first == GCL_NONE)
            rt->gcl.m[i].first = rt->gcl.m[i + 1].first;
    for (k = 0; k < rt->gcl.wait_n; k++) {
        JSGCObjectHeader *p = rt->gcl.wait[k].p;

        if (gcl_is_member(p)) {
            uint32_t to = JS_REF_COUNT(p) & (GCL_MEMBER - 1);

            rt->gcl.to[rt->gcl.wait[k].i] = to;
            rt->gcl.out[to]--;
        }
    }
}

/* `out` becomes other than 0 for all that live: what is held from outside, and what that reaches. */
static no_inline void gcl_spread(JSRuntime *rt)
{
    uint32_t i, k, sp = 0;

    for (i = 0; i < rt->gcl.n; i++)
        if (rt->gcl.out[i] != 0)
            rt->gcl.stk[sp++] = i;
    while (sp != 0) {
        i = rt->gcl.stk[--sp];
        for (k = rt->gcl.m[i].first; k < rt->gcl.m[i + 1].first; k++) {
            uint32_t to = rt->gcl.to[k];

            if (to != GCL_NONE && rt->gcl.out[to] == 0) {
                rt->gcl.out[to] = 1;
                rt->gcl.stk[sp++] = to;
            }
        }
    }
}

static no_inline void gcl_search(JSRuntime *rt)
{
    GC_TRACE(rt, GT_YOUNG);
    uint64_t t = js_cycles();
    uint32_t i, dead = 0, old = 0, limit = rt->gcl.limit;

    if (!gcl_room(rt, limit + GCL_MORE))
        return;
    rt->gcl.n = rt->gcl.seed_n = rt->gcl.to_n = rt->gcl.wait_n = rt->gcl.ref_n = 0;
    rt->gcl.failed = false;
    memset(rt->gcl.ref, 0, GCL_REFS * sizeof(*rt->gcl.ref));
    gcl_gather(rt);
    GC_TRACE_LOOKED(rt->gcl.n);
    if (likely(!rt->gcl.failed)) {
        gcl_spread(rt);
        gcl_judge(rt);
    }
    init_list_head(&rt->tmp_obj_list);
    for (i = 0; i < rt->gcl.n; i++) {
        JSGCObjectHeader *p = rt->gcl.m[i].p;

        if (i + 12 < rt->gcl.n)
            __builtin_prefetch(js_rc(rt->gcl.m[i + 12].p), 1);
        JS_REF_COUNT(p) = rt->gcl.m[i].rc;
        if (rt->gcl.out[i] != 0 || unlikely(rt->gcl.failed))
            continue;
        dead++;
        JS_GC_MARK(p) = 1;
        if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT) {
            ((JSObject *)p)->gc_cut = 0;
            old += rt->gcp.phase > GCP_ENROL && ((JSObject *)p)->gc_old;    /* it was there when the search of the whole heap began */
        }
        list_del(&p->link);
        list_add_tail(&p->link, &rt->tmp_obj_list);
    }
    if (dead != 0) {
        size_t had = gcp_outside(rt);

        gcl_free(rt);
        rt->gcp.gone += old;
        rt->gcp.out_freed += (size_t)((double)(had - min_int64(had, gcp_outside(rt))) * old / dead);
    }
    for (i = 0; i < rt->gcl.seed_n; i++) {
        rt->gcl.st_seeds++;
        rt->gcl.st_cut += rt->gcl.seed[i].near >= (uint32_t)gcl_near_max;
    }
    rt->gcl.st_n++;
    rt->gcl.st_members += rt->gcl.n;
    rt->gcl.st_dead += dead;
    rt->gcl.seen += rt->gcl.n;
    rt->gcl.found += dead;
    t = js_cycles() - t;
    /* half a piece is for the next search */
    if (rt->gcl.n >= limit || t > rt->gcp.slice) {
        uint64_t k = (uint64_t)(rt->gcl.n < 500 ? 500 : rt->gcl.n) * (rt->gcp.slice / 2) / (t + 1);

        rt->gcl.limit = k < limit / 2 ? limit / 2 : k > limit * 2 ? limit * 2 : (uint32_t)k;
        if (rt->gcl.limit < 1000)
            rt->gcl.limit = 1000;
        if (rt->gcl.limit > 200000)
            rt->gcl.limit = 200000;
    }
}

static void gcl_stats(JSRuntime *rt)
{
    int i;
    for (i = 0; i < GCL_WAYS; i++)
        fprintf(stderr, "gc way %d: %" PRIu64 " of %" PRIu64 " were garbage, passed over %u of each\n", i, rt->gcl.st_way[i][1], rt->gcl.st_way[i][0], rt->gcl.way[i].skip);
    fprintf(stderr, "gc local: suspects %" PRIu64 " searches %" PRIu64 " seeds %" PRIu64 " members %" PRIu64 " garbage %" PRIu64 " whole-heap searches %" PRIu64
            " cut %" PRIu64 " shells %" PRIu64 " most in use %zu; now noticing %d suspects %u later %u limit %u phase %d busy %d\n", rt->gcl.st_sus, rt->gcl.st_n, rt->gcl.st_seeds, rt->gcl.st_members, rt->gcl.st_dead, rt->gcl.st_full, rt->gcl.st_cut, rt->gcl.st_shells, rt->gcl.st_peak,
            rt->gcl.notes, rt->gcl.sus_n, rt->gcl.later_n, rt->gcl.limit, rt->gcp.phase, gcp_busy(rt));
}

int JS_SetGCLocal(JSRuntime *rt, bool on)
{
    if (on && !rt->gcp.on)
        return -1;
    if (on && !rt->gcl.on) {
        rt->gcl.limit = 4000;
        if (js_env("QJS_GC_NEAR"))
            gcl_near_max = atoi(js_env("QJS_GC_NEAR"));
        if (js_env("QJS_GC_HUB"))
            gcl_hub = atoi(js_env("QJS_GC_HUB"));
    }
    rt->gcl.on = on;
    js_gc_near_limit(rt, rt->malloc_state.malloc_size);
    rt->gcl.fixed = js_env("QJS_GC_NOTES") != NULL;
    rt->gcl.notes = on && (!rt->gcl.fixed || atoi(js_env("QJS_GC_NOTES")) != 0);
    if (js_env("QJS_GC_GROW"))
        gcp_grow = atoi(js_env("QJS_GC_GROW"));
    if (js_env("QJS_GC_FLOOR"))
        gcp_floor = atoi(js_env("QJS_GC_FLOOR"));
    if (js_env("QJS_GC_BOUND"))
        gcp_bound = atoi(js_env("QJS_GC_BOUND"));
    if (js_env("QJS_GC_SHARE") && atoi(js_env("QJS_GC_SHARE")) > 0)
        gcp_share = atoi(js_env("QJS_GC_SHARE"));
    if (js_env("QJS_GC_LGROW"))
        gcl_lgrow = atoi(js_env("QJS_GC_LGROW"));
    if (js_env("QJS_GC_LFLOOR"))
        gcl_lfloor = atoi(js_env("QJS_GC_LFLOOR"));
    if (js_env("QJS_GC_WPCT"))
        gcl_wake_pct = atoi(js_env("QJS_GC_WPCT"));
    if (js_env("QJS_GC_WMB"))
        gcl_wake_mb = atoi(js_env("QJS_GC_WMB"));
    if (js_env("QJS_GC_START"))
        gcl_start = atoi(js_env("QJS_GC_START"));
    if (!rt->gcl.fixed && gcl_start == 0 && gcp_check_on <= 0)
        rt->gcl.notes = false;
    if (js_env("QJS_GC_IDLE"))
        gcp_idle_max = atoi(js_env("QJS_GC_IDLE"));
    if (js_env("QJS_GC_RUSH"))
        gcp_rush = atoi(js_env("QJS_GC_RUSH"));
    if (!on) {
        gcp_finish(rt);
        gcl_forget(rt);
    }
    return 0;
}
