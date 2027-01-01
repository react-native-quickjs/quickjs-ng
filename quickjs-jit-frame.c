/*
 * JIT for the register VM: functions that need an interpreter frame.
 *
 * Closures, iterators, handlers, private fields, `arguments`, spread and classes all hang on the interpreter's frame. A function that
 * uses them is still worth optimizing, because most of its time goes into the arithmetic, field reads and calls around them. So its
 * optimized code runs on the live frame: values live in machine registers as everywhere else, and an instruction of this file writes the
 * registers it reads into the frame, has the engine run it there, and reads back what it wrote. A variable a closure has captured is kept
 * in the frame's memory all the time, where the closure sees it.
 *
 * The common for-of step and the private field accesses have helpers of their own, which skip the instruction's decoding.
 *
 * A function that is built into its caller has no frame at all, not even one of these. Most of what the instructions want from a frame has
 * a form that does without: a captured variable lives in the cell a closure would find it in, and that cell is only a node of the graph
 * until something needs it in memory; the control stack is a list the builder keeps, because what is open is known at every address; an
 * instruction that works on registers alone gets their values in a window. The frame is made when the code is left (jit_run_levels).
 */
#include "quickjs-jit.h"

#if QJS_JIT
#include "quickjs-jit-build.h"

/* ---- the cells of an inlined function ---- */

/* What a cell holds. */
uint32_t jf_cell_get(JB *jb, uint32_t c)
{
    c = jb_res(jb, c);
    if (jb_virt(jb, c) != NULL)
        return jb_res(jb, jb_virt(jb, c)->f[0]);
    return jb_node(jb, J_LOAD_VAR, R_TAG, JT_ALL, c, JN_NONE, JN_NONE, (uint32_t)jb->g->lay->off_varref_value);
}

void jf_cell_set(JB *jb, uint32_t c, uint32_t v)
{
    if (jb->cur == JN_NONE || jb->g->failed)
        return;
    if (jb_virt(jb, c) != NULL) {
        JVObj *o = jb_vset(jb, c);

        if (o != NULL)
            o->f[0] = v;
        return;
    }
    v = jb_tag(jb, v);
    if (!jb->g->failed)
        jb_node(jb, J_STORE_VAR, R_NONE, 0, c, v, JN_NONE, (uint32_t)jb->g->lay->off_varref_value);
}

/*
 * Captured variable `slot` of the function `callee`. While that is a closure without memory, its variables are cells known here: the result
 * is one. JN_NONE: it is variable `slot` of `callee`, both changed to say who has it in memory.
 */
uint32_t jf_own_cell(JB *jb, uint32_t *callee, uint32_t *slot)
{
    JVObj *v;

    while ((v = jb_vfunc_of(jb, *callee)) != NULL) {
        int32_t k = *slot < v->clos->ncv ? v->clos->cv[*slot] : 0;

        if (k >= 0)
            return v->f[2 + k];
        *callee = jb_res(jb, v->f[0]);
        *slot = (uint32_t)~k;
    }
    return JN_NONE;
}

static uint32_t env_at(const Inst *in, uint32_t x)
{
    const JJFn *fn = in->fn;

    return x >= ARGB ? fn->nregs + fn->nvars + x - ARGB : fn->nregs + x - VARB;
}

static uint32_t new_cell(JB *jb, uint32_t value)
{
    uint32_t c = jb_vcell(jb, value);

    return c != JN_NONE || jb->g->failed ? c : jb_call(jb, J_CALL_A, JH_NEW_CELL, R_OBJ, JT_CELL, 1, &value);
}

/* The code at `pc` expects these variables in cells, because a closure captured them on another way there. */
void jf_cells_for(JB *jb, Inst *in, uint32_t pc)
{
    const JJScan *sc = in->fn->scan;
    uint32_t i, k = sc->idx[pc], first = in->fn->nregs, last = first + in->fn->nvars + in->fn->nargs;

    for (i = first; i < last && !jb->g->failed; i++)
        if ((sc->cap[k * sc->words + (i >> 6)] & sc->live[k * sc->words + (i >> 6)]) >> (i & 63) & 1 && !is_cell(jb, in->env[i]))
            in->env[i] = new_cell(jb, in->env[i]);
}

static void make_closure(JB *jb, Inst *in, const JIns *s)
{
    const JJClos *c = jb_clos(in->fn, s->v[1]);
    uint32_t a[JJ_MAX_CALL_ARGS + 2], r, k;

    if (c == NULL || c->own > JJ_MAX_CALL_ARGS) {
        jb_fail(jb, "closure");
        return;
    }
    for (k = 0; k < c->own && !jb->g->failed; k++) {
        uint32_t x = env_at(in, c->src[k]);

        if (!is_cell(jb, in->env[x]))
            in->env[x] = new_cell(jb, in->env[x]);
        a[2 + k] = in->env[x];
    }
    if (jb->g->failed)
        return;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    r = jb_vfunc(jb, c, in->callee, a + 2);
    if (r == JN_NONE && !jb->g->failed) {
        a[0] = in->callee;
        a[1] = jb_ptr(jb, c->b);
        r = jb_call(jb, J_CALL_A, JH_CLOSURE, R_OBJ, JT_OBJ, 2 + (int)c->own, a);
        if (!jb->g->failed)
            jb_know_fn(jb, r, c->b);
    }
    if (!jb->g->failed)
        in->env[s->v[0]] = r;
}

/* ---- the control stack of an inlined function ---- */

static JCtl *ctl_on(JB *jb, Inst *in, JCtl *up, int kind, uint32_t reg, uint32_t pc, uint32_t at)
{
    JCtl *c;

    for (c = in->ctls; c != NULL; c = c->all)
        if (c->up == up && c->kind == kind && c->reg == reg && c->pc == pc && c->at == at)
            return c;
    c = jj_alloc(jb->g->a, sizeof(*c));
    if (c == NULL || (up != NULL && up->n > 60)) {
        jb_fail(jb, "control stack");
        return up;
    }
    c->up = up;
    c->all = in->ctls;
    c->kind = (uint8_t)kind;
    c->reg = (uint16_t)reg;
    c->n = up != NULL ? (uint16_t)(up->n + 1) : 0;
    c->pc = pc;
    c->at = at;
    return in->ctls = c;
}

/* The stack `l` with entry `c` taken out of it. */
static JCtl *ctl_without(JB *jb, Inst *in, JCtl *l, const JCtl *c)
{
    if (l == c)
        return l->up;
    return ctl_on(jb, in, ctl_without(jb, in, l->up, c), l->kind, l->reg, l->pc, l->at);
}

static JCtl *top_iter(const Inst *in)
{
    JCtl *c = in->ctl;

    while (c != NULL && c->kind != JCK_ITER)
        c = c->up;
    return c;
}

/* The second result of the helper called last, and the ones after it. */
static uint32_t step_out(JB *jb, int k, int type)
{
    return jb_node(jb, J_LOAD_ABS, R_TAG, type, JN_NONE, JN_NONE, JN_NONE,
                   jb_const_index(jb, (uint64_t)(uintptr_t)((const uint64_t *)jb->g->lay->step_out + k)));
}

/* Run an instruction that only works on registers: the helper puts what it reads into registers of its own. */
static void loose(JB *jb, Inst *in, const JIns *s, const RW *q)
{
    uint32_t a[JJ_STEP_REGS + 2], r;
    int k;

    if (q->nr > JJ_STEP_REGS) {
        jb_fail(jb, "too many operands");
        return;
    }
    a[0] = jb_ptr(jb, in->fn->b);
    a[1] = jb_num(jb, s->pc);
    for (k = 0; k < q->nr; k++)
        a[2 + k] = in->env[q->r[k]];
    r = jb_call(jb, J_CALL_W, JH_LOOSE, R_TAG, JT_ALL, 2 + q->nr, a);
    if (jb->g->failed)
        return;
    if (s->op == ROP_throw_error) {
        jb_raw(jb, J_RETURN, R_NONE, 0, r, JN_NONE, JN_NONE, 0);        /* not reached: the instruction always throws */
        jb->cur = JN_NONE;
        return;
    }
    for (k = 0; k < q->nw && !jb->g->failed; k++)
        in->env[q->w[k]] = k == 0 ? r : step_out(jb, k - 1, JT_ALL);
}

