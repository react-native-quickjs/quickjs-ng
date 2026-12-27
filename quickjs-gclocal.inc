/* Garbage in cycles is looked for where it can be, not in the whole heap (JS_SetGCLocal, with JS_SetGCPieces).

   An object becomes garbage when the last reference from outside its cycle goes. A counted one is seen when it goes (gcl_drop). Registers and the nursery
   count nothing: what a register names when the registers are released after a stop is a suspect again and again, and so is a parked object that
   turns out to have a reference. So everything that can have become garbage is, or is reached from, a suspect.
   One search takes some suspects and what is near them, up to a limit that fits into a piece, and does a trial deletion among these members alone: the
   references members hold on one another are taken out of the counts, and what still has one is held from outside and lives, with all it reaches.
   This is right for any set of members, for what is no member counts as a holder. It is one stop, so the program changes nothing meanwhile.
   Garbage that does not fit into the limit is left for the search of the whole heap (quickjs-gcpiece.inc).
   In a reconcile only: the nursery is empty, the registers are pinned and what was parked is freed, so counts are exact.
   During a search two high bits of the count say member and live. The search of the whole heap may be open meanwhile: what is in its table is no
   member here, and holds from outside. */
#define GCL_MEMBER (1 << 30)
#define GCL_LIVE   (1 << 29)
static int gcl_near_max = 24;   /* how far a search goes from one suspect, in objects (QJS_GC_NEAR) */
static int gcl_hub = 8;         /* what has more references than this is hardly part of a small piece of garbage, and leads everywhere (QJS_GC_HUB) */
#define GCL_WHERE_BITS 15

#define GCL_BIG 200             /* a container that holds more is never a member: looking through it would take too long */

