/* The memory of objects, with QJS_ONE_HEAD.

   An object has 8 bytes in front of it: the word JSObjHead.word and the reference count. The word is the address of the object's shape, whose unused bits hold
   the flags that are tested often. What the collector notes and the flags that are seldom looked at are in a table at the start of the page the object is in,
   two bytes for each block, so the address of the object leads to them.

   A page of small objects is cut into blocks of one size. An object that is too large for that has pages of its own, which begin like any other. */

#define OM_PAGE      ((size_t)4096)
#define OM_NIL       0                     /* what follows the last free block: no block is at the start of a page */
#define OM_FREE      JS_HEAD_OBJECT        /* JSObjHead.word of a block without an object; behind the head is where in the page the next one is */
#define OM_LARGE_IDX 0xff               /* JSObjPage.block_size_idx of an object with pages of its own */

struct JSObjPage {
    struct list_head free_link;         /* in rt->obj_mem.partial[] while a block is free */
    uint32_t slot, base;                /* as in JSArena */
    uint32_t inv;                       /* 2^32 / the size of a block, rounded up */
    uint32_t large_size;                /* of an object with pages of its own: all of them */
    uint16_t first;                     /* where the blocks begin */
    uint16_t block_size;
    uint16_t n_blocks, n_used, first_free;
    uint8_t block_size_idx;
    JSObjSide side[];
};

static_assert(sizeof(JSObjHead) == 8, "what an object has in front of it");

static inline JSObjPage *om_page_of(const void *p)
{
    return (JSObjPage *)(((uintptr_t)p - sizeof(JSObjHead)) & ~(uintptr_t)(OM_PAGE - 1));
}
static inline JSObjHead *om_block(const JSObjPage *g, uint32_t i)
{
    return (JSObjHead *)((uintptr_t)g + g->first + (size_t)i * g->block_size);
}
static inline uint32_t om_index(const JSObjPage *g, const void *p)
{
    const uint32_t at = (uint32_t)((uintptr_t)p - sizeof(JSObjHead) - (uintptr_t)g) - g->first;

    return (uint32_t)((uint64_t)at * g->inv >> 32);
}
#define OM_SIDES(n) (QJS_SIDE_SHIFT ? OM_PAGE / 16 : (n))       /* entries of the table for `n` blocks */
/* The two bytes of an object that is in no nursery */
static inline JSObjSide *om_side(const void *p)
{
#if QJS_SIDE_SHIFT
    return &om_page_of(p)->side[(uintptr_t)p >> 4 & (OM_PAGE / 16 - 1)];
#endif
    JSObjPage *g = om_page_of(p);

    return &g->side[om_index(g, p)];
}

static inline JSObjSide *js_side(const void *p)
{
    if (Y_REG(p))
        return QJS_SIDE_SHIFT ? &Y_BITS_OF(Y_CHUNK_OF(p))[((uintptr_t)p & (y_chunk_sz - 1)) >> 4] :
            &Y_BITS_OF(Y_CHUNK_OF(p))[y_cell_index(Y_CHUNK_OF(p), p)];
    return om_side(p);
}
/* Of an old object it is in the word, where compiled code looks when a count gets to zero. Many young cells are noted, and their words are to stay
   what a check of the shape expects: theirs is in the count. */
static inline bool js_get_in_zct(const void *p)
{
    if (!js_is_obj(p))
        return js_rc(p)->in_zct;
    return (uint32_t)js_head(p)->ref_count >> 30 == 2 ? ((uint32_t)js_head(p)->ref_count & Y_RC_NOTED) != 0 : js_head(p)->in_zct;
}
static inline bool js_set_in_zct(void *p, bool v)
{
    if (!js_is_obj(p))
        js_rc(p)->in_zct = v;
    else if ((uint32_t)js_head(p)->ref_count >> 30 == 2)
        js_head(p)->ref_count = (int)(((uint32_t)js_head(p)->ref_count & ~Y_RC_NOTED) | (v ? Y_RC_NOTED : 0));
    else
        js_head(p)->in_zct = v;
    return v;
}
static inline void js_gc_bits_clear(void *p)
{
    JSObjSide *s;

    if (js_is_obj(p)) {
        s = js_side(p);
        s->gc_old = s->gc_young = s->gc_live = s->gc_pure = s->gc_cut = 0;
    }
}
/* How many properties an ordinary object has room for */
static inline uint32_t js_obj_room(const void *p)
{
    const uint32_t size = Y_REG(p) ? Y_SIDE_OF(Y_CHUNK_OF(p))->stride : om_page_of(p)->block_size;

    return size == 0 || size > 63 * sizeof(JSProperty) ? 63 : (uint32_t)((size - sizeof(JSObjHead)) / sizeof(JSProperty));
}

