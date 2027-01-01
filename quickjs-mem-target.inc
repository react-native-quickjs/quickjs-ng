/*
 * The memory target of a runtime (JS_SetMemoryTarget), and what the host is asked when memory runs out (JS_SetMemoryHandler).
 *
 * The nearer the memory in use comes to the target, the less the engine keeps that it could do without. No allocation does any of that work, for an
 * object may be half built then: the collector is asked again at the next border (js_memory_next), and what is to be done is done where it may collect.
 * So the target can be passed for a moment, unlike the limit of JS_SetMemoryLimit. Without a target nothing here runs.
 */

/* The parts of the target, in hundredths, at which the stages 1 to 3 begin; one ends that much below. */
static const uint8_t js_mem_stage_at[4] = { 0, 70, 85, 95 };
#define JS_MEM_STAGE_BACK 5
#define JS_MEM_LEAST ((size_t)64 << 10)         /* of a target, and of the growth between two collections */
/* The reserve: blocks as large as an arena, so that they fit where one did. The last ones are for the error alone. */
#define JS_MEM_RESERVE 16
#define JS_MEM_RESERVE_LAST 4

/* What counts towards the target: what the engine has allocated, with the array buffers that are its own and the chunks of the nursery; machine code;
   the memories of WebAssembly that no other thread shares; and what the host said it has for the runtime (JS_AdjustExternalMemory). */
static size_t js_memory_used(JSRuntime *rt)
{
    size_t used = rt->malloc_state.malloc_size + rt->mem.wasm + js_jit_memory_used(rt);

#if QJS_EMBED
    if (rt->embed.external > 0)
        used += (size_t)rt->embed.external;
#endif
    return used;
}

static int js_memory_stage_of(const JSRuntime *rt, size_t used)
{
    size_t part = rt->mem.target / 100;
    int s = rt->mem.stage;

    while (s < 3 && used >= part * js_mem_stage_at[s + 1])
        s++;
    while (s > 0 && used < part * (js_mem_stage_at[s] - JS_MEM_STAGE_BACK))
        s--;
    return s;
}

/* With `size` bytes allocated now: at how many the collector is to be asked again. That is where the next stage begins, and from the first one on where half
   of what is left has been used. */
static size_t js_memory_next(JSRuntime *rt, size_t size)
{
    size_t other = js_memory_used(rt) - rt->malloc_state.malloc_size, room = rt->mem.target > other ? rt->mem.target - other : 0, next = SIZE_MAX >> 1;
    int s = rt->mem.stage;

    if (js_memory_stage_of(rt, size + other) > s)
        return size;
    if (s < 3) {
        next = rt->mem.target / 100 * js_mem_stage_at[s + 1];
        next = next > other ? next - other : 0;
    }
    if (s != 0)
        next = min_int64(next, size + max_int64(room > size ? (room - size) / 2 : 0, rt->mem.step));
    return next;
}

/* After the collector has set the marks at which it is asked again */
static no_inline void js_memory_marks(JSRuntime *rt)
{
    size_t size = rt->malloc_state.malloc_size, next = js_memory_next(rt, size);

    /* one that is reached already was set for the stage before */
    if ((rt->malloc_gc_threshold > next || rt->malloc_gc_threshold <= size) && rt->malloc_gc_threshold < (SIZE_MAX >> 3))     /* else the host wants no collections */
        rt->malloc_gc_threshold = next;
#if QJS_DRC
    if ((rt->drc_malloc_mark > next || rt->drc_malloc_mark <= size) && rt->drc_malloc_mark < (SIZE_MAX >> 3))
        rt->drc_malloc_mark = next;
    if (rt->nursery != NULL && rt->mem.room != 0 && rt->nursery->max > rt->mem.room)
        rt->nursery->max = rt->mem.room;
#endif
}

