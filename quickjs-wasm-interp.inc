/*
 * WebAssembly: the interpreter. Included by quickjs-wasm-rt.inc.
 *
 * A function is translated when it is interpreted for the first time (quickjs-wasm-itrans.inc), into code for a machine with registers: the slots of
 * the function's frame. The instructions are in quickjs-wasm-iops.inc. The module has been validated, so nothing is checked here but what compiled
 * code checks as well.
 *
 * Code is an array of cells with 8 bytes. The first cell of an instruction is the address of the C function that does it; the function ends with a
 * jump to the next one. What the machine needs all the time is passed on as arguments, which stay in registers: the place in the code, the frame, the
 * memory, and the last result of each class (`r` an integer or reference, `f`, `d`, `v`), so a value that is used at once never waits for the
 * memory. A compiler without such jumps gets the same instructions as the cases of one switch.
 *
 * Frames are in a block of their own, one after the other: parameters, the place to return to, the other locals, the operands. The arguments of a
 * call are the last operands of the caller, and the callee's frame starts with them: they are not copied. jw_sweep looks at this block as at the stack.
 * A call between interpreted functions takes nothing from the C stack, also when they belong to different instances (jw_abroad). A trap leaves the
 * interpreter as it leaves compiled code: nothing in between owns anything.
 *
 * A value of 32 bits has a clear upper half in its slot, as in a register of compiled code; one of type f32 leaves that half as it was. A vector
 * has two slots.
 */

#ifndef JW_THREADED
#if defined(__clang__) && defined(__has_attribute)
#if __has_attribute(preserve_none) && __has_attribute(musttail) && (JJ_X64 || defined(__aarch64__))
#define JW_THREADED 1
#endif
#endif
#endif
#ifndef JW_THREADED
#define JW_THREADED 0
#endif

typedef union JWSlot {
    uint64_t u;
    uint32_t w;
    float f;
    double d;
    const union JWCell *p;
    JWInstance *in;
} JWSlot;
_Static_assert(sizeof(JWSlot) == 8, "a vector has two");

#if QJS_WASM_SIMD
/* The compiler knows vectors as types, whose operators work on every lane. */
#define JW_VTYPE(N, T) typedef T N __attribute__((vector_size(16)))
JW_VTYPE(JWX, uint64_t);
JW_VTYPE(JWVu8, uint8_t);
JW_VTYPE(JWVs8, int8_t);
JW_VTYPE(JWVu16, uint16_t);
JW_VTYPE(JWVs16, int16_t);
JW_VTYPE(JWVu32, uint32_t);
JW_VTYPE(JWVs32, int32_t);
JW_VTYPE(JWVs64, int64_t);
JW_VTYPE(JWVf32, float);
JW_VTYPE(JWVf64, double);
typedef union JWQ {
    JWVu8 b;
    JWVs8 sb;
    JWVu16 h;
    JWVs16 sh;
    JWVu32 w;
    JWVs32 sw;
    JWX q;
    JWVs64 sq;
    JWVf32 f;
    JWVf64 d;
} JWQ;
#define JW_VPARAM , JWX v
#define JW_VARG , v
#else
#define JW_VPARAM
#define JW_VARG
#endif

typedef union JWCell JWCell;
/* On x86-64 the first four are in r12 to r15, which take a byte more in every instruction that uses them; what is used most comes behind. */
#define JW_PARAMS JWInstance *in, JWSlot *lim, uint8_t *mem, uint64_t size, const JWCell *pc, JWSlot *fp, uint64_t r, uint32_t poll, float f, double d JW_VPARAM
#define JW_ARGS_ON in, lim, mem, size, pc, fp, r, poll, f, d JW_VARG

union JWCell {
#if JW_THREADED
    __attribute__((preserve_none)) void (*h)(JW_PARAMS);
#endif
    const union JWCell *p;
    uint64_t u;
    double fd;
    float ff;
    struct { uint16_t a, b; union { uint32_t k; float g; struct { uint16_t c, d; }; }; };
    struct { uint32_t x, y; };
    uint32_t h2[2];
    uint16_t hw[4];
};
_Static_assert(sizeof(JWCell) == 8, "the translator counts in it");

/* What catches exceptions of the cells from `from` to before `to`. The last one of a function that has the place of a throw is the innermost,
   `outer` the number, plus one, of the one that is asked next. */
typedef struct JWTry { uint32_t from, to, outer, first; } JWTry;       /* first: its first clause, plus one */
/* The values of an exception with the tag go to the slots from `vals` on, the exception to slot `exn`; then the cell `to` is next. */
typedef struct JWClause { uint32_t tag, to, vals, exn, next; } JWClause;
#define JW_ANY_TAG  0xffffffffu
#define JW_NO_SLOT  0xffffffffu

/* Of code for a debugger: a STOP, and the byte in the module it stands in front of. Of other code: where an instruction starts. */
typedef struct JWMark { uint32_t cell, at; } JWMark;

struct JWIFn {
    JWIFn *next;                    /* the functions of the module that have code for the interpreter */
    uint32_t len, frame;            /* cells and slots */
    uint8_t loops;
    uint32_t hdr, ntries;           /* the slot with the place to return to */
    const JWTry *tries;
    const JWClause *clauses;
    JWMark *marks;                  /* by the cell; from jw_malloc. NULL: not asked for yet, or the code has none */
    uint32_t nmarks, index;         /* and its number, without the imported ones */
    JWCell code[];                  /* and then the tries and clauses */
};

static void jw_ifn_free(JWIFn *f)
{
    if (f != NULL)
        jw_free(f->marks);
    jw_free(f);
}

/* The interpreter's stack is as large as the thread's, within these. A host that counts what it gives can set a lower most. */
#define JW_FRAMES_MIN   ((size_t)1 << 20)
#ifndef JW_FRAMES_MAX
#define JW_FRAMES_MAX   ((size_t)16 << 20)
#endif

/* ---- arithmetic that C has no operator for ---- */

static inline uint32_t jw_w32(float x) { uint32_t u; memcpy(&u, &x, 4); return u; }
static inline uint64_t jw_w64(double x) { uint64_t u; memcpy(&u, &x, 8); return u; }
static inline float jw_f32(uint32_t u) { float x; memcpy(&x, &u, 4); return x; }
static inline double jw_f64(uint64_t u) { double x; memcpy(&x, &u, 8); return x; }

