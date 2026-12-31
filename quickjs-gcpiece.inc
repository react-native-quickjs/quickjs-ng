/* Memory work in pieces (JS_SetGCPieces), so that the program never stops for long.

   Counted garbage: a reconcile that has used its time leaves the rest of what it proved dead on a list, and pieces at polls free it (gcp_dead_free).

   Garbage in cycles is mostly found by age, among what became old together (quickjs-gcage.inc). What is left is found by a search of the whole heap, the trial
   deletion of gc_decref cut into pieces while the program runs:
   1. ENROL: object by object the heap is entered in a table, with the object's count, and the count in the object becomes 0. The object's list links are
      free then and say where in the table it is.
   2. EDGES: for each member of the table, what it holds is taken out of the table's counts of the members it names.
   3. T0, a reconcile, with the registers pinned.
   4. SCAN: a member whose table count is not used up is held from outside, one whose own count is not 0 was used: it is live, and what it reaches. It is
      repeated until it finds nothing, the last time in one stop.
   5. RESTORE and FREE: what is left is garbage and gets freed.
   A host reads its weak cells (quickjs-embed.h) from memory, so nobody notices when it takes an object that the scan has passed, and what it takes from that
   object may be named by a register or by the nursery alone. So when a cell names anything that the scan has found to be dead, there is a second reconcile
   (LAST): with the registers pinned and the nursery empty every reference is counted, one more pass in the same stop decides, and before the program goes on
   the cells of the dead are cleared.
   A count that changes shows. One less is a count of 0 or -1, which goes to a slow function everywhere; that finds the member's mark (JS_GC_ENROLLED) and
   takes the object out of the table, as live (gcp_touch). One more stays to be seen in step 4, and taking it back is one less. An edge between members
   changes only with a count of its old or its new target, so members nobody touched have at T0 the edges they were read with: the pieces prove as much as one
   stop at T0 would. What was garbage at T0 stays garbage, and the rest may take its time.
   Whoever moves a reference out of an object without counting has to take the object out of the table first (gcp_leave).
   Every reference that is given up has to be counted at once. If a list kept some to be counted later, SCAN could end with a member taken for dead that one
   of them still belongs to.
   A shape can be found again by its hash and an object through a weak reference: gcp_gone says that it is too late for that. */

/* All of `from` goes to the end of `to`. */
static inline void list_splice_tail_init(struct list_head *from, struct list_head *to)
{
    if (list_empty(from))
        return;
    from->next->prev = to->prev;
    to->prev->next = from->next;
    from->prev->next = to;
    to->prev = from->prev;
    init_list_head(from);
}

typedef struct GCMember { JSGCObjectHeader *p; int32_t rc, ext; } GCMember;
#define GCP_SEG_BITS 14

static inline GCMember *gcp_member(JSRuntime *rt, uint32_t i) { return &rt->gcp.seg[i >> GCP_SEG_BITS][i & ((1u << GCP_SEG_BITS) - 1)]; }
static inline uint32_t gcp_index(const JSGCObjectHeader *p) { return (uint32_t)(uintptr_t)p->link.next; }


/* The member is live: it has its count again, and one more until what it holds has been looked at (gcp_reach_one). Until then it waits in a chain through
   the table, marked, and is on no list. */
static no_inline void gcp_touch(JSRuntime *rt, JSGCObjectHeader *p)
{
    uint32_t i;
    GCMember *m;

    i = gcp_index(p);
    m = gcp_member(rt, i);
    assert(m->p == p && rt->gcp.phase != GCP_IDLE);
    if (unlikely(rt->gcp.phase >= GCP_RESTORE)) {
        /* It is dead, and given up by a weak map that lives, and goes before the key does to which the value belongs. */
        m->rc += JS_REF_COUNT(p);
        JS_REF_COUNT(p) = 0;
        return;
    }
    JS_REF_COUNT(p) += m->rc + 1;
    JS_GC_ENROLLED(p) = 0;
    JS_GC_MARK(p) = 1;
    m->rc = (int32_t)rt->gcp.pending;
    rt->gcp.pending = i + 1;
    rt->gcp.found++;
}

#if QJS_ENV_VARS || defined(QJS_GC_STRESS)
/* The shapes that are on no list while the search is under way (y_all_shapes). From GCP_RESTORE on, what is left in the table is garbage, and no cell may have it. */
static size_t gcp_table_shapes(JSRuntime *rt, uintptr_t *all, size_t n)
{
    uint32_t i;

    if (rt->gcp.phase == GCP_IDLE || rt->gcp.phase >= GCP_RESTORE)
        return n;
    for (i = 0; i < rt->gcp.n; i++) {
        JSGCObjectHeader *p = gcp_member(rt, i)->p;

        if (p == NULL || JS_GC_TYPE(p) != JS_GC_OBJ_TYPE_SHAPE)
            continue;
        if (all != NULL)
            all[n] = (uintptr_t)p;
        n++;
    }
    return n;
}
#endif

static no_inline bool gcp_gone_slow(JSRuntime *rt, const void *p)
{
    if ((rt->gcp.phase == GCP_SCAN || rt->gcp.phase == GCP_LAST) && JS_GC_ENROLLED(p))
        gcp_touch(rt, (JSGCObjectHeader *)p);       /* the scan may have passed it already */
    return rt->gcp.phase >= GCP_RESTORE && (JS_GC_ENROLLED(p) || JS_GC_MARK(p));
}

/* The target of a reference is in memory that is cold, and so is its place in the table, which only the target knows. So both are asked for ahead: a
   reference is looked at when 32 more have been found, or at the end of the step (gcp_flush). Returns that one, or NULL. */
static inline JSGCObjectHeader *gcp_ahead(JSRuntime *rt, JSGCObjectHeader *c)
{
    uint32_t n = rt->gcp.ahead_n++;
    JSGCObjectHeader *a = rt->gcp.ahead[(n + 16) & 31], *old = rt->gcp.ahead[n & 31];

    __builtin_prefetch(js_rc(c), 1);
    rt->gcp.ahead[n & 31] = c;
    if (a != NULL && JS_GC_ENROLLED(a))
        __builtin_prefetch(gcp_member(rt, gcp_index(a)), 1);
    return old;
}

static inline void gcp_reach_now(JSRuntime *rt, JSGCObjectHeader *c)
{
    if (JS_GC_ENROLLED(c))
        gcp_touch(rt, c);
}

static inline void gcp_edge_now(JSRuntime *rt, JSGCObjectHeader *c)
{
    if (JS_GC_ENROLLED(c))
        gcp_member(rt, gcp_index(c))->ext--;
}

/* Before the program goes on, before anything is freed, and when the search turns from one kind of reference to the other. */
static void gcp_flush(JSRuntime *rt, bool edges)
{
    int i;

    if (rt->gcp.ahead_n == 0)
        return;
    rt->gcp.ahead_n = 0;
    for (i = 0; i < 32; i++) {
        JSGCObjectHeader *c = rt->gcp.ahead[i];

        if (c == NULL)
            continue;
        rt->gcp.ahead[i] = NULL;
        if (edges)
            gcp_edge_now(rt, c);
        else
            gcp_reach_now(rt, c);
    }
}

static void gcp_reach(JSRuntime *rt, JSGCObjectHeader *c)
{
    c = gcp_ahead(rt, c);
    if (c != NULL)
        gcp_reach_now(rt, c);
}

/* Give a count of `p` back, whatever `p` is. */
static void gcp_unhold(JSRuntime *rt, JSGCObjectHeader *p)
{
    if (JS_REF_COUNT(p) > 1) {
        JS_REF_COUNT(p)--;
        return;
    }
    gcp_flush(rt, false);
    switch (JS_GC_TYPE(p)) {
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, p));
        break;
    case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE:
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, p));
        break;
    case JS_GC_OBJ_TYPE_SHAPE:
        js_free_shape(rt, (JSShape *)p);
        break;
    case JS_GC_OBJ_NONE:                        /* the variable of a function that still runs: on no list, and so without a type, until the function returns */
        assert(!((JSVarRef *)p)->is_detached);
        /* fall through */
    case JS_GC_OBJ_TYPE_VAR_REF:
        free_var_ref(rt, (JSVarRef *)p);
        break;
    case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
        js_async_function_free(rt, (JSAsyncFunctionData *)p);
        break;
    default:
        abort();
    }
}

/* `p` may be named by something in the nursery that counts nothing: it keeps a count until the next reconcile. */
static void gcp_later(JSRuntime *rt, JSGCObjectHeader *p)
{
    JS_REF_COUNT(p)++;
    if (unlikely(rt->gcp.hold_n == rt->gcp.hold_cap)) {
        uint32_t cap = rt->gcp.hold_cap ? rt->gcp.hold_cap * 2 : 1024;
        JSGCObjectHeader **t = js_table_realloc(rt, rt->gcp.hold, cap * sizeof(*t));

        if (t == NULL)
            return;                 /* no memory: it stays */
        rt->gcp.hold = t;
        rt->gcp.hold_cap = cap;
    }
    rt->gcp.hold[rt->gcp.hold_n++] = p;
}
/* In a reconcile, the nursery empty and the registers pinned. */
static void gcp_late_free(JSRuntime *rt)
{
    while (rt->gcp.hold_n != 0)
        gcp_unhold(rt, rt->gcp.hold[--rt->gcp.hold_n]);
}

