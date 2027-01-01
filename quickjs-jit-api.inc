/*
 * Starting and stopping the JIT, and what the embedder sets.
 */

/* Give back the shared objects of regexp literals, all or those of one realm. */
static void jit_lits_free(JSRuntime *rt, const JSContext *ctx)
{
    JSJit *J = rt->jit;
    int i;

    for (i = 0; i < JIT_LITS; i++)
        if (ctx == NULL || J->lits[i].ctx == ctx) {
            JSValue v = J->lits[i].re;

            J->lits[i].re = JS_UNDEFINED;
            J->lits[i].bc = NULL;
            J->lits[i].ctx = NULL;
            JS_FreeValueRT(rt, v);
        }
}

static void jit_rx_free_dead(JSJit *J);
static void jit_rx_drop(JSJit *J, int all);

/* Every runtime's JIT in this process: some functions of the C API change an object without naming its runtime. */
static pthread_mutex_t js_jit_all_lock = PTHREAD_MUTEX_INITIALIZER;
static JSJit *js_jit_all;
#if QJS_EMBED
static const char *js_jit_perf_dir;

void JS_SetJITPerfMap(const char *dir)
{
    JS_RELAXED_STORE(js_jit_perf_dir, dir);
}
#endif

/*
 * How deep compiled code may go on the C stack. The interpreter keeps its frames elsewhere, so a recursion that is too deep for compiled
 * code goes on there: compiled code stops being entered with a quarter of the stack left, which is for the C functions below it. This holds
 * without a limit for the engine too, because the stack itself has an end.
 */
#if JJ_WIN
#define JIT_STACK_BELOW ((uintptr_t)256 << 10)

/* Windows gives a stack memory page by page, each when the one above it has been used. Compiled code makes room for a frame without looking at what
   is in between, so the pages it may come to are used here. Below the limit there is room for the frame that is found to be too much. */
static __attribute__((noinline)) void jit_stack_ready(uintptr_t limit)
{
    MEMORY_BASIC_INFORMATION mi;
    uintptr_t at = (uintptr_t)__builtin_frame_address(0) & ~(uintptr_t)4095, low;

    if (VirtualQuery((void *)at, &mi, sizeof(mi)) != sizeof(mi))
        return;
    low = (uintptr_t)mi.AllocationBase + 65536;         /* the system wants some for itself, to say that the stack has ended */
    if (limit > low)
        low = limit;
    for (; at > low; at -= 4096)
        (void)*(volatile const char *)at;
}
#endif

static void js_jit_set_limit(JSRuntime *rt)
{
    size_t size;

    if (rt->jit == NULL)
        return;
    size = rt->stack_size != 0 ? rt->stack_size : js_auto_stack_size(rt->stack_top);
    size -= size / 4;
    rt->jit->stack_limit = rt->stack_top > size ? rt->stack_top - size : 0;
#if JJ_WIN
    {
        uintptr_t limit = rt->jit->stack_limit;

        limit = limit > JIT_STACK_BELOW ? limit - JIT_STACK_BELOW : 0;
        /* WebAssembly goes on to the engine's own limit */
        if (QJS_WASM && rt->stack_limit < limit)
            limit = rt->stack_limit;
        jit_stack_ready(limit);
    }
#endif
}

#if QJS_EMBED
/* A function that has no code yet never gets any. */
static void js_jit_never(JSRuntime *rt, JSValueConst func)
{
    JSFunctionBytecode *b;
    JSJitFn *jf;

    if (rt->jit == NULL || !JS_IsObject(func) || !js_class_has_bytecode(JS_CLASS(JS_VALUE_GET_OBJ(func))))
        return;
    b = JS_VALUE_GET_OBJ(func)->u.func.function_bytecode;
    jf = jit_fn(rt, b);
    if (jf != NULL && jf->state == JIT_COLD && !jf->base_tried) {
        jf->state = JIT_REFUSED;
        js_jit_set_tab(rt, b);
    }
}
#endif

/* The runtime belongs to this thread now. */
static void js_jit_here(JSRuntime *rt)
{
    if (rt->jit != NULL)
        rt->jit->owner = pthread_self();
}

static void jit_ta_frozen(JSJit *J)
{
    if (J->lay.ta_frozen)
        return;
    J->lay.ta_frozen = 1;
    js_jit_invalidate_kind(J->rt, JIT_USES_ALL);
}

/* An array buffer that cannot be written exists from now on. Compiled stores into typed arrays do not ask about that, so there are none
   any more. Without a runtime: one of those that run on this thread. */
static void js_jit_no_ta_stores(JSRuntime *rt)
{
    JSJit *J;

    if (rt != NULL) {
        if (rt->jit != NULL)
            jit_ta_frozen(rt->jit);
        return;
    }
    pthread_mutex_lock(&js_jit_all_lock);
    for (J = js_jit_all; J != NULL; J = J->next_all)
        if (pthread_equal(J->owner, pthread_self()))
            jit_ta_frozen(J);
    pthread_mutex_unlock(&js_jit_all_lock);
}

