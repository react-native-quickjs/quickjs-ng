/* Every object that the collector knows. There is no list of them.

   An object lies in a block of an arena, in a cell of a chunk of the nursery, or in a block of its own (JSGCBlock), and each of these has a place in one table
   (rt->box, gcb_put). What kind of object a block holds is in its header, JS_GC_OBJ_NONE for anything else, and which cells of a chunk hold old objects is in
   its bits. So a walk goes from place to place and from cell to cell. It may stop and go on later, or free what it comes to: a place that was given up
   meanwhile is empty, or has something else.

   Objects of the kinds that a search by age looks at are noted when they are made (rt->fresh) or made old, each with a number of 32 bits that says where it is.
   Such a number may outlive its object: then it leads to nothing, or to another object that came there, and that is as good as any. */

typedef struct GCBox {          /* what is at a place */
    uint8_t *first;             /* the object of the first cell */
    uint32_t size, n;           /* from cell to cell, and how many there are */
    uint32_t *base;             /* the number of the first cell in the table of a search of the whole heap, 0: it has none */
    const uint64_t *occ;        /* the cells in use, for a chunk */
} GCBox;

static inline __attribute__((always_inline)) bool gc_box(JSRuntime *rt, uint32_t slot, GCBox *b)
{
    const uintptr_t e = rt->box[slot];

    switch (GCB_KIND(e)) {
    case GCB_OBJS: {
        JSArena *ar = GCB_PTR(e);

        b->first = ar->blocks + offsetof(JSMallocBlockHeader, user_data);
        b->size = arena_block_sizes[ar->block_size_idx];
        b->n = ar->n_blocks;
        b->base = &ar->base;
        b->occ = NULL;
        return true;
    }
    case GCB_CHUNK: {
        YChunk *c = GCB_PTR(e);
        YSide *sd = Y_SIDE_OF(c);

        b->first = (uint8_t *)c + 64 + offsetof(JSMallocBlockHeader, user_data);
        b->size = sd->stride;
        b->n = sd->n;
        b->base = &sd->base;
        b->occ = Y_OCC_OF(c);
        return true;
    }
    case GCB_BLOCK: {
        JSGCBlock *g = GCB_PTR(e);

        b->first = g->head.user_data;
        b->size = 0;
        b->n = 1;
        b->base = &g->base;
        b->occ = NULL;
        return true;
    }
#if QJS_HEAD8
    case GCB_OBJ_PAGE: {
        JSObjPage *g = GCB_PTR(e);

        b->first = (uint8_t *)(om_block(g, 0) + 1);
        b->size = g->block_size;
        b->n = g->n_blocks;
        b->base = &g->base;
        b->occ = NULL;
        return true;
    }
#endif
    default:
        return false;
    }
}

/* A variable of a frame that runs belongs to that. Most have no type, but one that was detached before keeps its own. */
static inline bool gc_is_object(const void *p)
{
    const unsigned int type = JS_GC_TYPE(p);

    return type != JS_GC_OBJ_NONE && !(type == JS_GC_OBJ_TYPE_VAR_REF && !((const JSVarRef *)p)->is_detached && !((const JSVarRef *)p)->is_coro);
}

/* The object of the first cell from *cell on that has one, and *cell is its number; NULL when there is none. A cell that stayed in the nursery is none.
   `marked`: only one with the mark. */
static inline __attribute__((always_inline)) JSGCObjectHeader *gc_box_obj_if(const GCBox *b, uint32_t *cell, bool marked)
{
    uint32_t i;

    for (i = *cell; i < b->n; i++) {
        uint8_t *p;

        if (b->occ != NULL && (i = y_occ_next(b->occ, i, b->n, 0)) >= b->n)
            break;
        p = b->first + (size_t)i * b->size;
        if (marked && !JS_GC_MARK(p))
            continue;
        if (gc_is_object(p) && !(b->occ != NULL && Y_KIND(p) == 0x80)) {
            *cell = i;
            return (JSGCObjectHeader *)p;
        }
    }
    *cell = b->n;
    return NULL;
}