/* `p`, which waited, is on the list of objects again. */
static void gcp_back(JSRuntime *rt, JSGCObjectHeader *p)
{
    gcp_member(rt, gcp_index(p))->p = NULL;
    rt->gcp.lived++;
    JS_GC_MARK(p) = 0;
    if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT)
        ((JSObject *)p)->gc_old = 1;
    /* at the head: the tail is where gc_young looks for new objects */
    list_add(&p->link, gco_old_list(rt));
    gcp_unhold(rt, p);
}

static void gcp_reach_all(JSRuntime *rt, JSGCObjectHeader *p)
{
    if (!mark_children_fast(rt, p, gcp_reach))
        mark_children(rt, p, gcp_reach);
}

#define GCP_PART 4000           /* elements of a large array that are looked at in one step */

static bool gcp_is_big(const JSGCObjectHeader *gp)
{
    const JSObject *p = (const JSObject *)gp;

    return JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_JS_OBJECT && p->class_id == JS_CLASS_ARRAY && p->fast_array && JS_ARR_GENERIC(p) && !p->has_weak_ref &&
           js_array_held(p) > GCP_PART;
}

/* The array at `i` in the table is looked at in portions: its shape and its properties now, its elements in the next steps. The program may use it
   meanwhile. What it stores or drops is counted, and so is live; before elements change places uncounted, gcp_reorder ends this. */
static void gcp_big_begin(JSRuntime *rt, uint32_t i, JSObject *p, bool edges, JS_MarkFunc *f)
{
    JSShape *sh = p->shape;
    JSShapeProperty *pr = get_shape_prop(sh);
    int k;

    f(rt, &sh->header);
    for (k = 0; k < sh->prop_count; k++, pr++) {
        if (pr->atom == JS_ATOM_NULL)
            continue;
        if (pr->flags & JS_PROP_TMASK)
            mark_prop_special(rt, &p->prop[k], pr, f);
        else
            JS_MarkValue(rt, p->prop[k].u.value, f);
    }
    rt->gcp.big_i = i + 1;
    rt->gcp.big_k = 0;
    rt->gcp.big_edges = edges;
}

static void gcp_edge_out(JSRuntime *rt, JSGCObjectHeader *c);

static void gcp_big_next(JSRuntime *rt)
{
    JSObject *p = (JSObject *)gcp_member(rt, rt->gcp.big_i - 1)->p;
    JS_MarkFunc *f = rt->gcp.big_edges ? gcp_edge_out : gcp_reach;
    uint32_t n, k = rt->gcp.big_k, end;
    JSValue *e;

    if (p == NULL || (rt->gcp.big_edges && !JS_GC_ENROLLED(p))) {       /* it was used: it is live, and all it holds is looked at for that */
        rt->gcp.big_i = 0;
        return;
    }
    if (!p->fast_array || !JS_ARR_GENERIC(p)) {     /* frozen meanwhile, or of another kind: it is live, and looked at in one go */
        rt->gcp.big_i = 0;
        gcp_leave(rt, p);
        return;
    }
    n = js_array_held(p);
    end = n > k && n - k > GCP_PART ? k + GCP_PART : n;
    for (e = JS_ARR_VALS(p); k < end; k++) {
        if (k + 8 < end && JS_VALUE_HAS_REF_COUNT(e[k + 8]))
            __builtin_prefetch(js_rc(JS_VALUE_GET_PTR(e[k + 8])), 1);
        JS_MarkValue(rt, e[k], f);
    }
    rt->gcp.big_k = k;
    if (k < n)
        return;
    rt->gcp.big_i = 0;
    if (!rt->gcp.big_edges)
        gcp_back(rt, &p->header);
}

static void gcp_reach_one(JSRuntime *rt)
{
    GCMember *m = gcp_member(rt, rt->gcp.pending - 1);
    JSGCObjectHeader *p = m->p;

    rt->gcp.pending = (uint32_t)m->rc;
    if (p == NULL)
        return;
    if (unlikely(gcp_is_big(p))) {
        gcp_big_begin(rt, gcp_index(p), (JSObject *)p, false, gcp_reach);
        return;
    }
    gcp_reach_all(rt, p);
    gcp_back(rt, p);
}

/* `p` is on the list of objects again if it was in the table, live, with its count: for code that takes it off that list, moves it, or moves what it holds. */
static no_inline void gcp_leave(JSRuntime *rt, void *obj)
{
    JSGCObjectHeader *p = obj;

    if (rt->gcp.phase == GCP_IDLE || rt->gcp.phase >= GCP_RESTORE)
        return;
    if (JS_GC_ENROLLED(p))
        gcp_touch(rt, p);
    else if (!JS_GC_MARK(p))
        return;
    gcp_reach_all(rt, p);
    gcp_flush(rt, false);
    gcp_back(rt, p);
}

static no_inline void gcp_big_leave(JSRuntime *rt, void *p)
{
    if (gcp_member(rt, rt->gcp.big_i - 1)->p == p)
        gcp_leave(rt, p);
}

static void gcp_edge_out(JSRuntime *rt, JSGCObjectHeader *c)
{
    c = gcp_ahead(rt, c);
    if (c != NULL)
        gcp_edge_now(rt, c);
}

/* Whether the search for garbage in cycles can run in pieces here: not once WebAssembly has made a struct or an array. Its code may name an object that it read from one of those without counting it, and only a collection in one stop looks for that (js_wasm_gc_pin).
   Nor while the host says when a collection may run (JS_SetGCDeferred): what it calls for is a whole one, and so is the one at its limit. */
static bool gcp_able(JSRuntime *rt)
{
    if (rt->gc_deferred)
        return false;
#if JS_WASM_OBJS
    if (js_wasm_has_objs(rt))
        return false;
#endif
    return rt->gcp.on;
}

/* A round is over: a search or a walk, and the freeing of what it found; `now` is in use, of which `alive` lives, and `before` was when it began. A program
   that makes garbage in cycles faster than it is found and freed uses more and more memory. That is let be for long, for the stop that ends it is long as well:
   only when three rounds in a row left more than there was before, and that is eight times what lives, all is collected in one stop, at the end of the next
   reconcile. Near a memory limit js_gc_last_chance does that at once. */
static void gcp_keeps_up(JSRuntime *rt, size_t before, size_t now, size_t alive)
{
    if (now <= before || now < (size_t)64 << 20 || now / 8 < alive) {
        rt->gcp.behind = 0;
        return;
    }
    if (++rt->gcp.behind < 3)
        return;
    rt->gcp.behind = 0;
    rt->gcp.in_one++;
    rt->gc_last = true;
}

/* Whether the nursery has never given out anything: there is none, or what is young is not made in it here. */
static inline bool gcp_no_young(const JSRuntime *rt) { return unlikely(rt->nursery == NULL || rt->nursery->cnt[13] == 0); }
/* How much the program has made: the chunks that the nursery has taken in all, and as long as there are none, by how many the heap has grown since it was smallest. */
static inline uint64_t gcp_made(JSRuntime *rt)
{
    size_t size = rt->malloc_state.malloc_size;

    if (!gcp_no_young(rt))
        return rt->gcp.grown + rt->nursery->cnt[13];
    return rt->gcp.grown + (size > rt->gcp.looked ? (size - rt->gcp.looked) / y_chunk_sz : 0);
}
/* Before and after things are freed: that is not to hide what was made until then, nor what is made from then on. */
static inline void gcp_made_note(JSRuntime *rt)
{
    size_t size = rt->malloc_state.malloc_size, n;

    if (!gcp_no_young(rt))
        return;
    if (size < rt->gcp.looked) {
        rt->gcp.looked = size;
    } else {
        n = (size - rt->gcp.looked) / y_chunk_sz;
        rt->gcp.grown += n;
        rt->gcp.looked += n * y_chunk_sz;
    }
}

/* Whether the program has waited for the user for half a second, and still does as far as is known. */
static inline bool gcp_resting(JSRuntime *rt) { return rt->gcp.rests && gcp_made(rt) == rt->gcp.made; }

/* A search of the whole heap begins, and is over. What dies after it began is not found: only one that begins while the program rests can find all there is. */
static void gcp_began(JSRuntime *rt)
{
    rt->gcp.made1 = gcp_resting(rt) ? gcp_made(rt) : rt->gcp.made0;
    rt->gcp.began_t = js_cycles();
    rt->gcp.began_ns = js__hrtime_ns();
    rt->gcp.spent0 = rt->gcp.spent;
}
static void gcp_ended(JSRuntime *rt)
{
    rt->gcp.made0 = rt->gcp.made1;
    rt->gcp.took = js_cycles() - rt->gcp.began_t;
#if QJS_EMBED
    js_embed_collected(rt, true, rt->gcp.began_ns, rt->gcp.spent - rt->gcp.spent0);
#endif
}

/* What is in use outside of the nursery's chunks. */
static size_t gcp_outside(JSRuntime *rt)
{
    size_t size = rt->malloc_state.malloc_size, chunks = rt->nursery != NULL ? (size_t)(rt->nursery->owned - rt->nursery->pool_n) * y_chunk_sz : 0;

    return size > chunks ? size - chunks : 0;
}
/* How much of the chunks lives, when the table has been gone through. A chunk is given back only when all in it is dead, so what is freed there does not show in
   what is in use: the share of the members that live says it. Outside of the chunks a few large blocks can have most of the memory, and there it is what was
   freed that counts. Members that died by their count are taken to live. */
