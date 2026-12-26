/*
 * WebAssembly: register allocation. Included by quickjs-jit-ra.c.
 *
 * The functions have no exits and no collector looks into their frames, and some are very long: the loop of an interpreter with hundreds of ways
 * through it. So this one works with exact ranges, which have holes:
 *
 *   - Values joined by PHIs are one class and have one place, as far as they are not in use at the same time.
 *   - What a class gains from a register is counted in loads and stores, by how often each block is estimated to run; a jump with many targets
 *     goes to each of them seldom.
 *   - A class that lives across calls may have a register that calls lose. It is stored in front of them, or where it changes, and loaded
 *     behind them.
 *   - A class without a register is in memory, and gets one for the stretches in which it is used more than once.
 *
 * A node has two points. Its operands are needed until the first, or through both when the result is written before all are read; the result is
 * there from the second on. Calls destroy registers at the first point. PHIs and parameters are there from the start of their block, which has
 * two points of its own in front of the first node.
 */
#include <stdlib.h>
#include "quickjs-wasm.h"

typedef struct Seg { uint32_t s, e; } Seg;
typedef struct SegL { uint32_t s, e, next; } SegL;
typedef struct WClass {
    Seg *v;                     /* in order, none touching the next */
    uint32_t n, cap;
    float use, def;             /* loads and stores if it is in memory */
    float cross, div;           /* how often calls are made while it is in use, and divisions */
    float key;
    uint32_t hints;             /* list, plus one */
    int32_t slot;
    uint8_t reg, fp, vec, slot_live, around;    /* around: a register that calls lose, and there are some */
} WClass;
typedef struct WHint { uint32_t to, next; float w; uint8_t reg; } WHint;        /* to: another class, or 0: the register `reg` */
typedef struct WEdge { uint32_t phi, v; float w; } WEdge;

enum { WH_WHOLE, WH_LOCAL /* a register up to the last use in its block, and memory for the others */, WH_ALIAS /* memory only */ };

typedef struct WA {
    JGraph *g;
    JAlloc *al;
    uint32_t nn, npos, words;
    float *freq;                /* per block */
    float *calls, *divs, *area; /* before each node, summed up */
    uint32_t *ncalls;           /* how many: a seldom one disappears in the sum */
    uint32_t *root;             /* per node: its class, or 0 */
    WClass *c;                  /* by the number of the first node */
    uint32_t *head;             /* ranges while they are found */
    JJ_VEC(SegL) segs;
    JJ_VEC(WHint) hints;
    JJ_VEC(uint32_t) list;      /* classes, best first */
    uint64_t *busy[64];         /* per register, one bit per point; the second half: floating point */
    uint32_t used, usedf;       /* registers the caller wants back that are in use */
    uint32_t longs, longsf;     /* registers given to classes that live nearly everywhere */
    uint8_t *how;               /* WH_* */
    uint32_t *localend;
} WA;

#define W_LOOP      8.0f        /* turns of a loop, as an estimate */
#define W_MEM       2.0f        /* a load or a store */
#define W_LONG      1500        /* nodes: a function of this size leaves some registers to values that live shortly */
#define W_LEFT      3

static int wa_value(JGraph *g, uint32_t n)
{
    const JNode *x = jj_at(g, n);

    return n != JN_NONE && !jj_is_const(x) && x->rep != R_NONE && x->op != J_NOP;
}

/* How often each block runs for one call of the function. */
static void wa_frequencies(WA *w)
{
    JGraph *g = w->g;
    float *in = jj_alloc(g->a, (g->loops.n + 1) * sizeof(float));
    uint32_t *outs = jj_alloc(g->a, (g->loops.n + 1) * sizeof(uint32_t)), *at = jj_alloc(g->a, (g->b.n + 1) * sizeof(uint32_t)), i, k;

    if (g->a->oom)
        return;
    for (i = 0; i < g->order.n; i++)
        at[g->order.v[i]] = i;
    /* ways out of each loop */
    for (i = 0; i < g->order.n; i++) {
        const JBlock *b = &g->b.v[g->order.v[i]];

        for (k = 0; k < 2 && b->loop != 0; k++)
            if (b->succ[k] != JN_NONE && !inside(g, b->succ[k], b->loop))
                outs[b->loop]++;
    }
    w->freq[g->order.v[0]] = 1;
    for (i = 0; i < g->order.n; i++) {
        uint32_t id = g->order.v[i], n, m = 0, j;
        const JBlock *b = &g->b.v[id];
        const JNode *t = jj_at(g, b->last);
        const uint32_t *to = b->succ;
        float f = w->freq[id], left;

        if (b->loop != 0 && g->loops.v[b->loop - 1].header == id && g->loops.v[b->loop - 1].latch != JN_NONE) {
            in[b->loop] = f;
            f *= W_LOOP;
        }
        if (b->cold)
            f *= 0.01f;
        w->freq[id] = f;
        n = b->succ[0] == JN_NONE ? 0 : b->succ[1] == JN_NONE ? 1 : 2;
        if (t->op == J_WTABLE) {
            to = &g->pool.v[t->aux];
            n = t->type;
        }
        left = f;
        for (j = 0; j < n; j++) {
            if (b->loop != 0 && t->op != J_WTABLE && !inside(g, to[j], b->loop)) {
                float o = in[b->loop] / (float)outs[b->loop];

                o = o < f ? o : f;
                w->freq[to[j]] += o;
                left -= o;
            } else {
                m++;
            }
        }
        left = left < 0 ? 0 : left;
        for (j = 0; j < n; j++)
            if (!(b->loop != 0 && t->op != J_WTABLE && !inside(g, to[j], b->loop)) && at[to[j]] > i)
                w->freq[to[j]] += left / (float)m;
    }
}

static int wa_number(WA *w)
{
    JGraph *g = w->g;
    JAlloc *al = w->al;
    uint32_t i, c, p = 2, m = 0;
    float a = 0, x = 0, d = 0;

    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i];

        al->block_pos[b] = p;
        p += 2;
        for (c = g->b.v[b].first; c != JN_NONE; c = jj_at(g, c)->next, p += 2)
            al->pos[c] = p;
    }
    w->npos = p;
    w->words = p / 64 + 2;
    w->calls = jj_alloc_raw(g->a, (p / 2 + 2) * sizeof(float));
    w->ncalls = jj_alloc_raw(g->a, (p / 2 + 2) * sizeof(uint32_t));
    w->divs = jj_alloc_raw(g->a, (p / 2 + 2) * sizeof(float));
    w->area = jj_alloc_raw(g->a, (p / 2 + 2) * sizeof(float));
    memset(w->busy, 0, sizeof(w->busy));
    if (g->a->oom)
        return 0;
    w->calls[0] = w->divs[0] = w->area[0] = 0;
    for (i = 0, p = 1; i < g->order.n; i++) {
        w->ncalls[p] = m;
        w->calls[p] = x;
        w->divs[p] = d;
        w->area[p++] = a;
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next, p++) {
            const JNode *n = jj_at(g, c);

            w->ncalls[p] = m;
            w->calls[p] = x;
            w->divs[p] = d;
            w->area[p] = a;
            a += w->freq[g->order.v[i]];
            if (jj_ops[n->op].flags & (OF_CALL | OF_JCALL))
                x += w->freq[g->order.v[i]], m++;
            else if (n->op == J_WDIV)
                d += w->freq[g->order.v[i]];
        }
    }
    w->ncalls[p] = m;
    w->calls[p] = x;
    w->divs[p] = d;
    w->area[p] = a;
    return 1;
}
/* Of the sums above, the part whose first points are in the range. */
static float wa_in(const float *sum, const Seg *s) { return sum[(s->e + 1) / 2] - sum[(s->s + 1) / 2]; }

/* Operand `k` of a node that is no PHI; how long it is needed, in points behind the node's first. Behind the operands follow those of a comparison
   that is made in place. */