/* JSValue thunk(ctx, callee, this, argv, count, entry): from C into compiled code. The marker word 1 below its frame pointer ends the walk over
   compiled frames. */
static __attribute__((naked, noinline)) JSValue JJ_CC jit_thunk(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *argv, uint64_t n, const void *entry)
{
#if defined(__x86_64__)
    __asm__ volatile(
        "pushq %rbp\n\tmovq %rsp, %rbp\n\tpushq $1\n\tpushq %rbx\n\tpushq %r12\n\tpushq %r13\n\tpushq %r14\n\tpushq %r15\n\t"
        "movq %rdi, %r15\n\t"
        "movl %r8d, %r8d\n\tleal 1(%r8), %eax\n\tandl $-2, %eax\n\tshlq $3, %rax\n\tsubq %rax, %rsp\n\t"     /* the arguments, in a multiple of 16 bytes */
        "testl %r8d, %r8d\n\tjz 2f\n"
        "1:\tmovq -8(%rcx,%r8,8), %rax\n\tmovq %rax, -8(%rsp,%r8,8)\n\tdecl %r8d\n\tjnz 1b\n"
        "2:\tmovq %rsi, %rdi\n\tmovq %rdx, %rsi\n\tcallq *%r9\n\t"
        "leaq -48(%rbp), %rsp\n\tpopq %r15\n\tpopq %r14\n\tpopq %r13\n\tpopq %r12\n\tpopq %rbx\n\tpopq %rcx\n\tpopq %rbp\n\tretq");
#else
    __asm__ volatile(
        "stp x29, x30, [sp, #-16]!\n\tmov x29, sp\n\tsub sp, sp, #176\n\tmov x16, #1\n\tstur x16, [x29, #-8]\n\t"
        "stp x19, x20, [sp, #0]\n\tstp x21, x22, [sp, #16]\n\tstp x23, x24, [sp, #32]\n\tstp x25, x26, [sp, #48]\n\tstp x27, x28, [sp, #64]\n\t"
        "stp d8, d9, [sp, #80]\n\tstp d10, d11, [sp, #96]\n\tstp d12, d13, [sp, #112]\n\tstp d14, d15, [sp, #128]\n\t"
        "mov x23, x0\n\tmov w4, w4\n\tadd x16, x4, #1\n\tand x16, x16, #0xfffffffffffffffe\n\tsub sp, sp, x16, lsl #3\n\t"
        "cbz x4, 2f\n"
        "1:\tsub x4, x4, #1\n\tldr x16, [x3, x4, lsl #3]\n\tstr x16, [sp, x4, lsl #3]\n\tcbnz x4, 1b\n"
        "2:\tmov x0, x1\n\tmov x1, x2\n\tblr x5\n\tsub sp, x29, #176\n\t"
        "ldp x19, x20, [sp, #0]\n\tldp x21, x22, [sp, #16]\n\tldp x23, x24, [sp, #32]\n\tldp x25, x26, [sp, #48]\n\tldp x27, x28, [sp, #64]\n\t"
        "ldp d8, d9, [sp, #80]\n\tldp d10, d11, [sp, #96]\n\tldp d12, d13, [sp, #112]\n\tldp d14, d15, [sp, #128]\n\t"
        "mov sp, x29\n\tldp x29, x30, [sp], #16\n\tret");
#endif
}

/* The native entry of a function without optimized code: helper(ctx, callee, this, arguments). */
#if defined(__x86_64__)
#define JIT_STUB(helper) \
    __asm__ volatile("pushq %%rbp\n\tmovq %%rsp, %%rbp\n\tmovq %%rsi, %%rdx\n\tmovq %%rdi, %%rsi\n\tmovq %%r15, %%rdi\n\tleaq 16(%%rbp), %%rcx\n\t" \
                     "callq %P0\n\tpopq %%rbp\n\tretq" :: "i"(helper))
#else
#define JIT_STUB(helper) \
    __asm__ volatile("stp x29, x30, [sp, #-16]!\n\tmov x29, sp\n\tmov x2, x1\n\tmov x1, x0\n\tmov x0, x23\n\tadd x3, x29, #16\n\t" \
                     "bl %0\n\tldp x29, x30, [sp], #16\n\tret" :: "S"(helper))
#endif
static __attribute__((naked, noinline)) void jit_call_stub(void) { JIT_STUB(jh_call_stub); }
static __attribute__((naked, noinline)) void jit_ctor_stub(void) { JIT_STUB(jh_ctor_stub); }

static int jit_env(const char *name)
{
    const char *s = js_env(name);

    return s != NULL ? atoi(s) : 0;
}

