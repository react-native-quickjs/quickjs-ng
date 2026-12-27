/*
 * WebAssembly: what is done with the graph of a function between the builder and the register allocator.
 *
 * PHIs that join nothing are taken out; memory checks of addresses a loop does not change go in front of it; then equal values are looked for
 * once more, which many only turn out to be now; and what nobody needs is dropped. The rest is what the allocator and the lowering want to know:
 * the predecessors of every block, uses, and where loops start and end.
 */
#include "quickjs-wasm-int.h"

#if QJS_WASM

#define OHASH 4096

typedef struct O {
    JGraph *g;
    uint32_t *with;                 /* per node: what stands for it */
    uint32_t tab[OHASH];
} O;

static uint32_t find(O *o, uint32_t n)
{
    while (n != JN_NONE && o->with[n] != n) {
        o->with[n] = o->with[o->with[n]];
        n = o->with[n];
    }
    return n;
}

static int same_phis(O *o)
{
    JGraph *g = o->g;
    int turn, changed = 1;
    uint32_t i, c, k;

    /* each turn finds at least the PHIs that only wait for those of the one before; what is left after a few is still right */
    for (turn = 0; turn < 12 && changed; turn++) {
        changed = 0;
        for (i = 0; i < g->order.n; i++)
            for (c = g->b.v[g->order.v[i]].first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
                JNode *n = jj_at(g, c);
                uint32_t v = JN_NONE;

                if (o->with[c] != c)
                    continue;
                for (k = 0; k < n->in[1]; k++) {
                    uint32_t x = find(o, g->pool.v[n->in[0] + k]);

                    if (x == c || x == v)
                        continue;
                    if (v != JN_NONE)
                        break;
                    v = x;
                }
                if (k == n->in[1] && v != JN_NONE) {
                    o->with[c] = v;
                    changed = 1;
                }
            }
    }
    return 1;
}

static void new_inputs(O *o, uint32_t c)
{
    JNode *n = jj_at(o->g, c);
    uint32_t *in = jj_inputs(o->g, n);
    int k, nin = jj_ninputs(n);

    for (k = 0; k < nin; k++)
        in[k] = find(o, in[k]);
}

static int in_loop(JGraph *g, uint32_t b, uint32_t loop)
{
    uint32_t l;

    for (l = g->b.v[b].loop; l != 0; l = g->loops.v[l - 1].parent)
        if (l == loop)
            return 1;
    return 0;
}

/*
 * A check in the first block of a loop, before anything that can be seen from outside, is made whenever the loop is entered. If its address
 * comes from outside it holds on every turn when it holds on the first one, as a memory never gets smaller.
 */
static void hoist_checks(O *o)
{
    JGraph *g = o->g;
    uint32_t i, c, prev, next;

    for (i = g->loops.n; i-- > 0;) {        /* inner loops first: a check may go on from there */
        JLoop *lp = &g->loops.v[i];
        JBlock *h = &g->b.v[lp->header], *p = &g->b.v[lp->preheader];

        if (lp->latch == JN_NONE)
            continue;
        for (c = h->first, prev = JN_NONE; c != JN_NONE; c = next) {
            JNode *n = jj_at(g, c);
            uint32_t a, q;

            next = n->next;
            if (n->op != J_WBOUND) {
                if ((jj_ops[n->op].wr != 0 && n->op != J_WPOLL && n->op != J_WTICK) || (jj_ops[n->op].flags & OF_TERM))
                    break;
                prev = c;
                continue;
            }
            a = find(o, n->in[0]);
            if (a != JN_NONE && !jj_is_const(jj_at(g, a)) && in_loop(g, jj_at(g, a)->block, i + 1)) {
                prev = c;                   /* checks may change places: which one fails cannot be told */
                continue;
            }
            jj_at(g, prev)->next = next;    /* the poll is always before it */
            for (q = p->first; q != p->last && jj_at(g, q)->next != p->last; q = jj_at(g, q)->next)
                ;
            n->block = (uint16_t)lp->preheader;
            n->next = p->last;
            if (q == p->last)
                p->first = c;
            else
                jj_at(g, q)->next = c;
        }
    }
}

/* Does block `a` lie on every way to `b`? No is always a safe answer. */
static int before(JGraph *g, uint32_t a, uint32_t b)
{
    int k;

    for (k = 0; k < 64 && b != JN_NONE && b >= a; k++) {
        if (a == b)
            return 1;
        b = g->b.v[b].idom;
    }
    return 0;
}

static void equal_values(O *o)
{
    JGraph *g = o->g;
    uint32_t i, c, prev, next, h, e;
    int k;

    memset(o->tab, 0xff, sizeof(o->tab));
    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i];

        for (c = g->b.v[b].first, prev = JN_NONE; c != JN_NONE; c = next) {
            JNode *n = jj_at(g, c);
            int bound = n->op == J_WBOUND;

            next = n->next;
            if (n->op == J_PHI) {
                prev = c;
                continue;
            }
            new_inputs(o, c);
            /* a comparison stands where the branch or the choice is that it belongs to */
            if (!bound && ((!(jj_ops[n->op].flags & OF_PURE) && !(n->op == J_WIL && (n->type & JWM_FIXED))) || n->op == J_ICMP || n->op == J_LCMP ||
                           n->op == J_FCMP || n->op == J_LSEL)) {
                prev = c;
                continue;
            }
            h = (n->op * 0x9e3779b1u ^ n->in[0] * 0x85ebca6bu ^ n->in[1] * 0xc2b2ae35u ^ (bound ? 0 : n->aux * 0x27d4eb2fu));
            h = (h ^ h >> 15) % OHASH;
            for (e = o->tab[h], k = 0; e != JN_NONE && k < 12; e = jj_at(g, e)->snap, k++) {
                const JNode *m = jj_at(g, e);

                if (m->op == n->op && m->rep == n->rep && m->type == n->type && m->in[0] == n->in[0] && m->in[1] == n->in[1] && m->in[2] == n->in[2] &&
                    (bound ? m->aux >= n->aux : m->aux == n->aux) && before(g, m->block, b))
                    break;
            }
            if (e != JN_NONE && k < 12 && prev != JN_NONE && c != g->b.v[b].last) {
                o->with[c] = e;
                jj_at(g, prev)->next = next;
                continue;
            }
            n->snap = o->tab[h];
            o->tab[h] = c;
            prev = c;
        }
    }
}