/*
 * The start of a for-of. An array that nobody changed the iteration of is walked by its index, as the interpreter does it; everything else
 * gets its iterator from the engine. What the loop needs later is kept apart from the registers, like the interpreter's control entry.
 */
static void iter_open(JB *jb, Inst *in, const JIns *s)
{
    uint32_t w = (uint32_t)s->v[0], at = 0, o = in->env[w], next, r, k;
    const JJScan *sc = in->fn->scan;
    int fb = in->fn->fb[s->pc];

    for (k = 0; k < sc->niter && sc->ipc[k] != s->pc; k++)
        ;
    at = in->fn->nregs + in->fn->nvars + in->fn->nargs + 3 * k;
    if (fb == 0 && !(in->fn->flags & JFN_AOT) && !jb->effect) {
        jb_exit(jb, JX_COLD);
        return;
    }
    if (jb_virt(jb, o) != NULL && jb_virt(jb, o)->shape == JV_ARRAY && jb_iter_plain(jb)) {
        r = o;
        next = jb_const(jb, JJ_VAL(JJ_TAG_CURSOR, 0));
        in->env[at + 2] = jb_i32(jb, 0);
    } else if (fb != 0 && !(fb & (JF_SHAPE | JF_TYPE)) && !jb->effect && (jj_at(jb->g, o)->type & JT_OBJ)) {
        o = jb_obj(jb, jb_tag(jb, o));
        if (jb->dead || jb->g->failed)
            return;
        jb_iterable(jb, o);
        next = jb_const(jb, JJ_VAL(JJ_TAG_CURSOR, 0));
        r = o;
        in->env[at + 2] = jb_i32(jb, 0);
    } else if (!(fb & JF_SHAPE) && !jb->effect && (jj_at(jb->g, o)->type & JT_STR)) {
        /* a string of one block has the same cursor, which counts its units */
        r = jb_check(jb, J_CHECK_FLAT, R_TAG, JT_STR, jb_tag(jb, o), JN_NONE, 0, JX_SHAPE);
        if (jb->dead || jb->g->failed)
            return;
        o = jb_num(jb, 0);
        o = jb_call(jb, J_CALL_P, JH_STR_CURSOR, R_TAG, JT_BOOL, 1, &o);
        jb_check(jb, J_CHECK_VAL, R_NONE, 0, o, JN_NONE, jb_const_index(jb, JJ_TRUE), JX_SHAPE);
        next = jb_const(jb, JJ_VAL(JJ_TAG_CURSOR, 0));
        in->env[at + 2] = jb_i32(jb, 0);
    } else {
        r = jb_call(jb, J_CALL_H, JH_ITER_OPEN, R_TAG, JT_ANY, 1, &o);
        next = step_out(jb, 0, JT_ALL);
        in->env[at + 2] = jb_node(jb, J_CONST, R_TAG, JT_INT, JN_NONE, JN_NONE, JN_NONE, jb_const_index(jb, JJ_VAL(JJ_TAG_INT, 0)));
    }
    if (jb->g->failed)
        return;
    in->env[w] = in->env[at] = r;
    in->env[w + 1] = in->env[at + 1] = next;
    in->ctl = ctl_on(jb, in, in->ctl, JCK_ITER, 0, 0, at);
}

static int is_move(int op) { return op == ROP_move || op == ROP_move_s || op == ROP_move_xfer || op == ROP_move2; }

/* The branch behind an iter_next that asks whether the loop is over: where its two ways go. Only moves may stand between them. */
static int iter_branch(const Inst *in, const JIns *s, uint32_t *body, uint32_t *done)
{
    const JJScan *sc = in->fn->scan;
    uint32_t i = sc->idx[s->pc] + 1u;
    const JIns *b;
    int over = s->v[0] + 3, k;

    for (; i < sc->nins && is_move(sc->ins[i].op); i++) {
        b = &sc->ins[i];
        if (sc->mark[b->pc] & (SM_START | SM_HEADER))
            return 0;
        for (k = 0; k < (b->op == ROP_move2 ? 4 : 2); k += 2) {
            if (b->v[k + 1] == over)
                over = b->v[k];             /* it is asked under the newest name */
            else if (b->v[k] == over)
                return 0;
        }
    }
    b = &sc->ins[i];
    if (i >= sc->nins || (b->op != ROP_branch_if && b->op != ROP_branch_if_not) || b->v[0] != over || (sc->mark[b->pc] & (SM_START | SM_HEADER)))
        return 0;
    *done = b->op == ROP_branch_if ? (uint32_t)b->v[1] : b->next;
    *body = b->op == ROP_branch_if ? b->next : (uint32_t)b->v[1];
    return 1;
}

/* The moves in front of that branch, on one of its ways. */
static void iter_moves(Inst *in, const JIns *s)
{
    const JJScan *sc = in->fn->scan;
    uint32_t i;
    int k;

    for (i = sc->idx[s->pc] + 1u; is_move(sc->ins[i].op); i++)
        for (k = 0; k < (sc->ins[i].op == ROP_move2 ? 4 : 2); k += 2)
            in->env[sc->ins[i].v[k]] = in->env[sc->ins[i].v[k + 1]];
}