static inline __attribute__((always_inline)) JSGCObjectHeader *gc_box_obj(const GCBox *b, uint32_t *cell) { return gc_box_obj_if(b, cell, false); }

/* ---- the numbers of objects ---- */

#define GCR_CELL  0x80000000u   /* of a chunk of the nursery: its number in the range, and GCR_CELL_BITS for the cell; else the place, and GCR_BLOCK_BITS for the block */
#define GCR_CELL_BITS  12
#define GCR_BLOCK_BITS 8
_Static_assert((65536 / Y_CELL_MIN) <= 1 << GCR_CELL_BITS && Y_REGION_SZ / 65536 <= 1 << (31 - GCR_CELL_BITS), "a cell's number fits");
_Static_assert((JS_ARENA_SIZE - sizeof(JSArena)) / Y_CELL_MIN < 1 << GCR_BLOCK_BITS && GCB_MAX <= 1 << (31 - GCR_BLOCK_BITS), "and a block's");

static inline JSArena *gc_arena_of(const void *p)
{
    const JSMallocBlockHeader *b = js_rc(p);

    return (JSArena *)((uint8_t *)b - (size_t)arena_block_sizes[b->block_size_idx] * b->u.block_idx - sizeof(JSArena));
}
static inline uint32_t gcr_of_cell(const void *p)
{
    const YChunk *c = Y_CHUNK_OF(p);

    return GCR_CELL | (uint32_t)(((uintptr_t)c - (uintptr_t)Y_BASE) >> 16) << GCR_CELL_BITS | y_cell_index(c, p);
}
/* Whether it is a cell of the nursery's range */
static inline bool gc_is_cell(const void *p)
{
#if QJS_HEAD8
    if (js_is_obj(p))
        return Y_REG(p);
#endif
    return Y_IS_CELL(js_rc(p)->u.block_idx);
}
static inline uint32_t gcr_of(const void *p)
{
    const unsigned int idx = js_rc(p)->u.block_idx;

#if QJS_HEAD8
    if (js_is_obj(p) && !Y_REG(p))
        return om_page_of(p)->slot << GCR_BLOCK_BITS | om_index(om_page_of(p), p);
#endif
    if (gc_is_cell(p))
        return gcr_of_cell(p);
    if (idx == JS_ARENA_FREE_NIL)
        return gc_block_of(p)->slot << GCR_BLOCK_BITS;
    return gc_arena_of(p)->slot << GCR_BLOCK_BITS | idx;
}
/* Where the number leads to; what is there may be anything. NULL: nowhere. */
static inline void *gcr_where(JSRuntime *rt, uint32_t r)
{
    uintptr_t e;

    if (r & GCR_CELL) {
        YChunk *c = (YChunk *)((uintptr_t)Y_BASE + ((uintptr_t)(r & ~GCR_CELL) >> GCR_CELL_BITS << 16));
        const YSide *sd = Y_SIDE_OF(c);

        /* the chunk can have larger cells by now, and fewer */
        return (r & ((1 << GCR_CELL_BITS) - 1)) < sd->n ? (uint8_t *)c + 64 + (size_t)(r & ((1 << GCR_CELL_BITS) - 1)) * sd->stride + offsetof(JSMallocBlockHeader, user_data) : NULL;
    }
    e = rt->box[r >> GCR_BLOCK_BITS];
    if (GCB_KIND(e) == GCB_OBJS) {
        JSArena *ar = GCB_PTR(e);

        return (r & ((1 << GCR_BLOCK_BITS) - 1)) < ar->n_blocks ? ar->blocks + (size_t)(r & ((1 << GCR_BLOCK_BITS) - 1)) * arena_block_sizes[ar->block_size_idx] + offsetof(JSMallocBlockHeader, user_data) : NULL;
    }
#if QJS_HEAD8
    if (GCB_KIND(e) == GCB_OBJ_PAGE) {
        JSObjPage *g = GCB_PTR(e);

        return (r & ((1 << GCR_BLOCK_BITS) - 1)) < g->n_blocks ? om_block(g, r & ((1 << GCR_BLOCK_BITS) - 1)) + 1 : NULL;
    }
#endif
    return GCB_KIND(e) == GCB_BLOCK ? ((JSGCBlock *)GCB_PTR(e))->head.user_data : NULL;
}
/* The kinds of objects that are noted. Any other can only be found by a walk. */
static inline bool gc_noted_kind(unsigned int type)
{
    return type == JS_GC_OBJ_TYPE_JS_OBJECT || type == JS_GC_OBJ_TYPE_VAR_REF || type == JS_GC_OBJ_TYPE_ASYNC_FUNCTION;
}
/* The object that is there now, of a kind that is noted, or NULL. */
static inline JSGCObjectHeader *gcr_object(JSRuntime *rt, uint32_t r)
{
    uint8_t *p = gcr_where(rt, r);

    if (p == NULL)
        return NULL;
    if (r & GCR_CELL) {
        const YChunk *c = Y_CHUNK_OF(p);

        if (!(Y_OCC_OF(c)[(r & ((1 << GCR_CELL_BITS) - 1)) / 64] >> (r % 64) & 1) || Y_KIND(p) == 0x80)
            return NULL;
    }
    return gc_noted_kind(JS_GC_TYPE(p)) && gc_is_object(p) ? (JSGCObjectHeader *)p : NULL;
}
static inline void gcr_ahead(JSRuntime *rt, uint32_t far, uint32_t near)
{
    void *p;

    if (!(far & GCR_CELL))
        __builtin_prefetch(GCB_PTR(rt->box[far >> GCR_BLOCK_BITS]), 0, 3);
    if ((p = gcr_where(rt, near)) != NULL)
        __builtin_prefetch(js_rc(p), 1, 3);
}

