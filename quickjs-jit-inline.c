/*
 * JIT for the register VM: calls.
 *
 * A call is, in this order: a native function with a graph fragment; a JS callee whose body is built into the same graph; a direct call
 * through the callee's native entry; the helper that makes any call. Inlining happens while the caller is built: the callee gets an
 * environment of its own and its instructions go into the same blocks, so everything known about the arguments holds inside it.
 */
#include "quickjs-jit.h"

#if QJS_JIT
#include "quickjs-jit-build.h"

static const JJCall *call_feedback(const JJFn *fn, uint32_t pc)
{
    uint32_t lo = 0, hi = fn->ncalls;

    while (lo < hi) {                   /* in the order of the code */
        uint32_t m = (lo + hi) / 2;

        if (fn->calls[m].pc < pc)
            lo = m + 1;
        else
            hi = m;
    }
    if (lo == fn->ncalls || fn->calls[lo].pc != pc)
        return NULL;
    fn->calls[lo].used = JU_ANY;
    return &fn->calls[lo];
}

static const void *known_bc(JB *jb, uint32_t node)
{
    uint32_t i, n = jb->nkfn < JB_KNOW ? jb->nkfn : JB_KNOW;
    const JVObj *v = jb_vfunc_of(jb, node);

    const JJFobj *o;

    if (v != NULL)
        return v->clos->b;
    node = jb_res(jb, node);
    if ((o = jb_fobj_of(jb, node)) != NULL)
        return o->bc;
    for (i = 1; i <= n; i++)
        if (jb->kfn[(jb->nkfn - i) & (JB_KNOW - 1)].node == node)
            return jb->kfn[(jb->nkfn - i) & (JB_KNOW - 1)].bc;
    return NULL;
}

const JJCall *jb_call_feedback_at(JB *jb, uint32_t pc) { return call_feedback(jb->inst->fn, pc); }
const JJCall *jb_call_feedback(JB *jb) { return call_feedback(jb->inst->fn, jb->pc); }

/* How much there is to gain from inlining the call here, in runs of it. A call is not only the work of making it: the code around it forgets
   what it knew and keeps its values in memory, however seldom the call itself is made; and what the callee works on is known better here. */
static double worth(JB *jb, const JJFn *fn)
{
    double run = 0, r, n = jb->inst->fn->cnt[jb->pc] * jb->inst->share, all = fn->cnt != NULL ? fn->cnt[0] : 0;
    const Inst *in;

    for (in = jb->inst; in != NULL && in->fn->cnt != NULL; in = in->parent) {
        r = in->fn->cnt[in->nloops != 0 ? in->loops[in->nloops - 1].header_pc : 0] * in->share;
        if (r > run)
            run = r;
    }
    return n + run * JJ_INL_AROUND + (all == 0 ? 0 : fn->weight * (n < all ? n / all : 1)) * JJ_INL_WITHIN + jb->g->in->within * JJ_INL_WHOLE;
}

/* What a byte of a copy costs: a function that is called from one place has no code but the copy there, and one of which a tenth of the runs come from here
   will be there about ten times. One that gives an object its fields is worth more than its runs: built in, the object is made with room for them, and
   what reads them later is faster. */
static double copies(const JB *jb, const JJFn *fn, int ctor)
{
    double n = jb->inst->fn->cnt[jb->pc] * jb->inst->share, all = fn->cnt != NULL ? fn->cnt[0] : 0;
    int i, k;

    if (ctor)
        return 1;
    for (i = 0; i < (int)fn->nsites; i++)
        for (k = 0; k < fn->sites[i].n; k++)
            if (fn->sites[i].w[k].kind == JP_ADD_W)
                return 1;
    return n >= all ? 1 : n * jb->g->in->copies <= all ? jb->g->in->copies : all / n;
}

/* Whether the feedback says that the instruction never ran. The code made for one is an exit. */
static int cold_ins(const JJFn *fn, const JIns *s)
{
    int site = -1;

    if (fn->fb[s->pc] != 0)
        return 0;
    switch (s->op) {
    case ROP_get_field: case ROP_get_field_own: case ROP_get_field2: case ROP_get_field2_own: case ROP_get_this_field: case ROP_get_this_field2:
    case ROP_get_field_chain: case ROP_get_field_chain_own:
        site = s->v[3];
        return (uint32_t)site < fn->nsites && fn->sites != NULL && fn->sites[site].n == 0 && !fn->sites[site].mega;
    case ROP_iter_start:
        return 1;
    default: {
        uint32_t lo = 0, hi = fn->ncalls;

        while (lo < hi) {
            uint32_t m = (lo + hi) / 2;

            if (fn->calls[m].pc < s->pc)
                lo = m + 1;
            else
                hi = m;
        }
        return lo < fn->ncalls && fn->calls[lo].pc == s->pc && fn->calls[lo].n == 0;
    }
    }
}

/* The size of what inlining the function would build: what lies behind an instruction that never ran is left out, and so are its loops. */
static uint32_t ran_size(JGraph *g, JJFn *fn, const JJScan *sc)
{
    uint32_t *work, n = 0, i, k, size = 0;
    uint8_t *seen;

    if (fn->ran != 0)
        return fn->ran;
    fn->ranloop = sc->loops.n != 0;
    if ((fn->flags & (JFN_AOT | JFN_SELF)) || fn->fb == NULL || (work = jj_alloc(g->a, (2 * sc->nins + 2) * sizeof(*work))) == NULL ||
        (seen = jj_alloc(g->a, sc->nins + 1)) == NULL)
        return fn->ran = fn->len;
    fn->ranloop = 0;
    work[n++] = 0;
    while (n != 0) {
        for (i = work[--n]; i < sc->nins && !seen[i]; i++) {
            const JIns *s = &sc->ins[i];
            const JJScanRW *u = &sc->rw[i];
            int cond = jj_cond_branch(s), taken = cond && JF_BR_TAKEN(fn->fb, s->pc), next = cond && JF_BR_NEXT(fn->fb, s->pc);

            seen[i] = 1;
            size += s->next - s->pc;
            if ((sc->mark[s->pc] & SM_HEADER) != 0)
                fn->ranloop = 1;
            if (!cond && cold_ins(fn, s))
                break;
            if (u->handler >= 0 && (k = sc->idx[u->handler]) != 0xffff && !seen[k])
                work[n++] = k;
            if (u->tgt >= 0 && !(next && !taken) && (k = sc->idx[u->tgt]) != 0xffff && !seen[k])
                work[n++] = k;
            if (!u->fall || (taken && !next))
                break;
        }
    }
    return fn->ran = size;
}

/* The budget rules. `loop`: the call site is inside a loop. */
static int may_inline(JB *jb, const JJCallee *t, int ctor)
{
    JGraph *g = jb->g;
    JJFn *fn;
    JJScan *sc;
    Inst *in;
    int same = 0;
    uint32_t size;

    if (t->fn < 0 || t->kind != JC_JS || jb->inst->depth >= JJ_INL_DEPTH)
        return 0;
    fn = &g->in->fns[t->fn];
    if (!(fn->flags & (JFN_LIGHT | JFN_FRAME)) || fn->len > ((fn->flags & JFN_SELF) ? JJ_INL_SELF : JJ_INL_WATCHED))
        return 0;
    if ((fn->flags & JFN_CTOR) && !ctor)
        return 0;
    /* its feedback says nothing: only what is small enough to follow from the arguments */
    if ((fn->flags & (JFN_AOT | JFN_SELF)) == JFN_AOT && fn->len > JJ_INL_ALWAYS)
        return 0;
    sc = jb_scan(g, fn);
    if (sc == NULL || sc->unsup || sc->irreducible)
        return 0;
    size = ran_size(g, fn, sc);
    if (size > ((fn->flags & JFN_SELF) ? JJ_INL_SELF : ctor ? JJ_INL_CTOR : JJ_INL_MAX))
        return 0;
    /* a constructor that is not built in is called in the slowest way there is */
    if (size > (ctor ? 2 * JJ_INL_ALWAYS : JJ_INL_ALWAYS) && !(fn->flags & JFN_SELF) && (int)size > jb->budget)
        return 0;
    if (!(fn->flags & JFN_SELF) && (g->in->inline_total <= JJ_INL_ALWAYS || jb->budget <= g->in->inline_floor) && size > JJ_INL_ALWAYS / 2)
        return 0;
    if (g->in->count == 2 && size > JJ_INL_TINY && !(fn->flags & JFN_SELF) && jb->inst->fn->cnt != NULL && worth(jb, fn) < g->in->hot * size * copies(jb, fn, ctor)) {
        if (g->in->dump)
            fprintf(stderr, "not built in at %u: %u bytes, worth %.0f, needed %.0f for each of %.1f copies\n", jb->pc, size, worth(jb, fn), g->in->hot * size, copies(jb, fn, ctor));
        return 0;
    }
    for (in = jb->inst; in != NULL; in = in->parent)
        same += in->fn == fn;
    if (same > 1)
        return 0;
    if (sc->argout)
        return 0;
    if (sc->steps && !sc->bare)
        return 0;                   /* needs a frame of its own */
    if (fn == &g->in->fns[0] && g->in->osr_pc != JJ_NO_OSR && (sc->steps || fn->varmem != NULL || fn->argcap != NULL))
        return 0;                   /* the scan of the function compiled is about its frame */
    if (fn->nvars > JD_IDX2(~0u) || !jb_cap_scan(g, fn))
        return 0;
    if (fn->ranloop && size > JJ_INL_LOOP && !(fn->flags & JFN_SELF))
        return 0;
    if (jb->depth + (int)sc->loops.n > JJ_MAX_LOOP_DEPTH - 1)
        return 0;
    return fn->nregs + fn->nvars < JD_VAR && fn->nargs <= JJ_MAX_CALL_ARGS;
}