static size_t gcp_alive(JSRuntime *rt)
{
    uint32_t n = rt->gcp.n;

    return n != 0 ? (size_t)((double)(rt->gcp.heap0 - min_int64(rt->gcp.heap0, rt->gcp.out0)) * min_uint32(rt->gcp.lived, n) / n) : 0;
}

#define GCP_FLOOR ((size_t)(gcp_small ? 1 : 8) << 20)     /* the heap has to be so many bytes larger, at least, for a search */
#define GCO_RARE  4         /* so many times the size of the heap is made between two searches of it at most, and up to 16 times that when they find little */

/* A large structure that was old when the program let go of it is found by a search of the whole heap alone, and the heap need not grow for that: it is searched as
   well when many times its size was made since the last time, wherever that died. */
static bool gcp_seldom(JSRuntime *rt)
{
    return rt->gco.made + rt->gco.taken - rt->gco.whole >= (uint64_t)rt->gco.rare * (js_old_size(rt) + GCP_FLOOR);
}

/* Whether looking at the cohorts finds garbage. */
static inline bool gco_trusted(JSRuntime *rt) { return rt->gco.die && !rt->gc_bounded; }

static void gcp_start(JSRuntime *rt)
{
    if (rt->gcp.phase != GCP_IDLE)
        return;
    gcp_began(rt);
    js_look_release(rt);
    js_texts_release(rt);
    rt->gcp.searches++;
    rt->gco.seldom = gcp_seldom(rt);
    rt->gco.whole = rt->gco.made + rt->gco.taken;
    /* Only what is old: the cohorts go on being looked at meanwhile. What they hold is held from outside for this search. All of it when the program rests:
       nothing is made old then that a cohort could wait for; and when the cohorts have no garbage, or seem so: older garbage may hold it, as in a queue,
       where each that was taken out names the next. */
    if (gcp_resting(rt) || !gco_trusted(rt))
        gco_whole(rt);
    if (rt->gco.mixed)
        gco_close(rt);
    list_splice_tail_init(&rt->gco.old, &rt->gcp.todo);
    rt->gcp.n = rt->gcp.at = 0;
    rt->gcp.heap0 = rt->malloc_state.malloc_size;
    rt->gcp.freed = 0;
    rt->gcp.lived = 0;
    rt->gcp.out0 = gcp_outside(rt);
    rt->gcp.out_freed = 0;
    rt->gcp.phase = GCP_ENROL;
    rt->gcp.more = true;
}

/* The table goes, and everything in it is live. */
static void gcp_cancel(JSRuntime *rt)
{
    uint32_t i;

    for (i = 0; i < rt->gcp.n; i++) {
        GCMember *m = gcp_member(rt, i);

        if (m->p == NULL)
            continue;
        if (JS_GC_ENROLLED(m->p)) {
            JS_REF_COUNT(m->p) += m->rc;
            JS_GC_ENROLLED(m->p) = 0;
            list_add(&m->p->link, gco_old_list(rt));
        } else {
            gcp_back(rt, m->p);
        }
    }
    rt->gcp.pending = rt->gcp.big_i = 0;
    list_splice_tail_init(&rt->gcp.todo, gco_old_list(rt));
    rt->gcp.n = 0;
    rt->gcp.phase = GCP_IDLE;
}

/* Whoever is about to walk the list of objects finds them all there. */
static void gcp_give_up(JSRuntime *rt)
{
    if (rt->gcp.phase != GCP_IDLE && rt->gcp.phase < GCP_RESTORE) {
        gcp_cancel(rt);
        gcp_note(rt);
    }
    gco_whole(rt);
}

/* When a search of the whole heap is due (gcp_due), and how much of the time it gets. Each search looks at every object, so the heap has to grow by as much as
   lives, and by some MB because a small heap grows by that all the time. Most garbage in cycles is found by age, for less. */
#define GCO_FLOOR ((size_t)(gcp_small ? 0 : 24) << 20)   /* so many more: what is found by age waits for a while */
#define GCP_BOUND 100           /* in percent: then it is searched whatever time that takes */
#define GCP_SHARE 16            /* else the searches have one part in so many of the time */
#define GCP_IDLE_MAX 2          /* what the heap may grow by is doubled up to so many times while searches find little */
/* A search has ended that began with `size` in use and found about `dead` bytes of garbage. */
static void gcp_found(JSRuntime *rt, size_t dead, size_t size)
{
    rt->gcp.idle = dead >= size >> 4 ? 0 : rt->gcp.idle < GCP_IDLE_MAX ? rt->gcp.idle + 1 : GCP_IDLE_MAX;
}
#define GCP_RUSH 2              /* a search has three quarters of the time or more once the heap has grown by 1/2^this since it began */
/* How the search gets on, for whoever tunes it (QJS_GC_PHASES). */
static void gcp_tell(JSRuntime *rt, const char *what)
{
    static int on = -1;

    if (on < 0)
        on = js_env("QJS_GC_PHASES") != NULL;
    if (on)
        fprintf(stderr, "gc phase %-8s at %6.1f ms: heap %zu MB, members %u, spent %.1f ms\n", what, (double)(js_cycles() - rt->gc_t0) / 3e6,
                rt->malloc_state.malloc_size >> 20, rt->gcp.n, (double)rt->gcp.spent / 3e6);
}

static void gcp_stats(JSRuntime *rt)
{
    fprintf(stderr, "gc pieces: scans that ended in one stop %" PRIu64 ", the longest %.2f ms, in one stop %u\n", rt->gcp.whole_n, (double)rt->gcp.whole_most / 3e6, rt->gcp.in_one);
}

/* A part of the table has its own pages, so that its memory goes back to the system at once: malloc would keep it from there. Not when a sanitizer is to see who
   writes behind it. */