static int wa_operands(JGraph *g, uint32_t c)
{
    const JNode *n = jj_at(g, c);

    return n->op == J_PHI ? 0 : jj_ninputs(n) + (n->op == J_LSEL && (n->aux == JJ_SEL_FUSED) ? 2 : 0);
}
static uint32_t wa_operand(JGraph *g, uint32_t c, int k, uint32_t *late)
{
    JNode *n = jj_at(g, c);
    int nin = jj_ninputs(n);

    *late = 0;
    if (k >= nin)
        return jj_at(g, n->in[0])->in[k - nin];
    if (!(jj_ops[n->op].flags & (OF_CALL | OF_JCALL)) && late_inputs(g, n, k))
        *late = 2;
    return jj_inputs(g, n)[k];
}

static void wa_seg(WA *w, uint32_t v, uint32_t s, uint32_t e)
{
    SegL q;

    if (s >= e)
        return;
    if (w->head[v] != 0 && w->segs.v[w->head[v] - 1].s == e) {
        w->segs.v[w->head[v] - 1].s = s;
        return;
    }
    q.s = s;
    q.e = e;
    q.next = w->head[v];
    if (jj_push(w->g->a, &w->segs, q))
        w->head[v] = w->segs.n;
}

/* The ranges of all values with numbers from `first` on. */
static int wa_ranges(WA *w, uint32_t first)
{
    JGraph *g = w->g;
    uint32_t *idx = jj_alloc(g->a, (w->nn + 1) * sizeof(uint32_t)), *open = jj_alloc(g->a, (w->nn + 1) * sizeof(uint32_t)), nx = 0, i, c, k, nw, q;
    uint32_t *val, *rev = NULL, nrev = 0;
    JJ_VEC(Seg) far = { 0 };
    uint64_t *live, *gen, *kill, *out;
    int again;

    if (g->a->oom)
        return 0;
    /* values needed in other blocks than their own, and where */
    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i], late;

        for (c = g->b.v[b].first; c != JN_NONE; c = jj_at(g, c)->next) {
            const JNode *n = jj_at(g, c);
            uint32_t m = n->op == J_PHI ? n->in[1] : (uint32_t)wa_operands(g, c);

            for (k = 0; k < m; k++) {
                uint32_t v = n->op == J_PHI ? g->pool.v[n->in[0] + k] : wa_operand(g, c, (int)k, &late), at = n->op == J_PHI ? g->pool.v[g->b.v[b].preds + k] : b;
                Seg s;

                if (v == JN_NONE || v < first || !wa_value(g, v) || jj_at(g, v)->block == at)
                    continue;
                if (idx[v] == 0)
                    idx[v] = ++nx;
                s.s = at;
                s.e = idx[v];
                if (!jj_push(g->a, &far, s))
                    return 0;
            }
        }
    }
    nw = (nx + 64) / 64;
    live = jj_alloc(g->a, (size_t)nw * (g->b.n + 1) * 3 * sizeof(uint64_t));
    val = jj_alloc(g->a, (nx + 1) * sizeof(uint32_t));
    if (g->a->oom)
        return 0;
    for (c = 1; c < w->nn; c++)
        if (idx[c] != 0)
            val[idx[c]] = c;
    gen = live + (size_t)nw * (g->b.n + 1);             /* needed in the block before it is made there; also what its PHIs' ways in need at their ends */
    kill = gen + (size_t)nw * (g->b.n + 1);
    if (nx != 0) {
#define WA_ROW(m, b) ((m) + (size_t)nw * (b))
        for (i = 1; i <= nx; i++) {
            uint32_t b = jj_at(g, val[i])->block;

            WA_ROW(kill, b)[i / 64] |= (uint64_t)1 << (i & 63);
        }
        for (i = 0; i < far.n; i++)
            WA_ROW(gen, far.v[i].s)[far.v[i].e / 64] |= (uint64_t)1 << (far.v[i].e & 63);
        /* `live`: at the start of each block */
        for (i = 0; i < g->order.n; i++)
            memcpy(WA_ROW(live, g->order.v[i]), WA_ROW(gen, g->order.v[i]), nw * sizeof(uint64_t));
        do {
            again = 0;
            for (i = g->order.n; i-- > 0;) {
                uint32_t b = g->order.v[i];
                const uint64_t *mine = WA_ROW(live, b);

                for (k = 0; k < g->b.v[b].npreds; k++) {
                    uint32_t p = g->pool.v[g->b.v[b].preds + k];
                    uint64_t *to = WA_ROW(live, p);
                    const uint64_t *no = WA_ROW(kill, p);

                    for (q = 0; q < nw; q++) {
                        uint64_t m = mine[q] & ~no[q] & ~to[q];

                        if (m != 0) {
                            to[q] |= m;
                            again = 1;
                        }
                    }
                }
            }
        } while (again);
    }
    out = jj_alloc(g->a, nw * sizeof(uint64_t));
    if (out == NULL)
        return 0;
    for (i = g->order.n; i-- > 0;) {
        uint32_t b = g->order.v[i], bs = w->al->block_pos[b], be, n = 0, late, s;
        JBlock *bl = &g->b.v[b];
        const JNode *t = jj_at(g, bl->last);

        be = w->al->pos[bl->last] + 2;
        /* in use at its end: what the blocks behind it need */
        if (nx != 0) {
            uint32_t ns = t->op == J_WTABLE ? t->type : 2;
            const uint32_t *to = t->op == J_WTABLE ? &g->pool.v[t->aux] : bl->succ;

            memset(out, 0, nw * sizeof(uint64_t));
            for (s = 0; s < ns; s++)
                if (to[s] != JN_NONE)
                    for (q = 0; q < nw; q++)
                        out[q] |= WA_ROW(live, to[s])[q];
            for (q = 0; q < nw; q++) {
                uint64_t m = out[q];

                for (; m != 0; m &= m - 1)
                    open[val[q * 64 + (uint32_t)__builtin_ctzll(m)]] = be;
            }
        }
        for (s = 0; s < (t->op == J_WTABLE ? t->type : 2u); s++) {
            uint32_t to = t->op == J_WTABLE ? g->pool.v[t->aux + s] : bl->succ[s];

            if (to == JN_NONE || jj_at(g, g->b.v[to].first)->op != J_PHI)
                continue;
            for (k = 0; k < g->b.v[to].npreds; k++)
                if (g->pool.v[g->b.v[to].preds + k] == b)
                    for (c = g->b.v[to].first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
                        uint32_t v = g->pool.v[jj_at(g, c)->in[0] + k];

                        if (v >= first && wa_value(g, v))
                            open[v] = be;
                    }
        }
        /* backwards through the block: the nodes are linked forwards only */
        for (c = bl->first; c != JN_NONE; c = jj_at(g, c)->next)
            n++;
        {
            uint32_t j = 0;

            if (n > nrev) {
                nrev = 2 * n;
                rev = jj_alloc_raw(g->a, nrev * sizeof(uint32_t));
                if (rev == NULL)
                    return 0;
            }
            for (c = bl->first; c != JN_NONE; c = jj_at(g, c)->next)
                rev[j++] = c;
            while (j-- > 0) {
                const JNode *x;

                c = rev[j];
                x = jj_at(g, c);
                if (c >= first && open[c] != 0) {
                    wa_seg(w, c, x->op == J_PHI || x->op == J_LPARAM ? bs : w->al->pos[c] + 1, open[c]);
                    open[c] = 0;
                }
                for (k = 0; k < (uint32_t)wa_operands(g, c); k++) {
                    uint32_t v = wa_operand(g, c, (int)k, &late);

                    if (v != JN_NONE && v >= first && wa_value(g, v) && open[v] < w->al->pos[c] + late)
                        open[v] = w->al->pos[c] + late;
                }
            }
        }
        if (nx != 0)
            for (q = 0; q < nw; q++) {
                uint64_t m = WA_ROW(live, b)[q];

                for (; m != 0; m &= m - 1) {
                    uint32_t v = val[q * 64 + (uint32_t)__builtin_ctzll(m)];

                    if (jj_at(g, v)->block == b)
                        continue;       /* needed by a PHI of a block that comes round to this one: made here */
                    wa_seg(w, v, bs, open[v]);
                    open[v] = 0;
                }
            }
    }