/* Build the callee's body here. The current block goes on behind it with the result, or is JN_NONE when it never returns. */
static uint32_t inline_call(JB *jb, int fni, uint32_t callee, uint32_t thisv, const uint32_t *args, int argc, int dst, int ctor, uint32_t newt,
                            const JJCallee *ntc)
{
    JGraph *g = jb->g;
    JJFn *fn = &g->in->fns[fni];
    Inst *p = jb->inst, *in = jj_alloc(g->a, sizeof(*in));
    const JIns *ins = jb->ins;
    uint32_t pc = jb->pc, i, u, r, total = fn->nenv, dom = jb->cur;

    if (in == NULL)
        return jb_fail(jb, "memory"), 0;
    fn->used |= JU_ANY;
    if (jb_vfunc_of(jb, callee) != NULL || jb_fobj_of(jb, callee) != NULL)
        fn->flags |= JFN_MADE;
    in->body = jb->body;
    jb->body = NULL;
    in->fn = fn;
    in->fni = (uint32_t)fni;
    in->parent = p;
    in->env = jj_alloc(g->a, total * sizeof(uint32_t) + 4);
    in->nargs = fn->nargs;
    in->argc = (uint32_t)argc;
    in->callee = callee;
    in->thisv = thisv;
    in->psnap = JN_NONE;
    in->call_pc = pc;
    in->ret_pc = ins->op == ROP_tail_call || ins->op == ROP_tail_call_method ? JJ_PC_RETURN : ins->next;
    in->dst = dst;
    in->ctor = ctor;
    in->newt = newt;
    in->ntc = ntc;
    in->depth = p->depth + 1;
    in->share = 1;
    if (g->in->count == 2 && p->fn->cnt != NULL && fn->cnt != NULL && fn->cnt[0] != 0 && p->fn->cnt[pc] * p->share < fn->cnt[0])
        in->share = p->fn->cnt[pc] * p->share / fn->cnt[0];
    g->in->seen += fn->weight * in->share;
    fn->inside += in->share;
    in->bare = 1;
    in->saw = jb->saw;
    jb->saw = 0;
    in->made = in->saw != 0 ? jb->made : JN_NONE;
    in->key = p->key * 31u + pc + 1;
    if (g->a->oom)
        return jb_fail(jb, "memory"), 0;
    u = jb_undef(jb);
    for (i = 0; i < total; i++)
        in->env[i] = u;
    for (i = 0; i < in->nargs && (int)i < argc; i++)
        in->env[fn->nregs + fn->nvars + i] = args[i];
    if (fn->scan->argsteps && (in->xargs = jj_alloc(g->a, (uint32_t)argc * sizeof(uint32_t) + 4)) != NULL)
        memcpy(in->xargs, args, (uint32_t)argc * sizeof(uint32_t));
    if (g->a->oom)
        return jb_fail(jb, "memory"), 0;
    jb->budget -= (int)(fn->ran != 0 ? fn->ran : fn->len);
    /* what the call instruction did before this point (made `this`) is in the caller's state: the callee starts clean */
    jb->effect = 0;
    jb_body(jb, in, 0);
    if (g->failed)
        return 0;
    /* back in the caller, still inside the call instruction */
    jb->inst = p;
    jb->ins = ins;
    jb->pc = pc;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    jb->effect = 1;                 /* the callee ran: nothing after it may go back to the state before the call */
    if (in->rets.n == 0) {
        jb->cur = JN_NONE;
        return u;
    }
    jb->dirty = 0;
    for (i = 0; i < in->rets.n; i++)
        jb->dirty |= in->rets.v[i].dirty;
    if (in->rets.n == 1) {
        jb_resume(jb, in->rets.v[0].from);
        r = in->rets.v[0].val;
    } else {
        PEdge *e = jj_alloc(g->a, in->rets.n * sizeof(PEdge));
        uint32_t *vals = jj_alloc(g->a, in->rets.n * sizeof(uint32_t));

        if (g->a->oom)
            return jb_fail(jb, "memory"), 0;
        for (i = 0; i < in->rets.n; i++) {
            e[i].from = in->rets.v[i].from;
            vals[i] = in->rets.v[i].val;
        }
        jb->after = in->ret_pc;
        r = jb_join(jb, dom, e, in->rets.n, vals);
        jb->after = JN_NONE;
    }
    return jb_res(jb, r);
}

/* What `new` gives back: the object the body returned, else `this`. */
static uint32_t ctor_result(JB *jb, uint32_t obj, uint32_t r)
{
    int t;

    if (jb->cur == JN_NONE || jb->g->failed)
        return obj;
    t = jj_at(jb->g, r)->type;
    if (!(t & JT_OBJ))
        return obj;
    if (t == JT_OBJ)
        return r;
    {
        uint32_t a[2] = { obj, r };
        return jb_call(jb, J_CALL_P, JH_CTOR_DONE, R_OBJ, JT_OBJ, 2, a);
    }
}

/* Whether the current instruction is a call that gives its result to an `await` behind it, which is the last to read the register */
static int call_awaited(JB *jb)
{
    const JIns *s = jb->ins;
    const uint8_t *code = jb->inst->fn->code;

    return s != NULL && (s->op == ROP_call || s->op == ROP_call_method) && s->pc == jb->pc && s->next < jb->inst->fn->len && code[s->next] == ROP_await &&
           memcmp(code + s->pc + 1, code + s->next + 1, 2) == 0;
}

/* helper(ctx, callee, this or new.target, window, count) */
static uint32_t window_call(JB *jb, int helper, uint32_t callee, uint32_t second, const uint32_t *args, int argc)
{
    uint32_t a[JJ_MAX_CALL_ARGS + 2];
    int k;

    if ((helper == JH_CALL || helper == JH_CALL_NATIVE) && call_awaited(jb)) {
        a[0] = callee;
        a[1] = second;
        for (k = 0; k < argc; k++)
            a[2 + k] = args[k];
        return jb_call(jb, helper == JH_CALL ? J_CALL_D : J_CALL_W, JH_CALL_AWAITED, R_TAG, JT_ANY, argc + 2, a);
    }

    a[0] = callee;
    a[1] = second;
    for (k = 0; k < argc; k++)
        a[2 + k] = args[k];
    return jb_call(jb, helper == JH_CALL ? J_CALL_D : J_CALL_W, helper, R_TAG, JT_ANY, argc + 2, a);
}

/* Through the callee's native entry: exactly its declared arguments. */
static uint32_t direct_call(JB *jb, const JJCallee *t, uint32_t callee, uint32_t thisv, const uint32_t *args, int argc)
{
    uint32_t a[JJ_MAX_CALL_ARGS + 2];
    int k;

    JJ_USE(t, JU_DIRECT);
    if (t->fn >= 0)
        jb->g->in->fns[t->fn].used |= JU_DIRECT;
    a[0] = callee;
    a[1] = thisv;
    for (k = 0; k < t->nargs; k++)
        a[2 + k] = k < argc ? args[k] : jb_undef(jb);
    return jb_call(jb, J_CALL_JIT, (int)jb_const_index(jb, (uint64_t)(uintptr_t)t->obj), R_TAG, JT_ANY, t->nargs + 2, a);
}

/* Array(...) or new Array(...), which do the same. The callee was checked. */
static uint32_t new_array(JB *jb, uint32_t callee, const uint32_t *args, int argc)
{
    uint32_t w[JJ_MAX_CALL_ARGS + 2], a;
    int k;

    if (argc == 1 && (jj_at(jb->g, args[0])->type & JT_NUM)) {
        w[0] = callee;
        w[1] = args[0];
        return jb_call(jb, J_CALL_H, JH_NEW_ARRAY, R_TAG, JT_OBJ, 2, w);
    }
    for (k = 0; k < argc; k++)
        w[2 + k] = args[k];
    a = jb_varray(jb, (uint32_t)argc, w + 2);
    if (a != JN_NONE || jb->g->failed)
        return a;
    w[0] = w[1] = jb_num(jb, 0);
    return jb_call(jb, J_CALL_A, JH_ARRAY_FROM, R_OBJ, JT_OBJ, 2 + argc, w);
}

/* The methods of a DataView: the check of its class, one of the place, and the load or store itself. */
static uint32_t view_access(JB *jb, int id, uint32_t thisv, const uint32_t *args, int argc)
{
    JGraph *g = jb->g;
    int put = id >= JI_DVSET, kind = id - (put ? JI_DVSET : JI_DVGET) + TA_I8, fb = jb->inst->fn->fb[jb->pc];
    int size = kind == TA_F64 ? 8 : kind >= TA_I32 ? 4 : kind >= TA_I16 ? 2 : 1, swap = size > 1;
    uint32_t o, k, n, e, v = JN_NONE, r, little = JN_NONE;

    if (argc < 1 + put || jb->effect || (fb & (JF_NONNUM | JF_TYPE | JF_SHAPE | JF_BOUNDS)) || !(jj_at(g, thisv)->type & JT_OBJ) || !(jj_at(g, args[0])->type & JT_NUM) ||
        (put && (!(jj_at(g, args[1])->type & JT_NUM) || g->lay->ta_frozen)))
        return JN_NONE;
    if (put)
        g->ta_put_used = 1;
    if (size > 1 && argc > 1 + put) {
        const JNode *x = jj_at(g, jb_res(jb, args[1 + put]));

        if (x->op == J_CONST_BOOL)
            swap = x->aux == 0;
        else if (x->op == J_CONST && (g->consts.v[x->aux] == JJ_TRUE || g->consts.v[x->aux] == JJ_FALSE || g->consts.v[x->aux] == JJ_UNDEFINED))
            swap = g->consts.v[x->aux] != JJ_TRUE;
        else if (!(put && kind >= TA_F32))
            little = args[1 + put];             /* known when it runs: both orders are made and one is taken */
        else
            return JN_NONE;
    }
    o = jb_obj(jb, thisv);
    if (jb->dead)
        return o;
    if (little != JN_NONE && jj_at(g, little = jb_truth(jb, little))->op == J_CONST_BOOL) {
        swap = jj_at(g, little)->aux == 0;
        little = JN_NONE;
    }
    jb_check(jb, J_CHECK_CLASS, R_NONE, 0, o, JN_NONE, g->lay->cls_dataview, JX_SHAPE);
    k = jb_int(jb, args[0]);
    if (put && !jb->dead)
        v = kind >= TA_F32 ? jb_dbl(jb, args[1]) : jb_to_int32(jb, args[1], fb);
    if (jb->dead)
        return o;
    n = jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
    if (size == 1) {
        jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, k, n, 0, JX_BOUNDS);
    } else {
        k = jb_check(jb, J_CHECK_NONNEG, R_I32, JT_INT, k, JN_NONE, 0, JX_BOUNDS);
        jb_check(jb, J_CHECK_LE, R_NONE, 0, k, jb_node(jb, J_ISUBW, R_I32, JT_INT, n, jb_i32(jb, size), JN_NONE, 0), 0, JX_BOUNDS);
    }
    e = jb_node(jb, J_LOAD_ELEMS, R_PTR, 0, o, JN_NONE, JN_NONE, 0);
    if (!put) {
        r = jb_node(jb, J_DV_LD, kind >= TA_F32 ? R_F64 : R_I32, kind >= TA_F32 ? JT_DBL : JT_INT, e, k, o, (uint32_t)(kind | (swap && little == JN_NONE) << 8));
        if (little != JN_NONE)
            r = kind >= TA_F32 ? jb_node(jb, J_LSEL, R_F64, JT_DBL, little, r, jb_node(jb, J_DV_LD, R_F64, JT_DBL, e, k, o, (uint32_t)(kind | 1 << 8)), 0) :
                jb_node(jb, J_LSEL, R_I32, JT_INT, little, r, jb_node(jb, J_DV_SWAP, R_I32, JT_INT, r, JN_NONE, JN_NONE, (uint32_t)kind), 0);
        if (kind == TA_U32)
            r = jb_node(jb, J_U32_TO_F64, R_F64, JT_NUM, r, JN_NONE, JN_NONE, 0);
        return r;
    }
    if (little != JN_NONE) {
        v = jb_node(jb, J_LSEL, R_I32, JT_INT, little, v, jb_node(jb, J_DV_SWAP, R_I32, JT_INT, v, JN_NONE, JN_NONE, (uint32_t)kind), 0);
        swap = 0;
    }
    jb_node(jb, J_DV_ST, R_NONE, 0, e, k, v, (uint32_t)(kind | swap << 8));
    if (!g->failed) {
        /* the view must outlive the pointer into its buffer */
        jb_raw(jb, J_CHECK_OBJ, R_OBJ, JT_OBJ, o, JN_NONE, JN_NONE, 1);
        jj_at(g, g->n.n - 1)->flags |= NF_KNOWN;
    }
    return jb_undef(jb);
}