/* Mark what is needed, drop the rest, and count uses. */
static int sweep(O *o)
{
    JGraph *g = o->g;
    uint32_t nn = g->n.n, i, c, prev, next, top = 0, *todo = jj_alloc_raw(g->a, (nn + 1) * sizeof(uint32_t));
    uint8_t *need = jj_alloc(g->a, nn + 1);
    int k, nin;

    /* the allocator makes some more nodes */
    g->max_nodes = nn + nn / 2 + 64;
    g->uses = jj_alloc(g->a, (g->max_nodes + 1) * sizeof(uint32_t));
    if (g->a->oom)
        return 0;
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            const JJOpInfo *oi = &jj_ops[jj_at(g, c)->op];

            jj_at(g, c)->snap = JN_NONE;
            if ((oi->wr & E_KEEP) || (oi->flags & (OF_TERM | OF_CALL)) || (jj_at(g, c)->op == J_WLD && (jj_at(g, c)->type & JWM_TRAPS))) {
                need[c] = 1;
                todo[top++] = c;
            }
        }
    while (top > 0) {
        JNode *n;
        uint32_t *in;

        c = todo[--top];
        new_inputs(o, c);
        n = jj_at(g, c);
        in = jj_inputs(g, n);
        nin = jj_ninputs(n);
        for (k = 0; k < nin; k++) {
            g->uses[in[k]]++;
            if (!need[in[k]]) {
                need[in[k]] = 1;
                jj_at(g, in[k])->snap = JN_NONE;
                todo[top++] = in[k];
            }
        }
    }
    for (i = 0; i < g->order.n; i++) {
        JBlock *b = &g->b.v[g->order.v[i]];

        for (c = b->first, prev = JN_NONE; c != JN_NONE; c = next) {
            next = jj_at(g, c)->next;
            if (need[c]) {
                prev = c;
            } else if (prev == JN_NONE) {
                b->first = next;
            } else {
                jj_at(g, prev)->next = next;
            }
        }
    }
    return 1;
}

#if JJ_X64
/* A number that is read, changed and written back to where it was is changed in memory. */
static void change_in_place(JGraph *g, JNode *s, const uint32_t *at, uint32_t last)
{
    int kind = s->type & 0xff, op = -1;
    uint32_t v = s->in[1], w;
    JNode *n = jj_at(g, v), *m = NULL;

    if ((kind != JWM_32 && kind != JWM_64) || jj_is_const(n) || g->uses[v] != 1 || n->block != s->block)
        return;
    if (n->op == J_WIM) {
        op = n->type & 15;
        if (op == JA_MUL || op == JA_SUB || (n->type >> 4 & 1) != (kind == JWM_64) || at[v] <= last || n->in[1] != s->in[0] || n->in[2] != s->in[2] || n->aux != s->aux || JWM_SCALE(n->type) != JWM_SCALE(s->type))
            return;
        w = n->in[0];
    } else {
        switch (n->op) {
        case J_IADDW: op = JA_ADD; break;
        case J_ISUBW: op = JA_SUB; break;
        case J_IAND: op = JA_AND; break;
        case J_IOR: op = JA_OR; break;
        case J_IXOR: op = JA_XOR; break;
        case J_LBIN: op = (int)n->aux; break;
        default: return;
        }
        if ((n->op == J_LBIN) != (kind == JWM_64) || (op != JA_ADD && op != JA_SUB && op != JA_AND && op != JA_OR && op != JA_XOR))
            return;
        w = n->in[1];
        m = jj_at(g, n->in[0]);
        if (w == n->in[0] || m->op != J_WLD || (m->type & 0xff) != kind || g->uses[n->in[0]] != 1 || m->block != s->block || at[n->in[0]] <= last ||
            m->in[0] != s->in[0] || m->in[1] != s->in[2] || m->aux != s->aux || JWM_SCALE(m->type) != JWM_SCALE(s->type) || (jj_is_const(jj_at(g, w)) && jj_at(g, w)->op != J_CONST_I32))
            return;
        g->uses[n->in[0]] = 0;
        m->op = J_NOP;
        m->rep = R_NONE;
        m->in[0] = m->in[1] = m->in[2] = JN_NONE;
    }
    g->uses[v] = 0;
    n->op = J_NOP;
    n->rep = R_NONE;
    n->in[0] = n->in[1] = n->in[2] = JN_NONE;
    s->op = J_WRM;
    s->type = (uint16_t)(op | (kind == JWM_64 ? 16 : 0) | (s->type & 0xc00));
    s->in[1] = w;
}

/*
 * A value read for one operation only is read by that operation, if nothing between the two can be seen from outside: no write, no call and no
 * other kind of trap.
 */