#undef WA_ROW
    return !g->a->oom;
}

/* The ranges found, as the class of the value alone. */
static int wa_single(WA *w, uint32_t v)
{
    WClass *c = &w->c[v];
    uint32_t q, n = 0;

    for (q = w->head[v]; q != 0; q = w->segs.v[q - 1].next)
        n++;
    c->reg = JJ_NOREG;
    c->slot = -1;
    c->vec = jj_at(w->g, v)->rep == R_VEC;
    c->fp = JJ_IS_FP(jj_at(w->g, v)->rep) || c->vec;
    c->n = c->cap = n;
    c->v = n != 0 ? jj_alloc_raw(w->g->a, n * sizeof(Seg)) : NULL;
    if (n != 0 && c->v == NULL)
        return 0;
    for (q = w->head[v], n = 0; q != 0; q = w->segs.v[q - 1].next, n++) {
        c->v[n].s = w->segs.v[q - 1].s;
        c->v[n].e = w->segs.v[q - 1].e;
    }
    w->root[v] = n != 0 ? v : 0;
    return 1;
}

static uint32_t wa_root(WA *w, uint32_t v)
{
    uint32_t r = v;

    if (w->root[v] == 0)
        return 0;
    while (w->root[r] != r)
        r = w->root[r];
    while (w->root[v] != r) {
        uint32_t n = w->root[v];

        w->root[v] = r;
        v = n;
    }
    return r;
}

static int wa_meet(const WClass *a, const WClass *b)
{
    const WClass *t;
    uint32_t i = 0, k = 0;

    if (a->n > b->n)
        t = a, a = b, b = t;
    if (a->n * 8 < b->n) {
        for (i = 0; i < a->n; i++) {
            uint32_t lo = 0, hi = b->n;         /* the first one that ends behind the start */

            while (lo < hi) {
                uint32_t m = (lo + hi) / 2;

                if (b->v[m].e > a->v[i].s)
                    hi = m;
                else
                    lo = m + 1;
            }
            if (lo < b->n && b->v[lo].s < a->v[i].e)
                return 1;
        }
        return 0;
    }
    while (i < a->n && k < b->n) {
        if (a->v[i].e <= b->v[k].s)
            i++;
        else if (b->v[k].e <= a->v[i].s)
            k++;
        else
            return 1;
    }
    return 0;
}

static int wa_join(WA *w, uint32_t a, uint32_t b)
{
    WClass *x, *y;
    uint32_t i, k, n, m;

    if (w->c[a].n < w->c[b].n)
        i = a, a = b, b = i;
    x = &w->c[a];
    y = &w->c[b];
    n = x->n + y->n;
    if (n > x->cap) {
        Seg *v = jj_alloc_raw(w->g->a, (n + n / 2) * sizeof(Seg));

        if (v == NULL)
            return 0;
        memcpy(v, x->v, x->n * sizeof(Seg));
        x->v = v;
        x->cap = n + n / 2;
    }
    for (i = x->n, k = y->n, m = n; k > 0;)
        x->v[--m] = i > 0 && x->v[i - 1].s > y->v[k - 1].s ? x->v[--i] : y->v[--k];
    for (i = 1, m = 0; i < n; i++) {
        if (x->v[i].s == x->v[m].e)
            x->v[m].e = x->v[i].e;
        else
            x->v[++m] = x->v[i];
    }
    x->n = m + 1;
    w->root[b] = a;
    return 1;
}

static int wa_edge_order(const void *a, const void *b)
{
    const WEdge *x = a, *y = b;

    return x->w != y->w ? (x->w > y->w ? -1 : 1) : x->phi != y->phi ? (x->phi < y->phi ? -1 : 1) : x->v < y->v ? -1 : x->v > y->v;
}

/* PHIs and what goes into them become one, the ways most often taken first. */
static int wa_classes(WA *w)
{
    JGraph *g = w->g;
    JJ_VEC(WEdge) edges = { 0 };
    uint32_t i, k, c;

    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next)
            if (wa_value(g, c) && !wa_single(w, c))
                return 0;
    for (i = 0; i < g->order.n; i++) {
        const JBlock *b = &g->b.v[g->order.v[i]];

        for (c = b->first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next)
            for (k = 0; k < jj_at(g, c)->in[1] && w->root[c] != 0; k++) {
                WEdge e;

                e.phi = c;
                e.v = g->pool.v[jj_at(g, c)->in[0] + k];
                e.w = w->freq[g->pool.v[b->preds + k]];
                if (e.v != c && wa_value(g, e.v) && w->root[e.v] != 0 && w->c[e.v].fp == w->c[c].fp && w->c[e.v].vec == w->c[c].vec && !jj_push(g->a, &edges, e))
                    return 0;
            }
    }
    if (edges.n > 1)
        qsort(edges.v, edges.n, sizeof(WEdge), wa_edge_order);
    for (i = 0; i < edges.n; i++) {
        uint32_t a = wa_root(w, edges.v[i].phi), b = wa_root(w, edges.v[i].v);

        if (a != b && !wa_meet(&w->c[a], &w->c[b]) && !wa_join(w, a, b))
            return 0;
    }
    return 1;
}

/* ---- what is gained by which register ---- */

static void wa_hint(WA *w, uint32_t a, uint32_t b, int reg, float f)
{
    WHint h;

    a = a != 0 ? wa_root(w, a) : 0;
    b = b != 0 ? wa_root(w, b) : 0;
    if (a == 0 || a == b || (reg < 0 && (b == 0 || w->c[a].fp != w->c[b].fp)))
        return;
    h.to = b;
    h.reg = (uint8_t)reg;
    h.w = f;
    h.next = w->c[a].hints;
    if (jj_push(w->g->a, &w->hints, h))
        w->c[a].hints = w->hints.n;
    if (b != 0) {
        h.to = a;
        h.next = w->c[b].hints;
        if (jj_push(w->g->a, &w->hints, h))
            w->c[b].hints = w->hints.n;
    }
}

/* Register an operand or a result belongs in. */
static void wa_fixed(WA *w, uint32_t v, int fp, int reg, float f)
{
    if (v != JN_NONE && wa_value(w->g, v) && w->root[v] != 0 && w->c[wa_root(w, v)].fp == fp)
        wa_hint(w, v, 0, reg, f);
}

/* The class that decides where a value read or made by a node is. */
static WClass *wa_of(WA *w, uint32_t v) { return w->root[v] != 0 ? &w->c[wa_root(w, v)] : NULL; }