/* Without memory to note an object, all are looked at the next time. */
static no_inline void gcr_lost(JSRuntime *rt)
{
    rt->gco.all = true;
    if (!rt->gcp.on)
        rt->gc_need_full = true;
}
static no_inline bool gcr_grow(JSRuntime *rt, GCNotes *t)
{
    uint32_t cap = t->cap ? t->cap * 2 : 1024;
    uint32_t *v = js_table_realloc(rt, t->v, (size_t)cap * sizeof(*v));

    if (v == NULL) {
        gcr_lost(rt);
        return false;
    }
    t->v = v;
    t->cap = cap;
    return true;
}
static inline void gcr_add(JSRuntime *rt, GCNotes *t, uint32_t r)
{
    if (likely(t->n < t->cap) || gcr_grow(rt, t))
        t->v[t->n++] = r;
}
static void gcr_free(JSRuntime *rt, GCNotes *t)
{
    js_table_free(rt, t->v);
    t->v = NULL;
    t->n = t->cap = 0;
}

/* A walk comes to the arena of `p` from now on. */
static inline void gcb_has_objects(JSRuntime *rt, const void *p)
{
    const unsigned int idx = js_rc(p)->u.block_idx;

#if QJS_HEAD8
    if (js_is_obj(p))
        return;                 /* its page is known from the start */
#endif
    if (idx < Y_CHUNK_IDX) {
        JSArena *ar = gc_arena_of(p);

        if (unlikely(!ar->has_objs)) {
            ar->has_objs = true;
            rt->box[ar->slot] |= GCB_OBJS;
        }
    }
}

/* What was made since the last time gets its numbers. */
static no_inline void gc_fresh_flush(JSRuntime *rt)
{
    uint32_t i, n = rt->fresh_n;

    rt->fresh_n = 0;
    for (i = 0; i < n; i++) {
        void *p = rt->fresh[i];

        if (i + 16 < n) {
            const void *near = rt->fresh[i + 8];

            __builtin_prefetch(js_rc(rt->fresh[i + 16]), 0, 3);
#if QJS_HEAD8
            __builtin_prefetch(&om_page_of(near)->slot, 0, 3);      /* of the kinds that are noted, nearly all are objects */
#else
            if (js_rc(near)->u.block_idx < Y_CHUNK_IDX && js_rc(near)->block_size_idx < JS_ARENA_BLOCK_SIZE_COUNT)
                __builtin_prefetch(&gc_arena_of(near)->slot, 0, 3);
#endif
        }
        if (!gc_noted_kind(JS_GC_TYPE(p)))
            continue;                       /* it is gone again */
        gcb_has_objects(rt, p);
        gcr_add(rt, &rt->gco.open, gcr_of(p));
    }
}