static void iter_step(JB *jb, Inst *in, const JIns *s)
{
    JGraph *g = jb->g;
    uint32_t w = (uint32_t)s->v[0], at, a[4], r, body = 0, done = 0, idx, n = in->fn->nenv, *keep, more, yes, no, und = jb_undef(jb);
    const JCtl *c = top_iter(in);
    int fb = in->fn->fb[s->pc], fused = iter_branch(in, s, &body, &done), arr, str, pair, dirty;

    if (c == NULL) {
        jb_fail(jb, "no iterator");
        return;
    }
    at = c->at;
    a[0] = in->env[at];
    a[1] = in->env[at + 1];
    a[2] = in->env[at + 2];
    a[3] = in->env[w + 2];              /* says when nobody wants the value */
    if (jb_virt(jb, a[0]) != NULL) {
        /* an array that is not in memory: the elements have names as long as the index is known */
        const JVObj *vo = jb_virt(jb, a[0]);

        if (jj_at(g, a[2])->op == J_CONST_I32) {
            uint32_t i = jj_at(g, a[2])->aux;

            if (i < vo->n) {
                in->env[w + 2] = vo->f[i];
                in->env[at + 2] = jb_i32(jb, (int32_t)i + 1);
            } else {
                in->env[w] = in->env[at] = in->env[w + 2] = und;
            }
            in->env[w + 3] = jb_bool(jb, i >= vo->n);
            return;
        }
        in->env[w] = in->env[at] = a[0] = jb_materialise(jb, a[0]);
        if (g->failed)
            return;
    }
    pair = fused && !jb->effect && (fb & JF_NONNUM) && !(fb & (JF_FLOAT | JF_TYPE)) && jj_at(g, a[1])->op != J_CONST;
    arr = fused && !jb->effect && !(fb & (JF_SHAPE | JF_BOUNDS | JF_TYPE)) && jj_at(g, a[0])->rep == R_OBJ && jj_at(g, a[2])->rep == R_I32 &&
          jj_at(g, a[1])->op == J_CONST && g->consts.v[jj_at(g, a[1])->aux] == JJ_VAL(JJ_TAG_CURSOR, 0);
    str = !arr && fused && !jb->effect && !(fb & JF_SHAPE) && (jj_at(g, a[0])->type & JT_STR) && jj_at(g, a[0])->rep == R_TAG && jj_at(g, a[2])->rep == R_I32 &&
          jj_at(g, a[1])->op == J_CONST && g->consts.v[jj_at(g, a[1])->aux] == JJ_VAL(JJ_TAG_CURSOR, 0);
    if (str) {
        a[0] = jb_check(jb, J_CHECK_FLAT, R_TAG, JT_STR, a[0], JN_NONE, 0, JX_SHAPE);
        if (jb->dead)
            return;
        more = jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, a[2], jb_node(jb, J_STR_LEN, R_I32, JT_INT, a[0], JN_NONE, JN_NONE, 0), JN_NONE, JCC_LT);
        r = idx = und;
    } else if (arr) {
        jb_check(jb, J_CHECK_ARR, R_NONE, 0, a[0], JN_NONE, jb_saw_numbers(jb) != 0 ? JJ_ANY_STORE << 1 : 0, JX_SHAPE);
        more = jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, a[2], jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, a[0], JN_NONE, JN_NONE, 0), JN_NONE, JCC_LT);
        r = idx = und;
    } else if (pair) {
        uint32_t did;

        r = jb_call(jb, J_CALL_H, JH_MAP_PAIR, R_TAG, JT_ALL, 2, a);
        if (g->failed)
            return;
        a[3] = step_out(jb, 0, JT_ANY);
        did = step_out(jb, 1, JT_ALL);
        idx = a[2];
        /* when the helper did nothing the step has still to be made */
        jb->effect = 0;
        jb_check(jb, J_CHECK_NOTUNINIT, R_TAG, JT_BOOL, did, JN_NONE, 1, JX_TYPE);
        jb->effect = 1;
        jb->snap_pre = jb->snap_pos = JN_NONE;
        more = jb_node(jb, J_TAGCMP, R_BOOL, JT_BOOL, r, JN_NONE, JN_NONE, JJ_TAG_UNINIT | 1 << 8);
    } else {
        /* an iterator that throws is not closed: for the time of the call the entry is empty, as the engine leaves it then */
        in->env[at] = und;
        jb->snap_pre = jb->snap_pos = JN_NONE;
        r = jb_call(jb, J_CALL_H, fb & JF_BOUNDS ? JH_MAP_STEP : JH_ITER_STEP, R_TAG, JT_ALL, 4, a);
        if (g->failed)
            return;
        idx = step_out(jb, 0, JT_INT);
        in->env[at] = a[0];
        more = jb_node(jb, J_TAGCMP, R_BOOL, JT_BOOL, r, JN_NONE, JN_NONE, JJ_TAG_UNINIT | 1 << 8);
        jb->snap_pre = jb->snap_pos = JN_NONE;
        if (!fused) {
            /* the iterator, or undefined when it is finished */
            in->env[w] = in->env[at] = step_out(jb, 1, JT_ANY);
            in->env[at + 2] = idx;
            in->env[w + 2] = jb_node(jb, J_UNHOLE, R_TAG, JT_ANY, r, JN_NONE, JN_NONE, 0);
            in->env[w + 3] = jb_not(jb, more);
            return;
        }
    }
    if (g->failed || (keep = jj_alloc_raw(g->a, n * sizeof(uint32_t) + 4)) == NULL)
        return;
    no = jb_split(jb, more, &yes);
    if (g->failed)
        return;
    dirty = jb->dirty;
    memcpy(keep, in->env, n * sizeof(uint32_t));
    jb->cur = no;
    if (arr)
        /* the length says when a loop ends, and it may be more than the array has elements: the engine goes on then */
        jb_check(jb, J_CHECK_END, R_NONE, 0, a[0], JN_NONE, jb_saw_numbers(jb) != 0, JX_BOUNDS);
    in->env[w] = in->env[at] = in->env[w + 2] = und;
    in->env[w + 3] = jb_bool(jb, 1);
    if (!arr && !str)
        in->env[at + 2] = idx;
    iter_moves(in, s);
    jb_edge(jb, done, (int32_t)s->pc);
    memcpy(in->env, keep, n * sizeof(uint32_t));
    jb->dirty = dirty;
    jb_enter(jb, yes);
    if (arr) {
        int store = jb_saw_numbers(jb);

        r = store != 0 ? jb_any_element(jb, a[0], a[2], store) :
            jb_check3(jb, J_LOAD_ELEM, R_TAG, JT_ANY, jb_node(jb, J_LOAD_ELEMS, R_PTR, 0, a[0], JN_NONE, JN_NONE, 0), a[2], a[0], 0, JX_BOUNDS);
        if (jb->dead || g->failed)
            return;
        idx = jb_node(jb, J_IADDW, R_I32, JT_INT, a[2], jb_i32(jb, 1), JN_NONE, 0);
        jj_at(g, idx)->flags |= NF_NONNEG;
    } else if (str && (fb & JF_OVERFLOW)) {
        /* some characters are two units */
        uint32_t c[2] = { a[0], jb_tag(jb, a[2]) };

        r = jb_call(jb, J_CALL_A, JH_STR_STEP, R_TAG, JT_STR, 2, c);
        idx = jb_node(jb, J_IADDW, R_I32, JT_INT, a[2], jb_node(jb, J_STR_LEN, R_I32, JT_INT, r, JN_NONE, JN_NONE, 0), JN_NONE, 0);
        if (g->failed)
            return;
        jj_at(g, idx)->flags |= NF_NONNEG;
    } else if (str) {
        uint32_t u = jb_node(jb, J_CHARCODE, R_I32, JT_INT, a[0], a[2], JN_NONE, 0);

        jj_at(g, u)->flags |= NF_NONNEG;
        /* two units may be one character: the engine reads those */
        jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, u, jb_i32(jb, 0xd800), 0, JX_OVERFLOW);
        idx = jb_node(jb, J_IADDW, R_I32, JT_INT, a[2], jb_i32(jb, 1), JN_NONE, 0);
        jj_at(g, idx)->flags |= NF_NONNEG;
        g->feats |= GF_CHAR;
        r = jb_call(jb, J_CALL_P, JH_FROM_CHAR, R_TAG, JT_STR, 1, &u);
    } else if (pair) {
        a[0] = jb_node(jb, J_UNHOLE, R_TAG, JT_ANY, r, JN_NONE, JN_NONE, 0);
        a[1] = a[3];
        r = jb_varray(jb, 2, a);
        if (r == JN_NONE) {
            a[2] = a[0];
            a[3] = a[1];
            a[0] = a[1] = jb_num(jb, 0);
            r = jb_call(jb, J_CALL_A, JH_ARRAY_FROM, R_OBJ, JT_OBJ, 4, a);
        }
    } else {
        r = jb_node(jb, J_UNHOLE, R_TAG, JT_ANY, r, JN_NONE, JN_NONE, 0);
    }
    in->env[w + 2] = r;
    in->env[w + 3] = jb_bool(jb, 0);
    in->env[at + 2] = idx;
    iter_moves(in, s);
    jb_edge(jb, body, (int32_t)s->pc);
    jb->cur = JN_NONE;                  /* the branch is done, too */
}

static void iter_shut(JB *jb, Inst *in)
{
    JCtl *c = top_iter(in);
    uint32_t a[3], k;

    if (c == NULL)
        return;
    for (k = 0; k < 3; k++)
        a[k] = in->env[c->at + k];
    in->ctl = ctl_without(jb, in, in->ctl, c);
    in->env[c->at] = in->env[c->at + 1] = jb_undef(jb);
    jb->snap_pre = jb->snap_pos = JN_NONE;
    /* the engine's array iterator has no `return` */
    if (jj_at(jb->g, a[0])->type != JT_UNDEF && !(jj_at(jb->g, a[1])->op == J_CONST && jb->g->consts.v[jj_at(jb->g, a[1])->aux] == JJ_VAL(JJ_TAG_CURSOR, 0) &&
                                                  (jj_at(jb->g, a[0])->type & JT_STR) == 0 && jb_iter_plain(jb)))
        jb_call(jb, J_CALL_H, JH_ITER_CLOSE, R_NONE, 0, 3, a);
}

