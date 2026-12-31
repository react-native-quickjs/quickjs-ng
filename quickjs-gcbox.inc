/* The table of the places where objects of the collector lie: every arena, every chunk of a nursery, and every block that holds one large object.

   A place keeps its number as long as it exists, and one that is given up is a hole that the next new place takes. So a walk over the numbers may stop and go on
   later while the program allocates and frees. An entry is an address with the kind in its low bits, and a hole has the number of the next hole above them. */

static no_inline bool gcb_grow(JSRuntime *rt)
{
    uint32_t cap = rt->box_cap ? rt->box_cap * 2 : 64;
    uintptr_t *box;

    if (cap > GCB_MAX || (box = js_table_realloc(rt, rt->box, (size_t)cap * sizeof(*box))) == NULL)
        return false;
    rt->box = box;
    rt->box_cap = cap;
    return true;
}
/* Whether the next place finds room. */
static inline bool gcb_room(JSRuntime *rt)
{
    return rt->box_hole != 0 || rt->box_n < rt->box_cap || gcb_grow(rt);
}
/* There is room: gcb_room said so. The number of the new place. */
static inline uint32_t gcb_put(JSRuntime *rt, void *p, unsigned int kind)
{
    uint32_t i;

    if (rt->box_hole != 0) {
        i = rt->box_hole - 1;
        rt->box_hole = (uint32_t)(rt->box[i] >> 3);
    } else {
        i = rt->box_n++;
    }
    rt->box[i] = (uintptr_t)p | kind;
    return i;
}
static inline void gcb_drop(JSRuntime *rt, uint32_t slot)
{
    rt->box[slot] = (uintptr_t)rt->box_hole << 3;
    rt->box_hole = slot + 1;
}

static inline JSGCBlock *gc_block_of(const void *p) { return container_of(js_rc(p), JSGCBlock, head); }

static void gc_fresh_flush(JSRuntime *rt);

/* Memory for an object of the collector. One that is too large for an arena gets a place of its own. Such a block cannot be resized. */
static void *js_gc_malloc_rt(JSRuntime *rt, size_t size)
{
    JSGCBlock *g;

    if (!JS_ARENA_LARGE_BLOCKS_ONLY && likely(size <= JS_ARENA_MAX_SMALL_SIZE - sizeof(JSMallocBlockHeader)))
        return js_malloc_rt(rt, size);
    if (size > SIZE_MAX - sizeof(JSGCBlock) || (g = js_malloc_rt(rt, sizeof(JSGCBlock) + size)) == NULL)
        return NULL;
    if (!gcb_room(rt)) {
        js_free_rt(rt, g);
        return js_memory_none(rt);
    }
    memset(g, 0, sizeof(*g));
    g->slot = gcb_put(rt, g, GCB_BLOCK);
    g->head.u.block_idx = JS_ARENA_FREE_NIL;
    g->head.block_size_idx = JS_GC_BLOCK_IDX;
    g->head.gc_obj_type = JS_GC_OBJ_NONE;
    return g->head.user_data;
}
static void *js_gc_mallocz_rt(JSRuntime *rt, size_t size)
{
    void *p = js_gc_malloc_rt(rt, size);

    return p != NULL ? memset(p, 0, size) : NULL;
}
static void *js_gc_malloc(JSContext *ctx, size_t size)
{
    void *p = js_gc_malloc_rt(ctx->rt, size);

    if (unlikely(p == NULL))
        JS_ThrowOutOfMemory(ctx);
    return p;
}
static void *js_gc_mallocz(JSContext *ctx, size_t size)
{
    void *p = js_gc_malloc(ctx, size);

    return p != NULL ? memset(p, 0, size) : NULL;
}
/* The block around such an object, which gives up its place when it is freed. */
static no_inline void *gc_block_gone(JSRuntime *rt, void *p)
{
    JSGCBlock *g = gc_block_of(p);

    if (rt->fresh_n != 0)
        gc_fresh_flush(rt);
    g->head.gc_obj_type = JS_GC_OBJ_NONE;
    gcb_drop(rt, g->slot);
    return g;
}

/* Memory for an object */
#if QJS_ONE_HEAD
static void *js_obj_malloc_rt(JSRuntime *rt, size_t size) { return om_malloc(rt, size); }
static void *js_obj_malloc(JSContext *ctx, size_t size)
{
    void *p = om_malloc(ctx->rt, size);

    if (unlikely(p == NULL))
        JS_ThrowOutOfMemory(ctx);
    return p;
}
#else
#define js_obj_malloc_rt js_gc_malloc_rt
#define js_obj_malloc js_gc_malloc
#endif