#if JS_HAVE_MMAP && !defined(__SANITIZE_ADDRESS__) && !(defined(__has_feature) && __has_feature(address_sanitizer))
static GCMember *gcp_seg_new(JSRuntime *rt)
{
    void *p;

    if (unlikely(rt->mf.js_malloc != js_def_malloc))      /* the memory is the host's to give */
        return js_table_malloc(rt, sizeof(GCMember) << GCP_SEG_BITS);
    p = mmap(NULL, sizeof(GCMember) << GCP_SEG_BITS, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    return p == MAP_FAILED ? NULL : p;
}
static void gcp_seg_free(JSRuntime *rt, GCMember *seg)
{
    if (unlikely(rt->mf.js_malloc != js_def_malloc))
        js_table_free(rt, seg);
    else
        munmap(seg, sizeof(GCMember) << GCP_SEG_BITS);
}
#else
static GCMember *gcp_seg_new(JSRuntime *rt) { return js_table_malloc(rt, sizeof(GCMember) << GCP_SEG_BITS); }
static void gcp_seg_free(JSRuntime *rt, GCMember *seg) { js_table_free(rt, seg); }
#endif

/* Room for more objects in the table: so many can follow at the pointer. */
static GCMember *gcp_room(JSRuntime *rt, uint32_t *count)
{
    uint32_t i = rt->gcp.n, s = i >> GCP_SEG_BITS;

    if (s == rt->gcp.nseg) {
        GCMember **seg = s == rt->gcp.cseg ? js_table_realloc(rt, rt->gcp.seg, (s * 2 + 16) * sizeof(*seg)) : rt->gcp.seg;

        if (seg == NULL)
            return NULL;
        if (s == rt->gcp.cseg)
            rt->gcp.cseg = s * 2 + 16;
        rt->gcp.seg = seg;
        if ((seg[s] = gcp_seg_new(rt)) == NULL)
            return NULL;
        rt->gcp.nseg++;
    }
    *count = min_uint32(32, (1u << GCP_SEG_BITS) - (i & ((1u << GCP_SEG_BITS) - 1)));
    return gcp_member(rt, i);
}

/* Up to 32 objects from the head of the list into the table; false when there is no memory for it. What was taken leaves the list in one go. */
static bool gcp_enrol(JSRuntime *rt)
{
    struct list_head *head = &rt->gcp.todo, *el = head->next, *next, aside;
    uint32_t count, i = rt->gcp.n;
    GCMember *m = gcp_room(rt, &count);

    if (m == NULL)
        return false;
    init_list_head(&aside);
    for (; count != 0 && el != head; count--, el = next) {
        JSGCObjectHeader *p = list_entry(el, JSGCObjectHeader, link);

        next = el->next;
        __builtin_prefetch(next, 1);
        __builtin_prefetch((char *)next - 16, 1);
        GC_TRACE_LOOKED(1);
        if (JS_GC_IN_ZCT(p) || JS_REF_COUNT(p) <= 0 || JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_CONTEXT || JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_WASM) {
            list_add(el, &aside);
            continue;
        }
        m->p = p;
        m->rc = m->ext = JS_REF_COUNT(p);
        p->link.next = (struct list_head *)(uintptr_t)i;
        JS_REF_COUNT(p) = 0;
        JS_GC_ENROLLED(p) = 1;
        m++;
        i++;
    }
    head->next = el;
    el->prev = head;
    rt->gcp.n = i;
    list_splice_tail_init(&aside, gco_old_list(rt));
    return true;
}

/* A check for tests (QJS_GC_PIECES_CHECK): nothing outside the garbage names any of it, and its counts are its own edges. */
static uint64_t gcp_bad;
static JSGCObjectHeader *gcp_from;
static void gcp_check_edge(JSRuntime *rt, JSGCObjectHeader *c)
{
    if (JS_GC_ENROLLED(c) && gcp_bad++ < 10)
        fprintf(stderr, "gc pieces: garbage %p (type %d class %d) is held by %p (type %d class %d)\n", (void *)c, JS_GC_TYPE(c),
                JS_GC_TYPE(c) == JS_GC_OBJ_TYPE_JS_OBJECT ? ((JSObject *)c)->class_id : -1, (void *)gcp_from, JS_GC_TYPE(gcp_from),
                JS_GC_TYPE(gcp_from) == JS_GC_OBJ_TYPE_JS_OBJECT ? ((JSObject *)gcp_from)->class_id : -1);
}
static void gcp_check_list(JSRuntime *rt, struct list_head *list)
{
    struct list_head *el;

    list_for_each(el, list) {
        gcp_from = list_entry(el, JSGCObjectHeader, link);
        if (JS_REF_COUNT(gcp_from) == 0)
            continue;                       /* dead, and may be freed in part */
        mark_children(rt, gcp_from, gcp_check_edge);
    }
}
static void gcp_check(JSRuntime *rt)
{
    struct list_head *lists[] = { &rt->gc_obj_list, &rt->gc_notrace_list, &rt->gc_zero_ref_count_list, &rt->gcp.dying, &rt->gco.old };
    GCOCohort *c;
    uint32_t i;

    for (i = 0; i < countof(lists); i++)
        gcp_check_list(rt, lists[i]);
    for (i = 0; i < GCO_AGES; i++)
        for (c = rt->gco.age[i].first; c != NULL; c = c->next)
            gcp_check_list(rt, &c->objs);
    for (i = 0; i < rt->gcp.n; i++)
        if (gcp_member(rt, i)->p != NULL)
            gcp_member(rt, i)->ext = gcp_member(rt, i)->rc;
    for (i = 0; i < rt->gcp.n; i++)
        if (gcp_member(rt, i)->p != NULL)
            mark_children(rt, gcp_member(rt, i)->p, gcp_edge_out);
    gcp_flush(rt, true);
    for (i = 0; i < rt->gcp.n; i++) {
        GCMember *m = gcp_member(rt, i);

        if (m->p != NULL && (m->ext != 0 || JS_REF_COUNT(m->p) != 0) && gcp_bad++ < 10)
            fprintf(stderr, "gc pieces: garbage %p (type %d class %d) has %d counts and %d of them from outside\n", (void *)m->p, JS_GC_TYPE(m->p),
                    JS_GC_TYPE(m->p) == JS_GC_OBJ_TYPE_JS_OBJECT ? ((JSObject *)m->p)->class_id : -1, m->rc, m->ext + JS_REF_COUNT(m->p));
    }
    if (gcp_bad)
        abort();
}

/* The garbage is freed as gc_free_cycles does it, with the lists of that set up for a piece and put away after it. The registers are pinned. */
static void gcp_free(JSRuntime *rt)
{
    struct list_head parked, *el, *el1;
    uint32_t n = 0;

    init_list_head(&parked);
    init_list_head(&rt->tmp_obj_list);
    list_splice_tail_init(&rt->gc_zero_ref_count_list, &parked);
    list_splice_tail_init(&rt->gcp.garbage, &rt->tmp_obj_list);
    rt->gc_phase = JS_GC_PHASE_REMOVE_CYCLES;
    while (!list_empty(&rt->tmp_obj_list)) {
        JSGCObjectHeader *p = list_entry(rt->tmp_obj_list.next, JSGCObjectHeader, link);

        __builtin_prefetch(p->link.next);
        if ((++n & 15) == 0 && gcp_freed(rt, 0))
            break;
        switch (JS_GC_TYPE(p)) {
        case JS_GC_OBJ_TYPE_JS_OBJECT:
        case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE:
            free_gc_object(rt, p);
            break;
        case JS_GC_OBJ_TYPE_SHAPE:
            list_del(&p->link);
            list_add_tail(&p->link, &rt->gcp.shapes);
            break;
        default:
            list_del(&p->link);
            list_add_tail(&p->link, &rt->gcp.shells);
            break;
        }
    }
    if (list_empty(&rt->tmp_obj_list) && rt->gcp.phase == GCP_FREE)
        rt->gcp.phase = GCP_SHAPES;
    list_splice_tail_init(&rt->tmp_obj_list, &rt->gcp.garbage);
    if (rt->gcp.phase == GCP_SHAPES) {
        while (!list_empty(&rt->gcp.shapes)) {
            JSGCObjectHeader *p = list_entry(rt->gcp.shapes.next, JSGCObjectHeader, link);

            if ((++n & 15) == 0 && gcp_freed(rt, 0))
                break;
            if (JS_REF_COUNT(p) != 0) {
                list_del(&p->link);
                list_add_tail(&p->link, &rt->gcp.shapes);
                continue;
            }
            js_free_shape0(rt, (JSShape *)p);
        }
        if (list_empty(&rt->gcp.shapes))
            rt->gcp.phase = GCP_SHELLS;
    }
    rt->gc_phase = JS_GC_PHASE_NONE;
    list_for_each_safe(el, el1, &rt->gc_zero_ref_count_list) {
        JSGCObjectHeader *p = list_entry(el, JSGCObjectHeader, link);

        list_del(el);
        list_add_tail(el, JS_GC_IN_ZCT(p) ? &parked : &rt->gcp.shells);
    }
    list_splice_tail_init(&parked, &rt->gc_zero_ref_count_list);
    while (rt->gcp.phase == GCP_SHELLS && !((++n & 15) == 0 && gcp_freed(rt, 0))) {
        JSGCObjectHeader *p;

        if (list_empty(&rt->gcp.shells)) {
            rt->gcp.phase = GCP_IDLE;
            break;
        }
        p = list_entry(rt->gcp.shells.next, JSGCObjectHeader, link);
        assert(JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT || JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE);
        list_del(&p->link);
        js_free_rt(rt, p);
    }
}

static void gcp_table_free(JSRuntime *rt)
{
    while (rt->gcp.nseg != 0)
        gcp_seg_free(rt, rt->gcp.seg[--rt->gcp.nseg]);
    js_table_free(rt, rt->gcp.seg);
    rt->gcp.seg = NULL;
    rt->gcp.cseg = 0;
}

/* The members at gcp.at that are looked at in one go: up to 32, all in one segment. `*last` is the end of what may be fetched ahead. */
static inline GCMember *gcp_run(JSRuntime *rt, uint32_t *count, GCMember **last)
{
    uint32_t at = rt->gcp.at, left = min_uint32(rt->gcp.n - at, (1u << GCP_SEG_BITS) - (at & ((1u << GCP_SEG_BITS) - 1)));
    GCMember *m = gcp_member(rt, at);

    *count = min_uint32(left, 32);
    *last = m + left;
    return m;
}

/* The search and the freeing go on until the time is over. */
static bool gcp_leave_now(JSRuntime *rt);

/* Whether the search goes on only in a reconcile. */
static inline bool gcp_needs_reconcile(JSRuntime *rt) { return rt->gcp.phase == GCP_T0 || rt->gcp.phase == GCP_LAST; }

/* The scan has the rest of this stop, however long that takes. */
static void gcp_whole_begin(JSRuntime *rt)
{
    rt->gcp.whole = true;
    rt->gcp.whole_t = js_cycles();
    rt->gcp.whole_end = rt->gcp.deadline;
    rt->gcp.deadline = UINT64_MAX;
}

/* Nobody can find the dead members through a weak reference any more. */
static void gcp_hide_dead(JSRuntime *rt)
{
    uint32_t i;

    for (i = 0; i < rt->gcp.n && rt->gcp.cells != 0; i++) {
        JSGCObjectHeader *p = gcp_member(rt, i)->p;

        if (p == NULL || !JS_GC_ENROLLED(p) || JS_GC_TYPE(p) != JS_GC_OBJ_TYPE_JS_OBJECT || !((JSObject *)p)->has_weak_ref)
            continue;
        rt->gcp.cells--;
        reset_weak_ref(rt, weak_take(rt, (JSObject *)p));
    }
}

static inline bool gcp_has_cells(JSRuntime *rt)
{
#if QJS_EMBED
    return rt->embed.has_cells;
#else
    return false;
#endif
}

static void gcp_step1(JSRuntime *rt)
{
    uint32_t k = 0;
    while (rt->gcp.phase != GCP_IDLE && !gcp_needs_reconcile(rt)) {
        if (rt->gcp.phase == GCP_FREE && k != 0)
            return;                         /* that is done by gcp_in_reconcile */
        if ((++k & 31) == 0 && gcp_over(rt))       /* a run of members counts as 32 */
            return;
        if (rt->gcp.big_i != 0) {
            GC_TRACE_LOOKED(1);
            if (!rt->gcp.big_edges)
                gcp_flush(rt, rt->gcp.edges);
            rt->gcp.edges = rt->gcp.big_edges;
            gcp_big_next(rt);
            if (gcp_over(rt))
                return;
            continue;
        }
        if (rt->gcp.edges) {
            if (rt->gcp.pending != 0 || rt->gcp.phase != GCP_EDGES || rt->gcp.at == rt->gcp.n) {
                gcp_flush(rt, true);
                rt->gcp.edges = false;
            }
        } else if (rt->gcp.pending == 0) {
            gcp_flush(rt, false);           /* which may find more */
            rt->gcp.edges = rt->gcp.pending == 0 && rt->gcp.phase == GCP_EDGES && rt->gcp.at != rt->gcp.n;
        }
        if (rt->gcp.pending != 0) {
            GC_TRACE_LOOKED(1);
            gcp_reach_one(rt);
            continue;
        }
        switch (rt->gcp.phase) {
        case GCP_ENROL:
            if (list_empty(&rt->gcp.todo)) {
                rt->gcp.phase = GCP_EDGES;
                gcp_tell(rt, "edges");
                rt->gcp.at = 0;
            } else if (!gcp_enrol(rt)) {
                gcp_cancel(rt);             /* no memory for the table */
            }
            k |= 31;
            break;
        case GCP_EDGES: {
            GCMember *m, *last;
            uint32_t count;

            if (rt->gcp.at == rt->gcp.n) {
                rt->gcp.phase = GCP_T0;
                gcp_tell(rt, "t0");
                break;
            }
            for (m = gcp_run(rt, &count, &last); count != 0 && rt->gcp.pending == 0 && rt->gcp.big_i == 0; count--, m++) {
                JSGCObjectHeader *p = m->p;

                if (m + 6 < last && m[6].p != NULL)
                    __builtin_prefetch(m[6].p, 0);
                if (m + 3 < last && m[3].p != NULL && JS_GC_TYPE(m[3].p) == JS_GC_OBJ_TYPE_JS_OBJECT) {
                    __builtin_prefetch(((JSObject *)m[3].p)->prop, 0);
                    __builtin_prefetch(((JSObject *)m[3].p)->shape, 0);
                }
                rt->gcp.at++;
                GC_TRACE_LOOKED(1);
                if (p == NULL || !JS_GC_ENROLLED(p))
                    continue;
                if (JS_REF_COUNT(p) != 0)
                    gcp_touch(rt, p);
                else if (unlikely(gcp_is_big(p)))
                    gcp_big_begin(rt, gcp_index(p), (JSObject *)p, true, gcp_edge_out);
                else if (!mark_children_fast(rt, p, gcp_edge_out))
                    mark_children(rt, p, gcp_edge_out);
            }
            k |= 31;
            break;
        }
        case GCP_SCAN: {
            GCMember *m, *last;
            uint32_t count;
            const bool cells = gcp_has_cells(rt);

            if (rt->gcp.at == rt->gcp.n) {
                /* A member that was passed as dead can have got two references since and have lost its old one, all from something that was found to be live only after that.
                   Its count never fell to zero, so nobody noticed. But it has a count now, so the pass is repeated until one has found nothing. Then nothing that lives is
                   left: when that pass began, the first such member on the way from outside had a count, or references from outside, and the pass would have found it. */
                if (rt->gcp.found != rt->gcp.found0 && !rt->gcp.whole) {
                    rt->gcp.found0 = rt->gcp.found;
                    rt->gcp.at = 0;
                    /* A program that takes one dead object after another back through weak references would have it repeated for as long as there are any. So after
                       three passes the next one is done in one stop, with all that it finds, and is the last: the program does not run meanwhile, so whatever got a
                       reference before still has a count when the pass comes to it. */
                    if (++rt->gcp.passes == 3) {
                        if (rt->gcp.cells != 0)
                            rt->gcp.phase = GCP_LAST;
                        else
                            gcp_whole_begin(rt);
                    }
                    rt->gcp.cells = 0;
                    break;
                }
                if (rt->gcp.cells != 0 && !rt->gcp.whole) {
                    rt->gcp.phase = GCP_LAST;
                    break;
                }
                if (rt->gcp.whole) {
                    uint64_t t = js_cycles() - rt->gcp.whole_t;

                    rt->gcp.whole = false;
                    rt->gcp.deadline = rt->gcp.whole_end;
                    rt->gcp.whole_n++;
                    if (t > rt->gcp.whole_most)
                        rt->gcp.whole_most = t;
                }
                if (unlikely(gcp_check_on > 0))
                    gcp_check(rt);
                rt->gcp.phase = GCP_RESTORE;
                rt->gcp.at = 0;
                gcp_hide_dead(rt);
                break;
            }
            for (m = gcp_run(rt, &count, &last); count != 0; count--, m++) {
                if (m + 8 < last && m[8].p != NULL)
                    __builtin_prefetch(js_rc(m[8].p), 1);
                rt->gcp.at++;
                GC_TRACE_LOOKED(1);
                if (m->p == NULL || !JS_GC_ENROLLED(m->p))
                    continue;
                if (m->ext > 0 || JS_REF_COUNT(m->p) != 0) {
                    gcp_touch(rt, m->p);
                    break;
                }
                if (cells && JS_GC_TYPE(m->p) == JS_GC_OBJ_TYPE_JS_OBJECT && ((JSObject *)m->p)->has_weak_ref)
                    rt->gcp.cells++;
            }
            k |= 31;
            break;
        }
        case GCP_RESTORE: {
            GCMember *m, *last;
            uint32_t count;

            if (rt->gcp.at == rt->gcp.n) {
                rt->gcp.phase = GCP_FREE;
                gcp_tell(rt, "free");
                rt->gcp.alive = gcp_alive(rt);
                gcp_table_free(rt);
                rt->gcp.n = 0;
                break;
            }
            m = gcp_run(rt, &count, &last);
            rt->gcp.at += count;
            for (; count != 0; count--, m++) {
                JSGCObjectHeader *p = m->p;

                if (m + 8 < last && m[8].p != NULL)
                    __builtin_prefetch(js_rc(m[8].p), 1);
                GC_TRACE_LOOKED(1);
                if (p == NULL)
                    continue;
                JS_REF_COUNT(p) = m->rc;
                JS_GC_ENROLLED(p) = 0;
                JS_GC_MARK(p) = 1;
                if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT)
                    ((JSObject *)p)->gc_cut = 0;
                list_add_tail(&p->link, &rt->gcp.garbage);
            }
            k |= 31;
            break;
        }
        default: {
            size_t had = rt->malloc_state.malloc_size, out = gcp_outside(rt);

            gcp_free(rt);
            rt->gcp.out_freed += out - min_int64(out, gcp_outside(rt));
            if (had > rt->malloc_state.malloc_size)
                rt->gcp.freed += had - rt->malloc_state.malloc_size;
            if (rt->gcp.phase == GCP_IDLE) {
                size_t freed;

                gcp_tell(rt, "end");
                gcp_ended(rt);

                js_arena_trim(rt);
                freed = rt->gcp.heap0 > rt->malloc_state.malloc_size ? rt->gcp.heap0 - rt->malloc_state.malloc_size : 0;
                rt->gc_yield_ok = freed >= (rt->gcp.heap0 >> 4);
                if (freed >= (rt->gcp.heap0 >> 1))
                    rt->gc_young_off = true;
                else if (freed < (rt->gcp.heap0 >> 2))
                    rt->gc_young_off = false;
                rt->gc_full_after = rt->gc_after_last = rt->malloc_state.malloc_size;
                rt->gc_young_streak = 0;
                rt->gc_need_full = false;
                rt->gc_pending = false;
                js_gc_rearm_pace(rt, rt->gcp.heap0, rt->malloc_state.malloc_size);
                rt->gcp.alive += rt->gcp.out0 - min_int64(rt->gcp.out0, rt->gcp.out_freed);
                if (!rt->gcp.ending)        /* it begins late, so what was in use then says little: the last one's end is what counts */
                    gcp_keeps_up(rt, rt->gcp.left, rt->malloc_state.malloc_size, rt->gcp.alive);
                rt->gcp.left = rt->malloc_state.malloc_size;
                /* what was made meanwhile may be garbage already: the next search is due by what this one left of the heap it began with */
                gcp_found(rt, rt->gcp.freed, rt->gcp.heap0);
                rt->gco.hidden = rt->gcp.freed >= rt->gcp.heap0 >> 3;
                if (rt->gco.hidden)
                    rt->gco.rare = GCO_RARE;
                else if (rt->gco.seldom)
                    rt->gco.rare = min_int(rt->gco.rare * 2, GCO_RARE * 16);
                rt->gc_full_after = rt->gcp.alive;
            }
            return;
        }
        }
    }
}