/* Called for every new runtime. When something is missing, executable memory above all, the runtime interprets. */
static void js_jit_new(JSRuntime *rt)
{
    JSJit *J;
    JSJitJob *jobs;
    int i;

#if QJS_JIT_AHEAD
    /* No code was linked in and none can come later, so this would be 300 KB for nothing. */
    if (&qjs_jit_unit == NULL) {
        rt->jit_none = JS_JIT_OFF;
        return;
    }
#endif
    rt->jit_none = JS_JIT_NO_EXEC;
    if (rt->jit_host.rt != NULL && rt->jit_host.reserve == NULL)
        return;
    rt->jit_none = JS_JIT_NO_MEMORY;
    J = js_mallocz_rt(rt, sizeof(*J));
    if (J == NULL)
        return;
    jobs = js_mallocz_rt(rt, JIT_JOBS * sizeof(*jobs));
    J->rt = rt;
    J->mode = JS_JIT_FULL;
    for (i = 0; i < JIT_FORIN_SPARES; i++)
        J->forin_spare[i] = JS_UNDEFINED;
    J->mapit_spare[0] = J->mapit_spare[1] = JS_UNDEFINED;
    J->map_next = (void *)js_map_iterator_next;
    J->has_own = (void *)js_object_hasOwnProperty;
    J->step_gen = 1;
    J->mem_limit = JIT_MEM_LIMIT;
    J->rnd = 1;
    init_list_head(&J->fns);
    init_list_head(&J->codes);
    init_list_head(&J->dead);
    J->none.sf = &J->none_sf;
    for (i = 0; i < SELF_COUNT; i++)
        J->selfs[i] = J->selfb[i] = JS_UNDEFINED;
    for (i = 0; i < JIT_LITS; i++)
        J->lits[i].re = JS_UNDEFINED;
    J->owner = pthread_self();
    js_jit_fill_helpers(J->helper);
    jj_rx_helpers(J->helper);
    J->mem = js_jit_mem_new(J->mem_limit, (const void *)regvm_t_dispatch, js_jit_host(rt));
    i = js_jit_layout(rt, &J->lay, J->dec);
    if (i < 0) {
        js_jit_mem_free_all(J->mem);
        js_free_rt(rt, jobs);
        js_free_rt(rt, J);
        return;
    }
    if (i == 0) {
        rt->jit_none = JS_JIT_NO_LAYOUT;
#if QJS_JIT_DEBUG
        fprintf(stderr, "jit: a flag or field is not where js_jit_layout expects it\n");
        abort();
#endif
    } else if (jobs != NULL && !QJS_JIT_AHEAD && J->mem == NULL) {
        rt->jit_none = JS_JIT_NO_EXEC;
    }
    if (rt->jit_none == JS_JIT_NO_LAYOUT || jobs == NULL || (!QJS_JIT_AHEAD && J->mem == NULL)) {
        js_jit_mem_free_all(J->mem);
        js_free_rt(rt, jobs);
        js_free_rt(rt, J);
        return;
    }
    J->thunk = jit_thunk;
    J->call_stub = (uint8_t *)(void *)jit_call_stub;
    J->ctor_stub = (uint8_t *)(void *)jit_ctor_stub;
    J->lay.p_stack_limit = &J->stack_limit;
    J->lay.step_out = J->step_out;
    J->jobs = jobs;
    init_list_head(&J->want);
    prof_ops_init(J);
    J->njobs = JIT_JOBS_ALONE;
    for (i = 0; i < JIT_JOBS_ALONE; i++) {
        jobs[i].next = J->free;
        J->free = &jobs[i];
    }
    pthread_mutex_init(&J->lock, NULL);
    pthread_cond_init(&J->wake, NULL);
#if defined(_SC_NPROCESSORS_ONLN)
    {
        long n = sysconf(_SC_NPROCESSORS_ONLN);

        J->sync = n == 1;
        J->one_thread = n < JIT_CPUS;
    }
#endif
    J->stats = jit_env("QJS_JIT_STATS");
#if QJS_JIT_DEBUG
    if (js_env("QJS_JIT_SYNC") != NULL)
        J->sync = jit_env("QJS_JIT_SYNC") != 0;
    J->verify = jit_env("QJS_JIT_VERIFY");
    J->shown = jit_env("QJS_JIT_SHOWN");
    J->dump = jit_env("QJS_JIT_DUMP");
    J->log_dir = js_env("QJS_JIT_LOG");
    if (J->log_dir != NULL) {
        char name[512];

        snprintf(name, sizeof(name), "%s/log.txt", J->log_dir);
        J->log = fopen(name, "w");
        if (J->log != NULL) {
            setvbuf(J->log, NULL, _IOLBF, 0);       /* it matters most when the program does not get to its end */
            J->sync = js_env("QJS_JIT_SYNC") == NULL || atoi(js_env("QJS_JIT_SYNC")) != 0;     /* one compile at a time, in an order that repeats */
            J->dump = J->sync;
        }
    }
    J->exit_every = jit_env("QJS_JIT_EXIT_EVERY");
    J->tick = jit_env("QJS_JIT_TICK");             /* a small one makes the JIT look at functions that have hardly run */
    if (J->tick > 0 && J->tick < 4)
        J->tick = 4;                              /* parts of it are counted too */
    J->where = jit_env("QJS_JIT_WHERE");           /* the interpreter's frames, printed at every so many polls */
    J->only = js_env("QJS_JIT_ONLY");
    {
        const char *m = js_env("QJS_JIT_MODE");

        if (m != NULL)
            J->mode = !strcmp(m, "off") ? JS_JIT_OFF : !strcmp(m, "base") ? JS_JIT_BASELINE : JS_JIT_FULL;
    }
    J->max = js_env("QJS_JIT_MAX") ? jit_env("QJS_JIT_MAX") : -1;
#endif
    {
        const char *dir = js_env("QJS_JIT_PERFMAP");    /* the directory perf looks in */

#if QJS_EMBED
        if (dir == NULL)
            dir = JS_RELAXED_LOAD(js_jit_perf_dir);
#endif

        if (dir != NULL && *dir == '/') {
            char name[512];

            snprintf(name, sizeof(name), "%s/perf-%ld.map", dir, (long)getpid());
            J->perf = fopen(name, "a");
        }
    }
    rt->jit = J;
    js_jit_set_limit(rt);
    js_jit_tpls_init(J);
    if (!QJS_JIT_AHEAD)
        js_jit_speed_open(rt);
    js_jit_image_open(rt);
    if (QJS_JIT_AHEAD && J->image == NULL)
        J->mode = JS_JIT_OFF;
    pthread_mutex_lock(&js_jit_all_lock);
    J->next_all = js_jit_all;
    js_jit_all = J;
    pthread_mutex_unlock(&js_jit_all_lock);
}