/* A native function with a graph fragment. The callee was checked. JN_NONE: no fragment for these operands. */
/* The character of the flat string `s` at `i`, which is in it, as charAt(), charCodeAt() or codePointAt() gives it. */
static uint32_t char_at(JB *jb, int id, uint32_t s, uint32_t i, uint32_t fb)
{
    JGraph *g = jb->g;
    uint32_t b, c[2], t, f, dom, vals[2];
    PEdge e[2] = { { 0 } };

    if (id == JI_CODEPOINTAT && (fb & JF_OVERFLOW)) {
        c[0] = s;
        c[1] = i;
        return jb_call(jb, J_CALL_P, JH_CODE_POINT, R_TAG, JT_INT, 2, c);
    }
    b = jb_node(jb, J_CHARCODE, R_I32, JT_INT, s, i, JN_NONE, 0);
    jj_at(g, b)->flags |= NF_NONNEG;
    if (id == JI_CHARCODEAT)
        return b;
    if (id != JI_CODEPOINTAT) {
        g->feats |= GF_CHAR;
        return jb_call(jb, J_CALL_P, JH_FROM_CHAR, R_TAG, JT_STR, 1, &b);
    }
    /* half of a pair, or above them all: a helper looks at the next one */
    dom = jb->cur;
    f = jb_split(jb, jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, b, jb_i32(jb, 0xd800), JN_NONE, JCC_LT), &t);
    if (g->failed)
        return 0;
    jb_enter(jb, t);
    vals[0] = b;
    jb_end_block(jb);
    e[0].from = jb->cur;
    jb_enter(jb, f);
    c[0] = s;
    c[1] = i;
    vals[1] = jb_int(jb, jb_call(jb, J_CALL_P, JH_CODE_POINT, R_TAG, JT_INT, 2, c));
    jb_end_block(jb);
    e[1].from = jb->cur;
    return jb_join(jb, dom, e, 2, vals);
}