static void gcp_step(JSRuntime *rt)
{
    if (unlikely(!gcp_able(rt)))
        gcp_give_up(rt);
    gcp_step1(rt);
    gcp_flush(rt, rt->gcp.edges);
    rt->gcp.edges = false;
}

static bool gcp_due(JSRuntime *rt);

/* ---- counted garbage in pieces ---- */

/* `p` is dead but waits to be freed: no pointer that counts nothing may lead to it any more. */
static inline void js_hide_dead(JSRuntime *rt, JSObject *p)
{
    if (unlikely(p->has_weak_ref))
        reset_weak_ref(rt, weak_take(rt, p));
#if QJS_JIT
    if (p->class_id == JS_CLASS_BYTECODE_FUNCTION && p->u.func.function_bytecode != NULL && p->u.func.function_bytecode->jit_self == p)
        p->u.func.function_bytecode->jit_self = NULL;
#endif
}

/* Whether everything that hangs from the dead `p` is held by nothing else, and is little: it is asked in a reconcile, when the counts say it all. Nobody can get
   hold of any of it later, so a poll frees it together with `p`. Otherwise what loses its last reference at a poll may be in a register or in the nursery,
   and has to wait for the next reconcile. Of strings only those that no table finds. */
#define GCP_WHOLE_MAX 32
static bool gcp_is_whole(JSObject *p)
{
    JSObject *stk[GCP_WHOLE_MAX];
    uint32_t sp = 0, seen = 0, i;

    for (;;) {
        JSShapeProperty *pr = get_shape_prop(p->shape);
        const JSValue *e = NULL;
        uint32_t np = p->shape->prop_count, n = np;

        if (p->class_id == JS_CLASS_ARRAY && JS_ARR_GENERIC(p)) {
            e = JS_ARR_VALS_RD(p);
            n += js_array_held(p);
        }
        if (n > GCP_WHOLE_MAX)
            return false;
        for (i = 0; i < np; i++)
            if (!(pr[i].flags & JS_PROP_TMASK) && JS_VALUE_HAS_REF_COUNT(p->prop[i].u.value))
                __builtin_prefetch(js_rc(JS_VALUE_GET_PTR(p->prop[i].u.value)), 1, 3);
        for (i = 0; i < n; i++) {
            JSValue v;
            void *c;

            if (i < np && (pr[i].flags & JS_PROP_TMASK))
                return false;
            v = i < np ? p->prop[i].u.value : e[i - np];
            if (!JS_VALUE_HAS_REF_COUNT(v))
                continue;
            c = JS_VALUE_GET_PTR(v);
            if (JS_REF_COUNT(c) != 1 || JS_GC_ENROLLED(c) || JS_GC_IN_ZCT(c))
                return false;
            if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING) {
                if (((JSString *)c)->kind != JS_STRING_KIND_NORMAL || ((JSString *)c)->atom_type != 0)
                    return false;
                continue;
            }
            if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT || JS_GC_TYPE(c) != JS_GC_OBJ_TYPE_JS_OBJECT || !js_in_tree(c) || ++seen >= GCP_WHOLE_MAX)
                return false;
            stk[sp++] = c;
        }
        if (sp == 0)
            return true;
        p = stk[--sp];
    }
}