/* To an integer, i32, u32, i64 or u64, by the nearest one there is; 0 for a NaN. */
static inline __attribute__((always_inline)) uint64_t jw_sat(double x, int kind)
{
    if (x != x)
        return 0;
    switch (kind) {
    case 0: return x <= -2147483648.0 ? 0x80000000u : x >= 2147483647.0 ? 0x7fffffffu : (uint32_t)(int32_t)x;
    case 1: return x <= 0 ? 0 : x >= 4294967295.0 ? 0xffffffffu : (uint32_t)(int64_t)x;
    case 2: return x < -9223372036854775808.0 ? (uint64_t)1 << 63 : x >= 9223372036854775808.0 ? ~((uint64_t)1 << 63) : (uint64_t)(int64_t)x;
    default: return x <= 0 ? 0 : x >= 18446744073709551616.0 ? ~(uint64_t)0 : (uint64_t)x;
    }
}

static inline double jw_minmax(double a, double b, int max)
{
    if (a != a || b != b)
        return a + b;
    if (a == b)
        return (signbit(a) != 0) != (max != 0) ? a : b;
    return (a < b) != (max != 0) ? a : b;
}

/* Rounding, also of numbers that were an f32. Where the processor has no instruction for it that every machine can run, the way over an integer
   is shorter than a call. */
#if defined(__aarch64__) || defined(__SSE4_1__)
static inline double jw_floor(double x) { return __builtin_floor(x); }
static inline double jw_ceil(double x) { return __builtin_ceil(x); }
static inline double jw_ftrunc(double x) { return __builtin_trunc(x); }
static inline double jw_near(double x) { return __builtin_rint(x); }
#else
#define JW_WHOLE 4503599627370496.0         /* from here on every number is an integer; it is false for a NaN too */
static inline double jw_floor(double x)
{
    double t;

    if (!(fabs(x) < JW_WHOLE))
        return x != x ? x + x : x;
    t = (double)(int64_t)x;
    return copysign(t > x ? t - 1 : t, x);
}
static inline double jw_ceil(double x)
{
    double t;

    if (!(fabs(x) < JW_WHOLE))
        return x != x ? x + x : x;
    t = (double)(int64_t)x;
    return copysign(t < x ? t + 1 : t, x);
}
static inline double jw_ftrunc(double x)
{
    return !(fabs(x) < JW_WHOLE) ? x != x ? x + x : x : copysign((double)(int64_t)x, x);
}
static inline double jw_near(double x)
{
    double t = copysign(JW_WHOLE, x);

    return !(fabs(x) < JW_WHOLE) ? x != x ? x + x : x : copysign(x + t - t, x);
}
#undef JW_WHOLE
#endif
/* sqrt() in C also sets errno, which takes a test and a call */
#if defined(__SSE2__)
static inline double jw_sqrt(double x) { __m128d a = _mm_set_sd(x); return _mm_cvtsd_f64(_mm_sqrt_sd(a, a)); }
static inline float jw_sqrtf(float x) { return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x))); }
#else
static inline double jw_sqrt(double x) { return sqrt(x); }
static inline float jw_sqrtf(float x) { return sqrtf(x); }
#endif

#if QJS_WASM_SIMD
#include "quickjs-wasm-ivec.inc"
#endif

/* ---- calls ---- */

/* The slots the parameters or the results of a function take. */
static uint32_t jw_words(const JWFunc *f, int results)
{
    const JWType *t = jw_type_of(f);
    const JWVal *v = results ? t->v + t->np : t->v;
    uint32_t i, n = results ? t->nr : t->np, k = n;

    if (t->vec)
        for (i = 0; i < n; i++)
            k += v[i] == JWT_V128;
    return k;
}

/* What a function has in its slots in front of the instruction at byte `at` of the module: its locals and then the operands, the lowest first. */
typedef struct JWProbeVal { uint32_t slot; uint8_t type; } JWProbeVal;
typedef struct JWProbe {
    uint32_t at, nlocals, nstack;
    uint8_t found, notes;           /* notes: only JWIFn.marks are wanted */
    JWProbeVal *v;                  /* from jw_malloc */
} JWProbe;

static JWIFn *jw_translate(const JWModule *m, uint32_t i, JWProbe *probe);

/* The code to interpret function `i`, without the imported ones. */
static const JWIFn *jw_ifn(JWInstance *in, uint32_t i)
{
    JWModule *m = in->own->m;
    JWCodes *c = m->code;

    jw_memory_as(m);
    if (c->ifn == NULL)
        c->ifn = jw_calloc(m->nfuncs - m->nimpf + 1, sizeof(*c->ifn));
    if (c->ifn != NULL && c->ifn[i] == NULL)
        if ((c->ifn[i] = jw_translate(m, i, NULL)) != NULL) {
            c->ifn[i]->next = c->ifns;
            c->ifns = c->ifn[i];
            c->ifn[i]->index = i;
        }
    if (c->ifn == NULL || c->ifn[i] == NULL) {
        JS_ThrowOutOfMemory(in->own->ctx);
        jw_unwind(in->own->ctx->rt);
    }
    return c->ifn[i];
}

static int jw_has_loop(JWInstance *in, uint32_t i) { return jw_ifn(in, i)->loops; }

/* An interpreted function calls `f`, with arguments at `a`, where its results are afterwards. If that one is interpreted too nothing is called
   yet: the start of its code is returned. `at` is the instruction for the call; the next time it goes there at once if it can. */
static __attribute__((noinline)) const JWCell *jw_reach(JWInstance *in, JWFunc *f, JWSlot *a, const JWCell *at);

/* `f` belongs to another instance than its caller. Its frame starts three slots after `to`, and in front of it is what is needed to come back:
   the caller's instance, the place in its code, and the slots the results have. The callee returns to an instruction that uses this. */
static __attribute__((noinline)) JWSlot *jw_abroad(JWInstance *in, JWFunc *f, const JWSlot *a, JWSlot *to, const JWCell *ret)
{
    memmove(to + 3, a, jw_words(f, 0) * sizeof(*a));
    to[0].in = in;
    to[1].p = ret;
    to[2].u = jw_words(f, 1);
    return to + 3;
}