static uint32_t intrinsic(JB *jb, int id, const void *cfn, uint32_t callee, uint32_t thisv, const uint32_t *args, int argc)
{
    JGraph *g = jb->g;
    int fb = jb->inst->fn->fb[jb->pc], k;
    uint32_t a, b;

    if (id >= JI_DVGET && id <= JI_DVSET_END)
        return view_access(jb, id, thisv, args, argc);
    if (id == JI_MAPGET || id == JI_MAPHAS) {
        uint32_t c[3];

        if (argc < 1 || !(jj_at(g, thisv)->type & JT_OBJ))
            return JN_NONE;
        c[0] = thisv;
        c[1] = args[0];
        c[2] = callee;
        return jb_call(jb, J_CALL_H, id == JI_MAPGET ? JH_MAP_GET : JH_MAP_HAS, R_TAG, id == JI_MAPGET ? JT_ANY : JT_BOOL, 3, c);
    }
    if (id == JI_HASOWN || id == JI_HASOWNOF) {
        uint32_t c[3];
        int of = id == JI_HASOWNOF;

        if (argc < 1 + of)
            return JN_NONE;
        c[0] = of ? args[0] : thisv;
        c[1] = args[of];
        c[2] = callee;
        return jb_call(jb, J_CALL_H, of ? JH_HAS_OWN_OF : JH_HAS_OWN, R_TAG, JT_BOOL, 3, c);
    }
    if (id >= JI_GENNEXT && id <= JI_SETNEXT) {
        uint32_t c[2], r, done;
        JVObj *o;

        if (jb->effect || (fb & JF_SHAPE) || g->in->result_shape < 0 || !(jj_at(g, thisv)->type & JT_OBJ))
            return JN_NONE;
        b = jb_vobj(jb, (uint32_t)g->in->result_shape, 2);
        if (b == JN_NONE || g->failed)
            return JN_NONE;
        c[0] = thisv;
        c[1] = id != JI_GENNEXT ? jb_num(jb, (uint32_t)(id - JI_MAPNEXT)) : argc != 0 ? args[0] : jb_undef(jb);
        r = jb_call(jb, J_CALL_H, id != JI_GENNEXT ? JH_MAPIT_NEXT : JH_GEN_NEXT, R_TAG, JT_ANY, 2, c);
        if (g->failed)
            return r;
        done = jb_node(jb, J_LOAD_ABS, R_TAG, JT_ALL, JN_NONE, JN_NONE, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)g->lay->step_out));
        /* when the helper did nothing the call has still to be made */
        jb->effect = 0;
        done = jb_check(jb, J_CHECK_NOTUNINIT, R_TAG, JT_BOOL, done, JN_NONE, 1, JX_SHAPE);
        jb->effect = 1;
        jb->snap_pre = jb->snap_pos = JN_NONE;
        if (g->failed || (o = jb_vset(jb, b)) == NULL)
            return r;
        o->f[0] = r;
        o->f[1] = done;
        return b;
    }
    if (id == JI_BIGUINT || id == JI_BIGINT) {
        uint32_t c[2];

        if (argc < 2 || jj_at(g, args[0])->op != J_CONST_I32 || jj_at(g, args[0])->aux - 1u >= 64)
            return JN_NONE;
        c[0] = args[1];
        c[1] = jb_num(jb, jj_at(g, args[0])->aux | (id == JI_BIGINT) << 8);
        return jb_call(jb, J_CALL_H, JH_BIG_AS, R_TAG, JT_ANY, 2, c);
    }
    if (id == JI_ASSIGN)
        return argc >= 2 && argc <= 4 && jb_copy_props(jb, args, argc, 0) ? jb->dead ? jb_undef(jb) : args[0] : JN_NONE;
    if (id == JI_OBJIS) {
        uint32_t c[2], vals[2], t, f, dom;
        PEdge e[2] = { { 0 } };

        if (argc < 2 || jb_virt(jb, args[0]) != NULL || jb_virt(jb, args[1]) != NULL)
            return JN_NONE;
        a = args[0];
        b = args[1];
        /* only two numbers can be told apart, or be the same, where === says otherwise */
        if (!(jj_at(g, a)->type & ~JT_INT) && !(jj_at(g, b)->type & ~JT_INT))
            return jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, jb_int(jb, a), jb_int(jb, b), JN_NONE, JCC_EQ);
        a = c[0] = jb_tag(jb, a);
        b = c[1] = jb_tag(jb, b);
        if (!(jj_at(g, a)->type & JT_NUM) || !(jj_at(g, b)->type & JT_NUM))
            return jb_node(jb, J_SEQ, R_BOOL, JT_BOOL, a, b, JN_NONE, 0);
        dom = jb->cur;
        f = jb_split(jb, jb_node(jb, J_VCMP, R_BOOL, JT_BOOL, a, b, JN_NONE, JCC_EQ), &t);
        if (g->failed)
            return 0;
        jb_enter(jb, t);
        vals[0] = jb_const(jb, JJ_TRUE);
        jb_end_block(jb);
        e[0].from = jb->cur;
        jb_enter(jb, f);
        vals[1] = jb_call(jb, J_CALL_P, JH_SAME_VALUE, R_TAG, JT_BOOL, 2, c);
        jb_end_block(jb);
        e[1].from = jb->cur;
        return jb_join(jb, dom, e, 2, vals);
    }
    if (id == JI_REMATCH || id == JI_RERUN || id == JI_REPLACE) {
        /* a literal that only the builtin sees needs no object of its own */
        const JVObj *v = argc == 0 ? NULL : jb_vregexp_of(jb, id == JI_RERUN ? thisv : args[0]);
        uint32_t w[5] = { 0 };

        if (v != NULL && argc == (id == JI_REPLACE ? 2 : 1) && g->lay->regexp_keeps(g->consts.v[jj_at(g, v->f[1])->aux]) < (id == JI_RERUN ? 1 : 2)) {
            w[0] = v->f[0];
            w[1] = v->f[1];
            w[2] = id == JI_RERUN ? args[0] : id == JI_REPLACE ? args[1] : jb_undef(jb);
            return window_call(jb, JH_RE_LIT, callee, id == JI_RERUN ? jb_undef(jb) : thisv, w, 3);
        }
        if (id == JI_REPLACE)
            return JN_NONE;
    }
    if (id == JI_BOOLEAN)
        return argc < 1 ? jb_bool(jb, 0) : jb_virt(jb, args[0]) != NULL ? jb_bool(jb, 1) : jb_truth(jb, args[0]);
    if (id == JI_SLICE || id == JI_CONCAT || (id == JI_SPLICE && argc == 2))
        return window_call(jb, id == JI_SLICE ? JH_SLICE : id == JI_CONCAT ? JH_CONCAT : JH_SPLICE, callee, thisv, args, argc);
    if (id == JI_INDEXOF && argc == 1)
        return window_call(jb, JH_INDEX_OF, callee, thisv, args, 1);
    if ((id == JI_SUBSTR && (argc == 1 || argc == 2)) || (id == JI_STRHAS && argc == 1))
        return window_call(jb, id == JI_SUBSTR ? JH_SUBSTR : JH_STR_HAS, callee, thisv, args, argc);
    if (id == JI_SHIFT && argc == 0)
        return window_call(jb, JH_SHIFT, callee, thisv, args, 0);
    if (id == JI_REMATCH || id == JI_RERUN)
        return argc != 1 ? JN_NONE : window_call(jb, id == JI_REMATCH ? JH_RE_MATCH : JH_RE_RUN, callee, thisv, args, 1);
    if (fb & (JF_NONNUM | JF_TYPE))
        return JN_NONE;
    if (id == JI_CHARCODEAT || id == JI_CODEPOINTAT || id == JI_CHARAT || id == JI_STRAT) {
        uint32_t s, i, n, vals[2], t, f, dom;
        PEdge e[2] = { { 0 } };

        if (argc < 1 || !(jj_at(g, thisv)->type & JT_STR) || !(jj_at(g, args[0])->type & JT_NUM))
            return JN_NONE;
        s = jb_check(jb, J_CHECK_FLAT, R_TAG, JT_STR, thisv, JN_NONE, 0, JX_TYPE);
        i = jb_int(jb, args[0]);
        if (jb->dead)
            return s;
        n = jb_node(jb, J_STR_LEN, R_I32, JT_INT, s, JN_NONE, JN_NONE, 0);
        if (id == JI_STRAT && !(jj_at(g, i)->flags & NF_NONNEG) && !(jj_at(g, i)->op == J_CONST_I32 && (int32_t)jj_at(g, i)->aux >= 0))
            i = jb_node(jb, J_LSEL, R_I32, JT_INT, jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, i, jb_i32(jb, 0), JN_NONE, JCC_LT),
                        jb_node(jb, J_IADDW, R_I32, JT_INT, i, n, JN_NONE, 0), i, 0);
        if (!(fb & JF_BOUNDS)) {
            jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, i, n, 0, JX_BOUNDS);
            return char_at(jb, id, s, i, fb);
        }
        /* it has been outside the string */
        dom = jb->cur;
        f = jb_split(jb, jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, i, n, JN_NONE, JCC_B), &t);
        if (g->failed)
            return 0;
        jb_enter(jb, t);
        vals[0] = jb_tag(jb, char_at(jb, id, s, i, fb));
        jb_end_block(jb);
        e[0].from = jb->cur;
        jb_enter(jb, f);
        vals[1] = id == JI_CHARAT ? jb_call(jb, J_CALL_P, JH_EMPTY_STR, R_TAG, JT_STR, 1, &s) : jb_tag(jb, id == JI_CHARCODEAT ? jb_f64(jb, NAN) : jb_undef(jb));
        jb_end_block(jb);
        e[1].from = jb->cur;
        return jb_join(jb, dom, e, 2, vals);
    }
    if (id == JI_ISARRAY) {
        if (argc < 1)
            return jb_bool(jb, 0);
        a = args[0];
        if (jb_virt(jb, a) != NULL)
            return jb_bool(jb, jb_virt(jb, a)->shape == JV_ARRAY);
        if (!(jj_at(g, a)->type & JT_OBJ))
            return jb_bool(jb, 0);
        if (fb & JF_SHAPE)
            return jb_call(jb, J_CALL_H, JH_IS_ARRAY, R_TAG, JT_BOOL, 1, &a);
        a = jb_obj(jb, a);
        if (jb->dead)
            return a;
        jb_check(jb, J_CHECK_CLASS, R_NONE, 0, a, JN_NONE, g->lay->cls_array, JX_SHAPE);
        return jb_bool(jb, 1);
    }
    if (id >= JI_ISINT && id <= JI_GISFINITE) {
        uint32_t c[2], vals[2], t, f, dom, no = id == JI_ISNAN || id == JI_GISNAN;
        PEdge e[2] = { { 0 } };

        if (argc < 1 || jb_virt(jb, args[0]) != NULL)
            return JN_NONE;
        a = args[0];
        if (!(jj_at(g, a)->type & JT_NUM))
            return id >= JI_GISNAN ? JN_NONE : jb_bool(jb, 0);
        if (id >= JI_GISNAN && (jj_at(g, a)->type & ~JT_NUM))
            return JN_NONE;                 /* what is no number is made one first */
        if (jj_at(g, a)->rep == R_I32 || jj_at(g, a)->type == JT_INT)
            return jb_bool(jb, !no);
        if (no && jj_at(g, a)->rep == R_F64)
            return jb_node(jb, J_FCMP, R_BOOL, JT_BOOL, a, a, JN_NONE, JCC_NE);
        c[0] = a = jb_tag(jb, a);
        c[1] = jb_i32(jb, (int32_t)id);
        if (jj_at(g, a)->type & JT_INT) {
            /* mostly it is an int */
            dom = jb->cur;
            f = jb_split(jb, jb_node(jb, J_TAGCMP, R_BOOL, JT_BOOL, a, JN_NONE, JN_NONE, JJ_TAG_INT), &t);
            if (g->failed)
                return 0;
            jb_enter(jb, t);
            vals[0] = jb_tag(jb, jb_bool(jb, !no));
            jb_end_block(jb);
            e[0].from = jb->cur;
            jb_enter(jb, f);
            vals[1] = jb_call(jb, J_CALL_P, JH_NUM_IS, R_TAG, JT_BOOL, 2, c);
            jb_end_block(jb);
            e[1].from = jb->cur;
            return jb_join(jb, dom, e, 2, vals);
        }
        return jb_call(jb, J_CALL_P, JH_NUM_IS, R_TAG, JT_BOOL, 2, c);
    }
    if (id == JI_AT) {
        const JNode *x;
        uint32_t o, i, n;
        int store;

        if (argc < 1 || jb->effect || (fb & (JF_BOUNDS | JF_SHAPE | JF_TYPE | JF_NONNUM)) || !(jj_at(g, thisv)->type & JT_OBJ) || !(jj_at(g, args[0])->type & JT_NUM) ||
            jb_virt(jb, thisv) != NULL)
            return JN_NONE;
        o = jb_obj(jb, thisv);
        if (jb->dead)
            return o;
        store = jb_saw_numbers(jb);
        jb_check(jb, J_CHECK_ARR, R_NONE, 0, o, JN_NONE, store != 0 ? JJ_ANY_STORE << 1 : 0, JX_SHAPE);
        i = jb_int(jb, args[0]);
        if (jb->dead)
            return o;
        x = jj_at(g, i);
        if (x->op == J_CONST_I32 && (int32_t)x->aux < 0) {
            /* from the end, which is that of the elements; the load finds out whether there is a hole */
            jb_check(jb, J_CHECK_END, R_NONE, 0, o, JN_NONE, 1, JX_BOUNDS);
            n = jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
            i = jb_node(jb, J_IADDW, R_I32, JT_INT, n, i, JN_NONE, 0);
        } else {
            n = jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
        }
        jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, i, n, 0, JX_BOUNDS);
        if (store != 0)
            return jb_any_element(jb, o, i, store);
        return jb_check3(jb, J_LOAD_ELEM, R_TAG, JT_ANY, jb_node(jb, J_LOAD_ELEMS, R_PTR, 0, o, JN_NONE, JN_NONE, 0), i, o, 0, JX_BOUNDS);
    }
    if (id == JI_PUSH || id == JI_POP) {
        uint32_t c[2];

        if (argc != (id == JI_PUSH) || !(jj_at(g, thisv)->type & JT_OBJ))
            return JN_NONE;
        if (jb_virt(jb, thisv) != NULL) {
            /* an array still made of its elements */
            JVObj *v = jb_virt(jb, thisv);

            if (v->shape == JV_ARRAY && (id == JI_PUSH ? v->n < JJ_MAX_VFIELDS : v->n > 0)) {
                if ((v = jb_vset(jb, thisv)) == NULL)
                    return JN_NONE;
                if (id == JI_PUSH) {
                    v->f[v->n++] = args[0];
                    return jb_i32(jb, (int32_t)v->n);
                }
                return jb_res(jb, v->f[--v->n]);
            }
        }
        if (!(fb & JF_BOUNDS) && !jb->effect) {
            uint32_t o = jb_obj(jb, thisv), i, v;
            int store = jb_saw_numbers(jb);

            if (jb->dead)
                return o;
            if (store != 0 && id == JI_POP)
                return jb_pop_number(jb, o, store);
            if (store != 0 && ((jj_at(g, args[0])->type & JT_NUM) == 0 || jj_at(g, args[0])->rep == R_OBJ || jb_virt(jb, args[0]) != NULL)) {
                c[0] = o;
                c[1] = args[0];
                return jb_call(jb, J_CALL_H, JH_PUSH, R_TAG, JT_NUM, 2, c);
            }
            if (store != 0)
                return jb_push_number(jb, o, args[0], store);
            jb_check(jb, J_CHECK_ARR, R_NONE, 0, o, JN_NONE, 0, JX_BOUNDS);
            if (id == JI_PUSH) {
                v = jb_tag(jb, args[0]);
                i = jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
                jb_check(jb, J_GROW, R_NONE, 0, o, i, 1, JX_BOUNDS);
                jb_check3(jb, J_STORE_ELEM, R_NONE, 0, o, i, v, 0, JX_BOUNDS);
                jb->effect = 1;
                return jb_node(jb, J_IADDW, R_I32, JT_INT, i, jb_i32(jb, 1), JN_NONE, 0);
            }
            return jb_pop_value(jb, o);
        }
        c[0] = thisv;
        c[1] = id == JI_PUSH ? args[0] : JN_NONE;
        return jb_call(jb, J_CALL_H, id == JI_PUSH ? JH_PUSH : JH_POP, R_TAG, id == JI_PUSH ? JT_NUM : JT_ANY, 1 + argc, c);
    }
    if (argc == 0 && (id == JI_MIN || id == JI_MAX))
        return jb_f64(jb, id == JI_MIN ? INFINITY : -INFINITY);
    if (argc < 1)
        return JN_NONE;
    for (k = 0; k < argc; k++)
        if (!(jj_at(g, args[k])->type & JT_NUM) || jj_at(g, args[k])->rep == R_OBJ)
            return JN_NONE;
    a = args[0];
    switch (id) {
    case JI_FROMCHARCODE: {
        uint32_t c[1];

        if (argc != 1)
            return JN_NONE;
        c[0] = jb_to_int32(jb, a, fb | JF_FLOAT);
        return jb_call(jb, J_CALL_P, JH_FROM_CHAR, R_TAG, JT_STR, 1, c);
    }
    case JI_CLZ32:
        a = jb_node(jb, J_CLZ, R_I32, JT_INT, jb_to_int32(jb, a, fb | JF_FLOAT), JN_NONE, JN_NONE, 0);
        if (!g->failed)
            jj_at(g, a)->flags |= NF_NONNEG;
        return a;
    case JI_PARSEINT:
        /* the digits of an int are the int; the text of a double may have an exponent */
        return argc != 1 ? JN_NONE : jj_at(g, a)->rep == R_I32 || jj_at(g, a)->type == JT_INT ? jb_int(jb, a) :
                                     window_call(jb, JH_PARSE_INT, callee, thisv, args, 1);
    case JI_F1:
        return jb_node(jb, J_FCALLP, R_F64, JT_DBL, jb_dbl(jb, a), JN_NONE, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)cfn));
    case JI_F2:
        if (argc < 2)
            return JN_NONE;
        a = jb_dbl(jb, a);
        return jb_node(jb, J_FCALLP, R_F64, JT_DBL, a, jb_dbl(jb, args[1]), JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)cfn));
    case JI_FLOOR: case JI_CEIL: case JI_TRUNC: case JI_ROUND:
        if (jj_at(g, a)->rep == R_I32)
            return a;
        a = jb_dbl(jb, a);
        if (id == JI_ROUND)
            return jb_node(jb, J_FCALL, R_F64, JT_NUM, a, JN_NONE, JN_NONE, JH_JSROUND);
        return jb_round(jb, id == JI_FLOOR ? 1 : id == JI_CEIL ? 2 : 3, a);
    case JI_ABS:
        return jb_node(jb, J_FABS, R_F64, JT_NUM, jb_dbl(jb, a), JN_NONE, JN_NONE, 0);
    case JI_SQRT:
        return jb_node(jb, J_FSQRT, R_F64, JT_DBL, jb_dbl(jb, a), JN_NONE, JN_NONE, 0);
    case JI_IMUL:
        if (argc < 2)
            return JN_NONE;
        a = jb_to_int32(jb, a, fb | JF_FLOAT);
        b = jb_to_int32(jb, args[1], fb | JF_FLOAT);
        return jb_node(jb, J_IMULW, R_I32, JT_INT, a, b, JN_NONE, 0);
    case JI_POW:
        if (argc < 2)
            return JN_NONE;
        a = jb_dbl(jb, a);
        return jb_fcall2(jb, JH_POW, a, jb_dbl(jb, args[1]));
    case JI_MIN: case JI_MAX:
        for (k = 0; k < argc && !(jj_at(g, args[k])->type & ~JT_INT); k++)
            ;
        if (k == argc) {
            a = jb_int(jb, a);
            for (k = 1; k < argc && !jb->dead; k++) {
                b = jb_int(jb, args[k]);
                a = jb_node(jb, J_LSEL, R_I32, JT_INT, jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, a, b, JN_NONE, id == JI_MIN ? JCC_LT : JCC_GT), a, b, 0);
            }
            return a;
        }
        a = jb_dbl(jb, a);
        for (k = 1; k < argc; k++)
            a = jb_node(jb, J_FMINMAX, R_F64, JT_NUM, a, jb_dbl(jb, args[k]), JN_NONE, id == JI_MAX);
        return a;
    default:
        return JN_NONE;
    }
}

/* A C function called with no helper in between; `nat` says how. JN_NONE when it cannot be. */
static uint32_t native_call(JB *jb, uint32_t nat, uint32_t callee, uint32_t thisv, const uint32_t *args, int argc)
{
    uint32_t a[JJ_MAX_CALL_ARGS + 2];
    int kind = (int)(nat & 0xff), n = (int)(nat >> 8 & 0xff), k;

    if (n < argc)
        n = argc;
    if (kind == NK_NONE || kind == NK_FIELD || kind == NK_VIEWLEN || kind == NK_TALEN || n > JJ_MAX_CALL_ARGS)
        return JN_NONE;
    a[0] = callee;
    a[1] = kind == NK_FUNC || kind == NK_FUNC_MAGIC ? jb_undef(jb) : kind == NK_NEW || kind == NK_NEW_MAGIC ? callee : thisv;     /* one that may be called with `new` is not given `this` */
    for (k = 0; k < n; k++)
        a[2 + k] = k < argc ? args[k] : jb_undef(jb);
    return jb_call(jb, J_CALL_N, (int)((uint32_t)kind | (uint32_t)argc << 8 | nat >> 16 << 16), R_TAG, JT_ANY, n + 2, a);
}