static int read_in_place(JGraph *g)
{
    uint32_t i, c, last, *at = jj_alloc_raw(g->a, (g->n.n + 1) * sizeof(uint32_t)), now = 0;

    if (at == NULL)
        return 0;
    for (i = 0; i < g->order.n; i++) {
        last = ++now;
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c), *m;
            int op = -1, k, kind = -1;

            at[c] = ++now;
            if (n->op == J_WLD)
                continue;
            if (n->op == J_WST)
                change_in_place(g, n, at, last);
            if (jj_ops[n->op].wr != 0 || (jj_ops[n->op].flags & (OF_CALL | OF_CHECK))) {
                last = now;
                continue;
            }
            switch (n->op) {
            case J_WBI:
                if (n->aux <= JWB_DIV)
                    op = (int)n->aux, kind = n->rep == R_F32 ? JWM_F32 : JWM_F64;
                break;
            case J_IADDW: op = JA_ADD; break;
            case J_ISUBW: op = JA_SUB; break;
            case J_IMULW: op = JA_MUL; break;
            case J_IAND: op = JA_AND; break;
            case J_IOR: op = JA_OR; break;
            case J_IXOR: op = JA_XOR; break;
            case J_LBIN:
                if (n->aux == JA_ADD || n->aux == JA_SUB || n->aux == JA_MUL || n->aux == JA_AND || n->aux == JA_OR || n->aux == JA_XOR)
                    op = (int)n->aux, kind = JWM_64;
                break;
            default: break;
            }
            if (op < 0)
                continue;
            if (kind < 0)
                kind = JWM_32;
            for (k = 1; k >= 0; k--) {
                uint32_t v = n->in[k], o = n->in[1 - k];

                if (k == 0 && (n->op == J_WBI ? op != JWB_ADD && op != JWB_MUL : op == JA_SUB))
                    break;
                if (v == o || jj_is_const(jj_at(g, v)))
                    continue;
                m = jj_at(g, v);
                if (m->op != J_WLD || m->block != n->block || (m->type & 0xff) != kind || g->uses[v] != 1 || at[v] <= last || (n->op != J_WBI && jj_is_const(jj_at(g, o))))
                    continue;
                n->type = (uint16_t)(op | (kind == JWM_64 ? 16 : 0) | (m->type & 0xc00));
                n->op = n->op == J_WBI ? J_WFM : J_WIM;
                n->in[0] = o;
                n->in[1] = m->in[0];
                n->in[2] = m->in[1];
                n->aux = m->aux;
                m->op = J_NOP;
                m->rep = R_NONE;
                m->in[0] = m->in[1] = m->in[2] = JN_NONE;
                g->uses[v] = 0;
                break;
            }
        }
    }
    return 1;
}
#endif

/* x + (y << k) and (y << k) + c are one instruction, when the shift is not needed for anything else. */
static void sums_with_shifts(JGraph *g)
{
    uint32_t i, c, v;
    int k;

    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c), *m;
            int wide = n->op == J_LBIN;

            if (n->op != J_IADDW && !(wide && n->aux == JA_ADD))
                continue;
            for (k = 0; k < 2; k++) {
                const JNode *by, *o = jj_at(g, n->in[1 - k]);

                v = n->in[k];
                m = jj_at(g, v);
                if (jj_is_const(m) || g->uses[v] != 1 || m->block != n->block || (wide ? m->op != J_LBIN || m->aux != JA_SHL : m->op != J_ISHL) || v == n->in[1 - k])
                    continue;
                by = jj_at(g, m->in[1]);
                if (by->op != J_CONST_I32 || by->aux < 1 || by->aux > 3 || (jj_is_const(o) && o->op != J_CONST_I32))
                    continue;
                n->op = J_WLEA;
                n->type = (uint8_t)(by->aux | (wide ? 16 : 0));
                n->aux = o->op == J_CONST_I32 ? o->aux : 0;
                n->in[1] = o->op == J_CONST_I32 ? JN_NONE : n->in[1 - k];
                n->in[0] = m->in[0];
                m->op = J_NOP;
                m->rep = R_NONE;
                m->in[0] = m->in[1] = m->in[2] = JN_NONE;
                g->uses[v] = 0;
                break;
            }
        }
}

static void edge(JGraph *g, uint32_t from, uint32_t to, uint32_t *n, int put)
{
    if (to == JN_NONE || g->b.v[to].npreds != 0)
        return;
    if (put)
        g->pool.v[g->b.v[to].preds + n[to]] = from;
    n[to]++;
}

/* The predecessors of the blocks that join nothing: the builder has noted the others. */
static int predecessors(JGraph *g)
{
    uint32_t *n = jj_alloc(g->a, (g->b.n + 1) * sizeof(uint32_t)), i, k, b;
    int put;

    if (n == NULL)
        return 0;
    for (put = 0; put < 2; put++) {
        for (i = 0; i < g->order.n; i++) {
            const JNode *t;

            b = g->order.v[i];
            t = jj_at(g, g->b.v[b].last);
            if (t->op == J_WTABLE)
                for (k = 0; k < t->type; k++)
                    edge(g, b, g->pool.v[t->aux + k], n, put);
            edge(g, b, g->b.v[b].succ[0], n, put);
            edge(g, b, g->b.v[b].succ[1], n, put);
        }
        if (put)
            break;
        for (b = 0; b < g->b.n; b++)
            if (n[b] != 0) {
                g->b.v[b].preds = g->pool.n;
                for (k = 0; k < n[b]; k++)
                    if (!jj_push(g->a, &g->pool, 0))
                        return 0;
                n[b] = 0;
            }
    }
    for (b = 0; b < g->b.n; b++)
        if (n[b] != 0)
            g->b.v[b].npreds = n[b];
    return 1;
}

static uint32_t new_node(JGraph *g, int op, uint32_t block, uint32_t a, uint32_t b, uint32_t aux)
{
    JNode n;

    memset(&n, 0, sizeof(n));
    n.op = (uint16_t)op;
    n.rep = R_I32;
    n.block = (uint16_t)block;
    n.in[0] = a;
    n.in[1] = b;
    n.in[2] = n.next = n.snap = JN_NONE;
    n.aux = aux;
    return jj_push(g->a, &g->n, n) ? g->n.n - 1 : JN_NONE;
}

