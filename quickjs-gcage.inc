/* Garbage in cycles is looked for by age (JS_SetGCPieces).

   What outlives the nursery together was mostly made together, and dies together. So it stays together: what one or a few reconciles made old is a cohort, a list
   of its own. When a cohort has reached some age, a trial deletion is done among its objects alone: the references they hold on one another are taken out of the
   counts, and what still has one is held from outside and lives, with all it reaches. That is right for any set of objects, for what is not in it counts as a
   holder. The rest is garbage and freed at once. What lives joins an older cohort, which is looked at once more, and then the old objects, which only the search
   of the whole heap looks at. So an object is looked at a few times in its life, however large the heap is.

   It is one short stop in a reconcile: the nursery is empty and the registers are pinned, so the counts are exact, and the program changes nothing meanwhile.
   Nothing has to be noticed between two of them, and no store costs more for it. How many objects one stop looks at follows from the time it took before.

   A dead object is not visited again to let go of what it holds. The one visit that all members get takes everything that a member holds out of the counts, strings
   and other objects as well. What turns out to live is visited once more and counts it all again. So a dead object holds nothing any more, and only its memory is left
   to be given back. What no reference is left of but those of dead members is in a table by then (gco.zero).

   While it is looked at, a member has a mark in the upper bits of its count:
     GCO_IN     it is one; its count goes down by one for each reference that a member holds
     GCO_ALL    all it holds is out of the counts, else only the members are: it is of a kind that gco_edges does not know, or holds something it cannot treat so
     GCO_LIVE   it is held from outside, or by one that is: what it holds is counted again
   A dead one without GCO_ALL is freed the general way, for a finalizer, a weak reference or a frame may belong to it. The members it holds are counted again before that,
   once for each reference, and it lets go of them. Those with GCO_ALL keep their marks until then, so their counts never come near zero, and their memory goes last. */
#if QJS_HEAD8
/* These are bits of JSObjHead.hi, above the 16 bits of the count, which nothing else has a use for here. */
#define GCO_IN      (1 << 17)
#define GCO_LIVE    (1 << 19)
#define GCO_ALL     (1 << 20)
#define GCO_HOST    (1 << 21)
#define GCO_MARKS   (GCO_IN | GCO_LIVE | GCO_ALL | GCO_HOST)
typedef struct __attribute__((may_alias)) { int w; } GCOWord;
#define GCO_RC(p) (((GCOWord *)(void *)(p))[-1].w)
/* Not of a cell of the nursery, whose count is negative: these bits are its site. */
#define GCO_IS_IN(r) (((r) & (GCO_IN | 0x8000)) == GCO_IN)
/* A word without marks; those of a search that is over can be there still. Of a block that is no object some of the count is at the last one. */
static inline int gco_clean(const void *p, int r) { return js_is_obj(p) ? r & ~GCO_MARKS : r & ~(GCO_IN | GCO_LIVE | GCO_ALL); }
/* Whether the count in the word is not zero. A member has no more references than the 16 bits say, if it is an object. */
static inline bool gco_held(const void *p, int r) { return (r & 0xffff) != 0 || (!js_is_obj(p) && (uint32_t)r >> (16 + JS_RC_UNITS) != 0); }
static inline bool gco_is_host(const void *p, int r) { return (r & GCO_HOST) != 0 && js_is_obj(p); }
#else
#define GCO_IN      (1 << 30)
#define GCO_LIVE    (1 << 29)
#define GCO_ALL     (1 << 28)
#define GCO_HOST    (1 << 27)       /* with GCO_ALL: an object of a class of the host; of what its class marks only the members are out */
#define GCO_COUNT   (GCO_HOST - 1)
#define GCO_RC(p) JS_REF_COUNT(p)
#define GCO_IS_IN(r) ((r) >= GCO_IN)
#define gco_clean(p, r) ((r) & GCO_COUNT)
#define gco_held(p, r) (((r) & GCO_COUNT) != 0)
#define gco_is_host(p, r) (((r) & GCO_HOST) != 0)
#endif
#define GCO_BIG     4000            /* a container that holds more is no member: it would take too long. It holds what it holds from outside */
#define GCO_BIG_SLOW 200            /* and one of another kind than plain objects and arrays, that holds more than this */
#define GCO_UNIT    ((size_t)(gcp_small ? 0 : 256) << 10)     /* a cohort is closed when it is so large */
#define GCO_AGE_MIN ((size_t)(gcp_small ? 0 : 1024) << 10)       /* so much has to be made old after it before it is looked at: this, */
#define GCO_AGE_MAX ((size_t)64 << 20)      /* at most this, and never more than half of what lives */
#define GCO_PASS    3               /* where all that was made old lives, one cohort in four is looked at to see whether that is still so, */
#define GCO_PASS_MOST 15        /* and one in 16 while neither the second look nor the last search of the whole heap finds garbage */
#define GCO_OLDER   4               /* and so many times that for the second time */
#define GCO_MUCH    ((size_t)16 << 20)      /* so much may wait to be looked at while there is no time, or a quarter of what is in use */
#define GCO_MAX_MIN 2000            /* one stop looks at so many objects at least */
static uint32_t gco_max_max = 200000;
#define GCO_MAX_MAX gco_max_max

static int gco_dbg;

/* A cohort is done with. The next one can have its memory. */
static void gco_retire(JSRuntime *rt, GCOCohort *c)
{
    if (c->t.cap > 8192)
        gcr_free(rt, &c->t);
    c->next = rt->gco.spare;
    rt->gco.spare = c;
}

/* There are no cohorts any more: the next search of the whole heap is for everything. */
static void gco_whole(JSRuntime *rt)
{
    int i;

    if (!rt->gco.on)
        return;
    for (i = 0; i < GCO_AGES; i++) {
        while (rt->gco.age[i].first != NULL) {
            GCOCohort *c = rt->gco.age[i].first;

            rt->gco.age[i].first = c->next;
            gco_retire(rt, c);
        }
        rt->gco.age[i].last = NULL;
    }
    gc_fresh_flush(rt);
    rt->gco.open.n = 0;
    rt->gco.closed = rt->gco.made;
    rt->gco.all = true;
}