/* `v` has no reference left, and no register names it: it is freed when its turn comes. Nothing may find it any more, but for a name: the table of atoms finds
   it by its characters. So a string on this list is marked (enrolled), and one that has got a reference again stays (gcp_free_dead_value). */
static bool gcp_dead_add(JSRuntime *rt, JSValue v)
{
    if (rt->gcp.dead_n == rt->gcp.dead_cap) {
        uint32_t cap = rt->gcp.dead_cap ? rt->gcp.dead_cap * 2 : 1024;
        JSValue *t = js_table_realloc(rt, rt->gcp.dead, cap * sizeof(*t));

        if (t == NULL)
            return false;
        rt->gcp.dead = t;
        rt->gcp.dead_cap = cap;
    }
    rt->gcp.dead[rt->gcp.dead_n++] = v;
    if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && GCP_IS_WHOLE(v))
        return true;                    /* nothing leads to a plain object without weak references */
    if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT)
        js_hide_dead(rt, JS_VALUE_GET_OBJ(v));
    else if (js_is_name(v))
        JS_GC_ENROLLED(JS_VALUE_GET_PTR(v)) = 1;
    return true;
}

/* The walk through a dead tree stops for now: the objects on its stack and `p` wait. A `k` other than 0: the properties of that array and its
   first k elements are done. */
static bool gcp_tree_wait(JSRuntime *rt, const JSFreeNode *stk, int n, JSObject *p, uint32_t k)
{
    int i;

    if (rt->gcp.part_n + (uint32_t)n + 1 > rt->gcp.part_cap) {
        uint32_t cap = rt->gcp.part_cap * 2 + (uint32_t)n + 64;
        JSFreeNode *t = js_table_realloc(rt, rt->gcp.part, cap * sizeof(*t));

        if (t == NULL)
            return false;
        rt->gcp.part = t;
        rt->gcp.part_cap = cap;
    }
    for (i = 0; i < n; i++)
        rt->gcp.part[rt->gcp.part_n++] = stk[i];
    rt->gcp.part[rt->gcp.part_n].p = p;
    rt->gcp.part[rt->gcp.part_n++].k = k;
    return true;
}

static void gcp_free_dead_object(JSRuntime *rt, JSGCObjectHeader *p, JSFreeAcc *acc)
{
    if (likely(JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT && js_in_tree((JSObject *)p)))
        free_tree(rt, (JSObject *)p, acc);
    else if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT && ((JSObject *)p)->class_id == JS_CLASS_BYTECODE_FUNCTION && !((JSObject *)p)->has_weak_ref)
        free_function_object(rt, (JSObject *)p, acc);
    else
        free_gc_object(rt, p);
}

/* The same for a value of any other kind. */
static void gcp_free_dead_value(JSRuntime *rt, JSValue v)
{
    switch (JS_VALUE_GET_TAG(v)) {
    case JS_TAG_STRING:
    case JS_TAG_SYMBOL: {
        JSString *s = JS_VALUE_GET_PTR(v);

        JS_GC_ENROLLED(s) = 0;
        if (JS_REF_COUNT(s) != 0 || JS_GC_IN_ZCT(s))
            break;                      /* a name that was found again: it is in use, or parked for the next reconcile */
        js_free_string0(rt, s);
        break;
    }
    case JS_TAG_STRING_ROPE: {
        JSStringRope *p = JS_VALUE_GET_STRING_ROPE(v);

        if (unlikely(p->listed))
            js_large_gone(rt, p);
        JS_FreeValueRT(rt, p->left);
        JS_FreeValueRT(rt, p->right);
        js_free_rt(rt, p);
        break;
    }
    case JS_TAG_BIG_INT:
        js_free_rt(rt, JS_VALUE_GET_PTR(v));
        break;
    default:
        free_gc_object(rt, JS_VALUE_GET_PTR(v));
        break;
    }
}

/* Frees what is on the two lists of the dead until the time is over: in a reconcile, or at a poll (gcp_rest). */
static void gcp_dead_free(JSRuntime *rt)
{
    JSFreeAcc acc = { 0 };
    uint32_t n = 0;

    rt->gc_phase = JS_GC_PHASE_DECREF;
    while (!((++n & 15) == 0 && gcp_freed(rt, acc.size))) {
        if (rt->gcp.part_n != 0) {
            JSFreeNode t = rt->gcp.part[--rt->gcp.part_n];

            free_tree_at(rt, t.p, t.k, &acc);
        } else if (!list_empty(&rt->gcp.dying)) {
            gcp_free_dead_object(rt, list_entry(rt->gcp.dying.next, JSGCObjectHeader, link), &acc);
        } else if (rt->gcp.dead_at < rt->gcp.dead_n) {
            JSValue v = rt->gcp.dead[rt->gcp.dead_at++];

            if (rt->gcp.dead_at + 8 < rt->gcp.dead_n)
                __builtin_prefetch(js_rc(JS_VALUE_GET_PTR(rt->gcp.dead[rt->gcp.dead_at + 8])), 1, 3);
            if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && GCP_IS_WHOLE(v))
                free_tree_whole(rt, (JSObject *)((uint8_t *)JS_VALUE_GET_PTR(v) - 1), 0, &acc);
            else if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT)
                gcp_free_dead_object(rt, JS_VALUE_GET_PTR(v), &acc);
            else
                gcp_free_dead_value(rt, v);
        } else {
            rt->gcp.dead_at = rt->gcp.dead_n = 0;
            break;
        }
    }
    rt->malloc_state.malloc_count -= acc.count;
    rt->malloc_state.malloc_size -= acc.size;
    rt->gc_phase = JS_GC_PHASE_NONE;
}

/* The part of a reconcile after what was parked: registers are pinned and the nursery is empty. Only then is a count of zero final, for an object in the
   nursery counts nothing of what it holds: so nothing is freed in pieces anywhere else. */
static void gcp_in_reconcile(JSRuntime *rt)
{
    uint64_t t;

    gcp_made_note(rt);
    if (gcp_busy(rt))
        gcp_dead_free(rt);
    if (rt->gcp.phase == GCP_T0) {
        rt->gcp.phase = GCP_SCAN;
        rt->gcp.found0 = rt->gcp.found;
        rt->gcp.passes = 0;
        rt->gcp.cells = 0;
        rt->gcp.at = 0;
    }
    rt->drc_in_reconcile = 0;
    t = js_cycles();
    if (rt->gcp.phase == GCP_LAST) {
        rt->gcp.phase = GCP_SCAN;
        rt->gcp.cells = 0;
        rt->gcp.at = 0;
        gcp_whole_begin(rt);
        gcp_step(rt);
    }
    js_gc_limit_alive(rt, rt->malloc_state.malloc_size);
    gco_in_reconcile(rt);
    while (rt->gcp.phase >= GCP_FREE && !gcp_freed(rt, 0))
        gcp_step(rt);
    rt->gcp.spent += js_cycles() - t;
    if (gcp_due(rt))
        gcp_start(rt);
    gcp_made_note(rt);
    gcp_note(rt);
}

/* ---- when ---- */