/* How much an object of `size` bytes takes, and its size class */
static inline unsigned int om_class(size_t size, size_t *total)
{
    size_t n = sizeof(JSObjHead) + ((size + JS_ARENA_ALIGN - 1) & ~(size_t)(JS_ARENA_ALIGN - 1));
    unsigned int idx;

    if (n <= JS_ARENA_MAX_SMALL_SIZE) {
        idx = arena_get_size_index(n);
        *total = arena_block_sizes[idx];
        return idx;
    }
    *total = (sizeof(JSObjPage) + OM_SIDES(1) * sizeof(JSObjSide) + 7 + n + OM_PAGE - 1) & ~(OM_PAGE - 1);
    return OM_LARGE_IDX;
}

static no_inline JSObjPage *om_page_new(JSRuntime *rt, unsigned int idx, size_t total)
{
    const bool large = idx == OM_LARGE_IDX;
    JSObjPage *g;
    uint32_t n, i;

    if (!gcb_room(rt))
        return NULL;
    GC_TRACE(rt, GT_SYSTEM);
    g = large ? om_mem_large(total) : om_mem_page(rt);
    if (g == NULL)
        return NULL;
    if (large) {
        n = 1;
        g->block_size = 0;
        g->inv = 0;
        g->large_size = (uint32_t)total;
    } else {
        const uint32_t size = arena_block_sizes[idx];

        assert(size >= 16);
        n = QJS_SIDE_SHIFT ? (uint32_t)(OM_PAGE - sizeof(JSObjPage) - 7 - OM_SIDES(0) * sizeof(JSObjSide)) / size :
            (uint32_t)(OM_PAGE - sizeof(JSObjPage) - 7) / (size + (uint32_t)sizeof(JSObjSide));
        g->block_size = (uint16_t)size;
        g->inv = (uint32_t)((((uint64_t)1 << 32) + size - 1) / size);
        g->large_size = 0;
    }
    g->first = (uint16_t)((sizeof(JSObjPage) + OM_SIDES(n) * sizeof(JSObjSide) + 7) & ~(size_t)7);
    g->n_blocks = (uint16_t)n;
    g->n_used = 0;
    g->first_free = g->first;
    g->block_size_idx = (uint8_t)idx;
    g->base = 0;
    memset(g->side, 0, OM_SIDES(n) * sizeof(JSObjSide));
    for (i = 0; i < n; i++) {
        om_block(g, i)->word = OM_FREE;
        om_block(g, i)->ref_count = 0;
        *(uint32_t *)(void *)(om_block(g, i) + 1) = i + 1 < n ? g->first + (i + 1) * g->block_size : OM_NIL;
    }
    g->slot = gcb_put(rt, g, GCB_OBJ_PAGE);
    if (!large)
        list_add(&g->free_link, &rt->obj_mem.partial[idx]);
    return g;
}

static no_inline void om_page_free(JSRuntime *rt, JSObjPage *g)
{
    if (rt->fresh_n != 0)
        gc_fresh_flush(rt);             /* one of these may be in it */
    gcb_drop(rt, g->slot);
    GC_TRACE(rt, GT_SYSTEM);
    if (g->block_size_idx != OM_LARGE_IDX) {
        list_del(&g->free_link);
        om_mem_give(rt, g);
    } else {
        om_mem_free(g);
    }
}

/* The first free block of the page */
static inline void *om_take(JSRuntime *rt, JSObjPage *g, uint32_t total)
{
    JSObjHead *h = (JSObjHead *)((uintptr_t)g + g->first_free);
    JSMallocState *s = &rt->malloc_state;

    g->first_free = (uint16_t)*(uint32_t *)(void *)(h + 1);
    if (++g->n_used == g->n_blocks && g->block_size_idx != OM_LARGE_IDX)
        list_del(&g->free_link);
    s->malloc_count++;
    s->malloc_size += total;
    js_drc_malloc_pressure(rt);
    return h + 1;
}
/* Memory for an object of the size class `idx`, which is no large one. The word and the count are the caller's to write; its two bytes in the table are zero:
   they were cleared with the page, and when the last object was freed. */
static void *om_malloc_idx(JSRuntime *rt, unsigned int idx)
{
    JSMallocState *s = &rt->malloc_state;
    const uint32_t total = arena_block_sizes[idx];
    void *p = rt->obj_mem.cache[idx];
    JSObjPage *g;

    if (JS_ALLOC_FAILS(rt) || (unlikely(s->malloc_size + total > s->malloc_limit - 1) && !JS_LIMIT_MOVES(rt, total)))
        return NULL;
    if (p != NULL) {
        rt->obj_mem.cache[idx] = *(void **)p;
        rt->obj_mem.cache_n[idx]--;
        s->malloc_count++;
        s->malloc_size += total;
        js_drc_malloc_pressure(rt);
        return p;
    }
    if (unlikely(list_empty(&rt->obj_mem.partial[idx]))) {
        g = om_page_new(rt, idx, total);
        if (unlikely(g == NULL))
            return js_memory_none(rt);
    } else {
        g = list_entry(rt->obj_mem.partial[idx].next, JSObjPage, free_link);
    }
    return om_take(rt, g, total);
}
/* The same for one with `size` bytes behind its head */
static void *om_malloc(JSRuntime *rt, size_t size)
{
    JSMallocState *s = &rt->malloc_state;
    unsigned int idx;
    size_t total;
    JSObjPage *g;

    if (unlikely(size > (size_t)1 << 30))
        return NULL;
    idx = om_class(size, &total);
    if (likely(idx != OM_LARGE_IDX))
        return om_malloc_idx(rt, idx);
    if (JS_ALLOC_FAILS(rt) || (unlikely(s->malloc_size + total > s->malloc_limit - 1) && !JS_LIMIT_MOVES(rt, total)))
        return NULL;
    g = om_page_new(rt, idx, total);
    if (unlikely(g == NULL))
        return js_memory_none(rt);
    return om_take(rt, g, (uint32_t)total);
}