static void gco_end(JSRuntime *rt)
{
    gco_whole(rt);
    while (rt->gco.spare != NULL) {
        GCOCohort *c = rt->gco.spare;

        rt->gco.spare = c->next;
        gcr_free(rt, &c->t);
        js_table_free(rt, c);
    }
    gcr_free(rt, &rt->gco.next);
    js_table_free(rt, rt->gco.m);
    js_table_free(rt, rt->gco.stk);
    js_table_free(rt, rt->gco.zero);
    rt->gco.zero = NULL;
    rt->gco.zero_cap = 0;
    rt->gco.m = rt->gco.stk = NULL;
    rt->gco.cap = 0;
    rt->gco.on = false;
}

static GCOCohort *gco_new(JSRuntime *rt)
{
    GCOCohort *c = rt->gco.spare;

    if (c != NULL)
        rt->gco.spare = c->next;
    else if ((c = js_table_calloc(rt, 1, sizeof(*c))) == NULL)
        return NULL;
    c->next = NULL;
    c->t.n = c->at = 0;
    c->unseen = false;
    c->stamp = c->born = rt->gco.made;
    return c;
}

static void gco_append(JSRuntime *rt, int age, GCOCohort *c)
{
    if (rt->gco.age[age].last != NULL)
        rt->gco.age[age].last->next = c;
    else
        rt->gco.age[age].first = c;
    rt->gco.age[age].last = c;
}

/* What has become old since the last time is a cohort when there is enough of it. */
static void gco_close(JSRuntime *rt)
{
    size_t bytes = rt->gco.made - rt->gco.closed;
    GCOCohort *c;
    GCNotes t;

    if (bytes < GCO_UNIT)
        return;
    gc_fresh_flush(rt);
    if (rt->gco.open.n == 0)
        return;
    rt->gco.closed = rt->gco.made;
    if ((c = gco_new(rt)) == NULL) {
        rt->gco.open.n = 0;
        gcr_lost(rt);
        return;
    }
    t = c->t;
    c->t = rt->gco.open;
    rt->gco.open = t;
    if (c->t.cap > c->t.n * 2 + 1024) {
        uint32_t *v = js_table_realloc(rt, c->t.v, (size_t)c->t.n * sizeof(*v));

        if (v != NULL) {
            c->t.v = v;
            c->t.cap = c->t.n;
        }
    }
    gco_append(rt, 0, c);
}

/* The kinds that can be members. Reads the first line of the object only. */
static inline bool gco_kind(const JSGCObjectHeader *gp)
{
    const JSObject *p = (const JSObject *)gp;

    switch (JS_GC_TYPE(gp)) {
    case JS_GC_OBJ_TYPE_VAR_REF:
    case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
        return true;
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        return !JS_IS_GONE(p) && JS_CLASS(p) != JS_CLASS_C_FUNCTION && JS_CLASS(p) != JS_CLASS_FINALIZATION_REGISTRY; /* that has any number of entries */
    default:
        return false;
    }
}

/* Whether what it holds is few enough to be looked at, and freed, in one go. */
static bool gco_is_small(const JSGCObjectHeader *gp)
{
    const JSObject *p = (const JSObject *)gp;

    if (JS_GC_TYPE(gp) != JS_GC_OBJ_TYPE_JS_OBJECT)
        return true;
    if (JS_SHAPE(p)->prop_count > GCO_BIG_SLOW)
        return false;
    switch (JS_CLASS(p)) {
    case JS_CLASS_ARRAY:
        return !JS_ARR_GENERIC(p) || js_array_held(p) <= GCO_BIG_SLOW;
    case JS_CLASS_ARGUMENTS:
    case JS_CLASS_MAPPED_ARGUMENTS:
        return p->u.array.count <= GCO_BIG_SLOW;
    case JS_CLASS_MAP:
    case JS_CLASS_SET:
    case JS_CLASS_WEAKMAP:
    case JS_CLASS_WEAKSET:
        return p->u.map_state == NULL || p->u.map_state->record_count <= GCO_BIG_SLOW;
    default:
        return true;
    }
}

/* Whether it can be a member. One that has a mark is in the table of the search of the whole heap (gcp_touch), or is garbage that this has found. */
static inline bool gco_fits(JSGCObjectHeader *gp)
{
    JSObject *p = (JSObject *)gp;

    if (JS_RC(gp) <= 0 || JS_GC_IN_ZCT(gp) || JS_GC_ENROLLED(gp) || JS_GC_MARK(gp) ||
        (QJS_HEAD8 ? GCO_IS_IN(GCO_RC(gp)) || (JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_JS_OBJECT && JS_RC_STAYS(gp)) : GCO_RC(gp) >= GCO_ALL))
        return false;
    if (likely(JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_JS_OBJECT)) {
        switch (JS_CLASS(p)) {
        case JS_CLASS_OBJECT:
        case JS_CLASS_BYTECODE_FUNCTION:
            return !JO_T(p)->free_mark && JS_SHAPE(p)->prop_count <= GCO_BIG;
        case JS_CLASS_ARRAY:
            return !JO_T(p)->free_mark && JS_SHAPE(p)->prop_count <= GCO_BIG && (!JS_ARR_GENERIC(p) || js_array_held(p) <= GCO_BIG);
        default:
            return !JO_T(p)->free_mark && gco_kind(gp) && gco_is_small(gp);
        }
    }
    if (JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_VAR_REF)
        return ((JSVarRef *)gp)->is_detached;
    return JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_ASYNC_FUNCTION;
}