/* The compiler's thread is made when there is something to compile. */
static void js_jit_start(JSJit *J)
{
    pthread_attr_t a;

    if (QJS_JIT_AHEAD || J->threaded || J->sync || J->quit)
        return;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, (size_t)4 << 20);
    if (pthread_create(&J->thread, &a, js_jit_thread, J) == 0)
        J->threaded = 1;
    else
        J->sync = 1;
    pthread_attr_destroy(&a);
}

/* A job waits although there is a thread. */
static void js_jit_start2(JSJit *J)
{
    pthread_attr_t a;

    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, (size_t)4 << 20);
    if (pthread_create(&J->thread2, &a, js_jit_thread, J) == 0)
        J->threaded2 = 1;
    else
        J->one_thread = 1;
    pthread_attr_destroy(&a);
}

/* For a runtime that only parses: it compiles nothing, and the file with saved code is for the program's own. Before there is any function. */
static void js_jit_none(JSRuntime *rt)
{
    JSJit *J = rt->jit;

    if (J == NULL)
        return;
    J->mode = JS_JIT_OFF;
    im_unmap(J);
    if (!QJS_JIT_AHEAD)
        im_save_free(J);
}

/* The runtime is about to be freed: nothing is compiled from now on, and nothing is kept for it. */
/* Nothing is compiled from now on, and the threads that compile are gone. */
static void js_jit_stop_threads(JSRuntime *rt)
{
    JSJit *J = rt->jit;
    int i;

    J->mode = JS_JIT_OFF;
    for (i = 0; i < JIT_JOBS; i++)
        jit_cancel(&J->jobs[i].in);
    if (J->threaded) {
        pthread_mutex_lock(&J->lock);
        J->quit = 1;
        pthread_cond_broadcast(&J->wake);
        pthread_mutex_unlock(&J->lock);
        pthread_join(J->thread, NULL);
        if (J->threaded2)
            pthread_join(J->thread2, NULL);
        J->threaded = J->threaded2 = 0;
    }
    if (!QJS_JIT_AHEAD && J->save != NULL) {
        im_build_file(rt);
        J->mode = JS_JIT_OFF;
    }
}