/* In front of a function that does an instruction and may trap: jw_trap_at asks for this when it was not compiled code that called it. */
#define JW_HERE(in, fp, pc) ((in)->own->slots = (fp), (in)->own->pc = (pc) + 1)

/* Of the instruction at `pc`, in the frame `fp`. */
static __attribute__((noinline, noreturn)) void jw_trap_in(JWInstance *in, uint32_t kind, JWSlot *fp, const JWCell *pc)
{
    JWOut o = { .in = in, .slots = fp, .pc = pc + 1 };

    jw_out(in->own->ctx->rt, &o, __builtin_frame_address(0));
    jw_trap_now(in, kind);
}

/* The frames end at `top` when something else runs that may come back here, or that looks for references. The function's own starts at `fp`, and
   `pc` is in its code. */
static __attribute__((noinline)) void jw_poll_at(JWInstance *in, JWSlot *top, JWSlot *fp, const JWCell *pc)
{
    JWStore *st = in->own->ctx->rt->wasm;

    st->ftop = top;
#if JS_ENABLE_DEBUGGER
    if (unlikely(in->own->ctx->rt->prof_cpu)) {
        JWOut o = { .in = in, .slots = fp, .pc = pc + 1 };

        jw_out(in->own->ctx->rt, &o, __builtin_frame_address(0));
        jw_poll_now(in);
        st->out = o.prev;
        return;
    }
#endif
    (void)fp;
    (void)pc;
    jw_poll_now(in);
}
/* The function `pc` is in. The one that is found becomes the first, so the next time it is found at once. */
static JWIFn *jw_ifn_at(JWInstance *in, const JWCell *pc)
{
    JWCodes *c = in->own->m->code;
    JWIFn **p, *f;

    for (p = &c->ifns; (f = *p) != NULL && (size_t)((const uint8_t *)pc - (const uint8_t *)f->code) >= f->len * sizeof(JWCell); p = &f->next)
        ;
    *p = f->next;
    f->next = c->ifns;
    c->ifns = f;
    return f;
}
/* The same from a loop: which function `pc` is in says how large the frame is. */
static __attribute__((noinline)) void jw_poll_loop(JWInstance *in, JWSlot *fp, const JWCell *pc)
{
    jw_poll_at(in, fp + jw_ifn_at(in, pc)->frame, fp, pc);
}

static const JWCell jw_back[2], jw_exit[2];
#if JS_ENABLE_DEBUGGER
static void js_wasm_debug_info(const JSDebugFrame *f, JSDebugFrameInfo *info);
#endif

/* From a frame, which returns to `*pc`, to the one that called it, in the same run of the machine. False: there is none. */
static bool jw_outer(JWInstance **in, JWSlot **fp, const JWCell **pc)
{
    if (*pc == &jw_back[1]) {
        *fp -= 3;
        *in = (*fp)[0].in;
        *pc = (*fp)[1].p;
    }
    /* also behind the way back: the outermost function made a call to another instance that returns for it */
    if (*pc == &jw_exit[1])
        return false;
    *fp -= (*pc)[-1].x;
    return true;
}

/* There is no room for the frame at `fp`, which has nothing in it yet: the place is the call. */
static __attribute__((noinline, noreturn)) void jw_full(JWInstance *in, JWSlot *fp, const JWCell *pc)
{
    JWInstance *at = in;
    JWOut o = { 0 };

    if (jw_outer(&at, &fp, &pc))
        o = (JWOut){ .in = at, .slots = fp, .pc = pc };
    jw_out(in->own->ctx->rt, &o, __builtin_frame_address(0));
    jw_trap_now(in, JWTR_STACK);
}

#if JS_ENABLE_DEBUGGER
/* A frame ends that returns to `pc`, and what runs next may not say where it is: the run's place becomes that of the next frame which does. */
static __attribute__((noinline)) void jw_left(JWInstance *in, JWSlot *fp, const JWCell *pc)
{
    JWRun *q = in->own->ctx->rt->wasm->run;

    q->in = NULL;
    while (jw_outer(&in, &fp, &pc)) {
        if (in->own->m->stops) {
            q->in = in;
            q->fp = fp;
            q->pc = pc;
            break;
        }
        pc = fp[jw_ifn_at(in, pc - 1)->hdr].p;
    }
}
#define JW_LEFT(in, fp, pc) do { if (unlikely((in)->own->m->stops)) jw_left(in, fp, pc); } while (0)

#if JW_TEST_ENV
/* The frames as a debugger sees them: each has a place, and the innermost is that of `fp`, if it is not NULL. Many of them are looked at only now and
   then: this runs at each instruction. */
static __attribute__((noinline)) void jw_test_walk(JSRuntime *rt, const JWSlot *fp)
{
    JSDebugWalk w;
    JSDebugFrame f;
    static uint32_t turn;
    const int most = __atomic_add_fetch(&turn, 1, __ATOMIC_RELAXED) % 16 == 0 ? 64 : 4;
    int i;

    js_debug_walk_init(rt, &w);
    for (i = 0; i < most && js_debug_walk_next(rt, &w, &f); i++) {
        JSDebugFrameInfo info = { 0 };

        if (f.wasm != NULL)
            js_wasm_debug_info(&f, &info);
        if ((f.wasm != NULL && info.func_col == 0) || (i == 0 && fp != NULL && f.wasm_fp != fp)) {
            fprintf(stderr, "a frame of WebAssembly at level %d is not right\n", i);
            abort();
        }
    }
}
#endif

/* The program is at a STOP. 1: with an exception. */
static __attribute__((noinline)) int jw_stop(JWInstance *in, JWSlot *fp, const JWCell *pc)
{
    JSContext *ctx = in->own->ctx;
    JWOut o = { .in = in, .slots = fp, .pc = pc + 1 };

    ctx->rt->wasm->ftop = fp + jw_ifn_at(in, pc)->frame;
#if JW_TEST_ENV
    if (jw_test_mode() >= 4)
        jw_test_walk(ctx->rt, fp);
    if (jw_test_mode() == 5)
        JS_RunGC(ctx->rt);
#endif
    if (ctx->debug_trace == NULL || !js_atomic_load_relaxed(&ctx->debug_trace_armed))
        return 0;
    /* what is evaluated at the stop has these frames in its backtraces */
    jw_out(ctx->rt, &o, __builtin_frame_address(0));
    if (ctx->debug_trace(ctx, JS_ATOM_NULL, JS_ATOM_NULL, 1, (int)pc[1].x + 1, 0, ctx->debug_trace_opaque) != 0 && !JS_HasException(ctx))
        JS_ThrowInternalError(ctx, "aborted by debugger");
    ctx->rt->wasm->out = o.prev;
    return JS_HasException(ctx);
}