/* Loads and stores a class in memory needs, and the registers that would save moves. */
static void wa_weigh(WA *w)
{
    static const uint8_t args[] = JJ_ARG_REGS;
    JGraph *g = w->g;
    uint32_t i, k, c, late;

    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i];
        float f = w->freq[b];

        for (c = g->b.v[b].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c);
            WClass *me = wa_value(g, c) ? wa_of(w, c) : NULL, *o;

            if (n->op == J_PHI) {
                for (k = 0; me != NULL && k < n->in[1]; k++) {
                    uint32_t v = g->pool.v[n->in[0] + k];
                    float e = w->freq[g->pool.v[g->b.v[b].preds + k]];

                    o = wa_value(g, v) ? wa_of(w, v) : NULL;
                    if (o == me)
                        continue;
                    me->def += e;
                    if (o != NULL) {
                        o->use += e;
                        wa_hint(w, c, v, -1, e);
                    }
                }
                continue;
            }
            if (me != NULL && n->op != J_RELOAD)
                me->def += f;
            for (k = 0; k < (uint32_t)wa_operands(g, c); k++) {
                uint32_t v = wa_operand(g, c, (int)k, &late);

                if (v != JN_NONE && wa_value(g, v) && (o = wa_of(w, v)) != NULL && n->op != J_RELOAD)
                    o->use += f;
            }
            switch (n->op) {
            case J_LPARAM:
                wa_fixed(w, c, JJ_IS_FP(n->rep) || n->rep == R_VEC, JJ_IS_FP(n->rep) || n->rep == R_VEC ? (int)n->aux : args[n->aux], f);
                break;
            case J_LRET:
                if (n->in[0] != JN_NONE)
                    wa_fixed(w, n->in[0], JJ_IS_FP(jj_at(g, n->in[0])->rep) || jj_at(g, n->in[0])->rep == R_VEC, 0, f);
                break;
            case J_WCALL: case J_WTAIL: {
                const JWCallN *q = &g->wcalls.v[n->aux];
                const uint32_t *in = jj_inputs(g, n);
                uint32_t ng = q->kind == JWC_HELPER, nf = 0;
                int callee = q->kind == JWC_REF || q->kind == JWC_LOCAL;

                for (k = (uint32_t)callee; k < n->in[1]; k++) {
                    int fp = JJ_IS_FP(jj_at(g, in[k])->rep) || jj_at(g, in[k])->rep == R_VEC;

                    if (fp && nf < 8)
                        wa_fixed(w, in[k], 1, (int)nf++, f);
                    else if (!fp && ng < JJ_NARG_REGS)
                        wa_fixed(w, in[k], 0, args[ng++], f);
                }
                /* what is called is needed when the arguments are in their places */
                for (k = 0; callee && k < ng; k++)
                    wa_fixed(w, in[0], 0, args[k], -2 * f);
                if (n->rep != R_NONE)
                    wa_fixed(w, c, JJ_IS_FP(n->rep) || n->rep == R_VEC, 0, f);
                break;
            }
#if JJ_X64
            case J_WDIV:
                wa_fixed(w, n->in[0], 0, 0, f);
                wa_fixed(w, c, 0, n->aux & JWD_REM ? 2 : 0, f);
                break;
            case J_ISHL: case J_ISHR: case J_ISAR:
                wa_fixed(w, n->in[1], 0, 1, 2 * f);
                goto same;
            case J_LBIN:
                if (n->aux == JA_SHL || n->aux == JA_SHR || n->aux == JA_SAR)
                    wa_fixed(w, n->in[1], 0, 1, 2 * f);
                goto same;
            same:
#endif
            default:
                /* the result in the register of the first operand */
                if (me != NULL && !(jj_ops[n->op].flags & (OF_POOL | OF_CALL)) && jj_ninputs(n) > 0) {
                    uint32_t v = n->in[n->op == J_LSEL ? 2 : 0];

                    if (v != JN_NONE && wa_value(g, v) && w->root[v] != 0 && n->op != J_WLD && n->op != J_RELOAD)
                        wa_hint(w, c, v, -1, 0.5f * f);
                    if (jj_ninputs(n) == 2 && (n->op == J_IADDW || n->op == J_IAND || n->op == J_IOR || n->op == J_IXOR || n->op == J_IMULW ||
                                               (n->op == J_LBIN && n->aux != JA_SUB && n->aux != JA_SHL && n->aux != JA_SHR && n->aux != JA_SAR && n->aux != JA_ROR)) &&
                        wa_value(g, n->in[1]) && w->root[n->in[1]] != 0)
                        wa_hint(w, c, n->in[1], -1, 0.4f * f);
                }
                break;
            }
        }
    }
}

static int wa_key_order(const void *a, const void *b, void *p)
{
    const WA *w = p;
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;

    return w->c[x].key != w->c[y].key ? (w->c[x].key > w->c[y].key ? -1 : 1) : x < y ? -1 : x > y;
}

/* A sort that needs no global: the sets are small, and mostly in order after the first time. */
static void wa_sort(WA *w, uint32_t *v, uint32_t n)
{
    uint32_t gap, i, k;

    for (gap = n / 2; gap > 0; gap = gap == 2 ? 1 : (uint32_t)(gap / 2.2f))
        for (i = gap; i < n; i++) {
            uint32_t t = v[i];

            for (k = i; k >= gap && wa_key_order(&t, &v[k - gap], w) < 0; k -= gap)
                v[k] = v[k - gap];
            v[k] = t;
        }
}

static int wa_free(const WA *w, int r, const WClass *c)
{
    const uint64_t *m = w->busy[r];
    uint32_t i, a, z;

    if (m == NULL)
        return 1;
    for (i = 0; i < c->n; i++) {
        uint32_t s = c->v[i].s, e = c->v[i].e - 1;
        uint64_t f = ~(uint64_t)0 << (s & 63), l = ~(uint64_t)0 >> (63 - (e & 63));

        a = s / 64;
        z = e / 64;
        if (a == z) {
            if (m[a] & f & l)
                return 0;
            continue;
        }
        if ((m[a] & f) || (m[z] & l))
            return 0;
        for (a++; a < z; a++)
            if (m[a])
                return 0;
    }
    return 1;
}
static int wa_take(JJArena *arena, uint64_t **mp, uint32_t words, const WClass *c)
{
    uint64_t *m = *mp;
    uint32_t i, a, z;

    if (m == NULL && (m = *mp = jj_alloc(arena, words * sizeof(uint64_t))) == NULL)
        return 0;
    for (i = 0; i < c->n; i++) {
        uint32_t s = c->v[i].s, e = c->v[i].e - 1;
        uint64_t f = ~(uint64_t)0 << (s & 63), l = ~(uint64_t)0 >> (63 - (e & 63));

        a = s / 64;
        z = e / 64;
        if (a == z) {
            m[a] |= f & l;
            continue;
        }
        m[a] |= f;
        m[z] |= l;
        for (a++; a < z; a++)
            m[a] = ~(uint64_t)0;
    }
    return 1;
}

/* Registers for the classes from `from` on in the list. */
static int wa_colour(WA *w, uint32_t from)
{
    uint32_t i, k, h;

    if (from >= w->list.n)
        return 1;
    for (i = from; i < w->list.n; i++) {
        WClass *c = &w->c[w->list.v[i]];
        float area = 0;
        uint32_t len = 0;

        c->cross = c->div = 0;
        for (k = 0; k < c->n; k++) {
            c->cross += wa_in(w->calls, &c->v[k]);
            c->div += wa_in(w->divs, &c->v[k]);
            area += wa_in(w->area, &c->v[k]);
            len += c->v[k].e - c->v[k].s;
        }
        /* what it gains, for the room it takes; not quite in proportion, which was measured to be best */
        area = __builtin_sqrtf(area + 0.25f);
        c->key = W_MEM * (c->use + c->def) / (area * __builtin_sqrtf(area));
        c->around = len > w->npos / 3;          /* until it has a register: it lives nearly everywhere */
    }
    wa_sort(w, w->list.v + from, w->list.n - from);
    for (i = from; i < w->list.n; i++) {
        WClass *c = &w->c[w->list.v[i]];
        uint32_t caller = c->fp ? JJ_FPR_CALLER : JJ_GPR_CALLER, callee = c->fp ? JJ_FPR_CALLEE : JJ_GPR_CALLEE, left, *used = c->fp ? &w->usedf : &w->used;
        uint32_t *longs = c->fp ? &w->longsf : &w->longs;
        float cost[32], gain = W_MEM * (c->use + c->def), cross = W_MEM * (c->cross + (c->def < c->cross ? c->def : c->cross));
        int best = -1, longlived = c->around && w->npos > 2 * W_LONG;

        c->around = 0;
        left = caller | callee;
#if !JJ_X64
        if (!c->fp)
            left &= ~(1u << JW_NEAR_REG);
#endif
        /* the last registers of a long function are left to what lives shortly */
        if (longlived && __builtin_popcount(*longs) >= __builtin_popcount(left) - W_LEFT)
            left &= *longs;
        for (h = left; h != 0; h &= h - 1) {
            k = (uint32_t)__builtin_ctz(h);
            cost[k] = (callee >> k & 1) && !c->vec ? 0.01f + (*used >> k & 1 ? 0 : 2 * W_MEM) : cross;
#if JJ_X64
            if (!c->fp && (k == 0 || k == 2))
                cost[k] += 2 * W_MEM * c->div + 0.002f;
            if (!c->fp && k == 1)
                cost[k] += 0.004f;              /* shifts want it */
#endif
        }
        for (h = c->hints; h != 0; h = w->hints.v[h - 1].next) {
            const WHint *q = &w->hints.v[h - 1];
            uint32_t r = q->to != 0 ? w->c[q->to].reg : q->reg;

            if (r != JJ_NOREG && (left >> r & 1))
                cost[r] -= q->w;
        }
        while (left != 0) {
            int r = __builtin_ctz(left);
            uint32_t m;

            for (m = left & (left - 1); m != 0; m &= m - 1)
                if (cost[__builtin_ctz(m)] < cost[r])
                    r = __builtin_ctz(m);
            if (cost[r] >= gain)
                break;
            if (wa_free(w, r + (c->fp ? 32 : 0), c)) {
                best = r;
                break;
            }
            left &= ~(1u << r);
        }
        if (best < 0)
            continue;
        c->reg = (uint8_t)best;
        if (!(callee >> best & 1) || c->vec)
            for (k = 0; k < c->n && !c->around; k++)
                c->around = w->ncalls[(c->v[k].e + 1) / 2] != w->ncalls[(c->v[k].s + 1) / 2];
        if (callee >> best & 1)
            *used |= 1u << best;
        if (longlived)
            *longs |= 1u << best;
        if (!wa_take(w->g->a, &w->busy[best + (c->fp ? 32 : 0)], w->words, c))
            return 0;
    }
    return 1;
}