/* What the engine may keep and let grow, by the target and the stage. Without a target, or with a large one, it is what it is otherwise. */
static void js_memory_settings(JSRuntime *rt)
{
    size_t t = rt->mem.target;
    int s = rt->mem.stage;

    rt->mem.step = rt->mem.host_step;
    rt->mem.keep = min_int64(rt->mem.host_step / JS_ARENA_SIZE, JS_ARENA_KEEP_MAX);
    rt->mem.slack = JS_GC_BOUND_SLACK;
    rt->mem.room = 0;
    if (t != 0) {
        rt->mem.step = min_int64(max_int64(t >> 5, JS_MEM_LEAST), rt->mem.host_step);
        rt->mem.keep = min_int64((t >> 6 >> s) / JS_ARENA_SIZE, rt->mem.keep);
        rt->mem.slack = min_int64(t >> 3, JS_GC_BOUND_SLACK);
#if QJS_DRC
        rt->mem.room = min_int64((t >> 4 >> s) / y_chunk_sz, UINT32_MAX);
#endif
    }
    rt->gc_bounded = rt->mem.host_bounded || s != 0;
#if QJS_DRC
    if (rt->nursery != NULL) {
        rt->nursery->off = t != 0 && rt->mem.room < Y_FEW_CHUNKS;       /* so few are full at once: the objects are counted ones */
        if (rt->nursery->off)
            rt->mem.room = Y_FEW_CHUNKS;
    }
#endif
}

static void js_memory_enter(JSRuntime *rt, int stage)
{
    bool more = stage > rt->mem.stage;

    rt->mem.stage = stage;
    js_memory_settings(rt);
    if (more) {
        js_arena_rest(rt);
        y_pool_rest(rt);
    }
    js_jit_memory_tight(rt, stage >= 2);
}

/* ---- the host is asked ---- */

/* What is given back when the system (or the host's allocator) has no more: to go on until the collector may run, and for the error and what is done after it */
static no_inline void js_memory_reserve(JSRuntime *rt)
{
    while (rt->mem.reserve_n < JS_MEM_RESERVE) {
        void **b = js_table_malloc(rt, JS_ARENA_SIZE);

        if (b == NULL)
            break;
        *b = rt->mem.reserve;
        rt->mem.reserve = b;
        rt->mem.reserve_n++;
    }
    rt->mem.reserve_due = rt->mem.reserve_n < JS_MEM_RESERVE;
}

static void js_memory_reserve_give(JSRuntime *rt, uint32_t left)
{
    while (rt->mem.reserve_n > left) {
        void **b = rt->mem.reserve;

        rt->mem.reserve = *b;
        rt->mem.reserve_n--;
        rt->mem.reserve_due = true;
        js_table_free(rt, b);
    }
}

static void js_memory_reserve_drop(JSRuntime *rt)
{
    js_memory_reserve_give(rt, 0);
    rt->mem.reserve_due = false;
}

/* The system has no memory for a request, not even after js_memory_gives. */
static no_inline void *js_memory_none(JSRuntime *rt)
{
    js_memory_reserve_give(rt, 0);
    return NULL;
}

/* The system has no memory: true when some of the reserve is there for it now. The collector is asked at the next place where it may run (js_memory_was_out). */
static no_inline bool js_memory_gives(JSRuntime *rt)
{
    if (rt->mem.reserve_n <= JS_MEM_RESERVE_LAST || rt->mem.stopping || rt->malloc_gc_threshold >= (SIZE_MAX >> 3))
        return false;
    js_memory_reserve_give(rt, JS_MEM_RESERVE_LAST);
    rt->mem.out = true;
    rt->malloc_gc_threshold = 0;
#if QJS_DRC
    rt->drc_malloc_mark = 0;
#endif
    return true;
}

/* `more` bytes do not fit under the target or, else, under the limit, which is *limit. Whether they do after the host was asked. */
static bool js_memory_ask(JSRuntime *rt, size_t *limit, size_t more, bool target)
{
    size_t used = target ? js_memory_used(rt) : rt->malloc_state.malloc_size;

    if (rt->mem.handler == NULL || rt->mem.asking || rt->in_free)
        return false;
    for (;;) {
        size_t next = *limit, now;
        JSMemoryAction a;

        rt->mem.asking = true;
        a = rt->mem.handler(rt, used, &next, rt->mem.opaque);
        rt->mem.asking = false;
        now = target ? js_memory_used(rt) : rt->malloc_state.malloc_size;
        if (a == JS_MEMORY_RAISE) {
            if (next != 0 && next <= *limit)
                return false;
            *limit = next;
        } else if (a != JS_MEMORY_RETRY || now >= used) {
            return false;                       /* it freed nothing: it would be asked for ever */
        }
        if (*limit == 0 || now + more < *limit)
            return true;
        used = now;
    }
}