/* How often it was looked at: GCO_AGES when it is old. Objects that nobody made a cohort of yet have 0, and so have those that were never looked at for lack of time. */
static inline int gco_age(const JSGCObjectHeader *gp)
{
    const JSObject *p = (const JSObject *)gp;

    return likely(JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_JS_OBJECT) ? (JO_T(p)->gc_old ? GCO_AGES : JO_T(p)->gc_live) :
        JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_VAR_REF ? ((const JSVarRef *)gp)->gc_age : ((const JSAsyncFunctionData *)gp)->gc_age;
}
static inline void gco_set_age(JSGCObjectHeader *gp, int age)
{
    JSObject *p = (JSObject *)gp;

    if (likely(JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_JS_OBJECT)) {
        JO_T(p)->gc_live = age == 1;
        JO_T(p)->gc_old = age == GCO_AGES;
    } else if (JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_VAR_REF) {
        ((JSVarRef *)gp)->gc_age = age;
    } else {
        ((JSAsyncFunctionData *)gp)->gc_age = age;
    }
}

/* A member holds `c`. It becomes one, too, unless it was looked at at this age or there are enough. So what dies together is looked at together, whichever
   cohort it is of: some objects are made old where they are made, and others when the nursery is emptied. */
static inline __attribute__((always_inline)) bool gco_join(JSRuntime *rt, JSGCObjectHeader *c, int r)
{
    if (rt->gco.n >= rt->gco.most || !gco_fits(c) || gco_age(c) > rt->gco.now)
        return false;
    rt->gco.m[rt->gco.n++] = c;
    if (JS_GC_TYPE(c) == JS_GC_OBJ_TYPE_JS_OBJECT)
        __builtin_prefetch(JS_SHAPE((JSObject *)c), 0, 3);
#if QJS_HEAD8
    GCO_RC(c) = gco_clean(c, r) | GCO_IN;
    js_gc_rc_down(c);
#else
    JS_REF_COUNT(c) = (r | GCO_IN) - 1;
#endif
    return true;
}
static no_inline void gco_zero_grow(JSRuntime *rt)
{
    uint32_t cap = rt->gco.zero_cap ? rt->gco.zero_cap * 2 : 1024;
    JSValue *t = js_table_realloc(rt, rt->gco.zero, cap * sizeof(*t));

    if (t == NULL) {
        rt->gco.failed = true;          /* all members are taken to live, and everything is counted again */
        rt->gco.zero_n = 0;
        return;
    }
    rt->gco.zero = t;
    rt->gco.zero_cap = cap;
}

enum { GCO_OUT, GCO_UNDO, GCO_LIVES };      /* out of the counts; back, for it cannot be done for all of them; back, for the holder lives */

/* One reference that a member holds; `v` is a counted value, a variable under the tag of an object. */
static inline __attribute__((always_inline)) bool gco_edge(JSRuntime *rt, JSValue v, const int op)
{
    JSGCObjectHeader *c = JS_VALUE_GET_PTR(v);
    int r = GCO_RC(c);

#if QJS_HEAD8
    if (op == GCO_OUT) {
        if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && !GCO_IS_IN(r) && (int16_t)r >= 0) {
            if (unlikely(JS_GC_ENROLLED(c)))
                return false;           /* its count is in the table of the search of the whole heap */
            if (gco_join(rt, c, r))
                return true;
        }
        GCO_RC(c) = r - 1;
        if (unlikely((r & 0xffff) == 1) && !js_rc_left(c) && !GCO_IS_IN(r)) {
            if (unlikely(rt->gco.zero_n == rt->gco.zero_cap))
                gco_zero_grow(rt);
            if (likely(!rt->gco.failed))
                rt->gco.zero[rt->gco.zero_n++] = v;
        }
        return true;
    }
    if (op == GCO_LIVES && GCO_IS_IN(r) && !(r & GCO_LIVE) && JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT) {
        r |= GCO_LIVE;
        rt->gco.stk[rt->gco.stk_n++] = c;
    }
    GCO_RC(c) = r + 1;
    if (unlikely((int16_t)(r + 1) == INT16_MIN))
        js_rc_over(c);
    return true;
#endif
    if (op == GCO_OUT) {
        if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && r < GCO_IN && r >= 0) {      /* below zero: a cell of the nursery */
            if (unlikely(JS_GC_ENROLLED(c)))
                return false;           /* its count is in the table of the search of the whole heap */
            if (gco_join(rt, c, r))
                return true;
        }
        JS_REF_COUNT(c) = r - 1;
        if (unlikely(r == 1)) {
            if (unlikely(rt->gco.zero_n == rt->gco.zero_cap))
                gco_zero_grow(rt);
            if (likely(!rt->gco.failed))
                rt->gco.zero[rt->gco.zero_n++] = v;
        }
        return true;
    }
    if (op == GCO_LIVES && r >= GCO_IN && !(r & GCO_LIVE)) {
        r |= GCO_LIVE;
        rt->gco.stk[rt->gco.stk_n++] = c;
    }
    JS_REF_COUNT(c) = r + 1;
    return true;
}

static no_inline void gco_undo(JSRuntime *rt, JSGCObjectHeader *gp, uint32_t end);
/* A prototype that is made when it is first asked for: only a reference to the realm belongs to that. */
static inline bool gco_plain_init(JSProperty *pr)
{
#if QJS_NAN_BOXING64
    return (pr->u.init & 3) == JS_AUTOINIT_ID_PROTOTYPE;
#else
    return (pr->u.init.realm_and_id & 3) == JS_AUTOINIT_ID_PROTOTYPE;
#endif
}

/* An object of a class that the host has made: what the engine itself holds for it are its properties, and its class marks the rest. */
static inline bool gco_hosts(JSObject *p) { return JS_CLASS(p) >= JS_CLASS_INIT_COUNT; }