static bool gcp_quiet(JSRuntime *rt)
{
    return !rt->drc_in_reconcile && rt->gc_phase == JS_GC_PHASE_NONE && !rt->aot_gc_hold && !rt->in_free;
}

/* Whether something is known to be dead and waits only to be freed. */
static inline bool gcp_has_rest(JSRuntime *rt) { return gcp_busy(rt) || (rt->gcp.phase >= GCP_FREE); }

/* What a reconcile or a search has proven dead is freed at a poll. A reconcile only for that would empty the nursery early, and what had no time to die there would
   be made old, counted, and freed one by one later. */
static void gcp_rest(JSRuntime *rt)
{
    size_t before = rt->malloc_state.malloc_size, freed;

    gcp_set_goal(rt);
    rt->gcp.at_poll = true;
    gcp_dead_free(rt);
    while (rt->gcp.phase >= GCP_FREE && !gcp_freed(rt, 0))
        gcp_step(rt);
    rt->gcp.at_poll = false;
    rt->gcp.size_last = js_old_size(rt);
    if (!gcp_busy(rt))
        rt->gcp.clean = rt->gcp.size_last;
    /* The next reconcile is due when so much was made, whatever is freed meanwhile: only that finds out what of the parked is dead, and where as much is freed here
       as the program makes, the heap would not grow, and ever more would be parked. */
    freed = before > rt->malloc_state.malloc_size ? before - rt->malloc_state.malloc_size : 0;
    if (rt->drc_malloc_mark < (SIZE_MAX >> 4) && rt->drc_malloc_mark > freed)
        rt->drc_malloc_mark -= freed;
}

/* One piece of at most about `cycles`. */
static no_inline void gcp_piece(JSRuntime *rt, uint64_t cycles)
{
    GC_TRACE(rt, GT_PIECE);
    uint64_t t;

    gcp_begin(rt, cycles);
    if (gcp_has_rest(rt)) {
        gcp_rest(rt);
        gcp_note(rt);
        rt->gcp.last = js_cycles();
        return;
    }
    if (gcp_needs_reconcile(rt) || rt->gcp.phase == GCP_IDLE) {
        js_drc_reconcile_some(rt, cycles);      /* and gcp_in_reconcile */
    } else if (likely(js_drc_pin(rt))) {
        t = js_cycles();
        gcp_step(rt);
        rt->gcp.spent += js_cycles() - t;
        js_drc_unpin(rt);
    }
    gcp_note(rt);
    rt->gcp.last = js_cycles();
}

/* Whether the next piece is one for the time that the host has for the collector. */
static inline bool gcp_waits(JSRuntime *rt, uint64_t t)
{
    return (gcp_needs_reconcile(rt) || rt->gcp.phase == GCP_IDLE) && gcp_hosted(rt, t) && !gcp_has_rest(rt) && !gcp_past_bound(rt) &&
        !gcp_small && gcp_check_on <= 0;
}

/* At a poll: a piece, when the program has had its share of the time since the last stop. A heap that grows on takes some of the share away. */
static no_inline void gcp_poll(JSRuntime *rt)
{
    uint64_t t = js_cycles(), slice = rt->gcp.slice, gap = slice * 3;
    size_t size = js_old_size(rt), behind;

    if (gcp_past_bound(rt)) {
        gap = 0;
        if (size > js_gc_bound(rt) && slice < 3000000)
            slice = 3000000;                    /* shorter ones may not keep up with the program */
    } else if (rt->gcp.phase != GCP_IDLE && size > rt->gcp.heap0 + (rt->gcp.heap0 >> (2 + GCP_RUSH)))
        gap = size > rt->gcp.heap0 + (rt->gcp.heap0 >> GCP_RUSH) ? slice / 4 : slice;
    behind = gcp_behind(rt);
    if (behind != 0 && gap > 0)
        gap = min_int64(gap, behind < 2 ? slice : behind < 4 ? slice / 2 : 0);
    if (!gcp_quiet(rt))
        return;
    if (unlikely(gcp_leave_now(rt)) || t - rt->gcp.last < gap)
        return;
    /* What needs a reconcile empties the nursery, however little is in it: a host that has time between two frames gives it then, and else the next one that the
       program itself needs is soon enough. */
    if (gcp_waits(rt, t)) {
        rt->gcp.last = t;
        return;
    }
    gcp_piece(rt, slice);
}

/* Whether the searches have had less than their share of the time. */
static inline bool gcp_has_time(JSRuntime *rt) { return rt->gcp.spent < (js_cycles() - rt->gc_t0) / GCP_SHARE; }

/* When the program waits for the user, the whole heap is searched once more if it has made anything since that was last done: a search that began earlier has not
   found what died since, and nothing makes the heap grow now. At once if a sixteenth of the heap and at least a megabyte was made; otherwise when the last search
   is a hundredth of the time since then. Returns when, or INT64_MAX: once the program goes on, and for a heap so small that nothing is won. */
static uint64_t gcp_rest_at(JSRuntime *rt, size_t after)
{
    size_t size = js_old_size(rt), new = (gcp_made(rt) - rt->gcp.made0) * y_chunk_sz;

    if (!gcp_resting(rt) || size < 1 << 20)
        return INT64_MAX;
    if (max_int64(new, (int64_t)size - (int64_t)after) > max_int64(size >> 4, 1 << 20))
        return 0;
    return new != 0 ? rt->gcp.began_t + rt->gcp.took * 100 : INT64_MAX;
}
/* Not while something with a count of zero waits: it would be taken for alive, with all it holds, for a register may have it. */
static bool gcp_rest_due(JSRuntime *rt, size_t after)
{
    return gcp_resting(rt) && !gcp_has_rest(rt) && !rt->gcp.fell && gcp_rest_at(rt, after) <= js_cycles();
}

static bool gcp_due(JSRuntime *rt)
{
    size_t size = rt->malloc_state.malloc_size, after = rt->gc_full_after, grow, bound;

    if (rt->gcp.phase != GCP_IDLE || rt->gcp.ending || rt->gcp.leaving || !gcp_able(rt))
        return false;
    if (unlikely(gcp_check_on > 0))
        return true;            /* a test wants one open at all times */
    if (gcp_rest_due(rt, after) || gcp_past_bound(rt))
        return true;
    /* Garbage that does not get old is found without it, so what grows is alive or a large piece of garbage. */
    bound = after / 100 * GCP_BOUND;
    if (gco_trusted(rt)) {
        grow = bound + 2 * rt->gco.wait + GCO_FLOOR;
        bound = 2 * bound + 2 * rt->gco.wait + GCO_FLOOR;
    } else {
        /* A heap in which they find no garbage may just as well be growing. How much of that is allowed depends on what the last search has found. */
        if (!rt->gc_bounded)
            bound += rt->gco.hidden ? GCO_FLOOR : (GCO_FLOOR + GCP_FLOOR * 2) << rt->gcp.idle;
        grow = bound;
    }
    size = js_old_size(rt);
    if (gcp_seldom(rt))
        return true;
    if (size < after + (grow < bound ? grow : bound) + GCP_FLOOR)
        return false;
    return size >= after + bound + GCP_FLOOR || gcp_has_time(rt);
}

/* All that is open is done now, or given up: before a collection in one stop, and before the runtime goes. */
static void gcp_finish(JSRuntime *rt)
{
    size_t threshold = rt->malloc_gc_threshold;

    if (!gcp_open(rt))
        return;
    gcp_give_up(rt);
    rt->malloc_gc_threshold = SIZE_MAX;     /* nothing new begins meanwhile */
    rt->gcp.ending = true;
    while (gcp_open(rt))
        gcp_piece(rt, (uint64_t)1 << 62);
    rt->gcp.ending = false;
    rt->malloc_gc_threshold = threshold;
}

int JS_SetGCPieces(JSRuntime *rt, int us)
{
    if (us < 0)
        return -1;
#if !QJS_REGVM
    if (us != 0)
        return -1;          /* nothing would begin a piece, and the collections in one stop would wait for them */
#endif
#if QJS_DRC
    if (us == 0) {
        if (rt->gcp.on && !rt->gcp.leaving) {
            rt->gcp.leaving = true;             /* what is open is ended by the next pieces */
            if (gcp_quiet(rt))
                gcp_leave_now(rt);
            rt->gcp.more = rt->gcp.on;          /* the next poll goes on with it, whether or not there is a reason for one otherwise */
        }
        return 0;
    }
    if (!rt->gcp.on) {
        rt->gcp.on = true;
        gco_begin(rt);
    }
    rt->gcp.leaving = false;
    rt->gcp.slice = (uint64_t)us * 3000;
    js_gc_near_limit(rt, rt->malloc_state.malloc_size);
    return 0;
#else
    return us == 0 ? 0 : -1;
#endif
}

/* After JS_SetGCPieces(rt, 0), between two pieces: whether nothing is open any more. Then the collections in one stop are back. */
static bool gcp_leave_now(JSRuntime *rt)
{
    if (likely(!rt->gcp.leaving) || rt->gcp.phase != GCP_IDLE || gcp_busy(rt) || rt->gcp.hold_n != 0 || rt->gcp.fell)
        return false;
    rt->gcp.on = rt->gcp.leaving = rt->gcp.more = false;
    gco_end(rt);
    /* The pace was that of the searches in pieces. The next collection looks at everything, for what they had not come to is not among the new objects any more,
       and it is due when the heap has grown by an eighth. */
    size_t size = rt->malloc_state.malloc_size;

    rt->gc_need_full = true;
    rt->gc_cyc_empty_streak = 0;
    if (rt->malloc_gc_threshold != SIZE_MAX)        /* else the host wants none */
        rt->malloc_gc_threshold = size + max_int64(size >> 3, rt->mem.step);
    return true;
}