/* How many turns a loop does at most, if constants say so; else a large number. The test in front of the jump back is made on every turn. */
static uint32_t known_turns(JGraph *g, const JLoop *lp)
{
    const JBlock *h = &g->b.v[lp->header], *t;
    const JNode *b, *x, *y, *p, *i, *e;
    uint32_t from, step, d, q, w;
    int cc, k;

    if (lp->latch == JN_NONE || lp->latch == lp->header || h->npreds != 2 || g->b.v[lp->latch].first != g->b.v[lp->latch].last)
        return ~0u;
    /* the only block that goes there */
    for (q = 0, w = JN_NONE; q < g->order.n; q++) {
        t = &g->b.v[g->order.v[q]];
        if (t->succ[0] != lp->latch && t->succ[1] != lp->latch)
            continue;
        if (w != JN_NONE)
            return ~0u;
        w = g->order.v[q];
    }
    if (w == JN_NONE)
        return ~0u;
    t = &g->b.v[w];
    b = jj_at(g, t->last);
    if (b->op != J_BRANCH || t->loop != h->loop)
        return ~0u;
    x = jj_at(g, b->in[0]);
    if (x->op != J_ICMP || jj_at(g, x->in[1])->op != J_CONST_I32)
        return ~0u;
    y = jj_at(g, x->in[0]);
    if (y->op != J_IADDW || jj_at(g, y->in[1])->op != J_CONST_I32)
        return ~0u;
    p = jj_at(g, y->in[0]);
    if (p->op != J_PHI || p->block != lp->header || p->in[1] != 2 || g->pool.v[p->in[0] + 1] != x->in[0])
        return ~0u;
    i = jj_at(g, g->pool.v[p->in[0]]);
    e = jj_at(g, x->in[1]);
    if (i->op != J_CONST_I32)
        return ~0u;
    from = i->aux;
    step = jj_at(g, y->in[1])->aux;
    cc = (int)x->aux;
    k = t->succ[0] == lp->latch;            /* goes on when it holds, or when it does not */
    d = e->aux - from;
    if ((cc == JCC_NE && k) || (cc == JCC_EQ && !k)) {
        if ((int32_t)step < 0) {
            step = 0 - step;
            d = 0 - d;
        }
        return step != 0 && d % step == 0 && d != 0 ? d / step : ~0u;
    }
    if (((cc == JCC_LT || cc == JCC_B) && k) || ((cc == JCC_GE || cc == JCC_AE) && !k))
        return (int32_t)step > 0 && from < e->aux && e->aux < 0x40000000 && step < 0x10000000 ? d / step + 1 : ~0u;
    return ~0u;
}

/*
 * A loop polls on each turn, through a counter in memory. Each turn waits there for the one before, which is most of the time a small loop takes.
 * A loop with no other loop in it counts in a register, and touches the counter in memory once in many turns. A loop that ends before that is not
 * counted, but the one around it is, so there is never a long time without a poll. Next to a call the counter in memory costs less than a register.
 */
static int count_in_registers(JGraph *g)
{
    uint32_t i, k, c, start = JN_NONE, phi, first;
    uint8_t *outer = jj_alloc(g->a, g->loops.n + 1);

    if (outer == NULL)
        return 0;
    for (i = 0; i < g->loops.n; i++)
        if (g->loops.v[i].parent != 0)
            outer[g->loops.v[i].parent - 1] = 1;
    for (i = 0; i < g->loops.n; i++) {
        const JLoop *lp = &g->loops.v[i];
        JBlock *h = &g->b.v[lp->header];

        if (lp->latch == JN_NONE || outer[i] || lp->has_call || h->npreds < 2)
            continue;
        for (c = h->first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next)
            ;
        if (c == JN_NONE || jj_at(g, c)->op != J_WPOLL)
            continue;
        if (known_turns(g, lp) <= JW_TICKS_NONE) {
            jj_at(g, c)->op = J_NOP;
            continue;
        }
        if (start == JN_NONE)
            start = new_node(g, J_CONST_I32, lp->preheader, JN_NONE, JN_NONE, JW_TICKS);
        first = g->pool.n;
        for (k = 0; k < h->npreds; k++) {
            uint32_t from = g->pool.v[h->preds + k];

            if (!jj_push(g->a, &g->pool, in_loop(g, from, i + 1) ? c : start))
                return 0;
        }
        phi = new_node(g, J_PHI, lp->header, first, h->npreds, 0);
        if (start == JN_NONE || phi == JN_NONE)
            return 0;
        jj_at(g, phi)->next = h->first;
        h->first = phi;
        jj_at(g, c)->op = J_WTICK;
        jj_at(g, c)->rep = R_I32;
        jj_at(g, c)->in[0] = phi;
        jj_at(g, c)->aux = JW_TICKS;
    }
    return 1;
}

#if !JJ_X64
static const uint8_t kind_log[] = { [JWM_8U] = 0, [JWM_8S] = 0, [JWM_8L] = 0, [JWM_16U] = 1, [JWM_16S] = 1, [JWM_16L] = 1, [JWM_32] = 2, [JWM_32L] = 2, [JWM_64] = 3,
                                    [JWM_F32] = 2, [JWM_F64] = 3, [JWM_V128] = 4 };
#endif

typedef struct Ranges { JGraph *g; uint32_t *turns; uint64_t *most; } Ranges;      /* turns: per loop; most: per node, plus one, or 0 */

/* The largest a value of 32 bits can be. */
static uint64_t most_of(Ranges *r, uint32_t n, int depth)
{
    const uint64_t all = 0xffffffffu;
    JGraph *g = r->g;
    const JNode *x = jj_at(g, n), *y;
    uint64_t v = all, a;
    uint32_t c, step = 0, next;
    int k;

    if (x->op == J_CONST_I32)
        return x->aux;
    if (x->rep == R_BOOL)
        return 1;
    if (x->rep != R_I32 || depth > 24)
        return all;
    if (r->most[n] != 0)
        return r->most[n] - 1;
    r->most[n] = all + 1;               /* what asks for it while it is looked for gets this */
    y = x->in[0] != JN_NONE && x->op != J_PHI && jj_ninputs(x) == 2 ? jj_at(g, x->in[1]) : NULL;
    c = y != NULL && y->op == J_CONST_I32 ? y->aux : 0;
    switch (x->op) {
    case J_WLD:
        v = (x->type & 0xff) == JWM_8U ? 0xff : (x->type & 0xff) == JWM_16U ? 0xffff : all;
        break;
    case J_IAND:
        v = y->op == J_CONST_I32 ? c : all;
        a = most_of(r, x->in[0], depth + 1);
        v = a < v ? a : v;
        break;
    case J_ISHR:
        if (y->op == J_CONST_I32)
            v = most_of(r, x->in[0], depth + 1) >> (c & 31);
        break;
    case J_ISHL:
        if (y->op == J_CONST_I32)
            v = most_of(r, x->in[0], depth + 1) << (c & 31);
        break;
    case J_IADDW: v = most_of(r, x->in[0], depth + 1) + most_of(r, x->in[1], depth + 1); break;
    case J_IMULW:
        if (y->op == J_CONST_I32)
            v = most_of(r, x->in[0], depth + 1) * c;
        break;
    case J_PHI:
        /* what a loop counts: where it starts, and a step for each turn */
        c = g->b.v[x->block].loop;
        if (c == 0 || g->loops.v[c - 1].header != x->block || x->in[1] != 2 || r->turns[c - 1] == ~0u)
            break;
        next = g->pool.v[x->in[0] + 1];
        for (k = 0; k < 16 && next != n; k++) {
            y = jj_at(g, next);
            if (y->op != J_IADDW || jj_at(g, y->in[1])->op != J_CONST_I32 || jj_at(g, y->in[1])->aux >= 0x1000000)
                break;
            step += jj_at(g, y->in[1])->aux;
            next = y->in[0];
        }
        if (next == n)
            v = most_of(r, g->pool.v[x->in[0]], depth + 1) + (uint64_t)step * r->turns[c - 1];
        break;
    default: break;
    }
    if (v > all)
        v = all;
    r->most[n] = v + 1;
    return v;
}