static inline void gco_marks(JSRuntime *rt, JSGCObjectHeader *gp, JS_MarkFunc *f)
{
    JSClassGCMark *mark = rt->class_array[JS_CLASS((JSObject *)gp)].gc_mark;

    if (mark != NULL)
        mark(rt, JS_MKPTR(JS_TAG_OBJECT, gp), f);
}

/* All that `gp` holds but its shape and its bytecode, and what the class of a host marks. False, with GCO_OUT: it is not of a kind that this knows, or holds something that gco_edge refuses; then nothing
   has changed. `end`, with GCO_UNDO: only so many references. */
static inline __attribute__((always_inline)) bool gco_edges(JSRuntime *rt, JSGCObjectHeader *gp, const int op, uint32_t end)
{
    JSObject *p = (JSObject *)gp;
    JSShapeProperty *pr;
    uint32_t done = 0, noted = rt->gco.zero_n;
    int i, n;

#define GCO_EDGE(v) do { \
        if (op == GCO_UNDO && done == end) \
            return true; \
        if (!gco_edge(rt, v, op)) \
            goto refused; \
        done++; \
    } while (0)
    if (JS_GC_TYPE(gp) != JS_GC_OBJ_TYPE_JS_OBJECT) {
        if (JS_GC_TYPE(gp) != JS_GC_OBJ_TYPE_VAR_REF)
            return false;
        if (JS_VALUE_HAS_REF_COUNT(((JSVarRef *)gp)->value))
            GCO_EDGE(((JSVarRef *)gp)->value);
        return true;
    }
    if (JO_T(p)->has_weak_ref || (JS_CLASS(p) != JS_CLASS_OBJECT && JS_CLASS(p) != JS_CLASS_ARRAY && JS_CLASS(p) != JS_CLASS_BYTECODE_FUNCTION && !gco_hosts(p)))
        return false;
    pr = get_shape_prop(JS_SHAPE(p));
    n = JS_SHAPE(p)->prop_count;
    for (i = 0; i < n; i++) {
        if (likely(!(pr[i].flags & JS_PROP_TMASK))) {
            JSValue v = JS_PROPS(p)[i].u.value;

            if (JS_VALUE_HAS_REF_COUNT(v))
                GCO_EDGE(v);
        } else if ((pr[i].flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT && gco_plain_init(&JS_PROPS(p)[i]) &&
                   (op != GCO_OUT || JS_REF_COUNT(js_autoinit_get_realm(&JS_PROPS(p)[i])) > 1)) {
            if (op == GCO_UNDO && done == end)
                return true;
            JS_REF_COUNT(js_autoinit_get_realm(&JS_PROPS(p)[i])) += op == GCO_OUT ? -1 : 1;         /* the realm of its prototype, which more than this holds */
            done++;
        } else {
            goto refused;
        }
    }
    if (JS_CLASS(p) == JS_CLASS_ARRAY) {
        JSValue *e = JS_ARR_REFS_RD(p);

        if (e != NULL)
            JS_EACH_COUNTED(e, js_array_held(p), v, GCO_EDGE(v););
    } else if (JS_CLASS(p) == JS_CLASS_BYTECODE_FUNCTION) {
        JSVarRef **vr = p->u.func.var_refs;

        if (p->u.func.home_object != NULL)
            GCO_EDGE(JS_MKPTR(JS_TAG_OBJECT, p->u.func.home_object));
        if (vr != NULL)
            for (i = 0; i < p->u.func.function_bytecode->closure_var_count; i++)
                if (vr[i] != NULL)
                    GCO_EDGE(JS_MKPTR(JS_TAG_OBJECT, vr[i]));
    }
    return true;
refused:
    if (op == GCO_OUT) {
        gco_undo(rt, gp, done);
        if (rt->gco.zero_n > noted)
            rt->gco.zero_n = noted;     /* `gp` has them again, and lets go of them itself when it is garbage */
    }
    return false;
#undef GCO_EDGE
}
static no_inline void gco_undo(JSRuntime *rt, JSGCObjectHeader *gp, uint32_t end) { gco_edges(rt, gp, GCO_UNDO, end); }

/* The marks for what gco_edges does not know: only the members among what it holds are out of the counts. The shape and the bytecode are none. */
static void gco_out(JSRuntime *rt, JSGCObjectHeader *c)
{
    int r = GCO_RC(c);

    if (QJS_HEAD8 && js_rc_whole(c))
        return;                         /* a context or a shape */
    if (GCO_IS_IN(r))
        js_gc_rc_down(c);
    else if (JS_RC16(c) >= 0)
        gco_join(rt, c, r);
}
static void gco_in(JSRuntime *rt, JSGCObjectHeader *c)
{
    if (!(QJS_HEAD8 && js_rc_whole(c)) && GCO_IS_IN(GCO_RC(c)))
        gco_edge(rt, JS_MKPTR(JS_TAG_OBJECT, c), GCO_LIVES);
}
static void gco_again(JSRuntime *rt, JSGCObjectHeader *c)
{
    if (!(QJS_HEAD8 && js_rc_whole(c)) && GCO_IS_IN(GCO_RC(c)))
        js_gc_rc_up(c);
}
static no_inline void gco_other(JSRuntime *rt, JSGCObjectHeader *p, JS_MarkFunc *f)
{
    if (!mark_children_as(rt, p, f, false))
        mark_children(rt, p, f);
}
static inline void gco_back(JSRuntime *rt, JSGCObjectHeader *p)
{
    int r = GCO_RC(p);

    if (likely(r & GCO_ALL)) {
        gco_edges(rt, p, GCO_LIVES, 0);
        if (unlikely(gco_is_host(p, r)))
            gco_marks(rt, p, gco_in);
    } else
        gco_other(rt, p, gco_in);
}