/* The instructions that need a frame, in a function that has none. */
static void bare(JB *jb, Inst *in, const JIns *s, const RW *q)
{
    const int32_t *v = s->v;
    uint32_t x;

    switch (s->op) {
    case ROP_make_closure: make_closure(jb, in, s); return;
    case ROP_close_local:
        x = env_at(in, VARB + (uint32_t)v[0]);
        if (is_cell(jb, in->env[x])) {
            in->env[x] = jf_cell_get(jb, in->env[x]);
            jb->snap_pre = jb->snap_pos = JN_NONE;
        }
        return;
    case ROP_catch_enter: in->ctl = ctl_on(jb, in, in->ctl, JCK_CATCH, (uint32_t)v[0], (uint32_t)v[1], 0); return;
    case ROP_nip_catch:
        if (in->ctl != NULL && in->ctl->kind == JCK_CATCH)
            in->ctl = in->ctl->up;
        in->env[v[0]] = in->env[v[1]];
        return;
    case ROP_sentinel_drop:
        if (in->ctl != NULL)
            in->ctl = in->ctl->up;
        return;
    case ROP_iter_start: iter_open(jb, in, s); return;
    case ROP_iter_next: iter_step(jb, in, s); return;
    case ROP_iter_close: iter_shut(jb, in); return;
    case ROP_add_brand:
        if (!jb_add_brand(jb, in->env[q->r[0]], in->env[q->r[1]]))
            loose(jb, in, s, q);
        return;
    default: loose(jb, in, s, q); return;
    }
}

/* ---- captured variables ---- */

static int in_memory(const Inst *in, uint32_t slot)
{
    return !in->bare && in->fn->varmem != NULL && slot < in->fn->nvars && in->fn->varmem[slot];
}

uint32_t jf_load_var(JB *jb, Inst *in, uint32_t slot)
{
    if (!in_memory(in, slot)) {
        uint32_t n = in->env[in->fn->nregs + slot];

        return is_cell(jb, n) ? jf_cell_get(jb, n) : jb_res(jb, n);
    }
    return jb_node(jb, J_LOAD_VAR, R_TAG, JT_ALL, jb->runvars, JN_NONE, JN_NONE, slot * 8);
}

void jf_store_var(JB *jb, Inst *in, uint32_t slot, uint32_t v)
{
    if (!in_memory(in, slot)) {
        uint32_t *p = &in->env[in->fn->nregs + slot];

        if (is_cell(jb, *p))
            jf_cell_set(jb, *p, v);
        else
            *p = v;
        return;
    }
    if (jb->cur == JN_NONE)
        return;                     /* the call this is the result of does not come back */
    jb_node(jb, J_STORE_VAR, R_NONE, 0, jb->runvars, jb_tag(jb, v), JN_NONE, slot * 8);
}

/* ---- iterators' registers ---- */

static int frame_reg(const Inst *in, uint32_t x) { return in->parent == NULL && in->fn->scan->regmem != NULL && in->fn->scan->regmem[x]; }

uint32_t jf_load_reg(JB *jb, Inst *in, uint32_t x)
{
    if (!frame_reg(in, x))
        return jb_res(jb, in->env[x]);
    return jb_node(jb, J_LOAD_VAR, R_TAG, JT_ALL, jb->runfr, JN_NONE, JN_NONE, x * 8);
}

void jf_store_reg(JB *jb, Inst *in, uint32_t x, uint32_t v)
{
    if (!frame_reg(in, x)) {
        in->env[x] = v;
        return;
    }
    if (jb->cur == JN_NONE)
        return;                     /* the call this is the result of does not come back */
    jb_raw(jb, J_FR_ST, R_NONE, 0, jb->runfr, jb_tag(jb, v), JN_NONE, x * 8);
    jb_bump_cells(jb);
}

/* ---- running an instruction on the frame ---- */

/* The frame's register `x` gets the value it has in the graph, unless it holds that already. */
static void to_frame(JB *jb, Inst *in, int x)
{
    uint32_t n;

    if (frame_reg(in, (uint32_t)x))
        return;
    if (jb->infr_blk != jb->cur) {
        memset(jb->infr, 0xff, in->fn->nregs * sizeof(uint32_t));
        jb->infr_blk = jb->cur;
    }
    n = in->env[x];
    if (jb->infr[x] == n)
        return;
    n = jb_tag(jb, n);                      /* allocates a virtual object, which replaces it everywhere */
    jb_raw(jb, J_FR_ST, R_NONE, 0, jb->runfr, n, JN_NONE, (uint32_t)x * 8);
    if (jb->infr_blk == jb->cur)
        jb->infr[x] = in->env[x];
}

static uint32_t from_frame(JB *jb, Inst *in, int x, int type)
{
    uint32_t n;

    if (frame_reg(in, (uint32_t)x))
        return JN_NONE;
    n = jb_raw(jb, J_FR_LD, R_TAG, type, jb->runfr, JN_NONE, JN_NONE, (uint32_t)x * 8);
    if (jb->g->failed)
        return n;
    in->env[x] = n;
    if (jb->infr_blk == jb->cur)
        jb->infr[x] = n;
    return n;
}

static void sync_reads(JB *jb, Inst *in, const RW *q)
{
    int k;

    for (k = 0; k < q->nr && !jb->g->failed; k++)
        if (q->r[k] < VARB)
            to_frame(jb, in, q->r[k]);
}

/* helper(ctx, frame, number) */
static uint32_t frame_call(JB *jb, int helper, uint32_t num, int type)
{
    uint32_t a[2] = { JB_RAW | jb->run, jb_num(jb, num) };

    return jb_call(jb, J_CALL_H, helper, R_TAG, type, 2, a);
}

/* A store to an argument, done in the frame as well. */
void jf_frame_arg(JB *jb, Inst *in, const JIns *s)
{
    if (jb->run == JN_NONE) {
        jb_fail(jb, "needs the interpreter's frame");
        return;
    }
    to_frame(jb, in, s->v[1]);
    frame_call(jb, JH_STEP, s->pc, JT_ANY);
    if (s->op == ROP_put_arg_xfer && jb->infr_blk == jb->cur)
        jb->infr[s->v[1]] = JN_NONE;            /* the instruction empties it */
}

/* Go on in the interpreter from here, for good: leaving is what this instruction does, not a failure. */
void jf_hand_over(JB *jb)
{
    Inst *in = jb->inst;
    const JJScan *sc = in->fn->scan;
    const uint64_t *live = &sc->live[sc->idx[jb->pc] * sc->words];
    uint32_t i, nr = in->fn->nregs, n, r, a[2];

    if (jb->cur == JN_NONE || jb->g->failed)
        return;
    if (jb->run == JN_NONE && in->parent == NULL) {
        jb_fail(jb, "needs the interpreter's frame");
        return;
    }
    if (jb->run == JN_NONE || in->parent != NULL || in->ctl != NULL || in->fin != NULL) {
        jb_exit(jb, JX_LEAVE);
        return;
    }
    /* put what is still needed where the interpreter looks for it, and return */
    for (i = 0; i < nr + in->fn->nvars && !jb->g->failed; i++) {
        if (!(live[i >> 6] >> (i & 63) & 1))
            continue;
        if (i < nr) {
            to_frame(jb, in, (int)i);
        } else if (!in_memory(in, i - nr)) {
            n = r = jb_res(jb, in->env[i]);
            if ((jj_at(jb->g, n)->op == J_UNBOX_I32 || jj_at(jb->g, n)->op == J_CHECK_OBJ) && jj_at(jb->g, n)->in[0] != JN_NONE)
                r = jj_at(jb->g, n)->in[0];
            if (jj_at(jb->g, r)->op == J_OSR && jj_at(jb->g, r)->aux == (JD_VAR | (i - nr)))
                continue;               /* never assigned to */
            jb_node(jb, J_STORE_VAR, R_NONE, 0, jb->runvars, jb_tag(jb, in->env[i]), JN_NONE, (i - nr) * 8);
        }
    }
    for (i = 0; i < in->nargs && !jb->g->failed; i++) {
        uint32_t e = nr + in->fn->nvars + i, b[2];

        n = jb_res(jb, in->env[e]);
        if (!(live[e >> 6] >> (e & 63) & 1) || (jj_at(jb->g, n)->op == J_PARAM && jj_at(jb->g, n)->aux == i))
            continue;
        if (in->fn->argcap != NULL && in->fn->argcap[i])
            continue;                       /* assigned to where it is */
        b[0] = jb_tag(jb, in->env[e]);
        b[1] = jb_num(jb, i);
        jb_call(jb, J_CALL_S, JH_LEAVE_ARG, R_NONE, 0, 2, b);
    }
    a[0] = jb_num(jb, jb->pc);
    if ((in->fn->code[jb->pc] == ROP_yield || in->fn->code[jb->pc] == ROP_await) && nr < 63) {
        /* a frame that is parked here keeps what the code behind the `yield` or `await` reads, and the iterators that are open */
        const JIns *s = &sc->ins[sc->idx[jb->pc]];
        const uint64_t *after = &sc->live[sc->idx[s->next] * sc->words];
        uint64_t keep = after[0] & (((uint64_t)1 << nr) - 1) & ~((uint64_t)1 << s->v[1] | (uint64_t)(s->op == ROP_yield) << (s->op == ROP_yield ? s->v[2] : 0));

        for (i = 0; sc->regmem != NULL && i < nr; i++)
            keep |= (uint64_t)(sc->regmem[i] != 0) << i;
        a[1] = jb_ptr(jb, (const void *)(uintptr_t)keep);
        r = jb_call(jb, J_CALL_P, JH_PARK, R_TAG, JT_UNDEF, 2, a);
    } else {
        r = jb_call(jb, J_CALL_P, JH_LEAVE, R_TAG, JT_UNDEF, 1, a);
    }
    if (jb->g->failed)
        return;
    jb_raw(jb, J_RETURN, R_NONE, 0, r, JN_NONE, JN_NONE, 0);
    jb->dead = 1;
}

