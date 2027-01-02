/*
 * JIT for the register VM: from bytecode to graph.
 *
 * One forward walk over the bytecode builds the graph in SSA form. While building it specialises on the shapes, types and callees the
 * snapshot reports, folds constants, drops checks that are already made, inlines callees (quickjs-jit-inline.c) and keeps new objects
 * virtual until something needs them in memory.
 *
 * The rule that keeps exits correct: a node may leave the code only to a point after which nothing observable has happened. A check
 * carries the state before its own instruction, so within one instruction every check comes before the first effect. After an effect that
 * can break an assumption, the next instruction starts with a PATCH node: invalidating the code writes a jump there.
 */
#include "quickjs-jit.h"

#if QJS_JIT
#include <math.h>
#include "quickjs-jit-build.h"

const JJOpInfo jj_ops[J_NOPS] = {
#define X(n, r, rd, wr, f) [J_##n] = { #n, r, rd, wr, f },
    JJ_OPS(X)
#undef X
};

/* ---- pre-scan: blocks, loops, live registers ---- */

/* The number a register, variable or argument of an RW list has in an environment. -1: no such one; -2: `this`. */
static int rw_index(const JJFn *fn, int x)
{
    int k = x;

    if (x >= THISB) {
        return -2;
    } else if (x >= ARGB) {
        k = (int)(fn->nregs + fn->nvars) + x - ARGB;
    } else if (x >= ITERB) {
        k = (int)(fn->nregs + fn->nvars + fn->nargs) + x - ITERB;
    } else if (x >= VARB) {
        k = (int)fn->nregs + x - VARB;
        if (k >= (int)(fn->nregs + fn->nvars))
            return -1;
    }
    return k >= 0 && k < (int)fn->nenv ? k : -1;
}

/*
 * The forms loop variables will need. A variable that starts as an int and becomes a double or any value on the way round needs the wider
 * form from the start; finding that out at the end of the loop means building the graph again. The recorded operand kinds tell it at once
 * in nearly all cases, for the price of a walk over the loop.
 */
enum { LK_INT = 1, LK_DBL = 2, LK_BOOL = 4, LK_ANY = 8, LK_UNSURE = 16 };

static int num_kind(const JJFn *fn, uint32_t pc, int sub)
{
    int fb = fn->fb[pc];

    switch (sub) {
    case REG_BIN_AND: case REG_BIN_OR: case REG_BIN_XOR: case REG_BIN_SHL: case REG_BIN_SAR: return fb & JF_TYPE ? LK_UNSURE : LK_INT;
    case REG_BIN_ADD: case REG_BIN_SUB: case REG_BIN_MUL: case REG_BIN_DIV: case REG_BIN_MOD:
        return fb & JF_NONNUM ? LK_ANY : fb & (JF_FLOAT | JF_OVERFLOW) ? LK_DBL : LK_INT;
    default: return LK_UNSURE;
    }
}

/* The same for two operations in one instruction: the second one, in the low bits of `ops`, makes the result. */
static int pair_kind(const JJFn *fn, uint32_t pc, int ops)
{
    int o = ops & 15;

    return num_kind(fn, pc, o >= 2 && o <= 6 ? REG_BIN_AND : REG_BIN_ADD);
}

static int predict_loops(JGraph *g, JJFn *fn)
{
    JJScan *sc = fn->scan;
    uint32_t total = fn->nenv, k, i, j, p, *stamp, run = 0;
    uint8_t *kind, *lead, *now;

    if (sc->loops.n == 0)
        return 1;
    /* a register is used for one thing after the other: what a move copies is what was written last, when that was in the same block */
    lead = jj_alloc(g->a, sc->nins + 1 + total);
    stamp = jj_alloc(g->a, (total + 1) * sizeof(uint32_t));
    if (lead == NULL || stamp == NULL)
        return 0;
    now = lead + sc->nins + 1;
    for (i = 0; i < sc->nins; i++) {
        if (sc->rw[i].tgt >= 0)
            lead[sc->idx[sc->rw[i].tgt]] = 1;
        if (sc->rw[i].handler >= 0)
            lead[sc->idx[sc->rw[i].handler]] = 1;
        if (!sc->rw[i].fall)
            lead[i + 1] = 1;
    }
    for (k = 0; k < sc->loops.n; k++) {
        JJScanLoop *l = &sc->loops.v[k];
        int pass, changed = 1;

        l->kind = kind = jj_alloc(g->a, total + 1);
        if (kind == NULL)
            return 0;
        for (pass = 0; pass < 8 && changed; pass++) {
            changed = 0;
            for (p = jb_pos(sc, sc->idx[l->header]); p <= jb_pos(sc, sc->idx[l->end]); p++) {
                const JIns *s = &sc->ins[i = jb_ord(sc, p)];
                const JJScanRW *u = &sc->rw[i];
                int t = LK_UNSURE, src = -1;

                if (lead[i] || p == jb_pos(sc, sc->idx[l->header]) || jb_ord(sc, p - 1) + 1 != i)
                    run++;
                if (u->nw == 0)
                    continue;
                if (s->op == ROP_move2) {
                    for (j = 0; j < 4; j += 2) {
                        uint32_t x = (uint32_t)s->v[j];

                        src = s->v[j + 1];
                        t = stamp[src] == run ? now[src] : l->written[src >> 6] >> (src & 63) & 1 ? kind[src] : LK_UNSURE;
                        stamp[x] = run;
                        now[x] = (uint8_t)t;
                        if (t & ~kind[x]) {
                            kind[x] |= (uint8_t)t;
                            changed = 1;
                        }
                    }
                    continue;
                }
                switch (s->op) {
                case ROP_load_i8: case ROP_load_i8_s: case ROP_load_i32: t = LK_INT; break;
                case ROP_load_true: case ROP_load_false: t = LK_BOOL; break;
                case ROP_load_undefined: case ROP_load_null: case ROP_get_field: case ROP_get_field_own: case ROP_get_global:
                case ROP_get_var_ref: case ROP_get_var_ref_check: case ROP_get_local_field: t = LK_ANY; break;
                case ROP_get_element:
                    t = fn->fb[s->pc + 1] == 0 ? LK_ANY : LK_UNSURE;
                    break;
                case ROP_move: case ROP_move_s: case ROP_move_xfer: case ROP_get_local: case ROP_get_local_s0: case ROP_get_local_s1:
                case ROP_get_local_s2: case ROP_get_local_s3: case ROP_put_local: case ROP_put_local_xfer: case ROP_put_local_s0:
                case ROP_put_arg: case ROP_put_arg_xfer: case ROP_get_arg:
                case ROP_put_local_s1: case ROP_put_local_s2: case ROP_put_local_s3: case ROP_put_local_xfer_s0: case ROP_put_local_xfer_s1:
                case ROP_put_local_xfer_s2: case ROP_put_local_xfer_s3:
                    src = u->nr == 1 ? sc->rwx.v[u->at] : -1;
                    /* a register that the loop does not write has the kind of the outside, which nobody knows here */
                    t = src < 0 ? LK_UNSURE : stamp[src] == run ? now[src] : l->written[src >> 6] >> (src & 63) & 1 ? kind[src] : LK_UNSURE;
                    break;
                case ROP_binary: case ROP_binary_loc_reg: case ROP_binary_reg_loc: case ROP_binary_loc_loc: case ROP_binary_imm:
                case ROP_binary_imm_s: case ROP_binary_cpool: t = num_kind(fn, s->pc, s->v[1]); break;
                case ROP_mul: t = num_kind(fn, s->pc, REG_BIN_MUL); break;
                case ROP_add: case ROP_add_imm_s: case ROP_add_imm_self_s: case ROP_add_imm_self_branch: case ROP_add_imm_self_branch_s:
                case ROP_inc: case ROP_inc_branch_lt: case ROP_inc_branch_lt_s: t = num_kind(fn, s->pc, REG_BIN_ADD); break;
                case ROP_sub: case ROP_sub_imm_s: case ROP_sub_imm_self_s: case ROP_dec: t = num_kind(fn, s->pc, REG_BIN_SUB); break;
                case ROP_div: t = num_kind(fn, s->pc, REG_BIN_DIV); break;
                case ROP_mod: t = num_kind(fn, s->pc, REG_BIN_MOD); break;
                case ROP_bitand: case ROP_bitor: case ROP_bitxor: case ROP_shl: case ROP_sar: case ROP_not:
                    t = num_kind(fn, s->pc, REG_BIN_AND); break;
                case ROP_post_inc: case ROP_mul_add: case ROP_add_mul: case ROP_neg: t = num_kind(fn, s->pc, REG_BIN_ADD); break;
                case ROP_post_dec: case ROP_mul_sub: case ROP_sub_mul: t = num_kind(fn, s->pc, REG_BIN_SUB); break;
                case ROP_imm_imm: t = pair_kind(fn, s->pc, s->v[2]); break;
                case ROP_reg_imm: t = pair_kind(fn, s->pc, s->v[3]); break;
                case ROP_shift_bit: t = pair_kind(fn, s->pc, s->v[2]); break;
                case ROP_get_length: t = (fn->fb[s->pc] & (JF_SHAPE | JF_TYPE)) || fn->fb[s->pc + 1] == JJ_LEN_NAME ? LK_UNSURE : LK_INT; break;
                default: break;
                }
                for (j = 0; j < u->nw; j++) {
                    uint32_t x = sc->rwx.v[u->at + u->nr + j];

                    stamp[x] = run;
                    now[x] = (uint8_t)t;
                    if (t & ~kind[x]) {
                        kind[x] |= (uint8_t)t;
                        changed = 1;
                    }
                }
            }
        }
    }
    return 1;
}

/* The number in JJScan.iw of the iterator whose registers start at `w`, or -1. */
static int iter_number(const JJScan *sc, int w)
{
    int k;

    for (k = 0; k < sc->niter; k++)
        if (sc->iw[k] == w)
            return k;
    return -1;
}

const JJClos *jb_clos(const JJFn *fn, int32_t idx)
{
    uint32_t i;

    for (i = 0; i < fn->nclos; i++)
        if (fn->clos[i].pool == (uint32_t)idx)
            return &fn->clos[i];
    return NULL;
}

/* Is it a variable or argument that a closure captures? */
static int captured(const JJFn *fn, int x)
{
    return x >= THISB ? 0 : x >= ARGB ? fn->argcap != NULL && fn->argcap[x - ARGB] : x >= ITERB ? 0 :
           x >= VARB ? fn->varmem != NULL && (uint32_t)(x - VARB) < fn->nvars && fn->varmem[x - VARB] : 0;
}

/*
 * What ins_rw cannot know, because it sees the instruction alone. Assigning to a captured variable needs the cell that is its home by then,
 * so that is a read as well. Making a closure puts the variables it captures into cells. And a for-of keeps its iterator where nothing the
 * function does to the registers can touch it.
 */
#define RW_MORE 120
static int more_rw(const JJFn *fn, const JJScan *sc, const JIns *s, const RW *q, uint16_t *r, uint16_t *w, int *pnr, int *pnw)
{
    int nr = 0, nw = 0, k, it;

    for (k = 0; k < q->nr; k++)
        r[nr++] = (uint16_t)q->r[k];
    for (k = 0; k < q->nw; k++) {
        w[nw++] = (uint16_t)q->w[k];
        if (captured(fn, q->w[k]))
            r[nr++] = (uint16_t)q->w[k];
    }
    if (s->op == ROP_make_closure) {
        const JJClos *c = jb_clos(fn, s->v[1]);

        for (k = 0; c != NULL && k < (int)c->own; k++) {
            if (nr == RW_MORE || nw == RW_MORE)
                return 0;
            r[nr++] = w[nw++] = c->src[k];
        }
    }
    if (s->op == ROP_close_local && nr < RW_MORE && nw < RW_MORE)
        r[nr++] = w[nw++] = (uint16_t)(VARB + s->v[0]);
    /* which of the loops on these registers it is follows from what is open: only the builder knows. The `next` method never changes */
    for (it = 0; it < sc->niter; it++)
        if (s->op == ROP_iter_start ? sc->ipc[it] == s->pc : s->op == ROP_iter_next && sc->iw[it] == s->v[0])
            for (k = 0; k < 3; k++) {
                if (s->op == ROP_iter_next)
                    r[nr++] = (uint16_t)(ITERB + 3 * it + k);
                if (s->op == ROP_iter_start || k != 1)
                    w[nw++] = (uint16_t)(ITERB + 3 * it + k);
            }
    *pnr = nr;
    *pnw = nw;
    return 1;
}

/* Keep what ins_rw says about instruction `i`: the passes below ask for it many times. */
static int keep_rw(JJArena *a, const JJFn *fn, JJScan *sc, uint32_t i, const RW *q)
{
    JJScanRW *u = &sc->rw[i];
    uint16_t r[RW_MORE + 3 * JB_ITERS + 2], w[RW_MORE + 3 * JB_ITERS + 2];
    int k, x, nr, nw;

    if (!more_rw(fn, sc, &sc->ins[i], q, r, w, &nr, &nw))
        return 0;
    u->at = sc->rwx.n;
    u->nr = (uint8_t)nr;
    u->nw = (uint8_t)nw;
    u->ok = 1;
    u->fall = (uint8_t)q->fall;
    u->tgt = q->tgt;
    u->handler = q->handler;
    u->hreg = q->hreg;
    for (k = 0; k <= nr + nw; k++) {
        if (k == nr && (sc->ins[i].op == ROP_get_arg_el || sc->ins[i].op == ROP_apply_arguments)) {
            /* any of the parameters, and the variable for the object that the interpreter makes when it has to have one */
            if (nr + fn->nargs + 1 > 250 || !jj_push(a, &sc->rwx, (uint16_t)(fn->nregs + (uint32_t)sc->ins[i].v[sc->ins[i].op == ROP_get_arg_el ? 1 : 2])))
                return 0;
            for (x = 0; x < (int)fn->nargs; x++)
                if (!jj_push(a, &sc->rwx, (uint16_t)(fn->nregs + fn->nvars + (uint32_t)x)))
                    return 0;
            u->nr = (uint8_t)(nr + (int)fn->nargs + 1);
        }
        if (k == nr + nw)
            break;
        x = rw_index(fn, k < nr ? r[k] : w[k - nr]);
        if (x == -2 && k < nr)
            x = (int)fn->nenv;                  /* `this` */
        if (x < 0 || !jj_push(a, &sc->rwx, (uint16_t)x))
            return 0;
    }
    return 1;
}

/*
 * The order to translate a function's blocks in when its addresses will not do: loops entered in the middle, where their test stands, and
 * code that lies behind the place it goes on at. Every block comes after those that lead to it, back edges aside, and the blocks of a loop
 * follow each other with the header first. 0: there is no such order (or no memory), and the function has no graph.
 */
typedef struct ScanEdges { uint32_t *first, *last, *sat, *succ; uint16_t *of; uint32_t n; } ScanEdges;     /* succ[sat[b] ..]: where block b goes on */

typedef struct ScanEdge { uint32_t from, to; } ScanEdge;
typedef JJ_VEC(ScanEdge) ScanEdgeV;

/* The end of the finally block that begins at `f` goes back to `to`: an edge from each of its ends. */
static int finally_edges(JJArena *a, const JJScan *sc, const ScanEdges *e, uint32_t f, uint32_t to, ScanEdgeV *v)
{
    uint8_t *seen = jj_alloc(a, e->n + 1);
    uint32_t *todo = jj_alloc_raw(a, e->n * 4 + 4), sp = 0, k, t[2];

    if (seen == NULL || todo == NULL)
        return 0;
    todo[sp++] = f;
    seen[f] = 1;
    while (sp != 0) {
        uint32_t b = todo[--sp], l = e->last[b];
        const JJScanRW *u = &sc->rw[l];

        if (sc->ins[l].op == ROP_finally_leave) {
            ScanEdge x = { b, to };

            if (!jj_push(a, v, x))
                return 0;
            continue;
        }
        if (sc->mark[sc->ins[l].pc] & SM_LEAVES)
            continue;                   /* does not come back from here on */
        /* a finally block entered in there has ends of its own */
        t[0] = u->ok && u->tgt >= 0 && sc->ins[l].op != ROP_finally_enter ? e->of[sc->idx[u->tgt]] : JN_NONE;
        t[1] = u->ok && u->fall && l + 1 < sc->nins ? e->of[l + 1] : JN_NONE;
        for (k = 0; k < 2; k++)
            if (t[k] != JN_NONE && !seen[t[k]]) {
                seen[t[k]] = 1;
                todo[sp++] = t[k];
            }
    }
    return 1;
}

/*
 * Marks the instructions that leave a finally block for good. The control records before an instruction are the same however it is reached, so one
 * visit of each is enough. A state holds two bits per record, the newest lowest, under a leading one.
 */
static int find_leaves(JJArena *a, JJScan *sc)
{
    enum { K_CATCH = 1, K_GOSUB, K_ITER };
    uint64_t *st = jj_alloc(a, (size_t)(sc->nins + 1) * 8);
    uint32_t *todo = jj_alloc_raw(a, (size_t)sc->nins * 4 + 4), sp = 0, k;

    if (st == NULL || todo == NULL)
        return 0;
    st[0] = 1;
    todo[sp++] = 0;
    while (sp != 0) {
        uint32_t i = todo[--sp], to[3];
        uint64_t s = st[i], next = s, at[3];
        const JJScanRW *u = &sc->rw[i];

        if (s >> 61)
            return 0;
        switch (sc->ins[i].op) {
        case ROP_catch_enter: next = s << 2 | K_CATCH; break;
        case ROP_iter_start: case ROP_for_await_of_start: next = s << 2 | K_ITER; break;
        case ROP_sentinel_drop:
            if ((s & 3) == K_GOSUB && s > 1 && i + 1 < sc->nins) {
                sc->mark[sc->ins[i].pc] |= SM_LEAVES;
                sc->mark[sc->ins[i + 1].pc] |= SM_START;
            }
            next = s > 1 ? s >> 2 : 1;
            break;
        case ROP_nip_catch: next = s > 1 ? s >> 2 : 1; break;
        case ROP_iter_close:
            /* the newest one of a loop, which need not be the newest of all */
            for (k = 0; s >> k > 1 && (s >> k & 3) != K_ITER; k += 2)
                ;
            if (s >> k > 1)
                next = s >> (k + 2) << k | (s & (((uint64_t)1 << k) - 1));
            break;
        default: break;
        }
        to[0] = u->fall && i + 1 < sc->nins ? i + 1 : JN_NONE;
        at[0] = next;
        to[1] = u->ok && u->tgt >= 0 ? sc->idx[u->tgt] : JN_NONE;
        at[1] = sc->ins[i].op == ROP_finally_enter ? s << 2 | K_GOSUB : next;
        to[2] = u->ok && u->handler >= 0 ? sc->idx[u->handler] : JN_NONE;
        at[2] = s;
        for (k = 0; k < 3; k++)
            if (to[k] != JN_NONE && st[to[k]] == 0) {
                st[to[k]] = at[k];
                todo[sp++] = to[k];
            }
    }
    return 1;
}

static int scan_blocks(JJArena *a, const JJScan *sc, ScanEdges *e)
{
    ScanEdgeV back;
    uint32_t i, k, b = 0, n = sc->nins;

    e->of = jj_alloc_raw(a, n * sizeof(uint16_t) + 2);
    e->first = jj_alloc_raw(a, n * sizeof(uint32_t) + 4);
    e->last = jj_alloc_raw(a, n * sizeof(uint32_t) + 4);
    if (e->of == NULL || e->first == NULL || e->last == NULL)
        return 0;
    for (i = 0; i < n; i++) {
        const JJScanRW *p = i != 0 ? &sc->rw[i - 1] : NULL;

        if (p == NULL || (sc->mark[sc->ins[i].pc] & SM_START) || !p->ok || !p->fall || p->tgt >= 0 || p->handler >= 0 ||
            sc->ins[i - 1].op == ROP_finally_enter)
            e->first[b++] = i;
        e->of[i] = (uint16_t)(b - 1);
        e->last[b - 1] = i;
    }
    e->n = b;
    if (b > JJ_MAX_BLOCKS)
        return 0;
    memset(&back, 0, sizeof(back));
    for (i = 0; i < b; i++) {
        uint32_t l = e->last[i];

        if (sc->ins[l].op == ROP_finally_enter && l + 1 < n &&
            !finally_edges(a, sc, e, e->of[sc->idx[(uint32_t)sc->ins[l].v[1]]], e->of[l + 1], &back))
            return 0;
    }
    e->sat = jj_alloc_raw(a, (b + 1) * sizeof(uint32_t));
    e->succ = jj_alloc_raw(a, (3 * b + back.n) * sizeof(uint32_t) + 4);
    if (e->sat == NULL || e->succ == NULL)
        return 0;
    for (i = 0, k = 0; i < b; i++) {
        uint32_t l = e->last[i], j;
        const JJScanRW *u = &sc->rw[l];

        e->sat[i] = k;
        /* the one visited last comes first: what the block falls into */
        if (u->ok && u->handler >= 0)
            e->succ[k++] = e->of[sc->idx[u->handler]];
        if (u->ok && u->tgt >= 0)
            e->succ[k++] = e->of[sc->idx[u->tgt]];
        if (u->ok && u->fall && l + 1 < n)
            e->succ[k++] = e->of[l + 1];
        if (sc->ins[l].op == ROP_finally_leave)
            for (j = 0; j < back.n; j++)
                if (back.v[j].from == i)
                    e->succ[k++] = back.v[j].to;
    }
    e->sat[b] = k;
    return 1;
}

static int order_blocks(JJArena *a, JJScan *sc)
{
    ScanEdges e;
    uint32_t i, k, n, b, nr, words, *rpo, *num, *idom, *stack, *pat, *pre, *tmp, sp = 0, at = 0;
    uint32_t *next;
    uint64_t *body;
    int changed = 1;

    if (!scan_blocks(a, sc, &e))
        return 0;
    n = e.n;
    words = (n + 63) / 64;
    rpo = jj_alloc_raw(a, n * 4 + 4);
    num = jj_alloc_raw(a, n * 4 + 4);
    idom = jj_alloc_raw(a, n * 4 + 4);
    stack = jj_alloc_raw(a, n * 4 + 4);
    pat = jj_alloc(a, (n + 2) * 4);
    pre = jj_alloc_raw(a, e.sat[n] * 4 + 4);
    tmp = jj_alloc_raw(a, n * 4 + 4);
    next = jj_alloc(a, n * 4 + 4);
    body = jj_alloc_raw(a, words * 8 + 8);
    /* with the rest of the scan, which outlives a compile: what is taken from the arena's other end does not */
    sc->ord = jj_alloc(a, sc->nins * sizeof(uint16_t) + 2);
    sc->pos = jj_alloc(a, sc->nins * sizeof(uint16_t) + 2);
    if (a->oom)
        return 0;
    memset(num, 0xff, n * 4);
    /* depth first from the entry; a block is put down when everything behind it was */
    nr = n;
    stack[sp++] = 0;
    num[0] = 0;
    while (sp != 0) {
        b = stack[sp - 1];
        if (e.sat[b] + next[b] == e.sat[b + 1]) {
            rpo[--nr] = b;
            sp--;
            continue;
        }
        k = e.succ[e.sat[b] + next[b]++];
        if (num[k] == JN_NONE) {
            num[k] = 0;
            stack[sp++] = k;
        }
    }
    memmove(rpo, rpo + nr, (n - nr) * 4);
    nr = n - nr;
    memset(num, 0xff, n * 4);
    for (i = 0; i < nr; i++)
        num[rpo[i]] = i;
    /* what leads to each, by number */
    for (i = 0; i < nr; i++)
        for (k = e.sat[rpo[i]]; k < e.sat[rpo[i] + 1]; k++)
            pat[num[e.succ[k]] + 1]++;
    for (i = 0; i < nr; i++)
        pat[i + 1] += pat[i];
    for (i = 0; i < nr; i++)
        stack[i] = pat[i];
    for (i = 0; i < nr; i++)
        for (k = e.sat[rpo[i]]; k < e.sat[rpo[i] + 1]; k++)
            pre[stack[num[e.succ[k]]]++] = i;
    memset(idom, 0xff, nr * 4);
    idom[0] = 0;
    while (changed) {
        changed = 0;
        for (i = 1; i < nr; i++) {
            uint32_t d = JN_NONE;

            for (k = pat[i]; k < pat[i + 1]; k++) {
                uint32_t p = pre[k];

                if (idom[p] == JN_NONE)
                    continue;
                if (d == JN_NONE) {
                    d = p;
                    continue;
                }
                while (d != p) {
                    while (d > p)
                        d = idom[d];
                    while (p > d)
                        p = idom[p];
                }
            }
            if (d != idom[i]) {
                idom[i] = d;
                changed = 1;
            }
        }
    }
    /* loops, outer ones first: their blocks are moved together. rpo stays in the numbers' order, stack is the order being made */
    for (i = 0; i < nr; i++)
        stack[i] = i;
    sc->loops.n = 0;
    for (i = 0; i < nr; i++) {
        uint32_t s = 0, in = 0, out = 0, m = 0, j, p;
        JJScanLoop nl;

        memset(body, 0, words * 8);
        for (k = pat[i]; k < pat[i + 1]; k++) {
            if (pre[k] < i)
                continue;
            for (p = pre[k]; p > i; p = idom[p])
                ;
            if (p != i)
                return 0;               /* entered in more than one place */
            if (m == 0) {
                m = 1;
                body[i >> 6] |= (uint64_t)1 << (i & 63);
            }
            if (!(body[pre[k] >> 6] >> (pre[k] & 63) & 1)) {
                body[pre[k] >> 6] |= (uint64_t)1 << (pre[k] & 63);
                tmp[s++] = pre[k];
            }
        }
        if (m == 0)
            continue;
        while (s != 0) {
            p = tmp[--s];
            for (k = pat[p]; k < pat[p + 1]; k++)
                if (!(body[pre[k] >> 6] >> (pre[k] & 63) & 1)) {
                    body[pre[k] >> 6] |= (uint64_t)1 << (pre[k] & 63);
                    tmp[s++] = pre[k];
                }
        }
        for (j = 0; stack[j] != i; j++)
            ;
        for (k = in = j; k < nr; k++) {
            if (body[stack[k] >> 6] >> (stack[k] & 63) & 1)
                stack[in++] = stack[k];
            else
                tmp[out++] = stack[k];
        }
        memcpy(&stack[in], tmp, out * 4);
        memset(&nl, 0, sizeof(nl));
        nl.header = sc->ins[e.first[rpo[i]]].pc;
        nl.end = sc->ins[e.last[rpo[stack[in - 1]]]].pc;
        if (!jj_push(a, &sc->loops, nl))
            return 0;
        /* an inner loop moves blocks to its front, so the last one is known when all are done */
        num[rpo[i]] = in - 1;
    }
    for (i = 0; i < sc->loops.n; i++) {
        b = e.of[sc->idx[sc->loops.v[i].header]];
        sc->loops.v[i].end = sc->ins[e.last[rpo[stack[num[b]]]]].pc;
    }
    /* what nothing leads to comes last */
    for (i = 0; i < nr; i++)
        for (k = e.first[rpo[stack[i]]]; k <= e.last[rpo[stack[i]]]; k++)
            sc->ord[at++] = (uint16_t)k;
    for (b = 0; b < n; b++)
        if (next[b] == 0)
            for (k = e.first[b]; k <= e.last[b]; k++)
                sc->ord[at++] = (uint16_t)k;
    for (i = 0; i < sc->nins; i++)
        sc->pos[sc->ord[i]] = (uint16_t)i;
    for (i = 0; i < sc->nins; i++)
        sc->mark[sc->ins[i].pc] &= (uint8_t)~SM_HEADER;
    for (i = 0; i < n; i++)
        sc->mark[sc->ins[e.first[i]].pc] |= SM_START;
    for (i = 0; i < sc->loops.n; i++)
        sc->mark[sc->loops.v[i].header] |= SM_HEADER;
    return 1;
}

/* A `yield*` found its operand finished, with the result object in register `res`, and goes on at instruction `i`. Follow the copies and jumps
   there up to the instruction that takes the value out: where the code goes on behind that, with the value's register in *reg, or 0. env: what
   the registers hold, changed on the way; JN_NONE stands for the result object. */
static uint32_t star_value(const JJLayout *lay, const JJScan *sc, uint32_t i, uint32_t *env, uint32_t undef, int32_t *reg)
{
    int k;

    for (k = 0; k < 24 && i < sc->nins; k++) {
        const JIns *q = &sc->ins[i++];

        switch (q->op) {
        case ROP_move: case ROP_move_s: case ROP_move_xfer:
            env[q->v[0]] = env[q->v[1]];
            continue;
        case ROP_move2:
            env[q->v[0]] = env[q->v[1]];
            env[q->v[2]] = env[q->v[3]];
            continue;
        case ROP_load_undefined:
            env[q->v[0]] = undef;
            continue;
        case ROP_branch: case ROP_branch_s:
            i = sc->idx[q->v[0]];
            continue;
        case ROP_get_field: case ROP_get_field_own:
            if (env[q->v[1]] != JN_NONE || (uint32_t)q->v[2] != lay->atom_value)
                return 0;
            *reg = q->v[0];
            env[q->v[0]] = undef;
            return i < sc->nins ? sc->ins[i].pc : 0;
        default:
            return 0;
        }
    }
    return 0;
}

/* The place star_value finds for the `next` call at instruction `i` is one code can go on at. 0: no memory. */
static int star_mark(JJArena *a, const JJLayout *lay, const JJFn *fn, JJScan *sc, uint32_t i)
{
    uint32_t *env = jj_alloc(a, fn->nregs * sizeof(uint32_t) + 4), k, pc;
    int32_t res = sc->ins[i].v[3], done = -1, reg;

    if (env == NULL)
        return 0;
    for (k = 0, i++; k < 8 && i < sc->nins; k++, i++) {
        const JIns *q = &sc->ins[i];

        if ((q->op == ROP_move || q->op == ROP_move_s || q->op == ROP_move_xfer) && q->v[1] == res) {
            res = q->v[0];
        } else if ((q->op == ROP_get_field || q->op == ROP_get_field_own || q->op == ROP_get_field2 || q->op == ROP_get_field2_own) &&
                   q->v[1] == res && (uint32_t)q->v[2] == lay->atom_done) {
            done = q->v[0];
        } else if (q->op == ROP_branch_if && q->v[0] == done) {
            env[res] = JN_NONE;
            pc = star_value(lay, sc, sc->idx[q->v[1]], env, 0, &reg);
            if (pc != 0)
                sc->mark[pc] |= SM_START;
            break;
        }
    }
    return 1;
}

/* The first of the parameters that an instruction reads out of the frame, all after it included; -1 when it reads none that way. */
static int args_read_from(const JIns *s)
{
    switch (s->op) {
    case ROP_rest: return s->v[1];
    case ROP_special_object: return s->v[1] == JJ_ARGUMENTS || s->v[1] == JJ_MAPPED_ARGUMENTS || s->v[1] == JJ_OWN_ARGUMENTS ? 0 : -1;
    case ROP_apply_arguments: case ROP_get_arg_el: return 0;
    default: return -1;
    }
}

/* The live registers before each instruction, `w` words for each. One pass from the end is enough when nothing goes back, else passes until nothing
   changes: two for a function without nested loops. 0: they did not settle. */
static inline __attribute__((always_inline)) int live_regs(const JJFn *fn, JJScan *sc, uint32_t w)
{
    uint32_t n = sc->nins, i, j, t, top = n, back = 0;
    int changed = 1, once = sc->hlive == NULL, pass, k;

    for (i = 0; once && i < n; i++) {
        once = sc->ins[i].op != ROP_finally_leave;
        if (sc->rw[i].ok && sc->rw[i].tgt >= 0 && (uint32_t)sc->rw[i].tgt <= sc->ins[i].pc)
            back = i + 1;
    }
    for (pass = 0; changed && pass < (sc->ord != NULL ? 64 : 2 + 2 * JJ_MAX_LOOP_DEPTH); pass++) {
        changed = 0;
        for (i = top; i-- > 0;) {
            const JJScanRW *u = &sc->rw[i];
            const uint16_t *x = sc->rwx.v != NULL ? sc->rwx.v + u->at : NULL;
            uint64_t *cur = &sc->live[i * w], tmp[64], diff = 0;

            for (j = 0; j < w; j++)
                tmp[j] = u->ok && u->fall && i + 1 < n ? cur[w + j] : 0;
            if (!u->ok) {
                /* never executed by optimized code, but an exit in front of it must keep everything */
                for (j = 0; j <= fn->nenv; j++)
                    tmp[j >> 6] |= (uint64_t)1 << (j & 63);
            } else {
                if (u->tgt >= 0)
                    for (j = 0; j < w; j++)
                        tmp[j] |= sc->live[sc->idx[u->tgt] * w + j];
                if (sc->ins[i].op == ROP_finally_leave)
                    /* it goes back to any place that enters a finally block */
                    for (t = 0; t < n; t++)
                        if (sc->ins[t].op == ROP_finally_enter && t + 1 < n)
                            for (j = 0; j < w; j++)
                                tmp[j] |= sc->live[(t + 1) * w + j];
                for (k = u->nr; k < u->nr + u->nw; k++)
                    tmp[x[k] >> 6] &= ~((uint64_t)1 << (x[k] & 63));
                if (u->handler >= 0)
                    for (j = 0; j < w; j++) {
                        uint64_t h = sc->live[sc->idx[u->handler] * w + j];

                        if ((uint32_t)u->hreg >> 6 == j)
                            h &= ~((uint64_t)1 << (u->hreg & 63));
                        if (h & ~sc->hlive[j]) {
                            sc->hlive[j] |= h;
                            changed = 1;
                        }
                    }
                /* any instruction may throw, and which handler is open is not followed */
                if (sc->hlive != NULL)
                    for (j = 0; j < w; j++)
                        tmp[j] |= sc->hlive[j];
                for (k = 0; k < u->nr; k++)
                    tmp[x[k] >> 6] |= (uint64_t)1 << (x[k] & 63);
                /* these read parameters without naming them */
                if (fn->argmem && (k = args_read_from(&sc->ins[i])) >= 0)
                    for (j = fn->nregs + fn->nvars + (uint32_t)k; j < fn->nregs + fn->nvars + fn->nargs; j++)
                        tmp[j >> 6] |= (uint64_t)1 << (j & 63);
            }
            for (j = 0; j < w; j++) {
                diff |= tmp[j] ^ cur[j];
                cur[j] = tmp[j];
            }
            changed |= diff != 0;
        }
        if (once) {
            top = back;             /* what lies behind the last jump back does not change any more */
            if (top == 0)
                changed = 0;
        }
    }
    return !changed;
}

JJScan *jb_scan(JGraph *g, JJFn *fn)
{
    JJArena *a = g->a;
    JJScan *sc;
    JIns s;
    RW q;
    const JJScanRW *u;
    uint32_t pc, i, n = 0, w, *jump, njump = 0;
    int k, root = fn == &g->in->fns[0] && g->in->osr_pc != JJ_NO_OSR;     /* it runs on a frame */

    if (fn->scan != NULL)
        return fn->scan;
    sc = jj_alloc(a, sizeof(*sc));
    if (sc == NULL)
        return NULL;
    sc->bare = 1;
    sc->idx = jj_alloc(a, (fn->len + 1) * sizeof(uint16_t));          /* a scan may outlive the compile: nothing of it is jj_alloc_raw memory */
    sc->mark = jj_alloc(a, fn->len + 1);
    for (pc = 0; pc < fn->len; pc += g->lay->opsize[fn->code[pc]], n++) {
        switch (fn->code[pc]) {
        case ROP_special_object: case ROP_get_arg_el: case ROP_make_closure: case ROP_iter_start:
            if (jj_decode(g->lay, fn->code, fn->len, pc, &s) < 0)
                return NULL;
            jj_args_kind(&s, fn->nargs);
            break;
        default:
            if (g->lay->opsize[fn->code[pc]] == 0 || pc + g->lay->opsize[fn->code[pc]] > fn->len)
                return NULL;
            break;
        }
        switch (fn->code[pc]) {
        case ROP_put_arg: case ROP_put_arg_xfer: fn->argset = 1; break;
        case ROP_special_object:
            if (s.v[1] == JJ_MAPPED_ARGUMENTS) {
                /* its elements are the parameters: a store to one changes the other */
                uint8_t *m = jj_alloc(a, fn->nargs);

                if (m == NULL)
                    return NULL;
                memset(m, 1, fn->nargs);
                fn->argcap = m;
            }
            /* fall through */
        case ROP_get_arg_el:
            sc->argout |= (fn->fb[pc] & (JF_BOUNDS | JF_TYPE)) != 0;
            /* fall through */
        case ROP_apply_arguments: case ROP_rest: fn->argmem = 1; break;
        case ROP_make_closure: sc->bare &= jb_clos(fn, s.v[1]) != NULL; break;
        case ROP_iter_start:
            if (root)
                break;
            if (sc->niter < JB_ITERS) {
                sc->ipc[sc->niter] = s.pc;
                sc->iw[sc->niter++] = (uint16_t)s.v[0];
            } else {
                sc->bare = 0;
            }
            break;
        }
    }
    fn->nenv = fn->nregs + fn->nvars + fn->nargs + 3u * sc->niter;
    sc->nins = n;
    sc->ins = jj_alloc(a, n * sizeof(JIns));
    sc->rw = jj_alloc(a, n * sizeof(JJScanRW));
    jump = jj_alloc_raw(a, n * 2 * sizeof(uint32_t) + 8);
    sc->words = w = (fn->nenv + 1 + 63) / 64;       /* one more bit for `this` */
    sc->live = jj_alloc(a, (size_t)(n + 1) * w * 8);
    if (a->oom)
        return NULL;
    memset(sc->idx, 0xff, (fn->len + 1) * sizeof(uint16_t));
    if (n > 8 && !jj_grow(a, &sc->rwx, sizeof(sc->rwx.v[0]), 3 * n))
        return NULL;
    for (pc = 0, i = 0; pc < fn->len; pc = sc->ins[i++].next) {
        JIns *t = &sc->ins[i];

        jj_decode(g->lay, fn->code, fn->len, pc, t);
        jj_args_kind(t, fn->nargs);
        sc->idx[pc] = (uint16_t)i;
        if (t->op == ROP_return || t->op == ROP_return_undefined || t->op == ROP_return_async || t->op == ROP_tail_call || t->op == ROP_tail_call_method)
            sc->nret++;
        if (!jj_rw(t, &q)) {
            sc->mark[pc] |= SM_UNSUP;
            sc->unsup = 1;
            sc->steps = 1;
            sc->bare = 0;
            continue;
        }
        if (!keep_rw(a, fn, sc, i, &q))
            return NULL;
        sc->steps |= (uint8_t)(q.step == 1);
        sc->argsteps |= (uint8_t)(q.step == 2);
        if (q.step == 1 && !jf_bare(t->op))
            sc->bare = 0;
        if (q.step == 3)
            sc->steps = 1;              /* an inlined function has it at hand, the compiled one asks its frame */
        if (t->op == ROP_iter_next && iter_number(sc, t->v[0]) < 0)
            sc->bare = 0;
        if (t->op == ROP_apply_arguments && (g->lay->fn_apply == NULL || (fn->fb != NULL && (fn->fb[pc] & JF_SHAPE))))
            sc->steps = 1, sc->bare = 0;        /* something else than the builtin `apply` was called: the frame runs it */
        if (!root) {
            /* it only ever runs built into another function, whose environment holds its iterators */
        } else if (t->op == ROP_iter_start || t->op == ROP_iter_next || t->op == ROP_for_in_start || t->op == ROP_for_in_next) {
            if (sc->regmem == NULL)
                sc->regmem = jj_alloc(a, fn->nregs + 2);
            if (sc->regmem == NULL || (uint32_t)t->v[0] >= fn->nregs)
                return NULL;
            sc->regmem[t->v[0]] = 1;
            if (t->op == ROP_iter_start || t->op == ROP_iter_next)
                sc->regmem[t->v[0] + 1] = 1;
        }
        if (q.handler >= 0) {
            if ((uint32_t)q.handler >= fn->len)
                return NULL;
            sc->mark[q.handler] |= SM_START;
            if (sc->hlive == NULL)
                sc->hlive = jj_alloc(a, w * 8);
        }
        if (q.tgt >= 0) {
            jump[2 * njump] = pc;
            jump[2 * njump++ + 1] = (uint32_t)q.tgt;
            sc->branches = 1;
            if ((uint32_t)q.tgt >= fn->len)
                return NULL;
            sc->mark[q.tgt] |= SM_START;
            if ((uint32_t)q.tgt <= pc)
                sc->mark[q.tgt] |= SM_HEADER;
            if (q.fall)
                sc->mark[t->next] |= SM_START;
        }
    }
    for (i = 0; i < n && sc->ins[i].op != ROP_finally_enter; i++)
        ;
    if (i < n && !find_leaves(a, sc))
        return NULL;
    for (i = 0; root && i < n; i++)
        if (sc->ins[i].op == ROP_iterator_next && !star_mark(a, g->lay, fn, sc, i))
            return NULL;
    /* loops: one per header, ending at its last back edge */
    for (i = 0; i < n; i++) {
        JJScanLoop *l;

        u = &sc->rw[i];
        if (!u->ok || u->tgt < 0 || (uint32_t)u->tgt > sc->ins[i].pc)
            continue;
        for (k = 0; k < (int)sc->loops.n; k++)
            if (sc->loops.v[k].header == (uint32_t)u->tgt)
                break;
        if (k == (int)sc->loops.n) {
            JJScanLoop nl;

            memset(&nl, 0, sizeof(nl));
            nl.header = (uint32_t)u->tgt;
            if (!jj_push(a, &sc->loops, nl))
                return NULL;
        }
        l = &sc->loops.v[k];
        l->end = sc->ins[i].pc;
    }
    for (k = 0; k < (int)sc->loops.n; k++) {
        JJScanLoop *l = &sc->loops.v[k];
        int j;

        for (i = 0; i < njump; i++)
            /* a jump into the middle: the graph has no place for it */
            if (jump[2 * i + 1] > l->header && jump[2 * i + 1] <= l->end && (jump[2 * i] < l->header || jump[2 * i] > l->end))
                sc->irreducible = 1;
        for (j = 0; j < (int)sc->loops.n; j++) {
            JJScanLoop *o = &sc->loops.v[j];

            if (o != l && o->header > l->header && o->header <= l->end && o->end > l->end)
                sc->irreducible = 1;        /* overlapping */
        }
        /* a finally block that is entered in the loop belongs to it */
        for (i = 0; i < n && sc->ins[i].pc <= l->end; i++)
            if (sc->ins[i].op == ROP_finally_enter && sc->ins[i].pc > l->header &&
                ((uint32_t)sc->ins[i].v[1] < l->header || (uint32_t)sc->ins[i].v[1] > l->end))
                sc->irreducible = 1;
    }
    if (sc->irreducible && !sc->unsup && n < 0xffff)
        sc->irreducible = !order_blocks(a, sc);
    if (a->oom)
        return NULL;
    for (k = 0; k < (int)sc->loops.n; k++) {
        JJScanLoop *l = &sc->loops.v[k];

        l->written = jj_alloc(a, w * 8);
        if (l->written == NULL)
            return NULL;
        for (i = jb_pos(sc, sc->idx[l->header]); i <= jb_pos(sc, sc->idx[l->end]); i++) {
            uint32_t j;

            u = &sc->rw[jb_ord(sc, i)];
            for (j = 0; j < u->nw; j++) {
                uint32_t x = sc->rwx.v[u->at + u->nr + j];

                l->written[x >> 6] |= (uint64_t)1 << (x & 63);
            }
        }
    }
    if (w > 64 || !(w == 1 ? live_regs(fn, sc, 1) : w == 2 ? live_regs(fn, sc, 2) : live_regs(fn, sc, w)))
        return NULL;
    if (a->oom)
        return NULL;
    /* an exit anywhere in the loop hands the iterator to the interpreter, and which loops are open is not followed here */
    for (i = 0; i <= n && sc->niter != 0; i++) {
        uint32_t x;

        for (x = fn->nenv - 3u * sc->niter; x < fn->nenv; x++)
            sc->live[i * w + (x >> 6)] |= (uint64_t)1 << (x & 63);
    }
    fn->scan = sc;
    if (!predict_loops(g, fn))
        return NULL;
    if (sc->regmem != NULL)
        /* what stays in the frame is in no snapshot, no PHI and no merge */
        for (i = 0; i < fn->nregs; i++) {
            uint64_t m = ~((uint64_t)1 << (i & 63));
            uint32_t j;

            if (!sc->regmem[i])
                continue;
            for (j = 0; j <= n; j++)
                sc->live[j * w + (i >> 6)] &= m;
            for (j = 0; j < sc->loops.n; j++)
                sc->loops.v[j].written[i >> 6] &= m;
            if (sc->hlive != NULL)
                sc->hlive[i >> 6] &= m;
        }
    fn->scan = sc;
    return sc;
}

/*
 * Where the variables and arguments that closures capture may live in a cell. Before the closure is made they are plain values; behind it
 * the closure and the function share the cell, until the scope of the variable ends (close_local). Where two paths meet and only one of them
 * made the closure, the other one makes the cell on its way there, so what this says is what is so.
 */
int jb_cap_scan(JGraph *g, JJFn *fn)
{
    JJScan *sc = fn->scan;
    uint32_t w = sc->words, n = sc->nins, i, j, t;
    uint64_t tmp[64], *cap;
    int changed = 1, pass;

    if (sc->cap != NULL || (fn->varmem == NULL && fn->argcap == NULL))
        return !sc->capbad;
    cap = jj_alloc(g->a, (size_t)(n + 1) * w * 8);
    if (cap == NULL)
        return 0;
    for (pass = 0; changed && pass < (sc->ord != NULL ? 64 : 4 + 2 * JJ_MAX_LOOP_DEPTH); pass++) {
        changed = 0;
        for (i = 0; i < n; i++) {
            const JJScanRW *u = &sc->rw[i];
            const JIns *s = &sc->ins[i];
#define CAP_TO(k) do { for (j = 0; j < w; j++) if (tmp[j] & ~cap[(k) * w + j]) { cap[(k) * w + j] |= tmp[j]; changed = 1; } } while (0)

            memcpy(tmp, &cap[i * w], w * 8);
            if (s->op == ROP_make_closure) {
                const JJClos *c = jb_clos(fn, s->v[1]);

                for (j = 0; c != NULL && j < c->own; j++) {
                    t = (uint32_t)rw_index(fn, c->src[j]);
                    tmp[t >> 6] |= (uint64_t)1 << (t & 63);
                }
            } else if (s->op == ROP_close_local) {
                t = (uint32_t)rw_index(fn, VARB + s->v[0]);
                tmp[t >> 6] &= ~((uint64_t)1 << (t & 63));
            } else if (s->op == ROP_finally_leave) {
                for (t = 0; t + 1 < n; t++)
                    if (sc->ins[t].op == ROP_finally_enter)
                        CAP_TO(t + 1);
                continue;
            }
            if (u->fall && s->op != ROP_finally_enter)
                CAP_TO(i + 1);
            if (u->tgt >= 0)
                CAP_TO(sc->idx[u->tgt]);
#undef CAP_TO
        }
    }
    sc->cap = cap;
    sc->capbad = changed != 0;
    return !changed;
}

/* ---- blocks and nodes ---- */

int jb_fail(JB *jb, const char *why)
{
    if (!jb->g->failed) {
        jb->g->failed = 1;
        jb->g->why = why;
    }
    return 0;
}

uint32_t jb_block(JB *jb)
{
    JGraph *g = jb->g;
    JBlock b;

    memset(&b, 0, sizeof(b));
    b.first = b.last = b.succ[0] = b.succ[1] = b.idom = JN_NONE;
    if (g->b.n >= JJ_MAX_BLOCKS || !jj_push(g->a, &g->b, b) || !jj_push(g->a, &g->order, g->b.n - 1)) {
        jb_fail(jb, "too many blocks");
        return 0;
    }
    g->b.v[g->b.n - 1].loop = (uint16_t)jb->loop;
    g->b.v[g->b.n - 1].depth = (uint16_t)(jb->loop ? jb->depth : 0);
    return g->b.n - 1;
}

/* Put block `b` last in the emission order. Only for a block without a terminator: everything it can reach comes later. */
static void block_to_end(JB *jb, uint32_t b)
{
    uint32_t *v = jb->g->order.v, n = jb->g->order.n, i;

    for (i = n; i-- > 0;)
        if (v[i] == b) {
            memmove(&v[i], &v[i + 1], (n - i - 1) * sizeof(*v));
            v[n - 1] = b;
            return;
        }
}

static inline int dominates(JB *jb, uint32_t a, uint32_t b) { return a == b || a == 0 || jj_dominates(jb->g, a, b); }

/* A block is made after the one that dominates it, so the larger number is never the common one. */
static uint32_t common_dom(JB *jb, uint32_t a, uint32_t b)
{
    while (a != b) {
        if (a == JN_NONE || b == JN_NONE)
            return JN_NONE;
        if (a > b)
            a = jb->g->b.v[a].idom;
        else
            b = jb->g->b.v[b].idom;
    }
    return a;
}

/* An operand: a virtual object is allocated for it. */
static uint32_t in_memory(JB *jb, uint32_t n) { return n != JN_NONE && jj_at(jb->g, n)->op == J_VOBJ ? jb_materialise(jb, n) : n; }

uint32_t jb_raw(JB *jb, int op, int rep, int type, uint32_t a, uint32_t b, uint32_t c, uint32_t aux)
{
    JGraph *g = jb->g;
    JNode n;
    JBlock *bl;
    uint32_t id = g->n.n;

    if (id >= JJ_MAX_NODES || g->failed || jb->cur == JN_NONE) {
        jb_fail(jb, "too many nodes");
        return 0;
    }
    if (op == J_EXIT && jb->dead)
        return id - 1;
    if (!(jj_ops[op].flags & OF_POOL) && (a != JN_NONE && jj_at(g, a)->op == J_VOBJ || b != JN_NONE && jj_at(g, b)->op == J_VOBJ ||
                                          c != JN_NONE && jj_at(g, c)->op == J_VOBJ)) {
        a = in_memory(jb, a);
        b = in_memory(jb, b);
        c = in_memory(jb, c);
        if (g->failed)
            return 0;
        id = g->n.n;
    }
    memset(&n, 0, sizeof(n));
    n.op = (uint16_t)op;
    n.rep = (uint8_t)rep;
    n.type = (uint16_t)type;
    n.block = (uint16_t)jb->cur;
    g->b.v[jb->cur].small = jb->small;
    n.in[0] = a; n.in[1] = b; n.in[2] = c;
    n.aux = aux;
    n.next = n.snap = JN_NONE;
    if (!jj_push(g->a, &g->n, n)) {
        jb_fail(jb, "memory");
        return 0;
    }
    g->reason[id] = 0;
    if (op == J_IADD || op == J_ISUB)
        g->feats |= GF_SUM;
    else if (op == J_IMUL)
        g->feats |= GF_MUL;
    else if (op == J_STORE_TA || op == J_DV_ST)
        g->feats |= GF_BITOP;
    else if (op >= J_IAND && op <= J_ISHR)
        g->feats |= op == J_ISHL ? GF_BITOP | GF_ROT : GF_BITOP;
    else if (op == J_F64_WRAP)
        g->feats |= GF_WRAP;
    g->blame[id] = jb->inst ? jb->inst->fni << 16 | jb->pc : 0;
    /* behind an exit: the caller still wants a node, but it is in no block */
    if (jb->dead)
        return id;
    bl = &g->b.v[jb->cur];
    if (op == J_PHI && bl->last != JN_NONE) {
        /* those come first; a constant may have been made before them */
        uint32_t at = JN_NONE, q;

        for (q = bl->first; q != JN_NONE && jj_at(g, q)->op == J_PHI; q = jj_at(g, q)->next)
            at = q;
        g->n.v[id].next = q;
        if (at == JN_NONE)
            bl->first = id;
        else
            g->n.v[at].next = id;
        if (q == JN_NONE)
            bl->last = id;
        return id;
    }
    if (bl->last == JN_NONE)
        bl->first = id;
    else
        g->n.v[bl->last].next = id;
    bl->last = id;
    if (bl->loop) {
        uint32_t l;
        for (l = bl->loop; l != 0; l = g->loops.v[l - 1].parent) {
            g->loops.v[l - 1].writes |= jj_ops[op].wr;
            if (jj_ops[op].flags & (OF_CALL | OF_JCALL))
                g->loops.v[l - 1].has_call = 1;
        }
    }
    return id;
}

static void bump(JB *jb, int classes)
{
    int k;

    for (k = 0; k < E_NCLASS; k++)
        if (classes >> k & 1)
            jb->ver[k] = ++jb->vernext;
}

static uint32_t rd_ver(JB *jb, int op)
{
    uint32_t h = 0;
    int k, rd = jj_ops[op].rd;

    for (k = 0; k < E_NCLASS; k++)
        if (rd >> k & 1)
            h = h * 31 + jb->ver[k];
    return h;
}

static inline uint32_t node_hash(int op, uint32_t a, uint32_t b, uint32_t c, uint32_t aux, uint32_t ver)
{
    uint32_t h = (uint32_t)op * 0x9e3779b1u ^ a * 0x85ebca6bu ^ b * 0xc2b2ae35u ^ c * 0x27d4eb2fu ^ aux * 0x165667b1u ^ ver * 77u;

    return (h ^ h >> 15) & (JB_HASH - 1);
}

/* The equal node that already exists where the current block can use it, or JN_NONE. */
static uint32_t find_node(JB *jb, int op, int rep, uint32_t a, uint32_t b, uint32_t c, uint32_t aux, uint32_t ver, uint32_t h)
{
    uint32_t e;

    for (e = jb->hash[h]; e != 0; e = jb->hnext[e - 1]) {
        const JNode *n = jj_at(jb->g, e - 1);

        if (n->op == op && n->in[0] == a && n->in[1] == b && n->in[2] == c && n->aux == aux && n->rep == rep &&
            jb->nver[e - 1] == ver && dominates(jb, n->block, jb->cur))
            return e - 1;
    }
    return JN_NONE;
}

/* A node, or the equal one that already exists where the current block can use it. */
uint32_t jb_node(JB *jb, int op, int rep, int type, uint32_t a, uint32_t b, uint32_t c, uint32_t aux)
{
    JGraph *g = jb->g;
    const JJOpInfo *oi = &jj_ops[op];
    uint32_t id, ver = 0, h = 0;
    int pure = (oi->flags & OF_PURE) != 0;
    /* an object's bits are its address: this makes no code and needs no state to go back to */
    int known = op == J_CHECK_OBJ && jj_at(g, a)->type == JT_OBJ;

    if (!(oi->flags & OF_POOL)) {
        a = in_memory(jb, a);
        b = in_memory(jb, b);
        c = in_memory(jb, c);
    }
    if (pure) {
        ver = rd_ver(jb, op);
        h = node_hash(op, a, b, c, aux, ver);
        id = find_node(jb, op, rep, a, b, c, aux, ver, h);
        if (id != JN_NONE)
            return id;
    }
    if ((oi->flags & OF_CHECK) && jb->effect && !known) {
        /* this instruction already did something that shows */
        jb_fail(jb, "check after an effect");
        return 0;
    }
    if ((oi->flags & OF_CHECK) && !known)
        jb_snap_pre(jb);                    /* it can make constants, and they have to be there before the check is */
    id = jb_raw(jb, op, rep, type, a, b, c, aux);
    if (g->failed)
        return 0;
    if (known)
        jj_at(g, id)->flags |= NF_KNOWN;
    else if (oi->flags & OF_CHECK)
        jj_at(g, id)->snap = jb_snap_pre(jb);
    if (pure) {
        jb->nver[id] = ver;
        jb->hnext[id] = jb->hash[h];
        jb->hash[h] = id + 1;
    }
    if (oi->wr & E_ANY)
        bump(jb, oi->wr & E_ANY);
    if (oi->wr & E_KEEP && !(oi->flags & (OF_TERM | OF_CHECK)) && op != J_OSR && op != J_COUNT) {
        jb->effect = 1;
        /* what this code takes for granted is about properties of objects and about globals; the other stores cannot change that */
        if (op != J_STORE_TA && op != J_DV_ST && op != J_STORE_VAR && op != J_STORE_ABS && op != J_FR_ST)
            jb->dirty = 1;
    }
    return id;
}

/* The function object a node is known to be, or NULL. */
const JJFobj *jb_fobj_of(JB *jb, uint32_t node)
{
    const JJInput *in = jb->g->in;
    const JNode *x;
    uint64_t v;
    uint32_t lo = 0, hi = in->nfobjs;

    if (node == JN_NONE || hi == 0)
        return NULL;
    x = jj_at(jb->g, node);
    if (x->op == J_CALLEE && jb->selfk)
        v = (uint64_t)(uintptr_t)in->self_obj;
    else if (x->op == J_CONST && x->rep == R_OBJ)
        v = jb->g->consts.v[x->aux];
    else
        return NULL;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;

        if ((uint64_t)(uintptr_t)in->fobjs[mid].obj < v)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == in->nfobjs || (uint64_t)(uintptr_t)in->fobjs[lo].obj != v)
        return NULL;
    JJ_USE(&in->fobjs[lo], JU_ANY);
    return &in->fobjs[lo];
}

uint32_t jb_check(JB *jb, int op, int rep, int type, uint32_t a, uint32_t b, uint32_t aux, int reason)
{
    uint32_t n0 = jb->g->n.n, id;

    if (op == J_CHECK_IS && jj_at(jb->g, a)->op == J_CONST && jj_at(jb->g, a)->aux == aux)
        return a;
    if (op == J_CHECK_BC) {
        const JJFobj *o = jb_fobj_of(jb, a);

        if (o != NULL && (uint64_t)(uintptr_t)o->bc == jb->g->consts.v[aux])
            return a;
    }
    if (op == J_CHECK_CLASS && jj_at(jb->g, a)->op == J_CONST) {
        const JJInput *in = jb->g->in;
        uint32_t i;

        for (i = 0; i < in->ncobjs && (uint64_t)(uintptr_t)in->cobjs[i].obj != jb->g->consts.v[jj_at(jb->g, a)->aux]; i++)
            ;
        if (i < in->ncobjs && in->cobjs[i].cls == aux)
            return a;
    }
    id = jb_node(jb, op, rep, type, a, b, JN_NONE, aux);
    if (id >= n0 && !jb->g->failed)
        jb->g->reason[id] = (uint8_t)reason;
    return id;
}

/* ---- constants ---- */

uint32_t jb_const_index(JB *jb, uint64_t v)
{
    JGraph *g = jb->g;
    uint16_t *q = &jb->chash[(uint32_t)((v ^ v >> 32) * 0x9e3779b97f4a7c15ull >> 55)];

    if (*q != 0 && g->consts.v[*q - 1] == v)
        return *q - 1u;
    if (!jj_push(g->a, &g->consts, v))
        return jb_fail(jb, "memory"), 0;
    if (g->consts.n < 0xffff)
        *q = (uint16_t)g->consts.n;
    return g->consts.n - 1;
}

static int val_type(uint64_t v)
{
    unsigned tag = (unsigned)(v >> 48);

    switch (tag) {
    case JJ_TAG_OBJECT: return JT_OBJ;
    case JJ_TAG_ROPE: case JJ_TAG_STRING: return JT_STR;
    case JJ_TAG_INT: return JT_INT;
    case JJ_TAG_BOOL: return JT_BOOL;
    case JJ_TAG_NULL: return JT_NULL;
    case JJ_TAG_UNDEFINED: return JT_UNDEF;
    case JJ_TAG_UNINIT: return JT_UNINIT;
    default: return tag >= JJ_TAG_DOUBLE ? JT_DBL : JT_OTHER;
    }
}

uint32_t jb_i32(JB *jb, int32_t v) { return jb_node(jb, J_CONST_I32, R_I32, JT_INT, JN_NONE, JN_NONE, JN_NONE, (uint32_t)v); }
uint32_t jb_bool(JB *jb, int v) { return jb_node(jb, J_CONST_BOOL, R_BOOL, JT_BOOL, JN_NONE, JN_NONE, JN_NONE, v != 0); }

uint32_t jb_f64(JB *jb, double d)
{
    uint64_t bits;

    memcpy(&bits, &d, 8);
    if (d != d)
        bits = jb->g->lay->canon_nan;
    return jb_node(jb, J_CONST_F64, R_F64, JT_DBL, JN_NONE, JN_NONE, JN_NONE, jb_const_index(jb, bits));
}

/* Values the engine stores in another form than their raw bits (moved subnormals) stay tagged constants. */
uint32_t jb_const(JB *jb, uint64_t v)
{
    unsigned tag = (unsigned)(v >> 48);

    if (tag == JJ_TAG_INT)
        return jb_i32(jb, (int32_t)v);
    if (tag == JJ_TAG_BOOL)
        return jb_bool(jb, (int)(v & 1));
    if (tag >= JJ_TAG_DOUBLE) {
        double d;
        memcpy(&d, &v, 8);
        if (d == d)
            return jb_f64(jb, d);
        if (v == jb->g->lay->canon_nan)
            return jb_f64(jb, d);
    }
    return jb_node(jb, J_CONST, tag == JJ_TAG_OBJECT ? R_OBJ : R_TAG, val_type(v), JN_NONE, JN_NONE, JN_NONE, jb_const_index(jb, v));
}

uint32_t jb_undef(JB *jb) { return jb_const(jb, JJ_UNDEFINED); }

static int is_i32c(JB *jb, uint32_t n, int32_t *v)
{
    JNode *x = jj_at(jb->g, n);
    if (x->op != J_CONST_I32)
        return 0;
    *v = (int32_t)x->aux;
    return 1;
}

static int is_f64c(JB *jb, uint32_t n, double *v)
{
    JNode *x = jj_at(jb->g, n);
    if (x->op == J_CONST_I32) { *v = (int32_t)x->aux; return 1; }
    if (x->op != J_CONST_F64)
        return 0;
    memcpy(v, &jb->g->consts.v[x->aux], 8);
    return 1;
}

static int is_const(JB *jb, uint32_t n)
{
    int op = jj_at(jb->g, n)->op;
    return op == J_CONST || op == J_CONST_I32 || op == J_CONST_F64 || op == J_CONST_BOOL;
}

/* ---- conversions ---- */

uint32_t jb_tag(JB *jb, uint32_t n)
{
    JNode *x = jj_at(jb->g, n);

    if (x->op == J_VOBJ)
        return jb_materialise(jb, n);
    if (x->rep == R_TAG || x->rep == R_OBJ)
        return n;
    if (x->rep == R_PTR || x->rep == R_NONE) {
        jb_fail(jb, "boxing an address");
        return n;
    }
    if (x->op == J_CONST_I32)
        return jb_node(jb, J_CONST, R_TAG, JT_INT, JN_NONE, JN_NONE, JN_NONE, jb_const_index(jb, JJ_VAL(JJ_TAG_INT, x->aux)));
    if (x->op == J_CONST_BOOL)
        return jb_node(jb, J_CONST, R_TAG, JT_BOOL, JN_NONE, JN_NONE, JN_NONE, jb_const_index(jb, x->aux ? JJ_TRUE : JJ_FALSE));
    if (x->op == J_CONST_F64) {
        uint64_t v = jb->g->consts.v[x->aux];

        if (v == 0)
            return jb_node(jb, J_CONST, R_TAG, JT_INT, JN_NONE, JN_NONE, JN_NONE, jb_const_index(jb, JJ_VAL(JJ_TAG_INT, 0)));
        /* subnormals have a form of their own, made by the helper; a NaN here is the canonical one */
        if (v >> 48 >= JJ_TAG_DOUBLE)
            return jb_node(jb, J_CONST, R_TAG, JT_DBL, JN_NONE, JN_NONE, JN_NONE, jb_const_index(jb, v));
    }
    return jb_node(jb, J_BOX, R_TAG, x->type, n, JN_NONE, JN_NONE, x->rep == R_F64 && (x->type & JT_INT) != 0 && x->op != J_UNBOX_F64);
}

uint32_t jb_obj(JB *jb, uint32_t n)
{
    JNode *x;

    n = jb_res(jb, n);
    x = jj_at(jb->g, n);

    if (x->rep == R_OBJ)
        return n;
    if (x->rep != R_TAG || !(x->type & JT_OBJ))
        return jb_exit(jb, JX_TYPE), n;
    return jb_check(jb, J_CHECK_OBJ, R_OBJ, JT_OBJ, n, JN_NONE, 0, JX_TYPE);
}

/* The same when it takes no check, as after something visible was done; else JN_NONE. */
static uint32_t obj_sure(JB *jb, uint32_t n)
{
    JNode *x = jj_at(jb->g, n);

    if (x->rep == R_OBJ || x->type == JT_OBJ)
        return jb_obj(jb, n);
    return find_node(jb, J_CHECK_OBJ, R_OBJ, n, JN_NONE, JN_NONE, 0, 0, node_hash(J_CHECK_OBJ, n, JN_NONE, JN_NONE, 0, 0));
}

uint32_t jb_int(JB *jb, uint32_t n)
{
    JNode *x = jj_at(jb->g, n);
    double d;

    switch (x->rep) {
    case R_I32: return n;
    case R_BOOL: return jb_node(jb, J_BOOL_TO_I32, R_I32, JT_INT, n, JN_NONE, JN_NONE, 0);
    case R_F64:
        if (is_f64c(jb, n, &d) && d >= INT32_MIN && d <= INT32_MAX && d == (int32_t)d && !(d == 0 && signbit(d)))
            return jb_i32(jb, (int32_t)d);
        return jb_check(jb, J_F64_TO_I32, R_I32, JT_INT, n, JN_NONE, 0, JX_TYPE);
    case R_TAG:
        if (x->op == J_BOX && jj_at(jb->g, x->in[0])->rep == R_I32)
            return x->in[0];
        if (x->type & JT_INT)
            return jb_check(jb, J_UNBOX_I32, R_I32, JT_INT, n, JN_NONE, 0, JX_TYPE);        /* takes a whole double, too */
        if (x->type & JT_NUM)
            return jb_int(jb, jb_dbl(jb, n));
        /* fall through */
    default:
        jb_exit(jb, JX_TYPE);
        return n;
    }
}

uint32_t jb_dbl(JB *jb, uint32_t n)
{
    JNode *x = jj_at(jb->g, n);

    switch (x->rep) {
    case R_F64: return n;
    case R_I32:
        if (x->op == J_CONST_I32)
            return jb_f64(jb, (int32_t)x->aux);
        return jb_node(jb, J_I32_TO_F64, R_F64, JT_NUM, n, JN_NONE, JN_NONE, 0);
    case R_BOOL: return jb_dbl(jb, jb_int(jb, n));
    case R_TAG:
        if (x->type & JT_NUM)
            return jb_check(jb, J_UNBOX_F64, R_F64, JT_NUM, n, JN_NONE, 0, JX_TYPE);
        /* fall through */
    default:
        jb_exit(jb, JX_TYPE);
        return n;
    }
}

/* ToInt32 of a value expected to be a number. */
/* A double computed from ints alone, all of it exact: how large it can get, or a negative number when it is something else. */
static double whole_sum(JGraph *g, uint32_t n, int depth)
{
    const JNode *x = jj_at(g, n);
    double a, b;
    int64_t lo, hi;

    switch (x->op) {
    case J_I32_TO_F64:
        jj_range(g, x->in[0], &lo, &hi, 3);
        return -lo > hi ? (double)-lo : (double)hi;
    case J_U32_TO_F64:
        return 4294967295.0;
    case J_CONST_F64:
        memcpy(&a, &g->consts.v[x->aux], 8);
        return a > -9e15 && a < 9e15 && a == (double)(int64_t)a ? fabs(a) : -1;
    case J_FADD: case J_FSUB: case J_FMUL:
        if (depth == 0 || (a = whole_sum(g, x->in[0], depth - 1)) < 0 || (b = whole_sum(g, x->in[1], depth - 1)) < 0)
            return -1;
        a = x->op == J_FMUL ? a * b : a + b;
        return a <= 9007199254740992.0 ? a : -1;
    default:
        return -1;
    }
}

/* Its low 32 bits. */
static uint32_t low_sum(JB *jb, uint32_t n)
{
    JNode x = *jj_at(jb->g, n);
    uint32_t a;
    double d;

    switch (x.op) {
    case J_I32_TO_F64: case J_U32_TO_F64:
        return x.in[0];
    case J_CONST_F64:
        memcpy(&d, &jb->g->consts.v[x.aux], 8);
        return jb_i32(jb, (int32_t)(uint32_t)(int64_t)d);
    default:
        a = low_sum(jb, x.in[0]);
        return jb_node(jb, x.op == J_FADD ? J_IADDW : x.op == J_FSUB ? J_ISUBW : J_IMULW, R_I32, JT_INT, a, low_sum(jb, x.in[1]), JN_NONE, 0);
    }
}

uint32_t jb_to_int32(JB *jb, uint32_t n, int fb)
{
    JNode *x = jj_at(jb->g, n);
    double d;

    if (x->rep == R_I32 || x->rep == R_BOOL)
        return jb_int(jb, n);
    if (x->rep == R_TAG && !(fb & JF_FLOAT) && (x->type & JT_INT))
        return jb_int(jb, n);
    if (x->type == JT_UNDEF || x->type == JT_NULL)
        return jb_i32(jb, 0);
    n = jb_dbl(jb, n);
    if (is_f64c(jb, n, &d) && d > -9e15 && d < 9e15)
        return jb_i32(jb, (int32_t)(uint32_t)(int64_t)d);
    if (jj_at(jb->g, n)->op == J_I32_TO_F64)
        return jj_at(jb->g, n)->in[0];
    if (jj_at(jb->g, n)->op == J_FDIV && jj_at(jb->g, jj_at(jb->g, n)->in[0])->op == J_I32_TO_F64 && is_f64c(jb, jj_at(jb->g, n)->in[1], &d) &&
        d >= 2 && d <= 2147483647.0 && d == (double)(int32_t)d)
        /* (x / 10) | 0: a multiplication. The rounding of the double quotient never reaches the next integer */
        return jb_node(jb, J_ITDIV, R_I32, JT_INT, jj_at(jb->g, jj_at(jb->g, n)->in[0])->in[0], JN_NONE, JN_NONE, (uint32_t)(int32_t)d);
    if (whole_sum(jb->g, n, 4) >= 0)
        return low_sum(jb, n);
    return jb_node(jb, J_F64_WRAP, R_I32, JT_INT, n, JN_NONE, JN_NONE, 0);
}

uint32_t jb_not(JB *jb, uint32_t n)
{
    JNode *x = jj_at(jb->g, n);

    if (x->op == J_CONST_BOOL)
        return jb_bool(jb, !x->aux);
    if (x->op == J_BNOT)
        return x->in[0];
    return jb_node(jb, J_BNOT, R_BOOL, JT_BOOL, n, JN_NONE, JN_NONE, 0);
}

uint32_t jb_truth(JB *jb, uint32_t n)
{
    JNode *x = jj_at(jb->g, n);

    if (x->rep == R_BOOL)
        return n;
    if (x->rep == R_I32) {
        int32_t v;
        if (is_i32c(jb, n, &v))
            return jb_bool(jb, v != 0);
        return jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, n, jb_i32(jb, 0), JN_NONE, JCC_NE);
    }
    if (x->rep == R_F64) {
        /* false for NaN and both zeros */
        uint32_t ab = jb_node(jb, J_FABS, R_F64, JT_DBL, n, JN_NONE, JN_NONE, 0);
        return jb_node(jb, J_FCMP, R_BOOL, JT_BOOL, ab, jb_f64(jb, 0.0), JN_NONE, JCC_GT);
    }
    if (x->rep == R_OBJ)
        return jb_bool(jb, 1);          /* no object is falsy while the document.all flag is unset; setting it drops the code */
    if (!(x->type & ~JT_NULLISH))
        return jb_bool(jb, 0);
    return jb_node(jb, J_TRUTHY, R_BOOL, JT_BOOL, n, JN_NONE, JN_NONE, 0);
}

/* ---- calls of helpers ---- */

/* The observable call `id`: where it is, for a backtrace, and what a handler of the function reads if it throws. */
void jb_call_state(JB *jb, uint32_t id)
{
    const Inst *in;
    uint32_t sn;
    int caught = 0;

    /* the function compiled may have handlers open; of an inlined one it is known whether it has anything open here */
    for (in = jb->inst; in != NULL && !caught; in = in->parent)
        caught = in->bare ? in->ctl != NULL : in->fn->scan->hlive != NULL;
    if (caught) {
        sn = jb_snap_at(jb, jb->pc);
        jb->g->reason[id] = JX_CATCH;
    } else {
        /* a debugger wants to see the variables as well */
        sn = jb->g->in->debug ? jb_snap_at(jb, jb->pc) : jb_snap_pos(jb);
    }
    jj_at(jb->g, id)->snap = sn;
    jj_at(jb->g, id)->flags |= NF_THROWS;
}

uint32_t jb_call(JB *jb, int op, int helper, int rep, int type, int n, const uint32_t *args)
{
    JGraph *g = jb->g;
    uint32_t start, id, tmp[JJ_MAX_CALL_ARGS + 4];
    int k;

    if (n > (int)(sizeof(tmp) / sizeof(tmp[0]))) {
        jb_fail(jb, "too many operands");
        return 0;
    }
    /* an operand that is an integer or an address for the helper itself is wrapped by the caller; every other one is a value */
    for (k = 0; k < n; k++)
        tmp[k] = (args[k] & JB_RAW) ? args[k] & ~JB_RAW : jb_tag(jb, args[k]);
    jb->ncalls += op == J_CALL_JIT || op == J_CALL_W || op == J_CALL_D || op == J_CALL_N || op == J_CALL_F;
    start = g->pool.n;
    for (k = 0; k < n; k++)
        if (!jj_push(g->a, &g->pool, tmp[k]))
            return jb_fail(jb, "memory"), 0;
    id = jb_node(jb, op, rep, type, start, (uint32_t)n, JN_NONE, (uint32_t)helper);
    if (g->failed)
        return 0;
    if (op != J_CALL_F)                     /* that one neither throws nor looks at the stack */
        jb_call_state(jb, id);
    return id;
}

/* An address or number a helper takes as it is. */
uint32_t jb_ptr(JB *jb, const void *p)
{
    return JB_RAW | jb_node(jb, J_CONST, R_PTR, 0, JN_NONE, JN_NONE, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)p));
}
uint32_t jb_num(JB *jb, uint32_t v)
{
    return JB_RAW | jb_node(jb, J_CONST, R_PTR, 0, JN_NONE, JN_NONE, JN_NONE, jb_const_index(jb, v));
}

/* The number of an inline cache, with the address of the instruction that has it. */
static uint32_t jb_site(JB *jb, uint32_t site)
{
    return JB_RAW | jb_node(jb, J_CONST, R_PTR, 0, JN_NONE, JN_NONE, JN_NONE, jb_const_index(jb, JJ_NUM((uint64_t)jb->pc << 32 | site)));
}

uint32_t jb_atom(JB *jb, uint32_t atom)
{
    return JB_RAW | jb_node(jb, J_CONST, R_PTR, 0, JN_NONE, JN_NONE, JN_NONE, jb_const_index(jb, JJ_ATOM(atom)));
}

/* ---- leaving the code, snapshots ---- */

/* End the block: the interpreter goes on at this instruction. */
void jb_exit(JB *jb, int reason)
{
    uint32_t id;

    if (jb->cur == JN_NONE || jb->g->failed)
        return;
    if (jb->effect) {
        jb_fail(jb, "exit after an effect");
        return;
    }
    id = jb_node(jb, J_EXIT, R_NONE, 0, JN_NONE, JN_NONE, JN_NONE, 0);
    if (!jb->g->failed)
        jb->g->reason[id] = (uint8_t)reason;
    jb->dead = 1;
}

static int env_is_undef(JB *jb, uint32_t n)
{
    JNode *x = jj_at(jb->g, n);
    return x->op == J_CONST && x->type == JT_UNDEF;
}

/* Note the virtual object `n` and those its fields name in the snapshot being made. */
static void snap_vobj(JB *jb, uint32_t n, uint32_t vfirst)
{
    JGraph *g = jb->g;
    const JVObj *v = jb_virt(jb, n);
    JSnapV sv;
    uint32_t i;

    if (v == NULL) {
        jb_fail(jb, "virtual object lost");
        return;
    }
    for (i = vfirst; i < g->vsnaps.n; i++)
        if (g->vsnaps.v[i].node == n)
            return;
    sv.node = n;
    sv.shape = v->shape;
    sv.first = g->pool.n;
    sv.n = v->n;
    for (i = 0; i < v->n; i++)
        if (!jj_push(g->a, &g->pool, jb_res(jb, v->f[i])))
            return;
    if (!jj_push(g->a, &g->vsnaps, sv))
        return;
    for (i = 0; i < v->n; i++)
        if (jj_at(g, jb_res(jb, v->f[i]))->op == J_VOBJ)
            snap_vobj(jb, v->f[i], vfirst);
}

static int snap_ent(JGraph *g, uint32_t dst, uint32_t node)
{
    JSnapEnt e = { dst, node };

    return jj_push(g->a, &g->ents, e);
}

/* What is on the control stack of an inlined function: the frame an exit makes for it starts with that. */
static int snap_ctl(JB *jb, const Inst *in, const JCtl *c)
{
    uint32_t d;

    if (c == NULL)
        return 1;
    if (!snap_ctl(jb, in, c->up))
        return 0;
    d = JD_CTL | (uint32_t)c->n << 2;
    if (c->kind == JCK_ITER && (!snap_ent(jb->g, d | JDC_ITER, jb_res(jb, in->env[c->at])) || !snap_ent(jb->g, d | JDC_NEXT, jb_res(jb, in->env[c->at + 1])) ||
                                !snap_ent(jb->g, d | JDC_INDEX, jb_res(jb, in->env[c->at + 2]))))
        return 0;
    return snap_ent(jb->g, d | JDC_WHAT, jb_i32(jb, JJ_CTL(c->kind, c->reg, c->pc)));
}

/* The state of one level at `pc`; `skip` is a register the callee's result will be written to, or -1. */
static uint32_t snap_level(JB *jb, Inst *in, uint32_t pc, uint32_t cur_pc, int skip)
{
    JGraph *g = jb->g;
    JJScan *sc = in->fn->scan;
    JSnap s;
    uint32_t i, total = in->fn->nenv, nrv = in->fn->nregs + in->fn->nvars, ii = 0;
    const uint64_t *live;

    if (g->failed)
        return JN_NONE;
    total = nrv + in->fn->nargs;            /* open iterators follow with the control stack */
    if (pc == JJ_PC_RETURN)
        total = 0;                          /* nothing is read any more but the result of the call */
    else
        ii = sc->idx[pc];
    if (ii == 0xffff) {
        jb_fail(jb, "snapshot outside an instruction");
        return JN_NONE;
    }
    live = &sc->live[ii * sc->words];
    memset(&s, 0, sizeof(s));
    s.parent = in->parent ? jb_parent_snap(jb, in) : JN_NONE;
    s.fn = in->fni;
    s.pc = pc;
    s.cur_pc = cur_pc;
    s.first = g->ents.n;
    s.vfirst = g->vsnaps.n;
    s.callee = jb_res(jb, in->callee);
    s.thisv = jb_res(jb, in->thisv);
    s.argc = (uint16_t)in->argc;
    s.dst = in->dst < 0 ? JJ_DST_NONE : (uint16_t)(in->dst * 8);
    s.flags = in->ctor ? JSF_CTOR : 0;
    for (i = 0; i < total; i++) {
        JSnapEnt e;
        uint64_t m = live[i >> 6] >> (i & 63);

        if (m == 0) {
            i |= 63;
            continue;
        }
        i += (uint32_t)__builtin_ctzll(m);
        if (i >= total)
            break;
        /* the call's result replaces it, unless the call throws and a handler looks at the old value */
        if ((int)i == skip && !(sc->hlive != NULL && (sc->hlive[i >> 6] >> (i & 63) & 1)))
            continue;
        /* a new frame starts with undefined everywhere, but for the arguments of the function itself; the one the code runs on has old values */
        if (env_is_undef(jb, in->env[i]) && (in->parent != NULL || (jb->run == JN_NONE && i < nrv)))
            continue;
        if (!in->bare && i >= in->fn->nregs && i < nrv && in->fn->varmem != NULL && in->fn->varmem[i - in->fn->nregs])
            continue;                       /* already in the frame */
        if (i >= nrv && in->parent == NULL && !is_cell(jb, in->env[i]) &&
            (!in->fn->argset || (!in->bare && in->fn->argcap != NULL && in->fn->argcap[i - nrv])))
            continue;                       /* so are these: in the interpreter's, or where the caller put them */
        e.dst = i < in->fn->nregs ? JD_REG | i : i < nrv ? JD_VAR | (i - in->fn->nregs) : JD_ARG | (i - nrv);
        e.node = jb_res(jb, in->env[i]);
        if (is_cell(jb, e.node))
            e.dst = i < nrv ? JD_CELLV | (i - in->fn->nregs) : JD_CELLA | (i - nrv);
        if (!jj_push(g->a, &g->ents, e))
            return JN_NONE;
    }
    if (pc != JJ_PC_RETURN && !snap_ctl(jb, in, in->ctl))
        return JN_NONE;
    if (in->xargs != NULL && pc != JJ_PC_RETURN)
        for (i = in->nargs; i < in->argc; i++) {
            JSnapEnt e = { JD_ARG | i, jb_res(jb, in->xargs[i]) };

            if (!env_is_undef(jb, e.node) && !jj_push(g->a, &g->ents, e))
                return JN_NONE;
        }
    if (in->ctor && (in->parent != NULL || in->bare) && in->newt != in->callee && !(in->fn->flags & JFN_LIGHT)) {
        JSnapEnt e = { JD_NT, jb_res(jb, in->newt) };

        if (!jj_push(g->a, &g->ents, e))
            return JN_NONE;
    }
    s.n = g->ents.n - s.first;
    for (i = 0; i < s.n; i++)
        if (jj_at(g, g->ents.v[s.first + i].node)->op == J_VOBJ)
            snap_vobj(jb, g->ents.v[s.first + i].node, s.vfirst);
    if (in->parent && jj_at(g, s.thisv)->op == J_VOBJ)
        snap_vobj(jb, s.thisv, s.vfirst);
    if (jj_at(g, s.callee)->op == J_VOBJ)
        snap_vobj(jb, s.callee, s.vfirst);
    s.nv = g->vsnaps.n - s.vfirst;
    if (!jj_push(g->a, &g->snaps, s)) {
        jb_fail(jb, "memory");
        return JN_NONE;
    }
    return g->snaps.n - 1;
}

/* The caller's state while `in` runs: after the call, without its result. Made again when a virtual object changed meanwhile. */
uint32_t jb_parent_snap(JB *jb, Inst *in)
{
    if (in->psnap == JN_NONE || in->psnap_ver != jb->vver) {
        Inst *p = in->parent;

        in->psnap = snap_level(jb, p, in->ret_pc, in->call_pc, in->dst);
        in->psnap_ver = jb->vver;
    }
    return in->psnap;
}

uint32_t jb_snap_at(JB *jb, uint32_t pc)
{
    return snap_level(jb, jb->inst, pc, pc, -1);
}

/* The state before the current instruction, shared by its checks. */
uint32_t jb_snap_pre(JB *jb)
{
    if (jb->snap_pre == JN_NONE)
        jb->snap_pre = jb_snap_at(jb, jb->pc);
    return jb->snap_pre;
}

/* Where the frame is, for a backtrace: no register is needed. */
uint32_t jb_snap_pos(JB *jb)
{
    JGraph *g = jb->g;
    JSnap s;
    Inst *in = jb->inst;

    if (jb->snap_pos != JN_NONE)
        return jb->snap_pos;
    memset(&s, 0, sizeof(s));
    s.parent = in->parent ? jb_parent_snap(jb, in) : JN_NONE;
    s.fn = in->fni;
    s.pc = s.cur_pc = jb->pc;
    s.flags = in->ctor ? JSF_CTOR : 0;
    s.callee = jb_res(jb, in->callee);
    s.thisv = jb_res(jb, in->thisv);
    s.dst = in->dst < 0 ? JJ_DST_NONE : (uint16_t)(in->dst * 8);
#if QJS_EMBED
    if (jj_at(g, s.thisv)->op == J_VOBJ) {      /* a backtrace names the class of a receiver that was not made: its shape is enough for that */
        const JVObj *v = jb_virt(jb, s.thisv);
        JSnapV sv = { s.thisv, v != NULL ? v->shape : 0, g->pool.n, 0 };

        s.vfirst = g->vsnaps.n;
        s.nv = v != NULL;
        if (v != NULL && !jj_push(g->a, &g->vsnaps, sv)) {
            jb_fail(jb, "memory");
            return 0;
        }
    }
#endif
    if (!jj_push(g->a, &g->snaps, s)) {
        jb_fail(jb, "memory");
        return 0;
    }
    return jb->snap_pos = g->snaps.n - 1;
}

/* A place where invalidated code is left, before the instruction at `pc`. */
static void patch_point(JB *jb, uint32_t pc)
{
    uint32_t id, s;

    if (!jb->dirty || jb->cur == JN_NONE)
        return;
    s = jb_snap_at(jb, pc);
    id = jb_raw(jb, J_PATCH, R_NONE, 0, JN_NONE, JN_NONE, JN_NONE, 0);
    if (jb->g->failed)
        return;
    jj_at(jb->g, id)->snap = s;
    jb->g->reason[id] = JX_INVALID;
    jb->dirty = 0;
}

/* ---- virtual objects ---- */

/*
 * An object the program makes is a list of fields until somebody needs its address. Its J_VOBJ node stands for it wherever it is named, also
 * after it was allocated: what it is at a point of the program is in a record of the path that leads there. The records are shared between
 * paths until one of them changes its own.
 */
static void vs_own(JB *jb, uint32_t n)
{
    JVObj **vs;

    if (!jb->vshared && n <= jb->nvs)
        return;
    n = n > jb->nvs ? n : jb->nvs;
    if (jb->vshared || jb->vs == NULL || n > jb->vscap) {
        jb->vscap = n + 8;
        vs = jj_alloc(jb->g->a, jb->vscap * sizeof(vs[0]));
        if (vs == NULL) {
            jb_fail(jb, "memory");
            return;
        }
        if (jb->nvs != 0)
            memcpy(vs, jb->vs, jb->nvs * sizeof(vs[0]));
        jb->vs = vs;
        jb->vshared = 0;
    }
    jb->nvs = n;
}

/* The record of object `id`, which this path may write to. */
static JVObj *vs_own1(JB *jb, uint32_t id)
{
    JVObj *v = jb->vs[id], *w;

    if (v->epoch == jb->epoch)
        return v;
    vs_own(jb, jb->nvs);
    if (jb->g->failed || (w = jj_alloc_raw(jb->g->a, sizeof(*w))) == NULL)
        return jb_fail(jb, "memory"), NULL;
    *w = *v;
    w->epoch = jb->epoch;
    return jb->vs[id] = w;
}

void jb_vchanged(JB *jb)
{
    jb->vver = ++jb->vvernext;
    jb->snap_pre = jb->snap_pos = JN_NONE;
}

/* The object `n` stands for, to change it: the state before this instruction is gone. NULL when that failed. */
JVObj *jb_vset(JB *jb, uint32_t n)
{
    JVObj *v = vs_own1(jb, jj_at(jb->g, n)->aux);

    jb_vchanged(jb);
    jb->effect = 1;
    return v;
}

/* From here on there is another holder of this state. */
static JVState vs_fork(JB *jb)
{
    JVState s;

    s.vs = jb->vs;
    s.n = jb->nvs;
    s.ver = jb->vver;
    jb->vshared = 1;
    jb->epoch++;
    return s;
}

static void vs_back(JB *jb, const JVState *s)
{
    jb->vs = s->vs;
    jb->nvs = s->n;
    jb->vver = s->ver;
    jb->vshared = 1;
    jb->epoch++;
}

static void vs_keep(JB *jb, uint32_t b) { jb->bvs[b] = vs_fork(jb); }
static void vs_load(JB *jb, uint32_t b) { vs_back(jb, &jb->bvs[b]); }

/* A new one with `n` fields, or NULL. */
static JVObj *vobj_new(JB *jb, uint32_t shape, uint32_t n, int type)
{
    JVObj *v;
    uint32_t i, id = jb->nvid, live = 0, seq = 0;

    if (n > JJ_MAX_VFIELDS || id >= JJ_MAX_VIDS || jb->g->failed || jb->g->in->debug)       /* a debugger looks at objects */
        return NULL;
    for (i = 0; i < jb->nvs; i++)
        if (jb->vs[i] != NULL) {
            live += jb->vs[i]->real == JN_NONE;
            if (jb->vs[i]->key == jb->inst->key && jb->vs[i]->pc == jb->pc)
                seq = jb->vs[i]->seq + 1;
        }
    if (live >= JJ_MAX_VOBJ)
        return NULL;
    vs_own(jb, id + 1);
    v = jj_alloc(jb->g->a, sizeof(*v));
    if (jb->g->failed || v == NULL)
        return NULL;
    v->node = jb_raw(jb, J_VOBJ, R_OBJ, type, JN_NONE, JN_NONE, JN_NONE, id);
    v->real = JN_NONE;
    v->shape = shape;
    v->n = n;
    v->key = jb->inst->key;
    v->pc = jb->pc;
    v->seq = seq;
    v->epoch = jb->epoch;
    jb->vs[id] = v;
    jb->nvid++;
    jb->vver = ++jb->vvernext;
    return v;
}

uint32_t jb_vobj(JB *jb, uint32_t shape, uint32_t nfields)
{
    JVObj *v = vobj_new(jb, shape, nfields, JT_OBJ);
    uint32_t i;

    if (v == NULL)
        return JN_NONE;
    for (i = 0; i < nfields; i++)
        v->f[i] = jb_undef(jb);
    return v->node;
}

/* An array nobody has seen yet. */
uint32_t jb_varray(JB *jb, uint32_t n, const uint32_t *v)
{
    JVObj *o = vobj_new(jb, JV_ARRAY, n, JT_OBJ);

    if (o == NULL)
        return JN_NONE;
    memcpy(o->f, v, n * sizeof(v[0]));
    return o->node;
}

/* The object of a regexp literal nobody has seen yet. */
uint32_t jb_vregexp(JB *jb, uint32_t pattern, uint32_t bc)
{
    JVObj *o = jj_at(jb->g, pattern)->op == J_CONST && jj_at(jb->g, bc)->op == J_CONST ? vobj_new(jb, JV_REGEXP, 2, JT_OBJ) : NULL;

    if (o == NULL)
        return JN_NONE;
    o->f[0] = pattern;
    o->f[1] = bc;
    return o->node;
}

JVObj *jb_vregexp_of(JB *jb, uint32_t n)
{
    JVObj *v = jb_virt(jb, n);

    return v != NULL && v->shape == JV_REGEXP ? v : NULL;
}

/* The home of a captured variable, while only the function itself and closures that are not in memory either know it. */
uint32_t jb_vcell(JB *jb, uint32_t value)
{
    JVObj *v = vobj_new(jb, JV_CELL, 1, JT_CELL);

    if (v == NULL)
        return JN_NONE;
    v->f[0] = value;
    return v->node;
}

/* A closure nobody has looked at yet; `cells`: the maker's own variables it captures. */
uint32_t jb_vfunc(JB *jb, const JJClos *c, uint32_t maker, const uint32_t *cells)
{
    JVObj *v = vobj_new(jb, JV_FUNC, 2 + c->own, JT_OBJ);

    if (v == NULL)
        return JN_NONE;
    v->clos = c;
    v->f[0] = maker;
    v->f[1] = jb_const(jb, jb->inst->fn->pool[c->pool]);
    memcpy(v->f + 2, cells, c->own * sizeof(cells[0]));
    return v->node;
}

JVObj *jb_vfunc_of(JB *jb, uint32_t n)
{
    JVObj *v = jb_virt(jb, n);

    return v != NULL && v->shape == JV_FUNC ? v : NULL;
}

/* The place of the element of a virtual array a constant index names, or -1. */
static int32_t varray_elem(JB *jb, uint32_t o, uint32_t k)
{
    const JNode *y = jj_at(jb->g, k);
    const JVObj *v = jb_virt(jb, o);

    return v != NULL && y->op == J_CONST_I32 && v->shape == JV_ARRAY && y->aux < v->n ? (int32_t)y->aux : -1;
}

/* Virtual object `n` has become `id`. */
static void now_real(JB *jb, uint32_t n, uint32_t id)
{
    JVObj *v = vs_own1(jb, jj_at(jb->g, n)->aux);
    int i;

    if (v == NULL)
        return;
    v->real = id;
    jb_vchanged(jb);
    for (i = 0; i < jb->nfix && !jb->g->failed;) {
        JFix *x = &jb->fix[i];

        if (x->target != n) {
            i++;
            continue;
        }
        if (x->slot == FIX_CELL)
            jb_raw(jb, J_STORE_VAR, R_NONE, 0, x->holder, id, JN_NONE, (uint32_t)jb->g->lay->off_varref_value);
        else
            jb_raw(jb, J_STORE_SLOT, R_NONE, 0, x->holder, id, JN_NONE, x->slot);
        *x = jb->fix[--jb->nfix];
    }
}

static void fix_later(JB *jb, uint32_t holder, uint32_t slot, uint32_t target)
{
    if (jb->nfix == JJ_MAX_VOBJ) {
        jb_fail(jb, "too many object cycles");
        return;
    }
    jb->fix[jb->nfix].holder = holder;
    jb->fix[jb->nfix].slot = slot;
    jb->fix[jb->nfix++].target = target;
}

/* A cell in memory. A value that is virtual itself may be the closure that has this cell: it is stored when both exist. */
static void real_cell(JB *jb, uint32_t n)
{
    uint32_t val = jb_res(jb, jb_virt(jb, n)->f[0]), a, id;
    int late = jj_at(jb->g, val)->op == J_VOBJ;

    a = late ? jb_undef(jb) : val;
    id = jb_call(jb, J_CALL_A, JH_NEW_CELL, R_OBJ, JT_CELL, 1, &a);
    if (jb->g->failed)
        return;
    if (late)
        fix_later(jb, id, FIX_CELL, val);
    now_real(jb, n, id);
}

static void real_func(JB *jb, uint32_t n)
{
    uint32_t a[JJ_MAX_VFIELDS], id, i, nf = jb_virt(jb, n)->n;
    const JJClos *c = jb_virt(jb, n)->clos;

    memcpy(a, jb_virt(jb, n)->f, sizeof(a));
    for (i = 0; i < nf && !jb->g->failed; i++)
        if (i != 1)
            a[i] = in_memory(jb, a[i]);
    if (jb->g->failed || jb_virt(jb, n) == NULL)
        return;                     /* one of its variables holds this very closure, and made it */
    a[1] = jb_ptr(jb, c->b);
    id = jb_call(jb, J_CALL_A, JH_CLOSURE, R_OBJ, JT_OBJ, (int)nf, a);
    if (jb->g->failed)
        return;
    now_real(jb, n, id);
    jb_know_fn(jb, id, c->b);
}

/*
 * Fields to reserve in an object made with this shape, when it will get `cap` of them. The engine grows an object's fields when the size its
 * shape says changes, not when the object is full: one made with less room than that would take the next field behind its end. So the room
 * is what the size will be after the last one. 0: more than an object can hold inside; its fields are allocated apart.
 */
static uint32_t field_room(const JJShape *s, uint32_t cap)
{
    uint32_t size = s->psize, n = s->nprops;

    if ((s->at & JJ_AWAY) != 0)
        return 0;

    while (n < cap)
        if (++n > size)
            size = jj_next_size(size, n);
    if (size > JJ_PLAIN_ROOM_MAX)
        size = s->psize;
    if (size < s->want)
        size = s->want;
    return size > JJ_PLAIN_ROOM_MAX ? 0 : size;
}

/* An object or array. Two that name each other are allocated first and the closing field is stored afterwards. */
static void real_object(JB *jb, uint32_t n)
{
    JGraph *g = jb->g;
    const JVObj *v = jb_virt(jb, n);
    uint32_t args[JJ_MAX_VFIELDS + 2], id, late[JJ_MAX_VFIELDS], tgt[JJ_MAX_VFIELDS], self = jj_at(g, n)->aux;
    uint32_t i, nf = v->n, nlate = 0, shape = v->shape, cap = shape == JV_ARRAY ? v->cap : field_room(&g->in->shapes[shape], v->cap);

    if (shape != JV_ARRAY)
        ((JJShape *)g->in->shapes)[shape].made = 1;
    jb->vbusy[self] = 1;
    memcpy(args + 2, v->f, sizeof(v->f));
    args[0] = shape == JV_ARRAY ? jb_num(jb, 0) : jb_ptr(jb, g->in->shapes[shape].sh);
    args[1] = jb_num(jb, cap);
    for (i = 0; i < nf && !g->failed; i++) {
        uint32_t f = jb_res(jb, args[2 + i]);

        if (jj_at(g, f)->op == J_VOBJ) {
            if (jb->vbusy[jj_at(g, f)->aux]) {
                if (shape == JV_ARRAY)
                    jb_fail(jb, "array in a cycle");
                tgt[nlate] = f;
                late[nlate++] = i;
                f = jb_undef(jb);
            } else {
                f = jb_materialise(jb, f);
            }
        }
        args[2 + i] = f;
    }
    jb->vbusy[self] = 0;
    if (g->failed || jb_virt(jb, n) == NULL)
        return;                     /* a closure in one of the fields has this very object among its captured values, and made it */
    id = jb_call(jb, J_CALL_A, shape == JV_ARRAY ? JH_ARRAY_FROM : JH_NEW_FILLED, R_OBJ, JT_OBJ, 2 + (int)nf, args);
    if (g->failed)
        return;
    if (shape != JV_ARRAY) {
        jb_know_shape(jb, id, shape);
        if (cap != 0) {
            jb->fresh[jb->nfresh % JB_FRESH].node = id;
            jb->fresh[jb->nfresh % JB_FRESH].ver = rd_ver(jb, J_CHECK_PLAIN);
            jb->fresh[jb->nfresh++ % JB_FRESH].room = g->in->shapes[shape].at & JJ_NARROW ? (cap + 1) / 2 : cap;       /* in values */
        }
    }
    /* the outer object is still being made: it stores itself here when it is done */
    for (i = 0; i < nlate; i++)
        fix_later(jb, id, g->in->shapes[shape].at + late[i] * 8, tgt[i]);
    now_real(jb, n, id);
}

/* Allocate a virtual object here, and what its fields name; what it is in memory. */
uint32_t jb_materialise(JB *jb, uint32_t n)
{
    const JVObj *v = jb_virt(jb, n);
    int eff = jb->effect, dirty = jb->dirty;

    if (jb->g->failed)
        return n;
    if (v == NULL) {
        uint32_t r = jb_res(jb, n);

        return r != n ? r : (jb_fail(jb, "virtual object lost"), n);
    }
    jb->matdepth++;
    if (v->shape == JV_CELL)
        real_cell(jb, n);
    else if (v->shape == JV_FUNC)
        real_func(jb, n);
    else if (v->shape == JV_REGEXP) {
        uint32_t a[2] = { v->f[0], v->f[1] }, id = jb_call(jb, J_CALL_A, JH_REGEXP, R_OBJ, JT_OBJ, 2, a);

        if (!jb->g->failed)
            now_real(jb, n, id);
    }
    else
        real_object(jb, n);
    jb->matdepth--;
    /* what cells were left waiting for */
    while (jb->matdepth == 0 && jb->nfix != 0 && !jb->g->failed)
        jb_materialise(jb, jb->fix[0].target);
    jb->effect = eff;           /* an allocation is not an effect the program can see */
    jb->dirty = dirty;
    return jb_res(jb, n);
}

/* Whether register or variable `i` of `in` is read again, as far as is known from where control goes next. */
static int env_live(JB *jb, Inst *child, Inst *in, uint32_t i)
{
    JJScan *sc = in->fn->scan;
    uint32_t p;

    if (child != NULL) {
        p = child->ret_pc;
        /* the result replaces it, but a handler may look at it before */
        if ((int)i == child->dst && !(sc->hlive != NULL && (sc->hlive[i >> 6] >> (i & 63) & 1)))
            return 0;
    } else {
        p = jb->after;
        if (p == JN_NONE)
            return 1;
    }
    /* JJ_PC_RETURN has the same value as JN_NONE: nothing is read there */
    return p != JN_NONE && (sc->live[sc->idx[p] * sc->words + (i >> 6)] >> (i & 63) & 1);
}

/* ---- objects without memory where paths meet ---- */

static void vs_add(JB *jb, VSet *s, uint32_t n)
{
    const JNode *x = jj_at(jb->g, n);

    if (x->op == J_VOBJ && !s->in[x->aux]) {
        s->in[x->aux] = 1;
        s->todo[s->n++] = (uint8_t)x->aux;
    }
}

/* The objects named by what does not depend on the path taken inside `in`: its callers' registers, arguments and receivers. */
static void vs_around(JB *jb, VSet *s, Inst *in)
{
    Inst *child = NULL;
    uint32_t i;
    int k;

    for (; in != NULL; child = in, in = in->parent) {
        for (i = 0; child != NULL && i < in->fn->nenv; i++)
            if (jj_at(jb->g, in->env[i])->op == J_VOBJ && env_live(jb, child, in, i))
                vs_add(jb, s, in->env[i]);
        for (i = in->nargs; in->xargs != NULL && i < in->argc; i++)
            vs_add(jb, s, in->xargs[i]);
        vs_add(jb, s, in->thisv);
        vs_add(jb, s, in->callee);
    }
    for (k = 0; k < jb->nextra; k++)
        vs_add(jb, s, *jb->extra[k]);
}

static JVObj *vs_of(JB *jb, uint32_t b, uint32_t id)
{
    const JVState *s = &jb->bvs[b];

    return id < s->n ? s->vs[id] : NULL;
}

/* What `n` is at the end of block `b`. */
static uint32_t vs_there(JB *jb, uint32_t b, uint32_t n)
{
    const JNode *x = jj_at(jb->g, n);
    const JVObj *v = x->op == J_VOBJ ? vs_of(jb, b, x->aux) : NULL;

    return v != NULL && v->real != JN_NONE ? v->real : n;
}

/* Allocate `n` at the end of the predecessor `e`, unless it is in memory there. 1: something was done. */
static int real_there(JB *jb, const PEdge *e, uint32_t n)
{
    const JNode *x = jj_at(jb->g, n);
    Inst *in = jb->inst;
    uint32_t cur = jb->cur, ver[E_NCLASS], *env = in->env;
    JVState s;
    JVObj *v;
    int eff = jb->effect, dirty = jb->dirty, dead = jb->dead;

    if (x->op != J_VOBJ || ((v = vs_of(jb, e->from, x->aux)) != NULL && v->real != JN_NONE) || jb->g->failed)
        return 0;
    memcpy(ver, jb->ver, sizeof(ver));
    s = vs_fork(jb);
    jb_enter(jb, e->from);
    jb->dead = 0;
    if (e->env != NULL)
        in->env = e->env;
    jb_materialise(jb, n);
    jb_end_block(jb);
    in->env = env;
    jb->cur = cur;
    jb->effect = eff;
    jb->dirty = dirty;
    jb->dead = dead;
    memcpy(jb->ver, ver, sizeof(ver));
    vs_back(jb, &s);
    jb->snap_pre = jb->snap_pos = JN_NONE;
    return 1;
}

/* One value per predecessor: when they are not the same object everywhere, they are values in memory. */
static int real_mixed(JB *jb, VSet *s, const PEdge *e, uint32_t n, const uint32_t *vals, uint32_t step, uint32_t at)
{
    uint32_t k;
    int done = 0;

#define VAL(k) (step ? vals[(k) * step + at] : e[k].env[at])
    for (k = 1; k < n && VAL(k) == VAL(0); k++)
        ;
    if (k == n)
        vs_add(jb, s, VAL(0));
    else
        for (k = 0; k < n; k++)
            done |= real_there(jb, &e[k], VAL(k));
#undef VAL
    return done;
}

/*
 * Before the ends of `e` are joined: an object has to be the same kind of thing on every path. Where it is in memory on some of them, or was
 * given other fields, it is allocated on the others; so is what is one of several values of a register. What nothing names is left out.
 * `live`: what is read of `in`'s registers there; NULL: `e` has no registers of its own. `vals`: one more value, or NULL.
 */
static void vs_settle(JB *jb, Inst *in, const PEdge *e, uint32_t n, const uint64_t *live, const uint32_t *vals)
{
    JGraph *g = jb->g;
    VSet *s = &jb->vset;
    uint32_t i, k, total = in->fn->nenv;
    int again;

    for (k = 0, i = 0; k < n; k++)
        i |= jb->bvs[e[k].from].n;
    s->n = 0;
    if (i == 0)
        return;
    do {
        again = 0;
        memset(s, 0, sizeof(*s));
        if (e[0].env != NULL) {
            for (i = 0; i < total; i++)
                if (live == NULL || (live[i >> 6] >> (i & 63) & 1))
                    again |= real_mixed(jb, s, e, n, NULL, 0, i);
        } else {
            for (i = 0; i < total; i++)
                if (jj_at(g, in->env[i])->op == J_VOBJ && env_live(jb, NULL, in, i))
                    vs_add(jb, s, in->env[i]);
        }
        if (vals != NULL)
            again |= real_mixed(jb, s, e, n, vals, 1, 0);
        vs_around(jb, s, in);
        for (i = 0; i < s->n && !g->failed; i++) {
            uint32_t id = s->todo[i], f, node, nreal = 0, same = 1, gone = 0;
            const JVObj *v0 = vs_of(jb, e[0].from, id);

            for (k = 0; k < n; k++) {
                const JVObj *v = vs_of(jb, e[k].from, id);

                if (v == NULL || v0 == NULL) {
                    gone = 1;
                    break;
                }
                nreal += v->real != JN_NONE;
                same &= v->shape == v0->shape && v->n == v0->n;
            }
            if (gone) {
                /* only a register nobody reads any more names it */
                s->in[id] = 2;
                s->todo[i--] = s->todo[--s->n];
                continue;
            }
            if (nreal == n)
                continue;
            node = v0->node;
            if (nreal != 0 || !same) {
                for (k = 0; k < n; k++)
                    again |= real_there(jb, &e[k], node);
                continue;
            }
            for (f = 0; f < v0->n; f++) {
                for (k = 1; k < n && vs_of(jb, e[k].from, id)->f[f] == vs_of(jb, e[0].from, id)->f[f]; k++)
                    ;
                if (k == n) {
                    vs_add(jb, s, vs_of(jb, e[0].from, id)->f[f]);
                    continue;
                }
                for (k = 0; k < n; k++) {
                    const JVObj *v = vs_of(jb, e[k].from, id);

                    if (v->real == JN_NONE)
                        again |= real_there(jb, &e[k], v->f[f]);
                }
            }
        }
    } while (again && !g->failed);
}

/* ---- shapes ---- */

void jb_know_shape(JB *jb, uint32_t obj, uint32_t shape)
{
    JKnow *k = &jb->know[jb->nknow++ & (JB_KNOW - 1)];

    k->node = jb_res(jb, obj);
    k->shape = shape;
    k->ver = jb->ver[0];
    k->block = jb->cur;
}

void jb_know_fn(JB *jb, uint32_t node, const void *bc)
{
    JKnowFn *k = &jb->kfn[jb->nkfn++ & (JB_KNOW - 1)];

    k->node = node;
    k->bc = bc;
}

static int known_shape(JB *jb, uint32_t obj)
{
    uint32_t i, n = jb->nknow < JB_KNOW ? jb->nknow : JB_KNOW;

    obj = jb_res(jb, obj);
    for (i = 1; i <= n; i++) {
        JKnow *k = &jb->know[(jb->nknow - i) & (JB_KNOW - 1)];
        if (k->node == obj && k->ver == jb->ver[0] && dominates(jb, k->block, jb->cur))
            return (int)k->shape;
    }
    return -1;
}

static void check_shape(JB *jb, uint32_t obj, int shape)
{
    int ks = known_shape(jb, obj);

    if (ks == shape)
        return;
    if (ks >= 0) {
        jb_exit(jb, jb->aelem ? JX_TYPE : JX_SHAPE);
        return;
    }
    jb_check(jb, J_CHECK_SHAPE, R_NONE, 0, obj, JN_NONE, (uint32_t)shape, jb->aelem ? JX_TYPE : JX_SHAPE);
    jb_know_shape(jb, obj, (uint32_t)shape);
}

static void slot_fact(JB *jb, uint32_t obj, uint32_t off, uint32_t val);

/* What the property's place `off` counts from: the object itself, or the address it has there */
uint32_t props_of(JB *jb, uint32_t obj, uint32_t off)
{
    return (off & JJ_AWAY) == 0 ? obj : jb_node(jb, J_LOAD_PROPS, R_PTR, 0, obj, JN_NONE, JN_NONE, off & (JJ_AWAY | JJ_AWAY_FN));
}

static uint32_t load_slot(JB *jb, uint32_t obj, uint32_t off)
{
    uint32_t i, n = jb->nslot < JB_KNOW ? jb->nslot : JB_KNOW, p;

    for (i = 1; i <= n; i++) {
        JSlotFact *s = &jb->slot[(jb->nslot - i) & (JB_KNOW - 1)];
        if (s->obj == obj && s->off == off && s->ver == jb->ver[1] && dominates(jb, s->block, jb->cur))
            return s->val;
    }
    p = jb_node(jb, J_LOAD_SLOT, R_TAG, JT_ANY, props_of(jb, obj, off), obj, JN_NONE, off);
    if (!jb->g->failed)
        slot_fact(jb, obj, off, p);         /* a store to another field does not end it (store_slot) */
    return p;
}

static void slot_fact(JB *jb, uint32_t obj, uint32_t off, uint32_t val)
{
    JSlotFact *s = &jb->slot[jb->nslot++ & (JB_KNOW - 1)];

    s->obj = obj;
    s->off = off;
    s->val = val;
    s->ver = jb->ver[1];
    s->block = jb->cur;
}

/* A store ends what is known about that offset of any object, and nothing else. */
static void store_slot(JB *jb, uint32_t obj, uint32_t off, uint32_t val)
{
    JSlotFact keep[16];
    uint32_t i, n = jb->nslot < JB_KNOW ? jb->nslot : JB_KNOW, nk = 0, ov = jb->ver[1];

    for (i = 1; i <= n && nk < 16; i++) {
        JSlotFact *s = &jb->slot[(jb->nslot - i) & (JB_KNOW - 1)];
        if (s->ver == ov && s->off != off && dominates(jb, s->block, jb->cur))
            keep[nk++] = *s;
    }
    jb_node(jb, J_STORE_SLOT, R_NONE, 0, obj, val, JN_NONE, off);
    while (nk-- > 0)
        slot_fact(jb, keep[nk].obj, keep[nk].off, keep[nk].val);
    slot_fact(jb, obj, off, val);
}

/* ---- control flow ---- */

static PB *pb_of(JB *jb, Inst *in, uint32_t pc) { return &in->pb[in->fn->scan->idx[pc]]; }

void jb_end_block(JB *jb)
{
    memcpy(jb->g->b.v[jb->cur].ver, jb->ver, sizeof(jb->ver));
    vs_keep(jb, jb->cur);
}

/* Go on in block `b` with what was known when it was last left, or made. */
void jb_enter(JB *jb, uint32_t b)
{
    jb->cur = b;
    memcpy(jb->ver, jb->g->b.v[b].ver, sizeof(jb->ver));
    vs_load(jb, b);
    jb->snap_pre = jb->snap_pos = JN_NONE;
}

/* The current block goes on at `pc` of the current function. */
/* Control goes from the instruction at `from_pc` to `pc`; -1: it comes in from the front. */
static void edge_to(JB *jb, uint32_t pc, int32_t from_pc)
{
    Inst *in = jb->inst;
    PEdge e;
    uint32_t total = in->fn->nenv, *keep = NULL;

    if (jb->cur == JN_NONE || jb->g->failed || jb->dead)
        return;
    if (in->bare && in->fn->scan->cap != NULL) {
        /* a cell made for this edge is not there on the other way out of a branch */
        keep = jj_alloc_raw(jb->g->a, total * sizeof(uint32_t) + 4);
        if (keep == NULL) {
            jb_fail(jb, "memory");
            return;
        }
        memcpy(keep, in->env, total * sizeof(uint32_t));
        jf_cells_for(jb, in, pc);
    }
    patch_point(jb, pc);
    e.from = jb->cur;
    e.env = jj_alloc(jb->g->a, total * sizeof(uint32_t) + 4);
    if (e.env == NULL) {
        jb_fail(jb, "memory");
        return;
    }
    memcpy(e.env, in->env, total * sizeof(uint32_t));
    if (keep != NULL)
        memcpy(in->env, keep, total * sizeof(uint32_t));
    jb_end_block(jb);
    if (from_pc >= 0 && jb_pos(in->fn->scan, in->fn->scan->idx[pc]) <= jb_pos(in->fn->scan, in->fn->scan->idx[from_pc])) {
        int k;
        for (k = in->nloops; k-- > 0;)
            if (in->loops[k].header_pc == pc)
                break;
        if (k >= 0) {
            if (in->loops[k].ctl != in->ctl)
                jb_fail(jb, "control stack");
            if (!jj_push(jb->g->a, &in->loops[k].back, e))
                jb_fail(jb, "memory");
        } else if (in->parent == NULL && jb->g->in->osr_pc != JJ_NO_OSR) {
            /* the code was entered inside this loop: from here on the whole loop is translated once more, now from its start */
            JLate t;

            t.pc = pc;
            t.e = e;
            if (!jj_push(jb->g->a, &in->late, t))
                jb_fail(jb, "memory");
        } else {
            jb_fail(jb, "back edge without a loop");
        }
    } else {
        PB *pb = pb_of(jb, in, pc);

        if (pb->e.n != 0 && pb->ctl != in->ctl)
            jb_fail(jb, "control stack");
        pb->ctl = in->ctl;
        if (!jj_push(jb->g->a, &pb->e, e))
            jb_fail(jb, "memory");
    }
    jb->cur = JN_NONE;
}

void jb_edge(JB *jb, uint32_t pc, int32_t from_pc) { edge_to(jb, pc, from_pc); }
void jb_bump_cells(JB *jb) { bump(jb, E_CELL); }

static void set_preds(JB *jb, uint32_t b, const PEdge *e, uint32_t n)
{
    JGraph *g = jb->g;
    uint32_t i;

    g->b.v[b].preds = g->pool.n;
    g->b.v[b].npreds = n;
    for (i = 0; i < n; i++)
        jj_push(g->a, &g->pool, e[i].from);
}

/* Append a jump to `to` to the open block `from`. */
static void jump_from(JB *jb, uint32_t from, uint32_t to)
{
    uint32_t save = jb->cur;

    jb->cur = from;
    jb_raw(jb, J_JUMP, R_NONE, 0, JN_NONE, JN_NONE, JN_NONE, 0);
    jb->g->b.v[from].succ[0] = to;
    jb->cur = save;
}

/* The form of `n` wanted by a merge, computed at the end of block `b`. Never leaves the code. */
static uint32_t conv_in(JB *jb, uint32_t b, uint32_t n, int rep)
{
    uint32_t save = jb->cur, r = n, ver[E_NCLASS];

    if (jj_at(jb->g, n)->rep == rep)
        return n;
    memcpy(ver, jb->ver, sizeof(ver));
    memcpy(jb->ver, jb->g->b.v[b].ver, sizeof(ver));
    jb->cur = b;
    if (rep == R_F64)
        r = jb_dbl(jb, n);
    else
        r = jb_tag(jb, n);
    jb->cur = save;
    memcpy(jb->ver, ver, sizeof(ver));
    return r;
}

static int merge_rep(int a, int b)
{
    if (a == b)
        return a;
    if ((a == R_I32 && b == R_F64) || (a == R_F64 && b == R_I32))
        return R_F64;
    return R_TAG;
}

/* One value for several predecessors: the common node, or a PHI in the current block. */
static uint32_t merge_values(JB *jb, const PEdge *e, uint32_t n, const uint32_t *vals)
{
    JGraph *g = jb->g;
    uint32_t i, start, id, few[64], own[64], *tmp = few, *at = own;
    int rep, type, same = 1;

    for (i = 1; i < n; i++)
        same &= vals[i] == vals[0];
    if (same)
        return vals[0];
    if (n > 64 && ((tmp = jj_alloc_raw(g->a, n * sizeof(tmp[0]))) == NULL || (at = jj_alloc_raw(g->a, n * sizeof(at[0]))) == NULL))
        return jb_fail(jb, "memory"), 0;
    for (i = 0, same = 1; i < n; i++) {
        at[i] = vs_there(jb, e[i].from, vals[i]);       /* in memory on every path by now */
        same &= at[i] == at[0];
    }
    if (same)
        return at[0];
    vals = at;
    rep = jj_at(g, vals[0])->rep;
    type = jj_at(g, vals[0])->type;
    for (i = 1; i < n; i++) {
        rep = merge_rep(rep, jj_at(g, vals[i])->rep);
        type |= jj_at(g, vals[i])->type;
    }
    if (rep == R_PTR || rep == R_NONE)
        return jb_fail(jb, "merge"), 0;
    for (i = 0; i < n; i++)
        tmp[i] = conv_in(jb, e[i].from, vals[i], rep);
    start = g->pool.n;
    for (i = 0; i < n; i++)
        jj_push(g->a, &g->pool, tmp[i]);
    id = jb_raw(jb, J_PHI, rep, type, start, n, JN_NONE, 0);
    return id;
}

/* The state behind a join, after vs_settle: fields that differ get a PHI. The new block is current. */
static void vs_merge(JB *jb, const PEdge *e, uint32_t n)
{
    JGraph *g = jb->g;
    const VSet *s = &jb->vset;
    const JVState *s0 = &jb->bvs[e[0].from];
    uint32_t i, k, f, id, few[64], *vals = few;
    int same = 1;

    if (g->failed)
        return;
    for (k = 1; k < n; k++)
        same &= jb->bvs[e[k].from].ver == s0->ver;
    if (same) {
        vs_back(jb, s0);
        return;
    }
    if (n > 64 && (vals = jj_alloc_raw(g->a, n * sizeof(vals[0]))) == NULL) {
        jb_fail(jb, "memory");
        return;
    }
    jb->vs = NULL;
    jb->nvs = 0;
    jb->vshared = 0;
    jb_vchanged(jb);
    if (s->n == 0)
        return;
    vs_own(jb, jb->nvid);
    for (i = 0; i < s->n && !g->failed; i++) {
        JVObj *v0, *w;

        id = s->todo[i];
        v0 = vs_of(jb, e[0].from, id);
        for (k = 1; k < n && vs_of(jb, e[k].from, id) == v0; k++)
            ;
        jb->vs[id] = v0;
        if (k == n)
            continue;
        w = jj_alloc_raw(g->a, sizeof(*w));
        if (w == NULL) {
            jb_fail(jb, "memory");
            return;
        }
        *w = *v0;
        w->epoch = jb->epoch;
        jb->vs[id] = w;
        if (v0->real != JN_NONE) {
            for (k = 0; k < n; k++)
                vals[k] = vs_of(jb, e[k].from, id)->real;
            w->real = merge_values(jb, e, n, vals);
            continue;
        }
        for (f = 0; f < v0->n && !g->failed; f++) {
            for (k = 0; k < n; k++)
                vals[k] = vs_of(jb, e[k].from, id)->f[f];
            w->f[f] = merge_values(jb, e, n, vals);
        }
    }
}

/* ---- and in loops ---- */

#define VF_MEMORY 0xfffeu           /* in place of a field: the object itself has to be in memory */

/* What an earlier try found out about field `f` of the object in the loop at `pc`: the form it needs there, or 0. */
static uint32_t vnote_key(const Inst *in, const JVObj *v) { return in->key * 0x9e3779b1u ^ v->key * 31u ^ v->seq << 24; }

static int vnoted(JB *jb, const Inst *in, uint32_t pc, const JVObj *v, uint32_t f)
{
    uint32_t key = vnote_key(in, v), at = pc << 16 ^ v->pc;
    int k, rep = 0;

    for (k = 0; k < jb->nwiden; k++)
        if (jb->widen[k].key == key && jb->widen[k].pc == at && jb->widen[k].idx == (0x10000u | f))
            rep = jb->widen[k].rep;
    return rep;
}

static void vnote(JB *jb, const Inst *in, uint32_t pc, const JVObj *v, uint32_t f, int rep)
{
    if (jb->nwiden == JB_WIDEN) {
        jb_fail(jb, "too many loop variables");
        return;
    }
    jb->widen[jb->nwiden].key = vnote_key(in, v);
    jb->widen[jb->nwiden].pc = pc << 16 ^ v->pc;
    jb->widen[jb->nwiden].idx = 0x10000u | f;
    jb->widen[jb->nwiden++].rep = rep;
    jb->again = 1;
}

/*
 * In front of a loop. An object without memory goes into it as it is, and its fields are taken to stay the same: the end of the loop finds
 * out which do not, and the graph is built again with a PHI for those. One that gets into memory in the loop is allocated before it.
 */
static void vs_loop_in(JB *jb, Inst *in, uint32_t pc, const uint64_t *live)
{
    JGraph *g = jb->g;
    PEdge e;
    uint32_t i, f;
    int again;

    if (jb->nvs == 0 || g->failed)
        return;
    e.from = jb->cur;
    e.env = in->env;
    do {
        again = 0;
        jb_end_block(jb);
        vs_settle(jb, in, &e, 1, live, NULL);
        for (i = 0; i < jb->vset.n && !g->failed && !again; i++) {
            const JVObj *v = jb->vs[jb->vset.todo[i]];

            if (v->real != JN_NONE)
                continue;
            if (vnoted(jb, in, pc, v, VF_MEMORY)) {
                jb_materialise(jb, v->node);
                again = 1;
                continue;
            }
            for (f = 0; f < v->n; f++) {
                int want = vnoted(jb, in, pc, v, f), rep;
                uint32_t x = v->f[f], node = v->node;

                if (want == 0)
                    continue;
                if (jj_at(g, x)->op == J_VOBJ) {
                    if (jb_res(jb, x) == x)
                        again = 1;          /* what it names gets into memory, which may be named elsewhere */
                    x = jb_materialise(jb, x);
                }
                rep = jj_at(g, x)->rep;
                if (want == R_F64 && rep == R_I32)
                    x = jb_dbl(jb, x);
                else if (want != rep)
                    x = jb_tag(jb, x);
                if (g->failed)
                    return;
                if (jb_virt(jb, node) == NULL)
                    break;                  /* it was part of what the field names */
                if (x != jb_virt(jb, node)->f[f]) {
                    JVObj *w = vs_own1(jb, jj_at(g, node)->aux);

                    if (w == NULL)
                        return;
                    w->f[f] = x;
                    jb_vchanged(jb);
                }
                v = jb_virt(jb, node);
            }
        }
    } while (again && !g->failed);
    /* what nothing names in the loop or after it is gone */
    if (g->failed)
        return;
    vs_own(jb, jb->nvs);
    for (i = 0; i < jb->nvs && !g->failed; i++)
        if (jb->vset.in[i] != 1)
            jb->vs[i] = NULL;
}

/* At the start of the loop's first block. */
static void vs_loop_phis(JB *jb, Inst *in, BLoop *l)
{
    JGraph *g = jb->g;
    JVState s;
    uint32_t i, f;

    for (i = 0; i < jb->nvs && !g->failed; i++) {
        JVObj *v = jb->vs[i];

        if (v == NULL || v->real != JN_NONE)
            continue;
        for (f = 0; f < v->n && !g->failed; f++) {
            LVPhi p;
            uint32_t start = g->pool.n;
            int rep;

            if (!vnoted(jb, in, l->header_pc, v, f))
                continue;
            jj_push(g->a, &g->pool, v->f[f]);
            jj_push(g->a, &g->pool, JN_NONE);
            rep = jj_at(g, v->f[f])->rep;
            if (rep == R_OBJ)
                rep = R_TAG;
            p.id = i;
            p.field = f;
            p.in = JN_NONE;
            p.node = jb_raw(jb, J_PHI, rep, rep == R_TAG ? JT_ALL : rep == R_F64 ? JT_NUM : rep == R_I32 ? JT_INT : JT_BOOL, start, 1, JN_NONE, 0);
            if ((v = vs_own1(jb, i)) == NULL)
                return;
            v->f[f] = p.node;
            jb_vchanged(jb);
            jj_push(g->a, &l->vphis, p);
        }
    }
    s = vs_fork(jb);
    l->vs = s.vs;
    l->nvs = s.n;
}

/* At the end of the loop: what goes round has to have the form it had at the start. */
static void vs_loop_out(JB *jb, Inst *in, BLoop *l)
{
    JGraph *g = jb->g;
    uint32_t i, f, k;

    if (g->failed)
        return;
    for (i = 0; i < l->phis.n && !g->failed; i++)
        if (jj_at(g, in->env[l->phis.v[i].idx])->op == J_VOBJ)
            jb_materialise(jb, in->env[l->phis.v[i].idx]);
    for (i = 0; i < l->vphis.n && !g->failed; i++) {
        const JVObj *v = l->vphis.v[i].id < jb->nvs ? jb->vs[l->vphis.v[i].id] : NULL;

        f = l->vphis.v[i].field;
        if (v != NULL && v->real == JN_NONE && f < v->n && jj_at(g, v->f[f])->op == J_VOBJ)
            jb_materialise(jb, v->f[f]);
    }
    for (i = k = 0; i < l->nvs && !g->failed; i++) {
        const JVObj *h = l->vs[i], *v = i < jb->nvs ? jb->vs[i] : NULL;

        if (h == NULL || h->real != JN_NONE)
            continue;
        for (; k < l->vphis.n && l->vphis.v[k].id < i; k++)
            ;
        if (v == NULL || v->real != JN_NONE || v->shape != h->shape || v->n != h->n) {
            vnote(jb, in, l->header_pc, h, VF_MEMORY, 1);
            for (; k < l->vphis.n && l->vphis.v[k].id == i; k++)
                l->vphis.v[k].in = l->vphis.v[k].node;
            continue;
        }
        for (f = 0; f < h->n && !g->failed; f++) {
            uint32_t x = jb_res(jb, v->f[f]);
            int have = jj_at(g, x)->rep, want;

            if (k < l->vphis.n && l->vphis.v[k].id == i && l->vphis.v[k].field == f) {
                want = jj_at(g, l->vphis.v[k].node)->rep;
                if (want == R_TAG && have != R_TAG) {
                    x = jb_tag(jb, x);
                } else if (want == R_F64 && have == R_I32) {
                    x = jb_dbl(jb, x);
                } else if (want != have) {
                    vnote(jb, in, l->header_pc, h, f, want == R_I32 && have == R_F64 ? R_F64 : R_TAG);
                    x = l->vphis.v[k].node;
                }
                l->vphis.v[k++].in = x;
                continue;
            }
            if (v->f[f] == h->f[f] || x == h->f[f])
                continue;
            if (h->shape == JV_FUNC) {
                vnote(jb, in, l->header_pc, h, VF_MEMORY, 1);
                break;
            }
            want = merge_rep(jj_at(g, h->f[f])->rep, have);
            vnote(jb, in, l->header_pc, h, f, want == R_OBJ ? R_TAG : want);
        }
    }
}

/* Go on in the open block `b`, the only one that leads here. */
void jb_resume(JB *jb, uint32_t b)
{
    JBlock *p = &jb->g->b.v[b];

    jb->cur = b;
    block_to_end(jb, b);
    /* it may have been made inside a loop that it leaves */
    p->loop = (uint16_t)jb->loop;
    p->depth = (uint16_t)(jb->loop ? jb->depth : 0);
    jb_enter(jb, b);
}

/* Start the block several edges lead to; its registers go to `env`. `live`: the ones that matter there. */
static void merge_edges(JB *jb, Inst *in, PEdge *e, uint32_t n, const uint64_t *live, uint32_t *env)
{
    JGraph *g = jb->g;
    uint32_t i, k, b, total = in->fn->nenv, dom, undef;
    uint32_t few[64], *vals = few;
    int same[E_NCLASS];

    if (n == 1) {
        jb_resume(jb, e[0].from);
        memcpy(env, e[0].env, total * sizeof(uint32_t));
        return;
    }
    if (n > 64 && (vals = jj_alloc_raw(g->a, n * sizeof(vals[0]))) == NULL) {
        jb_fail(jb, "memory");
        return;
    }
    vs_settle(jb, in, e, n, live, NULL);
    b = jb_block(jb);
    if (g->failed)
        return;
    dom = e[0].from;
    for (k = 0; k < E_NCLASS; k++)
        same[k] = 1;
    for (i = 1; i < n; i++) {
        dom = common_dom(jb, dom, e[i].from);
        for (k = 0; k < E_NCLASS; k++)
            same[k] &= g->b.v[e[i].from].ver[k] == g->b.v[e[0].from].ver[k];
    }
    g->b.v[b].idom = dom;
    for (k = 0; k < E_NCLASS; k++)
        jb->ver[k] = same[k] ? g->b.v[e[0].from].ver[k] : ++jb->vernext;
    jb->cur = b;
    vs_merge(jb, e, n);
    for (i = 0; i < total && !g->failed; i++) {
        if (live != NULL && !(live[i >> 6] >> (i & 63) & 1)) {
            env[i] = JN_NONE;
            continue;
        }
        for (k = 0; k < n; k++)
            vals[k] = e[k].env[i];
        env[i] = merge_values(jb, e, n, vals);
    }
    undef = JN_NONE;
    for (i = 0; i < total && !g->failed; i++)
        if (env[i] == JN_NONE) {
            if (undef == JN_NONE)
                undef = jb_undef(jb);
            env[i] = undef;
        }
    set_preds(jb, b, e, n);
    for (i = 0; i < n; i++)
        jump_from(jb, e[i].from, b);
}

/* Close the open blocks `e` with jumps to a new one, which becomes current; returns the value there. */
uint32_t jb_join(JB *jb, uint32_t dom, const PEdge *e, uint32_t n, const uint32_t *vals)
{
    JGraph *g = jb->g;
    uint32_t b, r, i, k;

    if (g->failed)
        return 0;
    vs_settle(jb, jb->inst, e, n, NULL, vals);
    b = jb_block(jb);
    if (g->failed)
        return 0;
    /* often a block further down than the one the caller knows: when only one of two ways out of a test comes here */
    for (r = n != 0 ? e[0].from : dom, i = 1; i < n; i++)
        r = common_dom(jb, r, e[i].from);
    g->b.v[b].idom = r != JN_NONE ? r : dom;
    for (k = 0; k < E_NCLASS; k++) {
        int same = 1;

        for (i = 1; i < n; i++)
            same &= g->b.v[e[i].from].ver[k] == g->b.v[e[0].from].ver[k];
        jb->ver[k] = same ? g->b.v[e[0].from].ver[k] : ++jb->vernext;
    }
    jb->cur = b;
    vs_merge(jb, e, n);
    r = vals != NULL ? merge_values(jb, e, n, vals) : JN_NONE;
    set_preds(jb, b, e, n);
    for (i = 0; i < n; i++)
        jump_from(jb, e[i].from, b);
    return r;
}

/* The representation a loop variable was found to need in an earlier try. */
static int widened(JB *jb, Inst *in, uint32_t pc, uint32_t idx)
{
    int k, rep = 0;

    for (k = 0; k < jb->nwiden; k++)
        if (jb->widen[k].key == in->key && jb->widen[k].pc == pc && jb->widen[k].idx == idx)
            rep = jb->widen[k].rep;
    if (rep == 0) {
        const JJScan *sc = in->fn->scan;

        for (k = 0; k < (int)sc->loops.n; k++)
            if (sc->loops.v[k].header == pc) {
                int t = sc->loops.v[k].kind[idx];

                if (t & LK_UNSURE)
                    return 0;
                return t & LK_ANY ? R_TAG : (t & (LK_INT | LK_DBL | LK_BOOL)) == LK_DBL || t == (LK_INT | LK_DBL) ? R_F64 : 0;
            }
    }
    return rep;
}

static void widen(JB *jb, Inst *in, uint32_t pc, uint32_t idx, int rep)
{
    if (jb->nwiden == JB_WIDEN) {
        jb_fail(jb, "too many loop variables");
        return;
    }
    jb->widen[jb->nwiden].key = in->key;
    jb->widen[jb->nwiden].pc = pc;
    jb->widen[jb->nwiden].idx = idx;
    jb->widen[jb->nwiden++].rep = rep;
    jb->again = 1;
}

/* The current block becomes the preheader of the loop at `pc`: every register the loop writes gets a PHI. */
static void start_loop(JB *jb, Inst *in, uint32_t pc)
{
    JGraph *g = jb->g;
    JJScan *sc = in->fn->scan;
    JJScanLoop *sl = NULL;
    const uint64_t *live = &sc->live[sc->idx[pc] * sc->words];
    BLoop *l;
    JLoop jl;
    uint32_t pre, h, i, total = in->fn->nenv;
    int k, typed = !(in->fn->fbx[pc] & 2) && !((in->fn->flags & JFN_AOT) && (in->fn->fbx[pc] & 3));

    for (k = 0; k < (int)sc->loops.n; k++)
        if (sc->loops.v[k].header == pc)
            sl = &sc->loops.v[k];
    if (sl == NULL || in->nloops == JJ_MAX_LOOP_DEPTH || jb->depth >= JJ_MAX_LOOP_DEPTH) {
        jb_fail(jb, "loops nested too deep");
        return;
    }
    /* what the loop replaces is a value like any other */
    for (i = 0; i < total && !g->failed; i++)
        if ((live[i >> 6] >> (i & 63) & 1) && (sl->written[i >> 6] >> (i & 63) & 1) && jj_at(g, in->env[i])->op == J_VOBJ)
            in->env[i] = jb_materialise(jb, in->env[i]);
    vs_loop_in(jb, in, pc, live);
    if (g->failed || jb->dead)
        return;
    patch_point(jb, pc);
    pre = jb->cur;
    jb->pc = pc;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    jb->effect = 0;
    memset(&jl, 0, sizeof(jl));
    jl.preheader = pre;
    jl.parent = (uint32_t)jb->loop;
    jl.latch = JN_NONE;
    jl.nohoist = (in->fn->fb[pc] & JF_HOIST) != 0;
    jl.noindex = (in->fn->fbx[pc] & 4) != 0;
    /* the forms the loop variables have in the loop, computed before it */
    for (i = 0; i < total && !g->failed && !jb->dead; i++) {
        int rep, want;

        if (!(live[i >> 6] >> (i & 63) & 1) || !(sl->written[i >> 6] >> (i & 63) & 1))
            continue;
        if (is_cell(jb, in->env[i]))
            continue;
        rep = jj_at(g, in->env[i])->rep;
        want = widened(jb, in, pc, i);
        if (want != 0 && want != rep && rep != R_TAG) {
            in->env[i] = want == R_F64 && rep != R_BOOL ? jb_dbl(jb, in->env[i]) : jb_tag(jb, in->env[i]);
        } else if (rep == R_TAG && typed && want != R_TAG) {
            /* The loop only ever writes numbers of one kind to it, so it most likely holds one now. Tested here, once, it needs no test in
               the loop. When this fails, the header's feedback says so and the variable stays as it is. */
            int kd = sl->kind[i], t = jj_at(g, in->env[i])->type, again = (in->fn->fbx[pc] & 3) != 0;
            uint32_t n0 = g->n.n;

            if (kd == LK_INT && want == 0 && (t & JT_INT))
                in->env[i] = jb_int(jb, again ? jb_dbl(jb, in->env[i]) : in->env[i]);   /* the second time a whole double will do */
            else if ((kd == LK_DBL || kd == (LK_INT | LK_DBL)) && (t & JT_NUM))
                in->env[i] = jb_dbl(jb, in->env[i]);
            for (; n0 < g->n.n; n0++)
                if (g->reason[n0] == JX_TYPE)
                    g->reason[n0] = again ? JX_LOOP2 : JX_LOOP;
        }
    }
    if (jb->dead)                   /* a variable cannot have the form the loop wants: the code leaves here, and there is no loop */
        return;
    jl.snap = jb_snap_at(jb, pc);
    jb_end_block(jb);
    if (!jj_push(g->a, &g->loops, jl)) {
        jb_fail(jb, "memory");
        return;
    }
    jb->loop = (int)g->loops.n;
    jb->depth++;
    h = jb_block(jb);
    if (g->failed)
        return;
    g->loops.v[jb->loop - 1].header = h;
    g->b.v[h].idom = pre;
    jump_from(jb, pre, h);
    jb->cur = h;
    bump(jb, E_ANY);
    l = &in->loops[in->nloops++];
    memset(l, 0, sizeof(*l));
    l->header_pc = pc;
    l->end_pc = sl->end;
    l->loop = jb->loop;
    l->ctl = in->ctl;
    l->preheader = pre;
    for (i = 0; i < total && !g->failed; i++) {
        uint32_t start = g->pool.n, id;
        LPhi p;

        if (!(live[i >> 6] >> (i & 63) & 1)) {
            in->env[i] = jb_undef(jb);
            continue;
        }
        if (!(sl->written[i >> 6] >> (i & 63) & 1))
            continue;
        jj_push(g->a, &g->pool, in->env[i]);
        jj_push(g->a, &g->pool, JN_NONE);
        {
            int rep = jj_at(g, in->env[i])->rep, cell = is_cell(jb, in->env[i]);

            /* the same bits; but what an iterator walks stays an object, which the array loop asks for (iter_step) */
            if (rep == R_OBJ && !cell && (i < in->fn->nregs + in->fn->nvars + in->fn->nargs || widened(jb, in, pc, i) == R_TAG))
                rep = R_TAG;
            id = jb_raw(jb, J_PHI, rep, cell ? JT_CELL : rep == R_OBJ ? JT_OBJ : rep == R_TAG ? JT_ALL : rep == R_F64 ? JT_NUM : rep == R_I32 ? JT_INT : JT_BOOL,
                        start, 1, JN_NONE, 0);
        }
        p.idx = i;
        p.node = id;
        jj_push(g->a, &l->phis, p);
        in->env[i] = id;
    }
    vs_loop_phis(jb, in, l);
}

/* The last instruction of the innermost loop was translated: join its back edges and close the PHIs. */
static void finish_loop(JB *jb, Inst *in)
{
    JGraph *g = jb->g;
    BLoop *l = &in->loops[in->nloops - 1];
    JJScan *sc = in->fn->scan;
    const uint64_t *live = &sc->live[sc->idx[l->header_pc] * sc->words];
    uint32_t save_cur = jb->cur, save_ver[E_NCLASS], total = in->fn->nenv, i, h = g->loops.v[l->loop - 1].header;
    uint32_t *env, *save_env = in->env, id, save_pc = jb->pc;
    JVState save_vs;

    memcpy(save_ver, jb->ver, sizeof(save_ver));
    save_vs = vs_fork(jb);
    if (l->back.n != 0 && !g->failed) {
        PEdge pe[2];

        env = jj_alloc(g->a, total * sizeof(uint32_t) + 4);
        if (env == NULL) {
            jb_fail(jb, "memory");
            return;
        }
        merge_edges(jb, in, l->back.v, l->back.n, live, env);
        if (g->failed)
            return;
        in->env = env;
        jb->pc = l->header_pc;
        jb->snap_pre = jb->snap_pos = JN_NONE;
        jb->effect = 0;
        vs_loop_out(jb, in, l);
        /* the forms the header expects; a value that does not fit widens the variable and the graph is built again */
        for (i = 0; i < l->phis.n && !g->failed; i++) {
            uint32_t ph = l->phis.v[i].node, v = jb_res(jb, env[l->phis.v[i].idx]);
            int want = jj_at(g, ph)->rep, have = jj_at(g, v)->rep;

            if (want == have) {
                /* nothing to do */
            } else if (want == R_TAG) {
                v = jb_tag(jb, v);
            } else if (want == R_F64 && have == R_I32) {
                v = jb_dbl(jb, v);
            } else if (want == R_I32 && have == R_F64) {
                widen(jb, in, l->header_pc, l->phis.v[i].idx, R_F64), v = ph;
            } else {
                widen(jb, in, l->header_pc, l->phis.v[i].idx, R_TAG), v = ph;
            }
            l->phis.v[i].in = v;
        }
        if (g->failed)
            return;
        i = jb_snap_at(jb, l->header_pc);
        id = jb_raw(jb, J_POLL, R_NONE, 0, JN_NONE, JN_NONE, JN_NONE, (g->loops.v[l->loop - 1].writes & (E_ANY | E_KEEP)) != 0);
        jj_at(g, id)->snap = i;
        g->reason[id] = JX_POLL;
        for (i = 0; i < l->phis.n; i++) {
            JNode *ph = jj_at(g, l->phis.v[i].node);

            g->pool.v[ph->in[0] + 1] = l->phis.v[i].in;
            ph->in[1] = 2;
        }
        for (i = 0; i < l->vphis.n; i++) {
            JNode *ph = jj_at(g, l->vphis.v[i].node);

            g->pool.v[ph->in[0] + 1] = l->vphis.v[i].in;
            ph->in[1] = 2;
        }
        jb_end_block(jb);
        g->loops.v[l->loop - 1].latch = jb->cur;
        pe[0].from = l->preheader;
        pe[1].from = jb->cur;
        set_preds(jb, h, pe, 2);
        jump_from(jb, jb->cur, h);
    } else {
        PEdge pe;

        pe.from = l->preheader;
        set_preds(jb, h, &pe, 1);
    }
    in->env = save_env;
    jb->pc = save_pc;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    jb->cur = save_cur;
    memcpy(jb->ver, save_ver, sizeof(save_ver));
    vs_back(jb, &save_vs);
    jb->loop = (int)g->loops.v[l->loop - 1].parent;
    jb->depth--;
    in->nloops--;
    if (jb->cur != JN_NONE) {
        /* what follows the loop is not part of it */
        g->b.v[jb->cur].loop = (uint16_t)jb->loop;
        g->b.v[jb->cur].depth = (uint16_t)(jb->loop ? jb->depth : 0);
        block_to_end(jb, jb->cur);
    }
}

/* Two new blocks behind a condition: the first is current afterwards, the second is returned. */
uint32_t jb_split(JB *jb, uint32_t cond, uint32_t *taken)
{
    JGraph *g = jb->g;
    uint32_t from = jb->cur, t, f;

    jb_raw(jb, J_BRANCH, R_NONE, 0, cond, JN_NONE, JN_NONE, 0);
    jb_end_block(jb);
    t = jb_block(jb);
    f = jb_block(jb);
    if (g->failed)
        return 0;
    g->b.v[from].succ[0] = t;
    g->b.v[from].succ[1] = f;
    g->b.v[t].idom = g->b.v[f].idom = from;
    memcpy(g->b.v[t].ver, jb->ver, sizeof(jb->ver));
    memcpy(g->b.v[f].ver, jb->ver, sizeof(jb->ver));
    jb->bvs[t] = jb->bvs[f] = jb->bvs[from];
    g->b.v[t].preds = g->pool.n;
    jj_push(g->a, &g->pool, from);
    g->b.v[f].preds = g->pool.n;
    jj_push(g->a, &g->pool, from);
    g->b.v[t].npreds = g->b.v[f].npreds = 1;
    *taken = t;
    return f;
}

/* What a branch on the way to the current block has found the condition to be: 1 or 0, or -1 when there was none. `a || b` tests `a` once for itself
   and, where `b` was never needed, once more for what the whole is used for. */
static int found_before(JB *jb, uint32_t cond)
{
    enum { FAR = 16 };
    const JGraph *g = jb->g;
    uint32_t b = jb->cur, i;
    int not = 0;

    for (; jj_at(jb->g, cond)->op == J_BNOT; not ^= 1)
        cond = jj_at(jb->g, cond)->in[0];
    for (i = 0; i < FAR && b != JN_NONE && b != 0; b = g->b.v[b].idom, i++) {
        const JNode *br;
        uint32_t q, c;
        int yes;

        if (g->b.v[b].npreds != 1)
            continue;
        q = g->pool.v[g->b.v[b].preds];
        if (g->b.v[q].last == JN_NONE || (br = jj_at(jb->g, g->b.v[q].last))->op != J_BRANCH || g->b.v[q].succ[0] == g->b.v[q].succ[1])
            continue;
        yes = g->b.v[q].succ[0] == b;
        for (c = br->in[0]; jj_at(jb->g, c)->op == J_BNOT; yes ^= 1)
            c = jj_at(jb->g, c)->in[0];
        if (c == cond)
            return yes ^ not;
    }
    return -1;
}

/* A conditional branch of the program. */
static void branch(JB *jb, uint32_t cond, uint32_t tgt)
{
    Inst *in = jb->inst;
    JNode *c;
    uint32_t pc = jb->pc, t, f, *env;
    const uint8_t *fb = in->fn->fb;
    int never_t = !JF_BR_TAKEN(fb, pc) && JF_BR_NEXT(fb, pc), never_f = JF_BR_TAKEN(fb, pc) && !JF_BR_NEXT(fb, pc);
    uint32_t next = jb->ins->next;
    int found;

    if (jb->cur == JN_NONE || jb->g->failed || jb->dead)
        return;
    if (in->fn->flags & JFN_AOT)
        never_t = never_f = 0;
    if (jb->g->in->count == 2 && in->parent == NULL && jb->g->in->osr_pc != JJ_NO_OSR && jb->g->in->osr_pc != 0 && in->fn->cnt != NULL &&
        in->fn->cnt[pc] > JJ_ONCE) {
        /* code entered at a loop of a function that ran once: what comes behind the loop runs once too, and is left to the interpreter. The next
           loop has its own code. What is there may not even exist yet when this loop begins. */
        never_t |= in->fn->cnt[tgt] <= 1;
        never_f |= !never_t && in->fn->cnt[next] <= 1;
    }
    c = jj_at(jb->g, cond);
    if (c->op == J_CONST_BOOL) {
        edge_to(jb, c->aux ? tgt : next, pc);
        return;
    }
    found = found_before(jb, cond);
    if (found >= 0) {
        edge_to(jb, found ? tgt : next, pc);
        return;
    }
    env = in->env;
    f = jb_split(jb, cond, &t);
    if (jb->g->failed)
        return;
    jb->cur = t;
    if (never_t) {
        /* its state is the one before this instruction, unless the instruction did something first */
        if (!jb->effect && !jb->dirty) {
            jb_exit(jb, JX_COLD);
            jb->g->b.v[t].cold = 1;
            jb->cur = JN_NONE;
        }
    }
    jb->dead = 0;
    {
        int d = jb->dirty;
        edge_to(jb, tgt, pc);
        jb->dirty = d;
    }
    jb_enter(jb, f);
    if (never_f && !jb->effect && !jb->dirty) {
        jb_exit(jb, JX_COLD);
        jb->g->b.v[f].cold = 1;
        jb->dead = 0;
        jb->cur = JN_NONE;
        return;
    }
    in->env = env;
    /* falls through in block f */
}

/* A name below a direct `eval`: when the object of the variables that evals declared has it, its value goes to `d` and control to `tgt`. The object
   that is `this` of a call goes to `self`, or -1. Otherwise nothing changes. */
static void eval_name(JB *jb, int d, int self, int obj, uint32_t atom, uint32_t tgt)
{
    Inst *in = jb->inst;
    uint32_t a[2], r, miss, hit, *env, total = in->fn->nenv, o;
    int dirty;

    a[0] = o = jf_load_reg(jb, in, (uint32_t)obj);
    a[1] = jb_num(jb, atom);
    r = jb_call(jb, J_CALL_H, JH_EVAL_NAME, R_TAG, JT_ALL, 2, a);
    if (jb->g->failed || jb->dead)
        return;
    jb->effect = 1;
    env = jj_alloc_raw(jb->g->a, total * sizeof(uint32_t) + 4);
    if (env == NULL) {
        jb_fail(jb, "memory");
        return;
    }
    hit = jb_split(jb, jb_node(jb, J_TAGCMP, R_BOOL, JT_BOOL, r, JN_NONE, JN_NONE, JJ_TAG_UNINIT), &miss);
    if (jb->g->failed)
        return;
    memcpy(env, in->env, total * sizeof(uint32_t));
    jb->cur = hit;
    jb->g->b.v[hit].cold = 1;
    dirty = jb->dirty;
    if (self >= 0)
        jf_store_reg(jb, in, (uint32_t)self, jb->ins->op == ROP_with_get_ref ? o : jb_undef(jb));
    jf_store_reg(jb, in, (uint32_t)d, jb_node(jb, J_UNHOLE, R_TAG, JT_ANY, r, JN_NONE, JN_NONE, 0));
    edge_to(jb, tgt, jb->pc);
    jb->dirty = dirty;
    if (jb->g->failed)
        return;
    memcpy(in->env, env, total * sizeof(uint32_t));
    jb_enter(jb, miss);
}

/* ---- operators ---- */

static uint32_t helper_binary(JB *jb, int sub, uint32_t a, uint32_t b)
{
    enum { PRIM = JT_NUM | JT_STR | JT_UNDEF | JT_NULL | JT_BOOL };
    uint32_t args[3];
    int type = sub == REG_BIN_ADD ? JT_NUM | JT_STR | JT_OTHER : JT_NUM | JT_OTHER;
    int sa = jj_at(jb->g, a)->type == JT_STR, sb = jj_at(jb->g, b)->type == JT_STR, how = J_CALL_H;

    if (sub == REG_BIN_ADD && !sa && !sb && !jb->effect && (jb->inst->fn->fb[jb->pc] & (JF_NONNUM | JF_TYPE)) == JF_NONNUM) {
        /* something else than numbers was added here: nearly always a string to the end of a string */
        uint32_t *o = (jj_at(jb->g, a)->type & JT_STR) ? &a : &b;

        if (jj_at(jb->g, *o)->rep == R_TAG && (jj_at(jb->g, *o)->type & JT_STR)) {
            *o = jb_check(jb, J_CHECK_TEXT, R_TAG, JT_STR, *o, JN_NONE, 0, JX_TYPE);
            sa = o == &a, sb = !sa;
        }
    }

    if (sub == REG_BIN_ADD && (sa || sb)) {
        /* what is joined to a string is hardly ever an object: when it is known not to be, a chain of these is made in one go */
        uint32_t *o = sa ? &b : &a;

        type = JT_STR;
        if ((jj_at(jb->g, *o)->type & ~PRIM) && jj_at(jb->g, *o)->rep == R_TAG && (jj_at(jb->g, *o)->type & PRIM) && !jb->effect &&
            !(jb->inst->fn->fb[jb->pc] & JF_TYPE))
            *o = jb_check(jb, J_CHECK_PRIM, R_TAG, jj_at(jb->g, *o)->type & PRIM, *o, JN_NONE, 0, JX_TYPE);
        if (!((jj_at(jb->g, a)->type | jj_at(jb->g, b)->type) & ~PRIM))
            jb->g->feats |= GF_JOIN, how = J_CALL_P;
    }
    args[0] = a;
    args[1] = b;
    args[2] = jb_num(jb, (uint32_t)sub);
    if (sub == REG_BIN_ADD && sa && sb && jb->g->lay->no_text != NULL) {
        /* a string and the empty one */
        int k;

        for (k = 0; k < 2; k++) {
            const JNode *c = jj_at(jb->g, args[k]);

            if (c->op == J_CONST && c->rep == R_TAG &&
                jb->g->consts.v[c->aux] == ((uint64_t)JJ_TAG_STRING << 48 | (uint64_t)(uintptr_t)jb->g->lay->no_text) &&
                jj_at(jb->g, args[!k])->rep == R_TAG)
                return args[!k];
        }
    }
    return jb_call(jb, how, JH_BINARY, R_TAG, type, 3, args);
}

static int may_be(JB *jb, uint32_t n, int t) { return (jj_at(jb->g, n)->type & t) != 0; }

/* The range test that lets a product lose its exits: neither factor can make -0 or pass 2^31. */
static int small_nonneg(JB *jb, uint32_t n, int64_t *max)
{
    JNode *x = jj_at(jb->g, n);
    int32_t c;

    if (is_i32c(jb, n, &c)) {
        *max = c;
        return c >= 0;
    }
    if (x->op == J_IAND && is_i32c(jb, x->in[1], &c) && c >= 0) {
        *max = c;
        return 1;
    }
    if (x->op == J_ISHR && is_i32c(jb, x->in[1], &c) && (c & 31) > 0) {
        *max = (int64_t)(0xffffffffu >> (c & 31));
        return 1;
    }
    if (x->op == J_LOAD_COUNT || x->op == J_STR_LEN) {
        *max = INT32_MAX;
        return 1;
    }
    return 0;
}

static uint32_t int_arith(JB *jb, int sub, uint32_t a, uint32_t b)
{
    int32_t x, y;
    int64_t ma, mb, r;
    int ca = is_i32c(jb, a, &x), cb = is_i32c(jb, b, &y);

    if (ca && cb) {
        r = sub == REG_BIN_ADD ? (int64_t)x + y : sub == REG_BIN_SUB ? (int64_t)x - y : (int64_t)x * y;
        if (r == (int32_t)r && !(sub == REG_BIN_MUL && r == 0 && (x < 0 || y < 0)))
            return jb_i32(jb, (int32_t)r);
        return jb_f64(jb, sub == REG_BIN_ADD ? (double)x + y : sub == REG_BIN_SUB ? (double)x - y : (double)x * y);
    }
    if ((sub == REG_BIN_ADD || sub == REG_BIN_SUB) && cb && y == 0)
        return a;
    if (sub == REG_BIN_ADD && ca && x == 0)
        return b;
    if (sub == REG_BIN_MUL && cb && y == 1)
        return a;
    if (small_nonneg(jb, a, &ma) && small_nonneg(jb, b, &mb)) {
        if (sub == REG_BIN_ADD && ma + mb <= INT32_MAX)
            return jb_node(jb, J_IADDW, R_I32, JT_INT, a, b, JN_NONE, 0);
        if (sub == REG_BIN_SUB)
            return jb_node(jb, J_ISUBW, R_I32, JT_INT, a, b, JN_NONE, 0);
        if (sub == REG_BIN_MUL && (ma == 0 || mb <= INT32_MAX / ma))
            return jb_node(jb, J_IMULW, R_I32, JT_INT, a, b, JN_NONE, 0);
    }
    return jb_check(jb, sub == REG_BIN_ADD ? J_IADD : sub == REG_BIN_SUB ? J_ISUB : J_IMUL, R_I32, JT_INT, a, b, 0, JX_OVERFLOW);
}

/* Rounding to a whole number: 0 to nearest even, 1 down, 2 up, 3 towards zero. */
uint32_t jb_round(JB *jb, int mode, uint32_t a)
{
    static const uint8_t helper[] = { JH_RINT, JH_FLOOR, JH_CEIL, JH_TRUNC };

    if (jb->g->lay->has_sse41)
        return jb_node(jb, J_FROUND, R_F64, JT_NUM, a, JN_NONE, JN_NONE, (uint32_t)mode);
    return jb_node(jb, J_FCALL, R_F64, JT_NUM, a, JN_NONE, JN_NONE, helper[mode]);
}

uint32_t jb_fcall2(JB *jb, int helper, uint32_t a, uint32_t b)
{
    return jb_node(jb, J_FCALL, R_F64, JT_NUM, a, b, JN_NONE, (uint32_t)helper);
}

static uint32_t shr_result(JB *jb, uint32_t n, int fb)
{
    if (fb & JF_OVERFLOW)
        return jb_node(jb, J_U32_TO_F64, R_F64, JT_NUM, n, JN_NONE, JN_NONE, 0);
    return jb_check(jb, J_CHECK_NONNEG, R_I32, JT_INT, n, JN_NONE, 0, JX_OVERFLOW);
}

/* Only numbers, null, undefined and booleans were operands here, at least one of them no number. */
static int only_prims(JB *jb, int fb, uint32_t a, uint32_t b)
{
    enum { BITS = JT_NUM | JT_UNDEF | JT_NULL | JT_BOOL };

    return (fb & (JF_NONNUM | JF_TYPE | JF_REFS)) == JF_NONNUM && !jb->effect && jj_at(jb->g, a)->rep != R_OBJ && jj_at(jb->g, b)->rep != R_OBJ &&
           may_be(jb, a, BITS) && may_be(jb, b, BITS);
}

/* Such a value as a double. `loose`: for an == with a number, which null does not equal: it gives NaN as undefined does. */
static uint32_t prim_num(JB *jb, uint32_t n, int loose)
{
    JNode *x = jj_at(jb->g, n);

    if (x->rep != R_TAG || !(x->type & ~JT_NUM))
        return jb_dbl(jb, n);
    if (!(x->type & ~JT_NULLISH) && (loose || !(x->type & ~JT_UNDEF) || !(x->type & ~JT_NULL)))
        return jb_f64(jb, loose || !(x->type & ~JT_UNDEF) ? NAN : 0.0);
    if (x->op == J_CONST && !(x->type & ~JT_BOOL))
        return jb_f64(jb, (double)(jb->g->consts.v[x->aux] & 1));
    return jb_check(jb, J_TO_NUM, R_F64, JT_NUM, n, JN_NONE, (uint32_t)loose, JX_TYPE);
}

/* a ** b of two constants, when the result is a whole number that a double holds: `2 ** 32`. JN_NONE: any other. */
static uint32_t whole_power(JB *jb, uint32_t a, uint32_t b)
{
    double x, y, r = 1;

    if (!is_f64c(jb, a, &x) || !is_f64c(jb, b, &y) || !(y >= 0 && y <= 53) || y != (int)y || !(fabs(x) <= 4294967296.0) || x != (double)(int64_t)x)
        return JN_NONE;
    for (; y > 0; y--)
        if (fabs(r *= x) > 9007199254740992.0)
            return JN_NONE;
    return fabs(r) <= INT32_MAX && r == (int32_t)r && !(r == 0 && signbit(r)) ? jb_i32(jb, (int32_t)r) : jb_f64(jb, r);
}

/* `first`: nothing of this instruction has run yet, so a check may leave the code. */
static uint32_t arith(JB *jb, int sub, uint32_t a, uint32_t b)
{
    enum { BITS = JT_NUM | JT_UNDEF | JT_NULL | JT_BOOL };
    int fb = jb->inst->fn->fb[jb->pc];
    int ra = jj_at(jb->g, a)->rep, rb = jj_at(jb->g, b)->rep, ints;
    int sure = (ra == R_I32 || ra == R_F64) && (rb == R_I32 || rb == R_F64);        /* numbers, whatever was seen here before */
    double x, y;
    int32_t c;

    if (sub >= REG_BIN_LT && sub != REG_BIN_POW)
        return JN_NONE;
    if (!sure && sub >= REG_BIN_SHL && sub <= REG_BIN_OR && (fb & (JF_NONNUM | JF_TYPE)) == JF_NONNUM && !jb->effect && ra != R_OBJ && rb != R_OBJ &&
        may_be(jb, a, BITS) && may_be(jb, b, BITS)) {
        /* undefined and the like were seen, but no object, string or bigint */
        if (ra == R_TAG)
            a = jb_check(jb, J_TO_BITS, R_I32, JT_INT, a, JN_NONE, 0, JX_TYPE);
        if (rb == R_TAG)
            b = jb_check(jb, J_TO_BITS, R_I32, JT_INT, b, JN_NONE, 0, JX_TYPE);
    } else if (!sure && (sub == REG_BIN_ADD || sub == REG_BIN_SUB || sub == REG_BIN_MUL) && !(fb & (JF_OVERFLOW | JF_FLOAT)) && ra != R_F64 && rb != R_F64 &&
               only_prims(jb, fb, a, b)) {
        /* a count of what is true: ints, unless undefined or a fraction turns up, after which the doubles below are used */
        if (ra == R_TAG)
            a = jb_check(jb, J_TO_BITS, R_I32, JT_INT, a, JN_NONE, 1, JX_OVERFLOW);
        if (rb == R_TAG)
            b = jb_check(jb, J_TO_BITS, R_I32, JT_INT, b, JN_NONE, 1, JX_OVERFLOW);
        return jb->dead ? a : int_arith(jb, sub, jb_int(jb, a), jb_int(jb, b));
    } else if (!sure && (sub < REG_BIN_SHL || sub == REG_BIN_POW) && only_prims(jb, fb, a, b)) {
        a = prim_num(jb, a, 0);
        b = prim_num(jb, b, 0);
        ra = rb = R_F64;
        fb = JF_OVERFLOW;
    } else if (!sure && (jb->effect || (fb & (JF_NONNUM | JF_TYPE)) || !may_be(jb, a, JT_NUM) || !may_be(jb, b, JT_NUM))) {
        /* bit operations and - * / on a known null, undefined or bool take the helper too: rare in hot code */
        if (!(sub != REG_BIN_ADD && ra != R_TAG && rb != R_TAG && ra != R_OBJ && rb != R_OBJ) || jb->effect)
            return helper_binary(jb, sub, a, b);
    }
    ints = ra != R_F64 && rb != R_F64 && !(fb & JF_OVERFLOW) && (!(fb & JF_FLOAT) || (ra != R_TAG && rb != R_TAG));
    if (!ints && !(fb & (JF_OVERFLOW | JF_FLOAT | JF_NONNUM | JF_TYPE)) && (sub == REG_BIN_ADD || sub == REG_BIN_SUB || sub == REG_BIN_MUL))
        /* Only ints were seen here, and what is a raw double in this code (Math.floor's result, say) may be a whole
           number: the interpreter has it as an int. A sum kept as a double would teach that to all who read it. */
        ints = (ra != R_F64 || (jj_at(jb->g, a)->type & JT_INT)) && (rb != R_F64 || (jj_at(jb->g, b)->type & JT_INT));
    if (jb->effect) {
        /* no check may follow: as doubles these need none */
        ints = 0;
        fb |= JF_OVERFLOW;
    }
    switch (sub) {
    case REG_BIN_ADD: case REG_BIN_SUB: case REG_BIN_MUL:
        if (ints)
            return int_arith(jb, sub, jb_int(jb, a), jb_int(jb, b));
        a = jb_dbl(jb, a);
        b = jb_dbl(jb, b);
        if (is_f64c(jb, a, &x) && is_f64c(jb, b, &y))
            return jb_f64(jb, sub == REG_BIN_ADD ? x + y : sub == REG_BIN_SUB ? x - y : x * y);
        if (sub == REG_BIN_MUL && is_f64c(jb, b, &y) && y == 1.0)
            return a;
        a = jb_node(jb, sub == REG_BIN_ADD ? J_FADD : sub == REG_BIN_SUB ? J_FSUB : J_FMUL, R_F64, JT_DBL, a, b, JN_NONE, 0);
        if ((fb & (JF_OVERFLOW | JF_FLOAT)) == JF_OVERFLOW)
            jj_at(jb->g, a)->type = JT_NUM;        /* most results fit an int, which the engine likes better as an index or a key */
        return a;
    case REG_BIN_DIV:
        if (ints && !(fb & JF_FLOAT) && ra == R_TAG)
            return jb_check(jb, J_IDIV, R_I32, JT_INT, jb_int(jb, a), jb_int(jb, b), 0, JX_OVERFLOW);
        return jb_node(jb, J_FDIV, R_F64, (fb & JF_FLOAT) ? JT_DBL : JT_NUM, jb_dbl(jb, a), jb_dbl(jb, b), JN_NONE, 0);
    case REG_BIN_MOD:
        if (ints)
            return jb_check(jb, J_IMOD, R_I32, JT_INT, jb_int(jb, a), jb_int(jb, b), 0, JX_OVERFLOW);
        return jb_fcall2(jb, JH_FMOD, jb_dbl(jb, a), jb_dbl(jb, b));
    case REG_BIN_POW: {
        uint32_t r;

        a = jb_dbl(jb, a);
        b = jb_dbl(jb, b);
        r = whole_power(jb, a, b);
        return r != JN_NONE ? r : jb_fcall2(jb, JH_POW, a, b);
    }
    case REG_BIN_AND: case REG_BIN_OR: case REG_BIN_XOR: case REG_BIN_SHL: case REG_BIN_SAR: case REG_BIN_SHR: {
        int op = sub == REG_BIN_AND ? J_IAND : sub == REG_BIN_OR ? J_IOR : sub == REG_BIN_XOR ? J_IXOR :
                 sub == REG_BIN_SHL ? J_ISHL : sub == REG_BIN_SAR ? J_ISAR : J_ISHR;
        int32_t p, q;
        uint32_t r;

        a = jb_to_int32(jb, a, fb);
        b = jb_to_int32(jb, b, fb);
        if (is_i32c(jb, a, &p) && is_i32c(jb, b, &q)) {
            uint32_t u = (uint32_t)p;

            switch (sub) {
            case REG_BIN_AND: return jb_i32(jb, p & q);
            case REG_BIN_OR: return jb_i32(jb, p | q);
            case REG_BIN_XOR: return jb_i32(jb, p ^ q);
            case REG_BIN_SHL: return jb_i32(jb, (int32_t)(u << (q & 31)));
            case REG_BIN_SAR: return jb_i32(jb, p >> (q & 31));
            default:
                u >>= q & 31;
                return (int32_t)u >= 0 ? jb_i32(jb, (int32_t)u) : jb_f64(jb, u);
            }
        }
        if (is_i32c(jb, b, &c) && c == 0 && (sub == REG_BIN_OR || sub == REG_BIN_XOR || sub == REG_BIN_SHL || sub == REG_BIN_SAR)) {
            /* a sum of which only the low bits are wanted may overflow. One with a constant is left alone: it may be the step of a loop, which
               is easier to follow when it cannot go round. */
            const JNode *x = jj_at(jb->g, a);

            if ((x->op == J_IADD || x->op == J_ISUB) && !is_i32c(jb, x->in[1], &p) && !is_i32c(jb, x->in[0], &p))
                return jb_node(jb, x->op == J_IADD ? J_IADDW : J_ISUBW, R_I32, JT_INT, x->in[0], x->in[1], JN_NONE, 0);
            return a;
        }
        r = jb_node(jb, op, R_I32, JT_INT, a, b, JN_NONE, 0);
        if (sub == REG_BIN_SHR && !(is_i32c(jb, b, &c) && (c & 31) != 0))
            r = shr_result(jb, r, fb);
        return r;
    }
    default:
        return JN_NONE;
    }
}

static const uint8_t cc_swap[] = { [JCC_EQ] = JCC_EQ, [JCC_NE] = JCC_NE, [JCC_LT] = JCC_GT, [JCC_LE] = JCC_GE, [JCC_GT] = JCC_LT, [JCC_GE] = JCC_LE };

/* A comparison as a BOOL node. `sub` may carry REG_CMP_INVERT. */
static uint32_t binary(JB *jb, int sub, uint32_t a, uint32_t b);

static uint32_t kind_is(JB *jb, uint32_t v, int k, int inv);

/* Is `a` what typeof said about a value, and `b` a string known now? Then a test of the value's kind. JN_NONE if not. */
static uint32_t typeof_is(JB *jb, uint32_t a, uint32_t b, int inv)
{
    JGraph *g = jb->g;
    JNode *x = jj_at(g, a), *y = jj_at(g, b);
    uint32_t v;
    int k;

    if (x->op == J_TYPEOF && y->op == J_TYPEOF)         /* the same kind gives the same string */
        return jb_node(jb, J_VCMP, R_BOOL, JT_BOOL, a, b, JN_NONE, inv ? JCC_NE : JCC_EQ);
    if (x->op != J_TYPEOF) {
        JNode *z = x; x = y; y = z;
        if (x->op != J_TYPEOF)
            return JN_NONE;
    }
    if (y->op != J_CONST)
        return JN_NONE;
    for (k = 0; k < TO_COUNT && g->lay->typeof_str[k] != g->consts.v[y->aux]; k++)
        ;
    if (k == TO_COUNT)
        return JN_NONE;
    v = x->in[0];
    return kind_is(jb, v, k, inv);
}

/* Does typeof say of `v` that it is of kind `k`, TO_*? */
static uint32_t kind_is(JB *jb, uint32_t v, int k, int inv)
{
    static const uint16_t can[TO_COUNT] = { JT_NUM, JT_STR, JT_UNDEF | JT_OBJ, JT_NULL | JT_OBJ, JT_OBJ, JT_BOOL, JT_OTHER, JT_OTHER };
    static const uint16_t sure[TO_COUNT] = { JT_NUM, JT_STR, JT_UNDEF, JT_NULL, 0, JT_BOOL, 0, 0 };
    int t = jj_at(jb->g, v)->type;

    if (!(t & can[k]))
        return jb_bool(jb, inv);
    if (!(t & ~sure[k]))
        return jb_bool(jb, !inv);
    if (jb_vfunc_of(jb, v) != NULL)
        return jb_bool(jb, (k == TO_FUNCTION) != inv);
    return jb_node(jb, J_TYPEOF_IS, R_BOOL, JT_BOOL, jb_tag(jb, v), JN_NONE, JN_NONE, (uint32_t)(k | inv << 8));
}

/* The unit a string of one character is made of, when that is known: a node, or JN_NONE. A constant of another length sets *never: no string of
   one character is like it. */
static uint32_t one_char(JB *jb, uint32_t n, int *never)
{
    const JNode *x = jj_at(jb->g, n);
    const JJLayout *lay = jb->g->lay;
    const uint8_t *s;
    uint32_t head;
    uint16_t kind, unit;

    if (x->op == J_CALL_P && x->aux == JH_FROM_CHAR) {
        n = jb_int(jb, jb->g->pool.v[x->in[0]]);
        /* String.fromCharCode takes the low half of its number */
        return jj_at(jb->g, n)->op == J_CHARCODE ? n : jb_node(jb, J_IAND, R_I32, JT_INT, n, jb_i32(jb, 0xffff), JN_NONE, 0);
    }
    if (x->op != J_CONST || x->rep == R_PTR || jb->g->consts.v[x->aux] >> 48 != JJ_TAG_STRING)
        return JN_NONE;
    s = (const uint8_t *)(uintptr_t)(jb->g->consts.v[x->aux] & 0xffffffffffffull);
    memcpy(&kind, s + lay->off_str_kind, 2);
    if (kind & lay->str_other)
        return JN_NONE;
    memcpy(&head, s + lay->off_str_len, 4);
    if ((head & 0x7fffffff) != 1) {
        *never = 1;
        return JN_NONE;
    }
    unit = s[lay->str_header];
    if (head >> 31)
        memcpy(&unit, s + lay->str_header, 2);
    return jb_i32(jb, unit);
}

static uint32_t compare(JB *jb, int sub, uint32_t a, uint32_t b)
{
    JGraph *g = jb->g;
    int inv = (sub & REG_CMP_INVERT) != 0, fb = jb->inst->fn->fb[jb->pc], cc, ta, tb, eq = 0, strict = 0,
        ran = (fb & JF_RAN) || jb->inst->fn->fb[jb->pc + 1] == 1;     /* at a branch these are the two ways it can go */
    uint32_t r;

    if (sub == REG_BIN_IS_UNDEF || sub == REG_BIN_IS_NOT_UNDEF) {
        ta = jj_at(g, a)->type;
        if (jj_at(g, a)->rep != R_TAG || !(ta & JT_UNDEF))
            return jb_bool(jb, sub == REG_BIN_IS_NOT_UNDEF);
        return jb_node(jb, J_TAGCMP, R_BOOL, JT_BOOL, a, JN_NONE, JN_NONE,
                       JJ_TAG_UNDEFINED | (sub == REG_BIN_IS_NOT_UNDEF) << 8);
    }
    sub &= ~REG_CMP_INVERT;
    switch (sub) {
    case REG_BIN_LT: cc = JCC_LT; break;
    case REG_BIN_LTE: cc = JCC_LE; break;
    case REG_BIN_GT: cc = JCC_GT; break;
    case REG_BIN_GTE: cc = JCC_GE; break;
    case REG_BIN_EQ: cc = JCC_EQ; eq = 1; break;
    case REG_BIN_NEQ: cc = JCC_NE; eq = 1; break;
    case REG_BIN_STRICT_EQ: cc = JCC_EQ; eq = strict = 1; break;
    case REG_BIN_STRICT_NEQ: cc = JCC_NE; eq = strict = 1; break;
    default: {
        /* another operator as the condition of a branch */
        r = binary(jb, sub, a, b);
        if (jb->dead || g->failed)
            return r;
        r = jb_truth(jb, r);
        return inv ? jb_not(jb, r) : r;
    }
    }
    ta = jj_at(g, a)->type;
    tb = jj_at(g, b)->type;
    if (eq) {
        if (inv)
            cc = cc == JCC_EQ ? JCC_NE : JCC_EQ;
        inv = 0;
        r = typeof_is(jb, a, b, cc == JCC_NE);
        if (r != JN_NONE)
            return r;
        /* a virtual object equals only itself */
        a = jb_res(jb, a);
        b = jb_res(jb, b);
        if (a == b && (jj_at(g, a)->rep == R_I32 || (jj_at(g, a)->rep != R_F64 && !(ta & JT_NUM))))
            return jb_bool(jb, cc == JCC_EQ);       /* NaN is a number */
        if (jj_at(g, a)->op == J_VOBJ || jj_at(g, b)->op == J_VOBJ) {
            if (a == b)
                return jb_bool(jb, cc == JCC_EQ);
            if (strict || (ta == JT_OBJ && tb == JT_OBJ) || !(ta & ~(JT_OBJ | JT_NULLISH)) && !(tb & ~(JT_OBJ | JT_NULLISH)))
                return jb_bool(jb, cc == JCC_NE);
        }
        if (!strict && (!(ta & ~JT_NULLISH) || !(tb & ~JT_NULLISH))) {
            uint32_t x = !(ta & ~JT_NULLISH) ? b : a;
            int tx = jj_at(g, x)->type;

            if (!(tx & JT_NULLISH))
                return jb_bool(jb, cc == JCC_NE);
            if (!(tx & ~JT_NULLISH))
                return jb_bool(jb, cc == JCC_EQ);
            return jb_node(jb, J_NULLISH, R_BOOL, JT_BOOL, x, JN_NONE, JN_NONE, cc == JCC_NE);
        }
        if (ta == JT_STR && tb == JT_STR) {
            /* characters are compared as units: nobody needs the strings then */
            int never = 0;
            uint32_t x = one_char(jb, a, &never), y = one_char(jb, b, &never);

            if (x != JN_NONE && x == y)
                return jb_bool(jb, cc == JCC_EQ);
            if (x != JN_NONE && y != JN_NONE)
                return jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, jj_is_const(jj_at(g, x)) ? y : x, jj_is_const(jj_at(g, x)) ? x : y, JN_NONE, (uint32_t)cc);
            if (never && (x != JN_NONE || y != JN_NONE))
                return jb_bool(jb, cc == JCC_NE);
        }
        if (strict && !(ta & tb) && !((ta & JT_NUM) && (tb & JT_NUM)))
            return jb_bool(jb, cc == JCC_NE);
        /* the bits decide when one side is a reference or a constant kind, and for == when both are of the same such kind */
        {
            const int bits = JT_OBJ | JT_BOOL | JT_NULLISH;
            if ((strict && (!(ta & ~bits) || !(tb & ~bits))) || (!strict && ta == tb && (ta == JT_OBJ || ta == JT_BOOL)))
                return jb_node(jb, J_VCMP, R_BOOL, JT_BOOL, jb_tag(jb, a), jb_tag(jb, b), JN_NONE, (uint32_t)cc);
        }
    }
    {
        int ra = jj_at(g, a)->rep, rb = jj_at(g, b)->rep, num, sure = (ra == R_I32 || ra == R_F64) && (rb == R_I32 || rb == R_F64);

        /* without a known number on either side an equality that was never seen is most likely not about numbers */
        num = sure || (!jb->effect && !(fb & (JF_NONNUM | JF_TYPE)) && (ta & JT_NUM) && (tb & JT_NUM) &&
                       ra != R_BOOL && rb != R_BOOL && (!eq || ran || !(ta & ~JT_NUM) || !(tb & ~JT_NUM)));
        if (!num && !strict && only_prims(jb, fb, a, b) && (!eq || !(ta & ~(JT_NUM | JT_BOOL)) || !(tb & ~(JT_NUM | JT_BOOL)))) {
            a = prim_num(jb, a, eq);
            b = prim_num(jb, b, eq);
            ra = rb = R_F64;
            num = 1;
        }
        if (num) {
            int32_t x, y;

            if (ra != R_F64 && rb != R_F64 && (sure || !(fb & JF_FLOAT))) {
                a = jb_int(jb, a);
                b = jb_int(jb, b);
                if (inv)
                    cc = cc == JCC_LT ? JCC_GE : cc == JCC_LE ? JCC_GT : cc == JCC_GT ? JCC_LE : JCC_LT;
                if (is_i32c(jb, a, &x) && is_i32c(jb, b, &y))
                    return jb_bool(jb, cc == JCC_EQ ? x == y : cc == JCC_NE ? x != y : cc == JCC_LT ? x < y : cc == JCC_LE ? x <= y :
                                       cc == JCC_GT ? x > y : x >= y);
                if (is_i32c(jb, a, &x))
                    return jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, b, a, JN_NONE, cc_swap[cc]);
                return jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, a, b, JN_NONE, (uint32_t)cc);
            }
            if (inv)
                cc = cc == JCC_LT ? JCC_NLT : cc == JCC_LE ? JCC_NLE : cc == JCC_GT ? JCC_NGT : JCC_NGE;
            return jb_node(jb, J_FCMP, R_BOOL, JT_BOOL, jb_dbl(jb, a), jb_dbl(jb, b), JN_NONE, (uint32_t)cc);
        }
    }
    if (eq && (strict || (ta == JT_STR && tb == JT_STR))) {
        jb->g->feats |= GF_SEQ;
        return jb_node(jb, J_SEQ, R_BOOL, JT_BOOL, jb_tag(jb, a), jb_tag(jb, b), JN_NONE, cc == JCC_NE);
    }
    if (eq && !jb->effect && !(fb & JF_TYPE)) {
        a = jb_tag(jb, a);
        b = jb_tag(jb, b);
        if (!jb->effect)
            return jb_check(jb, J_LEQ, R_BOOL, JT_BOOL, a, b, cc == JCC_NE, JX_TYPE);
    }
    {
        uint32_t args[3] = { a, b, jb_num(jb, (uint32_t)sub) };
        int swapped = 0;

        if (eq && ((sub == REG_BIN_EQ || sub == REG_BIN_STRICT_EQ) != (cc == JCC_EQ)))
            swapped = 1;
        r = jb_call(jb, J_CALL_H, JH_COMPARE, R_TAG, JT_BOOL, 3, args);
        r = jb_truth(jb, r);
        return inv || swapped ? jb_not(jb, r) : r;
    }
}

static uint32_t unary(JB *jb, int sub, uint32_t a)
{
    int fb = jb->inst->fn->fb[jb->pc];
    JNode *x = jj_at(jb->g, a);
    int num = !(fb & (JF_NONNUM | JF_TYPE)) && !jb->effect && (x->type & JT_NUM) && x->rep != R_OBJ;

    switch (sub) {
    case REG_UN_LNOT: return jb_not(jb, jb_truth(jb, a));
    case REG_UN_IS_UNDEFINED: return compare(jb, REG_BIN_IS_UNDEF, a, a);
    case REG_UN_IS_NULL: return compare(jb, REG_BIN_STRICT_EQ, a, jb_const(jb, JJ_NULL));
    case REG_UN_IS_UNDEFINED_OR_NULL: return compare(jb, REG_BIN_EQ, a, jb_const(jb, JJ_NULL));
    case REG_UN_TO_NUMERIC: case REG_UN_PLUS:
        if (!(x->type & ~JT_NUM))
            return a;
        if (num)
            return (fb & JF_FLOAT) ? jb_dbl(jb, a) : jb_int(jb, a);
        if (only_prims(jb, fb, a, a))
            return prim_num(jb, a, 0);
        break;
    case REG_UN_INC: case REG_UN_DEC:
        if (num || x->rep == R_I32 || x->rep == R_F64)
            return arith(jb, sub == REG_UN_INC ? REG_BIN_ADD : REG_BIN_SUB, a, jb_i32(jb, 1));
        break;
    case REG_UN_NOT:
        if (num || x->rep == R_I32 || x->rep == R_F64)
            return arith(jb, REG_BIN_XOR, a, jb_i32(jb, -1));
        break;
    case REG_UN_NEG:
        if (num || x->rep == R_I32 || x->rep == R_F64) {
            int32_t c;

            if (is_i32c(jb, a, &c) && c != 0 && c != INT32_MIN)
                return jb_i32(jb, -c);
            if (x->rep != R_F64 && !(fb & (JF_FLOAT | JF_OVERFLOW)) && !jb->effect)
                return jb_check(jb, J_INEG, R_I32, JT_INT, jb_int(jb, a), JN_NONE, 0, JX_OVERFLOW);
            return jb_node(jb, J_FNEG, R_F64, JT_DBL, jb_dbl(jb, a), JN_NONE, JN_NONE, 0);
        }
        break;
    case REG_UN_TYPEOF_IS_FUNCTION: return kind_is(jb, a, TO_FUNCTION, 0);
    case REG_UN_TYPEOF_IS_UNDEFINED: return kind_is(jb, a, TO_UNDEFINED, 0);
    case REG_UN_TYPEOF: {
        static const uint16_t one[TO_COUNT] = { JT_NUM, JT_STR, JT_UNDEF, JT_NULL, 0, JT_BOOL, 0, 0 };
        int t = jj_at(jb->g, a)->type, k;

        for (k = 0; k < TO_COUNT; k++)
            if (!(t & ~one[k]))
                return jb_const(jb, jb->g->lay->typeof_str[k]);
        return jb_node(jb, J_TYPEOF, R_TAG, JT_STR, jb_tag(jb, a), JN_NONE, JN_NONE, 0);
    }
    default: break;
    }
    {
        uint32_t args[2] = { a, jb_num(jb, (uint32_t)sub) };
        return jb_call(jb, J_CALL_H, JH_UNARY, R_TAG, JT_NUM | JT_OTHER, 2, args);
    }
}

/* `a instanceof b` when the profiler saw one function on the right that leaves the answer to the prototypes. JN_NONE if not. */
static uint32_t instance_of(JB *jb, uint32_t a, uint32_t b)
{
    const JJFn *fn = jb->inst->fn;
    const JJSite *s;
    uint32_t i, k, o = JN_NONE, q;

    if (jb->effect || (fn->fb[jb->pc] & (JF_SHAPE | JF_TYPE)))
        return JN_NONE;
    for (i = 0; i < fn->naccs && fn->accs[i].pc != jb->pc; i++)
        ;
    if (i == fn->naccs || fn->accs[i].s.n == 0 || fn->accs[i].s.w[0].holder == NULL)
        return JN_NONE;
    s = &fn->accs[i].s;
    JJ_USE(&fn->accs[i], JU_ANY);
    k = jb_const_index(jb, fn->accs[i].key);
    if (jj_at(jb->g, b)->op != J_CONST || jj_at(jb->g, b)->aux != k)
        jb_check(jb, J_CHECK_VAL, R_NONE, 0, jb_tag(jb, b), JN_NONE, k, JX_SHAPE);
    for (i = 0; i < s->n && !jb->dead && !jb->g->failed; i++) {
        q = jb_obj(jb, jb_const(jb, (uint64_t)(uintptr_t)s->w[i].holder));
        check_shape(jb, q, s->w[i].shape);
        if (i == 0)
            o = q;
    }
    if (jb->dead || jb->g->failed)
        return a;
    if (!may_be(jb, a, JT_OBJ))
        return jb_bool(jb, 0);
    q = props_of(jb, o, s->w[0].off);
    q = jb_obj(jb, jb_node(jb, J_LOAD_SLOT, R_TAG, JT_ANY, q, o, JN_NONE, s->w[0].off));
    if (jb->dead)
        return a;
    return jb_check(jb, J_INSTOF, R_BOOL, JT_BOOL, jb_tag(jb, a), q, 0, JX_SHAPE);
}

static uint32_t named_in(JB *jb, uint32_t key, uint32_t o);

static int fb_kind(JB *jb, int cls);

/* In the engine's own function for a method of arrays an element is always one of `this`, and the call says what storage that had: what the function
   itself saw comes from every call of the method. The class byte of the site, and its other feedback in `fb`. */
static int self_class(const JB *jb, int *fb)
{
    const int saw = jb->inst->saw;

    *fb = JF_RAN;
    return (saw & JJ_STORE_VALUES ? JJ_FB_BOTH : 0) + JJ_FB_PACKED + (saw & JJ_STORE_SAW(JJ_PACKED_F64) ? JJ_PACKED_F64 : JJ_PACKED_I32);
}

static void check_fb_class(JB *jb, uint32_t o, int cls);
static uint32_t elem_index(JB *jb, uint32_t k, int fb);

static uint32_t binary(JB *jb, int sub, uint32_t a, uint32_t b)
{
    uint32_t r;

    switch (sub) {
    case REG_BIN_LT: case REG_BIN_LTE: case REG_BIN_GT: case REG_BIN_GTE: case REG_BIN_EQ: case REG_BIN_NEQ:
    case REG_BIN_STRICT_EQ: case REG_BIN_STRICT_NEQ:
        return compare(jb, sub, a, b);
    case REG_BIN_INSTANCEOF: case REG_BIN_IN: case REG_BIN_PRIVATE_IN: {
        uint32_t args[3];

        if (sub == REG_BIN_INSTANCEOF && (r = instance_of(jb, a, b)) != JN_NONE)
            return r;
        if (sub == REG_BIN_IN && ((r = named_in(jb, a, b)) != JN_NONE || jb->dead))
            return r != JN_NONE ? r : a;
        /* an index into an array: there when the element is, and the read that follows needs the same tests */
        if (sub == REG_BIN_IN && !jb->effect && !(jj_at(jb->g, a)->type & ~JT_NUM) && may_be(jb, b, JT_OBJ) &&
            (jb->inst->saw != 0 || (jb->inst->fn->fb[jb->pc] == 0 && jb->inst->fn->fb[jb->pc + 1] == 0)) && jb_virt(jb, b) == NULL) {
            jb_get_element(jb, b, a);
            return jb->dead ? a : jb_bool(jb, 1);
        }
        if (sub == REG_BIN_IN && !jb->effect && !(jj_at(jb->g, a)->type & ~JT_NUM) && may_be(jb, b, JT_OBJ) && jb_virt(jb, b) == NULL) {
            int fb = jb->inst->fn->fb[jb->pc], cls = jb->inst->fn->fb[jb->pc + 1];

            if (!(fb & (JF_SHAPE | JF_TYPE | JF_NONNUM)) &&
                (cls == 0 || (cls < JJ_FB_PACKED && fb_kind(jb, cls) != TA_NONE))) {
                b = jb_obj(jb, b);
                if (!jb->dead)
                    a = elem_index(jb, a, fb);
                if (jb->dead)
                    return a;
                if (cls == 0) {
                    /* holes, or past the end */
                    jb_check(jb, J_CHECK_ARR, R_NONE, 0, b, JN_NONE, 0, JX_SHAPE);
                    return jb_check(jb, J_ELEM_OR, R_TAG, JT_BOOL, b, a, 1, JX_SHAPE);
                }
                /* a typed array has its elements and never looks further for a number */
                check_fb_class(jb, b, cls);
                return jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, a, jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, b, JN_NONE, JN_NONE, 0), JN_NONE, JCC_B);
            }
        }
        args[0] = a;
        args[1] = b;
        args[2] = jb_num(jb, (uint32_t)sub);
        return jb_call(jb, J_CALL_H, sub == REG_BIN_IN ? JH_IN : JH_BINARY, R_TAG, JT_BOOL, 3, args);
    }
    default:
        r = arith(jb, sub, a, b);
        return r == JN_NONE ? helper_binary(jb, sub, a, b) : r;
    }
}

/* ---- properties ---- */

static uint32_t helper_get(JB *jb, uint32_t o, uint32_t atom, int site)
{
    if (jb->acc != NULL) {
        uint32_t a[2] = { o, jb->akey };

        return jb_call(jb, J_CALL_H, !jb->aelem ? JH_GET_PRIVATE : jj_at(jb->g, jb->akey)->type == JT_STR ? JH_GET_NAMED : JH_GET_ELEM, R_TAG, JT_ANY, 2, a);
    }
    {
    uint32_t args[4] = { o, jb_atom(jb, atom), jb_ptr(jb, jb->inst->fn->b), jb_site(jb, (uint32_t)site) };
    return jb_call(jb, J_CALL_H, JH_GET_FIELD, R_TAG, JT_ANY, 4, args);
    }
}

/* The value a cached lookup finds, for a receiver whose shape was checked. */
static uint32_t way_value(JB *jb, const JJPicWay *w, uint32_t o)
{
    JJ_USE(w, JU_ANY);
    if (w->kind == JP_OWN || w->kind == JP_OWN_W)
        return load_slot(jb, o, w->off);
    if (w->kind == JP_ABSENT)
        return jb_undef(jb);
    if (w->watched) {
        uint32_t v = jb_const(jb, w->val);

        if (w->valbc != NULL)
            jb_know_fn(jb, v, w->valbc);
        return v;
    }
    {
        uint32_t h = jb_const(jb, (uint64_t)(uintptr_t)w->holder);

        if (w->kind == JP_PROTO2)
            check_shape(jb, jb_const(jb, (uint64_t)(uintptr_t)w->mid), w->mshape);
        check_shape(jb, h, w->hshape);
        return load_slot(jb, h, w->off);
    }
}

static int way_readable(const JJPicWay *w)
{
    if (w->shape < 0)
        return 0;
    switch (w->kind) {
    case JP_OWN: case JP_OWN_W: case JP_ABSENT: return 1;
    case JP_PROTO: return w->holder != NULL && (w->watched || w->hshape >= 0);
    case JP_PROTO2: return w->holder != NULL && (w->watched || (w->hshape >= 0 && w->mshape >= 0 && w->mid != NULL));
    default: return 0;
    }
}

/* The way of a site for objects of shape `shape`, or NULL. */
static const JJPicWay *way_of(const JJSite *s, int shape)
{
    int k;

    for (k = 0; k < s->n; k++)
        if (s->w[k].shape == shape) {
            JJ_USE(&s->w[k], JU_ANY);
            return &s->w[k];
        }
    return NULL;
}

/* The same, also for a shape the site did not name; put: to store. `t` is room for the answer. */
static const JJPicWay *way_at(JB *jb, const JJSite *s, int shape, uint32_t atom, int put, JJPicWay *t)
{
    const JJInput *in = jb->g->in;
    const JJPicWay *w = way_of(s, shape);
    uint32_t i;

    if (w != NULL || shape < 0 || jb->acc != NULL || in->ntrans == 0 || shape >= JJ_TRANS_SHAPES)
        return w;
    for (i = in->tfirst[shape]; i < in->tfirst[shape + 1]; i++)
        if (in->trans[i].atom == atom && (put ? in->trans[i].writable : in->trans[i].to < 0)) {
            memset(t, 0, sizeof(*t));
            t->kind = in->trans[i].to >= 0 ? JP_ADD_W : put ? JP_OWN_W : JP_OWN;
            t->off = in->trans[i].off;
            t->shape = shape;
            t->hshape = in->trans[i].to;
            t->mshape = -1;
            in->trans[i].used = JU_ANY;
            return t;
        }
    return NULL;
}

static void check_shapes(JB *jb, uint32_t o, const JJSite *s);
static int own_accessors(const JJSite *s, int kind);
static uint32_t shape_list(JB *jb, const JJSite *s);
static uint32_t known_or(JB *jb, const JJSite *s, uint32_t o, uint32_t atom);
static uint32_t ways_or(JB *jb, const JJSite *s, uint32_t o, uint32_t atom, int site, uint32_t v, int put);
static uint32_t helper_get(JB *jb, uint32_t o, uint32_t atom, int site);
static void helper_put(JB *jb, uint32_t o, uint32_t atom, int site, uint32_t v);
static int put_way(JB *jb, const JJPicWay *w, uint32_t o, uint32_t atom, int site, uint32_t v);
static int jb_word(JB *jb, uint32_t off, uint32_t *v);

/* `length` of a string: its slot or its prototype has nothing to do with it. */
static int string_length(JB *jb, uint32_t *po, uint32_t atom)
{
    const JJFn *fn = jb->inst->fn;
    uint32_t o = *po;
    int t = jj_at(jb->g, o)->type;

    if (atom != jb->g->lay->atom_length || jb->acc != NULL || !(t & JT_STR))
        return 0;
    if (t != JT_STR && (jb->effect || fn->fb[jb->pc + 1] != 1 || (fn->fb[jb->pc] & JF_TYPE)))
        return 0;
    if (t != JT_STR)
        o = jb_check(jb, J_CHECK_TEXT, R_TAG, JT_STR, o, JN_NONE, 0, JX_TYPE);
    *po = jb_node(jb, J_STR_LEN, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
    return 1;
}

uint32_t jb_get_field(JB *jb, uint32_t o, uint32_t atom, int site)
{
    JJFn *fn = jb->inst->fn;
    JGraph *g = jb->g;
    int fb = fn->fb[jb->pc], k, same = 1;
    const JJSite *s;
    const JJPicWay *w;
    JJPicWay tw;

    if (jb->aelem)
        fb &= JF_TYPE;
    if (string_length(jb, &o, atom))
        return o;
    if (jb->acc == NULL && (site == REG_IC_NONE || (uint32_t)site >= fn->nsites))
        return helper_get(jb, o, atom, site);
    s = jb->acc != NULL ? jb->acc : &fn->sites[site];
    if (jb_vfunc_of(jb, o) != NULL)
        o = jb_materialise(jb, o);
    o = jb_res(jb, o);
    if (jb_virt(jb, o) != NULL) {
        const JVObj *v = jb_virt(jb, o);
        int32_t vs = v->shape == JV_ARRAY ? g->in->array_shape : v->shape == JV_REGEXP ? g->in->regexp_shape : (int32_t)v->shape;

        for (k = 0; k < s->n && JV_PLAIN(v->shape); k++)
            if ((s->w[k].kind == JP_OWN || s->w[k].kind == JP_OWN_W) && s->w[k].shape == (int32_t)v->shape && JJ_FIELD(g->lay, s->w[k].off) < v->n) {
                JJ_USE(&s->w[k], JU_ANY);
                return jb_res(jb, v->f[JJ_FIELD(g->lay, s->w[k].off)]);
            }
        /* a method on the prototype needs no object in memory */
        for (k = 0; k < s->n; k++)
            if (s->w[k].shape == vs && way_readable(&s->w[k]) && s->w[k].kind != JP_OWN && s->w[k].kind != JP_OWN_W &&
                (s->w[k].watched || s->w[k].kind == JP_ABSENT || !jb->effect))
                return way_value(jb, &s->w[k], o);
        w = !JV_PLAIN(v->shape) ? NULL : way_at(jb, s, vs, atom, 0, &tw);
        if (w != NULL && w->kind == JP_OWN && JJ_FIELD(g->lay, w->off) < v->n)
            return jb_res(jb, v->f[JJ_FIELD(g->lay, w->off)]);
    }
    if (jj_at(g, o)->op == J_VOBJ)
        o = jb_materialise(jb, o);
    if (g->failed)
        return 0;
    if (s->n == 1 && s->w[0].kind == JP_STR && !(fb & (JF_SHAPE | JF_TYPE)) && may_be(jb, o, JT_STR) &&
        (!jb->effect || !(jj_at(g, o)->type & ~JT_STR))) {
        if (jj_at(g, o)->type & ~JT_STR)
            jb_check(jb, J_CHECK_TEXT, R_TAG, JT_STR, jb_tag(jb, o), JN_NONE, 0, JX_TYPE);
        return way_value(jb, &s->w[0], o);
    }
    if (s->n == 1 && s->w[0].kind == JP_NUM && !(fb & (JF_SHAPE | JF_TYPE)) && may_be(jb, o, JT_NUM) &&
        (!jb->effect || !(jj_at(g, o)->type & ~JT_NUM))) {
        if (jj_at(g, o)->type & ~JT_NUM)
            jb_check(jb, J_CHECK_NUM, R_TAG, JT_NUM, jb_tag(jb, o), JN_NONE, 0, JX_TYPE);
        return way_value(jb, &s->w[0], o);
    }
    if (s->n == 1 && s->w[0].kind == JP_OBJ) {
        k = (int)jb_const_index(jb, (uint64_t)(uintptr_t)s->w[0].holder);
        if (jj_at(g, o)->op == J_CONST && jj_at(g, o)->rep == R_OBJ && jj_at(g, o)->aux == (uint32_t)k)
            return way_value(jb, &s->w[0], o);
        if (!jb->effect && !(fb & (JF_SHAPE | JF_TYPE)) && may_be(jb, o, JT_OBJ)) {
            o = jb_obj(jb, o);
            if (!jb->dead)
                jb_check(jb, J_CHECK_IS, R_NONE, 0, o, JN_NONE, (uint32_t)k, JX_SHAPE);
            return jb->dead ? o : way_value(jb, &s->w[0], o);
        }
        if (jb->effect)
            return helper_get(jb, o, atom, site);
    }
    if (jb->effect) {
        /* no check may follow, but what is known about the object may be enough */
        uint32_t q = obj_sure(jb, o);

        k = q == JN_NONE ? -1 : known_shape(jb, q);
        w = k < 0 ? NULL : way_at(jb, s, k, atom, 0, &tw);
        if (w != NULL && way_readable(w) && (w->kind == JP_OWN || w->kind == JP_OWN_W || w->kind == JP_ABSENT || w->watched))
            return way_value(jb, w, q);
        return ways_or(jb, s, o, atom, site, JN_NONE, 0);
    }
    if (s->n == 0) {
        if (fb == 0 && !s->mega && !(fn->flags & JFN_AOT)) {
            jb_exit(jb, JX_COLD);
            return jb_undef(jb);
        }
        return helper_get(jb, o, atom, site);
    }
    if (g->in->ntrans != 0 && !(s->n == 1 && s->w[0].kind == JP_GETTER)) {
        uint32_t q = obj_sure(jb, o);

        k = q == JN_NONE || g->failed ? -1 : known_shape(jb, q);
        w = k < 0 ? NULL : way_at(jb, s, k, atom, 0, &tw);
        if (w != NULL && way_readable(w))
            return way_value(jb, w, q);
    }
    JJ_USE(s, JU_LIST);
    if (s->open)
        fb |= JF_SHAPE;
    if ((s->mega || (fb & JF_SHAPE)) && !(fb & (JF_TYPE | JF_HOIST)) && !(s->n != 0 && s->w[0].kind == JP_GETTER) && jb->acc == NULL && may_be(jb, o, JT_OBJ)) {
        /* many shapes: those known are read here, the rest asks the engine, which changes nothing by it. A getter leaves the code (once: after
           that the site is marked) and is called by the helper from then on. */
        JJSite t;

        memset(&t, 0, sizeof(t));
        for (k = 0; k < s->n && !s->mega; k++)
            if ((s->w[k].kind == JP_OWN || s->w[k].kind == JP_OWN_W) && s->w[k].shape >= 0 && (t.n == 0 || s->w[k].off == t.w[0].off))
                JJ_USE(&s->w[k], JU_ANY), t.w[t.n++] = s->w[k];
        o = jb_obj(jb, o);
        if (jb->dead)
            return o;
        k = known_shape(jb, o);
        w = k < 0 ? NULL : way_of(s, k);
        if (w != NULL && way_readable(w))
            return way_value(jb, w, o);
        if (t.n < s->n && !s->mega)
            return known_or(jb, s, o, atom);
        return jb_check3(jb, J_SLOT_OR, R_TAG, JT_ANY, o, jb_atom(jb, atom) & ~JB_RAW, jb_num(jb, t.n != 0 ? t.w[0].off : 0) & ~JB_RAW,
                         t.n != 0 ? shape_list(jb, &t) : 0, JX_HOIST);
    }
    if (s->mega || (fb & (JF_SHAPE | JF_TYPE)) || !may_be(jb, o, JT_OBJ))
        return ways_or(jb, s, o, atom, site, JN_NONE, 0);
    if (own_accessors(s, JP_GET_OWN)) {
        o = jb_obj(jb, o);
        if (jb->dead)
            return o;
        for (k = 0; k < s->n; k++)
            JJ_USE(&s->w[k], JU_ANY);
        if (s->n == 1)
            check_shape(jb, o, s->w[0].shape);
        else
            check_shapes(jb, o, s);
        return jb->dead ? o : jb_getter(jb, &s->w[0], o);
    }
    for (k = 0; k < s->n && s->w[k].kind == JP_GETTER && (s->w[k].shape >= 0 || s->w[k].own) && s->w[k].val == s->w[0].val && (s->n == 1 || !s->w[k].own); k++)
        ;
    if (k == s->n) {
        o = jb_obj(jb, o);
        if (jb->dead)
            return o;
        for (k = 0; k < s->n; k++)
            JJ_USE(&s->w[k], JU_ANY);
        if (s->w[0].own && jj_at(g, o)->op == J_CONST && g->consts.v[jj_at(g, o)->aux] == (uint64_t)(uintptr_t)s->w[0].holder)
            ;
        else if (s->w[0].own)
            jb_check(jb, J_CHECK_IS, R_NONE, 0, o, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)s->w[0].holder), JX_SHAPE);
        else if (s->n == 1)
            check_shape(jb, o, s->w[0].shape);
        else if (known_shape(jb, o) < 0 || way_of(s, known_shape(jb, o)) == NULL)
            check_shapes(jb, o, s);
        return jb->dead ? o : jb_getter(jb, &s->w[0], o);
    }
    for (k = 0; k < s->n; k++) {
        if (!way_readable(&s->w[k]))
            return ways_or(jb, s, o, atom, site, JN_NONE, 0);
        same &= (s->w[k].kind == JP_OWN || s->w[k].kind == JP_OWN_W) && s->w[k].off == s->w[0].off;
    }
    o = jb_obj(jb, o);
    if (jb->dead)
        return o;
    k = known_shape(jb, o);
    if (k >= 0) {
        w = way_of(s, k);
        return w != NULL ? way_value(jb, w, o) : helper_get(jb, o, atom, site);
    }
    if (s->n == 1) {
        w = &s->w[0];
        check_shape(jb, o, w->shape);
        return way_value(jb, w, o);
    }
    if (same) {
        check_shapes(jb, o, s);
        return load_slot(jb, o, s->w[0].off);
    }
    /* one block per shape, joined behind the read */
    {
        PEdge e[4];
        uint32_t vals[4], n = 0, t, dom = jb->cur, fbk;

        for (k = 0; k < s->n && !g->failed; k++) {
            w = &s->w[k];
            fbk = JN_NONE;
            if (k + 1 < s->n) {
                uint32_t c = jb_node(jb, J_SHAPE_IS, R_BOOL, JT_BOOL, o, JN_NONE, JN_NONE, (uint32_t)w->shape);

                fbk = jb_split(jb, c, &t);
                jb->cur = t;
                jb_know_shape(jb, o, (uint32_t)w->shape);
            } else {
                check_shape(jb, o, w->shape);
            }
            vals[n] = way_value(jb, w, o);
            if (!jb->dead) {                /* else the prototype is not what it was, and the way ends in an exit */
                jb_end_block(jb);
                e[n].env = NULL;
                e[n++].from = jb->cur;
            }
            if (fbk != JN_NONE) {
                jb->dead = 0;
                jb_enter(jb, fbk);
            }
        }
        if (g->failed)
            return 0;
        if (n == 0)
            return jb_undef(jb);            /* still dead */
        jb->dead = 0;
        if (n == 1) {
            jb_resume(jb, e[0].from);
            return vals[0];
        }
        return jb_join(jb, dom, e, n, vals);
    }
}

/* `site` of a definition */
#define SITE_DEFINE (-2)

static void helper_put(JB *jb, uint32_t o, uint32_t atom, int site, uint32_t v)
{
    if (jb->acc != NULL) {
        uint32_t a[3] = { o, v, jb->akey };

        if (jb->akey == JN_NONE) {
            a[2] = jb_atom(jb, atom);
        } else if (jb->aelem) {
            a[1] = jb->akey;
            a[2] = v;
            jb_call(jb, J_CALL_H, jj_at(jb->g, jb->akey)->type == JT_STR ? JH_PUT_NAMED : JH_PUT_ELEM, R_NONE, 0, 3, a);
            return;
        }
        jb_call(jb, J_CALL_H, jb->akey == JN_NONE ? JH_DEFINE_FIELD : site == SITE_DEFINE ? JH_DEFINE_PRIVATE : JH_PUT_PRIVATE, R_NONE, 0, 3, a);
        return;
    }
    {
    uint32_t args[5] = { o, v, jb_atom(jb, atom), jb_ptr(jb, jb->inst->fn->b), jb_site(jb, (uint32_t)site) };
    jb_call(jb, J_CALL_H, JH_PUT_FIELD, R_NONE, 0, 5, args);
    }
}

/* The shapes of a site, as CHECK_SHAPES names them. */
static uint32_t shape_list(JB *jb, const JJSite *s)
{
    JGraph *g = jb->g;
    uint32_t i, k, n = g->shlist.n, first = n, id[15], ns = s->n + s->nmore;

    for (k = 0; k < ns; k++)
        id[k] = (uint32_t)(k < s->n ? s->w[k].shape : s->more[k - s->n]);
    for (k = 0; k < s->n; k++)
        JJ_USE(&s->w[k], JU_ANY);
    for (i = 0; i + ns <= n && first == n; i++) {
        for (k = 0; k < ns && g->shlist.v[i + k] == id[k]; k++)
            ;
        if (k == ns)
            first = i;
    }
    for (k = 0; k < ns && first == n; k++)
        if (!jj_push(g->a, &g->shlist, id[k])) {
            jb_fail(jb, "memory");
            return 0;
        }
    return first << 4 | ns;
}

static void check_shapes(JB *jb, uint32_t o, const JJSite *s)
{
    jb_check(jb, J_CHECK_SHAPES, R_NONE, 0, o, JN_NONE, shape_list(jb, s), jb->aelem ? JX_TYPE : JX_SHAPE);
}

/* A block for each shape seen whose value is known without another check, and one that asks the engine about any other. */
static uint32_t known_or(JB *jb, const JJSite *s, uint32_t o, uint32_t atom)
{
    PEdge e[5];
    uint32_t vals[5], n = 0, t, dom = jb->cur, fbk;
    int k;

    for (k = 0; k < s->n && k < 4 && !jb->g->failed; k++) {
        const JJPicWay *w = &s->w[k];

        if (!way_readable(w) || w->shape < 0 || !(w->kind == JP_OWN || w->kind == JP_OWN_W || w->kind == JP_ABSENT || w->watched))
            continue;
        fbk = jb_split(jb, jb_node(jb, J_SHAPE_IS, R_BOOL, JT_BOOL, o, JN_NONE, JN_NONE, (uint32_t)w->shape), &t);
        jb->cur = t;
        jb_know_shape(jb, o, (uint32_t)w->shape);
        vals[n] = way_value(jb, w, o);
        if (!jb->dead) {
            jb_end_block(jb);
            e[n].env = NULL;
            e[n++].from = jb->cur;
        }
        jb->dead = 0;
        jb_enter(jb, fbk);
    }
    if (jb->g->failed)
        return 0;
    vals[n] = jb_check3(jb, J_SLOT_OR, R_TAG, JT_ANY, o, jb_atom(jb, atom) & ~JB_RAW, jb_num(jb, 0) & ~JB_RAW, 0, JX_HOIST);
    if (jb->g->failed || n == 0)
        return vals[n];
    jb_end_block(jb);
    e[n].env = NULL;
    e[n++].from = jb->cur;
    return jb_join(jb, dom, e, n, vals);
}


/* Do all ways lead to an accessor of the receiver at one place, of one code? */
static int own_accessors(const JJSite *s, int kind)
{
    int k;

    for (k = 0; k < s->n && s->w[k].kind == kind && s->w[k].off == s->w[0].off && s->w[k].valbc == s->w[0].valbc; k++)
        ;
    return k != 0 && k == s->n && s->nmore == 0;
}

/* A block for each shape that needs no further check, and the engine for everything else: at a place that has met other shapes than those it
   was compiled for, or behind something visible, where nothing can be left to the interpreter any more. put: `v` is stored. */
static uint32_t ways_or(JB *jb, const JJSite *s, uint32_t o, uint32_t atom, int site, uint32_t v, int put)
{
    PEdge e[5], out[2];
    uint32_t vals[5], n = 0, nout = 0, t, dom = jb->cur, fbk, q = o;
    int k, any = 0, ngetter = 0, effect = jb->effect, dirty = jb->dirty, all = jb->dirty, use[4];

    JJ_USE(s, JU_LIST);
    for (k = 0; k < s->n; k++) {
        const JJPicWay *w = &s->w[k];

        use[k] = w->shape >= 0 && (put ? w->kind == JP_OWN_W :
                                   (w->kind == JP_OWN || w->kind == JP_OWN_W || w->kind == JP_ABSENT || (w->watched && way_readable(w))));
        if (!put && w->kind == JP_GETTER && w->shape >= 0 && !effect && s->n <= 2 && s->nmore == 0) {
            use[k] = 1;
            ngetter++;
        }
        if (put && w->kind == JP_SETTER && !w->own && w->shape >= 0 && !effect && s->n <= 2 && s->nmore == 0)
            use[k] = 1;
        any |= use[k];
    }
    if ((jb->acc != NULL && !jb->aelem) || s->mega || !any || !may_be(jb, o, JT_OBJ)) {
        if (!put)
            return helper_get(jb, o, atom, site);
        helper_put(jb, o, atom, site, v);
        return JN_NONE;
    }
    o = jb_tag(jb, o);
    if (put)
        v = jb_tag(jb, v);
    q = obj_sure(jb, o);
    if (q == JN_NONE) {
        fbk = jb_split(jb, jb_node(jb, J_TAGCMP, R_BOOL, JT_BOOL, o, JN_NONE, JN_NONE, JJ_TAG_OBJECT), &t);
        if (jb->g->failed)
            return 0;
        out[0].env = NULL;
        out[nout++].from = fbk;
        jb->cur = t;
        q = jb_raw(jb, J_CHECK_OBJ, R_OBJ, JT_OBJ, o, JN_NONE, JN_NONE, 2);
        jj_at(jb->g, q)->flags |= NF_KNOWN;
    }
    for (k = 0; k < s->n && !jb->g->failed; k++) {
        const JJPicWay *w = &s->w[k];

        if (!use[k])
            continue;
        JJ_USE(w, JU_ANY);
        fbk = w->own ? jb_node(jb, J_VCMP, R_BOOL, JT_BOOL, jb_tag(jb, q), jb_const(jb, (uint64_t)(uintptr_t)w->holder), JN_NONE, JCC_EQ) :
              jb_node(jb, J_SHAPE_IS, R_BOOL, JT_BOOL, q, JN_NONE, JN_NONE, (uint32_t)w->shape);
        if (jj_at(jb->g, fbk)->op == J_CONST_BOOL)
            continue;
        fbk = jb_split(jb, fbk, &t);
        if (jb->g->failed)
            return 0;
        jb->cur = t;
        if (!w->own)
            jb_know_shape(jb, q, (uint32_t)w->shape);
        if (put && w->kind == JP_SETTER)
            jb_setter(jb, w, q, v);
        else if (put)
            put_way(jb, w, q, atom, site, v);
        else
            vals[n] = w->kind == JP_GETTER ? jb_getter(jb, w, q) : way_value(jb, w, q);
        if (jb->g->failed)
            return 0;
        if (!jb->dead && jb->cur != JN_NONE) {
            jb_end_block(jb);
            all |= jb->dirty;
            e[n].env = NULL;
            e[n++].from = jb->cur;
        }
        jb->dead = 0;
        jb->effect = effect;
        jb->dirty = dirty;
        jb->snap_pre = jb->snap_pos = JN_NONE;
        jb_enter(jb, fbk);
    }
    if (jb->g->failed)
        return 0;
    if (nout != 0) {
        jb_end_block(jb);
        out[nout].env = NULL;
        out[nout++].from = jb->cur;
        jb_join(jb, dom, out, nout, NULL);
        jb->snap_pre = jb->snap_pos = JN_NONE;
    }
    if (put)
        helper_put(jb, o, atom, site, v);
    else
        vals[n] = helper_get(jb, o, atom, site);
    if (jb->g->failed)
        return 0;
    all |= jb->dirty;
    if (n != 0) {
        jb_end_block(jb);
        e[n].env = NULL;
        e[n++].from = jb->cur;
        t = jb_join(jb, dom, e, n, put ? NULL : vals);
    } else {
        t = put ? JN_NONE : vals[0];
    }
    jb->effect = 1;
    jb->dirty = all;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    return t;
}

/* The room that an object needs for the property that the way `w` adds, for J_CHECK_PLAIN. With JJ_NO_ROOM, the room it must not have: the property goes to
   an array apart, and an object that has room for it gets another shape. 0: that array is there already. */
static uint32_t room_values(const JJShape *s, uint32_t n) { return s->at & JJ_NARROW ? (n + 1) / 2 : n; }
static uint32_t add_room(JB *jb, const JJPicWay *w)
{
    const JJShape *s;

    if (w->kind != JP_ADD_W || w->hshape < 0)
        return 0;
    s = &jb->g->in->shapes[w->hshape];
    if ((s->at & JJ_AWAY) == 0)
        return room_values(s, s->psize);
    if (w->shape < 0 || (jb->g->in->shapes[w->shape].at & JJ_AWAY) != 0 || s->psize > JJ_PLAIN_ROOM_MAX)
        return 0;
    return room_values(s, s->psize) | JJ_NO_ROOM;
}

/* CHECK_PLAIN is not needed: this code made the object with that much room, and nothing ran since that could make it another one. */
static int is_fresh(const JB *jb, uint32_t o, uint32_t room)
{
    uint32_t i;

    for (i = 0; i < jb->nfresh && i < JB_FRESH; i++)
        if (jb->fresh[i].node == o && jb->fresh[i].ver == rd_ver((JB *)jb, J_CHECK_PLAIN))
            return room & JJ_NO_ROOM ? jb->fresh[i].room < (room & ~JJ_NO_ROOM) : jb->fresh[i].room >= room;
    return 0;
}

/* Whether the value fits in a property that is a word: 1, or 0 when it does not, or -1 when only the value itself can tell. */
static int fits_word(JB *jb, uint32_t v)
{
    const JNode *x = jj_at(jb->g, v);
    uint32_t w;

    if (x->op == J_CONST_I32)
        return jj_word(JJ_VAL(JJ_TAG_INT, x->aux), &w);
    if (x->op == J_CONST) {
        const uint64_t c = jb->g->consts.v[x->aux];

        /* what has an address has another one where saved code runs */
        return c >> 48 < JJ_TAG_COUNTED_END && jb->g->in->link ? -1 : jj_word(c, &w);
    }
    if (x->op == J_UNBOX_I32 || x->op == J_CHECK_OBJ || x->op == J_CHECK_STR)
        x = jj_at(jb->g, x->in[0]);         /* the same value */
    if (x->op == J_LOAD_SLOT && (x->aux & JJ_NARROW))
        return 1;                       /* it was one */
    if (x->op == J_VOBJ || x->rep == R_BOOL || (x->op == J_CALL_A && (x->aux == JH_NEW_FILLED || x->aux == JH_ARRAY_FROM || x->aux == JH_CLOSURE || x->aux == JH_REGEXP)))
        return 1;                       /* the last have their address looked at where they are made */
    if (x->rep == R_F64 || (x->type & (JT_DBL | JT_INT)) == JT_DBL)
        return (x->type & ~JT_DBL) != 0 ? -1 : 0;
    return (x->type & ~(JT_BOOL | JT_NULL | JT_UNDEF | JT_UNINIT)) == 0 ? 1 : -1;
}

/* Sees to it that `*v` can be stored to a property at `off`. 0: not here, for it does not fit: the engine has to do it, which gives the object another
   shape. -1: only the value tells, and the code cannot be left for it. */
static int jb_word(JB *jb, uint32_t off, uint32_t *v)
{
    int k;

    if ((off & JJ_NARROW) == 0)
        return 1;
    *v = jb_res(jb, *v);
    if (jj_at(jb->g, *v)->op == J_VOBJ && jb_virt(jb, *v) != NULL && jb_virt(jb, *v)->shape == JV_CHAR)
        *v = jb_materialise(jb, *v);
    if (jj_at(jb->g, *v)->rep == R_F64)
        *v = jb_tag(jb, *v);
    k = jb->g->failed ? 1 : fits_word(jb, *v);
    if (k >= 0)
        return k;
    if (jb->effect || (jb->inst->fn->fb[jb->pc] & JF_TYPE))
        return -1;
    jb_check(jb, J_CHECK_WORD, R_NONE, 0, *v, JN_NONE, 0, JX_TYPE);
    return 1;
}

static void put_slot(JB *jb, const JJPicWay *w, uint32_t o, uint32_t v)
{
    if (w->kind == JP_OWN_W) {
        store_slot(jb, o, w->off, v);
    } else {
        uint32_t args[4] = { o, v, jb_ptr(jb, jb->g->in->shapes[w->hshape].sh), jb_num(jb, w->off) };

        if (!is_fresh(jb, o, add_room(jb, w)))
            jb_check(jb, J_CHECK_PLAIN, R_NONE, 0, o, JN_NONE, add_room(jb, w), JX_SHAPE);
        jb->g->put_epoch_used |= !w->watched;
        jb_call(jb, J_CALL_S, JH_ADD_SLOT, R_NONE, 0, 4, args);
        jb_know_shape(jb, o, (uint32_t)w->hshape);
        slot_fact(jb, o, w->off, v);
    }
}

/* Store by the way `w` into an object that is known to have its shape. 0: it may have another shape now than the way leads to. */
static int put_way(JB *jb, const JJPicWay *w, uint32_t o, uint32_t atom, int site, uint32_t v)
{
    int fits;

    JJ_USE(w, JU_ANY);
    fits = jb_word(jb, w->off, &v);
    if (fits < 0) {
        PEdge e[2];
        uint32_t dom = jb->cur, yes, other;
        const int effect = jb->effect, dirty = jb->dirty;
        int dirt;

        v = jb_tag(jb, v);
        other = jb_split(jb, jb_node(jb, J_WORD_FITS, R_BOOL, JT_BOOL, v, JN_NONE, JN_NONE, 0), &yes);
        if (jb->g->failed)
            return 0;
        jb->cur = yes;
        put_slot(jb, w, o, v);
        jb_end_block(jb);
        dirt = jb->dirty;
        e[0].env = e[1].env = NULL;
        e[0].from = jb->cur;
        jb_enter(jb, other);
        jb->effect = effect;
        jb->dirty = dirty;
        helper_put(jb, o, atom, site, v);
        if (jb->g->failed)
            return 0;
        jb_end_block(jb);
        e[1].from = jb->cur;
        jb_join(jb, dom, e, 2, NULL);
        jb->effect = 1;
        jb->dirty |= dirt;
        jb->snap_pre = jb->snap_pos = JN_NONE;
        return 0;
    }
    if (fits == 0) {
        helper_put(jb, o, atom, site, v);
        return 0;
    }
    put_slot(jb, w, o, v);
    return 1;
}

static int way_writable(JB *jb, const JJPicWay *w)
{
    return w->shape >= 0 && (w->kind == JP_OWN_W || (w->kind == JP_ADD_W && w->hshape >= 0));
}

/* One block per shape seen. Often all of them end in the same one, as in a constructor that is also called for an object that has the fields:
   then the store after it knows the shape. */
static void put_ways(JB *jb, const JJSite *s, uint32_t o, uint32_t atom, int site, uint32_t v)
{
    JGraph *g = jb->g;
    PEdge e[4];
    uint32_t dom, other, n = 0;
    int k, room = -1, dirty = 0, to = s->w[0].kind == JP_ADD_W ? s->w[0].hshape : s->w[0].shape;

    k = known_shape(jb, o);
    if (k >= 0) {
        const JJPicWay *w = way_of(s, k);

        if (w == NULL)
            jb_exit(jb, JX_SHAPE);
        else
            put_way(jb, w, o, atom, site, v);
        return;
    }
    for (k = 0; k < s->n; k++) {
        if (s->w[k].kind == JP_ADD_W)
            room = room == -1 || room == (int)add_room(jb, &s->w[k]) ? (int)add_room(jb, &s->w[k]) : -2;
        if ((s->w[k].kind == JP_ADD_W ? s->w[k].hshape : s->w[k].shape) != to)
            to = -1;
    }
    if (room >= 0 && !is_fresh(jb, o, (uint32_t)room))
        jb_check(jb, J_CHECK_PLAIN, R_NONE, 0, o, JN_NONE, (uint32_t)room, JX_SHAPE);
    dom = jb->cur;
    for (k = 0; k < s->n && !g->failed; k++) {
        const JJPicWay *w = &s->w[k];

        other = JN_NONE;
        if (k + 1 < s->n) {
            uint32_t t;

            other = jb_split(jb, jb_node(jb, J_SHAPE_IS, R_BOOL, JT_BOOL, o, JN_NONE, JN_NONE, (uint32_t)w->shape), &t);
            if (g->failed)
                return;
            jb->cur = t;
            jb_know_shape(jb, o, (uint32_t)w->shape);
        } else {
            check_shape(jb, o, w->shape);
        }
        if (!put_way(jb, w, o, atom, site, v))
            to = -1;
        if (g->failed)
            return;
        jb_end_block(jb);
        dirty |= jb->dirty;
        e[n].env = NULL;
        e[n++].from = jb->cur;
        if (other != JN_NONE) {
            jb_enter(jb, other);
            jb->effect = jb->dirty = 0;
        }
    }
    jb_join(jb, dom, e, n, NULL);
    jb->effect = 1;
    jb->dirty = dirty;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    if (to >= 0)
        jb_know_shape(jb, o, (uint32_t)to);
}

void jb_put_field(JB *jb, uint32_t o, uint32_t atom, int site, uint32_t v)
{
    JJFn *fn = jb->inst->fn;
    JGraph *g = jb->g;
    int fb = fn->fb[jb->pc], k, same = 1;
    const JJSite *s;
    const JJPicWay *w;
    JJPicWay tw;

    if (jb->aelem)
        fb &= JF_TYPE;
    if (jb->acc == NULL && (site == REG_IC_NONE || (uint32_t)site >= fn->nsites)) {
        helper_put(jb, o, atom, site, v);
        return;
    }
    s = jb->acc != NULL ? jb->acc : &fn->sites[site];
    if (jb_virt(jb, o) != NULL && JV_PLAIN(jb_virt(jb, o)->shape)) {
        JVObj *vo = jb_virt(jb, o);

        for (k = 0; k <= s->n; k++) {
            w = k < s->n ? &s->w[k] : way_at(jb, s, (int)vo->shape, atom, 1, &tw);
            if (w == NULL || w->shape != (int32_t)vo->shape)
                continue;
            JJ_USE(w, JU_ANY);
            if (w->kind == JP_OWN_W && JJ_FIELD(g->lay, w->off) < vo->n) {
                if (jb_word(jb, w->off, &v) <= 0)
                    break;
                if ((vo = jb_vset(jb, o)) != NULL)
                    vo->f[JJ_FIELD(g->lay, w->off)] = v;
                return;
            }
            if (w->kind == JP_ADD_W && w->hshape >= 0 && JJ_FIELD(g->lay, w->off) == vo->n && vo->n < JJ_MAX_VFIELDS) {
                if (jb_word(jb, w->off, &v) <= 0)
                    break;
                if ((vo = jb_vset(jb, o)) == NULL)
                    return;
                vo->shape = (uint32_t)w->hshape;
                vo->f[vo->n++] = v;
                g->put_epoch_used |= !w->watched;
                return;
            }
        }
    }
    if (jj_at(g, o)->op == J_VOBJ)
        o = jb_materialise(jb, o);
    if (g->failed)
        return;
    {
        /* the shape is known already: no check, so this may come after another store of the same instruction */
        uint32_t q = obj_sure(jb, o);

        k = q == JN_NONE || g->failed ? -1 : known_shape(jb, q);
        w = k < 0 ? NULL : way_at(jb, s, k, atom, 1, &tw);
        if (w != NULL && way_writable(jb, w) &&
            (w->kind == JP_OWN_W || !jb->effect || is_fresh(jb, q, add_room(jb, w)) ||
             find_node(jb, J_CHECK_PLAIN, R_NONE, q, JN_NONE, JN_NONE, add_room(jb, w), rd_ver(jb, J_CHECK_PLAIN),
                       node_hash(J_CHECK_PLAIN, q, JN_NONE, JN_NONE, add_room(jb, w), rd_ver(jb, J_CHECK_PLAIN))) != JN_NONE)) {
            put_way(jb, w, q, atom, site, jb_tag(jb, v));
            return;
        }
    }
    if (jb->effect) {
        ways_or(jb, s, o, atom, site, v, 1);
        return;
    }
    for (k = 0; k < s->n && s->w[k].kind == JP_SETTER && s->w[k].val == s->w[0].val && (s->n == 1 || !s->w[k].own); k++)
        ;
    if (k != 0 && k == s->n && jb->acc == NULL && !s->mega && !s->open && !(fb & (JF_SHAPE | JF_TYPE)) && may_be(jb, o, JT_OBJ)) {
        JJ_USE(s, JU_LIST);
        o = jb_obj(jb, o);
        if (jb->dead)
            return;
        for (k = 0; k < s->n; k++)
            JJ_USE(&s->w[k], JU_ANY);
        if (s->w[0].own)
            jb_check(jb, J_CHECK_IS, R_NONE, 0, o, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)s->w[0].holder), JX_SHAPE);
        else if (s->n == 1 && s->nmore == 0)
            check_shape(jb, o, s->w[0].shape);
        else if (known_shape(jb, o) < 0 || way_of(s, known_shape(jb, o)) == NULL)
            check_shapes(jb, o, s);
        if (!jb->dead)
            jb_setter(jb, &s->w[0], o, v);
        return;
    }
    if (own_accessors(s, JP_SET_OWN) && jb->acc == NULL && !s->mega && !s->open && !(fb & (JF_SHAPE | JF_TYPE)) && may_be(jb, o, JT_OBJ)) {
        JJ_USE(s, JU_LIST);
        o = jb_obj(jb, o);
        if (jb->dead)
            return;
        for (k = 0; k < s->n; k++)
            JJ_USE(&s->w[k], JU_ANY);
        if (s->n == 1)
            check_shape(jb, o, s->w[0].shape);
        else
            check_shapes(jb, o, s);
        if (!jb->dead)
            jb_setter(jb, &s->w[0], o, v);
        return;
    }
    if (s->n == 0 && fb == 0 && !s->mega && !(fn->flags & JFN_AOT)) {
        jb_exit(jb, JX_COLD);
        return;
    }
    JJ_USE(s, JU_LIST);
    if (s->n == 0 || s->mega || s->open || (fb & (JF_SHAPE | JF_TYPE)) || !may_be(jb, o, JT_OBJ)) {
        ways_or(jb, s, o, atom, site, v, 1);
        return;
    }
    for (k = 0; k < s->n; k++)
        same &= s->w[k].kind == JP_OWN_W && s->w[k].off == s->w[0].off && s->w[k].shape >= 0;
    w = &s->w[0];
    if (!same && s->n > 1) {
        for (k = 0; k < s->n && way_writable(jb, &s->w[k]); k++)
            ;
        if (k == s->n) {
            o = jb_obj(jb, o);
            if (!jb->dead)
                put_ways(jb, s, o, atom, site, jb_tag(jb, v));
            return;
        }
    }
    if (!same && !(s->n == 1 && way_writable(jb, w))) {
        ways_or(jb, s, o, atom, site, v, 1);
        return;
    }
    o = jb_obj(jb, o);
    if (jb->dead)
        return;
    if (s->n == 1)
        check_shape(jb, o, w->shape);
    else
        check_shapes(jb, o, s);
    if (!jb->dead)
        put_way(jb, w, o, atom, site, jb_tag(jb, v));
}

/* ---- elements ---- */

static int ta_kind(JB *jb, int cls)
{
    const JJLayout *lay = jb->g->lay;
    return cls >= lay->cls_ta_first && cls <= lay->cls_ta_last ? lay->ta_kind[cls - lay->cls_ta_first] : TA_NONE;
}

/* The kind of the elements that stand side by side in an object of the class `cls`, as the feedback has it (not 0); TA_NONE: it has none. */
static int fb_kind(JB *jb, int cls)
{
    if (cls > JJ_FB_PACKED && cls < JJ_FB_BOTH)
        return cls == JJ_FB_PACKED + JJ_PACKED_I32 ? TA_I32 : TA_F64;
    return ta_kind(jb, jb->g->lay->cls_ta_first + cls - 1);
}

/* The class byte of a place that met a typed array, arrays of numbers and maybe plain ones becomes the one of typed and plain arrays. Returns the one of
   the arrays of numbers, or 0. */
static int mixed_class(int *cls)
{
    const int all = *cls;

    if (!JJ_IS_MIXED(all))
        return 0;
    *cls = JJ_FB_BOTH + (all & (JJ_MIXED_F64 - 1));
    return JJ_FB_PACKED + (all & JJ_MIXED_F64 ? JJ_PACKED_F64 : JJ_PACKED_I32);
}

static void check_fb_class(JB *jb, uint32_t o, int cls)
{
    if (cls > JJ_FB_PACKED)
        jb_check(jb, J_CHECK_ARR, R_NONE, 0, o, JN_NONE, (uint32_t)(cls - JJ_FB_PACKED) << 1, JX_SHAPE);
    else
        jb_check(jb, J_CHECK_CLASS, R_NONE, 0, o, JN_NONE, (uint32_t)(jb->g->lay->cls_ta_first + cls - 1), JX_SHAPE);
}

static uint32_t elem_index(JB *jb, uint32_t k, int fb)
{
    /* seen as a double, too: a whole one is as good */
    return jb_int(jb, (fb & JF_FLOAT) && jj_at(jb->g, k)->rep == R_TAG ? jb_dbl(jb, k) : k);
}

static uint32_t get_in(JB *jb, uint32_t o, uint32_t k, int cls, int fb);

/* An access the function was not seen to make: what is assumed about it is a guess. The engine's own functions have no feedback. */
static int never_ran(const JB *jb, int fb)
{
    return !(fb & JF_RAN) && !(jb->inst->fn->flags & JFN_SELF);
}

static void put_in(JB *jb, uint32_t o, uint32_t k, uint32_t v, int cls, int fb);

/* An access that met plain arrays and typed arrays of one kind: each has code of its own. v: what is stored, or JN_NONE. The result is as it is stored.
   rest: 0, or the class byte of the arrays of numbers that it met, too. */
static uint32_t elem_both(JB *jb, uint32_t o, uint32_t k, uint32_t v, int cls, int rest, int fb)
{
    PEdge e[2];
    uint32_t vals[2], n = 0, t, not, dom = jb->cur, r;
    int effect = jb->effect, dirty = jb->dirty, all = jb->dirty, i;

    if (v != JN_NONE)
        v = jb_tag(jb, v);
    if (cls > JJ_FB_PACKED)
        not = jb_split(jb, jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, jb_node(jb, J_LOAD_STORE_KIND, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0),
                                   jb_i32(jb, cls - JJ_FB_PACKED), JN_NONE, JCC_EQ), &t);
    else
        not = jb_split(jb, jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, jb_node(jb, J_LOAD_CLASS, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0),
                                   jb_i32(jb, (int32_t)jb->g->lay->cls_ta_first + cls - 1), JN_NONE, JCC_EQ), &t);
    if (jb->g->failed)
        return 0;
    for (i = 0; i < 2 && !jb->g->failed; i++) {
        if (i == 0)
            jb->cur = t;
        else
            jb_enter(jb, not);
        if (i != 0 && rest != 0)
            r = elem_both(jb, o, k, v, rest, 0, fb);
        else if (v != JN_NONE)
            put_in(jb, o, k, v, i == 0 ? cls : 0, fb), r = JN_NONE;
        else
            r = get_in(jb, o, k, i == 0 ? cls : 0, fb);
        if (!jb->dead && jb->cur != JN_NONE) {
            if (v == JN_NONE)
                r = jb_tag(jb, r);
            vals[n] = r;
            jb_end_block(jb);
            all |= jb->dirty;
            e[n].env = NULL;
            e[n++].from = jb->cur;
        }
        jb->dead = 0;
        jb->effect = effect;
        jb->dirty = dirty;
        jb->snap_pre = jb->snap_pos = JN_NONE;
    }
    if (jb->g->failed || n == 0) {
        jb->dead = 1;
        return 0;
    }
    r = jb_join(jb, dom, e, n, v == JN_NONE ? vals : NULL);
    if (v != JN_NONE)
        jb->effect = 1;
    jb->dirty = all;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    return r;
}

/* `o[key]` where the key was always the same string or symbol: that the key is this one is known or checked here, and what is left is the access to the
   field of that name. 0: it is any other access; the code may end here in an exit. */
static int named_element(JB *jb, uint32_t key)
{
    const JJFn *fn = jb->inst->fn;
    const JNode *x = jj_at(jb->g, key);
    uint32_t i;

    for (i = 0; i < fn->naccs && fn->accs[i].pc != jb->pc; i++)
        ;
    if (i == fn->naccs || fn->accs[i].s.n == 0)
        return 0;
    if (x->op == J_CONST) {
        if (jb_const_index(jb, fn->accs[i].key) != x->aux)
            return 0;
    } else {
        if (jb->effect || (fn->fb[jb->pc] & JF_TYPE) || x->rep != R_TAG || !(x->type & val_type(fn->accs[i].key)))
            return 0;
        jb_check(jb, J_CHECK_VAL, R_NONE, 0, key, JN_NONE, jb_const_index(jb, fn->accs[i].key), JX_TYPE);
        if (jb->dead || jb->g->failed)
            return 0;
        key = jb_const(jb, fn->accs[i].key);
    }
    JJ_USE(&fn->accs[i], JU_ANY);
    jb->akey = key;
    jb->aelem = 1;
    jb->acc = &fn->accs[i].s;
    return 1;
}

/* `key in o` where the key was always the same string or symbol, for the shapes a read of it was noted for: whether there is something follows from the
   shape. JN_NONE: the engine is asked. */
static uint32_t named_in(JB *jb, uint32_t key, uint32_t o)
{
    const JJFn *fn = jb->inst->fn;
    const JJSite *s;
    uint32_t i, r = JN_NONE;
    int k, there = 0, one = -1, none = -1;

    if (jb->effect || (fn->fb[jb->pc] & JF_TYPE) || jb_virt(jb, o) != NULL || !may_be(jb, o, JT_OBJ))
        return JN_NONE;
    for (i = 0; i < fn->naccs && fn->accs[i].pc != jb->pc; i++)
        ;
    if (i == fn->naccs)
        return JN_NONE;
    s = &fn->accs[i].s;
    if (s->n == 0 || s->mega || s->open)
        return JN_NONE;
    for (k = 0; k < s->n; k++) {
        if (s->w[k].shape < 0)
            return JN_NONE;
        if (s->w[k].kind == JP_ABSENT)
            none = k;
        else
            there++, one = k;
    }
    if ((none >= 0 && there > 1 && s->n - there > 1) || !named_element(jb, key))
        return JN_NONE;
    o = jb_obj(jb, o);
    if (!jb->dead) {
        for (k = 0; k < s->n; k++)
            JJ_USE(&s->w[k], JU_ANY);
        JJ_USE(s, JU_LIST);
        if (s->n == 1)
            check_shape(jb, o, s->w[0].shape);
        else if (known_shape(jb, o) < 0 || way_of(s, known_shape(jb, o)) == NULL)
            check_shapes(jb, o, s);
    }
    if (jb->dead)
        r = JN_NONE;
    else if (there == 0 || none < 0)
        r = jb_bool(jb, there != 0);
    else if (there == 1)
        r = jb_node(jb, J_SHAPE_IS, R_BOOL, JT_BOOL, o, JN_NONE, JN_NONE, (uint32_t)s->w[one].shape);
    else
        r = jb_not(jb, jb_node(jb, J_SHAPE_IS, R_BOOL, JT_BOOL, o, JN_NONE, JN_NONE, (uint32_t)s->w[none].shape));
    jb->acc = NULL;
    jb->aelem = 0;
    return r;
}

/* The class of the receiver at an element site: 0 an array, 255 several kinds, else a typed array's number. */

uint32_t jb_get_element(JB *jb, uint32_t o, uint32_t k)
{
    JJFn *fn = jb->inst->fn;
    int fb = fn->fb[jb->pc], cls = fn->fb[jb->pc + 1], kind, both, rest;

    if (jb->inst->saw != 0)
        cls = self_class(jb, &fb);
    rest = mixed_class(&cls);
    both = cls > JJ_FB_BOTH && cls < 2 * JJ_FB_BOTH;

    {
        int32_t at = varray_elem(jb, o, k);
        if (at >= 0)
            return jb_res(jb, jb_virt(jb, o)->f[at]);
    }
    if (cls == JJ_FB_STRING && !jb->effect && !(fb & (JF_BOUNDS | JF_TYPE | JF_NONNUM)) && may_be(jb, o, JT_STR) && may_be(jb, k, JT_NUM)) {
        uint32_t args[1];

        o = jb_check(jb, J_CHECK_FLAT, R_TAG, JT_STR, o, JN_NONE, 1, JX_TYPE);
        k = jb_int(jb, k);
        if (jb->dead)
            return o;
        jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, k, jb_node(jb, J_STR_LEN, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0), 0, JX_BOUNDS);
        args[0] = jb_node(jb, J_CHARCODE, R_I32, JT_INT, o, k, JN_NONE, 0);
        jj_at(jb->g, args[0])->flags |= NF_NONNEG;
        jb->g->feats |= GF_CHAR;
        return jb_call(jb, J_CALL_P, JH_FROM_CHAR, R_TAG, JT_STR, 1, args);
    }
    if (named_element(jb, k)) {
        uint32_t r = jb_get_field(jb, o, 0, REG_IC_NONE);

        jb->acc = NULL;
        jb->aelem = 0;
        return r;
    }
    if (jb->dead || jb->g->failed)
        return o;
    if (both)
        cls -= JJ_FB_BOTH;
    /* the class number of a typed array does not fit a byte: the recorder stores its distance from the first one, plus one */
    kind = cls != 0 && cls != 255 ? fb_kind(jb, cls) : TA_NONE;
    if (jb->effect || cls == 255 || (cls != 0 && kind == TA_NONE) || (fb & (JF_SHAPE | (cls != 0 && cls < JJ_FB_PACKED ? JF_BOUNDS : 0) | JF_TYPE | JF_NONNUM)) ||
        !may_be(jb, o, JT_OBJ) || !may_be(jb, k, JT_NUM) || jb_virt(jb, o) != NULL) {
        uint32_t args[2] = { o, k };
        return jb_call(jb, J_CALL_H, (fb & JF_NONNUM) && may_be(jb, k, JT_STR) && may_be(jb, o, JT_OBJ) ? JH_GET_NAMED : JH_GET_ELEM, R_TAG, JT_ANY, 2, args);
    }
    o = jb_obj(jb, o);
    if (jb->dead) return o;
    k = elem_index(jb, k, fb);
    if (jb->dead) return o;
    return both ? elem_both(jb, o, k, JN_NONE, cls, rest, fb) : get_in(jb, o, k, cls, fb);
}

static uint32_t get_number(JB *jb, uint32_t o, uint32_t i, int store);
static void arm_end(JB *jb, PEdge *e, uint32_t *vals, uint32_t *n, uint32_t r, int *all);

/* Element `k` of an array of numbers of the kind `store`, which was checked, or what is found where it has none. */
static uint32_t number_or(JB *jb, uint32_t o, uint32_t k, int store)
{
    PEdge e[2];
    uint32_t vals[2], n = 0, t, not, dom = jb->cur, r;
    int effect = jb->effect, dirty = jb->dirty, all = jb->dirty;

    not = jb_split(jb, jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, k, jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0), JN_NONE, JCC_B), &t);
    if (jb->g->failed)
        return o;
    jb->cur = t;
    arm_end(jb, e, vals, &n, get_number(jb, o, k, store), &all);
    jb->dead = 0;
    jb->effect = effect;
    jb->dirty = dirty;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    jb_enter(jb, not);
    arm_end(jb, e, vals, &n, jb_check(jb, J_ELEM_OR, R_TAG, JT_ANY, o, k, 0, JX_SHAPE), &all);
    jb->dead = 0;
    if (jb->g->failed || n == 0) {
        jb->dead = 1;
        return o;
    }
    r = jb_join(jb, dom, e, n, vals);
    jb->effect = effect;
    jb->dirty = all;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    return r;
}

static uint32_t get_in(JB *jb, uint32_t o, uint32_t k, int cls, int fb)
{
    uint32_t n, e, r;
    int kind = cls != 0 ? fb_kind(jb, cls) : TA_NONE;

    if (cls == 0)
        jb_check(jb, J_CHECK_ARR, R_NONE, 0, o, JN_NONE, never_ran(jb, fb), JX_SHAPE);
    else
        check_fb_class(jb, o, cls);
    if (cls == 0 && (fb & JF_BOUNDS))
        return jb_check(jb, J_ELEM_OR, R_TAG, JT_ANY, o, k, 0, JX_SHAPE);
    if (cls > JJ_FB_PACKED && (fb & JF_BOUNDS))
        return number_or(jb, o, k, cls - JJ_FB_PACKED);
    n = jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
    jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, k, n, 0, JX_BOUNDS);
    e = jb_node(jb, J_LOAD_ELEMS, R_PTR, 0, o, JN_NONE, JN_NONE, 0);
    if (cls == 0)
        return jb_check3(jb, J_LOAD_ELEM, R_TAG, JT_ANY, e, k, o, 0, JX_BOUNDS);
    r = jb_node(jb, J_LOAD_TA, kind >= TA_F32 ? R_F64 : R_I32, kind >= TA_F32 ? JT_DBL : JT_INT, e, k, o, (uint32_t)kind);
    if (kind == TA_U32)
        r = shr_result(jb, r, fb);
    return r;
}

/* The engine's own `map` or `filter` stores an element of its result `o`, `v`. A filter's result has the storage of the array it is made from. That of a
   map is chosen here, where the type of what its function returned is known: the call that makes the array is changed to make that one. The class byte of
   the store; its other feedback in `fb`. */
static int made_class(JB *jb, uint32_t v, int *fb)
{
    JNode *c = jj_at(jb->g, jb->inst->made);
    const int type = jj_at(jb->g, v)->type;

    if (c->aux == JH_ARR_LIKE)
        return self_class(jb, fb);
    *fb = JF_RAN;
    if (type == 0 || (type & ~JT_NUM) || (c->aux != JH_ARR_PRISTINE && c->aux != JH_ARR_DOUBLES && type != JT_INT))
        return 0;
    if (c->aux == JH_ARR_PRISTINE)
        c->aux = type == JT_INT ? JH_ARR_INTS : JH_ARR_DOUBLES;
    return JJ_FB_PACKED + (c->aux == JH_ARR_INTS ? JJ_PACKED_I32 : JJ_PACKED_F64);
}

static void put_element(JB *jb, uint32_t o, uint32_t k, uint32_t v)
{
    JJFn *fn = jb->inst->fn;
    int fb = fn->fb[jb->pc], cls = fn->fb[jb->pc + 1], kind, rest, both;

    if (jb->inst->saw != 0 && jb->inst->made != JN_NONE)
        cls = made_class(jb, v, &fb);
    rest = mixed_class(&cls);
    both = cls > JJ_FB_BOTH && cls < 2 * JJ_FB_BOTH;
    {
        int32_t at = varray_elem(jb, o, k);
        if (at >= 0) {
            JVObj *vo = jb_vset(jb, o);

            if (vo != NULL)
                vo->f[at] = v;
            return;
        }
    }
    if (named_element(jb, k)) {
        jb_put_field(jb, o, 0, REG_IC_NONE, v);
        jb->acc = NULL;
        jb->aelem = 0;
        return;
    }
    if (jb->dead || jb->g->failed)
        return;
    if (both)
        cls -= JJ_FB_BOTH;
    kind = cls != 0 && cls != 255 ? fb_kind(jb, cls) : TA_NONE;
    if (jb->effect || cls == 255 || (cls != 0 && kind == TA_NONE) || (fb & (JF_SHAPE | (cls != 0 ? JF_BOUNDS : 0) | JF_TYPE | JF_NONNUM)) ||
        !may_be(jb, o, JT_OBJ) || !may_be(jb, k, JT_NUM) || jb_virt(jb, o) != NULL ||
        (cls != 0 && (!may_be(jb, v, JT_NUM) || (cls < JJ_FB_PACKED && jb->g->lay->ta_frozen)))) {
        uint32_t args[3] = { o, k, v };
        jb_call(jb, J_CALL_H, (fb & JF_NONNUM) && may_be(jb, k, JT_STR) && may_be(jb, o, JT_OBJ) ? JH_PUT_NAMED : JH_PUT_ELEM, R_NONE, 0, 3, args);
        return;
    }
    if (cls != 0 && cls < JJ_FB_PACKED)
        jb->g->ta_put_used = 1;
    o = jb_obj(jb, o);
    if (!jb->dead)
        k = elem_index(jb, k, fb);
    if (jb->dead)
        return;
    if (both)
        elem_both(jb, o, k, v, cls, rest, fb);
    else
        put_in(jb, o, k, v, cls, fb);
}

/* Element `k`, which there is, of an array of numbers gets `v`, which is one of them. */
static void put_number(JB *jb, uint32_t o, uint32_t k, uint32_t v, int kind)
{
    uint32_t e = jb_node(jb, J_LOAD_ELEMS, R_PTR, 0, o, JN_NONE, JN_NONE, 0);

    jb_node(jb, J_STORE_TA, R_NONE, 0, e, k, v, (uint32_t)kind);
    if (!jb->g->failed) {
        /* the array itself must outlive the pointer into its buffer: aux 1 keeps this use of it */
        jb_raw(jb, J_CHECK_OBJ, R_OBJ, JT_OBJ, o, JN_NONE, JN_NONE, 1);
        jj_at(jb->g, jb->g->n.n - 1)->flags |= NF_KNOWN;
    }
}

/* The kind of the storage of numbers that arrays had at a call or at a loop's step (JJ_STORE_SAW); 0: only values. Ints and doubles: an array of ints
   became one of doubles there, as they do. */
int jb_saw_numbers(const JB *jb)
{
    int saw = jb->inst->fn->fb[jb->pc + 1];

    return jb->g->lay->off_arr_store == 0 ? 0 : saw & JJ_STORE_SAW(JJ_PACKED_F64) ? JJ_PACKED_F64 : saw & JJ_STORE_SAW(JJ_PACKED_I32) ? JJ_PACKED_I32 : 0;
}

/* Element `i`, which there is, of an array of numbers of the kind `store`, which was checked. */
static uint32_t get_number(JB *jb, uint32_t o, uint32_t i, int store)
{
    return jb_node(jb, J_LOAD_TA, store == JJ_PACKED_F64 ? R_F64 : R_I32, store == JJ_PACKED_F64 ? JT_DBL : JT_INT,
                   jb_node(jb, J_LOAD_ELEMS, R_PTR, 0, o, JN_NONE, JN_NONE, 0), i, o, store == JJ_PACKED_F64 ? TA_F64 : TA_I32);
}

/* One of several ways that were split off is done: its result, if it got to its end. */
static void arm_end(JB *jb, PEdge *e, uint32_t *vals, uint32_t *n, uint32_t r, int *all)
{
    if (!jb->dead && jb->cur != JN_NONE) {
        vals[*n] = jb_tag(jb, r);
        jb_end_block(jb);
        *all |= jb->dirty;
        e[*n].env = NULL;
        e[(*n)++].from = jb->cur;
    }
}

/* Element `i`, which there is, of an array of any storage, where numbers were seen: of the kind `store`, or values. */
uint32_t jb_any_element(JB *jb, uint32_t o, uint32_t i, int store)
{
    PEdge e[2];
    uint32_t vals[2], n = 0, t, not, dom = jb->cur, r;
    int effect = jb->effect, dirty = jb->dirty, all = jb->dirty;

    if (!(jb->inst->fn->fb[jb->pc + 1] & JJ_STORE_VALUES)) {
        jb_check(jb, J_CHECK_ARR, R_NONE, 0, o, JN_NONE, (uint32_t)store << 1, JX_SHAPE);
        return get_number(jb, o, i, store);
    }
    not = jb_split(jb, jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, jb_node(jb, J_LOAD_STORE_KIND, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0), jb_i32(jb, store), JN_NONE, JCC_EQ), &t);
    if (jb->g->failed)
        return o;
    jb->cur = t;
    arm_end(jb, e, vals, &n, get_number(jb, o, i, store), &all);
    jb->dead = 0;
    jb->effect = effect;
    jb->dirty = dirty;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    jb_enter(jb, not);
    jb_check(jb, J_CHECK_ARR, R_NONE, 0, o, JN_NONE, 0, JX_SHAPE);
    r = jb_check3(jb, J_LOAD_ELEM, R_TAG, JT_ANY, jb_node(jb, J_LOAD_ELEMS, R_PTR, 0, o, JN_NONE, JN_NONE, 0), i, o, 0, JX_BOUNDS);
    arm_end(jb, e, vals, &n, r, &all);
    jb->dead = 0;
    if (jb->g->failed || n == 0) {
        jb->dead = 1;
        return o;
    }
    r = jb_join(jb, dom, e, n, vals);
    jb->effect = effect;
    jb->dirty = all;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    return r;
}

/* `o.pop()` of an array of values, which was checked. */
uint32_t jb_pop_value(JB *jb, uint32_t o)
{
    uint32_t i, v;

    jb_check(jb, J_CHECK_END, R_NONE, 0, o, JN_NONE, 1, JX_BOUNDS);     /* a hole elsewhere does no harm */
    i = jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
    jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, jb_i32(jb, 0), i, 0, JX_BOUNDS);
    i = jb_node(jb, J_ISUBW, R_I32, JT_INT, i, jb_i32(jb, 1), JN_NONE, 0);
    v = jb_check3(jb, J_LOAD_ELEM, R_TAG, JT_ANY, jb_node(jb, J_LOAD_ELEMS, R_PTR, 0, o, JN_NONE, JN_NONE, 0), i, o, 0, JX_BOUNDS);
    jb_check3(jb, J_STORE_ELEM, R_NONE, 0, o, i, jb_undef(jb), 0, JX_BOUNDS);
    jb_node(jb, J_SHRINK, R_NONE, 0, o, JN_NONE, JN_NONE, 0);
    return v;
}

/* `o.pop()` where arrays of numbers of the kind `store` were seen. */
uint32_t jb_pop_number(JB *jb, uint32_t o, int store)
{
    PEdge e[2];
    uint32_t vals[2], n = 0, t, not = JN_NONE, dom = jb->cur, i, r = o;
    int effect = jb->effect, dirty = jb->dirty, all = jb->dirty;

    if (jb->inst->fn->fb[jb->pc + 1] & JJ_STORE_VALUES) {
        not = jb_split(jb, jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, jb_node(jb, J_LOAD_STORE_KIND, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0), jb_i32(jb, store), JN_NONE, JCC_EQ), &t);
        if (jb->g->failed)
            return o;
        jb->cur = t;
    }
    jb_check(jb, J_CHECK_ARR, R_NONE, 0, o, JN_NONE, (uint32_t)store << 1, JX_BOUNDS);
    jb_check(jb, J_CHECK_END, R_NONE, 0, o, JN_NONE, 1, JX_BOUNDS);
    i = jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
    jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, jb_i32(jb, 0), i, 0, JX_BOUNDS);
    if (!jb->dead) {
        r = get_number(jb, o, jb_node(jb, J_ISUBW, R_I32, JT_INT, i, jb_i32(jb, 1), JN_NONE, 0), store);
        jb_node(jb, J_SHRINK, R_NONE, 0, o, JN_NONE, JN_NONE, 0);
    }
    if (not == JN_NONE)
        return r;
    arm_end(jb, e, vals, &n, r, &all);
    jb->dead = 0;
    jb->effect = effect;
    jb->dirty = dirty;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    jb_enter(jb, not);
    jb_check(jb, J_CHECK_ARR, R_NONE, 0, o, JN_NONE, 0, JX_BOUNDS);
    if (!jb->dead)
        r = jb_pop_value(jb, o);
    arm_end(jb, e, vals, &n, r, &all);
    jb->dead = 0;
    if (jb->g->failed || n == 0) {
        jb->dead = 1;
        return o;
    }
    r = jb_join(jb, dom, e, n, vals);
    jb->effect = 1;
    jb->dirty = all;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    return r;
}

/* `o.push(v)` where arrays of numbers of the kind `store` were seen. An array begins as one of values and becomes one of numbers when it grows: one that has
   room is stored into here in either form, and the helper does the rest. */
uint32_t jb_push_number(JB *jb, uint32_t o, uint32_t v, int store)
{
    PEdge e[3];
    uint32_t vals[3], n = 0, t, not, dom = jb->cur, i, r, c[2] = { o, v };
    int effect = jb->effect, dirty = jb->dirty, all = jb->dirty;

    jb_check(jb, J_CHECK_ARR, R_NONE, 0, o, JN_NONE, JJ_ANY_STORE << 1, JX_BOUNDS);
    not = jb_split(jb, jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, jb_node(jb, J_LOAD_STORE_KIND, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0), jb_i32(jb, store), JN_NONE, JCC_EQ), &t);
    if (jb->g->failed)
        return o;
    jb->cur = t;
    r = store == JJ_PACKED_F64 ? jb_dbl(jb, v) : jb_int(jb, v);
    if (!jb->dead) {
        i = jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
        jb_check(jb, J_GROW, R_NONE, 0, o, i, 1 | (uint32_t)store << 2, JX_BOUNDS);
        jb->effect = 1;
        put_number(jb, o, i, r, store == JJ_PACKED_F64 ? TA_F64 : TA_I32);
        arm_end(jb, e, vals, &n, jb_node(jb, J_IADDW, R_I32, JT_INT, i, jb_i32(jb, 1), JN_NONE, 0), &all);
    }
    jb->dead = 0;
    jb->effect = effect;
    jb->dirty = dirty;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    jb_enter(jb, not);
    not = jb_split(jb, jb_node(jb, J_ICMP, R_BOOL, JT_BOOL, jb_node(jb, J_LOAD_ROOM, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0), jb_i32(jb, 0), JN_NONE, JCC_GT), &t);
    if (jb->g->failed)
        return o;
    jb->cur = t;
    r = jb_tag(jb, v);
    i = jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
    jb_check(jb, J_GROW, R_NONE, 0, o, i, 1, JX_BOUNDS);
    jb_check3(jb, J_STORE_ELEM, R_NONE, 0, o, i, r, 0, JX_BOUNDS);
    jb->effect = 1;
    arm_end(jb, e, vals, &n, jb_node(jb, J_IADDW, R_I32, JT_INT, i, jb_i32(jb, 1), JN_NONE, 0), &all);
    jb->dead = 0;
    jb->effect = effect;
    jb->dirty = dirty;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    jb_enter(jb, not);
    arm_end(jb, e, vals, &n, jb_call(jb, J_CALL_H, JH_PUSH, R_TAG, JT_NUM, 2, c), &all);
    jb->dead = 0;
    if (jb->g->failed || n == 0) {
        jb->dead = 1;
        return o;
    }
    r = jb_join(jb, dom, e, n, vals);
    jb->effect = 1;
    jb->dirty = all;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    return r;
}

static void put_in(JB *jb, uint32_t o, uint32_t k, uint32_t v, int cls, int fb)
{
    uint32_t n;
    int kind = cls != 0 ? fb_kind(jb, cls) : TA_NONE;

    if (cls == 0)
        jb_check(jb, J_CHECK_ARR, R_NONE, 0, o, JN_NONE, never_ran(jb, fb), JX_SHAPE);
    else
        check_fb_class(jb, o, cls);
    if (cls == 0)
        v = jb_tag(jb, v);              /* nothing comes between making room and the store, so that they can be one */
    if (cls > JJ_FB_PACKED && (fb & JF_OVERFLOW)) {
        /* once there is room nothing may fail any more: the number is known to fit before */
        v = kind >= TA_F32 ? jb_dbl(jb, v) : jb_int(jb, v);
        if (jb->dead)
            return;
        jb_check(jb, J_GROW, R_NONE, 0, o, k, (uint32_t)(cls - JJ_FB_PACKED) << 2, JX_BOUNDS);
        jb->effect = 1;
        put_number(jb, o, k, v, kind);
        return;
    }
    if (cls == 0 && (fb & JF_BOUNDS)) {
        /* anywhere: over a hole or past the end, too */
        jb_check(jb, J_GROW, R_NONE, 0, o, k, 2, JX_SHAPE);
    } else if (cls == 0 && (fb & JF_OVERFLOW)) {
        jb_check(jb, J_GROW, R_NONE, 0, o, k, 0, JX_BOUNDS);
    } else {
        n = jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
        jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, k, n, 0, JX_BOUNDS);
    }
    if (cls == 0) {
        jb_check3(jb, J_STORE_ELEM, R_NONE, 0, o, k, v, 0, JX_BOUNDS);
        jb->effect = 1;
        return;
    }
    if (kind >= TA_F32) {
        v = jb_dbl(jb, v);
    } else if (cls > JJ_FB_PACKED) {
        v = jb_int(jb, v);              /* any other number gives the array another storage */
    } else if (kind == TA_U8C) {
        if (jj_at(jb->g, v)->rep == R_F64 || (fb & JF_FLOAT)) {
            /* rounds to even, and NaN gives 0: FROUND, then the clamp of the saturating conversion */
            v = jb_round(jb, 0, jb_dbl(jb, v));
            v = jb_fcall2(jb, JH_FMIN, jb_fcall2(jb, JH_FMAX, v, jb_f64(jb, 0.0)), jb_f64(jb, 255.0));
            v = jb_node(jb, J_F64_WRAP, R_I32, JT_INT, v, JN_NONE, JN_NONE, 0);
        } else {
            v = jb_node(jb, J_ICLAMP8, R_I32, JT_INT, jb_int(jb, v), JN_NONE, JN_NONE, 0);
        }
    } else {
        v = jb_to_int32(jb, v, fb);
    }
    if (jb->dead)
        return;
    put_number(jb, o, k, v, kind);
}

static uint32_t get_length(JB *jb, uint32_t o, int site)
{
    JJFn *fn = jb->inst->fn;
    int fb = fn->fb[jb->pc], kind = fn->fb[jb->pc + 1];
    int t = jj_at(jb->g, o)->type;

    (void)site;
    if (jb_virt(jb, o) != NULL && jb_virt(jb, o)->shape == JV_ARRAY)
        return jb_i32(jb, (int32_t)jb_virt(jb, o)->n);
    if (kind == JJ_LEN_NAME) {
        uint32_t i;

        for (i = 0; i < fn->naccs && fn->accs[i].pc != jb->pc; i++)
            ;
        if (i != fn->naccs && named_element(jb, jb_const(jb, fn->accs[i].key))) {
            uint32_t r = jb_get_field(jb, o, 0, REG_IC_NONE);

            jb->acc = NULL;
            jb->aelem = 0;
            return r;
        }
    }
    if (!jb->effect && !(fb & (JF_SHAPE | JF_TYPE))) {
        if (t == JT_STR || (kind == 1 && (t & JT_STR))) {
            if (t != JT_STR)
                o = jb_check(jb, J_CHECK_TEXT, R_TAG, JT_STR, o, JN_NONE, 0, JX_TYPE);
            return jb_node(jb, J_STR_LEN, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
        }
        if (kind == 0 && (t & JT_OBJ) && jb_virt(jb, o) == NULL) {
            o = jb_obj(jb, o);
            if (jb->dead) return o;
            jb_check(jb, J_CHECK_LENGTH, R_NONE, 0, o, JN_NONE, 0, JX_SHAPE);
            return jb_int(jb, load_slot(jb, o, (uint32_t)jb->g->lay->off_arr_body));
        }
        if (kind >= JJ_LEN_TA && kind < JJ_LEN_TA + 16 && jb->g->in->ta_shape[kind - JJ_LEN_TA] >= 0 && (t & JT_OBJ) && jb_virt(jb, o) == NULL) {
            o = jb_obj(jb, o);
            if (jb->dead) return o;
            check_shape(jb, o, jb->g->in->ta_shape[kind - JJ_LEN_TA]);
            return jb->dead ? o : jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, o, JN_NONE, JN_NONE, 0);
        }
    }
    {
        uint32_t args[1] = { o };
        return jb_call(jb, J_CALL_H, JH_GET_LENGTH, R_TAG, JT_ANY, 1, args);
    }
}

uint32_t jb_check3(JB *jb, int op, int rep, int type, uint32_t a, uint32_t b, uint32_t c, uint32_t aux, int reason)
{
    uint32_t n0 = jb->g->n.n, id = jb_node(jb, op, rep, type, a, b, c, aux);

    if (id >= n0 && !jb->g->failed)
        jb->g->reason[id] = (uint8_t)reason;
    return id;
}

/* ---- one instruction ---- */

#define REG(x)  (jf_load_reg(jb, in, (uint32_t)(x)))
#define VAR(x)  (jf_load_var(jb, in, (uint32_t)(x)))
#define SETV(x, n) do { uint32_t m_ = (n); if (!jb->g->failed && !jb->dead) jf_store_var(jb, in, (uint32_t)(x), m_); } while (0)
#define SETR(x, n) do { uint32_t n_ = (n); if (!jb->g->failed && !jb->dead) jf_store_reg(jb, in, (uint32_t)(x), n_); } while (0)

static uint32_t not_uninit(JB *jb, uint32_t v)
{
    if (!(jj_at(jb->g, v)->type & JT_UNINIT))
        return v;
    if (jj_at(jb->g, v)->type == JT_UNINIT) {
        jb_exit(jb, JX_COLD);           /* the interpreter throws */
        return v;
    }
    return jb_check(jb, J_CHECK_NOTUNINIT, R_TAG, jj_at(jb->g, v)->type & ~JT_UNINIT, v, JN_NONE, 0, JX_TYPE);
}

/* Where the variable `slot` that `fn` captured has its value. */
static uint32_t cell_ptr(JB *jb, uint32_t fn, uint32_t slot)
{
    const JJFobj *o = jb_fobj_of(jb, fn);

    if (o != NULL && slot < o->ncells && o->cells[2 * slot] != 0)
        o->cused[slot] |= 1;
    if (o != NULL && slot < o->ncells && o->cells[2 * slot] != 0)
        return jb_node(jb, J_CONST, R_PTR, 0, JN_NONE, JN_NONE, JN_NONE, jb_const_index(jb, o->cells[2 * slot]));
    return jb_node(jb, J_CELL_PTR, R_PTR, 0, fn, JN_NONE, JN_NONE, slot);
}

/* The function runs with the one function object there is. */
void jb_self_check(JB *jb, Inst *in)
{
    if (jb->g->in->self_obj == NULL || in->fn->ncells == 0 || jb->dead)
        return;
    jb_check(jb, J_CHECK_IS, R_NONE, 0, in->callee, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)jb->g->in->self_obj), JX_SELF);
    jb->selfk = 1;
}

static uint32_t load_cell(JB *jb, uint32_t slot, int check)
{
    uint32_t v, p, fn = jb_res(jb, jb->inst->callee), own = jf_own_cell(jb, &fn, &slot);
    const JJFobj *o;

    if (own != JN_NONE) {
        v = jf_cell_get(jb, own);
        return check ? not_uninit(jb, v) : v;
    }
    o = jb_fobj_of(jb, fn);
    if (o != NULL && slot < o->ncells && o->fixed[slot])
        return jb_const(jb, o->cells[2 * slot + 1]);
    if (jb->cellfact.fn == fn && jb->cellfact.slot == slot && jb->cellfact.ver == jb->ver[5] &&
        dominates(jb, jb->cellfact.block, jb->cur))
        return jb->cellfact.val;            /* what was just stored; never the mark of a variable without a value */
    p = cell_ptr(jb, fn, slot);
    v = jb_node(jb, J_LOAD_VAR, R_TAG, JT_ANY | JT_UNINIT, p, JN_NONE, JN_NONE, 0);
    if (o != NULL && slot < o->ncells && o->cells[2 * slot + 1] != 0 && !jb->effect && !(jb->inst->fn->fb[jb->pc] & JF_SHAPE)) {
        o->cused[slot] |= 2;
        jb_check(jb, J_CHECK_IS, R_NONE, 0, v, JN_NONE, jb_const_index(jb, o->cells[2 * slot + 1]), JX_SHAPE);
        return jb_const(jb, o->cells[2 * slot + 1]);
    }
    return check ? not_uninit(jb, v) : v;
}

static void store_cell(JB *jb, uint32_t slot, uint32_t v)
{
    uint32_t p, fn = jb_res(jb, jb->inst->callee), own = jf_own_cell(jb, &fn, &slot);

    if (own != JN_NONE) {
        jf_cell_set(jb, own, v);
        return;
    }
    v = jb_tag(jb, v);
    fn = jb_res(jb, fn);
    if (jb->g->failed)
        return;
    p = cell_ptr(jb, fn, slot);
    jb_node(jb, J_STORE_VAR, R_NONE, 0, p, v, JN_NONE, 0);
    jb->cellfact.fn = jj_at(jb->g, v)->type & JT_UNINIT ? JN_NONE : fn;
    jb->cellfact.slot = slot;
    jb->cellfact.val = v;
    jb->cellfact.ver = jb->ver[5];
    jb->cellfact.block = jb->cur;
}

static uint32_t cpool_value(JB *jb, int kind, int32_t idx)
{
    JJFn *fn = jb->inst->fn;

    if (kind == 0) {
        if ((uint32_t)idx >= fn->npool)
            return jb_fail(jb, "constant index"), 0;
        return jb_const(jb, fn->pool[idx]);
    }
    /* an atom's string: made by the helper when the snapshot has no value for it */
    {
        uint32_t lo = 0, hi = fn->natomv;

        while (lo < hi) {
            uint32_t mid = (lo + hi) / 2;

            if (fn->atomv[mid].pc < jb->pc)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo < fn->natomv && fn->atomv[lo].pc == jb->pc)
            return jb_const(jb, fn->atomv[lo].v);
    }
    {
        uint32_t args[2] = { jb_num(jb, (uint32_t)idx), jb_ptr(jb, fn->b) };
        return jb_call(jb, J_CALL_P, JH_ARRAY_CONST, R_TAG, JT_STR, 2, args);
    }
}

static uint32_t this_value(JB *jb)
{
    Inst *in = jb->inst;
    int t = jj_at(jb->g, in->thisv)->type;

    if ((in->fn->flags & JFN_STRICT) || t == JT_OBJ)
        return jb_res(jb, in->thisv);
    if (!(t & ~JT_NULLISH))
        return jb_const(jb, (uint64_t)(uintptr_t)jb->g->in->global_obj);
    /* it stays as it is when it is an object, as it was in every call seen */
    if (!(in->fn->fb[jb->pc] & JF_TYPE) && !jb->effect && (t & JT_OBJ))
        return jb_obj(jb, in->thisv);
    {
        uint32_t args[1] = { in->thisv };
        return jb_call(jb, J_CALL_A, JH_THIS, R_TAG, JT_OBJ, 1, args);
    }
}

static const uint8_t pair_op[] = { REG_BIN_ADD, REG_BIN_SUB, REG_BIN_AND, REG_BIN_OR, REG_BIN_XOR, REG_BIN_SHL, REG_BIN_SAR,
                                   REG_BIN_SHR, REG_BIN_MUL };

/* Two operators in one instruction. When the first could not be done without an effect, the second takes the helper (arith sees it). */
static uint32_t pair(JB *jb, int k, uint32_t a, uint32_t b, uint32_t c, int rev)
{
    uint32_t t;
    int o1 = k >> 4, o2 = k & 15;     /* the caller took REG_PAIR_REV off */

    if (o1 >= (int)sizeof(pair_op) || o2 >= (int)sizeof(pair_op))
        return jb_fail(jb, "operator pair"), 0;
    jb->extra[jb->nextra++] = &c;
    t = binary(jb, pair_op[o1], a, b);
    jb->nextra--;
    if (jb->dead)
        return t;
    return rev ? binary(jb, pair_op[o2], c, t) : binary(jb, pair_op[o2], t, c);
}

static int cmp_op(int op)
{
    switch (op) {
    case ROP_branch_lt_s: return REG_BIN_LT;
    case ROP_branch_nlt_s: return REG_BIN_LT | REG_CMP_INVERT;
    case ROP_branch_lte_s: return REG_BIN_LTE;
    case ROP_branch_nlte_s: return REG_BIN_LTE | REG_CMP_INVERT;
    case ROP_branch_gt_s: return REG_BIN_GT;
    case ROP_branch_ngt_s: return REG_BIN_GT | REG_CMP_INVERT;
    case ROP_branch_gte_s: return REG_BIN_GTE;
    case ROP_branch_ngte_s: return REG_BIN_GTE | REG_CMP_INVERT;
    case ROP_branch_eq_s: return REG_BIN_EQ;
    default: return REG_BIN_NEQ;
    }
}

static int bin_op(int op)
{
    switch (op) {
    case ROP_mul: return REG_BIN_MUL;
    case ROP_add: return REG_BIN_ADD;
    case ROP_sub: return REG_BIN_SUB;
    case ROP_div: return REG_BIN_DIV;
    case ROP_mod: return REG_BIN_MOD;
    case ROP_pow: return REG_BIN_POW;
    case ROP_bitand: return REG_BIN_AND;
    case ROP_bitor: return REG_BIN_OR;
    case ROP_bitxor: return REG_BIN_XOR;
    case ROP_shl: return REG_BIN_SHL;
    case ROP_sar: return REG_BIN_SAR;
    case ROP_shr: return REG_BIN_SHR;
    case ROP_lt: return REG_BIN_LT;
    case ROP_lte: return REG_BIN_LTE;
    case ROP_gt: return REG_BIN_GT;
    case ROP_gte: return REG_BIN_GTE;
    case ROP_eq: return REG_BIN_EQ;
    case ROP_neq: return REG_BIN_NEQ;
    case ROP_strict_eq: return REG_BIN_STRICT_EQ;
    case ROP_strict_neq: return REG_BIN_STRICT_NEQ;
    case ROP_instanceof: return REG_BIN_INSTANCEOF;
    default: return REG_BIN_IN;
    }
}

static void do_return(JB *jb, uint32_t v)
{
    Inst *in = jb->inst;

    if (jb->cur == JN_NONE || jb->g->failed || jb->dead)
        return;
    if (in->parent == NULL) {
        jb_raw(jb, J_RETURN, R_NONE, 0, jb_tag(jb, v), JN_NONE, JN_NONE, 0);
    } else {
        RetEdge r;

        jb_end_block(jb);
        r.from = jb->cur;
        r.val = v;
        r.dirty = jb->dirty;
        if (!jj_push(jb->g->a, &in->rets, r))
            jb_fail(jb, "memory");
    }
    jb->cur = JN_NONE;
}

/* Make what the profiler saw at the current instruction stand for an inline cache. `key`: the private name or function that has to be the
   same as then, or JN_NONE. 0: the code ends here in an exit. */
static int acc_begin(JB *jb, uint32_t key)
{
    static JJSite never, unknown = { .mega = 1 };
    const JJFn *fn = jb->inst->fn;
    int fb = fn->fb[jb->pc];
    uint32_t i;

    jb->akey = key;
    jb->acc = fb == 0 && !(fn->flags & JFN_AOT) ? &never : &unknown;
    for (i = 0; i < fn->naccs && fn->accs[i].pc != jb->pc; i++)
        ;
    if (i == fn->naccs || fn->accs[i].s.n == 0 || (fb & (JF_SHAPE | JF_TYPE)))
        return 1;
    JJ_USE(&fn->accs[i], JU_ANY);
    if (key != JN_NONE) {
        uint32_t k = jb_const_index(jb, fn->accs[i].key);

        if (jj_at(jb->g, key)->op != J_CONST || jj_at(jb->g, key)->aux != k)
            jb_check(jb, J_CHECK_VAL, R_NONE, 0, jb_tag(jb, key), JN_NONE, k, JX_SHAPE);
    }
    jb->acc = &fn->accs[i].s;
    return !jb->dead && !jb->g->failed;
}

uint32_t jb_get_private(JB *jb, uint32_t o, uint32_t key)
{
    uint32_t r = acc_begin(jb, key) ? jb_get_field(jb, o, 0, REG_IC_NONE) : jb_undef(jb);

    jb->acc = NULL;
    return r;
}

/* The mark a class with private methods leaves on its instances: one more property. 0: the instruction itself has to run. */
int jb_add_brand(JB *jb, uint32_t o, uint32_t home)
{
    int k, ok;

    ok = !jb->effect && acc_begin(jb, home) && !jb->acc->mega && jb->acc->n != 0;
    if (jb->dead || jb->g->failed) {
        jb->acc = NULL;
        return 1;
    }
    if (ok && jb_virt(jb, o) != NULL) {
        for (k = 0; k < jb->acc->n && jb->acc->w[k].shape != (int32_t)jb_virt(jb, o)->shape; k++)
            ;
        ok = k < jb->acc->n;
    }
    if (ok)
        jb_put_field(jb, o, 0, SITE_DEFINE, jb_undef(jb));
    jb->acc = NULL;
    return ok;
}

void jb_put_private(JB *jb, uint32_t o, uint32_t key, uint32_t v, int define)
{
    if (acc_begin(jb, key))
        jb_put_field(jb, o, 0, define ? SITE_DEFINE : (int)REG_IC_NONE, v);
    jb->acc = NULL;
}

/* A property of an object literal or a class field. */
static void define_field(JB *jb, uint32_t o, uint32_t atom, uint32_t v)
{
    if (acc_begin(jb, JN_NONE))
        jb_put_field(jb, o, atom, SITE_DEFINE, v);
    jb->acc = NULL;
}

/* The object v[0], which is not in memory yet, takes the properties of others whose shapes are known: their fields are read, and all of the literal is
   made at once. v[1] and on are the others, `rest`: x of `{...x}` and that whose names are left out. 0: nothing was done. */
int jb_copy_props(JB *jb, const uint32_t *v, int n, int rest)
{
    JGraph *g = jb->g;
    JJFn *fn = jb->inst->fn;
    const JVObj *vo[4];
    uint32_t f[JJ_MAX_VFIELDS], o[4], i;
    JJAcc *a;
    JVObj *to;
    int k;

    for (i = 0; i < fn->naccs && fn->accs[i].pc != jb->pc; i++)
        ;
    if (i == fn->naccs || (a = &fn->accs[i])->map == NULL || a->s.n != n || jb->effect || (fn->fb[jb->pc] & (JF_SHAPE | JF_TYPE)) || a->nmap > JJ_MAX_VFIELDS ||
        a->s.w[0].hshape < 0)
        return 0;
    for (k = 0; k < n; k++) {
        o[k] = v[k];
        vo[k] = jb_virt(jb, v[k]);
        if (vo[k] != NULL ? (int32_t)vo[k]->shape != a->s.w[k].shape : k == 0 || (rest && k == 2) || !may_be(jb, v[k], JT_OBJ) || a->s.w[k].shape < 0)
            return 0;
    }
    /* what comes from an object that has words fits in another one that has them */
    for (i = 0; i < a->nmap && (g->in->shapes[a->s.w[0].hshape].at & JJ_NARROW); i++) {
        k = a->map[i] >> 8;
        if (vo[k] != NULL && !(g->in->shapes[a->s.w[k].shape].at & JJ_NARROW) && fits_word(jb, jb_res(jb, vo[k]->f[a->map[i] & 255])) == 0)
            return 0;
    }
    a->used = 1;
    for (k = 0; k < n; k++)
        JJ_USE(&a->s.w[k], JU_ANY);
    for (k = 1; k < n; k++) {
        if (vo[k] != NULL)
            continue;
        o[k] = jb_obj(jb, o[k]);
        if (jb->dead)
            return 1;
        jb_check(jb, J_CHECK_CLASS, R_NONE, 0, o[k], JN_NONE, g->lay->cls_object, JX_SHAPE);
        check_shape(jb, o[k], a->s.w[k].shape);
        if (jb->dead || g->failed)
            return 1;
    }
    g->put_epoch_used |= !rest;
    for (i = 0; i < a->nmap; i++) {
        k = a->map[i] >> 8;
        f[i] = vo[k] != NULL ? vo[k]->f[a->map[i] & 255] : load_slot(jb, o[k], g->in->shapes[a->s.w[k].shape].at + (a->map[i] & 255) * 8u);
        if (!g->failed && !(g->in->shapes[a->s.w[k].shape].at & JJ_NARROW))
            jb_word(jb, g->in->shapes[a->s.w[0].hshape].at, &f[i]);         /* its feedback was looked at above */
    }
    if (g->failed || (to = jb_vset(jb, v[0])) == NULL)
        return 1;
    to->shape = (uint32_t)a->s.w[0].hshape;
    to->n = a->nmap;
    memcpy(to->f, f, a->nmap * sizeof(f[0]));
    return 1;
}

/* Walking an array runs nothing but the engine's own iterator, and the code relies on it from here on. */
int jb_iter_plain(JB *jb)
{
    const JJFn *fn = jb->inst->fn;

    if (!jb->g->lay->iter_plain || (fn->flags & JFN_GEN))
        return 0;
    jb->g->iter_used = 1;
    return 1;
}

/* Is the object `o` an array that a for-of walks by its index? Its shape says so when it is that of the arrays literals make. */
void jb_iterable(JB *jb, uint32_t o)
{
    int32_t sh = jb->g->in->array_shape;
    uint32_t c;

    if (sh >= 0 && !(jb->inst->fn->fb[jb->pc] & JF_OVERFLOW) && jb_iter_plain(jb)) {
        if (known_shape(jb, o) != sh) {
            jb_check(jb, J_CHECK_SHAPE, R_NONE, 0, o, JN_NONE, (uint32_t)sh, JX_OVERFLOW);
            jb_know_shape(jb, o, (uint32_t)sh);
        }
        return;
    }
    c = jb_call(jb, J_CALL_P, JH_ITER_CURSOR, R_TAG, JT_BOOL, 1, &o);
    jb_check(jb, J_CHECK_VAL, R_NONE, 0, c, JN_NONE, jb_const_index(jb, JJ_TRUE), JX_SHAPE);
}

/* A field whose name is a value that is always the same one. 0: nothing was done. */
int jb_define_known(JB *jb, uint32_t o, uint32_t key, uint32_t v)
{
    const JJFn *fn = jb->inst->fn;
    uint32_t i;

    for (i = 0; i < fn->naccs && fn->accs[i].pc != jb->pc; i++)
        ;
    if (i == fn->naccs || fn->accs[i].s.n == 0 || jb->effect || (fn->fb[jb->pc] & (JF_SHAPE | JF_TYPE)))
        return 0;
    if (acc_begin(jb, key))
        jb_put_field(jb, o, 0, SITE_DEFINE, v);
    jb->acc = NULL;
    return 1;
}

/* Is the `{}` made here filled soon, by definitions or a spread whose shapes are known? */
static int filled_soon(Inst *in, const JIns *s, int32_t shape)
{
    const JJFn *fn = in->fn;
    uint32_t i;

    for (i = 0; i < fn->naccs; i++) {
        const JJAcc *a = &fn->accs[i];
        const JIns *n;

        if (a->pc <= s->pc || a->pc > s->pc + 100 || a->s.n == 0)
            continue;
        n = &fn->scan->ins[fn->scan->idx[a->pc]];
        if (((n->op == ROP_define_field || n->op == ROP_define_element) && a->s.w[0].shape == shape && n->v[0] == s->v[0]) ||
            (a->map != NULL && a->s.w[0].shape == shape && (n->op != ROP_copy_props || n->v[0] == s->v[0])))
            return 1;
    }
    return 0;
}

/* The `{}` of the instruction, or with `bare` a `{ __proto__: null }`. */
uint32_t jb_new_object(JB *jb, Inst *in, const JIns *s, int bare)
{
    const int32_t shape = bare ? jb->g->in->null_shape : jb->g->in->object_shape;
    uint32_t a;

    if (shape >= 0 && filled_soon(in, s, shape) && (a = jb_vobj(jb, (uint32_t)shape, 0)) != JN_NONE)
        return a;
    /* the argument tells the places apart that make one */
    a = jb_num(jb, JJ_PLACE(s->pc, in->fn->len) | (bare ? JJ_NEW_NULL : 0));
    return jb_call(jb, J_CALL_A, JH_NEW_OBJECT, R_OBJ, JT_OBJ, 1, &a);
}

/* Private methods: the object has to come from the class of `func`, which its shape says once it was seen. */
void jb_check_brand(JB *jb, uint32_t o, uint32_t func)
{
    int go = acc_begin(jb, func);
    const JJSite *s = jb->acc;
    uint32_t a[2] = { o, func };

    jb->acc = NULL;
    if (!go)
        return;
    if (s->n == 1 && jb_virt(jb, o) != NULL && (int32_t)jb_virt(jb, o)->shape == s->w[0].shape)
        return;
    if (s->n == 1 && jb_virt(jb, o) == NULL && may_be(jb, o, JT_OBJ)) {
        o = jb_obj(jb, o);
        if (!jb->dead)
            check_shape(jb, o, s->w[0].shape);
        return;
    }
    jb_call(jb, J_CALL_H, JH_CHECK_BRAND, R_NONE, 0, 2, a);
}

/* The class fields of the instance `o`, whose initializer is `func`. The caller found out that it is the one with `t`'s constants. */
static int init_from_tpl(JB *jb, const JJTpl *t, uint32_t o)
{
    JGraph *g = jb->g;
    JVObj *v;
    uint32_t i;
    int k;

    if ((v = jb_virt(jb, o)) == NULL)
        return 0;
    for (k = 0; k < t->nc && (!JV_PLAIN(v->shape) || t->from[k] != (int32_t)v->shape); k++)
        ;
    if (k == t->nc || t->from[k] < 0 || t->to[k] < 0 || v->n + t->n > JJ_MAX_VFIELDS ||
        v->n != g->in->shapes[t->from[k]].nprops)
        return 0;
    for (i = 0; i < t->n && (g->in->shapes[t->to[k]].at & JJ_NARROW); i++)
        if (fits_word(jb, jb_const(jb, t->vals[i])) != 1)
            return 0;
    if ((v = jb_vset(jb, o)) == NULL)
        return 1;
    for (i = 0; i < t->n; i++)
        v->f[v->n++] = jb_const(jb, t->vals[i]);
    v->shape = (uint32_t)t->to[k];
    return 1;
}

void jb_init_fields(JB *jb, uint32_t func, uint32_t o)
{
    const JJCall *c = jb_call_feedback(jb);
    const JJTpl *t = c != NULL && c->n == 1 ? c->t[0].tpl : NULL;
    uint32_t a[2] = { func, o };

    if (t == NULL || (jb->inst->fn->fb[jb->pc] & JF_SHAPE)) {
        jb_do_call(jb, func, o, NULL, 0, jb->ins->v[0], 0);
        return;
    }
    if (jj_at(jb->g, func)->type & JT_OBJ) {
        uint32_t f = jb_obj(jb, func);

        JJ_USE(&c->t[0], JU_TPL);
        if (jb->dead)
            return;
        jb_check(jb, J_CHECK_BC, R_NONE, 0, f, JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)c->t[0].obj), JX_TARGET);
        if (init_from_tpl(jb, t, o))
            return;
    }
    jb_call(jb, J_CALL_H, JH_INIT_FIELDS, R_NONE, 0, 2, a);
}

/* Argument `i`: as it was passed, or what was last assigned to it. */
uint32_t jb_arg(JB *jb, const Inst *in, int32_t i)
{
    uint32_t n;

    if ((uint32_t)i >= in->nargs)
        return jb_fail(jb, "argument index"), 0;
    if (!in->bare && in->fn->argcap != NULL && in->fn->argcap[i])
        return jb_node(jb, J_LOAD_VAR, R_TAG, JT_ALL, jb->runargs, JN_NONE, JN_NONE, (uint32_t)i * 8);
    n = in->env[in->fn->nregs + in->fn->nvars + (uint32_t)i];
    return is_cell(jb, n) ? jf_cell_get(jb, n) : jb_res(jb, n);
}

/* A call that is the operand of a `yield*`: ask first whether it makes a generator without a yield. Then the body runs at once, and the
   code goes on where the `yield*` finds its operand finished. Nobody sees what the instructions left out would have made. */
static void delegate(JB *jb, Inst *in, const JIns *s, uint32_t callee, uint32_t thisv, const uint32_t *args, int argc)
{
    const JJScan *sc = in->fn->scan;
    uint32_t total = in->fn->nenv, i = sc->idx[s->pc] + 1u, a[JJ_MAX_CALL_ARGS + 3], r, t, other, pc = jb->pc, *env, *was;
    int32_t it = s->v[0], res = -1, done = -1;
    uint32_t next = 0, raw = 0, *val = NULL;
    const JIns *q;
    int k, started = 0;
    int32_t reg = 0;

    env = jj_alloc_raw(jb->g->a, total * sizeof(uint32_t) + 4);
    if (env == NULL) {
        jb_fail(jb, "memory");
        return;
    }
    memcpy(env, in->env, total * sizeof(uint32_t));
    r = jb_undef(jb);
    env[it] = r;
    for (k = 0; k < 32 && i < sc->nins; k++, i++) {
        q = &sc->ins[i];
        switch (q->op) {
        case ROP_move: case ROP_move_s: case ROP_move_xfer: case ROP_move2: {
            int m, two = q->op == ROP_move2 ? 4 : 2;

            for (m = 0; m < two; m += 2) {
                env[q->v[m]] = env[q->v[m + 1]];
                if (q->v[m + 1] == it && res < 0)
                    it = q->v[m];
                else if (q->v[m + 1] == res)
                    res = q->v[m];
                else if (q->v[m] == it || q->v[m] == res)
                    return;
            }
            continue;
        }
        case ROP_load_undefined:
            env[q->v[0]] = r;
            continue;
        case ROP_iter_start:
            if (started++ || q->v[0] != it)
                return;
            env[it + 1] = r;
            continue;
        case ROP_sentinel_drop:
            continue;
        case ROP_iterator_next:
            if (!started || res >= 0)
                return;
            next = q->pc;
            env[q->v[0]] = env[q->v[1]] = env[q->v[2]] = r;
            res = q->v[3];
            continue;
        case ROP_check_object:
            if (q->v[0] != res)
                return;
            continue;
        case ROP_get_field: case ROP_get_field_own: case ROP_get_field2: case ROP_get_field2_own:
            if (res < 0 || q->v[1] != res || (uint32_t)q->v[2] != jb->g->lay->atom_done || q->v[0] == res)
                return;
            done = q->v[0];
            continue;
        case ROP_branch_if:
            if (done < 0 || q->v[0] != done || (uint32_t)q->v[1] <= q->pc)
                return;
            break;
        default:
            return;
        }
        break;
    }
    if (k == 32 || i >= sc->nins)
        return;
    /* the value alone will do when all that happens to the result object is that its value is read */
    val = jj_alloc_raw(jb->g->a, total * sizeof(uint32_t) + 4);
    if (val == NULL) {
        jb_fail(jb, "memory");
        return;
    }
    memcpy(val, env, total * sizeof(uint32_t));
    val[res] = JN_NONE;
    val[done] = jb_bool(jb, 1);
    raw = star_value(jb->g->lay, sc, sc->idx[q->v[1]], val, r, &reg);
    if (raw != 0) {
        const uint64_t *live = &sc->live[sc->idx[raw] * sc->words];
        uint32_t x;

        if (!(sc->mark[raw] & SM_START) || jb_pos(sc, sc->idx[raw]) <= jb_pos(sc, i))
            raw = 0;
        for (x = 0; x < total; x++)
            if (val[x] == JN_NONE) {
                if (live[x >> 6] >> (x & 63) & 1)
                    raw = 0;
                val[x] = r;
            }
    }

    a[0] = callee;
    a[1] = thisv;
    a[2] = jb_i32(jb, raw != 0 ? ~(int32_t)next : (int32_t)next);
    memcpy(a + 3, args, (size_t)argc * sizeof(*a));
    jb->pc = next;                      /* a backtrace shows the `yield*`, not the call */
    jb->snap_pre = jb->snap_pos = JN_NONE;
    t = jb_call(jb, J_CALL_W, JH_DELEGATE, R_TAG, JT_ANY, 3 + argc, a);
    jb->pc = pc;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    if (jb->g->failed)
        return;
    r = t;
    other = jb_split(jb, jb_node(jb, J_TAGCMP, R_BOOL, JT_BOOL, r, JN_NONE, JN_NONE, JJ_TAG_UNINIT), &t);
    if (jb->g->failed)
        return;
    jb_enter(jb, other);
    was = in->env;
    if (raw != 0) {
        val[reg] = r;
        in->env = val;
        edge_to(jb, raw, (int32_t)q->pc);
    } else {
        env[res] = r;
        env[done] = jb_bool(jb, 1);
        in->env = env;
        edge_to(jb, (uint32_t)q->v[1], q->pc);
    }
    in->env = was;
    /* nothing was done: the call may still be checked and leave the code */
    jb->dead = 0;
    jb_enter(jb, t);
    jb->effect = 0;
}

static void translate(JB *jb, Inst *in, const JIns *s);

/* Does the instruction only move values between registers, variables and arguments? */
static int only_moves(const JIns *q, int32_t callee)
{
    switch (q->op) {
    case ROP_move: case ROP_move_s: case ROP_move_xfer: case ROP_get_local: case ROP_load_undefined: case ROP_load_null: case ROP_load_true:
    case ROP_load_false: case ROP_load_i8: case ROP_load_i8_s: case ROP_load_i32: case ROP_get_arg: case ROP_get_local_s0: case ROP_get_local_s1:
    case ROP_get_local_s2: case ROP_get_local_s3:
        return q->v[0] != callee;
    case ROP_move2: case ROP_get_arg2:
        return q->v[0] != callee && q->v[2] != callee;
    default:
        return 0;
    }
}

/* How much room the code of an instruction may take, by how often it ran (JBlock.small). */
static uint8_t how_small(const JGraph *g, const Inst *in, uint32_t pc)
{
    double n;

    if (g->in->count != 2 || in->fn->cnt == NULL)
        return 0;
    n = in->fn->cnt[pc] * in->share;
    return n < g->in->small ? 3 : n < g->in->few ? 2 : n < g->in->some;
}

/*
 * A method read from objects of several shapes, `o`, and called right behind that: each shape with its own method gets a copy of the
 * instructions up to the call. So the shape is tested once, and in the callee that is built into a copy it is known. Returns 0 when this is
 * nothing for it; else the code goes on behind the call. `dst`: the register the method is read into; `objr`: another one that gets the
 * object, or -1.
 */
static int method_calls(JB *jb, Inst *in, const JIns *s, uint32_t o, int32_t site, int32_t dst, int32_t objr)
{
    enum { MOVES = 4 };
    JGraph *g = jb->g;
    JJScan *sc = in->fn->scan;
    const JJSite *st;
    uint32_t first = sc->idx[s->pc] + 1u, i, p = jb_pos(sc, first - 1), *env, *was = in->env, other = JN_NONE, pc = jb->pc, t;
    int k, m, n, dirty = jb->dirty, fb = in->fn->fb[jb->pc], narm = 0, left, small = jb->small;
    const JIns *q;

    if (jb->acc != NULL || jb->effect || jb->dead || jb->cur == JN_NONE || g->in->count == 1 || site == REG_IC_NONE || (uint32_t)site >= in->fn->nsites ||
        jb->nextra != 0)
        return 0;
    st = &in->fn->sites[site];
    if (st->n < 2 || st->mega || st->open || st->nmore != 0 || (fb & (JF_SHAPE | JF_TYPE | JF_HOIST)) || !may_be(jb, o, JT_OBJ))
        return 0;
    for (k = 0; k < st->n; k++) {
        const JJPicWay *w = &st->w[k];

        if ((w->kind != JP_PROTO && w->kind != JP_PROTO2) || !w->watched || w->valbc == NULL || w->shape < 0 || w->holder == NULL)
            return 0;
        for (m = 0; m < k && st->w[m].val != w->val; m++)
            ;
        narm += m == k;
    }
    if (narm < 2)
        return 0;
    for (i = first;; i++) {
        if (i >= sc->nins || i > first + MOVES || (sc->mark[sc->ins[i].pc] & (SM_START | SM_HEADER | SM_UNSUP)) ||
            (sc->ord != NULL && (p + (i - first) + 1 >= sc->nins || sc->ord[p + (i - first) + 1] != i)))
            return 0;
        q = &sc->ins[i];
        if ((q->op == ROP_call_method && q->v[1] == dst) || (q->op == ROP_tail_call_method && q->v[0] == dst))
            break;
        if (!only_moves(q, dst))
            return 0;
    }
    if (q->op == ROP_call_method && i + 1 >= sc->nins)
        return 0;
    {
        const JJCall *cf = jb_call_feedback_at(jb, q->pc);

        /* a place that has not been reached yet, or one that calls something else, is built in the usual way */
        if (cf == NULL || cf->n < 2 || (in->fn->fb[q->pc] & JF_SHAPE))
            return 0;
    }
    if (jb_virt(jb, o) != NULL || jb_vfunc_of(jb, o) != NULL)
        return 0;
    if (obj_sure(jb, o) != JN_NONE && known_shape(jb, obj_sure(jb, o)) >= 0)
        return 0;
    env = jj_alloc_raw(g->a, in->fn->nenv * sizeof(uint32_t) + 4);
    if (env == NULL)
        return jb_fail(jb, "memory"), 1;
    JJ_USE(st, JU_LIST);
    o = jb_obj(jb, o);
    if (jb->dead || g->failed)
        return 1;
    for (k = 0, left = narm; k < st->n && !g->failed; k++) {
        const JJPicWay *w = &st->w[k];
        JJSite same;
        uint32_t f;

        for (m = 0; m < k && st->w[m].val != w->val; m++)
            ;
        if (m < k)
            continue;
        memset(&same, 0, sizeof(same));
        for (m = k; m < st->n; m++)
            if (st->w[m].val == w->val) {
                JJ_USE(&st->w[m], JU_ANY);
                same.w[same.n++] = st->w[m];
            }
        left--;
        jb->pc = pc;
        jb->ins = s;
        if (left == 0) {
            if (same.n == 1)
                check_shape(jb, o, w->shape);
            else
                check_shapes(jb, o, &same);
        } else {
            PEdge e[4];

            for (m = n = 0; m < same.n && !g->failed; m++) {
                other = jb_split(jb, jb_node(jb, J_SHAPE_IS, R_BOOL, JT_BOOL, o, JN_NONE, JN_NONE, (uint32_t)same.w[m].shape), &t);
                if (g->failed)
                    return 1;
                e[n].env = NULL;
                e[n++].from = t;
                jb_enter(jb, other);
            }
            if (g->failed)
                return 1;
            if (n == 1) {
                jb_enter(jb, e[0].from);
                jb_know_shape(jb, o, (uint32_t)w->shape);
            } else {
                jb_join(jb, jb->cur, e, (uint32_t)n, NULL);
                jb->snap_pre = jb->snap_pos = JN_NONE;
            }
        }
        memcpy(env, was, in->fn->nenv * sizeof(uint32_t));
        in->env = env;
        f = jb_const(jb, w->val);
        jb_know_fn(jb, f, w->valbc);
        if (objr >= 0)
            in->env[objr] = o;
        in->env[dst] = f;
        for (i = first;; i++) {
            q = &sc->ins[i];
            jb->inst = in;
            jb->pc = q->pc;
            jb->ins = q;
            jb->snap_pre = jb->snap_pos = JN_NONE;
            jb->effect = 0;
            if (jb->cur == JN_NONE || jb->dead || g->failed)
                break;
            jb->small = how_small(g, in, q->pc);
            translate(jb, in, q);
            if (q->op == ROP_call_method || q->op == ROP_tail_call_method)
                break;
        }
        if (g->failed)
            return 1;
        if (jb->cur != JN_NONE && !jb->dead) {
            /* the copies meet behind the call */
            sc->mark[q->next] |= SM_START;
            edge_to(jb, q->next, (int32_t)q->pc);
        }
        in->env = was;
        jb->inst = in;
        jb->pc = pc;
        jb->ins = s;
        jb->snap_pre = jb->snap_pos = JN_NONE;
        jb->effect = jb->dead = 0;
        jb->dirty = dirty;
        jb->small = small;
        jb->cur = JN_NONE;
        if (left != 0)
            jb_enter(jb, other);
    }
    jb->dead = 0;
    jb->cur = JN_NONE;
    return 1;
}

/* Is `idx`, where a list in brackets goes on, right behind the elements that the array `a`, not in memory, has? Holes come between otherwise. */
static int list_goes_on(JB *jb, uint32_t a, uint32_t idx)
{
    const JNode *x = jj_at(jb->g, idx);

    return x->op == J_CONST_I32 && (uint32_t)x->aux == jb_virt(jb, a)->n;
}

/* How many single elements a list in brackets goes on with after the spread at `s`, as far as the code runs straight. Another list's may be
   counted, too: it is only the room to begin with. */
static uint32_t singles_after(const Inst *in, const JIns *s)
{
    const JJScan *sc = in->fn->scan;
    uint32_t i = sc->idx[s->pc] + 1u, n = 0;

    for (; i < sc->nins && n < 8; i++) {
        const JIns *q = &sc->ins[i];

        if (q->op == ROP_define_element)
            n++;
        else if (q->op == ROP_append)
            return n + (q->v[0] == s->v[0] ? 8 : 0);        /* another spread: some room for that, too */
        else if (sc->rw[i].tgt >= 0 || !sc->rw[i].fall)
            break;
    }
    return n;
}

/* The list that the spread at `s` starts is the arguments of the call that comes next, `f(...a)`. */
static int spread_is_all(const Inst *in, const JIns *s)
{
    const JJScan *sc = in->fn->scan;
    uint32_t i = sc->idx[s->pc] + 1u, end = i + 8, n = 1, k;
    int32_t has[8];

    has[0] = s->v[0];
    for (; i < sc->nins && i < end; i++) {
        const JIns *q = &sc->ins[i];
        int32_t from = -1;

        if (sc->rw[i].tgt >= 0)
            return 0;
        if (q->op == ROP_move || q->op == ROP_move_s || q->op == ROP_move_xfer)
            from = q->v[1];
        else if (q->op == ROP_apply && (q->v[2] == 0 || q->v[2] == 1))
            from = q->v[1] + 2;
        else if (q->op != ROP_load_undefined && q->op != ROP_load_null)
            return 0;
        for (k = 0; k < n && has[k] != from; k++)
            continue;
        if (q->op == ROP_apply)
            return k < n;
        if (k < n && n < 8)
            has[n++] = q->v[0];
        else if (k == n)
            for (k = 0; k < n; k++)
                if (has[k] == q->v[0])
                    has[k--] = has[--n];
    }
    return 0;
}

static void translate(JB *jb, Inst *in, const JIns *s)
{
    const int32_t *v = s->v;
    uint32_t a, b, args[JJ_MAX_CALL_ARGS + 2];
    int k, op = s->op;

    switch (op) {
    case ROP_load_const: SETR(v[0], cpool_value(jb, v[1], v[2])); break;
    case ROP_load_i8: case ROP_load_i8_s: case ROP_load_i32: SETR(v[0], jb_i32(jb, v[1])); break;
    case ROP_load_bigint_i32: SETR(v[0], jb_const(jb, (uint64_t)JJ_TAG_SHORTBIG << 48 | ((uint64_t)(int64_t)(int32_t)v[1] & 0xffffffffffffu))); break;
    case ROP_load_undefined: SETR(v[0], jb_undef(jb)); break;
    case ROP_load_null: SETR(v[0], jb_const(jb, JJ_NULL)); break;
    case ROP_load_true: SETR(v[0], jb_bool(jb, 1)); break;
    case ROP_load_false: SETR(v[0], jb_bool(jb, 0)); break;
    case ROP_load_this: SETR(v[0], this_value(jb)); break;
    case ROP_move: case ROP_move_s: case ROP_move_xfer: SETR(v[0], REG(v[1])); break;
    case ROP_move2:
        SETR(v[0], REG(v[1]));
        SETR(v[2], REG(v[3]));
        break;
    case ROP_get_local: SETR(v[0], VAR(v[1])); break;
    case ROP_get_local_check: SETR(v[0], not_uninit(jb, VAR(v[1]))); break;
    case ROP_get_local_s0: case ROP_get_local_s1: case ROP_get_local_s2: case ROP_get_local_s3:
        SETR(v[0], VAR(op - ROP_get_local_s0)); break;
    case ROP_put_local_check:
        not_uninit(jb, VAR(v[0]));
        /* fall through */
    case ROP_put_local: case ROP_put_local_xfer: SETV(v[0], REG(v[1])); break;
    case ROP_put_local_s0: case ROP_put_local_s1: case ROP_put_local_s2: case ROP_put_local_s3:
        SETV(op - ROP_put_local_s0, REG(v[0])); break;
    case ROP_put_local_xfer_s0: case ROP_put_local_xfer_s1: case ROP_put_local_xfer_s2: case ROP_put_local_xfer_s3:
        SETV(op - ROP_put_local_xfer_s0, REG(v[0])); break;
    case ROP_local_uninit: SETV(v[0], jb_const(jb, JJ_UNINIT)); break;
    case ROP_local_check: not_uninit(jb, VAR(v[0])); break;
    case ROP_local_check_init: case ROP_var_ref_check_init:
        /* `this` must not have a value yet */
        a = s->op == ROP_local_check_init ? VAR(v[0]) : load_cell(jb, (uint32_t)v[0], 0);
        if (jj_at(jb->g, a)->op != J_CONST || jj_at(jb->g, a)->type != JT_UNINIT)
            jb_check(jb, J_CHECK_VAL, R_NONE, 0, jb_tag(jb, a), JN_NONE, jb_const_index(jb, JJ_VAL(JJ_TAG_UNINIT, 0)), JX_TYPE);
        break;
    case ROP_get_arg: SETR(v[0], jb_arg(jb, in, v[1])); break;
    case ROP_get_arg2:
        SETR(v[0], jb_arg(jb, in, v[1]));
        SETR(v[2], jb_arg(jb, in, v[3]));
        break;
    case ROP_put_arg: case ROP_put_arg_xfer:
        if ((uint32_t)v[0] >= in->nargs) { jb_fail(jb, "argument index"); break; }
        a = REG(v[1]);
        if (in->parent == NULL && in->fn->argmem && !in->bare) {
            /* another instruction reads the arguments in the frame */
            jf_frame_arg(jb, in, s);
            a = REG(v[1]);
        }
        if (jb->g->failed)
            break;
        b = in->env[in->fn->nregs + in->fn->nvars + (uint32_t)v[0]];
        if (!in->bare && in->fn->argcap != NULL && in->fn->argcap[v[0]])
            jb_node(jb, J_STORE_VAR, R_NONE, 0, jb->runargs, jb_tag(jb, a), JN_NONE, (uint32_t)v[0] * 8);
        else if (is_cell(jb, b))
            jf_cell_set(jb, b, a);
        else
            in->env[in->fn->nregs + in->fn->nvars + (uint32_t)v[0]] = a;
        break;
    case ROP_get_var_ref: SETR(v[0], load_cell(jb, (uint32_t)v[1], 0)); break;
    case ROP_get_var_ref_check: SETR(v[0], load_cell(jb, (uint32_t)v[1], 1)); break;
    case ROP_var_ref_check: load_cell(jb, (uint32_t)v[0], 1); break;
    case ROP_put_var_ref_check:
        load_cell(jb, (uint32_t)v[0], 1);
        if (jb->dead)
            break;
        /* fall through */
    case ROP_put_var_ref:
        store_cell(jb, (uint32_t)v[0], REG(v[1]));
        break;
    case ROP_debug: break;
    case ROP_check_ctor:
        if (!in->ctor)
            jb_exit(jb, JX_COLD);       /* the interpreter throws */
        break;

    case ROP_get_global: {
        const JJSite *st = (uint32_t)v[3] < in->fn->nsites ? &in->fn->sites[v[3]] : NULL;

        if (st != NULL && st->n != 0 && st->w[0].kind == JP_GLOBAL && !jb->effect) {
            JJ_USE(&st->w[0], JU_ANY);
            if (st->w[0].watched) {
                a = jb_const(jb, st->w[0].val);
                if (st->w[0].valbc != NULL)
                    jb_know_fn(jb, a, st->w[0].valbc);
                SETR(v[0], a);
                break;
            }
            a = jb_node(jb, J_LOAD_ABS, R_TAG, JT_ANY, JN_NONE, JN_NONE, JN_NONE,
                        jb_const_index(jb, (uint64_t)(uintptr_t)st->w[0].holder));
        } else if (st != NULL && st->n == 1 && st->w[0].kind == JP_GETTER && !jb->effect) {
            JJ_USE(&st->w[0], JU_ANY);
            a = jb_getter(jb, &st->w[0], jb_const(jb, (uint64_t)(uintptr_t)st->w[0].holder));
        } else {
            args[0] = jb_atom(jb, (uint32_t)v[1]);
            args[1] = jb_num(jb, (uint32_t)v[2]);
            a = jb_call(jb, J_CALL_H, JH_GET_GLOBAL, R_TAG, JT_ANY, 2, args);
        }
        SETR(v[0], a);
        break;
    }
    case ROP_put_global:
        for (k = 0; k < (int)in->fn->naccs && in->fn->accs[k].pc != jb->pc; k++)
            ;
        if (k < (int)in->fn->naccs) {
            JJ_USE(&in->fn->accs[k], JU_ANY);
            jb_node(jb, J_STORE_ABS, R_NONE, 0, jb_tag(jb, REG(v[1])), JN_NONE, JN_NONE, jb_const_index(jb, in->fn->accs[k].key));
            break;
        }
        args[0] = REG(v[1]);
        args[1] = jb_atom(jb, (uint32_t)v[0]);
        args[2] = jb_num(jb, (uint32_t)v[2]);
        args[3] = jb_ptr(jb, in->fn->b);
        jb_call(jb, J_CALL_H, JH_PUT_GLOBAL, R_NONE, 0, 4, args);
        break;

    case ROP_neg: SETR(v[0], unary(jb, REG_UN_NEG, REG(v[1]))); break;
    case ROP_inc: SETR(v[0], unary(jb, REG_UN_INC, REG(v[1]))); break;
    case ROP_dec: SETR(v[0], unary(jb, REG_UN_DEC, REG(v[1]))); break;
    case ROP_not: SETR(v[0], unary(jb, REG_UN_NOT, REG(v[1]))); break;
    case ROP_to_numeric: SETR(v[0], unary(jb, REG_UN_TO_NUMERIC, REG(v[1]))); break;
    case ROP_to_number: SETR(v[0], unary(jb, REG_UN_PLUS, REG(v[1]))); break;
    case ROP_typeof: SETR(v[0], unary(jb, REG_UN_TYPEOF, REG(v[1]))); break;
    case ROP_unary: SETR(v[0], unary(jb, v[1], REG(v[2]))); break;
    case ROP_to_object:
        if (jj_at(jb->g, REG(v[1]))->type == JT_OBJ) {
            SETR(v[0], REG(v[1]));
        } else if (!jb->effect && !(jb->inst->fn->fb[jb->pc] & (JF_NONNUM | JF_SHAPE | JF_TYPE)) && may_be(jb, REG(v[1]), JT_OBJ)) {
            SETR(v[0], jb_obj(jb, REG(v[1])));
        } else {
            args[0] = REG(v[1]);
            SETR(v[0], jb_call(jb, J_CALL_H, JH_TO_OBJECT, R_TAG, JT_OBJ, 1, args));
        }
        break;
    case ROP_to_propkey:
        if (!(jj_at(jb->g, REG(v[1]))->type & ~(JT_INT | JT_STR)) && jj_at(jb->g, REG(v[1]))->rep != R_F64) {
            SETR(v[0], REG(v[1]));
        } else if (!jb->effect && !(jb->inst->fn->fb[jb->pc] & (JF_NONNUM | JF_SHAPE | JF_TYPE)) && may_be(jb, REG(v[1]), JT_STR)) {
            /* mostly a string, which is a key as it is */
            SETR(v[0], jb_check(jb, J_CHECK_TEXT, R_TAG, JT_STR, jb_tag(jb, REG(v[1])), JN_NONE, 0, JX_TYPE));
        } else {
            args[0] = REG(v[1]);
            SETR(v[0], jb_call(jb, J_CALL_H, JH_TO_PROPKEY, R_TAG, JT_ANY, 1, args));
        }
        break;

    case ROP_binary: case ROP_compare: SETR(v[0], binary(jb, v[1], REG(v[2]), REG(v[3]))); break;
    case ROP_binary_loc_reg: SETR(v[0], binary(jb, v[1], VAR(v[2]), REG(v[3]))); break;
    case ROP_binary_reg_loc: SETR(v[0], binary(jb, v[1], REG(v[2]), VAR(v[3]))); break;
    case ROP_binary_loc_loc: SETR(v[0], binary(jb, v[1], VAR(v[2]), VAR(v[3]))); break;
    case ROP_binary_imm: case ROP_binary_imm_s: SETR(v[0], binary(jb, v[1], REG(v[2]), jb_i32(jb, v[3]))); break;
    case ROP_binary_cpool:
        b = cpool_value(jb, v[3], v[4]);
        SETR(v[0], binary(jb, v[1], REG(v[2]), b));
        break;
    case ROP_mul: case ROP_add: case ROP_sub: case ROP_div: case ROP_mod: case ROP_pow: case ROP_bitand: case ROP_bitor: case ROP_bitxor:
    case ROP_shl: case ROP_sar: case ROP_shr: case ROP_lt: case ROP_lte: case ROP_gt: case ROP_gte: case ROP_eq: case ROP_neq:
    case ROP_strict_eq: case ROP_strict_neq: case ROP_instanceof: case ROP_in:
        SETR(v[0], binary(jb, bin_op(op), REG(v[1]), REG(v[2]))); break;
    case ROP_add_imm_s: SETR(v[0], binary(jb, REG_BIN_ADD, REG(v[1]), jb_i32(jb, v[2]))); break;
    case ROP_sub_imm_s: SETR(v[0], binary(jb, REG_BIN_SUB, REG(v[1]), jb_i32(jb, v[2]))); break;
    case ROP_add_imm_self_s: SETR(v[0], binary(jb, REG_BIN_ADD, REG(v[0]), jb_i32(jb, v[1]))); break;
    case ROP_sub_imm_self_s: SETR(v[0], binary(jb, REG_BIN_SUB, REG(v[0]), jb_i32(jb, v[1]))); break;
    case ROP_post_inc: case ROP_post_dec:
        a = unary(jb, REG_UN_TO_NUMERIC, REG(v[1]));
        if (jb->dead)
            break;
        b = unary(jb, op == ROP_post_inc ? REG_UN_INC : REG_UN_DEC, a);
        SETR(v[0], a);
        SETR(v[2], b);
        break;
    case ROP_mul_add: case ROP_mul_sub: case ROP_add_mul: case ROP_sub_mul:
        a = binary(jb, REG_BIN_MUL, REG(v[1]), REG(v[2]));
        if (jb->dead)
            break;
        /* the interpreter writes the product first, and the last operand may name its register */
        {
            uint32_t c = v[4] == v[0] ? a : REG(v[4]);
            int sub2 = op == ROP_mul_add || op == ROP_add_mul ? REG_BIN_ADD : REG_BIN_SUB;

            b = op == ROP_mul_add || op == ROP_mul_sub ? binary(jb, sub2, a, c) : binary(jb, sub2, c, a);
        }
        SETR(v[0], a);
        SETR(v[3], b);
        break;
    case ROP_imm_imm: SETR(v[0], pair(jb, v[2], REG(v[1]), jb_i32(jb, v[3]), jb_i32(jb, v[4]), 0)); break;
    case ROP_reg_imm: SETR(v[0], pair(jb, v[3], REG(v[1]), REG(v[2]), jb_i32(jb, v[4]), 0)); break;
    case ROP_shift_bit: SETR(v[0], pair(jb, v[2] & 0x7f, REG(v[1]), jb_i32(jb, v[3]), REG(v[4]), (v[2] & 0x80) != 0)); break;
    case ROP_local_rmw_imm: case ROP_local_rmw_branch:
        if (v[0] & REG_RMW_UNARY)
            a = unary(jb, v[0] & ~REG_RMW_UNARY, VAR(v[1]));
        else
            a = binary(jb, v[0], VAR(v[1]), jb_i32(jb, v[2]));
        SETV(v[1], a);
        if (op == ROP_local_rmw_branch && !jb->dead)
            edge_to(jb, (uint32_t)v[3], s->pc);
        break;

    case ROP_get_field: case ROP_get_field_own: case ROP_get_field2: case ROP_get_field2_own:
        if (method_calls(jb, in, s, REG(v[1]), v[3], v[0], -1))
            break;
        SETR(v[0], jb_get_field(jb, REG(v[1]), (uint32_t)v[2], v[3])); break;
    case ROP_get_this_field: case ROP_get_this_field2:
        a = this_value(jb);
        if (!jb->dead && method_calls(jb, in, s, a, v[3], v[0], v[1]))
            break;
        SETR(v[1], a);                  /* first: a getter that is built in goes on behind this instruction */
        b = jb_get_field(jb, a, (uint32_t)v[2], v[3]);
        SETR(v[0], b);
        break;
    case ROP_get_field_chain: case ROP_get_field_chain_own:
        a = jb_get_field(jb, REG(v[1]), (uint32_t)v[2], v[3]);
        if (jb->dead || method_calls(jb, in, s, a, v[7], v[4], v[0]))
            break;
        b = jb_get_field(jb, a, (uint32_t)v[6], v[7]);
        SETR(v[0], a);
        SETR(v[4], b);
        break;
    case ROP_get_local_field: SETR(v[0], jb_get_field(jb, VAR(v[1]), (uint32_t)v[2], v[3])); break;
    case ROP_get_local_field_0: case ROP_get_local_field_1: case ROP_get_local_field_2: case ROP_get_local_field_3:
        SETR(v[0], jb_get_field(jb, VAR(op - ROP_get_local_field_0), (uint32_t)v[1], v[2])); break;
    case ROP_get_arg_field:
        a = jb_arg(jb, in, v[1]);
        if (!jb->g->failed)
            SETR(v[0], jb_get_field(jb, a, (uint32_t)v[2], v[3]));
        break;
    case ROP_put_field: case ROP_put_field_xfer: jb_put_field(jb, REG(v[0]), (uint32_t)v[1], v[2], REG(v[3])); break;
    case ROP_put_field_cn: {
        jb_put_field(jb, REG(v[0]), (uint32_t)v[1], v[2], jb_const(jb, v[3] ? JJ_NULL : JJ_UNDEFINED));
        break;
    }
    case ROP_put_field2: case ROP_put_field3:
        for (k = 0; k < (op == ROP_put_field2 ? 2 : 3) && !jb->dead && !jb->g->failed; k++)
            jb_put_field(jb, REG(v[0]), (uint32_t)v[1 + 3 * k], v[2 + 3 * k], REG(v[3 + 3 * k]));
        break;
    case ROP_define_field: define_field(jb, REG(v[0]), (uint32_t)v[1], REG(v[2])); break;
    case ROP_init_fields:
        jb_init_fields(jb, REG(v[1]), REG(v[2]));
        SETR(v[0], jb_undef(jb));
        break;
    case ROP_delete:
        args[0] = REG(v[1]);
        args[1] = REG(v[2]);
        SETR(v[0], jb_call(jb, J_CALL_H, JH_DELETE, R_TAG, JT_BOOL, 2, args));
        break;
    case ROP_get_length: SETR(v[0], get_length(jb, REG(v[1]), v[2])); break;
    case ROP_get_element: SETR(v[0], jb_get_element(jb, REG(v[1]), REG(v[2]))); break;
    case ROP_put_element: case ROP_put_element_xfer: put_element(jb, REG(v[0]), REG(v[1]), REG(v[2])); break;

    case ROP_new_object:
        SETR(v[0], jb_new_object(jb, in, s, 0));
        break;
    case ROP_object_template: {
        int32_t sh = (uint32_t)v[1] < in->fn->ntmpl ? in->fn->tmpl[v[1]] : -1;

        if (sh >= 0 && in->fn->tmused != NULL)
            in->fn->tmused[v[1]] = 1;
        a = sh >= 0 ? jb_vobj(jb, (uint32_t)sh, jb->g->in->shapes[sh].nprops) : JN_NONE;
        if (a == JN_NONE) {
            args[0] = jb_ptr(jb, in->fn->b);
            args[1] = jb_num(jb, (uint32_t)v[1]);
            a = jb_call(jb, J_CALL_A, JH_TEMPLATE, R_OBJ, JT_OBJ, 2, args);
            if (sh >= 0 && !jb->g->failed && !(jb->g->in->shapes[sh].at & JJ_NARROW))       /* the template can get a wide one */
                jb_know_shape(jb, a, (uint32_t)sh);
        }
        SETR(v[0], a);
        break;
    }
    case ROP_object_fill: {
        a = REG(v[0]);
        if (jb_virt(jb, a) != NULL && jb_virt(jb, a)->n >= (uint32_t)v[2]) {
            const uint32_t at = JV_PLAIN(jb_virt(jb, a)->shape) ? jb->g->in->shapes[jb_virt(jb, a)->shape].at : 0;
            JVObj *vo;

            for (k = 0; k < v[2]; k++) {
                args[k] = REG(v[1] + k);
                if (jb_word(jb, at, &args[k]) <= 0)
                    break;
            }
            if (k == v[2]) {
                vo = jb_vset(jb, a);
                for (k = 0; vo != NULL && k < v[2]; k++)
                    vo->f[k] = args[k];
                break;
            }
            a = jb_materialise(jb, a);
        }
        args[0] = a;
        args[1] = JB_RAW | jb_node(jb, J_CONST, R_PTR, 0, JN_NONE, JN_NONE, JN_NONE,
                                   jb_const_index(jb, (uint64_t)(uintptr_t)in->fn->b | (uint64_t)(uint16_t)v[3] << 48));
        for (k = 0; k < v[2]; k++)
            args[2 + k] = REG(v[1] + k);
        jb_call(jb, J_CALL_W, JH_OBJECT_FILL, R_NONE, 0, 2 + v[2], args);
        break;
    }
    case ROP_array_from:
        for (k = 0; k < v[2]; k++)
            args[2 + k] = REG(v[1] + k);
        a = jb_varray(jb, (uint32_t)v[2], args + 2);
        if (a != JN_NONE) {
            SETR(v[0], a);
            break;
        }
        args[0] = args[1] = jb_num(jb, 0);
        SETR(v[0], jb_call(jb, J_CALL_A, JH_ARRAY_FROM, R_OBJ, JT_OBJ, 2 + v[2], args));
        break;
    case ROP_apply:
        if (v[2] == 4 && jj_at(jb->g, jb_res(jb, REG(v[1] + 2)))->op == J_CONST_I32 && !(in->fn->fb[jb->pc] & (JF_SHAPE | JF_BOUNDS)) && !jb->effect) {
            /* a binding pattern of so many names, which are read from the result */
            uint32_t src = jb_res(jb, REG(v[1])), n = jj_at(jb->g, jb_res(jb, REG(v[1] + 2)))->aux, i, c, el;

            if (n <= JJ_MAX_VFIELDS && n <= JJ_MAX_CALL_ARGS) {
                if (jb_virt(jb, src) != NULL && jb_virt(jb, src)->shape == JV_ARRAY) {
                    if (!jb_iter_plain(jb)) {
                        c = jb_num(jb, 0);
                        c = jb_call(jb, J_CALL_P, JH_ITER_PLAIN, R_TAG, JT_BOOL, 1, &c);
                        jb_check(jb, J_CHECK_VAL, R_NONE, 0, c, JN_NONE, jb_const_index(jb, JJ_TRUE), JX_SHAPE);
                    }
                    if (jb->dead || jb->g->failed)
                        break;
                    for (i = 0; i < n; i++)
                        args[i] = i < jb_virt(jb, src)->n ? jb_virt(jb, src)->f[i] : jb_undef(jb);
                } else if (jj_at(jb->g, src)->type & JT_OBJ) {
                    src = jb_obj(jb, jb_tag(jb, src));
                    if (jb->dead || jb->g->failed)
                        break;
                    jb_iterable(jb, src);
                    jb_check(jb, J_CHECK_ARR, R_NONE, 0, src, JN_NONE, 0, JX_BOUNDS);
                    if (n != 0)
                        jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, jb_i32(jb, (int32_t)n - 1),
                                 jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, src, JN_NONE, JN_NONE, 0), 0, JX_BOUNDS);
                    el = jb_node(jb, J_LOAD_ELEMS, R_PTR, 0, src, JN_NONE, JN_NONE, 0);
                    for (i = 0; i < n && !jb->dead; i++)
                        args[i] = jb_check3(jb, J_LOAD_ELEM, R_TAG, JT_ANY, el, jb_i32(jb, (int32_t)i), src, 0, JX_BOUNDS);
                    if (jb->dead || jb->g->failed)
                        break;
                } else {
                    n = JN_NONE;
                }
                if (n != JN_NONE && (a = jb_varray(jb, n, args)) != JN_NONE) {
                    SETR(v[0], a);
                    break;
                }
                if (jb->g->failed)
                    break;
            }
        }
        a = jb_res(jb, REG(v[1] + 2));
        if (jb_virt(jb, a) != NULL && jb_virt(jb, a)->shape == JV_ARRAY && (v[2] == 0 || v[2] == 1)) {
            JVObj *vo = jb_virt(jb, a);
            int n = (int)vo->n;

            memcpy(args, vo->f, n * sizeof(args[0]));
            SETR(v[0], jb_do_call(jb, REG(v[1]), REG(v[1] + 1), args, n, v[0], v[2]));
            break;
        }
        for (k = 0; k < 3; k++)
            args[k] = REG(v[1] + k);
        args[3] = jb_num(jb, (uint32_t)v[2]);
        SETR(v[0], jb_call(jb, J_CALL_H, JH_APPLY, R_TAG, JT_ANY, 4, args));
        break;
    case ROP_append:
        a = jb_res(jb, REG(v[0]));
        b = jb_res(jb, REG(v[0] + 2));
        if (jb->g->lay->iter_plain && a != b && jb_virt(jb, a) != NULL && jb_virt(jb, b) != NULL && jb_virt(jb, a)->shape == JV_ARRAY &&
            jb_virt(jb, b)->shape == JV_ARRAY && jb_virt(jb, a)->n + jb_virt(jb, b)->n <= JJ_MAX_VFIELDS && list_goes_on(jb, a, jb_res(jb, REG(v[0] + 1)))) {
            /* neither is in memory: what is appended has names */
            JVObj *vo = jb_vset(jb, a);
            const JVObj *from = jb_virt(jb, b);

            jb->g->iter_used = 1;
            if (vo == NULL)
                break;
            for (k = 0; k < (int)from->n; k++)
                vo->f[vo->n + k] = from->f[k];
            vo->n += from->n;
            SETR(v[0] + 1, jb_i32(jb, (int32_t)vo->n));
            break;
        }
        if (jb->g->lay->iter_plain && jb_virt(jb, a) != NULL && jb_virt(jb, a)->shape == JV_ARRAY && jb_virt(jb, b) == NULL &&
            (jj_at(jb->g, b)->type & JT_OBJ) && !jb->effect && !(in->fn->fb[jb->pc] & (JF_SHAPE | JF_BOUNDS)) && in->fn->fb[jb->pc + 1] != 0 &&
            in->fn->fb[jb->pc + 1] != 255 && jb_virt(jb, a)->n + in->fn->fb[jb->pc + 1] - 1 <= JJ_MAX_VFIELDS &&
            list_goes_on(jb, a, jb_res(jb, REG(v[0] + 1)))) {
            /* an array that always had so many elements: they are read here */
            uint32_t n = in->fn->fb[jb->pc + 1] - 1u, i, c, el;
            JVObj *vo;

            b = jb_obj(jb, jb_tag(jb, b));
            if (jb->dead || jb->g->failed)
                break;
            jb->g->iter_used = 1;
            jb_check(jb, J_CHECK_ARR, R_NONE, 0, b, JN_NONE, 0, JX_BOUNDS);
            jb_check(jb, J_CHECK_END, R_NONE, 0, b, JN_NONE, 0, JX_BOUNDS);
            c = jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, b, JN_NONE, JN_NONE, 0);
            jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, c, jb_i32(jb, (int32_t)n + 1), 0, JX_BOUNDS);
            if (n != 0)
                jb_check(jb, J_CHECK_BOUNDS, R_NONE, 0, jb_i32(jb, (int32_t)n - 1), c, 0, JX_BOUNDS);
            el = jb_node(jb, J_LOAD_ELEMS, R_PTR, 0, b, JN_NONE, JN_NONE, 0);
            for (i = 0; i < n && !jb->dead; i++)
                args[i] = jb_check3(jb, J_LOAD_ELEM, R_TAG, JT_ANY, el, jb_i32(jb, (int32_t)i), b, 0, JX_BOUNDS);
            if (jb->dead || jb->g->failed || (vo = jb_vset(jb, a)) == NULL)
                break;
            for (i = 0; i < n; i++)
                vo->f[vo->n + i] = args[i];
            vo->n += (uint16_t)n;
            SETR(v[0] + 1, jb_i32(jb, (int32_t)vo->n));
            break;
        }
        if (jb_virt(jb, a) != NULL && jb_virt(jb, a)->shape == JV_ARRAY && jb_virt(jb, a)->n == 0 && a != b &&
            list_goes_on(jb, a, jb_res(jb, REG(v[0] + 1)))) {
            b = jb_res(jb, REG(v[0] + 2));
            if (jb->g->lay->iter_plain && in->fn->fb[jb->pc + 1] != 0 && !(in->fn->fb[jb->pc] & (JF_SHAPE | JF_BOUNDS)) && !jb->effect &&
                (jj_at(jb->g, b)->type & JT_OBJ) && jb_virt(jb, b) == NULL && spread_is_all(in, s)) {
                /* the call reads the elements before it runs anything: no copy */
                b = jb_obj(jb, jb_tag(jb, b));
                if (jb->dead || jb->g->failed)
                    break;
                jb->g->iter_used = 1;
                jb_check(jb, J_CHECK_ARR, R_NONE, 0, b, JN_NONE, 0, JX_SHAPE);
                jb_check(jb, J_CHECK_END, R_NONE, 0, b, JN_NONE, 0, JX_SHAPE);
                SETR(v[0], b);
                SETR(v[0] + 1, jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, b, JN_NONE, JN_NONE, 0));
                break;
            }
            /* nothing in the list yet: it starts as a copy */
            args[0] = REG(v[0] + 2);
            args[1] = jb_num(jb, singles_after(in, s));
            a = jb_call(jb, J_CALL_H, JH_SPREAD, R_TAG, JT_OBJ, 2, args);
            if (jb->dead || jb->g->failed)
                break;
            a = jb_obj(jb, a);
            SETR(v[0], a);
            SETR(v[0] + 1, jb_node(jb, J_LOAD_COUNT, R_I32, JT_INT, a, JN_NONE, JN_NONE, 0));
            break;
        }
        if (jb_virt(jb, a) != NULL && jb_virt(jb, a)->shape == JV_ARRAY && list_goes_on(jb, a, jb_res(jb, REG(v[0] + 1)))) {
            /* the list is made here, and what comes is as long as it was before: it stays in the nursery when it has the room from the start */
            JVObj *vo = jb_vset(jb, a);
            uint32_t was = in->fn->fb[jb->pc + 1];

            if (vo == NULL)
                break;
            vo->cap = (uint8_t)((was != 0 && was != 255 ? (was - 1 < 200 ? was - 1 : 200) : 12) + singles_after(in, s));
        }
        for (k = 0; k < 3; k++)
            args[k] = REG(v[0] + k);
        SETR(v[0] + 1, jb_call(jb, J_CALL_H, JH_APPEND, R_TAG, JT_INT, 3, args));
        break;
    case ROP_array_const:
        args[0] = jb_const(jb, in->fn->pool[v[1]]);
        SETR(v[0], jb_call(jb, J_CALL_A, JH_CONST_ARRAY, R_OBJ, JT_OBJ, 1, args));
        break;

    case ROP_call:
        for (k = 0; k < v[3]; k++)
            args[k] = REG(v[2] + k);
        if (in->parent == NULL && jb->run != JN_NONE && !jb->effect && v[3] < JJ_MAX_CALL_ARGS)
            delegate(jb, in, s, REG(v[1]), jb_undef(jb), args, v[3]);
        SETR(v[0], jb_do_call(jb, REG(v[1]), jb_undef(jb), args, v[3], v[0], 0));
        break;
    case ROP_call_method:
        for (k = 0; k < v[4]; k++)
            args[k] = REG(v[3] + k);
        if (in->parent == NULL && jb->run != JN_NONE && !jb->effect && v[4] < JJ_MAX_CALL_ARGS)
            delegate(jb, in, s, REG(v[1]), REG(v[2]), args, v[4]);
        SETR(v[0], jb_do_call(jb, REG(v[1]), REG(v[2]), args, v[4], v[0], 0));
        break;
    case ROP_construct:
        for (k = 0; k < v[4]; k++)
            args[k] = REG(v[3] + k);
        SETR(v[0], jb_do_call(jb, REG(v[1]), REG(v[2]), args, v[4], v[0], 1));
        break;
    case ROP_tail_call: case ROP_tail_call_method: {
        int m = op == ROP_tail_call_method;

        for (k = 0; k < v[2 + m]; k++)
            args[k] = REG(v[1 + m] + k);
        a = jb_do_call(jb, REG(v[0]), m ? REG(v[1]) : jb_undef(jb), args, v[2 + m], 0, 0);
        do_return(jb, a);
        break;
    }
    case ROP_return: do_return(jb, REG(v[0])); break;
    case ROP_return_undefined: do_return(jb, jb_undef(jb)); break;
    /* the body of a generator without a yield is compiled like that of a function */
    case ROP_return_async:
        if (in->bare)
            do_return(jb, REG(v[0]));
        else
            jf_translate(jb, in, s);
        break;
    case ROP_initial_yield:
        if (!in->bare)
            jf_translate(jb, in, s);
        break;
    case ROP_throw:
        args[0] = REG(v[0]);
        a = jb_call(jb, J_CALL_H, JH_THROW, R_TAG, JT_ANY, 1, args);
        jb_raw(jb, J_RETURN, R_NONE, 0, a, JN_NONE, JN_NONE, 0);     /* not reached: the helper always throws */
        jb->cur = JN_NONE;
        break;

    case ROP_branch: case ROP_branch_s: edge_to(jb, (uint32_t)v[0], s->pc); break;
    case ROP_branch_if: branch(jb, jb_truth(jb, REG(v[0])), (uint32_t)v[1]); break;
    case ROP_branch_if_not: branch(jb, jb_not(jb, jb_truth(jb, REG(v[0]))), (uint32_t)v[1]); break;
    case ROP_branch_null: branch(jb, compare(jb, REG_BIN_STRICT_EQ, REG(v[0]), jb_const(jb, JJ_NULL)), (uint32_t)v[1]); break;
    case ROP_branch_not_null: branch(jb, compare(jb, REG_BIN_STRICT_NEQ, REG(v[0]), jb_const(jb, JJ_NULL)), (uint32_t)v[1]); break;
    case ROP_branch_nullish: branch(jb, compare(jb, REG_BIN_EQ, REG(v[0]), jb_const(jb, JJ_NULL)), (uint32_t)v[1]); break;
    case ROP_with_get: eval_name(jb, v[0], -1, v[1], (uint32_t)v[2], (uint32_t)v[4]); break;
    case ROP_with_get_ref: case ROP_with_get_ref_undef: eval_name(jb, v[1], v[0], v[2], (uint32_t)v[3], (uint32_t)v[5]); break;
    case ROP_branch_not_nullish: branch(jb, compare(jb, REG_BIN_NEQ, REG(v[0]), jb_const(jb, JJ_NULL)), (uint32_t)v[1]); break;
    case ROP_branch_cmp_reg_reg: case ROP_branch_cmp_reg_reg_s: branch(jb, compare(jb, v[0], REG(v[1]), REG(v[2])), (uint32_t)v[3]); break;
    case ROP_branch_cmp_imm: case ROP_branch_cmp_imm_s: branch(jb, compare(jb, v[0], REG(v[1]), jb_i32(jb, v[2])), (uint32_t)v[3]); break;
    case ROP_branch_cmp_loc_loc: branch(jb, compare(jb, v[0], VAR(v[1]), VAR(v[2])), (uint32_t)v[3]); break;
    case ROP_branch_cmp_loc_reg: branch(jb, compare(jb, v[0], VAR(v[1]), REG(v[2])), (uint32_t)v[3]); break;
    case ROP_branch_cmp_reg_loc: branch(jb, compare(jb, v[0], REG(v[1]), VAR(v[2])), (uint32_t)v[3]); break;
    case ROP_branch_lt_s: case ROP_branch_nlt_s: case ROP_branch_lte_s: case ROP_branch_nlte_s: case ROP_branch_gt_s: case ROP_branch_ngt_s:
    case ROP_branch_gte_s: case ROP_branch_ngte_s: case ROP_branch_eq_s: case ROP_branch_neq_s:
        branch(jb, compare(jb, cmp_op(op), REG(v[0]), REG(v[1])), (uint32_t)v[2]); break;
    case ROP_inc_branch_lt: case ROP_inc_branch_lt_s:
        a = unary(jb, REG_UN_INC, REG(v[0]));
        if (jb->dead)
            break;
        b = compare(jb, REG_BIN_LT, a, REG(v[1]));
        if (jb->dead)
            break;
        /* an exit in one of the outcomes would need the state before the increment: branch() sees the environment after it,
           so the outcomes count as reached */
        SETR(v[0], a);
        jb->effect = 1;
        branch(jb, b, (uint32_t)v[2]);
        break;
    case ROP_add_imm_self_branch: case ROP_add_imm_self_branch_s:
        SETR(v[0], binary(jb, REG_BIN_ADD, REG(v[0]), jb_i32(jb, v[1])));
        if (!jb->dead)
            edge_to(jb, (uint32_t)v[2], s->pc);
        break;
    default:
        jf_translate(jb, in, s);
        break;
    }
}

/* Translate from `start_pc` to the end of the function, along the edges in `in->pb`. */
int jb_walk(JB *jb, Inst *in, uint32_t start_pc)
{
    JGraph *g = jb->g;
    JJScan *sc = in->fn->scan;
    uint32_t p, i;
    int base = in->nloops;          /* the loops around a finally block are finished by the walk that began them */

    for (p = jb_pos(sc, sc->idx[start_pc]); p < sc->nins && !g->failed; p++) {
        const JIns *s = &sc->ins[i = jb_ord(sc, p)];

        if (jit_cancelled(g->in))
            return jb_fail(jb, "cancelled");
        jb->inst = in;
        jb->pc = s->pc;
        jb->ins = s;
        jb->snap_pre = jb->snap_pos = JN_NONE;
        jb->effect = 0;
        jb->dead = 0;
        if (sc->mark[s->pc] & (SM_START | SM_HEADER)) {
            PB *pb = &in->pb[i];

            if (jb->cur != JN_NONE && (pb->e.n != 0 || (sc->mark[s->pc] & SM_HEADER)))
                edge_to(jb, s->pc, -1);
            if (pb->e.n != 0 && !g->failed) {
                merge_edges(jb, in, pb->e.v, pb->e.n, &sc->live[i * sc->words], in->env);
                in->ctl = pb->ctl;
                jb->dirty = 0;
            }
            if (g->failed)
                break;
            if (jb->cur != JN_NONE && (sc->mark[s->pc] & SM_HEADER)) {
                start_loop(jb, in, s->pc);
                if (g->failed)
                    break;
                if (jb->dead)
                    jb->cur = JN_NONE;
                jb->dead = 0;
            }
        }
        if (jb->cur != JN_NONE) {
            jb->pc = s->pc;
            jb->snap_pre = jb->snap_pos = JN_NONE;
            jb->small = how_small(g, in, s->pc);
            if (g->in->count == 1 && in->fn->cnt != NULL && ((sc->mark[s->pc] & (SM_START | SM_HEADER)) || s->pc == start_pc)) {
                if (in->fn->cnt[s->pc] == ~0u)
                    in->fn->cnt[s->pc] = 0;
                jb_raw(jb, J_COUNT, R_NONE, 0, jb_ptr(jb, &in->fn->cnt[s->pc]) & ~JB_RAW, JN_NONE, JN_NONE, 0);
            }
            patch_point(jb, s->pc);
            if (sc->mark[s->pc] & SM_UNSUP)
                jf_hand_over(jb);
            else
                translate(jb, in, s);
            if (jb->dead)
                jb->cur = JN_NONE;
            jb->dead = 0;
            if (jb->cur != JN_NONE && sc->ord != NULL && i + 1 < sc->nins && (p + 1 == sc->nins || sc->ord[p + 1] != i + 1))
                edge_to(jb, s->next, (int32_t)s->pc);       /* what it falls into is somewhere else */
        }
        while (in->nloops > base && in->loops[in->nloops - 1].end_pc == s->pc && !g->failed)
            finish_loop(jb, in);
    }
    if (!g->failed && jb->cur != JN_NONE)
        jb_fail(jb, "code runs off its end");
    return !g->failed;
}

/* Translate the body of `in`, whose first block is the current one. */
int jb_body(JB *jb, Inst *in, uint32_t start_pc)
{
    JGraph *g = jb->g;
    JJScan *sc = in->fn->scan;
    size_t size = (size_t)(sc->nins + 1) * sizeof(PB);

    in->pb = jj_alloc(g->a, size);
    if (in->pb == NULL)
        return jb_fail(jb, "memory");
    if (!jb_walk(jb, in, start_pc))
        return 0;
    /* loops around the place the code was entered at, innermost first; each walk may add edges to the next one out */
    while (in->late.n != 0) {
        uint32_t pc = in->late.v[0].pc, i, n = 0;

        for (i = 1; i < in->late.n; i++)
            if (jb_pos(sc, sc->idx[in->late.v[i].pc]) >= jb_pos(sc, sc->idx[pc]))
                pc = in->late.v[i].pc;
        in->pb = jj_alloc(g->a, size);
        if (in->pb == NULL)
            return jb_fail(jb, "memory");
        for (i = 0; i < in->late.n; i++) {
            if (in->late.v[i].pc == pc) {
                if (!jj_push(g->a, &pb_of(jb, in, pc)->e, in->late.v[i].e))
                    return jb_fail(jb, "memory");
            } else {
                in->late.v[n++] = in->late.v[i];
            }
        }
        in->late.n = n;
        jb->cur = JN_NONE;
        jb->dirty = 0;
        if (!jb_walk(jb, in, pc))
            return 0;
    }
    return 1;
}

static void osr_entry(JB *jb, Inst *in)
{
    JGraph *g = jb->g;
    JJScan *sc = in->fn->scan;
    const uint64_t *live = &sc->live[sc->idx[g->in->osr_pc] * sc->words];
    uint32_t i, total = in->fn->nregs + in->fn->nvars;       /* arguments come the way they do in a call */

    jb->pc = g->in->osr_pc;
    for (i = 0; i < total; i++)
        if ((live[i >> 6] >> (i & 63) & 1) &&       /* an iterator's registers are never in the set */
            !(i >= in->fn->nregs && in->fn->varmem != NULL && in->fn->varmem[i - in->fn->nregs]))
            in->env[i] = jb_raw(jb, J_OSR, R_TAG, JT_ALL, JN_NONE, JN_NONE, JN_NONE,
                                i < in->fn->nregs ? JD_REG | i : JD_VAR | (i - in->fn->nregs));
    /* the kinds the registers have right now are the ones the loop most likely keeps */
    for (i = 0; i < total && !jb->dead && !g->failed; i++) {
        int t;

        if (jj_at(g, in->env[i])->op != J_OSR)
            continue;
        t = g->in->osr_types ? g->in->osr_types[i] : 0;
        if (t == JT_INT && !(in->fn->fb[jb->pc] & JF_TYPE))
            in->env[i] = jb_int(jb, in->env[i]);
        else if (t == JT_DBL && !(in->fn->fb[jb->pc] & JF_TYPE))
            in->env[i] = jb_dbl(jb, in->env[i]);
    }
}

int jj_build(JGraph *g, JJInput *in)
{
    JB *jb = g->a->oom ? NULL : jj_alloc(g->a, sizeof(JB));
    struct JBWidenTab *wt = in->widen;
    Inst root;
    uint32_t i, total;

    if (jb == NULL || wt == NULL) {
        g->failed = 1;
        g->why = "memory";
        return 0;
    }
    jb->g = g;
    jb->hnext = jj_alloc_raw(g->a, JJ_MAX_NODES * sizeof(uint32_t));
    jb->nver = jj_alloc_raw(g->a, JJ_MAX_NODES * sizeof(uint32_t));
    g->reason = jj_alloc_raw(g->a, JJ_MAX_NODES);
    g->blame = jj_alloc_raw(g->a, JJ_MAX_NODES * sizeof(uint32_t));
    if (g->a->oom)
        return jb_fail(jb, "memory");
    memcpy(jb->widen, wt->w, sizeof(jb->widen));
    jb->nwiden = wt->n;
    jb->vernext = 1;
    jb->budget = in->inline_total;
    jb->epoch = 1;
    jb->bvs = jj_alloc_raw(g->a, JJ_MAX_BLOCKS * sizeof(JVState));
    if (jb->bvs == NULL)
        return jb_fail(jb, "memory");
    memset(&root, 0, sizeof(root));
    root.fn = &in->fns[0];
    root.key = 1;
    root.dst = 0;
    root.psnap = JN_NONE;
    root.share = 1;
    in->seen = root.fn->weight;
    for (i = 0; i < in->nfns; i++)
        in->fns[i].inside = 0;
    if (jb_scan(g, root.fn) == NULL || root.fn->scan->irreducible)
        return jb_fail(jb, "control flow");
    if (root.fn->nregs + root.fn->nvars >= JD_VAR)
        return jb_fail(jb, "too many registers");
    total = root.fn->nenv;
    root.env = jj_alloc(g->a, total * sizeof(uint32_t) + 4);
    root.nargs = root.argc = root.fn->nargs;
    root.ctor = (root.fn->flags & JFN_CTOR) != 0;       /* only `new` enters the code of a class constructor */
    jb->after = JN_NONE;
    jb->inst = &root;
    jb->snap_pre = jb->snap_pos = JN_NONE;
    jb->cur = jb_block(jb);
    if (g->failed || g->a->oom)
        return jb_fail(jb, "memory");
    jb->run = jb->runfr = jb->runvars = jb->runargs = JN_NONE;
    jb->infr_blk = JN_NONE;
    jb->cellfact.fn = JN_NONE;
    jb->infr = jj_alloc(g->a, total * sizeof(uint32_t) + 4);
    if (in->osr_pc != JJ_NO_OSR) {
        /* the interpreter's frame stays the function's frame: closures point into it, handlers and iterators are registered on it */
        jb->run = jb_node(jb, J_OSRPTR, R_PTR, 0, JN_NONE, JN_NONE, JN_NONE, 0);
        jb->runfr = jb_node(jb, J_OSRPTR, R_PTR, 0, JN_NONE, JN_NONE, JN_NONE, 1);
        jb->runvars = jb_node(jb, J_OSRPTR, R_PTR, 0, JN_NONE, JN_NONE, JN_NONE, 2);
        if (root.fn->argcap != NULL)
            jb->runargs = jb_node(jb, J_OSRPTR, R_PTR, 0, JN_NONE, JN_NONE, JN_NONE, 3);
    } else {
        root.bare = 1;
        if ((root.fn->scan->steps && !root.fn->scan->bare) || root.fn->nvars > 0xfff || !jb_cap_scan(g, root.fn))
            return jb_fail(jb, "needs the interpreter's frame");
    }
    root.callee = jb_node(jb, J_CALLEE, R_OBJ, JT_OBJ, JN_NONE, JN_NONE, JN_NONE, 0);
    root.newt = root.callee;
    if (root.bare && (root.fn->flags & JFN_DERIVED)) {
        /* it has no `this` until super() returns: what is passed in its place is new.target */
        root.newt = jb_node(jb, J_THIS, R_TAG, JT_OBJ, JN_NONE, JN_NONE, JN_NONE, 0);
        root.thisv = jb_undef(jb);
    } else {
        root.thisv = jb_node(jb, J_THIS, R_TAG, JT_ANY, JN_NONE, JN_NONE, JN_NONE, 0);
    }
    for (i = 0; i < total; i++) {
        uint32_t a = i - (root.fn->nregs + root.fn->nvars);

        root.env[i] = a >= root.nargs ? jb_undef(jb) : jb_node(jb, J_PARAM, R_TAG, JT_ANY, JN_NONE, JN_NONE, JN_NONE, a);
    }
    if (in->osr_pc != JJ_NO_OSR) {
        if (in->osr_pc >= root.fn->len || root.fn->scan->idx[in->osr_pc] == 0xffff)
            return jb_fail(jb, "loop entry");
        osr_entry(jb, &root);
        if (jb->dead)
            return jb_fail(jb, "loop entry");
        jb_self_check(jb, &root);
        jb_body(jb, &root, in->osr_pc);
    } else {
        /* a recursion has no loop that would look for an interrupt or for values to free */
        i = jb_raw(jb, J_POLL, R_NONE, 0, JN_NONE, JN_NONE, JN_NONE, 1);
        jj_at(g, i)->snap = jb_snap_at(jb, 0);
        g->reason[i] = JX_POLL;
        if (in->ntrans != 0 && in->this_shape >= 0 && !(root.fn->flags & JFN_DERIVED) && !(root.fn->fb[0] & (JF_SHAPE | JF_TYPE))) {
            /* a constructor: with the shape of the new object known, so is what each of its stores makes of it */
            uint32_t o;

            jb->inst = &root;
            jb->pc = 0;
            o = jb_obj(jb, root.thisv);
            if (!jb->dead)
                check_shape(jb, o, in->this_shape);
        }
        if (!jb->dead) {
            jb->inst = &root;
            jb->pc = 0;
            jb_self_check(jb, &root);
        }
        if (in->self_new.ishape >= 0 && !jb->dead && !(root.fn->fb[0] & (JF_SHAPE | JF_TYPE))) {
            /* `new` of this class itself, not of one derived from it: super() makes an object of which all is known */
            jb_check(jb, J_CHECK_IS, R_NONE, 0, jb_obj(jb, root.newt), JN_NONE, jb_const_index(jb, (uint64_t)(uintptr_t)in->self_obj), JX_SHAPE);
            JJ_USE(&in->self_new, JU_ISHAPE);
            root.ntc = &in->self_new;
        }
        jb_body(jb, &root, 0);
        if (jb->ncalls == 0 && !g->failed) {
            jj_at(g, i)->op = J_NOP;
            jj_at(g, i)->snap = JN_NONE;
        }
    }
    if (jb->again) {
        memcpy(wt->w, jb->widen, sizeof(jb->widen));
        wt->n = jb->nwiden;
        wt->again = 1;
        jb_fail(jb, "loop variable widened");
    }
    if (g->a->oom)
        jb_fail(jb, "memory");
    return !g->failed;
}
#endif /* QJS_JIT */