/* `p` is dead, and all that it held is out of the counts: its memory is given back, and its shape and bytecode let go. */
static inline void gco_drop(JSRuntime *rt, JSGCObjectHeader *gp, JSFreeAcc *acc)
{
    assert(!JS_GC_IN_ZCT(gp));          /* else it is in a list of what waits to be freed */
    JSObject *p = (JSObject *)gp;

    if (JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_JS_OBJECT) {
        JSShape *sh = JS_SHAPE(p);

        if (JS_SHAPE_OUTGROWN(sh))
            js_free_block_acc(rt, JS_PROPS(p), acc);
        if (JS_CLASS(p) == JS_CLASS_ARRAY) {
            if (!JS_VALUES_INSIDE(p) && JS_ARR_RAW(p) != NULL)
                js_free_block_acc(rt, JS_ARR_RAW(p), acc);
        } else if (JS_CLASS(p) == JS_CLASS_BYTECODE_FUNCTION) {
            JSFunctionBytecode *b = p->u.func.function_bytecode;

#if QJS_JIT
            if (b->jit_self == p)
                b->jit_self = NULL;
#endif
            if (p->u.func.var_refs != NULL && !JS_REFS_INSIDE(p))
                js_free_block_acc(rt, p->u.func.var_refs, acc);
            JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b));
        }
        /* last: the class of the object may be read from it */
        if (unlikely(--JS_REF_COUNT(sh) <= 0))
            js_free_shape0(rt, sh);
    }
    js_free_block_acc(rt, gp, acc);
}

static bool gco_room(JSRuntime *rt, uint32_t n)
{
    JSGCObjectHeader **m, **s;

    if (n <= rt->gco.cap)
        return true;
    n += n / 2;
    if ((m = js_table_realloc(rt, rt->gco.m, n * sizeof(*m))) == NULL)
        return false;
    rt->gco.m = m;
    if ((s = js_table_realloc(rt, rt->gco.stk, n * sizeof(*s))) == NULL)
        return false;
    rt->gco.stk = s;
    rt->gco.cap = n;
    return true;
}

#define GCO_PART(k) do { uint64_t c_ = js_cycles(); rt->gco.st_part[k] += c_ - part_t; part_t = c_; } while (0)
#define GCO_PF(i, k, w) do { if ((i) + (k) < n) __builtin_prefetch(js_rc(m[(i) + (k)]), w, 3); } while (0)

/* The finalizers of the dead objects of the host. Each lets go of what its class marks, which is counted again for that, and all members are still in place and have
   their marks: no count of one falls to zero. */
static no_inline void gco_finalize(JSRuntime *rt, uint32_t n)
{
    JSGCObjectHeader **m = rt->gco.m;
    uint32_t i;

    for (i = 0; i < n; i++)
        if (gco_is_host(m[i], GCO_RC(m[i])) && !(GCO_RC(m[i]) & GCO_LIVE)) {
            JS_SET_GC_MARK(m[i], 1);
            gco_marks(rt, m[i], gco_again);
#if QJS_HEAD8
        } else if (gco_is_host(m[i], GCO_RC(m[i]))) {
            GCO_RC(m[i]) &= ~GCO_HOST;          /* JSObjHead.free_mark, which the finalizers look at */
#endif
        }
    rt->gc_phase = JS_GC_PHASE_REMOVE_CYCLES;       /* JS_IsLiveObject, and what is no member and loses its last reference is parked */
    rt->gcp.freeing = true;
    for (i = 0; i < n; i++)
        if (gco_is_host(m[i], GCO_RC(m[i])) && !(GCO_RC(m[i]) & GCO_LIVE)) {
            JSObject *p = (JSObject *)m[i];
            JSClassFinalizer *f = rt->class_array[JS_CLASS(p)].finalizer;

            JO_T(p)->free_mark = 1;
            if (f != NULL)
                f(rt, JS_MKPTR(JS_TAG_OBJECT, p));
            p->u.opaque = NULL;
        }
    rt->gc_phase = JS_GC_PHASE_NONE;
    rt->gcp.freeing = false;
}

/* Frees the garbage gco.stk[0 .. n), as gc_free_cycles does. What it held that is no garbage of this search and has no reference left is parked or put
   aside for a later piece (js_free_value_rt_slow). */
static no_inline void gco_free(JSRuntime *rt, uint32_t n)
{
    JSGCObjectHeader **m = rt->gco.stk;
    uint32_t i;

    assert(rt->gc_shells == NULL || rt->gcp.phase >= GCP_FREE);
    rt->gc_phase = JS_GC_PHASE_REMOVE_CYCLES;
    rt->gcp.freeing = true;
    for (i = 0; i < n; i++) {
        if (i + 1 < n)
            __builtin_prefetch(m[i + 1]);
        free_object(rt, (JSObject *)m[i]);
    }
    rt->gc_phase = JS_GC_PHASE_NONE;
    rt->gcp.freeing = false;
    /* those of a search of the whole heap can still be named by garbage of it */
    while (rt->gcp.phase < GCP_FREE && gc_shell_free(rt))
        ;
}

/* The members gco.m[0 .. n), whose counts are without the references of members, are looked at. What lives gets the age `age`, and what is garbage is freed. Returns how
   many that were. */