static bool gcl_fits(const JSGCObjectHeader *gp)
{
    const JSObject *p = (const JSObject *)gp;

    switch (JS_GC_TYPE(gp)) {
    case JS_GC_OBJ_TYPE_VAR_REF:
    case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
        return true;
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        if (p->shape == NULL || p->shape->prop_count > GCL_BIG)
            return false;
        switch (p->class_id) {
        case JS_CLASS_C_FUNCTION:
        case JS_CLASS_FINALIZATION_REGISTRY:        /* may have any number of entries */
            return false;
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
    default:
        return false;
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

static bool gcl_room(JSRuntime *rt, uint32_t need)
{
    JSGCObjectHeader **t;

    if (need <= rt->gcl.cap)
        return true;
    t = __builtin_realloc(rt->gcl.set, need * sizeof(*t));
    if (t == NULL)
        return false;
    rt->gcl.set = t;
    t = __builtin_realloc(rt->gcl.stk, need * sizeof(*t));
    if (t == NULL)
        return false;
    rt->gcl.stk = t;
    {
        uintptr_t *u = __builtin_realloc(rt->gcl.seed, need * sizeof(*u));

        if (u == NULL)
            return false;
        rt->gcl.seed = u;
    }
    {
        uint32_t *u = __builtin_realloc(rt->gcl.seed_at, need * sizeof(*u));

        if (u == NULL)
            return false;
        rt->gcl.seed_at = u;
    }
    rt->gcl.cap = need;
    return true;
}

static inline bool gcl_is_member(const JSGCObjectHeader *p) { return JS_REF_COUNT(p) >= GCL_MEMBER; }

static void gcl_member(JSRuntime *rt, JSGCObjectHeader *p)
{
    if (gcl_is_member(p) || rt->gcl.n >= rt->gcl.limit || JS_REF_COUNT(p) <= 0 || JS_GC_MARK(p) || JS_GC_ENROLLED(p) || !gcl_fits(p))
        return;
    JS_REF_COUNT(p) |= GCL_MEMBER;
    rt->gcl.set[rt->gcl.n++] = p;
}
static void gcl_near(JSRuntime *rt, JSGCObjectHeader *p)
{
    if (JS_REF_COUNT(p) <= gcl_hub)
        gcl_member(rt, p);
}
static void gcl_edge_out(JSRuntime *rt, JSGCObjectHeader *p)
{
    if (gcl_is_member(p))
        JS_REF_COUNT(p)--;
}
static void gcl_live(JSRuntime *rt, JSGCObjectHeader *p)
{
    if (!(JS_REF_COUNT(p) & GCL_LIVE)) {
        JS_REF_COUNT(p) |= GCL_LIVE;
        rt->gcl.stk[rt->gcl.sp++] = p;
    }
}
static void gcl_edge_live(JSRuntime *rt, JSGCObjectHeader *p)
{
    if (!gcl_is_member(p))
        return;
    JS_REF_COUNT(p)++;
    gcl_live(rt, p);
}
static void gcl_edge_back(JSRuntime *rt, JSGCObjectHeader *p)
{
    if (gcl_is_member(p))
        JS_REF_COUNT(p)++;
}
#define GCL_EACH(rt, p, f) do { if (!mark_children_fast(rt, p, f)) mark_children(rt, p, f); } while (0)

/* Frees the garbage on tmp_obj_list, as gc_free_cycles does. What it held that is no garbage of this search and has no reference left is parked or put
   aside for a later piece (js_free_value_rt_slow). */
static void gcl_free(JSRuntime *rt)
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

/* The counts of what `p`, a suspect whose turn comes soon, holds are on their way into the cache. */
static void gcl_ahead(const JSObject *p)
{
    int i, n = p->shape->prop_count;

    for (i = 0; i < n && i < 6; i++)
        if (JS_VALUE_GET_TAG(p->prop[i].u.value) == JS_TAG_OBJECT)
            __builtin_prefetch(js_rc(JS_VALUE_GET_PTR(p->prop[i].u.value)), 1);
}

/* What the search saw for each way of noticing suspects: of a way that brings little garbage for the objects looked at, fewer and fewer are looked at. */
static void gcl_judge(JSRuntime *rt)
{
    uint32_t i, j;

    for (i = 0; i < rt->gcl.seed_n; i++) {
        uint32_t end = i + 1 < rt->gcl.seed_n ? rt->gcl.seed_at[i + 1] : rt->gcl.n, dead = 0;
        int way = rt->gcl.seed[i] & 7;

        for (j = rt->gcl.seed_at[i]; j < end; j++)
            dead += !(JS_REF_COUNT(rt->gcl.set[j]) & GCL_LIVE);
        rt->gcl.way[way].seeds += end - rt->gcl.seed_at[i];
        rt->gcl.way[way].dead += dead;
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
        rt->gcl.notes = false;
        rt->gcl.slept = rt->malloc_state.malloc_size;
        rt->gcl.rest = rt->gcl.nap;
        rt->gcl.nap = rt->gcl.nap < 8 ? rt->gcl.nap * 2 + 1 : 15;
        gcl_forget(rt);
        return;
    }
    if (rt->gcl.seen >= 300000) {
        rt->gcl.nap = 0;
        rt->gcl.seen = rt->gcl.found = 0;
    }
}

static void gcl_search(JSRuntime *rt)
{
    GC_TRACE(rt, GT_YOUNG);
    uint64_t t = js_cycles();
    uint32_t i, dead = 0, limit = rt->gcl.limit;

    if (!gcl_room(rt, limit + gcl_near_max))
        return;
    rt->gcl.n = rt->gcl.sp = rt->gcl.seed_n = 0;
    while (rt->gcl.sus_n > rt->gcl.later_n && rt->gcl.n + gcl_near_max <= rt->gcl.cap) {
        JSObject *p;
        uint32_t from = rt->gcl.n;

        uintptr_t e = rt->gcl.sus[rt->gcl.sus_n - 1];

        if (rt->gcl.sus_n > 12) {
            JSObject *a = GCL_OBJ(rt->gcl.sus[rt->gcl.sus_n - 12]), *b = GCL_OBJ(rt->gcl.sus[rt->gcl.sus_n - 6]);

            if (a != NULL) {
                __builtin_prefetch(js_rc(a), 1);
                __builtin_prefetch((uint8_t *)a + 56);
            }
            if (b != NULL && b->shape != NULL)
                gcl_ahead(b);
        }
        p = gcl_next(rt);
        if (p == NULL || JS_GC_IN_ZCT(p))
            continue;
        if (JS_GC_ENROLLED(p) || JS_GC_MARK(p)) {   /* the search of the whole heap has it: its turn comes when that is over */
            p->gc_young = 1;
            rt->gcl.sus[rt->gcl.sus_n] = rt->gcl.sus[rt->gcl.later_n];
            rt->gcl.sus[rt->gcl.later_n++] = e;
            rt->gcl.sus_n++;
            continue;
        }
        if (rt->gcl.seed_n < rt->gcl.cap && !gcl_is_member(&p->header))
            rt->gcl.seed_at[rt->gcl.seed_n] = from, rt->gcl.seed[rt->gcl.seed_n++] = e;
        rt->gcl.limit = from + gcl_near_max;
        gcl_member(rt, &p->header);
        rt->gcl.st_seeds += rt->gcl.n - from;
        for (i = from; i < rt->gcl.n && rt->gcl.n < rt->gcl.limit; i++)
            GCL_EACH(rt, rt->gcl.set[i], gcl_near);
        rt->gcl.st_cut += rt->gcl.n == rt->gcl.limit;
        if (rt->gcl.n >= limit)
            break;
    }
    rt->gcl.limit = limit;
    GC_TRACE_LOOKED(rt->gcl.n);
    for (i = 0; i < rt->gcl.n; i++) {
        if (i + 6 < rt->gcl.n)
            __builtin_prefetch(rt->gcl.set[i + 6]);
        GCL_EACH(rt, rt->gcl.set[i], gcl_edge_out);
    }
    for (i = 0; i < rt->gcl.n; i++) {
        JSGCObjectHeader *p = rt->gcl.set[i];

        if ((JS_REF_COUNT(p) & (GCL_LIVE - 1)) != 0)
            gcl_live(rt, p);
    }
    while (rt->gcl.sp != 0) {
        JSGCObjectHeader *p = rt->gcl.stk[--rt->gcl.sp];

        GCL_EACH(rt, p, gcl_edge_live);
    }
    gcl_judge(rt);
    for (i = 0; i < rt->gcl.n; i++) {
        JSGCObjectHeader *p = rt->gcl.set[i];

        if (!(JS_REF_COUNT(p) & GCL_LIVE)) {
            GCL_EACH(rt, p, gcl_edge_back);
            rt->gcl.stk[dead++] = p;
        }
    }
    init_list_head(&rt->tmp_obj_list);
    for (i = 0; i < rt->gcl.n; i++) {
        JSGCObjectHeader *p = rt->gcl.set[i];
        bool live = (JS_REF_COUNT(p) & GCL_LIVE) != 0;

        JS_REF_COUNT(p) &= GCL_LIVE - 1;
        list_del(&p->link);
        if (live) {
            list_add(&p->link, &rt->gc_obj_list);
            continue;
        }
        JS_GC_MARK(p) = 1;
        if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT)
            ((JSObject *)p)->gc_cut = 0;
        list_add_tail(&p->link, &rt->tmp_obj_list);
    }
    if (dead != 0)
        gcl_free(rt);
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
    rt->gcl.fixed = js_env("QJS_GC_NOTES") != NULL;
    rt->gcl.notes = on && (!rt->gcl.fixed || atoi(js_env("QJS_GC_NOTES")) != 0);
    if (js_env("QJS_GC_GROW"))
        gcp_grow = atoi(js_env("QJS_GC_GROW"));
    if (!on) {
        gcp_finish(rt);
        gcl_forget(rt);
    }
    return 0;
}