/* A step of `for await` in the registers from `w` on: the iterator, `next`, one that is free, and what the step gave. That becomes its value with
   whether it is the end behind it; at the end the iterator is forgotten. */
static void iter_result(JB *jb, Inst *in, uint32_t w)
{
    uint32_t r = jb_tag(jb, jf_load_reg(jb, in, w + 3)), end, on, old, val[2];
    PEdge e[2];

    r = jb_call(jb, J_CALL_H, JH_ITER_RESULT, R_TAG, JT_ALL, 1, &r);
    old = jb_tag(jb, jf_load_reg(jb, in, w));
    jf_store_reg(jb, in, w + 3, jb_node(jb, J_UNHOLE, R_TAG, JT_ANY, r, JN_NONE, JN_NONE, 0));
    end = jb_node(jb, J_TAGCMP, R_BOOL, JT_BOOL, r, JN_NONE, JN_NONE, JJ_TAG_UNINIT);
    jf_store_reg(jb, in, w + 4, end);
    val[0] = old;
    val[1] = jb_tag(jb, jb_undef(jb));
    on = jb_split(jb, end, &end);
    if (jb->g->failed)
        return;
    memset(e, 0, sizeof(e));
    jb->g->b.v[end].cold = 1;
    jb_enter(jb, end);
    jb_end_block(jb);
    jb_enter(jb, on);
    jb_end_block(jb);
    e[0].from = on;
    e[1].from = end;
    jf_store_reg(jb, in, w, jb_join(jb, on, e, 2, val));
}

/* An `await`: the function stays in this code when it may go on at once, and is parked when not. */
static void go_on(JB *jb, Inst *in, const JIns *s)
{
    enum { MOST = 6 };                  /* the code behind each is there once more in what is made for going on after an earlier one */
    uint32_t r, wait, total = in->fn->nenv, *env;

    if (jb->run == JN_NONE || in->parent != NULL || in->ctl != NULL || in->fin != NULL || jb->awaits == MOST || jb->effect) {
        jf_hand_over(jb);
        return;
    }
    jb->awaits++;
    r = jb_tag(jb, in->env[s->v[0]]);
    r = jb_call(jb, J_CALL_P, JH_AWAIT, R_TAG, JT_ALL, 1, &r);
    env = jj_alloc_raw(jb->g->a, total * sizeof(uint32_t) + 4);
    if (env == NULL) {
        jb_fail(jb, "memory");
        return;
    }
    memcpy(env, in->env, total * sizeof(uint32_t));
    {
        uint32_t on = jb_split(jb, jb_node(jb, J_TAGCMP, R_BOOL, JT_BOOL, r, JN_NONE, JN_NONE, JJ_TAG_UNINIT), &wait);

        if (jb->g->failed)
            return;
        jb_enter(jb, wait);
        jb->g->b.v[wait].cold = 1;
        jf_hand_over(jb);
        if (jb->g->failed)
            return;
        jb->dead = 0;
        memcpy(in->env, env, total * sizeof(uint32_t));
        jb_enter(jb, on);
    }
    jf_store_reg(jb, in, (uint32_t)s->v[1], jb_node(jb, J_UNHOLE, R_TAG, JT_ANY, r, JN_NONE, JN_NONE, 0));
}

/*
 * Entering a finally block. The block ends by going back to where it was entered, so it is translated once for each of those places, as if
 * it stood there; the handlers' way into it is taken in the interpreter only.
 */
static void enter_finally(JB *jb, Inst *in, const JIns *s)
{
    JFin *f;
    PB *pb;

    if (in->fin != NULL && in->fin->depth >= 4) {
        jf_hand_over(jb);
        return;
    }
    f = jj_alloc(jb->g->a, sizeof(*f));
    pb = jj_alloc(jb->g->a, (size_t)(in->fn->scan->nins + 1) * sizeof(PB));
    if (f == NULL || pb == NULL) {
        jb_fail(jb, "memory");
        return;
    }
    if (!in->bare)
        frame_call(jb, JH_STEP, s->pc, JT_ANY);
    else
        in->ctl = ctl_on(jb, in, in->ctl, JCK_GOSUB, 0, s->next, 0);
    f->up = in->fin;
    f->depth = in->fin != NULL ? in->fin->depth + 1 : 1;
    f->ret = s->next;
    f->at = s->pc;
    f->pb = in->pb;
    in->fin = f;
    in->pb = pb;
    jb_walk(jb, in, (uint32_t)s->v[1]);
    in->pb = f->pb;
    in->fin = f->up;
    jb->ins = s;
    jb->pc = s->pc;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    jb->cur = JN_NONE;
}

/* Go on at `to`, outside the finally block that is being translated: in the walk that entered it, which is on its way there. */
static void out_of_finally(JB *jb, Inst *in, uint32_t to, JCtl *ctl)
{
    const JJScan *sc = in->fn->scan;
    JFin *f = in->fin;
    PB *pb = in->pb;
    JCtl *was = in->ctl;

    if (jb_pos(sc, sc->idx[to]) <= jb_pos(sc, sc->idx[f->at])) {
        jb_fail(jb, "order of finally blocks");
        return;
    }
    in->pb = f->pb;
    in->fin = f->up;
    in->ctl = ctl;
    jb_edge(jb, to, -1);
    in->ctl = was;
    in->pb = pb;
    in->fin = f;
}

/* `break`, `continue` or `return` in a finally block: its way back is dropped, and what follows is not part of it any more. */
static void quit_finally(JB *jb, Inst *in, const JIns *s)
{
    JCtl *ctl = in->ctl;

    if (!in->bare) {
        frame_call(jb, JH_STEP, s->pc, JT_ANY);
        if (jb->g->failed)
            return;
    } else if (ctl == NULL || ctl->kind != JCK_GOSUB) {
        jb_fail(jb, "control stack");
        return;
    }
    if (in->fin != NULL)
        out_of_finally(jb, in, s->next, in->bare ? ctl->up : ctl);
    else if (in->bare)
        in->ctl = ctl->up;              /* the code was entered inside the block */
}