/* An exception is thrown. The debugger is told while the frame of the instruction is there, if it is one of code with stops; else the function of
   JavaScript that the exception comes to tells it. */
static __attribute__((noinline)) void jw_tell_thrown(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    JSDebugWalk w;
    JSDebugFrame f;

    if (likely(ctx->debug_exception == NULL) || JS_IsUncatchableError(rt->current_exception))
        return;
    js_debug_walk_init(rt, &w);
    if (js_debug_walk_next(rt, &w, &f) && f.wasm != NULL)
        js_debug_exception(ctx);
}

static bool js_wasm_prof_step(JSRuntime *rt, JSDebugWalk *w, JSDebugFrame *out);
static const JWOut *js_wasm_prof_outs(JSRuntime *rt) { return rt->wasm != NULL ? rt->wasm->out : NULL; }
static const JWRun *js_wasm_debug_runs(JSRuntime *rt) { return rt->wasm != NULL ? rt->wasm->run : NULL; }
/* The next frame of WebAssembly, if it is further in than what the walk through the frames of the engine comes to next. */
static bool js_wasm_debug_step(JSRuntime *rt, JSDebugWalk *w, JSDebugFrame *out)
{
    for (;;) {
        JWInstance *in;
        JWSlot *fp;
        const JWCell *pc;
        bool found;

        if (w->prof)
            return js_wasm_prof_step(rt, w, out);
        if (!w->in_run) {
            const JWRun *q = w->run;

            if (q == NULL || w->it.light != NULL || q->sf != w->it.sf)
                return false;
            w->run = q->prev;
            w->wasm = q->in;
            w->wasm_fp = q->fp;
            w->wasm_pc = q->pc;
            w->in_run = q->in != NULL;
            continue;
        }
        in = (JWInstance *)w->wasm;
        fp = w->wasm_fp;
        pc = w->wasm_pc;
        found = in->own->m->stops;
        if (found) {
            memset(out, 0, sizeof(*out));
            out->pos = out->vals = UINT32_MAX;
            out->wasm = in;
            out->wasm_fp = fp;
            out->wasm_pc = pc;
        }
        pc = fp[jw_ifn_at(in, pc - 1)->hdr].p;
        w->in_run = jw_outer(&in, &fp, &pc);
        w->wasm = in;
        w->wasm_fp = fp;
        w->wasm_pc = pc;
        if (found)
            return true;
    }
}

/* Where the function of a function object starts, if the program can stop in it. */
static bool js_wasm_debug_place(JSContext *ctx, JSValueConst v, uint32_t *script, int *line, int *col)
{
    JWFunc *f = ctx->rt->wasm != NULL ? jw_exported(ctx, v) : NULL;
    const JWModule *m;

    if (f == NULL || (f = jw_origin(f))->idx & JWF_HOST)
        return false;
    m = jw_home(f)->own->m;
    if (!m->stops || m->script == 0)
        return false;
    *script = m->script;
    *line = 1;
    *col = (int)m->body[(f->idx & JWF_IDX) - m->nimpf].off + 1;
    return true;
}

static void js_wasm_debug_info(const JSDebugFrame *f, JSDebugFrameInfo *info)
{
    JWInstance *in = (JWInstance *)f->wasm;
    const JWModule *m = in->own->m;
    const JWCell *pc = f->wasm_pc;
    const JWIFn *fn = jw_ifn_at(in, pc - 1);
    const uint32_t cell = (uint32_t)(pc - fn->code);
    uint32_t lo = 0, hi = fn->nmarks, i;

    /* the last one in front of `pc`, which is behind it */
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;

        if (fn->marks[mid].cell < cell)
            lo = mid + 1;
        else
            hi = mid;
    }
    info->script_id = m->script;
    info->realm = in->own->ctx;
    info->is_strict = true;
    info->activation = f->wasm_fp;
    info->line = info->func_line = info->func_end_line = 1;
    if (lo == 0)
        return;
    info->col = (int)fn->marks[lo - 1].at + 1;
    for (i = 0; i < m->nfuncs - m->nimpf; i++)
        if (fn->marks[lo - 1].at - m->body[i].off < m->body[i].len) {
            info->func_col = (int)m->body[i].off + 1;
            info->func_end_col = (int)(m->body[i].off + m->body[i].len);
            break;
        }
}
#else
#define JW_LEFT(in, fp, pc) do { } while (0)
#endif

static __attribute__((noinline)) const JWCell *jw_catch(JWInstance *in, JWSlot *fp, const JWCell *pc);
/* What jw_reach returns when the call has thrown. */
static const JWCell jw_thrown[1];