static bool gco_wants(JSRuntime *rt);
#define GCP_LATEST 3000000000   /* a second */
/* Whether what a search has left to do is worth a reconcile of its own. Another one comes when the nursery is full, and does it then. One in between makes old what
   had no time to die; that is counted and freed one by one, and is itself a reason to search again. So only when hardly anything is in the nursery, when the heap has
   grown by an eighth since nothing was left to be freed, or when none has come for a second: a program that makes little may never fill it. */
static bool gcp_worth(JSRuntime *rt)
{
    YNursery *yn = rt->nursery;

    return yn == NULL || yn->budget + (uint64_t)yn->kept_n * 64 <= (uint64_t)yn->max * (y_chunk_sz - 64) / 16 ||
        js_cycles() - rt->gcp.rec_t > GCP_LATEST ||
        js_old_size(rt) > rt->gcp.clean + max_int64(rt->gcp.clean / 8, 2 << 20);
}
/* How far it is to each of the limits at which a safepoint reconciles: the room of the nursery, the values parked at zero, and what the heap has grown by. */
static size_t gcp_fill(const JSRuntime *rt, int i, size_t *limit)
{
    size_t size = rt->malloc_state.malloc_size;

    switch (i) {
    case 0:
        *limit = (size_t)rt->nursery->max * (y_chunk_sz - 64);
        return rt->nursery->budget;
    case 1:
        *limit = JS_DRC_LIM_PIECES;
        return rt->zct_len + rt->zct_nobj;
    default:
        *limit = rt->drc_malloc_mark - rt->drc_malloc_base;
        return size > rt->drc_malloc_base ? size - rt->drc_malloc_base : 0;
    }
}
/* At the begin of an idle time: how much of each was filled since the end of the last one. A frame that makes little is not taken for the next one at once. */
static void gcp_fill_look(JSRuntime *rt)
{
    size_t limit;

    for (int i = 0; i < 3 && rt->nursery != NULL; i++) {
        size_t n = gcp_fill(rt, i, &limit), step = rt->gcp.fill[i].step;

        step -= step / 8;
        rt->gcp.fill[i].step = n > rt->gcp.fill[i].at && n - rt->gcp.fill[i].at > step ? n - rt->gcp.fill[i].at : step;
    }
}
static void gcp_fill_note(JSRuntime *rt)
{
    size_t limit;

    for (int i = 0; i < 3 && rt->nursery != NULL; i++)
        rt->gcp.fill[i].at = gcp_fill(rt, i, &limit);
}
/* The next frame may reach one of the limits, or is not far from it, and there is time to reconcile: later that would be done in the middle of something, with
   more in use. Where the nursery alone would take a little longer than there is time, the next frame begins late by that little instead of being stopped for all of it. */
static bool gcp_ripe(JSRuntime *rt, uint64_t left)
{
    YNursery *yn = rt->nursery;
    size_t limit;

    if (yn == NULL || left <= rt->gcp.young_t / 2)
        return false;
    /* A few frames fill it: with a collection after each of them nearly all would live, and be made old. It gets the room that it may have (y_room_try), as long as a
       collection of that fits between two frames. */
    while (!y_nursery_fixed && yn->max < yn->own && rt->gcp.fill[0].step > (size_t)yn->max * (y_chunk_sz - 64) / 4 && rt->gcp.young_t * 2 < left)
        yn->max = min_uint32(yn->own, yn->max * 2);
    for (int i = 0; i < 3; i++) {
        size_t n = gcp_fill(rt, i, &limit), step = rt->gcp.fill[i].step;

        if (n >= limit / 4 * 3 || (n >= limit / 4 && n + step + step / 4 >= limit))
            return true;
    }
    return false;
}

#define GCP_RESTS 1500000000    /* half a second without anything new: the program waits for the user */

/* Whether the program still makes something. */
static void gcp_look(JSRuntime *rt)
{
    uint64_t made, t = js_cycles();

    gcp_made_note(rt);
    made = gcp_made(rt);
    if (made != rt->gcp.made || rt->gcp.still_t == 0) {
        rt->gcp.made = made;
        rt->gcp.still_t = t;
        rt->gcp.still_spent = rt->gcp.still_kept = 0;
        rt->gcp.rested = false;
    }
    rt->gcp.rests = t - rt->gcp.still_t > GCP_RESTS;
}
/* So much waits for a reconcile that one is worth it for that alone while the program rests. */
static bool gcp_waste(JSRuntime *rt)
{
    YNursery *yn = rt->nursery;

    /* cells that stayed hold what else could go, and of a large nursery a sixteenth would be much */
    return rt->zct_len + rt->zct_nobj > rt->gcp.still_kept + 1000 ||
        (yn != NULL && (yn->kept_n != 0 || yn->budget > min_int64((uint64_t)yn->max * (y_chunk_sz - 64) / 16, 512 << 10)));
}
/* In how many milliseconds there is more to do if the program makes nothing until then, or -1. A program that waits is no reason to work all the time: after
   ten seconds of it, which is enough for the largest heap, once a second. */
static int gcp_when(JSRuntime *rt)
{
    uint64_t t = js_cycles(), at = INT64_MAX;

    if (gcp_waste(rt))
        at = min_int64(at, rt->gcp.still_t + GCP_RESTS);
    if (rt->gcp.more || rt->gcp.fell || rt->gcp.leaving)
        at = min_int64(at, rt->gcp.rec_t + GCP_LATEST);
    if (!rt->gcp.rested)
        at = min_int64(at, rt->gcp.still_t + GCP_RESTS);
    if (rt->gcp.phase == GCP_IDLE)
        at = min_int64(at, gcp_rest_at(rt, rt->gc_full_after));
    if (at == INT64_MAX)
        return -1;
    return rt->gcp.still_spent > 30000000000 ? 1000 : at <= t ? 1 : (int)((at - t) / 3000000) + 1;
}

/* The lists that have become long and are empty now. */
static void gcp_lists_rest(JSRuntime *rt)
{
    if (rt->gcp.hold_n == 0) {
        js_table_free(rt, rt->gcp.hold);
        rt->gcp.hold = NULL;
        rt->gcp.hold_cap = 0;
    }
    if (rt->gcp.dead_n == 0) {
        js_table_free(rt, rt->gcp.dead);
        rt->gcp.dead = NULL;
        rt->gcp.dead_cap = 0;
    }
    if (rt->gcp.part_n == 0) {
        js_table_free(rt, rt->gcp.part);
        rt->gcp.part = NULL;
        rt->gcp.part_cap = 0;
    }
    if (rt->zct_len == 0 && rt->zct_cap > 4096) {
        JSValue *t = rt->mf.js_realloc(rt->malloc_state.opaque, rt->zct, 256 * sizeof(*t));

        if (t != NULL) {
            rt->zct = t;
            rt->zct_cap = 256;
        }
    }
}

int JS_RunGCPieces(JSRuntime *rt, int us)
{
    uint64_t t0 = js_cycles(), end = t0 + (uint64_t)us * 3000, t;
    bool over = false;

    if (!rt->gcp.on || !gcp_quiet(rt))
        return rt->gcp.on ? 1 : -1;
    rt->gcp.idle_t = t0;
    gcp_look(rt);
    gcp_note(rt);
    gcp_fill_look(rt);
    for (;;) {
        uint64_t left = (t = js_cycles()) < end ? end - t : 0;
        bool empty;

        if (gcp_leave_now(rt)) {
            if (rt->nursery != NULL)
                rt->nursery->still = false;
            return -1;
        }
        empty = gcp_ripe(rt, left) || (gcp_resting(rt) && gcp_waste(rt)) || (gco_wants(rt) && gcp_worth(rt));

        if (!empty && !((rt->gcp.more || rt->gcp.fell || gcp_due(rt)) &&
                        (gcp_has_rest(rt) || rt->gcp.leaving || (rt->gcp.phase != GCP_IDLE && !gcp_needs_reconcile(rt)) || gcp_worth(rt))))
            break;
        if ((over = left == 0))
            break;
        if (empty) {
            js_drc_reconcile_some(rt, min_int64(left, rt->gcp.slice));
            if (rt->nursery != NULL)
                rt->nursery->still = true;
            rt->gcp.still_kept = rt->zct_len + rt->zct_nobj;
        } else {
            gcp_piece(rt, min_int64(left, rt->gcp.slice));
        }
    }
    if (rt->nursery != NULL)
        rt->nursery->still = false;             /* the program goes on */
    if (rt->gcp.rests && !rt->gcp.rested && !over && !rt->gcp.more) {
        rt->gcp.rested = true;
        gcp_lists_rest(rt);
        js_arena_rest(rt);
        y_pool_rest(rt);
    }
    gcp_fill_note(rt);
    rt->gcp.still_spent += t - t0;
#if QJS_EMBED
    if (rt->embed.collected.count != 0)
        js_embed_tell_collected(rt);
#endif
    return over && rt->gcp.still_spent <= 30000000000 ? 0 : gcp_when(rt);
}