static no_inline uint32_t gco_trial(JSRuntime *rt, uint32_t n, int age, uint32_t other, uint32_t hosts)
{
    JSGCObjectHeader **m = rt->gco.m;
    uint32_t i, k, dead = 0, slow = 0, free = 0;
    JSFreeAcc acc = { 0 };
    uint64_t part_t = js_cycles();

    GC_TRACE_LOOKED(n);
    rt->gco.stk_n = 0;
    /* for the variables that are noted below: without memory all members live, which is decided here */
    while (other != 0 && !rt->gco.failed && rt->gco.zero_cap - rt->gco.zero_n < other)
        gco_zero_grow(rt);
    for (i = 0; i < n; i++) {
        int r = GCO_RC(m[i]);

        GCO_PF(i, 12, 1);
        if ((!gco_held(m[i], r) && likely(!rt->gco.failed)) || (r & GCO_LIVE))
            continue;
        GCO_RC(m[i]) = r | GCO_LIVE;
        gco_back(rt, m[i]);
        while (rt->gco.stk_n != 0)
            gco_back(rt, rt->gco.stk[--rt->gco.stk_n]);
    }
    GCO_PART(1);
#if QJS_HEAD8
    /* The marks are no part of the count here. One reference more keeps the dead ones off zero while the finalizers run and those without GCO_ALL are freed. */
    const bool more = other != 0 || hosts != 0;

    for (i = 0; more && i < n; i++)
        if (!(GCO_RC(m[i]) & GCO_LIVE))
            JS_RC16(m[i])++;
#endif
    /* Of the dead ones without GCO_ALL each reference to a member is counted again: they let go of it themselves. */
    for (i = 0; other != 0 && i < n; i++)
        if (!(GCO_RC(m[i]) & (GCO_ALL | GCO_LIVE)))
            gco_other(rt, m[i], gco_again);
    if (hosts != 0)
        gco_finalize(rt, n);
    for (i = k = 0; other != 0 && i < n; i++) {
        JSGCObjectHeader *p = m[i];
        int r = GCO_RC(p);

        if (r & (GCO_ALL | GCO_LIVE)) {
            m[k++] = p;
            continue;
        }
        slow++;
#if QJS_HEAD8
        r--;
#endif
        GCO_RC(p) = gco_clean(p, r);
        if (!gco_held(p, r) && JS_GC_TYPE(p) != JS_GC_OBJ_TYPE_JS_OBJECT) {
            /* a variable that only those with GCO_ALL held: nobody lets go of it, so it goes with what is noted below */
            assert(JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_VAR_REF);
            if (likely(rt->gco.zero_n < rt->gco.zero_cap))
                rt->gco.zero[rt->gco.zero_n++] = JS_MKPTR(JS_TAG_OBJECT, p);
            continue;
        }
        JS_SET_GC_MARK(p, 1);
        if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT) {
            JO_T(((JSObject *)p))->gc_cut = 0;
            rt->gco.stk[free++] = p;
        }                               /* any other goes with the last object that holds it */
    }
    if (slow != 0) {
        n = k;
        gco_free(rt, free);             /* what else loses its last reference by that is parked until the next reconcile */
    }
#if QJS_HEAD8
    for (i = 0; more && i < n; i++)
        if (!(GCO_RC(m[i]) & GCO_LIVE))
            JS_RC16(m[i])--;
#endif
    GCO_PART(2);
    /* The registers are pinned: whatever falls to zero is freed at once, as in the reconcile that this is part of. */
    rt->drc_in_reconcile = 1;
    rt->gc_phase = JS_GC_PHASE_DECREF;
    for (i = 0; i < n; i++) {
        JSGCObjectHeader *p = m[i];
        int r = GCO_RC(p);

        GCO_PF(i, 12, 1);
        if (r & GCO_LIVE) {
            GCO_RC(p) = gco_clean(p, r);
            gco_set_age(p, age);
            if (age < GCO_AGES)
                gcr_add(rt, &rt->gco.next, gcr_of(p));
            continue;
        }
        dead++;
        gco_drop(rt, p, &acc);
    }
    GCO_PART(4);
    /* What only the dead held: each once, also if it was noted more often. */
    for (i = k = 0; i < rt->gco.zero_n; i++) {
        JSValue v = rt->gco.zero[i];

        if (JS_RC(JS_VALUE_GET_PTR(v)) != 0)
            continue;
        JS_RC16(JS_VALUE_GET_PTR(v)) = 1;
        rt->gco.zero[k++] = v;
    }
    for (i = 0; i < k; i++) {
        JSValue v = rt->gco.zero[i];

        /* a variable of a frame that still runs has no type of its own */
        if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT &&
            (JS_GC_TYPE(JS_VALUE_GET_PTR(v)) == JS_GC_OBJ_TYPE_VAR_REF || JS_GC_TYPE(JS_VALUE_GET_PTR(v)) == JS_GC_OBJ_NONE))
            free_var_ref(rt, JS_VALUE_GET_PTR(v));
        else
            JS_FreeValueRT(rt, v);
    }
    rt->gco.zero_n = 0;
    rt->malloc_state.malloc_count -= acc.count;
    rt->malloc_state.malloc_size -= acc.size;
    rt->gc_phase = JS_GC_PHASE_NONE;
    GCO_PART(5);
    if (gcp_busy(rt))
        gcp_dead_free(rt);          /* still as a part of the reconcile: in pieces, and what falls to zero is hidden until it is freed */
    rt->drc_in_reconcile = 0;
    GCO_PART(6);
    return dead + slow;
}

/* So much has to be made old after a cohort of this age before it is looked at. */
static inline uint64_t gco_need(JSRuntime *rt, int age) { return age == 0 ? rt->gco.wait : (uint64_t)rt->gco.wait * GCO_OLDER; }