/* Instructions that are done by a function, by the numbers the ones behind the prefix 0xfc have, and some more. */
enum { JWOT_TABGET = 32, JWOT_TABSET, JWOT_REFFUNC, JWOT_GLOBSET, JWOT_MEMGROW, JWOT_NONNULL, JWOT_ATOMIC, JWOT_WAIT };
static __attribute__((noinline)) void jw_other(JWInstance *in, JWSlot *fp, const JWCell *pc)
{
    JWSlot *a = &fp[pc[1].x];
    const uint32_t op = pc[1].y, i = pc[2].x, j = pc[2].y;

    JW_HERE(in, fp, pc);
    switch (op) {
    case 8: jwh_MEM_INIT(in, (uint64_t)j << 32 | i, a[0].w, a[1].w, a[2].w); break;
    case 9: jwh_DATA_DROP(in, i); break;
    case 10: jwh_MEM_COPY(in, a[0].w, a[1].w, a[2].w, i << 16 | j); break;
    case 11: jwh_MEM_FILL(in, a[0].w, a[1].w, a[2].w, i); break;
    case 12: jwh_TAB_INIT(in, (uint64_t)i << 32 | j, a[0].w, a[1].w, a[2].w); break;
    case 13: jwh_ELEM_DROP(in, i); break;
    case 14: jwh_TAB_COPY(in, (uint64_t)j << 32 | i, a[0].w, a[1].w, a[2].w); break;
    case 15: a[0].u = jwh_TAB_GROW(in, i, a[0].u, a[1].w); break;
    case 16: a[0].u = (uint32_t)jw_tabref(in, i)->n; break;
    case 17: jwh_TAB_FILL(in, i, a[0].w, a[1].u, a[2].w); break;
    case JWOT_TABGET: {
        const JWTabRef *tr = jw_tabref(in, i);

        if (a[0].w >= tr->n)
            jw_trap(in, JWTR_TABLE);
        a[0].u = tr->v[a[0].w];
        break;
    }
    case JWOT_TABSET: jwh_TAB_SET(in, i, a[0].w, a[1].u); break;
    case JWOT_REFFUNC: a[0].u = jwh_REF_FUNC(in, i); break;
    case JWOT_NONNULL:
        if (a[0].u == 0 || a[0].u == (uint64_t)JS_NULL)
            jw_trap(in, JWTR_NULL);
        break;
    /* `i`: as `what` of the helpers; `j`: the offset */
    case JWOT_ATOMIC: a[0].u = jwh_ATOMIC(in, i, (uint64_t)a[0].w + j, a[1].u, a[2].u); break;
    case JWOT_WAIT: a[0].u = jwh_WAIT(in, i, (uint64_t)a[0].w + j, a[1].u, a[2].u); break;
    case JWOT_GLOBSET: jwh_GLOBAL_SET(in, i, a[0].u); break;
    default:
        in->own->ctx->rt->wasm->ftop = fp + jw_ifn_at(in, pc)->frame;   /* a collection looks at the operands */
        a[0].u = (uint32_t)jw_memory_grow_or_collect(in->own->ctx, in->own->memu[i].m, a[0].w);
        break;
    }
}

#if QJS_WASM_GC
/* What follows the prefix 0xfb, on the operands from `a` on, each in one slot or, a vector, two. `i` and `j`: the numbers in the instruction. */

static void jw_field_get(JWSlot *a, JWVal t, const uint8_t *p, int sign)
{
    uint32_t v = 0;

    switch (jw_kind(t)) {
    case JWT_I8: a->u = sign ? (uint32_t)(int32_t)*(const int8_t *)p : *p; break;
    case JWT_I16: memcpy(&v, p, 2); a->u = sign ? (uint32_t)(int32_t)(int16_t)v : v; break;
    default: a->u = 0; memcpy(a, p, jw_size_of(t)); break;
    }
}
static void jw_field_set(JSRuntime *rt, const JWSlot *a, JWVal t, uint8_t *p)
{
    if (jw_is_ref(t))
        jw_put_ref(rt, t, (uint64_t *)(void *)p, a->u);
    else
        memcpy(p, a, jw_size_of(t));
}

static __attribute__((noinline)) void jw_gc_op(JWInstance *in, JWSlot *fp, const JWCell *pc)
{
    JWSlot *a = &fp[pc[1].x];
    uint32_t op = pc[1].y, i = pc[2].x, j = pc[2].y, k, n, wide;
    JSRuntime *rt = in->own->ctx->rt;
    const JWType *t = &in->own->m->types[op < 20 ? i : 0];
    JWVal f = op >= 6 && op < 20 && op != 15 ? t->v[0] : 0;
    JWObj *o = (JWObj *)(uintptr_t)a[0].u;

    JW_HERE(in, fp, pc);
    rt->wasm->ftop = fp + jw_ifn_at(in, pc)->frame;     /* the operands are in use */
    wide = jw_kind(f) == JWT_V128;
    if ((op >= 2 && op <= 5) || (op >= 11 && op <= 19) || op == 29 || op == 30)
        if (o == NULL)
            jw_trap(in, JWTR_NULL);
    switch (op) {
    case 0: case 8:                             /* struct.new, array.new_fixed */
        n = op == 0 ? t->np : j;
        o = (JWObj *)(uintptr_t)jwh_OBJ_NEW(in, i, op == 0 ? 0 : n);
        t = o->type;
        for (k = 0; k < n; k++) {
            f = t->v[op == 0 ? k : 0];
            jw_field_set(rt, a, f, op == 0 ? (uint8_t *)o + t->off[k] : jw_elem_at(o, k));
            a += jw_kind(f) == JWT_V128 ? 2 : 1;
        }
        fp[pc[1].x].u = (uintptr_t)o;
        break;
    case 1: a[0].u = jwh_OBJ_NEW(in, i, 0); break;
    case 2: case 3: case 4: jw_field_get(a, t->v[j], (uint8_t *)o + t->off[j], op == 3); break;
    case 5: jw_field_set(rt, a + 1, o->type->v[j], (uint8_t *)o + t->off[j]); break;
    case 6: case 16:                            /* array.new, array.fill */
        k = 0;
        if (op == 6)
            o = (JWObj *)(uintptr_t)jwh_OBJ_NEW(in, i, a[1 + wide].w);
        else
            k = a[1].w, a += 2;
        memcpy(in->results, a, 8 << wide);
        jwh_ARR_FILL(in, (uintptr_t)o, k, a[0].u, a[1 + wide].w);
        if (op == 6)
            a[0].u = (uintptr_t)o;
        break;
    case 7: a[0].u = jwh_OBJ_NEW(in, i, a[0].w); break;
    case 9: case 10: case 18: case 19: {        /* from a segment */
        uint64_t at;

        if (op < 18) {
            n = a[1].w;
            at = (uint64_t)a[0].w << 32;
            o = (JWObj *)(uintptr_t)jwh_OBJ_NEW(in, i, n);
        } else {
            n = a[3].w;
            at = (uint64_t)a[2].w << 32 | a[1].w;
        }
        if (op == 9 || op == 18)
            jwh_ARR_DATA(in, (uintptr_t)o, j, at, n);
        else
            jwh_ARR_ELEM(in, (uintptr_t)o, j, at, n);
        if (op < 18)
            a[0].u = (uintptr_t)o;
        break;
    }
    case 11: case 12: case 13: case 14:         /* array.get, array.set */
        if (a[1].w >= o->n)
            jw_trap(in, JWTR_ARRAY);
        if (op == 14)
            jw_field_set(rt, a + 2, o->type->v[0], jw_elem_at(o, a[1].w));
        else
            jw_field_get(a, f, jw_elem_at(o, a[1].w), op == 12);
        break;
    case 15: a[0].u = o->n; break;
    case 17:
        if (a[2].u == 0)
            jw_trap(in, JWTR_NULL);
        jwh_ARR_COPY(in, a[0].u, a[2].u, (uint64_t)a[3].w << 32 | a[1].w, a[4].w);
        break;
    case 20: a[0].u = jwh_REF_TEST(in, a[0].u, i); break;
    case 22:
        if (!jwh_REF_TEST(in, a[0].u, i))
            jw_trap(in, JWTR_CAST);
        break;
    case 24: a[1].u = jwh_REF_TEST(in, a[0].u, i) ^ j; break;        /* the reference stays */
    case 26: a[0].u = jwh_TO_ANY(in, a[0].u); break;
    case 27: a[0].u = jwh_TO_EXTERN(in, a[0].u); break;
    case 28: a[0].u = jw_i31(a[0].w); break;
    case 29: a[0].u = a[0].w; break;
    default: a[0].u = a[0].w & 0x7fffffff; break;
    }
}
#endif