/* Asks the host for a higher limit, or to free something, when `size` more bytes pass it. */
static no_inline bool js_limit_moves(JSRuntime *rt, size_t size)
{
    size_t limit = rt->malloc_state.malloc_limit;

    if (js_memory_ask(rt, &limit, size, false)) {
        rt->malloc_state.malloc_limit = limit;
        return true;
    }
#if QJS_EMBED
    return js_embed_limit_moves(rt, size);
#else
    return false;
#endif
}

/* What lives passes the target, and the host has nothing to say against it: the script ends. This is no place to throw an error, but the next request for
   memory is one: the limit is so low until JS_ThrowOutOfMemory has made it. */
static void js_memory_stop(JSRuntime *rt)
{
    rt->mem.limit_was = rt->malloc_state.malloc_limit;
    rt->mem.stopping = true;
    rt->malloc_state.malloc_limit = 1;
}
static void js_memory_stopped(JSRuntime *rt)
{
    rt->malloc_state.malloc_limit = rt->mem.limit_was;
    rt->mem.stopping = false;
}

/* ---- where the collector may run ---- */

/* Collections take more than half of the time and free less than a twentieth. Looked at once a tenth of a second at most. */
static bool js_memory_crawls(JSRuntime *rt, size_t before, size_t after)
{
    uint64_t now = js_cycles(), spent = rt->gc_spent;
    bool r;

    if (now - rt->mem.look_t < 300000000)
        return false;
    r = rt->mem.look_t != 0 && (spent - rt->mem.look_spent) > (now - rt->mem.look_t) / 2 && after > before - before / 20;
    rt->mem.look_t = now;
    rt->mem.look_spent = spent;
    return r;
}

static bool js_memory_runs(JSRuntime *rt)
{
    return rt->current_stack_frame != NULL ||
#if QJS_JIT
        rt->jit_act != NULL ||
#endif
        regvm_light_head(rt->regvm_cur) != NULL;
}

/* A collection of everything in one stop, unless one has just `ended`. False: the host puts them off, which it can only while there is something left. */
static bool js_memory_collect(JSRuntime *rt, bool ended, bool last)
{
    size_t before = rt->malloc_state.malloc_size;

    if (!ended) {
        if (rt->gc_deferred && !last && js_memory_runs(rt)) {
            rt->gc_pending = true;
            return false;
        }
        js_gc_in_one(rt);
    }
    js_arena_rest(rt);
    y_pool_rest(rt);
    rt->mem.crawls = js_memory_crawls(rt, before, rt->malloc_state.malloc_size);
    return true;
}

static bool js_memory_look_off(JSRuntime *rt)
{
    return rt->mem.looking || rt->mem.stopping || rt->mem.asking || rt->in_free || rt->in_out_of_memory || rt->gc_phase != JS_GC_PHASE_NONE || rt->aot_gc_hold
#if QJS_DRC
        || rt->drc_in_reconcile || rt->gcp.ending
#endif
        ;
}

/* The system had no memory (js_memory_gives). Pages that are empty after a collection go back to it, and the reserve is taken again. If there is not even that,
   the host is asked to free something, and else the script ends. */
static void js_memory_was_out(JSRuntime *rt, bool ended)
{
    size_t limit = rt->malloc_state.malloc_limit, size;

    js_memory_collect(rt, ended, true);
    js_memory_reserve(rt);
    if (rt->mem.reserve_n <= JS_MEM_RESERVE_LAST) {
        if (js_memory_ask(rt, &limit, 0, false))
            js_memory_reserve(rt);
        if (rt->mem.reserve_n <= JS_MEM_RESERVE_LAST)
            js_memory_stop(rt);
    }
    rt->mem.out = false;
    size = rt->malloc_state.malloc_size;
    rt->malloc_gc_threshold = size + max_int64(size >> 3, rt->mem.step);
#if QJS_DRC
    js_drc_rearm_malloc_mark(rt);
#endif
}