/* The block goes back to its page. */
static void om_give(JSRuntime *rt, void *p)
{
    JSObjPage *g = om_page_of(p);

    *(uint32_t *)p = g->first_free;
    g->first_free = (uint16_t)((uintptr_t)p - sizeof(JSObjHead) - (uintptr_t)g);
    if (g->n_used-- == g->n_blocks && g->block_size_idx != OM_LARGE_IDX)
        list_add(&g->free_link, &rt->obj_mem.partial[g->block_size_idx]);
    if (g->n_used == 0 && (g->block_size_idx == OM_LARGE_IDX || g->free_link.prev != g->free_link.next))
        om_page_free(rt, g);        /* the last page with room stays: the next object of the size would need one again */
}

static void om_free(JSRuntime *rt, void *p)
{
    JSObjPage *g = om_page_of(p);
    const unsigned int idx = g->block_size_idx;

    assert(js_is_obj(p));
    rt->malloc_state.malloc_count--;
    rt->malloc_state.malloc_size -= idx == OM_LARGE_IDX ? g->large_size : g->block_size;
    memset(om_side(p), 0, sizeof(JSObjSide));
    js_head(p)->word = OM_FREE;
    js_head(p)->ref_count = 0;
    if (likely(idx != OM_LARGE_IDX) && likely(js_blk_cache_on) && likely(rt->obj_mem.cache_n[idx] < JS_BLK_CACHE_MAX)) {
        *(void **)p = rt->obj_mem.cache[idx];
        rt->obj_mem.cache[idx] = p;
        rt->obj_mem.cache_n[idx]++;
        return;
    }
    om_give(rt, p);
}
static void om_cache_flush(JSRuntime *rt)
{
    uint32_t i;

    for (i = 0; i < JS_ARENA_BLOCK_SIZE_COUNT; i++) {
        void *p, *next;

        for (p = rt->obj_mem.cache[i]; p != NULL; p = next) {
            next = *(void **)p;
            om_give(rt, p);
        }
        rt->obj_mem.cache[i] = NULL;
        rt->obj_mem.cache_n[i] = 0;
    }
}

/* What the object at `p` can use */
static size_t om_usable(const void *p)
{
    const JSObjPage *g = om_page_of(p);

    return (g->block_size_idx == OM_LARGE_IDX ? g->large_size - g->first : g->block_size) - sizeof(JSObjHead);
}

/* Whether `q` is in the block of the object `p` */
static inline bool js_in_block(const void *p, const void *q)
{
    return (uintptr_t)q - (uintptr_t)p < (Y_REG(p) ? Y_SIDE_OF(Y_CHUNK_OF(p))->stride : om_usable(p));
}
static inline bool js_ctor_default(const JSObject *p)
{
    return JS_CLASS(p) == JS_CLASS_BYTECODE_FUNCTION && p->u.func.function_bytecode != NULL && p->u.func.function_bytecode->has_prototype;
}
static inline bool js_get_ctor(const JSObject *p) { return js_side(p)->is_constructor ^ js_ctor_default(p); }
static inline void js_set_ctor(JSObject *p, bool v) { js_side(p)->is_constructor = v ^ js_ctor_default(p); }

static void y_chunk_free_cell(JSRuntime *rt, void *ptr);
static void js_obj_free(JSRuntime *rt, void *p)
{
    if (Y_REG(p))
        y_chunk_free_cell(rt, p);
    else
        om_free(rt, p);
}

/* The end of the runtime: the pages go with whatever is in them. */
static void om_free_all(JSRuntime *rt)
{
    uint32_t i;

    for (i = 0; i < rt->box_n; i++) {
        JSObjPage *g = GCB_PTR(rt->box[i]);

        if (GCB_KIND(rt->box[i]) != GCB_OBJ_PAGE)
            continue;
        rt->box[i] = 0;
        if (g->block_size_idx == OM_LARGE_IDX)
            om_mem_free(g);
        else
            om_mem_give(rt, g);
    }
}