/* ---- the machine ---- */

enum {
#define OP(N, ...) JI_##N,
#define COLD OP
#define SAME(N, M) JI_##N,
#include "quickjs-wasm-iops.inc"
#undef OP
#undef COLD
#undef SAME
    JI_COUNT
};

/* Where a frame that was not called by an interpreted function of the same instance returns to: the cell in front says that nothing is taken off. */
static const JWCell jw_back[2], jw_exit[2];

/* what the memory registers have is old, and the results are worth nothing */
#define FRESH()         do { mem = in->mem_base; size = JW_SIZE(in->mem_size); CLEAR(); } while (0)
#if QJS_WASM_SIMD
#define CLEAR()         do { r = 0; f = 0; d = 0; v = (JWX){ 0 }; } while (0)
#else
#define CLEAR()         do { r = 0; f = 0; d = 0; } while (0)
#endif
/* the one result of a call, whatever it is */
#define LOAD_ACCS(p)    do { r = (p)->u; f = (p)->f; d = (p)->d; } while (0)
#define TRAP(kind)      do { r = (kind); TAIL(TRAPPED); } while (0)
/* A jump, to a distance counted from the next cell. Each one is counted, and a jump back looks at the counter. */
#define JUMP(e) \
    do { \
        int32_t to_ = (int32_t)(e); \
        pc += (intptr_t)to_ + 1; \
        if (unlikely(--poll == 0)) { \
            if (to_ < 0) \
                TAIL(POLL); \
            poll = 1; \
        } \
        GO(0); \
    } while (0)

#if JW_THREADED
/* There are so many of these functions that what a compiler adds to each counts: no entry for unwinders, which compiled code does not have either. */
#if __has_attribute(nouwtable)
#define JW_HANDLER static __attribute__((preserve_none, nouwtable))
#else
#define JW_HANDLER static __attribute__((preserve_none))
#endif
/* COLD: what others jump to, and what is no part of them */
#define OP(N, ...) JW_HANDLER void jw_i_##N(JW_PARAMS);
#define COLD(N, ...) JW_HANDLER __attribute__((noinline)) void jw_i_##N(JW_PARAMS);
#define SAME(N, M)
#include "quickjs-wasm-iops.inc"
#undef OP
#undef COLD
#define GO(n)           do { pc += (n); __attribute__((musttail)) return pc->h(JW_ARGS_ON); } while (0)
#define TAIL(N)         __attribute__((musttail)) return jw_i_##N(JW_ARGS_ON)
#define OP(N, ...) JW_HANDLER void jw_i_##N(JW_PARAMS) { __VA_ARGS__; }
#define COLD OP
#include "quickjs-wasm-iops.inc"
#undef OP
#undef COLD
#undef SAME
#if defined(__ELF__) || defined(__APPLE__)
/* Where each instruction is, counted from the table: half the size of addresses, and nothing for the loader to do. C has no such constant. */
extern const int32_t jw_ops[] __asm__("jw_wasm_ops") __attribute__((visibility("hidden")));
static __attribute__((used, noinline)) void jw_ops_table(void)
{
#ifdef __APPLE__
    __asm__ volatile(".section __TEXT,__const\n.p2align 2\n.globl jw_wasm_ops\n.private_extern jw_wasm_ops\njw_wasm_ops:\n.text");
#define OP(N, ...) __asm__ volatile(".section __TEXT,__const\n.long %c0 - jw_wasm_ops\n.text" :: "i"(jw_i_##N));
#else
    __asm__ volatile(".pushsection .rodata.jw_wasm_ops,\"a\"\n.p2align 2\n.globl jw_wasm_ops\n.hidden jw_wasm_ops\njw_wasm_ops:\n.popsection");
#define OP(N, ...) __asm__ volatile(".pushsection .rodata.jw_wasm_ops,\"a\"\n.long %c0 - jw_wasm_ops\n.popsection" :: "i"(jw_i_##N));
#endif
#define COLD OP
#define SAME(N, M) OP(M, )
#include "quickjs-wasm-iops.inc"
#undef OP
#undef COLD
#undef SAME
}
#define JW_OPC(n)       ((JWCell){ .u = (uint64_t)((uintptr_t)jw_ops + (uintptr_t)(intptr_t)jw_ops[n]) })
#else
static const JWCell jw_ops[JI_COUNT] = {
#define OP(N, ...) [JI_##N] = { .h = jw_i_##N },
#define COLD OP
#define SAME(N, M) [JI_##N] = { .h = jw_i_##M },
#include "quickjs-wasm-iops.inc"
#undef OP
#undef COLD
#undef SAME
};
#define JW_OPC(n)       jw_ops[n]
#endif
#define JW_OP(N)        { .h = jw_i_##N }
static inline void jw_machine(JW_PARAMS) { pc->h(JW_ARGS_ON); }
#else
#define GO(n)           do { pc += (n); goto next; } while (0)
#define TAIL(N)         goto L_##N
#define JW_OP(N)        { .u = JI_##N }
static const uint16_t jw_ops[JI_COUNT] = {
#define OP(N, ...) JI_##N,
#define COLD OP
#define SAME(N, M) JI_##M,
#include "quickjs-wasm-iops.inc"
#undef OP
#undef COLD
#undef SAME
};
#define JW_OPC(n)       ((JWCell){ .u = jw_ops[n] })
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-label"
/* looking for uses of variables without a value takes minutes in a function with so many of them */
#pragma GCC diagnostic ignored "-Wuninitialized"
#ifdef __clang__
#pragma clang diagnostic ignored "-Wsometimes-uninitialized"
#pragma clang diagnostic ignored "-Wconditional-uninitialized"
#endif
static __attribute__((noinline)) void jw_machine(JW_PARAMS)
{
next:
    switch (pc->u) {
#define OP(N, ...) case JI_##N: L_##N: { __VA_ARGS__; }
#define COLD OP
#define SAME(N, M)
#include "quickjs-wasm-iops.inc"
#undef OP
#undef COLD
#undef SAME
    default: __builtin_unreachable();
    }
}
#pragma GCC diagnostic pop
#endif
static const JWCell jw_back[2] = { { .u = 0 }, JW_OP(BACK) }, jw_exit[2] = { { .u = 0 }, JW_OP(EXIT) };