/* ---- values in memory ---- */

typedef struct WSplit {
    uint32_t epoch, node, first, first_prev, block;     /* since the last call: the register, or the first use while there is only one */
    int first_k;
    uint32_t loop, lnode;                               /* the loop a register was loaded for, and that */
    uint32_t alias;                                     /* stands for the value in memory where its own node has a register for a while */
    uint32_t near;                                      /* uses in its block before the next call */
} WSplit;

/*
 * A value in memory is loaded where it is first needed between two calls, and the uses that follow take the copy, if there are two or more; in a loop
 * without calls the load goes in front of it. A value that is used right after it is made keeps its register so long, and what comes later takes
 * it from memory.
 */
static int wa_split(WA *w)
{
    JGraph *g = w->g;
    uint32_t nn = w->nn, i, c, epoch = 0, made = 0, late;
    WSplit *sp = jj_alloc(g->a, (nn + 1) * sizeof(*sp));
    uint32_t *ends = jj_alloc(g->a, (g->b.n + 1) * sizeof(uint32_t)), *up = jj_alloc(g->a, (g->b.n + nn + 2) * sizeof(uint32_t));

    if (g->a->oom)
        return -1;
#define WA_IN_MEMORY(v) ((v) != JN_NONE && (v) < nn && wa_value(g, v) && w->root[v] != 0 && w->c[wa_root(w, v)].reg == JJ_NOREG)
    /* uses near the place where a value is made */
    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i];
        int k;

        epoch++;
        for (c = g->b.v[b].first; c != JN_NONE; c = jj_at(g, c)->next) {
            const JNode *n = jj_at(g, c);

            for (k = 0; k < jj_ninputs(n) && n->op != J_PHI; k++) {
                uint32_t v = wa_operand(g, c, k, &late);

                if (WA_IN_MEMORY(v) && sp[v].epoch == epoch)
                    sp[v].near++;
            }
            if (jj_ops[n->op].flags & (OF_CALL | OF_JCALL))
                epoch++;
            if (n->op != J_PHI && WA_IN_MEMORY(c))
                sp[c].epoch = epoch;
        }
    }
    for (c = 1; c < nn; c++) {
        sp[c].epoch = 0;
        if (sp[c].near != 0) {
            w->how[c] = WH_LOCAL;
            made++;
        }
    }
    epoch = 0;
    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i], prev = JN_NONE, next, quiet = 0, l;

        epoch++;
        if (g->b.v[b].npreds == 1 && g->b.v[g->pool.v[g->b.v[b].preds]].loop == g->b.v[b].loop)
            up[epoch] = ends[g->pool.v[g->b.v[b].preds]];
        for (l = g->b.v[b].loop; l != 0 && !g->loops.v[l - 1].has_call; l = g->loops.v[l - 1].parent)
            if (g->loops.v[l - 1].latch != JN_NONE)
                quiet = l;
        for (c = g->b.v[b].first; c != JN_NONE; prev = c, c = next) {
            JNode *n = jj_at(g, c);
            int k, nin = jj_ninputs(n);

            next = n->next;
            for (k = 0; k < nin && n->op != J_PHI; k++) {
                uint32_t v = jj_inputs(g, jj_at(g, c))[k], r = JN_NONE, e, d;
                WSplit *s;

                if (!WA_IN_MEMORY(v))
                    continue;
                s = &sp[v];
                if (w->how[v] == WH_LOCAL && s->node == v && s->epoch == epoch)
                    continue;                   /* in the register it was made in */
                if (quiet != 0 && !inside(g, jj_at(g, v)->block, quiet)) {
                    if (s->loop != quiet) {
                        uint32_t pre = g->loops.v[quiet - 1].preheader, p = JN_NONE, q;

                        r = new_reload(g, v);
                        if (r == JN_NONE)
                            return -1;
                        for (q = g->b.v[pre].first; q != g->b.v[pre].last; q = jj_at(g, q)->next)
                            p = q;
                        put_behind(g, pre, p, r);
                        s->loop = quiet;
                        s->lnode = r;
                        made++;
                    }
                    jj_inputs(g, jj_at(g, c))[k] = s->lnode;
                    continue;
                }
                for (e = epoch, d = 0; d < 6 && s->epoch != e && up[e] != 0; d++)
                    e = up[e];
                if (s->epoch == e && s->node != v) {
                    if (s->node == JN_NONE) {
                        if (s->first != c) {
                            r = new_reload(g, v);
                            if (r == JN_NONE)
                                return -1;
                            put_behind(g, s->block, s->first_prev, r);
                            jj_inputs(g, jj_at(g, s->first))[s->first_k] = r;
                            s->node = r;
                            made++;
                        }
                    }
                    if (s->node != JN_NONE) {
                        jj_inputs(g, jj_at(g, c))[k] = s->node;
                        continue;
                    }
                } else {
                    s->epoch = epoch;
                    s->block = b;
                    s->node = JN_NONE;
                    s->first = c;
                    s->first_prev = prev;
                    s->first_k = k;
                }
                if (w->how[v] == WH_LOCAL) {
                    if (s->alias == 0) {
                        s->alias = new_reload(g, v);
                        if (s->alias == JN_NONE)
                            return -1;
                        jj_at(g, s->alias)->aux = 1;
                        made++;
                    }
                    jj_inputs(g, jj_at(g, c))[k] = s->alias;
                }
            }
            if (jj_ops[jj_at(g, c)->op].flags & (OF_CALL | OF_JCALL))
                epoch++;
            if (c < nn && w->how[c] == WH_LOCAL) {
                sp[c].epoch = epoch;
                sp[c].node = c;
            }
        }
        ends[b] = epoch;
    }
    /* PHIs take it from memory: most are in the same place */
    for (i = 0; i < g->order.n; i++) {
        uint32_t k;

        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next)
            for (k = 0; k < jj_at(g, c)->in[1]; k++) {
                uint32_t v = g->pool.v[jj_at(g, c)->in[0] + k];

                if (!WA_IN_MEMORY(v) || w->how[v] != WH_LOCAL)
                    continue;
                if (sp[v].alias == 0) {
                    sp[v].alias = new_reload(g, v);
                    if (sp[v].alias == JN_NONE)
                        return -1;
                    jj_at(g, sp[v].alias)->aux = 1;
                    made++;
                }
                g->pool.v[jj_at(g, c)->in[0] + k] = sp[v].alias;
            }
    }
    /* a load must not take it from the register it had at first */
    for (i = g->n.n, c = nn; c < i; c++) {
        uint32_t v = jj_at(g, c)->in[0];

        if (jj_at(g, c)->aux != 0 || w->how[v] != WH_LOCAL)
            continue;
        if (sp[v].alias == 0) {
            sp[v].alias = new_reload(g, v);
            if (sp[v].alias == JN_NONE)
                return -1;
            jj_at(g, sp[v].alias)->aux = 1;
        }
        jj_at(g, c)->in[0] = sp[v].alias;
    }
    /* behind the value itself, or behind the last parameter */
    for (c = 1; c < nn; c++)
        if (sp[c].alias != 0) {
            uint32_t p = c;

            while (jj_at(g, p)->op == J_LPARAM && jj_at(g, jj_at(g, p)->next)->op == J_LPARAM)
                p = jj_at(g, p)->next;
            put_behind(g, jj_at(g, c)->block, p, sp[c].alias);
        }