static void js_jit_stop(JSRuntime *rt)
{
    JSJit *J = rt->jit;
    int i;

    if (J == NULL)
        return;
    js_jit_stop_threads(rt);
    js_cells_end(rt);
    for (i = 0; i < JIT_FORIN_SPARES; i++) {
        JS_FreeValueRT(rt, J->forin_spare[i]);
        J->forin_spare[i] = JS_UNDEFINED;
    }
    for (i = 0; i < 2; i++) {
        JS_FreeValueRT(rt, J->mapit_spare[i]);
        J->mapit_spare[i] = JS_UNDEFINED;
    }
    for (i = 0; i < JIT_PAIRS; i++)
        jit_pair_drop(rt, &J->pair[i]);
    if (J->held_at == J->ncollect)
        js_drc_reconcile(rt);           /* objects of the nursery have shapes that only the table holds */
    jit_drop_held(rt);
    im_drop_nobody(J);
    J->quit = 1;
    J->todo = J->done = J->free = NULL;
    J->ndone = 0;
    for (i = 0; i < JIT_JOBS; i++) {
        JSJitJob *job = &J->jobs[i];

        if (job->co != NULL) {
            JSJitCode *co = job->co;

            job->co = NULL;
            co->job = NULL;
            jit_code_drop(rt, co);
        }
        if (job->arena)
            jj_arena_free(&job->in.arena);
        job->arena = 0;
    }
    for (i = 0; i < SELF_COUNT; i++) {
        JS_FreeValueRT(rt, J->selfs[i]);
        JS_FreeValueRT(rt, J->selfb[i]);
        J->selfs[i] = J->selfb[i] = JS_UNDEFINED;
    }
    jit_lits_free(rt, NULL);
}

/* After the last function was freed. */
static void js_jit_free(JSRuntime *rt)
{
    JSJit *J = rt->jit, **p;

    if (J == NULL)
        return;
#if QJS_JIT_DEBUG && defined(__x86_64__)
    if (J->stats == 3)
        for (int k = 0; k < 14; k++) {
            struct JitNat *q = &jit_nats[0];

            for (int i = 1; i < 512; i++)
                if (jit_nats[i].t > q->t)
                    q = &jit_nats[i];
            if (q->t != 0)
                JIT_SAY("native %-24s %10llu calls %8.1f M cycles\n", q->name, (unsigned long long)q->n, q->t / 1e6);
            q->t = 0;
        }
#endif
    if (J->stats && J->selfs_made != 0)
        JIT_SAY("jit: %u builtins in JavaScript\n", J->selfs_made);
    if (J->stats)
        JIT_SAY("jit: %llu baseline, %llu optimized (%llu bytes, %.1f ms), %llu refused, %llu exits, %llu thrown away, %llu regexps, %llu from a profile\n",
                (unsigned long long)J->st_base, (unsigned long long)J->st_opt, (unsigned long long)J->st_bytes, (double)J->st_ns / 1e6,
                (unsigned long long)J->st_fail, (unsigned long long)J->st_exit, (unsigned long long)J->st_inval,
                (unsigned long long)J->st_rx, (unsigned long long)J->st_seed);
    pthread_mutex_lock(&js_jit_all_lock);
    for (p = &js_jit_all; *p != NULL; p = &(*p)->next_all)
        if (*p == J) {
            *p = J->next_all;
            break;
        }
    pthread_mutex_unlock(&js_jit_all_lock);
    jit_rx_drop(J, 1);
    jit_rx_free_dead(J);
    if (J->rx_arena_ok)
        jj_arena_free(&J->rx_arena);
    js_jit_tpls_free(J);
    if (!QJS_JIT_AHEAD)
        js_jit_speed_free(J);
    while (J->nco_spare != 0)
        js_free_rt(rt, J->co_spare[--J->nco_spare]);
    js_jit_mem_free_all(J->mem);
    pthread_mutex_destroy(&J->lock);
    pthread_cond_destroy(&J->wake);
    if (J->perf != NULL)
        fclose(J->perf);
    if (J->log != NULL)
        fclose(J->log);
    im_unmap(J);
    if (!QJS_JIT_AHEAD)
        im_save_free(J);
    if (J->cut != NULL) {
        J->cut->kind = JS_STRING_KIND_NORMAL;       /* it counts no other string */
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_STRING, J->cut));
    }
    js_free_rt(rt, J->jobs);
    js_free_rt(rt, J);
    rt->jit = NULL;
}

static void jit_selfs_drop(JSJit *J)
{
    int i;

    J->ctx = NULL;
    for (i = 0; i < SELF_COUNT; i++) {
        JS_FreeValueRT(J->rt, J->selfs[i]);
        JS_FreeValueRT(J->rt, J->selfb[i]);
        J->selfs[i] = J->selfb[i] = JS_UNDEFINED;
    }
}

/* A context is going away. Code refers to its own context only, and is freed with its functions, which hold the context. */
static void js_jit_free_context(JSContext *ctx)
{
    JSJit *J = ctx->rt->jit;

    if (J != NULL)
        jit_lits_free(ctx->rt, ctx);
    if (J == NULL || J->ctx != ctx)
        return;
    if (!QJS_JIT_AHEAD)
        js_jit_speed_close(ctx->rt);
    jit_selfs_drop(J);
}

/* See JS_RunGCWithoutSiteCaches: before the functions forget what they met. */
static void js_jit_forget(JSRuntime *rt)
{
    JSJit *J = rt->jit;

    jit_sweep(rt);
    if (!J->lits_busy)
        jit_lits_free(rt, NULL);
    if (J->ctx == NULL)
        return;
    jit_selfs_drop(J);
    J->selfs_tried--;                       /* making them again is not the turn of another realm */
}