#define GC_FRESH_MAX 1024
static no_inline void gc_note_slow(JSRuntime *rt, void *p)
{
    gc_fresh_flush(rt);
#if JS_ENABLE_DEBUGGER
    if (unlikely(rt->debug_quiet != NULL))
        js_quiet_new(rt, p);                /* rt->fresh_cap is 0 meanwhile, so all come here */
    else
#endif
    if (rt->fresh == NULL && (rt->fresh = js_table_malloc(rt, GC_FRESH_MAX * sizeof(*rt->fresh))) != NULL)
        rt->fresh_cap = GC_FRESH_MAX;
    if (rt->fresh_cap != 0) {
        rt->fresh[rt->fresh_n++] = p;
        return;
    }
    gcb_has_objects(rt, p);
    gcr_add(rt, &rt->gco.open, gcr_of(p));
}
/* A new object of one of these kinds, which is no cell of the nursery. */
static inline __attribute__((always_inline)) void gc_note(JSRuntime *rt, void *p)
{
    const uint32_t n = rt->fresh_n;

    assert(!Y_REG(p));                  /* its chunk can go before the address is looked at */
    if (unlikely(n == rt->fresh_cap)) {
        gc_note_slow(rt, p);
        return;
    }
    rt->fresh[n] = p;
    rt->fresh_n = n + 1;
}
/* A cell of the nursery is an old object from now on. */
static inline void gc_note_cell(JSRuntime *rt, const void *p) { gcr_add(rt, &rt->gco.open, gcr_of_cell(p)); }
/* An object that is new to the collector, wherever it lies: a variable that a frame had can be a cell which was made old long ago. */
static inline void gc_note_any(JSRuntime *rt, void *p)
{
    if (Y_REG(p))
        gc_note_cell(rt, p);
    else
        gc_note(rt, p);
}

/* An object with a block of its own, just made */
static inline __attribute__((always_inline)) void js_note_object(JSRuntime *rt, JSObject *p)
{
#if QJS_HEAD8
    gc_note(rt, p);                     /* its head has no marks, and says what it is */
#else
    add_gc_object(rt, GC_HDR(p), JS_GC_OBJ_TYPE_JS_OBJECT);
#endif
}

/* ---- walks ---- */

typedef struct GCWalk {
    uint32_t slot, cell;
} GCWalk;

static inline GCWalk gc_walk_begin(JSRuntime *rt)
{
    if (rt->fresh_n != 0)
        gc_fresh_flush(rt);
    return (GCWalk){ 0, 0 };
}
static inline __attribute__((always_inline)) JSGCObjectHeader *gc_walk_next_if(JSRuntime *rt, GCWalk *w, bool marked)
{
    for (; w->slot < rt->box_n; w->slot++, w->cell = 0) {
        JSGCObjectHeader *p;
        GCBox b;

        if (gc_box(rt, w->slot, &b) && (p = gc_box_obj_if(&b, &w->cell, marked)) != NULL) {
            w->cell++;
            return p;
        }
    }
    return NULL;
}
static no_inline JSGCObjectHeader *gc_walk_next(JSRuntime *rt, GCWalk *w) { return gc_walk_next_if(rt, w, false); }
static no_inline JSGCObjectHeader *gc_walk_next_marked(JSRuntime *rt, GCWalk *w) { return gc_walk_next_if(rt, w, true); }
/* Each object that there is. Among them may be some whose count is zero, which wait to be freed. `p` and any other may be freed meanwhile. */
#define GC_EACH(rt, p) for (GCWalk p##_walk = gc_walk_begin(rt); ((p) = gc_walk_next(rt, &p##_walk)) != NULL; )

/* Only those with the mark, of which there are few. */
#define GC_EACH_MARKED(rt, p) for (GCWalk p##_walk = gc_walk_begin(rt); ((p) = gc_walk_next_marked(rt, &p##_walk)) != NULL; )