#undef WA_IN_MEMORY
    return made != 0;
}

/* The ranges found so far, after nodes were added and all were numbered again. */
static void wa_renumber(WA *w, const uint32_t *oldpos, const uint32_t *oldstart, uint32_t oldn, uint32_t oldnpos)
{
    JGraph *g = w->g;
    uint32_t *to = jj_alloc(g->a, (oldnpos + 4) * sizeof(uint32_t)), i, c, k;

    if (to == NULL)
        return;
    to[oldnpos] = w->npos;
    for (c = 1; c < oldn; c++)
        if (oldpos[c] != 0) {
            to[oldpos[c]] = w->al->pos[c];
            to[oldpos[c] + 1] = w->al->pos[c] + 1;
        }
    for (i = 0; i < g->order.n; i++)            /* a range that starts or ends at the edge of a block goes to the edge */
        to[oldstart[g->order.v[i]]] = w->al->block_pos[g->order.v[i]];
    for (i = 0; i < w->list.n; i++) {
        WClass *x = &w->c[w->list.v[i]];

        for (k = 0; k < x->n; k++) {
            x->v[k].s = to[x->v[k].s];
            x->v[k].e = to[x->v[k].e];
        }
    }
}

/* ---- the result ---- */

static int wa_slots(WA *w)
{
    JGraph *g = w->g;
    JJ_VEC(uint64_t *) rows = { 0 };
    uint64_t *first = w->busy[0];
    uint32_t i, k;

    for (i = 0; i < w->list.n; i++) {
        WClass *c = &w->c[w->list.v[i]];
        WClass t;

        if (c->reg != JJ_NOREG && !c->around)
            continue;
        t = *c;
        if (jj_at(g, w->list.v[i])->op == J_RELOAD)
            continue;                           /* in the place of the value, or needs none */
        for (k = 0;; k++) {
            while (rows.n <= k + c->vec)
                if (!jj_push(g->a, &rows, NULL))
                    return 0;
            w->busy[0] = rows.v[k];
            if (!wa_free(w, 0, &t))
                continue;
            w->busy[0] = rows.v[k + c->vec];
            if (wa_free(w, 0, &t))
                break;
        }
        if (!wa_take(g->a, &rows.v[k], w->words, &t) || (c->vec && !wa_take(g->a, &rows.v[k + 1], w->words, &t)))
            return 0;
        c->slot = (int32_t)k;
        c->slot_live = c->reg == JJ_NOREG || c->def <= c->cross;
    }
    w->busy[0] = first;
    w->al->nslots = rows.n;
    return 1;
}

/* What is stored in front of each call and loaded behind it, and what a division has to put back. */
static int wa_around(WA *w)
{
    JGraph *g = w->g;
    JAlloc *al = w->al;
    uint32_t *cls = jj_alloc(g->a, (w->list.n + 1) * sizeof(uint32_t)), *cur = jj_alloc(g->a, (w->list.n + 1) * sizeof(uint32_t)), n = 0, i, j, c, late;
    uint32_t *wait = jj_alloc(g->a, (w->nn + 1) * sizeof(uint32_t)), *valid = jj_alloc(g->a, (w->nn + 1) * sizeof(uint32_t));

    al->around_at = jj_alloc(g->a, (w->nn + 1) * sizeof(uint32_t));
    if (g->a->oom)
        return 0;
    for (i = 0; i < w->list.n; i++)
        if (w->c[w->list.v[i]].reg != JJ_NOREG)
            cls[n++] = w->list.v[i];
    /* those with a register calls lose come first */
    for (i = j = 0; i < n; i++)
        if (w->c[cls[i]].around) {
            uint32_t t = cls[j];

            cls[j++] = cls[i];
            cls[i] = t;
        }
    n = j;
    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i];

        for (c = g->b.v[b].first; c != JN_NONE; c = jj_at(g, c)->next) {
            const JNode *x = jj_at(g, c);
            uint32_t k, v, p = al->pos[c];

            for (k = 0; k < (uint32_t)wa_operands(g, c) && n != 0; k++) {
                v = wa_operand(g, c, (int)k, &late);
                if (v != JN_NONE && wa_value(g, v) && (v = wa_root(w, v)) != 0 && wait[v] != 0) {
                    al->around.v[wait[v] - 1].load = 1;
                    wait[v] = 0;
                }
            }
            if (x->op == J_WCALL && n != 0) {
                al->around_at[c] = al->around.n + 1;
                for (j = 0; j < n; j++) {
                    WClass *q = &w->c[cls[j]];
                    JAround a;

                    while (cur[j] < q->n && q->v[cur[j]].e <= p)
                        cur[j]++;
                    if (cur[j] == q->n || q->v[cur[j]].s > p)
                        continue;
                    a.reg = q->reg;
                    a.fp = q->fp;
                    a.vec = q->vec;
                    a.slot = q->slot;
                    a.store = !q->slot_live && valid[cls[j]] != b + 1;
                    a.load = 0;
                    a.end = 0;
                    if (!jj_push(g->a, &al->around, a))
                        return 0;
                    wait[cls[j]] = al->around.n;
                    valid[cls[j]] = b + 1;
                }
                if (al->around.n + 1 == al->around_at[c])
                    al->around_at[c] = 0;
                else
                    al->around.v[al->around.n - 1].end = 1;
            } else if (x->op == J_WDIV) {
                JAround a = { 0 };

#if JJ_X64
                for (k = 0; k < 3; k += 2)
                    if (w->busy[k] != NULL && (w->busy[k][p / 64] >> (p & 63) & 1) && (w->busy[k][(p + 2) / 64] >> ((p + 2) & 63) & 1))
                        a.slot |= 1 << k;
#endif
                a.end = 1;
                if (!jj_push(g->a, &al->around, a))
                    return 0;
                al->around_at[c] = al->around.n;
            }
            if (wa_value(g, c) && w->root[c] != 0)
                valid[wa_root(w, c)] = 0;
        }
        for (j = 0; j < n; j++)
            if (wait[cls[j]] != 0) {
                al->around.v[wait[cls[j]] - 1].load = 1;
                wait[cls[j]] = 0;
            }
    }
    return 1;
}

static int wa_export(WA *w)
{
    JGraph *g = w->g;
    JAlloc *al = w->al;
    uint32_t i, c;

    al->loc = jj_alloc(g->a, (w->nn + 1) * sizeof(JLoc));
    if (al->loc == NULL)
        return 0;
    for (c = 0; c < w->nn; c++) {
        al->loc[c].reg = JJ_NOREG;
        al->loc[c].slot = -1;
    }
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            const JNode *n = jj_at(g, c);
            JLoc *l = &al->loc[c];
            const WClass *q;

            l->start = l->end = al->pos[c];
            if (!wa_value(g, c) || w->root[c] == 0)
                continue;
            q = &w->c[wa_root(w, c)];
            l->end = q->v[q->n - 1].e > l->start ? q->v[q->n - 1].e : l->start + 1;
            l->fp = q->fp;
            l->reg = q->reg;
            l->slot = q->slot;
            l->slot_live = q->slot_live;
            if (w->how[c] == WH_LOCAL)
                l->reg = (uint8_t)w->localend[c];
            else if (n->op == J_RELOAD && q->reg == JJ_NOREG) {
                uint32_t v = n->in[0];

                if (jj_at(g, v)->op == J_RELOAD)
                    v = jj_at(g, v)->in[0];
                l->slot = w->c[wa_root(w, v)].slot;
            }
            if (!jj_push(g->a, &al->live, c))
                return 0;
        }
    return 1;
}