/* Compiled code compares and masks values with these; it may be there before anything is compiled in this context. */
static void js_jit_context_init(JSContext *ctx)
{
    ctx->jit_counted = (uint64_t)JJ_TAG_COUNTED_END << 48;
    _Static_assert(countof(ctx->jit_keep) == JSK_N, "a place for each");
    ctx->jit_exit = (const void *)jit_exit_stub;
    ctx->jit_keep[JSK_STORE_SLOT] = (const void *)jit_k_store_slot;
    ctx->jit_keep[JSK_STORE_ELEM] = (const void *)jit_k_store_elem;
    ctx->jit_keep[JSK_GROW] = (const void *)jit_k_grow;
    ctx->jit_keep[JSK_TRUTHY] = (const void *)jit_k_truthy;
    ctx->jit_keep[JSK_SEQ] = (const void *)jit_k_seq;
    ctx->jit_keep[JSK_NOTE] = (const void *)jit_k_note;
    ctx->jit_keep[JSK_YOUNG] = ctx->rt->nursery != NULL ? ctx->rt->nursery->cls : NULL;
    ctx->jit_keep[JSK_HELPERS] = ctx->rt->jit != NULL ? ctx->rt->jit->helper : NULL;  /* without memory for the JIT nothing is compiled */
    ctx->jit_ptr = 0xffffffffffffu;
    ctx->jit_exc = JJ_EXCEPTION;
    ctx->jit_undef = JJ_UNDEFINED;
    ctx->jit_false = JJ_FALSE;
#if QJS_FIELD4
    memcpy(ctx->jit_word_more, js_word_more, sizeof(js_word_more));
#endif
}

/* What has no saved code is not left to the interpreter any more. */
static void jit_compile_all(JSJit *J)
{
    struct list_head *el;

    if (J->image != NULL)
        J->image->only = 0;
    list_for_each(el, &J->fns) {
        JSJitFn *jf = list_entry(el, JSJitFn, link);

        if (jf->state == JIT_READY && !jf->watched)
            jf->state = JIT_COLD;               /* from now on it can be watched and compiled */
    }
}

int JS_GetJITMode(JSRuntime *rt)
{
    const JSJit *J = rt->jit;

    if (J == NULL)
        return rt->jit_none;
    return J->mode == JS_JIT_FULL && im_only(J) ? JS_JIT_AHEAD : J->mode;
}

void JS_SetJITMode(JSRuntime *rt, int mode)
{
    JSJit *J = rt->jit;
    struct list_head *el;

    if (J == NULL || J->quit || mode < JS_JIT_OFF || mode > JS_JIT_AHEAD)
        return;
    J->ahead = mode == JS_JIT_AHEAD;
    if (mode == JS_JIT_AHEAD) {
        mode = J->image != NULL ? JS_JIT_FULL : JS_JIT_OFF;
        if (J->image != NULL)
            J->image->only = 1;
    } else if (mode == JS_JIT_FULL && im_only(J)) {
        jit_compile_all(J);
    }
    if (mode == J->mode)
        return;
    if (mode < JS_JIT_FULL)
        js_jit_invalidate_kind(rt, JIT_USES_ALL);
    list_for_each(el, &J->fns) {
        JSJitFn *jf = list_entry(el, JSJitFn, link);

        if (mode < JS_JIT_FULL && JIT_IS_PROF(jf->state))
            jf->state = JIT_READY;                  /* with what it has seen so far */
        else if (mode == JS_JIT_FULL && jf->state == JIT_REFUSED && jf->sup == 3)
            jf->state = JIT_COLD;                   /* nobody looked at it yet */
        js_jit_set_tab(rt, jf->b);
    }
    J->mode = mode;
}

#if QJS_JIT_DEBUG
/* For tests that say when a function is compiled: 1 watches it from now on, 2 compiles it with what was seen, however little that is,
   and 2 + 4 * n makes that code leave at every nth check.
   Returns the state it is in: 0 not compiled, 1 watched, 2 with optimized code, 3 refused, -1 not a function of the program. */