/* The collector was asked, or has been at work: is it time for another stage? From the second one on all is collected first. `ended`: that has just been done. */
static no_inline void js_memory_look(JSRuntime *rt, bool ended)
{
    int stage;

    if (js_memory_look_off(rt))
        return;
    rt->mem.looking = true;
    if (rt->mem.out) {
        js_memory_was_out(rt, ended);
        ended = true;
    } else if (rt->mem.reserve_due) {
        js_memory_reserve(rt);
    }
    if (rt->mem.target == 0) {
        rt->mem.looking = false;
        return;
    }
    stage = js_memory_stage_of(rt, js_memory_used(rt));
#if QJS_ENV_VARS
    if (js_env("QJS_MEM_SAY") != NULL)
        fprintf(stderr, "memory: %zu in use of %zu, stage %d, next %zu, mark %zu, all is collected at %zu, collections %u\n", js_memory_used(rt), rt->mem.target,
                stage, rt->malloc_gc_threshold, rt->drc_malloc_mark, rt->mem.last_at, rt->gc_runs);
#endif
    js_large_tight(rt, js_memory_used(rt), stage);
    if (stage >= 2 && rt->malloc_state.malloc_size >= rt->mem.last_at && js_memory_collect(rt, ended, stage == 3)) {
        size_t used = js_memory_used(rt), target = rt->mem.target;

        if (used >= target && js_large_tight(rt, used, 3) != 0) {
            /* texts that only parts of others kept can go now */
            js_memory_collect(rt, false, true);
            used = js_memory_used(rt);
        }
        stage = js_memory_stage_of(rt, used);
        if (rt->mem.crawls && stage < 3)
            stage++;
        else if (used >= target || (rt->mem.crawls && rt->mem.handler != NULL)) {
            if (js_memory_ask(rt, &target, 0, true))
                rt->mem.target = target;
            else
                js_memory_stop(rt);
            stage = rt->mem.target != 0 ? js_memory_stage_of(rt, js_memory_used(rt)) : 0;
        }
        rt->mem.last_at = js_gc_limit_half(rt->malloc_state.malloc_size, rt->mem.target);
    }
    if (stage != rt->mem.stage || rt->mem.target == 0)
        js_memory_enter(rt, stage);
    if (rt->mem.target != 0)
        js_memory_marks(rt);
    rt->mem.looking = false;
}

/* Before a single request for `size` bytes where the collector may run: whether it fits under the target, if need be after a collection and a question to the
   host. If not, that request fails and the script may go on. */
static no_inline bool js_memory_room(JSRuntime *rt, size_t size)
{
    size_t target = rt->mem.target;

    if (js_memory_used(rt) + size < target || js_memory_look_off(rt))
        return true;
    rt->mem.looking = true;
    if (js_large_make(rt, js_memory_used(rt) + size - target, true, NULL) != 0 || rt->malloc_state.malloc_size >= rt->mem.last_at)
        js_memory_collect(rt, false, true);
    if (js_memory_used(rt) + size < target) {
        target = 0;
    } else if (js_memory_ask(rt, &target, size, true)) {
        rt->mem.target = target;
        js_memory_settings(rt);
        target = 0;
    }
    rt->mem.last_at = js_gc_limit_half(rt->malloc_state.malloc_size, rt->mem.target);
    if (rt->mem.target != 0)
        js_memory_marks(rt);
    rt->mem.looking = false;
    return target == 0;
}

/* ---- for the host ---- */

void JS_SetMemoryTarget(JSRuntime *rt, size_t bytes)
{
    if (bytes != 0 && bytes < JS_MEM_LEAST)
        bytes = JS_MEM_LEAST;
    rt->mem.target = bytes;
    rt->mem.last_at = 0;
    js_memory_enter(rt, 0);
    if (bytes != 0) {
        js_memory_reserve(rt);
        js_memory_marks(rt);
        if (!js_memory_runs(rt))
            js_memory_look(rt, false);
    } else if (rt->mem.handler == NULL) {
        js_memory_reserve_drop(rt);
    }
}

int JS_GetMemoryStage(JSRuntime *rt) { return rt->mem.stage; }

void JS_SetMemoryHandler(JSRuntime *rt, JSMemoryHandler *handler, void *opaque)
{
    rt->mem.handler = handler;
    rt->mem.opaque = opaque;
    if (handler != NULL)
        js_memory_reserve(rt);
    else if (rt->mem.target == 0)
        js_memory_reserve_drop(rt);
}
