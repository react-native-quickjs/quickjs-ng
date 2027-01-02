/* The memory of shapes, with QJS_SHAPE32: one area of the process below 4 GB, so that the address of a shape fits into the 32 bits an object has for it.

   The area is only reserved: a page takes memory once something was written to it. Blocks are cut from it one after the other, in sizes that are a multiple of 32
   up to SM_SMALL and powers of two above, and a freed one waits in the list of its size. The runtimes of a process share the area, so there is a lock. */
#include <sys/mman.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#if QJS_HEAD8 || QJS_FIELD4
#define SM_SIZE  ((size_t)0x0f000000)
#define SM_FIRST 0x01000000u            /* the only place: JS_HEAD_SHAPE, and with QJS_FIELD4 the objects and the nursery are behind it. Half of it, the upper one, where something lies in the way */
#define SM_END   0x10000000u
#else
#define SM_SIZE  ((size_t)1 << 30)
#define SM_FIRST 0x10000000u
#define SM_END   ((uint64_t)1 << 32)
#endif
#define SM_SMALL 2048
#define SM_LISTS (SM_SMALL / 32 + 32)

static struct {
    js_mutex_t lock;
    uint8_t *base, *next, *end;
    void *free[SM_LISTS];
} js_shape_mem;
static js_once_t js_shape_mem_once = JS_ONCE_INIT;

static void js_shape_mem_init(void)
{
    uintptr_t at;

    js_mutex_init(&js_shape_mem.lock);
#if QJS_HEAD8 || QJS_FIELD4
    size_t size = SM_SIZE;

    for (at = SM_FIRST; at <= 0x08000000; at += 0x07000000, size = 0x08000000) {
#else
    const size_t size = SM_SIZE;

    for (at = SM_FIRST; at <= 0xc0000000; at += 0x10000000) {
#endif
        void *p = mmap((void *)at, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);

        if (p == MAP_FAILED)
            continue;
        if ((uintptr_t)p >= SM_FIRST && (uintptr_t)p + size <= SM_END) {
            js_shape_mem.base = js_shape_mem.next = p;
            js_shape_mem.end = js_shape_mem.base + size;
            return;
        }
        munmap(p, size);     /* a system that takes the address as a wish */
    }
}

/* The list of blocks for `size` bytes, and in it the size they have. */
static unsigned int sm_list(size_t *size)
{
    unsigned int k = 0;
    size_t n;

    if (*size <= SM_SMALL) {
        *size = (*size + 31) & ~(size_t)31;
        return (unsigned int)(*size / 32) - 1;
    }
    for (n = SM_SMALL * 2; n < *size; n *= 2)
        k++;
    *size = n;
    return SM_SMALL / 32 + k;
}

/* In front of a JSGCBlock: how much there is of it */
#define SM_FRONT 16
static_assert(sizeof(JSGCBlock) % 8 == 0, "a shape is aligned to 8 bytes");

static void *js_shape_malloc_rt(JSRuntime *rt, size_t size)
{
    JSMallocState *s = &rt->malloc_state;
    size_t total = SM_FRONT + sizeof(JSGCBlock) + size;
    unsigned int k;
    uint8_t *b = NULL;
    JSGCBlock *g;

    if (size > SM_SIZE / 4 || JS_ALLOC_FAILS(rt))
        return NULL;
    k = sm_list(&total);
    if (unlikely(s->malloc_size + total > s->malloc_limit - 1) && !JS_LIMIT_MOVES(rt, total))
        return NULL;
    if (!gcb_room(rt))
        return js_memory_none(rt);
    js_once(&js_shape_mem_once, js_shape_mem_init);
    js_mutex_lock(&js_shape_mem.lock);
    if (js_shape_mem.free[k] != NULL) {
        b = js_shape_mem.free[k];
        js_shape_mem.free[k] = *(void **)b;
    } else if ((size_t)(js_shape_mem.end - js_shape_mem.next) >= total) {
        b = js_shape_mem.next;
        js_shape_mem.next += total;
    }
    js_mutex_unlock(&js_shape_mem.lock);
    if (b == NULL)
        return js_memory_none(rt);
    *(size_t *)b = total;
    s->malloc_count++;
    s->malloc_size += total;
    js_drc_malloc_pressure(rt);
    g = (JSGCBlock *)(b + SM_FRONT);
    memset(g, 0, sizeof(*g));
    g->slot = gcb_put(rt, g, GCB_BLOCK);
    g->head.u.block_idx = JS_ARENA_FREE_NIL;
    g->head.block_size_idx = JS_SHAPE_BLOCK_IDX;
    g->head.gc_obj_type = JS_GC_OBJ_NONE;
    return g->head.user_data;
}

#ifdef JS_LEFT_REGION
/* The names of a large shape are in a block of their own, which the tool that looks for lost memory finds through the shape. */
static void js_shape_mem_left(void)
{
    js_mutex_lock(&js_shape_mem.lock);
    if (js_shape_mem.next != js_shape_mem.base)
        JS_LEFT_REGION(js_shape_mem.base, (size_t)(js_shape_mem.next - js_shape_mem.base));
    js_mutex_unlock(&js_shape_mem.lock);
}
#endif

/* What the user has of the block */
static size_t js_shape_mem_size(const void *p)
{
    return *(const size_t *)((const uint8_t *)gc_block_of(p) - SM_FRONT) - SM_FRONT - sizeof(JSGCBlock);
}

static no_inline void js_shape_mem_free(JSRuntime *rt, void *p)
{
    uint8_t *b = (uint8_t *)gc_block_gone(rt, p) - SM_FRONT;
    size_t total = *(size_t *)b;
    unsigned int k = sm_list(&total);

    rt->malloc_state.malloc_count--;
    rt->malloc_state.malloc_size -= total;
    js_mutex_lock(&js_shape_mem.lock);
    *(void **)b = js_shape_mem.free[k];
    js_shape_mem.free[k] = b;
    js_mutex_unlock(&js_shape_mem.lock);
}