int JS_JITTestFunction(JSContext *ctx, JSValueConst func, int what)
{
    JSRuntime *rt = ctx->rt;
    JSJit *J = rt->jit;
    JSFunctionBytecode *b;
    JSJitFn *jf;
    int exits = what >> 2;

    what &= 3;
    if (JS_VALUE_GET_TAG(func) != JS_TAG_OBJECT || !js_class_has_bytecode(JS_CLASS(JS_VALUE_GET_OBJ(func))))
        return -1;
    b = JS_VALUE_GET_OBJ(func)->u.func.function_bytecode;
    if (J == NULL || J->mode == JS_JIT_OFF || J->image != NULL)
        return 0;
    if (what != 0) {
        if (b->is_lazy) {
            if (!js_is_late(b) && js_materialize_function_body(ctx, b))
                JS_FreeValue(ctx, JS_GetException(ctx));
            if (b->is_lazy)
                js_late_expect_calls(b);
            if (b->is_lazy && js_has_baseline(b))
                js_late_expect_calls(b);
        }
        if (b->is_lazy || (jf = jit_fn(rt, b)) == NULL)
            return 0;
        if (jf->state == JIT_COLD) {
            jf->ticks = jf->wait + 1;               /* as hot as it takes */
            jit_heat(ctx, b, NULL);
        }
        if (what == 2 && JIT_IS_PROF(jf->state)) {
            jf->state = JIT_READY;
            js_jit_set_tab(rt, b);
        }
        if (what == 2 && jf->state == JIT_READY && !jf->no_entry) {
            int before = J->exit_every;

            if (exits > 0)
                J->exit_every = exits;
            js_jit_request(ctx, b, 0, !jit_unframed(b), NULL);
            J->exit_every = before;
        }
    }
    jf = b->jit;
    return jf == NULL || jf->state == JIT_COLD ? 0 : jf->state == JIT_REFUSED ? 3 : b->jit_opt != NULL ? 2 : 1;
}
#endif

/* What is over the limit is not freed at once: optimized code goes when nothing runs in it, baseline code with its function. */
void JS_SetJITMemoryLimit(JSRuntime *rt, size_t bytes)
{
    JSJit *J = rt->jit;

    if (J == NULL)
        return;
    J->mem_limit = bytes;
    js_jit_mem_set_limit(J->mem, bytes);
    if (js_jit_mem_used(J->mem) > bytes)
        js_jit_invalidate_kind(rt, JIT_USES_ALL);
}

/* The runtime is near its memory target (JS_SetMemoryTarget): nothing is compiled, and optimized code goes at the
   next poll. Not now: this may be inside of an allocation, whose caller has chosen the code that it is about to enter. */
static void js_jit_memory_tight(JSRuntime *rt, bool tight)
{
    JSJit *J = rt->jit;

    if (J == NULL || J->tight == tight)
        return;
    J->tight = J->drop = tight;
}
static size_t js_jit_memory_used(JSRuntime *rt) { return rt->jit != NULL && rt->jit->mem != NULL ? js_jit_mem_used(rt->jit->mem) : 0; }

/* ---- regexps ---- */

/* The poll in a long match runs the embedder's handler, and that may run JS. No matcher is freed meanwhile. */
int js_jit_rx_poll(void *opaque)
{
    JSJit *J = ((JSContext *)opaque)->rt->jit;
    int r;

    J->rx_busy++;
    r = lre_check_timeout(opaque) ? 1 : 0;
    J->rx_busy--;
    return r;
}

static void jit_rx_free_dead(JSJit *J)
{
    JSJitRx *r;
    int k;

    while ((r = J->rx_dead) != NULL) {
        J->rx_dead = r->next;
        for (k = 0; k < 2; k++) {
            if (r->code[k] && !(r->kept >> k & 1))
                js_jit_mem_free(J->mem, r->code[k], r->len[k]);
            js_free_rt(J->rt, r->data[k]);
        }
        js_free_rt(J->rt, r->bc);
        js_free_rt(J->rt, r);
    }
}

/* An analysis that names `r` is dropped. The code stays: programs make the same pattern again and again. */
static void js_jit_regexp_free(JSRuntime *rt, struct JSJitRx *r)
{
    (void)rt;
    r->uses--;
}

/* Take what no analysis names, or everything, out of the table. */
static void jit_rx_drop(JSJit *J, int all)
{
    uint32_t i;

    for (i = 0; i < JIT_RX_SLOTS; i++) {
        JSJitRx **p = &J->rx_tab[i], *r;

        while ((r = *p) != NULL) {
            if (r->uses != 0 && !all) {
                p = &r->next;
                continue;
            }
            *p = r->next;
            r->next = J->rx_dead;
            J->rx_dead = r;
            J->nrx--;
        }
    }
    if (J->rx_busy == 0)
        jit_rx_free_dead(J);
}