#if QJS_EMBED
/* Are the values known to have the types of the entry, and is that one known, and nothing made of its result? `a` then gets them the way it wants them. */
static int fast_sure(JB *jb, const JJFast *f, uint32_t thisv, const uint32_t *args, uint32_t *a)
{
    uint32_t t = jj_at(jb->g, thisv)->type;
    int k;

    if (f->receiver != NULL || jb->g->in->link || JJ_FAST_BOXED(f) || t == 0 || ((t & ~(uint32_t)JT_NULLISH) && t != JT_OBJ))
        return 0;
    for (k = 0; k < f->nvalues; k++) {
        const JNode *x = jj_at(jb->g, args[k]);

        t = x->type;
        switch (f->args[1 + k]) {
        case JFT_VALUE: break;
        case JFT_I32: case JFT_I64:
            if (x->rep == R_F64 || t != JT_INT || (f->bigint && f->args[1 + k] == JFT_I64))
                return 0;
            break;
        case JFT_F32: case JFT_F64:
            if (x->rep != R_F64 && (t == 0 || (t & ~(uint32_t)JT_NUM)))
                return 0;
            break;
        case JFT_BOOL:
            if (t != JT_BOOL)
                return 0;
            break;
        default: return 0;
        }
    }
    for (k = 0; k < f->nvalues; k++)
        switch (f->args[1 + k]) {
        case JFT_I32: case JFT_I64: a[k] = JB_RAW | jb_int(jb, args[k]); break;
        case JFT_F32: case JFT_F64: a[k] = JB_RAW | jb_dbl(jb, args[k]); break;
        default: a[k] = args[k]; break;
        }
    return 1;
}

/* A call of a host function that has an entry with C types for so many arguments. JN_NONE when it has none. */
static uint32_t fast_call(JB *jb, const JJCallee *t, uint32_t callee, uint32_t thisv, const uint32_t *args, int argc)
{
    uint32_t a[JJ_MAX_CALL_ARGS + 2];
    int i, k;

    for (i = t->fast; i < t->fast + t->nfast; i++) {
        if (jb->g->in->fasts[i].nvalues != argc)
            continue;
        a[0] = callee;
        a[1] = thisv;
        if (fast_sure(jb, &jb->g->in->fasts[i], thisv, args, a + 2)) {
            int aux = (int)(NK_FAST | (uint32_t)argc << 8 | (uint32_t)i << 16);

            switch (jb->g->in->fasts[i].result) {
            case JFT_VOID:
                jb_call(jb, J_CALL_F, aux, R_NONE, 0, argc + 2, a);
                return jb_undef(jb);
            case JFT_BOOL: return jb_call(jb, J_CALL_F, aux, R_BOOL, JT_BOOL, argc + 2, a);
            case JFT_U8: case JFT_I32: return jb_call(jb, J_CALL_F, aux, R_I32, JT_INT, argc + 2, a);
            case JFT_F32: case JFT_F64: return jb_call(jb, J_CALL_F, aux, R_F64, JT_NUM, argc + 2, a);
            default: return jb_call(jb, J_CALL_F, aux, R_TAG, JT_NUM, argc + 2, a);
            }
        }
        for (k = 0; k < argc; k++)
            a[2 + k] = args[k];
        return jb_call(jb, J_CALL_N, (int)(NK_FAST | (uint32_t)argc << 8 | (uint32_t)i << 16), R_TAG, JT_ANY, argc + 2, a);
    }
    return JN_NONE;
}
#endif

/* The call of an async function that never waits: the engine's JS version of such a call, built in here together with the body. JN_NONE: not this time. */
static uint32_t async_call(JB *jb, const JJCallee *t, uint32_t callee, uint32_t thisv, const uint32_t *args, int argc, int dst)
{
    JGraph *g = jb->g;
    uint32_t a[2], u, r;
    JJCallee self;
    JBody body;
    int k;

    if (g->in->asyncfn == 0 || (g->in->fns[t->fn].flags & (JFN_ASYNC | JFN_FRAME)) != (JFN_ASYNC | JFN_FRAME) || jb->effect || argc > JJ_MAX_CALL_ARGS ||
        (jb->inst->fn->fb[jb->pc] & JF_TYPE) || jb->inst->depth + 1 >= JJ_INL_DEPTH || jb->nextra + argc + 1 > (int)(sizeof(jb->extra) / sizeof(jb->extra[0])))
        return JN_NONE;
    memset(&self, 0, sizeof(self));
    self.kind = JC_JS;
    self.fn = g->in->asyncfn - 1;
    self.selffn = self.ishape = -1;
    if (!may_inline(jb, &self, 0))
        return JN_NONE;
    self.fn = t->fn;
    if (!may_inline(jb, &self, 0))
        return JN_NONE;
    memset(&body, 0, sizeof(body));
    body.thisv = thisv;
    body.argc = argc;
    body.fn = t->fn;
    for (k = 0; k < argc; k++) {
        body.args[k] = args[k];
        jb->extra[jb->nextra++] = &body.args[k];
    }
    jb->extra[jb->nextra++] = &body.thisv;
    u = jb_undef(jb);
    a[0] = callee;
    k = call_awaited(jb);
    a[1] = jb_obj(jb, jb_call(jb, J_CALL_P, k ? JH_PROMISE_BARE : JH_PROMISE_NEW, R_TAG, JT_OBJ | JT_NULL, 1, &u));
    if (jb->dead) {
        jb->nextra -= argc + 1;
        return a[1];
    }
    if (k)
        a[1] = jb_const(jb, JJ_NULL);
    jb->body = &body;
    r = inline_call(jb, g->in->asyncfn - 1, jb_obj(jb, jb_const(jb, (uint64_t)(uintptr_t)g->in->asyncobj)), u, a, 2, dst, 0, JN_NONE, NULL);
    if (!body.done)
        jb->nextra -= argc + 1;
    return r;
}

/* The call of one target whose identity is established. */
static uint32_t call_target(JB *jb, const JJCallee *t, uint32_t callee, uint32_t thisv, uint32_t *args, int argc, int dst, int ctor)
{
    uint32_t obj = JN_NONE, r;
    int k;

#if QJS_EMBED
    if (!ctor && t->nfast != 0 && (r = fast_call(jb, t, callee, thisv, args, argc)) != JN_NONE)
        return r;
#endif
    if (t->fn >= 0 && (jb->g->in->fns[t->fn].flags & JFN_GEN)) {
        /* what the body returns is not what the call gives */
        if (!ctor && (r = async_call(jb, t, callee, thisv, args, argc, dst)) != JN_NONE)
            return r;
        return window_call(jb, ctor ? JH_CONSTRUCT : JH_CALL, callee, ctor ? callee : thisv, args, argc);
    }
    if (t->kind != JC_JS && (r = native_call(jb, ctor ? t->natnew : t->nat, callee, thisv, args, argc)) != JN_NONE)
        return r;
    if (t->kind != JC_JS)
        return window_call(jb, ctor ? JH_CONSTRUCT : JH_CALL_NATIVE, callee, ctor ? callee : thisv, args, argc);
    if ((ctor && jb_virt(jb, callee) != NULL) || !may_inline(jb, t, ctor)) {
        if (ctor && t->make && t->fobj != NULL && t->ishape >= 0 && !jb->effect && jb_virt(jb, callee) == NULL) {
            /* the instance is made here, and the constructor called like any other function */
            JJ_USE(t, JU_MAKE | JU_ISHAPE);
            jb_check(jb, J_CHECK_IS, R_NONE, 0, callee, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)t->fobj), JX_TARGET);
            obj = jb_vobj(jb, (uint32_t)t->ishape, 0);
            if (obj != JN_NONE && !jb->dead) {
                jb_virt(jb, obj)->cap = t->icap;
                obj = jb_materialise(jb, obj);
                r = direct_call(jb, t, callee, obj, args, argc);
                return t->make == 2 ? obj : ctor_result(jb, obj, r);
            }
        }
        if (ctor)
            return window_call(jb, JH_CONSTRUCT, callee, callee, args, argc);
        return t->direct ? direct_call(jb, t, callee, thisv, args, argc) : window_call(jb, JH_CALL, callee, thisv, args, argc);
    }
    if (jb->nextra + argc + 1 > (int)(sizeof(jb->extra) / sizeof(jb->extra[0])))
        return window_call(jb, ctor ? JH_CONSTRUCT : JH_CALL, callee, ctor ? callee : thisv, args, argc);
    for (k = 0; k < argc; k++)
        jb->extra[jb->nextra++] = &args[k];
    if (ctor && (jb->g->in->fns[t->fn].flags & JFN_DERIVED)) {
        /* super() makes the object; it learns here of which shape */
        const JJCallee *ntc = NULL;

        if (t->fobj != NULL && t->ishape >= 0 && !jb->effect) {
            jb_check(jb, J_CHECK_IS, R_NONE, 0, callee, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)t->fobj), JX_TARGET);
            JJ_USE(t, JU_ISHAPE);
            ntc = t;
        }
        jb->nextra -= argc;
        return inline_call(jb, t->fn, callee, jb_undef(jb), args, argc, dst, 1, callee, ntc);
    }
    if (ctor) {
        uint32_t a[1] = { callee };

        /* the instance starts as a list of fields; most constructors' objects are complete before anything can look at them. Which
           shape it has hangs on this one function object and its `prototype`, whose replacement is reported */
        if (t->fobj != NULL && t->ishape >= 0 && !jb->effect) {
            jb_check(jb, J_CHECK_IS, R_NONE, 0, callee, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)t->fobj), JX_TARGET);
            JJ_USE(t, JU_ISHAPE);
            obj = jb_vobj(jb, (uint32_t)t->ishape, 0);
            if (obj != JN_NONE)
                jb_virt(jb, obj)->cap = t->icap;
        }
        if (obj == JN_NONE)
            obj = jb_call(jb, J_CALL_A, JH_CREATE_THIS, R_OBJ, JT_OBJ, 1, a);
        thisv = obj;
    }
    /* the callee names its arguments itself from here on; one it does not read again need not become an object in memory */
    jb->nextra -= argc;
    if (ctor)
        jb->extra[jb->nextra++] = &obj;
    r = inline_call(jb, t->fn, callee, thisv, args, argc, dst, ctor, ctor ? callee : JN_NONE, NULL);
    jb->nextra -= ctor != 0;
    return ctor ? ctor_result(jb, obj, r) : r;
}

/* The callee record of a function known by its bytecode alone. */
static int callee_of(JB *jb, const void *bc, JJCallee *t)
{
    JJInput *in = jb->g->in;
    uint32_t i;

    memset(t, 0, sizeof(*t));
    t->obj = bc;
    t->fn = t->selffn = t->ishape = -1;
    t->kind = JC_JS;
    for (i = 0; i < in->nfns; i++)
        if (in->fns[i].b == bc) {
            t->fn = (int32_t)i;
            t->nargs = (uint16_t)in->fns[i].nargs;
            t->direct = (in->fns[i].flags & JFN_DIRECT) != 0;
            return 1;
        }
    return 0;
}