/* About gco.max objects of this age are looked at: the oldest first, each with what it reaches. */
static void gco_look(JSRuntime *rt, int age)
{
    GCOCohort *c;
    JSGCObjectHeader *c0;
    uint32_t i = 0, n, dead, live, other = 0, hosts = 0, max = rt->gco.max;
    uint64_t t = js_cycles();

    if (!gco_room(rt, max * 2))
        return;
    rt->gco.n = rt->gco.zero_n = rt->gco.next.n = 0;
    rt->gco.failed = false;
    rt->gco.most = max * 2;
    rt->gco.now = age;
    while (rt->gco.n < max && (c = rt->gco.age[age].first) != NULL && rt->gco.made - c->stamp >= gco_need(rt, age)) {
        while (c->at < c->t.n && rt->gco.n < max) {
            const uint32_t *at = c->t.v + c->at++;
            JSGCObjectHeader *p;
            int has;

            if (c->at + 16 < c->t.n)
                gcr_ahead(rt, at[16], at[8]);
            p = gcr_object(rt, *at);
            if (p == NULL || GCO_IS_IN(GCO_RC(p)))
                continue;
            /* what was made at the place of another object has a number of its own in a cohort of its age */
            has = gco_age(p);
            if (has != age && (has > age || !c->unseen))
                continue;
            if (unlikely(!gco_fits(p))) {
                if (!JS_GC_ENROLLED(p))
                    gco_set_age(p, GCO_AGES);
                continue;
            }
            GCO_RC(p) = gco_clean(p, GCO_RC(p)) | GCO_IN;
            rt->gco.m[rt->gco.n++] = p;
            for (; i < rt->gco.n; i++) {
                if (i + 4 < rt->gco.n && JS_GC_TYPE(rt->gco.m[i + 4]) == JS_GC_OBJ_TYPE_JS_OBJECT)
                    __builtin_prefetch(JS_SHAPE((JSObject *)rt->gco.m[i + 4]), 0, 3);
                c0 = rt->gco.m[i];
                if (likely(gco_edges(rt, c0, GCO_OUT, 0))) {
                    GCO_RC(c0) |= GCO_ALL;
                    if (JS_GC_TYPE(c0) == JS_GC_OBJ_TYPE_JS_OBJECT && unlikely(gco_hosts((JSObject *)c0))) {
                        GCO_RC(c0) |= GCO_HOST;
                        hosts++;
                        gco_marks(rt, c0, gco_out);
                    }
                } else {
                    other++;
                    gco_other(rt, c0, gco_out);
                }
            }
        }
        if (c->at < c->t.n)
            break;
        rt->gco.age[age].first = c->next;
        if (c->next == NULL)
            rt->gco.age[age].last = NULL;
        gco_retire(rt, c);
    }
    if ((n = rt->gco.n) == 0)
        return;
    rt->gco.st_part[0] += js_cycles() - t;
    dead = gco_trial(rt, n, age + 1, other, hosts);
    live = n - dead;
    rt->gco.st_n[age]++;
    rt->gco.st_seen[age] += n;
    rt->gco.st_dead[age] += dead;
    /* what lives waits for the next time together with what was looked at before it */
    if (age + 1 < GCO_AGES && rt->gco.next.n != 0) {
        const GCNotes *next = &rt->gco.next;

        c = rt->gco.age[age + 1].last;
        if ((c == NULL || c->unseen || c->t.n + live > max || rt->gco.made - c->born > gco_need(rt, age + 1) / 2) && (c = gco_new(rt)) != NULL)
            gco_append(rt, age + 1, c);
        if (c != NULL) {
            for (i = 0; i < next->n; i++)
                gcr_add(rt, &c->t, next->v[i]);
            c->stamp = rt->gco.made;
        } else {
            gcr_lost(rt);
        }
    }
    if (age == 1)
        rt->gco.late = dead > n / 8;
    if (age == 0) {                     /* y_site_eval */
        rt->gco.pass = dead > n / 64 ? 0 : min_int(rt->gco.pass * 2 + 1, rt->gco.late || rt->gco.hidden ? GCO_PASS : GCO_PASS_MOST);
        rt->gco.passes = rt->gco.pass;
        if (dead > n / 4)
            rt->gco.die = true;
        else if (dead < n / 16)
            rt->gco.die = false;
        if (dead > n / 2)
            rt->gco.soon = true;
        else if (dead < n / 4)
            rt->gco.soon = false;
    }
    if (age == 0 && !rt->gco.fixed) {
        /* Little garbage: it was too early, or there is none. Most of it garbage: that could have been found sooner. */
        size_t longest = min_int64(GCO_AGE_MAX, max_int64(GCO_AGE_MIN, js_old_size(rt) / 2));

        if (dead < n / 8)
            rt->gco.wait += rt->gco.wait / 2;
        else if (dead > n / 2)
            rt->gco.wait -= rt->gco.wait / 16;
        rt->gco.wait = max_int64(GCO_AGE_MIN, min_int64(rt->gco.wait, longest));
    }
    t = js_cycles() - t;
    rt->gco.st_t += t;
    rt->gco.st_look_t += t;
    if (t > rt->gco.st_most)
        rt->gco.st_most = t;
    if (n >= max || t > rt->gcp.slice) {
        uint64_t k = (uint64_t)n * rt->gcp.slice / (t + 1);

        max = k < max / 2 ? max / 2 : k > (uint64_t)max * 2 ? max * 2 : (uint32_t)k;
        rt->gco.max = max < GCO_MAX_MIN ? GCO_MAX_MIN : max > GCO_MAX_MAX ? GCO_MAX_MAX : max;
    }
}

/* So much was made old since the first cohort of this age became due that nobody has come to yet: 0 if none is due. */
static size_t gco_behind(JSRuntime *rt, int age)
{
    const GCOCohort *c = rt->gco.age[age].first;
    uint64_t by;

    if (c == NULL || (by = rt->gco.made - c->stamp) < gco_need(rt, age))
        return 0;
    return by - gco_need(rt, age) + 1;
}
/* The first cohort of this age is old, unseen; where garbage is found late, it waits for the second look. */
static void gco_skip(JSRuntime *rt, int age)
{
    GCOCohort *c = rt->gco.age[age].first;

    rt->gco.age[age].first = c->next;
    if (c->next == NULL)
        rt->gco.age[age].last = NULL;
    if (rt->gco.late && age + 1 < GCO_AGES) {
        c->next = NULL;
        c->unseen = true;
        c->born = c->stamp = rt->gco.made;
        gco_append(rt, age + 1, c);
        return;
    }
    rt->gco.all = true;                 /* its objects do not have the age of old ones */
    gco_retire(rt, c);
}
static bool gco_wants(JSRuntime *rt)
{
    int age;

    for (age = 0; age < GCO_AGES; age++)
        if (gco_behind(rt, age) != 0)
            return true;
    return false;
}