/* The same for a check. One that always holds goes; the first memory a module asks for is always there. */
static void ease_check(const JWComp *comp, Ranges *r, JNode *n)
{
    int turn;

    for (turn = 0; turn < 4; turn++) {
        const JNode *x = jj_at(r->g, n->in[0]), *y;

        if (x->op != J_IADDW)
            break;
        y = jj_at(r->g, x->in[1]);
        if (y->op != J_CONST_I32 || (uint64_t)n->aux + y->aux > INT32_MAX || most_of(r, x->in[0], 0) + y->aux > 0xffffffffu)
            break;
        n->aux += y->aux;
        n->in[0] = x->in[0];
    }
    if (jj_at(r->g, n->in[0])->rep == R_I32 && most_of(r, n->in[0], 0) + n->aux <= (uint64_t)comp->m->mems[0].min * JW_PAGE) {
        n->op = J_NOP;
        n->in[0] = JN_NONE;
        return;
    }
#if !JJ_X64
    {
        const JNode *x = jj_at(r->g, n->in[0]), *y = x->op == J_ISHL ? jj_at(r->g, x->in[1]) : NULL;

        /* the comparison can shift */
        if (y != NULL && y->op == J_CONST_I32 && y->aux >= 1 && y->aux <= 3 && n->aux <= JW_NEAR && most_of(r, x->in[0], 0) <= 0xffffffffu >> y->aux) {
            n->type = (uint16_t)y->aux;
            n->in[0] = x->in[0];
        }
    }
#endif
}

/* An address that is a value plus a constant, and stays below 2^32: the constant goes into the instruction. The place of the access's
   last byte is a signed number of 32 bits, too. */
static int offsets_into_accesses(const JWComp *comp, JGraph *g)
{
    Ranges r;
    uint32_t i, c;

    r.g = g;
    r.turns = jj_alloc_raw(g->a, (g->loops.n + 1) * sizeof(uint32_t));
    r.most = jj_alloc(g->a, (g->n.n + 1) * sizeof(uint64_t));
    if (r.turns == NULL || r.most == NULL)
        return 0;
    for (i = 0; i < g->loops.n; i++)
        r.turns[i] = known_turns(g, &g->loops.v[i]);
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c);
            int k = n->op == J_WST ? 2 : 1, turn;

            if (n->op == J_WBOUND && n->in[0] != JN_NONE && jj_at(g, n->in[0])->rep == R_I32)
                ease_check(comp, &r, n);
            if ((n->op != J_WLD && n->op != J_WST) || n->in[k] == JN_NONE)
                continue;
            for (turn = 0; turn < 4; turn++) {
                const JNode *x = jj_at(g, n->in[k]), *y;

                if (x->op != J_IADDW)
                    break;
                y = jj_at(g, x->in[1]);
                if (y->op != J_CONST_I32 || (uint64_t)n->aux + y->aux > INT32_MAX - 15 || most_of(&r, x->in[0], 0) + y->aux > 0xffffffffu)
                    break;
                n->aux += y->aux;
                n->in[k] = x->in[0];
            }
            {
                const JNode *x = jj_at(g, n->in[k]), *y = x->in[1] != JN_NONE ? jj_at(g, x->in[1]) : NULL;

                if (x->op == J_ISHL && y->op == J_CONST_I32 && y->aux >= 1 && y->aux <= 3 && most_of(&r, x->in[0], 0) <= 0xffffffffu >> y->aux) {
                    n->type |= (uint16_t)(y->aux << 10);
                    n->in[k] = x->in[0];
                    continue;
                }
                /* A sum that goes below 0 comes round to an address no memory has. Added to the start of the memory it is one of those kept free in
                   front of it. With an offset it could come back into the memory. */
                if (comp->guard &&
#if !JJ_X64
                    /* a store could cross the start of the memory then */
                    (n->op == J_WLD || kind_log[n->type & 0xff] == 0) &&
#endif
                    x->op == J_IADDW && y->op == J_CONST_I32 && (int32_t)y->aux < 0 && (int32_t)y->aux >= -(int32_t)JW_GUARD_FRONT && n->aux == 0) {
                    n->aux = y->aux;
                    n->in[k] = x->in[0];
                }
            }
        }
    return 1;
}

/* The outermost loop around the block in which nothing is called, or 0. */
static uint32_t quiet_loop(const JGraph *g, uint32_t b)
{
    uint32_t l, r = 0;

    for (l = g->b.v[b].loop; l != 0 && !g->loops.v[l - 1].has_call; l = g->loops.v[l - 1].parent)
        if (g->loops.v[l - 1].latch != JN_NONE)
            r = l;
    return r;
}
static void put_before_loop(JGraph *g, uint32_t loop, uint32_t n)
{
    JBlock *b = &g->b.v[g->loops.v[loop - 1].preheader];
    uint32_t c, prev = JN_NONE;

    for (c = b->first; c != b->last; c = jj_at(g, c)->next)
        prev = c;
    jj_at(g, n)->block = g->loops.v[loop - 1].preheader;
    jj_at(g, n)->next = b->last;
    if (prev == JN_NONE)
        b->first = n;
    else
        jj_at(g, prev)->next = n;
}

#define LOOP_CONSTS 6
/* Floating-point constants take two instructions, vectors more. In loops they have registers, as far as there are some to spare; and vectors that
   are made of what the loop does not change are made in front of it. */