JS_RARE_BEGIN
#include "quickjs-wasm-itrans.inc"
JS_RARE_END

/* The clause of `f` for the exception `x`, which was thrown in front of `pc`; `x` is NULL for a value of JavaScript. */
static const JWClause *jw_clause(JWInstance *in, const JWIFn *f, const JWCell *pc, const JWExn *x)
{
    uint32_t at = (uint32_t)(pc - f->code) - 1, i, k;
    const JWTag *tag = x != NULL ? x->tag : in->own->ctx->rt->wasm->jstag;

    for (i = f->ntries; i != 0 && (at < f->tries[i - 1].from || at >= f->tries[i - 1].to); i--)
        ;
    for (; i != 0; i = f->tries[i - 1].outer)
        for (k = f->tries[i - 1].first; k != 0; k = f->clauses[k - 1].next)
            if (f->clauses[k - 1].tag == JW_ANY_TAG || in->own->tags[f->clauses[k - 1].tag] == tag)
                return &f->clauses[k - 1];
    return NULL;
}

#if JS_ENABLE_DEBUGGER
/* Does the frame take the exception where it is? */
static bool js_wasm_debug_catches(JSRuntime *rt, const JSDebugFrame *f, JSValueConst exc)
{
    JWInstance *in = (JWInstance *)f->wasm;
    const JWCell *pc = f->wasm_pc;

    return !jw_never_caught(exc) && jw_clause(in, jw_ifn_at(in, pc - 1), pc, JS_GetOpaque(exc, rt->wasm->cls[JO_EXCEPTION])) != NULL;
}
#endif

/* An exception is set, thrown by the instruction in front of `pc` or by what that one called. Returns where it is caught, and leaves the
   instance and the frame there in the runtime; it does not come back when no function of this run of the machine catches it. */
static const JWCell *jw_catch(JWInstance *in, JWSlot *fp, const JWCell *pc)
{
    JSRuntime *rt = in->own->ctx->rt;
    JWStore *st = rt->wasm;
    JSValue v;
    uint64_t e;
    JWExn *x;
    const JWClause *c;
    const JWIFn *f;

    jw_tell_thrown(in->own->ctx);
    v = rt->current_exception;
    x = JS_GetOpaque(v, st->cls[JO_EXCEPTION]);
    if (jw_never_caught(v))
        jw_unwind(rt);
    for (;;) {
        if (pc == &jw_exit[1]) {
            st->ftop = fp;
#if JS_ENABLE_DEBUGGER
            st->run = st->run->prev;
#endif
            jw_raise(rt, st->from);
        }
        if (pc == &jw_back[1]) {
            fp -= 3;
            in = fp[0].in;
            pc = fp[1].p;
        } else {
            f = jw_ifn_at(in, pc - 1);
            if ((c = jw_clause(in, f, pc, x)) != NULL)
                break;
            pc = fp[f->hdr].p;
        }
        fp -= pc[-1].x;
    }
#if JS_ENABLE_DEBUGGER
    if (unlikely(st->run->in != NULL)) {
        st->run->in = in;
        st->run->fp = fp;
        st->run->pc = pc;
        if (!in->own->m->stops)
            jw_left(in, fp, fp[f->hdr].p);
    }
#endif
    e = jw_take_exn(in, c->exn != JW_NO_SLOT, c->tag != JW_ANY_TAG ? &fp[c->vals].u : NULL, 1);
    if (c->exn != JW_NO_SLOT)
        fp[c->exn].u = e;
    st->cin = in;
    st->cfp = fp;
    return f->code + c->to;
}