/* In a reconcile, the nursery empty, the registers pinned and nothing parked. This has what is left of the reconcile's time, and once a piece. When too much waits
   it goes on until it has looked at more than was made old since the last time: then no more than that piles up, however fast the program is. */
static void gco_in_reconcile(JSRuntime *rt)
{
    size_t looked = 0, much = max_int64(GCO_MUCH, js_old_size(rt) / 4), behind;
    uint64_t end = js_cycles() + rt->gcp.slice * 3, own = js_cycles() + rt->gcp.slice / 2;
    const uint64_t from = js_cycles();
    bool whole = rt->gcp.phase != GCP_IDLE;     /* a search of the whole heap takes the time of the pieces: this has some of its own then, or it would fall behind */
    uint64_t seen;
    int age;

    gco_close(rt);
    if (!gcp_able(rt) || rt->gcp.ending)
        return;
    for (age = 0; age < GCO_AGES; ) {
        if ((behind = gco_behind(rt, age)) == 0) {
            age++;
            continue;
        }
        if (age == 0 && rt->gco.passes != 0 && !rt->gco.fixed && !gcp_small) {
            rt->gco.passes--;
            gco_skip(rt, 0);
            continue;
        }
        if (whole ? js_cycles() >= own : gcp_over(rt)) {
            /* the reconcile itself has taken the time: once in a row it can wait */
            if (looked == 0 && behind < much && !rt->gco.waited && !whole) {
                rt->gco.waited = true;
                return;
            }
            if (looked != 0 && (behind < much || !rt->gco.die || looked > rt->gco.fresh * 2 || (js_cycles() > end && behind < much * 2)))
                break;
        }
        seen = rt->gco.st_seen[age];
        gco_look(rt, age);
        looked += (rt->gco.st_seen[age] - seen + 1) * 64;       /* about so many bytes */
    }
    rt->gco.waited = false;
#if QJS_EMBED
    if (looked != 0)
        js_embed_collected(rt, false, js__hrtime_ns() - (js_cycles() - from) / 3, js_cycles() - from);
#endif
    /* What was made old of late lives: to look at all of it would be long stops for nothing. It counts as old, where the search of the whole heap finds what dies. */
    if (!rt->gco.die && !rt->gco.fixed)
        while (gco_behind(rt, 0) >= much)
            gco_skip(rt, 0);
}

static void gco_begin(JSRuntime *rt)
{
    int i;

    if (rt->gco.on)
        return;
    for (i = 0; i < GCO_AGES; i++)
        rt->gco.age[i].first = rt->gco.age[i].last = NULL;
    gco_dbg = js_env("GCO_DBG") != NULL;

    rt->gco.wait = (size_t)(js_env("GCO_W") ? atoi(js_env("GCO_W")) : gcp_small ? 0 : 4) << 20;
    rt->gco.fixed = js_env("GCO_W") != NULL;
    rt->gco.max = 8000;
    rt->gco.rare = GCO_RARE;
    rt->gco.whole = rt->gco.made + rt->gco.taken;
    if (js_env("GCO_MAXN")) gco_max_max = atoi(js_env("GCO_MAXN"));
    rt->gco.on = true;
    gco_whole(rt);                      /* what there is may be of any age */
}

static void gco_note_stop(JSRuntime *rt, uint64_t t)
{
    int i = 0;

    while (i < 7 && t > (uint64_t)3000000 << i)
        i++;
    rt->gco.st_stops[i]++;
    rt->gco.st_rec += t;
    rt->gco.st_young_t += rt->gcp.young_t;
    if (t > rt->gco.st_young)
        rt->gco.st_young = t;
    if (gco_dbg && t > 15000000)
        fprintf(stderr, "held: stop %.2f ms: nursery %.2f (%u of %u lived), freeing %u parked %.2f, looks %.2f, room %u\n", t / 3e6, rt->gcp.young_t / 3e6, rt->gco.st_young_n,
                rt->gco.st_young_c, rt->gco.st_dead_n, rt->gco.st_dead_t / 3e6, rt->gco.st_look_t / 3e6, rt->nursery ? rt->nursery->max : 0);
}

static void gco_stats(JSRuntime *rt)
{
    int i;

    if (!rt->gco.on)
        return;
    {
        static const char *const what[] = { "find", "live", "special", "-", "free", "let go", "rest" };
        fprintf(stderr, "gc age parts, G cycles: nursery %.3f, parked %.3f (%" PRIu64 " objects)", rt->gco.st_young_t / 1e9, rt->gco.st_dead_all / 1e9, rt->gco.st_dead_nall);
        for (i = 0; i < 7; i++)
            fprintf(stderr, ", %s %.3f", what[i], rt->gco.st_part[i] / 1e9);
        fprintf(stderr, "\n");
    }
    fprintf(stderr, "gc age stops up to 1 2 4 8 ... ms:");
    for (i = 0; i < 8; i++)
        fprintf(stderr, " %" PRIu64, rt->gco.st_stops[i]);
    fprintf(stderr, "; longest %.2f ms, all %.3f G, of it nursery %.3f G; its room now %u chunks\n", rt->gco.st_young / 3e6, rt->gco.st_rec / 1e9, rt->gco.st_young_t / 1e9, rt->nursery ? rt->nursery->max : 0);
    for (i = 0; i < GCO_AGES; i++)
        fprintf(stderr, "gc age %d: %" PRIu64 " looks, %" PRIu64 " objects, %" PRIu64 " garbage\n", i, rt->gco.st_n[i], rt->gco.st_seen[i], rt->gco.st_dead[i]);
    fprintf(stderr, "gc ages: %.3f G cycles, longest %.2f ms, made old %.1f MB, wait %.1f MB, at most %u objects\n", (double)rt->gco.st_t / 1e9,
            (double)rt->gco.st_most / 3e6, (double)rt->gco.made / 1048576, (double)rt->gco.wait / 1048576, rt->gco.max);
}