static int constants_before_loops(JGraph *g)
{
    struct { uint32_t n, con[LOOP_CONSTS], node[LOOP_CONSTS]; } *of = jj_alloc(g->a, (g->loops.n + 1) * sizeof(*of));
    uint32_t i, c, l, next, prev, q;
    int k, nin;

    if (of == NULL)
        return 0;
    for (i = 0; i < g->order.n; i++) {
        JBlock *b = &g->b.v[g->order.v[i]];

        l = quiet_loop(g, g->order.v[i]);
        if (l == 0)
            continue;
        for (c = b->first, prev = JN_NONE; c != JN_NONE; c = next) {
            JNode *n = jj_at(g, c);

            next = n->next;
            nin = n->op == J_PHI ? 0 : jj_ninputs(n);
            if ((n->op == J_WVC || n->op == J_WVOP) && n->rep == R_VEC && of[l].n < LOOP_CONSTS) {
                for (k = 0; k < nin; k++)
                    if (!jj_is_const(jj_at(g, n->in[k])) && in_loop(g, jj_at(g, n->in[k])->block, l))
                        break;
                if (k == nin) {
                    if (prev == JN_NONE)
                        b->first = next;
                    else
                        jj_at(g, prev)->next = next;
                    put_before_loop(g, l, c);
                    of[l].con[of[l].n] = JN_NONE;
                    of[l].n++;
                    continue;
                }
            }
            for (k = 0; k < nin; k++) {
                uint32_t v = jj_inputs(g, jj_at(g, c))[k], m;
                const JNode *x = jj_at(g, v);

                if (!jj_is_const(x) || !JJ_IS_FP(x->rep) || x->op == J_CONST_I32 || g->consts.v[x->aux] == 0)
                    continue;
                for (q = 0; q < of[l].n && of[l].con[q] != v; q++)
                    ;
                if (q == of[l].n) {
                    int rep = x->rep;
                    uint32_t con = x->aux;

                    if (q == LOOP_CONSTS)
                        continue;
                    m = new_node(g, J_WFC, 0, JN_NONE, JN_NONE, con);
                    if (m == JN_NONE)
                        return 0;
                    jj_at(g, m)->rep = (uint8_t)rep;
                    put_before_loop(g, l, m);
                    of[l].con[q] = v;
                    of[l].node[q] = m;
                    of[l].n++;
                }
                jj_inputs(g, jj_at(g, c))[k] = of[l].node[q];
            }
            prev = c;
        }
    }
    return 1;
}

static uint32_t takes(const JNode *n)
{
    switch (n->op) {
    case J_WLD: case J_WIM: return 5;
    case J_IMULW: return 3;
    case J_LBIN: return n->aux == JA_MUL ? 3 : 1;
    case J_WDIV: return 26;
    case J_WBI: return n->aux == JWB_DIV ? 13 : 4;
    case J_WFM: return 9;
    case J_WVOP: return 3;
    case J_JUMP: case J_BRANCH: case J_WPOLL: case J_NOP: return 0;
    default: return 1;
    }
}

/*
 * What a selection gives waits for the comparison. In a loop where the next turn waits for the result in turn, a branch is better, which the
 * processor guesses, unless the comparison is known about as soon as the values are. How long two turns take is worked out with both ways of
 * doing it.
 */
static int selections_as_branches(JGraph *g)
{
    uint32_t *at[2], i, k, c, q;
    uint8_t *outer = jj_alloc(g->a, g->loops.n + 1), *has = jj_alloc(g->a, g->loops.n + 1);

    for (k = 0; k < 2; k++)
        at[k] = jj_alloc(g->a, (g->n.n + 1) * sizeof(uint32_t));
    if (g->a->oom)
        return 0;
    for (i = 0; i < g->loops.n; i++)
        if (g->loops.v[i].parent != 0)
            outer[g->loops.v[i].parent - 1] = 1;
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next)
            if (jj_at(g, c)->op == J_LSEL && !JJ_IS_FP(jj_at(g, c)->rep) && g->b.v[g->order.v[i]].loop != 0)
                has[g->b.v[g->order.v[i]].loop - 1] = 1;
    /* only where the way through the loop is guessed anyway: a jump with many targets. Elsewhere a wrong guess costs more than the wait */
    for (i = 0; i < g->order.n; i++)
        if (jj_at(g, g->b.v[g->order.v[i]].last)->op == J_WTABLE && g->b.v[g->order.v[i]].loop != 0)
            has[g->b.v[g->order.v[i]].loop - 1] |= 2;
    for (i = 0; i < g->loops.n; i++) {
        const JLoop *lp = &g->loops.v[i];
        uint32_t len[2][2] = { { 0 } }, gain[2], first, last, turn;
        int worth;

        if (has[i] != 3 || outer[i] || lp->has_call || lp->latch == JN_NONE)
            continue;
        for (first = 0; g->order.v[first] != lp->header; first++)
            ;
        for (last = first; last < g->order.n && g->order.v[last] != lp->latch; last++)
            ;
        for (turn = 0; turn < 2; turn++)
            for (q = first; q <= last && q < g->order.n; q++) {
                const JBlock *b = &g->b.v[g->order.v[q]];

                if (b->loop != i + 1)
                    continue;
                for (c = b->first; c != JN_NONE; c = jj_at(g, c)->next) {
                    JNode *n = jj_at(g, c);
                    uint32_t d[2] = { 0, 0 };
                    int nin = jj_ninputs(n), j;

                    if (n->op == J_PHI) {
                        const uint32_t *in = &g->pool.v[n->in[0]];

                        for (j = 0; j < (int)n->in[1]; j++)
                            for (k = 0; k < 2; k++)
                                if ((turn != 0 || g->order.v[q] != lp->header) && !jj_is_const(jj_at(g, in[j])) && g->b.v[jj_at(g, in[j])->block].loop == i + 1 && at[k][in[j]] > d[k])
                                    d[k] = at[k][in[j]];
                    } else {
                        const uint32_t *in = jj_inputs(g, n);

                        for (j = 0; j < nin; j++)
                            for (k = 0; k < 2; k++)
                                if (!(k == 1 && n->op == J_LSEL && j == 0) && !jj_is_const(jj_at(g, in[j])) && g->b.v[jj_at(g, in[j])->block].loop == i + 1 && at[k][in[j]] > d[k])
                                    d[k] = at[k][in[j]];
                        for (k = 0; k < 2; k++)
                            d[k] += takes(n);
                    }
                    for (k = 0; k < 2; k++) {
                        at[k][c] = d[k];
                        if (d[k] > len[turn][k])
                            len[turn][k] = d[k];
                    }
                }
            }
        gain[0] = len[0][0] - len[0][1];
        gain[1] = len[1][0] - len[1][1];
        worth = gain[1] > gain[0] ? (gain[1] - gain[0]) * 2 >= len[1][0] - len[0][0] && gain[1] * 8 >= len[1][0] : gain[1] == gain[0] && gain[1] * 8 >= len[1][0] && gain[1] >= 14;
        for (q = first; worth && q <= last && q < g->order.n; q++)
            if (g->b.v[g->order.v[q]].loop == i + 1)
                for (c = g->b.v[g->order.v[q]].first; c != JN_NONE; c = jj_at(g, c)->next) {
                    JNode *n = jj_at(g, c);
                    uint32_t t, u;

                    if (n->op != J_LSEL || JJ_IS_FP(n->rep) || jj_is_const(jj_at(g, n->in[0])))
                        continue;
                    t = jj_is_const(jj_at(g, n->in[1])) || g->b.v[jj_at(g, n->in[1])->block].loop != i + 1 ? 0 : at[0][n->in[1]];
                    u = jj_is_const(jj_at(g, n->in[2])) || g->b.v[jj_at(g, n->in[2])->block].loop != i + 1 ? 0 : at[0][n->in[2]];
                    t = t > u ? t : u;
                    u = g->b.v[jj_at(g, n->in[0])->block].loop != i + 1 ? 0 : at[0][n->in[0]];
                    if (u > t && (u - t) * 4 >= 14)
                        n->type = 1;
                }
    }
    return 1;
}