static inline __attribute__((always_inline)) GCBox gc_box_or_none(JSRuntime *rt, uint32_t slot)
{
    GCBox b;

    if (!gc_box(rt, slot, &b))
        b.n = 0;
    return b;
}
/* The same as GC_EACH, and faster, where no object it came to is given back to the allocator before the end: what is at a place is looked up once. `break` only leaves
   the place. */
#define GC_EACH_STILL(rt, p) \
    for (uint32_t p##_slot = gc_walk_begin(rt).slot; p##_slot < (rt)->box_n; p##_slot++) \
        for (GCBox p##_box = gc_box_or_none(rt, p##_slot), *p##_at = &p##_box; p##_at != NULL; p##_at = NULL) \
            for (uint32_t p##_cell = 0; ((p) = gc_box_obj(&p##_box, &p##_cell)) != NULL; p##_cell++)

/* Garbage that a search has found and not freed yet; some of it is freed in part. */
static inline bool gc_is_garbage(const JSRuntime *rt, const JSGCObjectHeader *p) { return rt->gcp.phase >= GCP_RESTORE && JS_GC_MARK(p); }
/* Each object that is of use to who is no part of the collector. */
#define GC_EACH_USED(rt, p) GC_EACH(rt, p) if (unlikely(gc_is_garbage(rt, p))) continue; else

static inline size_t gc_count_objects(JSRuntime *rt)
{
    JSGCObjectHeader *p;
    size_t n = 0;

    GC_EACH(rt, p)
        n++;
    return n;
}

/* ---- what waits to be freed ---- */

#define GC_TABLE_KEPT 4096      /* entries: a table that grew larger goes back to the system after a collection in one stop, which needs one per object at worst */

static no_inline bool gc_vec_grow(JSRuntime *rt, GCVec *t)
{
    uint32_t cap = t->cap ? t->cap * 2 : 256;
    JSGCObjectHeader **v = js_table_realloc(rt, t->v, (size_t)cap * sizeof(*v));

    if (v == NULL)
        return false;
    t->v = v;
    t->cap = cap;
    return true;
}
static inline bool gc_vec_add(JSRuntime *rt, GCVec *t, void *p)
{
    if (unlikely(t->n == t->cap) && !gc_vec_grow(rt, t))
        return false;
    t->v[t->n++] = p;
    return true;
}
static void gc_vec_free(JSRuntime *rt, GCVec *t)
{
    js_table_free(rt, t->v);
    t->v = NULL;
    t->n = t->cap = 0;
}
/* `p` has no reference left and waits to be freed, once, whatever happens to its count meanwhile. Without memory for that it only has the mark, and the next
   reconcile looks for it (gc_free_lost). */
static inline void gc_wait(JSRuntime *rt, GCVec *t, void *p)
{
    if (JS_GC_IN_ZCT(p))
        return;
    JS_SET_GC_IN_ZCT(p, 1);
    if (unlikely(!gc_vec_add(rt, t, p)))
        rt->zero_lost = true;
}

/* Garbage in cycles that is freed, but still named by some that is not: its memory waits until that is gone, too. It holds nothing any more, so a field of it
   links these. */
static inline void **gc_shell_link(void *p)
{
    if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT)
        return (void **)&((JSObject *)p)->u.opaque;
#if JS_WASM_OBJS
    if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_WASM)
        return (void **)p;                  /* its type */
#endif
    assert(JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE);
    return (void **)&((JSFunctionBytecode *)p)->cpool;
}
/* `p` holds nothing any more. */
static inline void gc_object_gone(JSRuntime *rt, void *p)
{
    if (rt->gc_phase == JS_GC_PHASE_REMOVE_CYCLES && js_gc_rc(p) != 0) {
        *gc_shell_link(p) = rt->gc_shells;
        rt->gc_shells = p;
        JS_SET_GC_MARK(p, 1);
    } else {
        js_free_rt(rt, p);
    }
}
/* One of them: false when there is none. */
static inline bool gc_shell_free(JSRuntime *rt)
{
    void *p = rt->gc_shells;

    if (p == NULL)
        return false;
    rt->gc_shells = *gc_shell_link(p);
    js_free_rt(rt, p);
    return true;
}