static void leave_finally(JB *jb, Inst *in, const JIns *s)
{
    JFin *f = in->fin;
    JCtl *ctl = in->ctl;

    if (f == NULL) {
        jf_hand_over(jb);
        return;
    }
    if (!in->bare) {
        frame_call(jb, JH_STEP, s->pc, JT_ANY);
    } else if (ctl == NULL || ctl->kind != JCK_GOSUB || ctl->pc != f->ret) {
        jb_fail(jb, "control stack");
        return;
    }
    out_of_finally(jb, in, f->ret, in->bare ? ctl->up : ctl);
}

/* An argument of an inlined call. */
static uint32_t passed(JB *jb, const Inst *in, uint32_t i)
{
    return i < in->nargs ? jb_arg(jb, in, (int32_t)i) : jb_res(jb, in->xargs[i]);
}

/* A rest parameter of an inlined call: an array that is not in memory unless something keeps it. */
static void rest_inline(JB *jb, Inst *in, const JIns *s)
{
    uint32_t a[JJ_MAX_CALL_ARGS + 2], n = 0, i, r;

    for (i = (uint32_t)s->v[1]; i < in->argc; i++)
        a[2 + n++] = passed(jb, in, i);
    r = jb_varray(jb, n, a + 2);
    if (r == JN_NONE && !jb->g->failed) {
        a[0] = a[1] = jb_num(jb, 0);
        r = jb_call(jb, J_CALL_A, JH_ARRAY_FROM, R_OBJ, JT_OBJ, 2 + (int)n, a);
    }
    if (!jb->g->failed)
        jf_store_reg(jb, in, (uint32_t)s->v[0], r);
}

/* Is this the function compiled, without the interpreter's frame? What the call passed is with the entry then. */
static int from_entry(const Inst *in) { return in->xargs == NULL && in->parent == NULL && in->bare; }

/* arguments[k]: of an inlined call the value that was passed, picked when k is not constant; else read where the interpreter would. */
static void arg_element(JB *jb, Inst *in, const JIns *s)
{
    uint32_t k, i, r, n, *a, t = 0;

    k = jb_int(jb, jb_res(jb, jf_load_reg(jb, in, (uint32_t)s->v[2])));
    if (jb->g->failed || jb->dead)
        return;
    if (in->xargs == NULL) {
        int own = from_entry(in);

        n = own ? jb_node(jb, J_ACT_ARGC, R_I32, JT_INT, JN_NONE, JN_NONE, JN_NONE, 0) : jb_node(jb, J_RUN_ARGC, R_I32, JT_INT, jb->run, JN_NONE, JN_NONE, 0);
        jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, k, n, 0, JX_BOUNDS);
        if (!jb->g->failed && !jb->dead)
            jf_store_reg(jb, in, (uint32_t)s->v[0], jb_node(jb, J_ARG_EL, R_TAG, JT_ANY, own ? jb_node(jb, J_ACT_ARGV, R_PTR, 0, JN_NONE, JN_NONE, JN_NONE, 0) : jb->run, k, JN_NONE,
                                                                own ? JN_NONE : in->nargs));
        return;
    }
    if (jj_at(jb->g, k)->op == J_CONST_I32 && jj_at(jb->g, k)->aux < in->argc) {
        jf_store_reg(jb, in, (uint32_t)s->v[0], passed(jb, in, jj_at(jb->g, k)->aux));
        return;
    }
    jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, k, jb_i32(jb, (int32_t)in->argc), 0, JX_BOUNDS);
    if (in->argc == 0 || (a = jj_alloc(jb->g->a, in->argc * sizeof(a[0]))) == NULL) {
        jf_store_reg(jb, in, (uint32_t)s->v[0], jb_undef(jb));
        return;
    }
    for (i = 0; i < in->argc && !jb->g->failed; i++) {
        a[i] = passed(jb, in, i);
        t |= jj_at(jb->g, a[i])->type;
    }
    for (i = 0; i < in->argc && !jb->g->failed && !jb->dead; i++)
        a[i] = t == JT_INT ? jb_int(jb, a[i]) : jb_tag(jb, a[i]);
    for (r = a[i = in->argc - 1]; i-- > 0 && !jb->g->failed && !jb->dead;)
        if (a[i] != r)
            r = jb_node(jb, J_LSEL, t == JT_INT ? R_I32 : R_TAG, t, jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, k, jb_i32(jb, (int32_t)i), JN_NONE, JCC_EQ), a[i], r, 0);
    if (!jb->g->failed)
        jf_store_reg(jb, in, (uint32_t)s->v[0], r);
}

/* `arguments` of an inlined call that names no parameter. */
static void args_inline(JB *jb, Inst *in, const JIns *s)
{
    uint32_t a[JJ_MAX_CALL_ARGS + 2], i, r;

    a[0] = a[1] = jb_num(jb, 0);
    if (s->v[1] == JJ_OWN_ARGUMENTS)
        a[0] = in->callee;
    for (i = 0; i < in->argc; i++)
        a[2 + i] = passed(jb, in, i);
    r = jb_call(jb, J_CALL_A, JH_ARGS_FROM, R_OBJ, JT_OBJ, 2 + (int)in->argc, a);
    if (!jb->g->failed)
        jf_store_reg(jb, in, (uint32_t)s->v[0], r);
}

/* The rest parameter or the `arguments` of the function compiled. */
static void rest_param(JB *jb, Inst *in, const JIns *s)
{
    uint32_t a[2], r;

    a[0] = jb_num(jb, s->op == ROP_rest ? (uint32_t)s->v[1] : UINT32_MAX);
    a[1] = s->op != ROP_rest && s->v[1] == JJ_OWN_ARGUMENTS ? in->callee : jb_num(jb, 0);
    r = jb_call(jb, J_CALL_A, JH_REST_PARAM, R_OBJ, JT_OBJ, 2, a);
    if (!jb->g->failed)
        jf_store_reg(jb, in, (uint32_t)s->v[0], r);
}

/* f.apply(this, arguments): the call of f with them. In an inlined call they have names here. */
static void apply_inline(JB *jb, Inst *in, const JIns *s)
{
    JGraph *g = jb->g;
    uint32_t a[JJ_MAX_CALL_ARGS], i, w = (uint32_t)s->v[0], r, ap = jb_res(jb, in->env[w + 1]), k = jb_const_index(jb, (uint64_t)(uintptr_t)g->lay->fn_apply);

    if (!(jj_at(g, ap)->op == J_CONST && jj_at(g, ap)->aux == k)) {
        if (!(jj_at(g, ap)->type & JT_OBJ)) {
            jb_exit(jb, JX_SHAPE);
            return;
        }
        ap = jb_obj(jb, ap);
        if (jb->dead)
            return;
        jb_check(jb, J_CHECK_IS, R_NONE, 0, ap, JN_NONE, k, JX_SHAPE);
    }
    if (in->xargs == NULL) {
        a[0] = jb_res(jb, in->env[w]);
        a[1] = jb_res(jb, in->env[w + 2]);
        r = jb_call(jb, J_CALL_H, JH_CALL_PASSED, R_TAG, JT_ANY, 2, a);
        if (!g->failed)
            jf_store_reg(jb, in, (uint32_t)s->v[1], r);
        return;
    }
    for (i = 0; i < in->argc; i++)
        a[i] = passed(jb, in, i);
    r = jb_do_call(jb, jb_res(jb, in->env[w]), jb_res(jb, in->env[w + 2]), a, (int)in->argc, s->v[1], 0);
    if (!g->failed)
        jf_store_reg(jb, in, (uint32_t)s->v[1], r);
}

/*
 * The key of a[k] op= v, looked at once for the read and the write. A number stays what it is: making a string of it shows nowhere, and the
 * accesses that follow want the number. 0: the instruction itself has to run.
 */