/* A function for a debugger is left through JW_LEFT, also by a call that returns for it. */
#if JS_ENABLE_DEBUGGER
#define JW_STOPS(f) (jw_home(f)->own->m->stops)
#else
#define JW_STOPS(f) 0
#endif
#if JS_ENABLE_DEBUGGER
#endif
static const JWCell *jw_reach(JWInstance *in, JWFunc *f, JWSlot *a, const JWCell *at)
{
    const void *code = f->code;
    JSRuntime *rt;
    JWStore *st;
    const JWType *t;
    const JWVal *rt_;
    const uint64_t *buf;
    uint32_t i, n, k;
    JWRegs r;
    int ok;

    if (code == (const void *)js_wasm_lazy)
        code = jw_lazy(f);
    if (code == (const void *)js_wasm_interp) {
        JWFunc *o = jw_origin(f);
        const JWIFn *fn = jw_ifn(jw_home(o), (o->idx & JWF_IDX) - jw_home(o)->own->m->nimpf);

        /* from now on it is always interpreted */
        if (f == o && f->code == code && (at->u == JW_OPC(JI_CALL).u || (at->u == JW_OPC(JI_TCALL).u && !JW_STOPS(o)))) {
            JWCell *c = (JWCell *)(uintptr_t)at;

            c[1].p = fn->code;
            c[0] = JW_OPC(at->u == JW_OPC(JI_CALL).u ? JI_CALLP : JI_TCALLP);
        }
        return fn->code;
    }
    t = jw_type_of(f);
    rt_ = t->v + t->np;
    n = jw_words(f, 0);
    k = jw_words(f, 1);
    rt = in->own->ctx->rt;
    st = rt->wasm;
    st->ftop = a + (n > k ? n : k);
    {
        /* it has the frame of a stub in front of it, for jw_host_call: that of none */
        uint64_t room[n + 3], *stk = room + 2;

        room[0] = room[1] = 0;
        memset(&r, 0, sizeof(r));
        n = jw_deal(t, &a->u, &r, stk);
        /* the frame of the caller is as far in front of the arguments as the instruction says */
        JWOut o = { .in = in, .slots = a - at[2].x, .pc = at + 3 };

        jw_out(rt, &o, __builtin_frame_address(0));
        /* a trap goes past this function, to the call the runtime knows */
        if (code == (const void *)js_wasm_host) {
#if JS_ENABLE_DEBUGGER
            if (unlikely(rt->prof_cpu))
                ok = jw_prof_host(f, &r, stk, &o) != JW_FAILED;
            else
#endif
                ok = jw_host_call(f, &r, stk) != JW_FAILED;
        } else {
            void *prev = st->csp, **from = st->from;
#if JS_ENABLE_DEBUGGER
            JWRun *run = st->run;
#endif

            ok = js_wasm_enter(f, &r, stk, n, &st->csp);
#if JS_ENABLE_DEBUGGER
            st->run = run;
#endif
            st->csp = prev;
            st->from = from;
        }
        st->out = o.prev;
    }
    if (!ok)
        return jw_thrown;
    if (t->nr == 0)
        return NULL;
    buf = st->results;
    for (i = 0; i < t->nr; i++) {
        const uint64_t *p = i != 0 ? &buf[2 * i] : jw_is_fp(rt_[0]) ? r.f[0] : r.g;

        if (rt_[i] == JWT_V128) {
            memcpy(a, p, 16);
            a += 2;
        } else {
            a++->u = jw_read(p, rt_[i]);
        }
    }
    return NULL;
}

/* Compiled code, or js_wasm_enter, calls a function that is interpreted. Returns the size of the arguments on the stack. */
static uint64_t jw_interp(JWFunc *f, JWRegs *r, const uint64_t *stk)
{
    const JWType *t = jw_type_of(f);
    const JWVal *rt_ = t->v + t->np;
    JWInstance *in = jw_home(f = jw_origin(f));
    JSRuntime *rt = in->own->ctx->rt;
    JWStore *st = rt->wasm;
    uint32_t i, g = 0, x = 0, n = 0, k = 0;
    const JWIFn *fn;
    JWSlot *a;
#if JS_ENABLE_DEBUGGER
    JWRun run;
#endif
    void **from = (void **)(uintptr_t)stk - 2;
    JWOut o = { .fp = from[0], .ret = from[1] };

    jw_out(rt, &o, __builtin_frame_address(0));
    if ((uint64_t)(uintptr_t)__builtin_frame_address(0) < in->stack_limit + 512)
        jw_trap_now(in, JWTR_STACK);
    if (st->frames == NULL) {
        size_t size = rt->stack_size;

        /* the system gives memory for what is touched */
        size = size < JW_FRAMES_MIN ? JW_FRAMES_MIN : size > JW_FRAMES_MAX ? JW_FRAMES_MAX : size;
        jw_memory_of(rt);
        st->frames = st->ftop = jw_malloc(size);
        if (st->frames == NULL) {
            JS_ThrowOutOfMemory(in->own->ctx);
            jw_unwind(rt);
        }
        st->flim = st->frames + size / sizeof(JWSlot);
    }
    fn = jw_ifn(in, (f->idx & JWF_IDX) - in->own->m->nimpf);
    st->from = from;
    a = st->ftop;
    if (st->flim - a < (ptrdiff_t)2 * (t->np + t->nr) + 8)
        jw_trap_now(in, JWTR_STACK);
#if JS_ENABLE_DEBUGGER
    run.prev = st->run;
    run.sf = rt->current_stack_frame;
    run.in = NULL;
    st->run = &run;
#endif
    for (i = 0; i < t->np; i++) {
        if (t->v[i] == JWT_V128) {
            memcpy(&a[k], x < 8 ? r->f[x] : &stk[n], 16);
            n += x++ < 8 ? 0 : 2;
            k += 2;
            continue;
        }
        if (jw_is_fp(t->v[i]))
            a[k].u = x < 8 ? r->f[x++][0] : stk[n++];
        else
            a[k].u = g < JW_NARG_G ? r->g[g++] : stk[n++];
        if (t->v[i] == JWT_I32)
            a[k].u = a[k].w;
        k++;
    }
#if QJS_WASM_SIMD
    jw_machine(in, st->flim, in->mem_base, JW_SIZE(in->mem_size), fn->code, a, (uintptr_t)&jw_exit[1], JW_POLL_EVERY, 0, 0, (JWX){ 0 });
#else
    jw_machine(in, st->flim, in->mem_base, JW_SIZE(in->mem_size), fn->code, a, (uintptr_t)&jw_exit[1], JW_POLL_EVERY, 0, 0);
#endif
    st->ftop = a;
    st->out = o.prev;
#if JS_ENABLE_DEBUGGER
    st->run = run.prev;
#endif
    for (i = 0; i < t->nr; i++) {
        uint64_t *to = i != 0 ? &st->results[2 * i] : jw_is_fp(rt_[0]) ? r->f[0] : r->g;
        int two = rt_[i] == JWT_V128;

        memcpy(to, a, two ? 16 : 8);
        a += 1 + two;
    }
    return 8 * (uint64_t)((n + 1) & ~1u);
}
#undef FRESH
#undef CLEAR
#undef LOAD_ACCS
#undef TRAP
#undef JUMP
#undef GO
#undef TAIL