/* The entry for a program, by its content. */
static JSJitRx *jit_rx_find(JSJit *J, const uint8_t *bc, uint32_t len)
{
    uint64_t h = len * 0x9e3779b97f4a7c15u, w;
    uint32_t i;
    JSJitRx *r;

    for (i = 0; i + 8 <= len; i += 8) {
        memcpy(&w, bc + i, 8);
        h = (h ^ w) * 0x9e3779b97f4a7c15u;
        h ^= h >> 32;
    }
    for (; i < len; i++)
        h = (h ^ bc[i]) * 0x100000001b3u;
    h ^= h >> 32;
    for (r = J->rx_tab[h % JIT_RX_SLOTS]; r != NULL; r = r->next)
        if (r->hash == h && r->bc_len == len && !memcmp(r->bc, bc, len))
            return r;
    if (J->nrx >= JIT_RX_MAX)
        jit_rx_drop(J, 0);
    if (J->nrx >= JIT_RX_MAX || (r = js_mallocz_rt(J->rt, sizeof(*r))) == NULL)
        return NULL;
    r->bc = js_malloc_rt(J->rt, len + 1);
    if (r->bc == NULL) {
        js_free_rt(J->rt, r);
        return NULL;
    }
    memcpy(r->bc, bc, len);
    r->bc_len = len;
    r->hash = h;
    r->next = J->rx_tab[h % JIT_RX_SLOTS];
    J->rx_tab[h % JIT_RX_SLOTS] = r;
    J->nrx++;
    return r;
}

static int jit_rx_place(JSJit *J, JSJitRx *r, int k, const JJRxOut *o)
{
    uint8_t *code, *data = js_malloc_rt(J->rt, o->data_len + 8);
    uint32_t i;
    int ok = 1;

    if (data == NULL)
        return 0;
    code = js_jit_mem_alloc(J->mem, o->len, 1);
    if (code == NULL || js_jit_mem_begin(J->mem, code, o->len) != 0) {
        if (code != NULL)
            js_jit_mem_free(J->mem, code, o->len);
        js_free_rt(J->rt, data);
        return 0;
    }
    memcpy(data, o->data, o->data_len);
    for (i = 0; i < o->nlabels; i++) {
        uint64_t a = (uintptr_t)(code + o->labels[i]);

        memcpy(data + 8 * i, &a, 8);
    }
    for (i = 0; i < o->nbases; i++) {
        uint64_t a = (uintptr_t)data;

        memcpy(o->code + o->bases[i], &a, 8);
    }
    memcpy(code, o->code, o->len);
    for (i = 0; i < o->nrelocs && ok; i++)
        ok = js_jit_link_helper(J->mem, code + o->relocs[i].pos, J->helper[o->relocs[i].helper], 0) == 0;
    js_jit_mem_end(J->mem);
    if (!ok) {
        js_jit_mem_free(J->mem, code, o->len);
        js_free_rt(J->rt, data);
        return 0;
    }
    r->code[k] = code;
    r->len[k] = o->len;
    r->data[k] = data;
    return 1;
}

/* A pattern without a matcher of its own is about to be matched. */
static void js_jit_regexp(JSContext *ctx, JSReReq *e, const JSString *str, int start)
{
    JSJit *J = ctx->rt->jit;
    JSJitRx *r = e->jit_rx;
    int k = str->is_wide_char;

    if (r == NULL) {
        if (J == NULL || J->mode < JS_JIT_FULL || e->jit_no || e->aot != NULL || J->tight)
            return;
        r = e->bc->is_wide_char ? NULL : jit_rx_find(J, str8(e->bc), e->bc->len);
        if (r == NULL) {
            e->jit_no = 1;
            return;
        }
        r->uses++;
        e->jit_rx = r;
    }
    if (!(r->made >> k & 1)) {
        JJRxOut o;

        if (!(r->sought >> k & 1)) {
            r->sought |= (uint8_t)(1 << k);
            if ((r->code[k] = im_rx(J, r->hash, r->bc, r->bc_len, k)) != NULL) {
                r->kept |= (uint8_t)(1 << k);
                r->made |= (uint8_t)(1 << k);
                J->st_rx++;
                goto made;
            }
        }
        if (im_only(J))
            return;
        /* compiling costs about as much per byte of the pattern as it saves on some characters of a subject */
        r->heat += 8 + (start < (int)str->len ? min_uint32(str->len - (uint32_t)start, 1 << 16) : 0);
        if (r->heat < JIT_RX_HOT + JIT_RX_HOT_BYTE * r->bc_len || J->mode < JS_JIT_FULL)
            return;
        r->made |= (uint8_t)(1 << k);
        if (!J->rx_arena_ok) {
            if (QJS_JIT_AHEAD || jj_arena_init(&J->rx_arena, js_jit_host(J->rt)) != 0)
                return;
            J->rx_arena_ok = 1;
        }
        jj_arena_reset(&J->rx_arena);
        if (jj_rx_compile(&J->rx_arena, r->bc, r->bc_len, k ? 16 : 8, 0, &o) && jit_rx_place(J, r, k, &o))
            J->st_rx++;
        jj_arena_count(&J->rx_arena);
    made:
        r->e.fn8 = (LreAotFn)(void *)r->code[0];
        r->e.fn16 = (LreAotFn)(void *)r->code[1];
    }
    if (r->code[0] != NULL || r->code[1] != NULL)
        e->aot = &r->e;
}

#include "quickjs-jit-app.inc"