static int prop_key(JB *jb, Inst *in, const JIns *s)
{
    uint32_t k = jf_load_reg(jb, in, (uint32_t)s->v[1]), o = jf_load_reg(jb, in, (uint32_t)s->v[2]);
    int fb = in->fn->fb[s->pc];

    if (jj_at(jb->g, o)->type & (JT_NULL | JT_UNDEF)) {
        if (jb->effect || (fb & JF_TYPE) || !(jj_at(jb->g, o)->type & JT_OBJ))
            return 0;
        jb_obj(jb, o);
        if (jb->dead)
            return 1;
    }
    if (jj_at(jb->g, k)->type & JT_OBJ) {
        if (jb->effect || (fb & JF_TYPE) || jj_at(jb->g, k)->type == JT_OBJ)
            return 0;
        if (fb & JF_SHAPE) {
            /* a symbol so far, which is a key already */
            if ((fb & (JF_NONNUM | JF_FLOAT)) || !(jj_at(jb->g, k)->type & JT_OTHER))
                return 0;
            jb_check(jb, J_CHECK_VAL, R_NONE, 0, jb_tag(jb, jb_node(jb, J_TAGCMP, R_BOOL, JT_BOOL, jb_tag(jb, k), JN_NONE, JN_NONE, JJ_TAG_SYMBOL)), JN_NONE,
                     jb_const_index(jb, JJ_TRUE), JX_TYPE);
        } else
            k = fb & JF_NONNUM ? jb_check(jb, J_CHECK_STR, R_TAG, JT_STR, k, JN_NONE, 0, JX_TYPE) : fb & JF_FLOAT ? jb_dbl(jb, k) : jb_int(jb, k);
        if (jb->dead)
            return 1;
    }
    jf_store_reg(jb, in, (uint32_t)s->v[0], k);
    return 1;
}