/* Some bits compared with 0 take one instruction. */
static void look_at_bits(JGraph *g)
{
    uint32_t i, c;

    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c), *a;
            const JNode *z;

            /* the carry is not what a comparison leaves on every processor: no unsigned ones */
            if ((n->op != J_ICMP && n->op != J_LCMP) || n->aux == JCC_B || n->aux == JCC_AE || n->aux == JCC_BE || n->aux == JCC_A)
                continue;
            z = jj_at(g, n->in[1]);
            a = jj_at(g, n->in[0]);
            if (!(z->op == J_CONST_I32 ? z->aux == 0 : z->op == J_CONST && g->consts.v[z->aux] == 0) || g->uses[n->in[0]] != 1 ||
                (n->op == J_ICMP ? a->op != J_IAND : a->op != J_LBIN || a->aux != JA_AND))
                continue;
            n->in[0] = a->in[0];
            n->in[1] = a->in[1];
            n->flags |= NF_BITS;
            a->op = J_NOP;
            a->rep = R_NONE;
            a->in[0] = a->in[1] = JN_NONE;
        }
}

/* `i = i + 1` is done behind the other uses of `i` in the block, so that both can have the same register. */
static void count_late(JGraph *g)
{
    uint32_t i, k, c, p, v, q, prev, before, used;

    for (i = 0; i < g->loops.n; i++) {
        const JLoop *lp = &g->loops.v[i];
        const JBlock *h = &g->b.v[lp->header];

        if (lp->latch == JN_NONE)
            continue;
        for (k = 0; k < h->npreds && g->pool.v[h->preds + k] != lp->latch; k++)
            ;
        if (k == h->npreds)
            continue;
        for (p = h->first; p != JN_NONE && jj_at(g, p)->op == J_PHI; p = jj_at(g, p)->next) {
            JBlock *b;

            v = g->pool.v[jj_at(g, p)->in[0] + k];
            if (jj_is_const(jj_at(g, v)) || jj_at(g, v)->op != J_IADDW || jj_at(g, v)->in[0] != p || jj_at(g, jj_at(g, v)->in[1])->op != J_CONST_I32)
                continue;
            b = &g->b.v[jj_at(g, v)->block];
            for (c = b->first, before = JN_NONE; c != v && c != JN_NONE; c = jj_at(g, c)->next)
                before = c;
            if (c != v || b->last == v)
                continue;
            /* `prev` becomes the last one in front of the first use */
            for (c = jj_at(g, v)->next, prev = v, used = 0; c != b->last; c = jj_at(g, c)->next) {
                const uint32_t *in = jj_inputs(g, jj_at(g, c));
                int nin = jj_ninputs(jj_at(g, c)), is = 0;

                for (q = 0; q < (uint32_t)nin; q++) {
                    is |= in[q] == v;
                    used |= in[q] == p && !is;
                }
                if (is)
                    break;
                /* nothing goes between a comparison and what uses it */
                if (jj_at(g, c)->op != J_ICMP && jj_at(g, c)->op != J_LCMP && jj_at(g, c)->op != J_FCMP)
                    prev = c;
            }
            if (!used || prev == v)
                continue;
            if (before == JN_NONE)
                b->first = jj_at(g, v)->next;
            else
                jj_at(g, before)->next = jj_at(g, v)->next;
            jj_at(g, v)->next = jj_at(g, prev)->next;
            jj_at(g, prev)->next = v;
        }
    }
}

/* Every node stands for itself: the inputs have been changed. */
static int start_again(O *o)
{
    uint32_t i;

    o->with = jj_alloc_raw(o->g->a, (o->g->n.n + 1) * sizeof(uint32_t));
    if (o->with == NULL)
        return 0;
    for (i = 0; i < o->g->n.n; i++)
        o->with[i] = i;
    return 1;
}

#if !JJ_X64