/* The function of the accessor that `o`, whose shape is known, has itself: one of the code the way names. */
static uint32_t own_accessor(JB *jb, const JJPicWay *w, uint32_t o)
{
    uint32_t f = jb_check(jb, J_ACCESSOR, R_OBJ, JT_OBJ, props_of(jb, o, w->off), o, w->off | (w->kind == JP_SET_OWN), JX_SHAPE);

    if (jb->dead || jb->g->failed)
        return f;
    jb_check(jb, J_CHECK_BC, R_NONE, 0, f, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)w->valbc), JX_TARGET);
    return f;
}

/* The value of a field of the C structure behind `o` (NK_FIELD), which is read here; JN_NONE when the getter has to be called for it. */
static uint32_t field_load(JB *jb, const JJPicWay *w, uint32_t o)
{
    static const uint8_t sizes[] = { [TA_I8] = 1, [TA_U8] = 1, [TA_I16] = 2, [TA_U16] = 2, [TA_I32] = 4, [TA_U32] = 4, [TA_F32] = 4, [TA_F64] = 8 };
    uint32_t off = w->field & 0xffff, e, r;
    int kind = (int)(w->nat >> 8 & 0xff), truth = kind == TA_NONE;

    if ((w->nat & 0xff) != NK_FIELD || jb->effect || (jb->inst->fn->fb[jb->pc] & (JF_SHAPE | JF_TYPE)))
        return JN_NONE;
    if (truth)
        kind = TA_U8;
    if (off % sizes[kind] != 0)
        return JN_NONE;
    /* objects of another class can have the same shape */
    jb_check(jb, J_CHECK_CLASS, R_NONE, 0, o, JN_NONE, w->field >> 16, JX_SHAPE);
    e = jb_check(jb, J_LOAD_OPAQUE, R_PTR, 0, o, JN_NONE, 0, JX_SHAPE);
    if (jb->dead)
        return o;
    r = jb_node(jb, J_LOAD_TA, kind >= TA_F32 ? R_F64 : R_I32, kind >= TA_F32 ? JT_DBL : JT_INT, e, jb_i32(jb, (int32_t)(off / sizes[kind])), o,
                (uint32_t)kind);
    if (truth)
        return jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, r, jb_i32(jb, 0), JN_NONE, JCC_NE);
    return kind == TA_U32 ? jb_node(jb, J_U32_TO_F64, R_F64, JT_NUM, r, JN_NONE, JN_NONE, 0) : r;
}

static uint32_t getter_value(JB *jb, const JJPicWay *w, uint32_t o);

/* Read a property whose getter, that of `w`, was found on the watched prototype chain of `o`. */
uint32_t jb_getter(JB *jb, const JJPicWay *w, uint32_t o)
{
    const JJSite *acc = jb->acc;
    uint8_t aelem = jb->aelem;
    uint32_t r;

    /* what is built here has accesses of its own */
    jb->acc = NULL;
    jb->aelem = 0;
    r = getter_value(jb, w, o);
    jb->acc = acc;
    jb->aelem = aelem;
    return r;
}

static uint32_t getter_value(JB *jb, const JJPicWay *w, uint32_t o)
{
    JJCallee t;
    const void *bc = w->valbc;
    uint32_t f = w->kind == JP_GET_OWN ? own_accessor(jb, w, o) : jb_const(jb, w->val), r;
    int op = jb->ins->op;

    if (jb->dead)
        return f;
    if ((r = field_load(jb, w, o)) != JN_NONE)
        return r;
    if (w->nat == NK_VIEWLEN && !jb->effect && !(jb->inst->fn->fb[jb->pc] & (JF_SHAPE | JF_TYPE | JF_BOUNDS))) {
        /* 0 can be the length of a view that has lost its buffer, for which the getter throws */
        jb_check(jb, J_CHECK_CLASS, R_NONE, 0, o, JN_NONE, jb->g->lay->cls_dataview, JX_SHAPE);
        r = jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
        jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, jb_i32(jb, 0), r, 0, JX_BOUNDS);
        return jb->dead ? o : r;
    }

    if ((w->nat & 0xff) == NK_TALEN && !jb->effect && !(jb->inst->fn->fb[jb->pc] & (JF_SHAPE | JF_TYPE))) {
        /* one that has lost its buffer has the length 0 */
        jb_check(jb, J_CHECK_CLASS, R_NONE, 0, o, JN_NONE, (uint32_t)jb->g->lay->cls_ta_first + (w->nat >> 8 & 0xff), JX_SHAPE);
        return jb->dead ? o : jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
    }

    /* an instruction that does more than this read cannot be gone on with behind the getter's own exits */
    if (bc != NULL && callee_of(jb, bc, &t) && jb->nextra == 0 &&
        (op == ROP_get_field || op == ROP_get_field_own || op == ROP_get_field2 || op == ROP_get_field2_own || op == ROP_get_local_field ||
         op == ROP_get_local_field_0 || op == ROP_get_local_field_1 || op == ROP_get_local_field_2 || op == ROP_get_local_field_3 ||
         op == ROP_super_get || op == ROP_get_element || op == ROP_get_length || op == ROP_get_arg_field || op == ROP_get_this_field || op == ROP_get_this_field2 ||
         op == ROP_get_global))
        return call_target(jb, &t, jb_obj(jb, f), o, NULL, 0, jb->ins->v[0], 0);
    if ((r = native_call(jb, w->nat, f, o, NULL, 0)) != JN_NONE)
        return r;
    return window_call(jb, JH_CALL, f, o, NULL, 0);
}

/* Store `v` to a property of `o` that has a setter, that of `w`; which setter it is was made sure of. */
void jb_setter(JB *jb, const JJPicWay *w, uint32_t o, uint32_t v)
{
    JJCallee t;
    uint32_t f = w->kind == JP_SET_OWN ? own_accessor(jb, w, o) : jb_const(jb, w->val), a[1] = { v };
    int op = jb->ins->op;

    if (jb->dead)
        return;

    if (w->valbc != NULL && callee_of(jb, w->valbc, &t) && jb->nextra == 0 &&
        (op == ROP_put_field || op == ROP_put_field_xfer || op == ROP_put_field_cn)) {
        call_target(jb, &t, jb_obj(jb, f), o, a, 1, -1, 0);
        return;
    }
    if (native_call(jb, w->nat, f, o, a, 1) == JN_NONE)
        window_call(jb, JH_CALL, f, o, a, 1);
}

/* An array builtin given a function: the engine's own JS version of it, built in here together with the function. JN_NONE: not this time. */
static uint32_t self_hosted(JB *jb, const JJCallee *t, uint32_t thisv, uint32_t *args, int argc, int dst)
{
    JGraph *g = jb->g;
    uint32_t a[JJ_MAX_CALL_ARGS], cb, r;
    const JVObj *v;
    JJCallee self;
    int k;

    if (t->selffn < 0 || t->extra == NULL || (t->selfargs == 1 ? argc != 1 && !(argc == 2 && t->selfplain) : argc != 2 && (argc != 1 || (jb->inst->fn->fb[jb->pc] & JF_BOUNDS))) || jb->effect || (jb->inst->fn->fb[jb->pc] & (JF_SHAPE | JF_TYPE)) ||
        !(jj_at(g, thisv)->type & JT_OBJ) || !(jj_at(g, args[0])->type & JT_OBJ) ||
        (jb_virt(jb, args[0]) != NULL && jb_vfunc_of(jb, args[0]) == NULL))
        return JN_NONE;
    jb->made = JN_NONE;
    memset(&self, 0, sizeof(self));
    self.kind = JC_JS;
    self.fn = t->selffn;
    self.selffn = self.ishape = -1;
    if (!may_inline(jb, &self, 0) || (t->selfchk == JH_SORT_TAKE && jb_saw_numbers(jb) != 0))
        return JN_NONE;
    if (jb_virt(jb, thisv) != NULL)
        thisv = jb_materialise(jb, thisv);
    thisv = jb_obj(jb, thisv);
    if (jb->dead)
        return thisv;
    /* the function reads the elements itself; only the first of a reduction is read here */
    jb_check(jb, J_CHECK_ARR, R_NONE, 0, thisv, JN_NONE, jb_saw_numbers(jb) != 0 ? JJ_ANY_STORE << 1 : 0, JX_SHAPE);
    v = jb_vfunc_of(jb, args[0]);
    cb = v != NULL ? args[0] : jb_obj(jb, args[0]);
    if (jb->dead)
        return cb;
    if (v == NULL && known_bc(jb, cb) == NULL) {
        jb_check(jb, J_CHECK_BC, R_NONE, 0, cb, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)t->extra), JX_TARGET);
        jb_know_fn(jb, cb, t->extra);
    }
    a[0] = cb;
    if (t->selfargs == 1)
        argc = 1;
    for (k = 1; k < argc; k++)
        a[k] = args[k];
    if (t->selfargs > 1) {
        a[2] = jb_i32(jb, argc == 1);
        if (argc == 1) {
            /* it starts with the first or last element, which is there */
            uint32_t n, i = jb_i32(jb, 0);

            if (t->selfargs == 3)
                jb_check(jb, J_CHECK_END, R_NONE, 0, thisv, JN_NONE, jb_saw_numbers(jb) != 0, JX_BOUNDS);
            n = jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, thisv, JN_NONE, JN_NONE, 0);
            if (t->selfargs == 3)
                i = jb_node(jb, J_ISUBW, R_I32, JT_INT, n, jb_i32(jb, 1), JN_NONE, 0);
            jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, i, n, 0, JX_BOUNDS);
            a[1] = jb_saw_numbers(jb) != 0 ? jb_any_element(jb, thisv, i, jb_saw_numbers(jb)) :
                   jb_check3(jb, J_LOAD_ELEM, R_TAG, JT_ANY, jb_node(jb, J_LOAD_ELEMS, R_PTR, 0, thisv, JN_NONE, JN_NONE, 0), i, thisv, 0, JX_BOUNDS);
        }
        argc = 3;
    }
    if (t->selfchk) {
        /* the array the result goes into, already as long as it can get, or a copy to be sorted; null when a subclass or a replaced species
           has a say, or for more elements than a simple sort is good for */
        r = jb_call(jb, J_CALL_P, t->selfchk, R_TAG, JT_OBJ | JT_NULL, 1, &thisv);
        if (t->selfchk == JH_ARR_LIKE || t->selfchk == JH_ARR_PRISTINE)
            jb->made = r;
        r = jb_obj(jb, r);
        if (jb->dead)
            return r;
        a[argc++] = r;
    }
    {
        uint32_t own = jb_obj(jb, jb_const(jb, (uint64_t)(uintptr_t)t->selfobj));

        jb->saw = jb_saw_numbers(jb) != 0 ? jb->inst->fn->fb[jb->pc + 1] : 0;
        return inline_call(jb, t->selffn, own, thisv, a, argc, dst, 0, JN_NONE, NULL);
    }
}