void jf_translate(JB *jb, Inst *in, const JIns *s)
{
    const int32_t *v = s->v;
    uint32_t a[3], ia[JJ_MAX_CALL_ARGS], r;
    RW q;
    int k;

    memset(&q, 0, sizeof(q));
    q.tgt = q.handler = -1;
    if (!jf_rw(s, &q)) {
        jb_fail(jb, "instruction not supported");
        return;
    }
    switch (s->op) {
    case ROP_to_propkey2:
        if (prop_key(jb, in, s) || jb->g->failed)
            return;
        break;
    case ROP_check_object:
        a[0] = jf_load_reg(jb, in, (uint32_t)v[0]);
        if (jj_at(jb->g, a[0])->type == JT_OBJ)
            return;
        if (!jb->effect && !(in->fn->fb[s->pc] & JF_TYPE) && (jj_at(jb->g, a[0])->type & JT_OBJ)) {
            jb_obj(jb, a[0]);
            return;
        }
        break;
    case ROP_get_private:
        r = jb_get_private(jb, jf_load_reg(jb, in, (uint32_t)v[1]), jf_load_reg(jb, in, (uint32_t)v[2]));
        if (!jb->g->failed)
            jf_store_reg(jb, in, (uint32_t)v[0], r);
        return;
    case ROP_put_private:
        jb_put_private(jb, jf_load_reg(jb, in, (uint32_t)v[0]), jf_load_reg(jb, in, (uint32_t)v[2]), jf_load_reg(jb, in, (uint32_t)v[1]), 0);
        return;
    case ROP_define_private:
        jb_put_private(jb, jf_load_reg(jb, in, (uint32_t)v[1]), jf_load_reg(jb, in, (uint32_t)v[2]), jf_load_reg(jb, in, (uint32_t)v[3]), 1);
        if (!jb->g->failed)
            jf_store_reg(jb, in, (uint32_t)v[0], jf_load_reg(jb, in, (uint32_t)v[1]));
        return;
    case ROP_check_brand:
        jb_check_brand(jb, jf_load_reg(jb, in, (uint32_t)v[0]), jf_load_reg(jb, in, (uint32_t)v[1]));
        return;
    case ROP_regexp:
        a[0] = jf_load_reg(jb, in, (uint32_t)v[1]);
        a[1] = jf_load_reg(jb, in, (uint32_t)v[2]);
        if ((r = jb_vregexp(jb, a[0], a[1])) == JN_NONE && !jb->g->failed)
            r = jb_call(jb, J_CALL_A, JH_REGEXP, R_OBJ, JT_OBJ, 2, a);
        if (!jb->g->failed)
            jf_store_reg(jb, in, (uint32_t)v[0], r);
        return;
    case ROP_special_object:
        if ((v[1] == JJ_ARGUMENTS || v[1] == JJ_OWN_ARGUMENTS) && from_entry(in)) {
            rest_param(jb, in, s);
            return;
        }
        if ((v[1] == JJ_ARGUMENTS || v[1] == JJ_OWN_ARGUMENTS) && in->xargs != NULL) {
            args_inline(jb, in, s);
            return;
        }
        if (v[1] == JJ_ARG_COUNT && from_entry(in)) {
            jf_store_reg(jb, in, (uint32_t)v[0], jb_node(jb, J_ACT_ARGC, R_I32, JT_INT, JN_NONE, JN_NONE, JN_NONE, 0));
            return;
        }
        if (v[1] == JJ_ARG_COUNT && (in->xargs != NULL || (!in->bare && jb->run != JN_NONE))) {
            jf_store_reg(jb, in, (uint32_t)v[0], in->xargs != NULL ? jb_i32(jb, (int32_t)in->argc) : jb_node(jb, J_RUN_ARGC, R_I32, JT_INT, jb->run, JN_NONE, JN_NONE, 0));
            return;
        }
        if (v[1] == JJ_NULL_PROTO) {
            r = jb_new_object(jb, in, s, 1);
            if (!jb->g->failed)
                jf_store_reg(jb, in, (uint32_t)v[0], r);
            return;
        }
        if (v[1] == JJ_THIS_FUNC) {
            jf_store_reg(jb, in, (uint32_t)v[0], in->callee);
            return;
        }
        if (in->bare && v[1] == JJ_NEW_TARGET) {
            in->env[v[0]] = in->ctor ? in->newt : jb_undef(jb);
            return;
        }
        if (in->bare && v[1] == JJ_HOME_OBJECT) {
            r = jb_node(jb, J_HOME, R_TAG, JT_OBJ | JT_UNDEF, jb_obj(jb, in->callee), JN_NONE, JN_NONE, 0);
            if (!jb->g->failed)
                in->env[v[0]] = r;
            return;
        }
        break;
    case ROP_copy_props:
        for (k = 0; k < 3; k++)
            a[k] = jb_res(jb, jf_load_reg(jb, in, (uint32_t)v[k]));
        if (jb_copy_props(jb, a, jj_at(jb->g, a[2])->type & JT_OBJ ? 3 : 2, 1))
            return;
        break;
    case ROP_define_element:
        if (jb_define_known(jb, jb_res(jb, jf_load_reg(jb, in, (uint32_t)v[0])), jb_res(jb, jf_load_reg(jb, in, (uint32_t)v[1])),
                            jb_res(jb, jf_load_reg(jb, in, (uint32_t)v[2]))))
            return;
        for (k = 0; k < 3; k++)
            a[k] = jb_res(jb, jf_load_reg(jb, in, (uint32_t)v[k]));
        if (jj_at(jb->g, a[0])->type == JT_OBJ && jb_virt(jb, a[0]) == NULL && jj_at(jb->g, a[1])->type == JT_INT) {
            for (k = 0; k < 3; k++)
                a[k] = jb_tag(jb, a[k]);
            jb_call(jb, J_CALL_H, JH_LIST_ADD, R_TAG, JT_UNDEF, 3, a);
            return;
        }
        break;
    case ROP_get_super:
        a[0] = jb_res(jb, jf_load_reg(jb, in, (uint32_t)v[1]));
        if (!(jj_at(jb->g, a[0])->type & JT_OBJ) || (jj_at(jb->g, a[0])->type != JT_OBJ && jb->effect) || jb_virt(jb, a[0]) != NULL ||
            (in->fn->fb[s->pc] & (JF_SHAPE | JF_TYPE))) {
            a[0] = jb_tag(jb, a[0]);
            r = jb_call(jb, J_CALL_H, JH_GET_SUPER, R_TAG, JT_OBJ | JT_NULL, 1, a);
        } else {
            a[0] = jb_obj(jb, a[0]);
            if (jb->dead)
                return;
            r = jb_check(jb, J_PROTO, R_OBJ, JT_OBJ, a[0], JN_NONE, 0, JX_SHAPE);
        }
        if (!jb->g->failed)
            jf_store_reg(jb, in, (uint32_t)v[0], r);
        return;
    case ROP_super_get:
        for (k = 0; k < 3; k++)
            a[k] = jf_load_reg(jb, in, (uint32_t)v[k == 0 ? 2 : k == 1 ? 3 : 1]);
        for (k = 0; k < (int)in->fn->nsupers && in->fn->supers[k].pc != s->pc; k++)
            ;
        if (k < (int)in->fn->nsupers && (in->fn->supers[k].w.kind == JP_OBJ || in->fn->supers[k].w.kind == JP_GETTER) && !jb->effect && !(in->fn->fb[s->pc] & JF_SHAPE)) {
            const JJPicWay *w = &in->fn->supers[k].w;
            const JNode *key = jj_at(jb->g, jb_res(jb, a[1]));

            if (key->op == J_CONST && jb->g->consts.v[key->aux] == ((uint64_t)JJ_TAG_STRING << 48 | (uint64_t)(uintptr_t)w->mid)) {
                JJ_USE(w, JU_ANY);
                r = jb_obj(jb, jb_res(jb, a[0]));
                if (jb->dead)
                    return;
                jb_check(jb, J_CHECK_IS, R_NONE, 0, r, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)w->holder), JX_SHAPE);
                if (!jb->g->failed && !jb->dead) {
                    r = w->kind == JP_GETTER ? jb_getter(jb, w, a[2]) : jb_const(jb, w->val);
                    if (!jb->g->failed && !jb->dead)
                        jf_store_reg(jb, in, (uint32_t)v[0], r);
                }
                return;
            }
        }
        r = jb_call(jb, J_CALL_H, JH_SUPER_GET, R_TAG, JT_ANY, 3, a);
        if (!jb->g->failed)
            jf_store_reg(jb, in, (uint32_t)v[0], r);
        return;
    case ROP_for_in_start:
        a[0] = jf_load_reg(jb, in, (uint32_t)v[0]);
        r = jb_call(jb, J_CALL_H, JH_FOR_IN_START, R_TAG, JT_OBJ, 1, a);
        if (!jb->g->failed)
            jf_store_reg(jb, in, (uint32_t)v[0], r);
        return;
    case ROP_for_in_next:
        a[0] = jf_load_reg(jb, in, (uint32_t)v[0]);     /* in code entered inside a loop the iterator is in the frame */
        a[1] = jb_ptr(jb, in->fn->b);
        a[2] = jb_num(jb, s->pc);
        r = jb_call(jb, J_CALL_H, JH_FOR_IN_NEXT, R_TAG, JT_ALL, 3, a);
        if (jb->g->failed)
            return;
        k = (int)step_out(jb, 0, JT_BOOL);
        jf_store_reg(jb, in, (uint32_t)v[0] + 1, r);
        jf_store_reg(jb, in, (uint32_t)v[0] + 2, (uint32_t)k);
        return;
    case ROP_init_ctor:
        if (from_entry(in) && (in->fn->flags & JFN_DERIVED)) {
            a[0] = jb_tag(jb, jb_check(jb, J_PROTO, R_OBJ, JT_OBJ, jb_obj(jb, in->callee), JN_NONE, 0, JX_SHAPE));
            a[1] = jb_tag(jb, in->newt);
            r = jb_call(jb, J_CALL_H, JH_CONSTRUCT_PASSED, R_TAG, JT_OBJ, 2, a);
            if (!jb->g->failed)
                jf_store_reg(jb, in, (uint32_t)v[0], r);
            return;
        }
        if (in->xargs == NULL)
            break;
        r = jb_check(jb, J_PROTO, R_OBJ, JT_OBJ, jb_obj(jb, in->callee), JN_NONE, 0, JX_SHAPE);
        memcpy(ia, in->xargs, in->argc * sizeof(ia[0]));
        r = jb_do_call(jb, r, in->newt, ia, (int)in->argc, v[0], 1);
        if (!jb->g->failed && jb->cur != JN_NONE)
            jf_store_reg(jb, in, (uint32_t)v[0], r);
        return;
    case ROP_get_arg_el:
        if (jb->effect || (in->fn->fb[s->pc] & (JF_BOUNDS | JF_TYPE)) || (in->xargs == NULL && !from_entry(in) && jb->run == JN_NONE))
            break;
        arg_element(jb, in, s);
        return;
    case ROP_rest: case ROP_apply_arguments:
        if (from_entry(in)) {
            if (s->op == ROP_apply_arguments)
                apply_inline(jb, in, s);
            else
                rest_param(jb, in, s);
            return;
        }
        if (in->xargs == NULL)
            break;
        if (s->op == ROP_rest)
            rest_inline(jb, in, s);
        else
            apply_inline(jb, in, s);
        return;
    default:
        break;
    }
    if (in->fn->scan->mark[s->pc] & SM_LEAVES) {
        quit_finally(jb, in, s);
        return;
    }
    if (in->bare && s->op != ROP_finally_enter && s->op != ROP_finally_leave) {
        if (jf_bare(s->op))
            bare(jb, in, s, &q);
        else
            jb_fail(jb, "needs the interpreter's frame");
        return;
    }
    if (!in->bare && jb->run == JN_NONE) {
        jb_fail(jb, "needs the interpreter's frame");
        return;
    }
    switch (s->op) {
    case ROP_throw_error:
        r = frame_call(jb, JH_STEP, s->pc, JT_ANY);
        jb_raw(jb, J_RETURN, R_NONE, 0, r, JN_NONE, JN_NONE, 0);        /* not reached: the instruction always throws */
        jb->cur = JN_NONE;
        return;
    case ROP_await:
        go_on(jb, in, s);
        return;
    case ROP_return_async: case ROP_yield: case ROP_yield_star: case ROP_initial_yield:
        jf_hand_over(jb);
        return;
    case ROP_finally_enter: enter_finally(jb, in, s); return;
    case ROP_finally_leave: leave_finally(jb, in, s); return;
    case ROP_iter_value_done:
        iter_result(jb, in, (uint32_t)v[0]);
        return;
    case ROP_iter_next:
        /* one node: the element of an array under a cursor is read in place, everything else is a call */
        r = jb_node(jb, J_ITER, R_TAG, JT_ALL, jb->run, jb->runfr, JN_NONE, (uint32_t)v[0]);
        if (jb->g->failed)
            return;
        jb_call_state(jb, r);
        if (jb->infr_blk == jb->cur)
            jb->infr[v[0] + 2] = jb->infr[v[0] + 3] = JN_NONE;
        jf_store_reg(jb, in, (uint32_t)v[0] + 2, jb_node(jb, J_UNHOLE, R_TAG, JT_ANY, r, JN_NONE, JN_NONE, 0));
        jf_store_reg(jb, in, (uint32_t)v[0] + 3, jb_node(jb, J_TAGCMP, R_BOOL, JT_BOOL, r, JN_NONE, JN_NONE, JJ_TAG_UNINIT));
        return;
    default:
        break;
    }
    sync_reads(jb, in, &q);
    /* the instruction may look at any variable of the frame through a closure; those are in memory already */
    frame_call(jb, JH_STEP, s->pc, JT_ANY);
    for (k = 0; k < q.nw && !jb->g->failed; k++)
        if (q.w[k] < VARB)
            from_frame(jb, in, q.w[k], s->op == ROP_make_closure || s->op == ROP_rest ? JT_OBJ : JT_ALL);
    if (s->op == ROP_make_closure && !jb->g->failed)
        jb_know_fn(jb, in->env[v[0]], (const void *)(uintptr_t)(in->fn->pool[v[1]] & 0xffffffffffffull));
}
#endif /* QJS_JIT */