/* How many of the lowest bits of a value are 0 for sure, up to 4. */
static uint32_t low_zeros(JGraph *g, uint32_t n, int depth)
{
    const JNode *x = jj_at(g, n), *y;
    uint32_t a, b, k, c, next;

    if (x->op == J_CONST_I32)
        return x->aux == 0 || __builtin_ctz(x->aux) > 4 ? 4 : (uint32_t)__builtin_ctz(x->aux);
    if (depth > 8 || x->rep != R_I32)
        return 0;
    switch (x->op) {
    case J_IADDW: case J_ISUBW: case J_IOR: case J_IXOR:
        a = low_zeros(g, x->in[0], depth + 1);
        b = a == 0 ? 0 : low_zeros(g, x->in[1], depth + 1);
        return a < b ? a : b;
    case J_IAND:
        a = low_zeros(g, x->in[0], depth + 1);
        b = low_zeros(g, x->in[1], depth + 1);
        return a > b ? a : b;
    case J_IMULW:
        a = low_zeros(g, x->in[0], depth + 1) + low_zeros(g, x->in[1], depth + 1);
        return a > 4 ? 4 : a;
    case J_ISHL:
        y = jj_at(g, x->in[1]);
        if (y->op != J_CONST_I32)
            return 0;
        a = low_zeros(g, x->in[0], depth + 1) + (y->aux & 31);
        return a > 4 ? 4 : a;
    case J_PHI:
        /* a start and steps of constants */
        if (x->in[1] != 2)
            return 0;
        a = low_zeros(g, g->pool.v[x->in[0]], depth + 1);
        next = g->pool.v[x->in[0] + 1];
        for (k = 0; k < 16 && next != n && a != 0; k++) {
            y = jj_at(g, next);
            if (y->op != J_IADDW || jj_at(g, y->in[1])->op != J_CONST_I32)
                return 0;
            c = low_zeros(g, y->in[1], 0);
            a = c < a ? c : a;
            next = y->in[0];
        }
        return next == n ? a : 0;
    default: return 0;
    }
}

/*
 * Which stores may cross the end of the memory (JWM_CROSS). Not those at a multiple of their size, as the memory ends at one, and not those whose
 * last byte, or one behind it, was read or written before on every way to them.
 */
static void stores_that_cross(JGraph *g)
{
    struct { uint32_t idx, scale, block; int64_t end; } seen[64], *s;
    uint32_t i, c, b, k;

    memset(seen, 0xff, sizeof(seen));
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c);
            uint32_t log, scale = JWM_SCALE(n->type), idx, known = 0;
            int64_t end;

            if (n->op != J_WLD && n->op != J_WST)
                continue;
            idx = n->in[n->op == J_WST ? 2 : 1];
            if (idx == JN_NONE) {
                if (n->op == J_WST && (n->type & JWM_TRAPS) && (n->aux & ((1u << kind_log[n->type & 0xff]) - 1)) != 0)
                    n->type |= JWM_CROSS;
                continue;
            }
            log = kind_log[n->type & 0xff];
            end = (int64_t)(int32_t)n->aux + (1 << log);
            s = &seen[(idx * 31 + scale) & 63];
            if (s->idx == idx && s->scale == scale) {
                for (b = g->order.v[i], k = 0; b != s->block && b != g->order.v[0] && k < 32; k++)
                    b = g->b.v[b].idom;
                known = b == s->block;
            }
            if (n->op == J_WST && (n->type & JWM_TRAPS) && log != 0 && !(known && s->end >= end)) {
                uint32_t z = low_zeros(g, idx, 0) + scale;

                if (z < log || (n->aux & ((1u << log) - 1)) != 0)
                    n->type |= JWM_CROSS;
            }
            if (!known || s->end < end) {
                s->idx = idx;
                s->scale = scale;
                s->block = g->order.v[i];
                s->end = end;
            }
        }
}
#endif

int jw_optimize(JWComp *c, JGraph *g)
{
    O *o = jj_alloc(g->a, sizeof(*o));
    uint32_t i, n, *at;

    if (o == NULL)
        return 0;
    o->g = g;
    if (!start_again(o))
        return 0;
    for (i = 0; i < g->order.n; i++) {
        const JBlock *b = &g->b.v[g->order.v[i]];

        if (b->last == JN_NONE || !(jj_ops[jj_at(g, b->last)->op].flags & OF_TERM))
            return 0;
    }
    same_phis(o);
    if (g->wlocals == 0) {
        hoist_checks(o);
        equal_values(o);
    }
    if (g->wlocals == 0 && g->loops.n != 0) {
        for (i = 0; i < g->order.n; i++)
            for (n = g->b.v[g->order.v[i]].first; n != JN_NONE && jj_at(g, n)->op == J_PHI; n = jj_at(g, n)->next)
                new_inputs(o, n);
        if (!sweep(o))
            return 0;
#if QJS_WASM_SIMD
        if (jw_vectorize(c, g) < 0)
            return 0;
#endif
        if (!count_in_registers(g) || !offsets_into_accesses(c, g) || !constants_before_loops(g) || !start_again(o))
            return 0;
    } else if (g->wlocals == 0 && !offsets_into_accesses(c, g)) {
        return 0;
    }
    (void)c;
    at = jj_alloc(g->a, (g->b.n + 1) * sizeof(uint32_t));
    if (at == NULL)
        return 0;
    for (i = 0; i < g->order.n; i++)
        at[g->order.v[i]] = i;
    if (!sweep(o) || !predecessors(g))
        return 0;
    sums_with_shifts(g);
    look_at_bits(g);
#if JJ_X64
    if (!read_in_place(g))
        return 0;
#endif
    if (g->wlocals == 0 && g->loops.n != 0) {
        if (!selections_as_branches(g))
            return 0;
        count_late(g);
    }
#if !JJ_X64
    stores_that_cross(g);
#endif
    for (i = 1; i < g->order.n; i++) {
        JBlock *b = &g->b.v[g->order.v[i]];

        b->cold = jj_at(g, b->last)->op == J_WTRAP && b->first != JN_NONE;
    }
    for (i = 0; i < g->loops.n; i++) {
        JLoop *lp = &g->loops.v[i];

        g->b.v[lp->header].cold = 0;
        g->b.v[lp->preheader].cold = 0;
        lp->first_blk = at[lp->header];
        lp->last_blk = lp->latch == JN_NONE ? lp->first_blk : at[lp->latch];
    }
    return !g->a->oom;
}
#endif /* QJS_WASM */