/* `new Promise(f)`: the engine's JS version of it, built in here together with `f`. JN_NONE: not this time. */
static uint32_t promise_new(JB *jb, const JJCallee *t, uint32_t *args, int argc, int dst)
{
    uint32_t a[4], u;
    JJCallee self;

    if (t->selffn < 0 || t->extra == NULL || argc != 1 || jb->effect || (jb->inst->fn->fb[jb->pc] & (JF_SHAPE | JF_TYPE)) ||
        !(jj_at(jb->g, args[0])->type & JT_OBJ) || (jb_virt(jb, args[0]) != NULL && jb_vfunc_of(jb, args[0]) == NULL))
        return JN_NONE;
    memset(&self, 0, sizeof(self));
    self.kind = JC_JS;
    self.fn = t->selffn;
    self.selffn = self.ishape = -1;
    if (!may_inline(jb, &self, 0))
        return JN_NONE;
    a[0] = args[0];
    if (jb_vfunc_of(jb, a[0]) == NULL) {
        a[0] = jb_obj(jb, a[0]);
        if (jb->dead)
            return a[0];
        if (known_bc(jb, a[0]) == NULL) {
            jb_check(jb, J_CHECK_BC, R_NONE, 0, a[0], JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)t->extra), JX_TARGET);
            jb_know_fn(jb, a[0], t->extra);
        }
    }
    u = jb_undef(jb);
    a[1] = jb_obj(jb, jb_call(jb, J_CALL_P, JH_PROMISE_NEW, R_TAG, JT_OBJ | JT_NULL, 1, &u));
    if (jb->dead)
        return a[1];
    a[2] = jb_obj(jb, jb_call(jb, J_CALL_P, JH_PROMISE_SETTLER, R_TAG, JT_OBJ | JT_NULL, 1, &a[1]));
    if (jb->dead)
        return a[2];
    if (t->selfargs == 2) {
        a[3] = jb_obj(jb, jb_call(jb, J_CALL_P, JH_PROMISE_REJECTER, R_TAG, JT_OBJ | JT_NULL, 1, &a[2]));
        if (jb->dead)
            return a[3];
    }
    return inline_call(jb, t->selffn, jb_obj(jb, jb_const(jb, (uint64_t)(uintptr_t)t->selfobj)), u, a, 2 + t->selfargs, dst, 0, JN_NONE, NULL);
}

static uint32_t call_seen(JB *jb, const JJCall *cf, uint32_t callee, uint32_t thisv, uint32_t *args, int argc, int dst, int ctor);

/* f(...) with `th` as `this`, where f itself is an argument of a call: JN_NONE when nothing is known about it. extra: the bytecode of what it was
   so far, or NULL. */
static uint32_t given_function(JB *jb, const void *extra, uint32_t f, uint32_t th, uint32_t *args, int argc, int dst)
{
    const JVObj *v = jb_vfunc_of(jb, f);
    const void *bc = v != NULL ? v->clos->b : known_bc(jb, f);
    JJCallee k;

    if (bc != NULL && callee_of(jb, bc, &k))
        return call_target(jb, &k, f, th, args, argc, dst, 0);
    if (extra != NULL && bc == NULL && !(jb->inst->fn->fb[jb->pc] & JF_SHAPE) && callee_of(jb, extra, &k)) {
        f = jb_obj(jb, f);
        if (jb->dead)
            return f;
        jb_check(jb, J_CHECK_BC, R_NONE, 0, f, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)extra), JX_TARGET);
        return call_target(jb, &k, f, th, args, argc, dst, 0);
    }
    return JN_NONE;
}

/* f.call(t, ...): the call of f itself. */
static uint32_t function_call(JB *jb, const JJCallee *t, uint32_t callee, uint32_t f, uint32_t *args, int argc, int dst)
{
    uint32_t th = argc > 0 ? args[0] : jb_undef(jb), r;

    if (!(jj_at(jb->g, f)->type & JT_OBJ) || (jb_virt(jb, f) != NULL && jb_vfunc_of(jb, f) == NULL))
        return window_call(jb, JH_CALL_NATIVE, callee, f, args, argc);
    if (argc > 0) {
        args++;
        argc--;
    }
    if (t->given != NULL && !(t->own && argc == 1))
        return call_seen(jb, t->given, f, th, args, argc, dst, 0);
    if ((r = given_function(jb, t->extra, f, th, args, argc, dst)) != JN_NONE)
        return r;
    if (t->own && argc == 1) {
        /* f was that function so far: the helper looks, and calls any other */
        uint32_t c[3] = { th, args[0], f };

        return jb_call(jb, J_CALL_H, JH_HAS_OWN, R_TAG, JT_ANY, 3, c);
    }
    return window_call(jb, JH_CALL, f, th, args, argc);
}

/* The arguments that `list` stands for in a call by `apply`: those of an array that was never made; -1 when it is anything else. */
static int listed_args(JB *jb, uint32_t list, uint32_t *a, int room)
{
    const JVObj *v;

    list = jb_res(jb, list);
    v = jb_virt(jb, list);
    if (v == NULL || v->shape != JV_ARRAY || (int)v->n > room)
        return -1;
    memcpy(a, v->f, v->n * sizeof(a[0]));
    return (int)v->n;
}

/* The same for a list that is in memory, a plain array that always had so many elements: they are read before anything runs. */
static int kept_args(JB *jb, const JJCall *seen, uint32_t list, uint32_t *a)
{
    uint32_t c, el;
    int i, n = seen->list - 1;

    list = jb_res(jb, list);
    if (seen->list == 0 || seen->list == 255 || n > JJ_MAX_CALL_ARGS || jb->effect || (jb->inst->fn->fb[jb->pc] & (JF_SHAPE | JF_TYPE | JF_BOUNDS)) ||
        jb_virt(jb, list) != NULL || !(jj_at(jb->g, list)->type & JT_OBJ))
        return -1;
    list = jb_obj(jb, jb_tag(jb, list));
    if (jb->dead || jb->g->failed)
        return 0;
    jb_check(jb, J_CHECK_ARR, R_NONE, 0, list, JN_NONE, 0, JX_BOUNDS);
    jb_check(jb, J_CHECK_END, R_NONE, 0, list, JN_NONE, 0, JX_BOUNDS);
    c = jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, list, JN_NONE, JN_NONE, 0);
    jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, c, jb_i32(jb, n + 1), 0, JX_BOUNDS);
    if (n != 0)
        jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, jb_i32(jb, n - 1), c, 0, JX_BOUNDS);
    el = jb_node(jb, J_LOAD_ELEMS, R_PTR, 0, list, JN_NONE, JN_NONE, 0);
    for (i = 0; i < n && !jb->dead; i++)
        a[i] = jb_check3(jb, J_LOAD_ELEM, R_TAG, JT_ANY, el, jb_i32(jb, i), list, 0, JX_BOUNDS);
    return n;
}

/* Reflect.apply(f, th, list) or f.apply(th, list): the call of f, if the elements of the list are known here; else JN_NONE. */
static uint32_t function_apply(JB *jb, const JJCallee *t, uint32_t thisv, const uint32_t *args, int argc, int dst)
{
    uint32_t a[JJ_MAX_CALL_ARGS], f = thisv, th, r;
    int n = 0;

    if (t->intrin == JI_REFLAPPLY) {
        if (argc < 3)
            return JN_NONE;
        f = args[0];
        args++;
        argc--;
    }
    if (!(jj_at(jb->g, f)->type & JT_OBJ) || (jb_virt(jb, f) != NULL && jb_vfunc_of(jb, f) == NULL))
        return JN_NONE;
    if (argc > 1 && (n = listed_args(jb, args[1], a, JJ_MAX_CALL_ARGS)) < 0 && t->given != NULL)
        n = kept_args(jb, t->given, args[1], a);
    if (n < 0 && (jb_virt(jb, args[1]) != NULL || jb_virt(jb, args[0]) != NULL || jb_virt(jb, f) != NULL))
        return JN_NONE;
    if (jb->dead || jb->g->failed)
        return f;
    th = argc > 0 ? args[0] : jb_undef(jb);
    if (n < 0) {
        /* the list is an array: its elements are passed from there */
        a[0] = f;
        a[1] = th;
        a[2] = args[1];
        a[3] = jb_num(jb, t->intrin == JI_REFLAPPLY ? 2 : 0);
        return jb_call(jb, J_CALL_H, JH_APPLY, R_TAG, JT_ANY, 4, a);
    }
    if (t->given != NULL)
        return call_seen(jb, t->given, f, th, a, n, dst, 0);
    if ((r = given_function(jb, t->extra, f, th, a, n, dst)) != JN_NONE)
        return r;
    return window_call(jb, JH_CALL, f, th, a, n);
}

/* The call of a function that is no JS function, `t`, whose identity is established. */
static uint32_t native_target(JB *jb, const JJCallee *t, uint32_t callee, uint32_t thisv, uint32_t *args, int argc, int dst, int ctor)
{
    uint32_t r;

    if (t->fn >= 0)
        return call_target(jb, t, callee, thisv, args, argc, dst, ctor);
    if (!ctor && t->intrin == JI_FNCALL)
        return function_call(jb, t, callee, thisv, args, argc, dst);
    if (!ctor && (t->intrin == JI_FNAPPLY || t->intrin == JI_REFLAPPLY)) {
        r = function_apply(jb, t, thisv, args, argc, dst);
        return r != JN_NONE ? r : call_target(jb, t, callee, thisv, args, argc, dst, 0);
    }
    r = t->intrin == JI_ARRAY && argc <= JJ_MAX_CALL_ARGS ? new_array(jb, callee, args, argc) : ctor ? promise_new(jb, t, args, argc, dst) : self_hosted(jb, t, thisv, args, argc, dst);
    if (r == JN_NONE && !ctor && t->intrin != JI_NONE && !jb->dead)
        r = intrinsic(jb, t->intrin, t->cfn, callee, thisv, args, argc);
    if (r != JN_NONE || jb->g->failed || jb->dead)
        return r != JN_NONE ? r : jb_undef(jb);
    return call_target(jb, t, callee, thisv, args, argc, dst, ctor);
}

/* The call of the bound function `b`: that of the function it leads to. JN_NONE when it has to be called itself. */
static uint32_t bound_call(JB *jb, const JJBound *b, const uint32_t *args, int argc, int dst)
{
    uint32_t a[JJ_MAX_CALL_ARGS], f, th;
    int n = b->n, k;

    if (b->spread != 0) {
        k = b->spread > argc ? 0 : listed_args(jb, args[b->spread - 1], a + n, JJ_MAX_CALL_ARGS - n);
        if (k < 0)
            return JN_NONE;
        n += k;
    } else {
        if (n + argc - b->drop > JJ_MAX_CALL_ARGS)
            return JN_NONE;
        for (k = b->drop; k < argc; k++)
            a[n++] = args[k];
    }
    for (k = 0; k < b->n; k++)
        a[k] = jb_const(jb, b->v[k]);
    th = b->first == 0 ? jb_const(jb, b->thisv) : b->first <= argc ? args[b->first - 1] : jb_undef(jb);
    f = jb_const(jb, (uint64_t)(uintptr_t)b->fn);
    if (b->to.kind == JC_JS) {
        jb_know_fn(jb, f, b->to.obj);
        return call_target(jb, &b->to, f, th, a, n, dst, 0);
    }
    return native_target(jb, &b->to, f, th, a, n, dst, 0);
}