#ifdef WA_CHECK
#include <stdio.h>
/* Follows what each place holds along every way through the function, and compares that with what each node reads. For debugging. */
typedef struct CkState { uint32_t at[64], *slot; uint8_t seen; } CkState;
static int wa_is(WA *w, const CkState *s, uint32_t v, uint32_t held)
{
    (void)s;
    if (held == v)
        return 1;
    /* a copy is as good as the value */
    while (held != 0 && jj_at(w->g, held)->op == J_RELOAD)
        held = jj_at(w->g, held)->in[0];
    while (jj_at(w->g, v)->op == J_RELOAD)
        v = jj_at(w->g, v)->in[0];
    return held == v;
}
static void wa_read(WA *w, const CkState *s, uint32_t c, uint32_t v)
{
    const JLoc *l = &w->al->loc[v];
    uint32_t held;

    if (v == JN_NONE || !wa_value(w->g, v))
        return;
    held = l->reg != JJ_NOREG ? s->at[l->reg + (l->fp ? 32 : 0)] : l->slot >= 0 ? s->slot[l->slot] : 0;
    if (!wa_is(w, s, v, held)) {
        fprintf(stderr, "node %u (%d, block %u) reads value %u (%d) from %s %d, which holds %u (%d)\n", c, jj_at(w->g, c)->op, jj_at(w->g, c)->block, v, jj_at(w->g, v)->op,
                l->reg != JJ_NOREG ? "register" : "slot", l->reg != JJ_NOREG ? l->reg + (l->fp ? 32 : 0) : l->slot, held, jj_at(w->g, held)->op);
        abort();
    }
}
static void wa_write(WA *w, CkState *s, uint32_t v)
{
    const JLoc *l = &w->al->loc[v];

    if (l->reg != JJ_NOREG)
        s->at[l->reg + (l->fp ? 32 : 0)] = v;
    if (l->slot_live && l->slot >= 0)
        s->slot[l->slot] = v;
}
static void wa_check(WA *w)
{
    JGraph *g = w->g;
    CkState *st = jj_alloc(g->a, (g->b.n + 1) * sizeof(CkState)), t;
    uint32_t i, k, c, late, j, ns = w->al->nslots + 1;
    int again;

    for (i = 0; i < g->b.n; i++)
        st[i].slot = jj_alloc(g->a, ns * sizeof(uint32_t));
    t.slot = jj_alloc(g->a, ns * sizeof(uint32_t));
    if (g->a->oom)
        return;
    /* first round: where the ways into a block differ, a place holds nothing known; until nothing changes. Then the reads are looked at. */
    for (again = 2;; again--) {
        int changed = 0, last = again == 0;       /* see the end of the loop */

        st[g->order.v[0]].seen = 1;
        for (i = 0; i < g->order.n; i++) {
            uint32_t b = g->order.v[i];
            const JBlock *bl = &g->b.v[b];
            const JNode *q = jj_at(g, bl->last);
            uint32_t n = q->op == J_WTABLE ? q->type : 2, *keep = t.slot;
            const uint32_t *to = q->op == J_WTABLE ? &g->pool.v[q->aux] : bl->succ;

            if (!st[b].seen)
                continue;
            t = st[b];
            t.slot = keep;
            memcpy(t.slot, st[b].slot, ns * sizeof(uint32_t));
            for (c = bl->first; c != JN_NONE; c = jj_at(g, c)->next) {
                const JNode *x = jj_at(g, c);

                if (x->op == J_PHI)
                    continue;
                if (x->op == J_RELOAD && w->al->loc[c].reg == JJ_NOREG)
                    continue;
                for (k = 0; last && k < (uint32_t)wa_operands(g, c); k++)
                    wa_read(w, &t, c, wa_operand(g, c, (int)k, &late));
                if (x->op == J_WCALL) {
                    uint32_t a;

                    for (a = w->al->around_at[c]; a != 0; a = w->al->around.v[a - 1].end ? 0 : a + 1)
                        if (w->al->around.v[a - 1].store)
                            t.slot[w->al->around.v[a - 1].slot] = t.at[w->al->around.v[a - 1].reg + (w->al->around.v[a - 1].fp ? 32 : 0)];
                    for (k = 0; k < 32; k++) {
                        if (!(JJ_GPR_CALLEE >> k & 1))
                            t.at[k] = 0;
                        if (!(JJ_FPR_CALLEE >> k & 1))
                            t.at[k + 32] = 0;
                    }
                    wa_write(w, &t, c);
                    for (a = w->al->around_at[c]; a != 0; a = w->al->around.v[a - 1].end ? 0 : a + 1)
                        if (w->al->around.v[a - 1].load)
                            t.at[w->al->around.v[a - 1].reg + (w->al->around.v[a - 1].fp ? 32 : 0)] = t.slot[w->al->around.v[a - 1].slot];
                    continue;
                }
                if (x->op == J_LPARAM || wa_value(g, c))
                    wa_write(w, &t, c);
            }
            for (j = 0; j < n; j++) {
                CkState *o, u;
                uint32_t p;

                if (to[j] == JN_NONE)
                    continue;
                o = &st[to[j]];
                u = t;
                u.slot = jj_alloc(g->a, ns * sizeof(uint32_t));
                if (u.slot == NULL)
                    return;
                memcpy(u.slot, t.slot, ns * sizeof(uint32_t));
                for (p = 0; p < g->b.v[to[j]].npreds && g->pool.v[g->b.v[to[j]].preds + p] != b; p++)
                    ;
                for (c = g->b.v[to[j]].first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next)
                    if (last && (w->al->loc[c].reg != JJ_NOREG || w->al->loc[c].slot >= 0))
                        wa_read(w, &t, c, g->pool.v[jj_at(g, c)->in[0] + p]);
                for (c = g->b.v[to[j]].first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
                    const JLoc *l = &w->al->loc[c];

                    if (l->reg != JJ_NOREG)
                        u.at[l->reg + (l->fp ? 32 : 0)] = c;
                    if (l->slot >= 0 && (l->slot_live || l->reg == JJ_NOREG))
                        u.slot[l->slot] = c;
                }
                if (!o->seen) {
                    uint32_t *sl = o->slot;

                    *o = u;
                    o->slot = sl;
                    memcpy(sl, u.slot, ns * sizeof(uint32_t));
                    o->seen = 1;
                    changed = 1;
                    continue;
                }
                for (k = 0; k < 64; k++)
                    if (o->at[k] != 0 && o->at[k] != u.at[k])
                        o->at[k] = 0, changed = 1;
                for (k = 0; k < ns; k++)
                    if (o->slot[k] != 0 && o->slot[k] != u.slot[k])
                        o->slot[k] = 0, changed = 1;
            }
        }
        if (last)
            break;
        again = changed ? 3 : 1;
    }
}
#endif