/* super(...): the constructor of the parent class, for a new object of the class `nt`. */
static uint32_t super_call(JB *jb, uint32_t callee, uint32_t nt, uint32_t *args, int argc, int dst)
{
    JGraph *g = jb->g;
    JJFn *fn = jb->inst->fn;
    const JJCall *cf = call_feedback(fn, jb->pc);
    const JJCallee *t, *ntc = NULL;
    const Inst *in;
    uint32_t obj = JN_NONE, r, a[1];
    int fb = fn->fb[jb->pc], inl, derived, k;

    if (cf != NULL && cf->n == 0 && fb == 0 && !(fn->flags & JFN_AOT)) {
        jb_exit(jb, JX_COLD);
        return jb_undef(jb);
    }
    if (cf == NULL || cf->n != 1 || (fb & JF_SHAPE) || cf->t[0].kind != JC_JS || !(jj_at(g, callee)->type & JT_OBJ) || jb_virt(jb, callee) != NULL ||
        jb_virt(jb, nt) != NULL || !(jj_at(g, nt)->type & JT_OBJ) || jb->nextra + argc + 1 > (int)(sizeof(jb->extra) / sizeof(jb->extra[0])))
        return window_call(jb, JH_CONSTRUCT, callee, nt, args, argc);
    t = &cf->t[0];
    inl = may_inline(jb, t, 1);
    derived = t->fn >= 0 && (g->in->fns[t->fn].flags & JFN_DERIVED);
    if (!inl && (derived || !t->make || t->asks))
        return window_call(jb, JH_CONSTRUCT, callee, nt, args, argc);
    JJ_USE(t, JU_MAKE);
    callee = jb_obj(jb, callee);
    if (jb->dead)
        return callee;
    jb_check(jb, J_CHECK_BC, R_NONE, 0, callee, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)t->obj), JX_TARGET);
    if (jb->dead)
        return callee;
    for (in = jb->inst; in != NULL && ntc == NULL; in = in->parent)
        if (in->ctor && in->newt == nt)
            ntc = in->ntc;
    nt = jb_obj(jb, nt);
    if (jb->dead)
        return callee;
    if (derived)
        return inline_call(jb, t->fn, callee, jb_undef(jb), args, argc, dst, 1, nt, ntc);
    for (k = 0; k < argc; k++)
        jb->extra[jb->nextra++] = &args[k];
    if (ntc != NULL) {
        obj = jb_vobj(jb, (uint32_t)ntc->ishape, 0);
        if (obj != JN_NONE && !jb->dead)
            jb_virt(jb, obj)->cap = ntc->icap;
    }
    if (obj == JN_NONE) {
        a[0] = nt;
        obj = jb_call(jb, J_CALL_A, JH_CREATE_THIS, R_OBJ, JT_OBJ, 1, a);
    }
    if (!inl && jb_virt(jb, obj) != NULL)
        obj = jb_materialise(jb, obj);
    jb->nextra -= argc;
    if (!inl) {
        r = direct_call(jb, t, callee, obj, args, argc);
        return t->make == 2 ? obj : ctor_result(jb, obj, r);
    }
    jb->extra[jb->nextra++] = &obj;
    r = inline_call(jb, t->fn, callee, obj, args, argc, dst, 1, nt, NULL);
    jb->nextra--;
    return ctor_result(jb, obj, r);
}

/* Is `n` one of the functions made for a `new Promise` that is built in here? */
static int is_settler(JB *jb, uint32_t n)
{
    const JNode *x = jj_at(jb->g, jb_res(jb, n));

    if (x->op == J_CHECK_OBJ)
        x = jj_at(jb->g, jb_res(jb, x->in[0]));
    return x->op == J_CALL_P && (x->aux == JH_PROMISE_SETTLER || x->aux == JH_PROMISE_REJECTER);
}

uint32_t jb_do_call(JB *jb, uint32_t callee, uint32_t thisv, uint32_t *args, int argc, int dst, int ctor)
{
    if (jb->inst->body != NULL && argc != 3) {
        JBody *y = jb->inst->body;
        uint32_t a[2];

        if (argc == 0) {
            y->done = 1;
            jb->nextra -= y->argc + 1;
            return inline_call(jb, y->fn, callee, y->thisv, y->args, y->argc, dst, 0, JN_NONE, NULL);
        }
        a[0] = args[0];
        a[1] = jb_virt(jb, args[1]) != NULL ? jb_materialise(jb, args[1]) : args[1];
        if (jj_at(jb->g, jb_res(jb, a[0]))->type == JT_NULL) {
            /* nothing but an object can be a promise or have a `then` that says when */
            if (!(jj_at(jb->g, a[1])->type & JT_OBJ))
                return a[1];
            return jb_call(jb, J_CALL_H, JH_ASYNC_RESULT, R_TAG, JT_ANY, 1, &a[1]);
        }
        jb_call(jb, J_CALL_H, JH_PROMISE_DONE, R_NONE, 0, 2, a);
        return a[0];
    }
    if (!ctor && jb_virt(jb, callee) == NULL && is_settler(jb, callee)) {
        uint32_t a[2];

        a[1] = argc == 0 ? jb_undef(jb) : jb_virt(jb, args[0]) != NULL ? jb_materialise(jb, args[0]) : args[0];
        a[0] = callee;
        jb_call(jb, J_CALL_H, JH_PROMISE_SETTLE, R_NONE, 0, 2, a);
        return jb_undef(jb);
    }
    /* `new C()` names C twice; anything else (super, Reflect) is not a plain construct */
    if (ctor && callee != thisv)
        return super_call(jb, callee, thisv, args, argc, dst);
    return call_seen(jb, call_feedback(jb->inst->fn, jb->pc), callee, thisv, args, argc, dst, ctor);
}

/* The call of `callee`, where those of `cf` were called so far; NULL: nothing is known. */
static int is_const_ptr(JB *jb, uint32_t n, const void *p)
{
    const JNode *x = jj_at(jb->g, jb_res(jb, n));

    return x->op == J_CONST && jb->g->consts.v[x->aux] == (uint64_t)(uintptr_t)p;
}

static uint32_t call_seen(JB *jb, const JJCall *cf, uint32_t callee, uint32_t thisv, uint32_t *args, int argc, int dst, int ctor)
{
    JGraph *g = jb->g;
    JJFn *fn = jb->inst->fn;
    const JJCallee *t;
    int fb = fn->fb[jb->pc], generic = ctor ? JH_CONSTRUCT : JH_CALL, i, nt;
    const void *kbc;

    if (cf != NULL)
        *(uint8_t *)(uintptr_t)&cf->used = JU_ANY;
    /* a function made here, or handed in by the code around an inlined one */
    kbc = known_bc(jb, callee);
    nt = cf != NULL && cf->n != JC_MANY ? cf->n : 0;
    for (i = 0; i < nt && (cf->t[i].kind != JC_JS || cf->t[i].obj != kbc); i++)
        ;
    if (kbc != NULL && !ctor && i == nt) {
        JJCallee k1;

        if (callee_of(jb, kbc, &k1))
            return call_target(jb, &k1, callee, thisv, args, argc, dst, 0);
        return window_call(jb, generic, callee, thisv, args, argc);
    }
    if (kbc != NULL && !ctor)
        return call_target(jb, &cf->t[i], callee, thisv, args, argc, dst, 0);   /* no check that could have failed */
    if (cf == NULL || cf->n == 0) {
        if (fb == 0 && cf != NULL && !(fn->flags & JFN_AOT)) {
            jb_exit(jb, JX_COLD);
            return jb_undef(jb);
        }
        return window_call(jb, generic, callee, ctor ? callee : thisv, args, argc);
    }
    /* where f.apply or Reflect.apply was the only function ever called, and what it was given to call are several, those are what changed; and one
       that is known here needs no check */
    if (nt == 1 && !ctor && cf->t[0].kind == JC_NATIVE &&
        (cf->t[0].intrin == JI_FNCALL || cf->t[0].intrin == JI_FNAPPLY || cf->t[0].intrin == JI_REFLAPPLY) &&
        ((cf->t[0].given != NULL && cf->t[0].given->n > 1) || is_const_ptr(jb, callee, cf->t[0].obj)))
        fb &= ~JF_SHAPE;
    if (nt == 0 || (fb & JF_SHAPE) || !(jj_at(g, callee)->type & JT_OBJ) || (jb_virt(jb, callee) != NULL && kbc == NULL))
        return window_call(jb, generic, callee, ctor ? callee : thisv, args, argc);

    t = &cf->t[0];
    if (kbc != NULL) {
        /* a watched method: which one is known without a check */
        if (i < nt)
            return call_target(jb, &cf->t[i], callee, thisv, args, argc, dst, ctor);
        return window_call(jb, generic, callee, ctor ? callee : thisv, args, argc);
    }
    if (cf->n == 1) {
        callee = jb_obj(jb, callee);
        if (jb->dead)
            return callee;
        if (t->kind == JC_JS && t->only != NULL) {
            /* which is less to do than looking at its bytecode, and says what it captured */
            jb_check(jb, J_CHECK_IS, R_NONE, 0, callee, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)t->only), JX_TARGET);
            callee = jb_const(jb, (uint64_t)(uintptr_t)t->only);
        } else if (t->kind == JC_JS) {
            jb_check(jb, J_CHECK_BC, R_NONE, 0, callee, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)t->obj), JX_TARGET);
        } else {
            jb_check(jb, J_CHECK_IS, R_NONE, 0, callee, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)t->obj), JX_TARGET);
            if (jb->dead)
                return callee;
            if (t->bound != NULL) {
                uint32_t r = bound_call(jb, t->bound, args, argc, dst);

                return r != JN_NONE ? r : window_call(jb, generic, callee, thisv, args, argc);
            }
            return native_target(jb, t, callee, thisv, args, argc, dst, ctor);
        }
        return call_target(jb, t, callee, thisv, args, argc, dst, ctor);
    }
    /* a few JS targets: one side each, and an exit for any other */
    for (i = 0; i < nt && cf->t[i].kind == JC_JS; i++)
        ;
    if (i == nt && !ctor) {
        PEdge e[JC_WAYS];
        uint32_t vals[JC_WAYS], side[JJ_MAX_CALL_ARGS], c, other = JN_NONE, n = 0, dom;
        int k, dirty = 0;

        callee = jb_obj(jb, callee);
        if (jb->dead)
            return callee;
        jb_check(jb, J_CHECK_CLASS, R_NONE, 0, callee, JN_NONE, g->lay->cls_bytecode_fn, JX_TARGET);
        dom = jb->cur;
        for (i = 0; i < nt && !g->failed; i++) {
            uint32_t bc = jb_const_index(jb, (uint64_t)(uintptr_t)cf->t[i].obj);

            if (i + 1 < nt) {
                uint32_t taken;

                c = jb_node(jb, J_BC_IS, R_BOOL, JT_BOOL, callee, JN_NONE, JN_NONE, bc);
                other = jb_split(jb, c, &taken);
                if (g->failed)
                    return 0;
                jb->cur = taken;
            } else {
                jb_check(jb, J_CHECK_BC, R_NONE, 0, callee, JN_NONE, bc, JX_TARGET);
            }
            for (k = 0; k < argc; k++)
                side[k] = args[k];
            vals[n] = call_target(jb, &cf->t[i], callee, thisv, side, argc, dst, 0);
            if (g->failed)
                return 0;
            if (jb->cur != JN_NONE && !jb->dead) {
                jb_end_block(jb);
                dirty |= jb->dirty;
                e[n].env = NULL;
                e[n++].from = jb->cur;
            }
            if (i + 1 < nt) {
                jb_enter(jb, other);
                jb->effect = jb->dirty = jb->dead = 0;
            }
        }
        jb->dead = 0;
        jb->effect = 1;
        jb->dirty = dirty;
        if (n == 0) {
            jb->cur = JN_NONE;
            return callee;              /* nothing uses it: no code follows */
        }
        if (n == 1) {
            jb_resume(jb, e[0].from);
            return vals[0];
        }
        return jb_join(jb, dom, e, n, vals);
    }
    return window_call(jb, generic, callee, ctor ? callee : thisv, args, argc);
}
#endif /* QJS_JIT */