static int wa_allocate(JGraph *g, JAlloc *al)
{
    WA *w = jj_alloc(g->a, sizeof(*w));
    uint32_t i, c, first, *oldpos, *oldstart, oldnpos;
    int made = 0;

    if (w == NULL)
        return 0;
    w->g = g;
    w->al = al;
    w->nn = g->n.n;
    w->freq = jj_alloc(g->a, (g->b.n + 1) * sizeof(float));
    al->pos = jj_alloc(g->a, (w->nn + 1) * sizeof(uint32_t));
    al->block_pos = jj_alloc(g->a, (g->b.n + 1) * sizeof(uint32_t));
    w->root = jj_alloc(g->a, (w->nn + 1) * sizeof(uint32_t));
    w->c = jj_alloc(g->a, (w->nn + 1) * sizeof(WClass));
    w->head = jj_alloc(g->a, (w->nn + 1) * sizeof(uint32_t));
    w->how = jj_alloc(g->a, w->nn + 1);
    if (g->a->oom)
        return 0;
    wa_frequencies(w);
    if (g->a->oom || !wa_number(w) || !wa_ranges(w, 1) || !wa_classes(w))
        return 0;
    wa_weigh(w);
    for (c = 1; c < w->nn; c++)
        if (w->root[c] == c && !jj_push(g->a, &w->list, c))
            return 0;
    if (g->a->oom || !wa_colour(w, 0))
        return 0;
    for (i = 0; i < w->list.n && !made; i++)
        made = w->c[w->list.v[i]].reg == JJ_NOREG;
    if (made && (made = wa_split(w)) < 0)
        return 0;
    if (made) {
        /* the added nodes, and values with a register for a while, are classes of their own */
        uint32_t old = w->nn, extra = 0, *local, *root;
        WClass *cl;
        uint8_t *how;

        first = old;
        for (c = 1; c < old; c++)
            extra += w->how[c] == WH_LOCAL;
        w->nn = g->n.n;
        oldpos = al->pos;
        oldstart = al->block_pos;
        oldnpos = w->npos;
        al->pos = jj_alloc(g->a, (w->nn + 1) * sizeof(uint32_t));
        al->block_pos = jj_alloc(g->a, (g->b.n + 1) * sizeof(uint32_t));
        root = jj_alloc(g->a, (w->nn + extra + 1) * sizeof(uint32_t));
        cl = jj_alloc(g->a, (w->nn + extra + 1) * sizeof(WClass));
        how = jj_alloc(g->a, w->nn + extra + 1);
        w->head = jj_alloc(g->a, (w->nn + extra + 1) * sizeof(uint32_t));
        local = jj_alloc(g->a, (w->nn + 1) * sizeof(uint32_t));
        if (g->a->oom)
            return 0;
        memcpy(root, w->root, old * sizeof(uint32_t));
        memcpy(cl, w->c, old * sizeof(WClass));
        memcpy(how, w->how, old);
        w->root = root;
        w->c = cl;
        w->how = how;
        w->localend = local;
        if (!wa_number(w))
            return 0;
        wa_renumber(w, oldpos, oldstart, old, oldnpos);
        w->segs.n = 0;
        if (g->a->oom || !wa_ranges(w, first))
            return 0;
        for (i = 0; i < w->list.n; i++) {
            WClass *q = &w->c[w->list.v[i]];

            q->hints = 0;
            if (q->reg != JJ_NOREG && !wa_take(g->a, &w->busy[q->reg + (q->fp ? 32 : 0)], w->words, q))
                return 0;
        }
        /* each value that is kept for a while is followed to its last use in the block */
        i = w->list.n;
        {
            uint32_t x = w->nn, *id = jj_alloc(g->a, (w->nn + 1) * sizeof(uint32_t)), b, k, late;

            if (id == NULL)
                return 0;
            for (c = 1; c < old; c++)
                if (how[c] == WH_LOCAL)
                    id[c] = x++;
            for (b = 0; b < g->order.n; b++)
                for (c = g->b.v[g->order.v[b]].first; c != JN_NONE; c = jj_at(g, c)->next) {
                    const JNode *n = jj_at(g, c);
                    float f = w->freq[g->order.v[b]];

                    for (k = 0; k < (uint32_t)wa_operands(g, c); k++) {
                        uint32_t v = wa_operand(g, c, (int)k, &late);

                        if (v == JN_NONE || !wa_value(g, v) || n->op == J_RELOAD)
                            continue;
                        if (v < old && id[v] != 0) {
                            local[v] = al->pos[c] + late > local[v] ? al->pos[c] + late : local[v];
                            w->c[id[v]].use += f;
                        } else if (v >= old) {
                            w->c[v].use += f;
                        }
                    }
                    if (c >= old && n->aux == 0)
                        w->c[c].def -= f;       /* loading it is what it costs */
                    if (n->op != J_PHI)
                        for (k = 0; k < 2 && wa_value(g, c) && !(jj_ops[n->op].flags & (OF_POOL | OF_CALL)) && k < (uint32_t)jj_ninputs(n) && k == 0; k++) {
                            uint32_t v = n->in[n->op == J_LSEL ? 2 : 0], to = c < old && id[c] != 0 ? id[c] : c;

                            if (v == JN_NONE || !wa_value(g, v))
                                continue;
                            v = v < old && id[v] != 0 ? id[v] : v;
                            if ((v >= old || to >= old) && n->op != J_RELOAD && n->op != J_WLD) {
                                /* the class of a new one is itself */
                                uint32_t rv = v >= old ? v : wa_root(w, v), rt = to >= old ? to : wa_root(w, to);
                                WHint h;

                                if (rv == 0 || rt == 0)
                                    continue;
                                h.reg = JJ_NOREG;
                                h.w = 0.5f * f;
                                h.to = rt;
                                h.next = w->c[rv].hints;
                                if (jj_push(g->a, &w->hints, h))
                                    w->c[rv].hints = w->hints.n;
                                h.to = rv;
                                h.next = w->c[rt].hints;
                                if (jj_push(g->a, &w->hints, h))
                                    w->c[rt].hints = w->hints.n;
                            }
                        }
                }
            for (c = 1; c < w->nn; c++) {
                uint32_t me = c;
                WClass *q;

                if (c < old) {
                    if (how[c] != WH_LOCAL)
                        continue;
                    me = id[c];
                    if (local[c] > al->pos[c] + 1) {
                        SegL s;

                        s.s = jj_at(g, c)->op == J_LPARAM ? al->block_pos[jj_at(g, c)->block] : al->pos[c] + 1;
                        s.e = local[c];
                        s.next = 0;
                        if (!jj_push(g->a, &w->segs, s))
                            return 0;
                        w->head[me] = w->segs.n;
                    }
                } else if (al->pos[c] == 0) {
                    continue;
                }
                q = &w->c[me];
                {
                    float use = q->use, def = q->def;
                    uint32_t hints = q->hints, r = w->head[me], m = 0, t;

                    q->reg = JJ_NOREG;
                    q->slot = -1;
                    q->vec = jj_at(g, c)->rep == R_VEC;
                    q->fp = JJ_IS_FP(jj_at(g, c)->rep) || q->vec;
                    for (t = r; t != 0; t = w->segs.v[t - 1].next)
                        m++;
                    if (m == 0)
                        continue;
                    q->v = jj_alloc_raw(g->a, m * sizeof(Seg));
                    if (q->v == NULL)
                        return 0;
                    q->n = q->cap = m;
                    for (t = r, m = 0; t != 0; t = w->segs.v[t - 1].next, m++) {
                        q->v[m].s = w->segs.v[t - 1].s;
                        q->v[m].e = w->segs.v[t - 1].e;
                    }
                    q->use = use;
                    q->def = def;
                    q->hints = hints;
                    root[me] = me;
                }
                if (c >= old && jj_at(g, c)->aux != 0)
                    continue;                   /* stands for the value in memory */
                if (!jj_push(g->a, &w->list, me))
                    return 0;
            }
            if (!wa_colour(w, i))
                return 0;
            for (c = 1; c < old; c++)
                local[c] = how[c] == WH_LOCAL ? w->c[id[c]].reg : JJ_NOREG;
        }
        /* those of values are only ranges: the class of the value has the slot */
        c = w->list.n;
        w->list.n = i;
        for (; i < c; i++)
            if (w->list.v[i] < w->nn)
                w->list.v[w->list.n++] = w->list.v[i];
    }
    if (!wa_slots(w) || !wa_around(w) || !wa_export(w))
        return 0;
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            const JNode *n = jj_at(g, c);
            uint32_t k = n->op == J_WCALL || n->op == J_WTAIL ? ((g->wcalls.v[n->aux].nstack + 1) & ~1u) + (n->op == J_WTAIL ? 2 : 0) : 0;

            /* the callee takes off an even number, and may write to all of them. In front of the arguments of a tail call: what the caller's frame
               and the return address are moved in */
            if (k > al->out_words)
                al->out_words = k;
        }
#ifdef WA_CHECK
    wa_check(w);
#endif
    return !g->a->oom;
}
