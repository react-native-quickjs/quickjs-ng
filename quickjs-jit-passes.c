/*
 * JIT for the register VM: passes over the finished graph, and the driver of one compile.
 *
 * The builder has already numbered values, dropped repeated checks and forwarded loads. What is left needs whole loops or all uses:
 * moving checks and loads out of loops, bounds checks of counted loops, overflow exits nobody needs, and dead nodes.
 */
#include "quickjs-jit.h"

#if QJS_JIT
#include <stdio.h>
#include "quickjs-jit-build.h"

static int in_loop(JGraph *g, uint32_t b, uint32_t loop)
{
    uint32_t l;

    for (l = g->b.v[b].loop; l != 0; l = g->loops.v[l - 1].parent)
        if (l == loop + 1)
            return 1;
    return 0;
}

static int i32_const(JGraph *g, uint32_t n, int32_t *v)
{
    if (jj_at(g, n)->op != J_CONST_I32)
        return 0;
    *v = (int32_t)jj_at(g, n)->aux;
    return 1;
}

/* ---- moving out of loops ---- */

/* Put node `n`, already unlinked, at the end of block `b`, before its terminator. */
static void insert_before_term(JGraph *g, uint32_t b, uint32_t n)
{
    JBlock *bl = &g->b.v[b];
    uint32_t p = JN_NONE, c;

    for (c = bl->first; c != bl->last; c = jj_at(g, c)->next)
        p = c;
    jj_at(g, n)->next = c;
    jj_at(g, n)->block = (uint16_t)b;
    if (p == JN_NONE)
        bl->first = n;
    else
        jj_at(g, p)->next = n;
}

static uint32_t new_node(JGraph *g, uint32_t b, int op, int rep, uint32_t a, uint32_t c, uint32_t aux, uint32_t snap, int reason,
                         uint32_t blame)
{
    JNode n;
    uint32_t id = g->n.n;

    if (id >= JJ_MAX_NODES)
        return JN_NONE;
    memset(&n, 0, sizeof(n));
    n.op = (uint16_t)op;
    n.rep = (uint8_t)rep;
    n.in[0] = a;
    n.in[1] = c;
    n.in[2] = n.next = JN_NONE;
    n.aux = aux;
    n.snap = snap;
    if (!jj_push(g->a, &g->n, n))
        return JN_NONE;
    g->reason[id] = (uint8_t)reason;
    g->blame[id] = blame;
    insert_before_term(g, b, id);
    return id;
}

/* Is the value the same in every turn? Constants are made where they are used, so their block does not matter. */
static int invariant(JGraph *g, uint32_t n, uint32_t loop)
{
    return jj_is_const(jj_at(g, n)) || !in_loop(g, jj_at(g, n)->block, loop);
}

#define MAX_GUARDS 256
#define MAX_SURE 32

/* What a branch on a counter does in the first turn: 1 or 0 for the condition, -1 when that is not known. */
static int first_turn(JGraph *g, uint32_t loop, uint32_t c)
{
    const JNode *x = jj_at(g, c);
    int32_t v[2];
    int k;

    if (x->op == J_BNOT) {
        k = first_turn(g, loop, x->in[0]);
        return k < 0 ? k : !k;
    }
    if (x->op != J_ICMP)
        return -1;
    for (k = 0; k < 2; k++) {
        uint32_t y = x->in[k];

        if (jj_at(g, y)->op == J_PHI && jj_at(g, y)->block == g->loops.v[loop].header && g->pool.v[g->b.v[jj_at(g, y)->block].preds] == g->loops.v[loop].preheader)
            y = g->pool.v[jj_at(g, y)->in[0]];
        if (!i32_const(g, y, &v[k]))
            return -1;
    }
    switch (x->aux) {
    case JCC_EQ: return v[0] == v[1];
    case JCC_NE: return v[0] != v[1];
    case JCC_LT: return v[0] < v[1];
    case JCC_GE: return v[0] >= v[1];
    case JCC_LE: return v[0] <= v[1];
    case JCC_GT: return v[0] > v[1];
    default: return -1;
    }
}

/* The blocks the first turn certainly runs, one after the other from the header: a branch ends that unless it is one on a counter. */
static uint32_t sure_blocks(JGraph *g, uint32_t loop, uint32_t *sure)
{
    uint32_t b = g->loops.v[loop].header, n = 0;

    while (n < MAX_SURE) {
        const JBlock *bl = &g->b.v[b];
        int way = 0;

        sure[n++] = b;
        if (bl->last == JN_NONE)
            break;
        if (jj_at(g, bl->last)->op == J_BRANCH && (way = first_turn(g, loop, jj_at(g, bl->last)->in[0])) >= 0)
            way = !way;
        else if (jj_at(g, bl->last)->op != J_JUMP)
            break;
        if (bl->succ[way] == g->loops.v[loop].header || !in_loop(g, bl->succ[way], loop) || g->b.v[bl->succ[way]].npreds != 1)
            break;
        b = bl->succ[way];
    }
    return n;
}

static void replace_all(JGraph *g, const uint32_t *to, uint32_t n);

/* The offsets of the fields that a loop writes. n = SLOT_ANY: any field, for something else than a store to a known one is among what writes them. */
#define MAX_SLOTS 12
#define SLOT_ANY (MAX_SLOTS + 1)
#define JJ_PLACE(aux) ((aux) & ~1u)       /* without what the mark of a store says */
typedef struct SlotWrites { uint32_t off[MAX_SLOTS], n; } SlotWrites;

static int is_number(const JNode *x) { return x->type != 0 && !(x->type & ~JT_NUM); }

/* `numbers`: without those that only store numbers. */
static void slot_writes(JGraph *g, uint32_t loop, SlotWrites *w, int numbers)
{
    uint32_t i, c, k;

    w->n = 0;
    for (i = 0; i < g->order.n && (g->loops.v[loop].writes & E_SLOT); i++) {
        if (!in_loop(g, g->order.v[i], loop))
            continue;
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            const JNode *x = jj_at(g, c);

            if (!(jj_ops[x->op].wr & E_SLOT) || (numbers && x->op == J_STORE_SLOT && is_number(jj_at(g, x->in[1]))))
                continue;
            for (k = 0; x->op == J_STORE_SLOT && k < w->n && w->off[k] != JJ_PLACE(x->aux); k++)
                ;
            if (x->op != J_STORE_SLOT || k == MAX_SLOTS) {
                w->n = SLOT_ANY;
                return;
            }
            if (k == w->n)
                w->off[w->n++] = JJ_PLACE(x->aux);
        }
    }
}

/* Can the loop change what `n` reads? A store to a field changes that field only, of whatever object: two that begin at different offsets have nothing in common. */
static int reads_written(const JGraph *g, const JNode *n, uint32_t loop, const SlotWrites *w)
{
    uint32_t both = jj_ops[n->op].rd & g->loops.v[loop].writes, k;

    if (both != E_SLOT || n->op != J_LOAD_SLOT || w->n == SLOT_ANY)
        return both != 0;
    for (k = 0; k < w->n; k++)
        if (w->off[k] == JJ_PLACE(n->aux))
            return 1;
    return 0;
}

/* Does block `b` only run for arrays `o` of one storage, because a branch in the loop that starts at `head` asked? */
static int by_storage(const JGraph *g, uint32_t b, uint32_t o, uint32_t head)
{
    uint32_t k;

    for (k = 0; k < JJ_MAX_BLOCKS && b != head && b != JN_NONE; k++) {
        const JNode *t;

        b = g->b.v[b].idom;
        if (b == JN_NONE)
            break;
        t = jj_at((JGraph *)g, g->b.v[b].last);
        if (t->op == J_BRANCH && (t = jj_at((JGraph *)g, t->in[0]))->op == J_ICMP && (t = jj_at((JGraph *)g, t->in[0]))->op == J_LOAD_STORE_KIND && t->in[0] == o)
            return 1;
    }
    return 0;
}

#define MAX_MOVED 64

static void hoist(JGraph *g, uint32_t loop)
{
    JLoop *L = &g->loops.v[loop];
    uint32_t moved[MAX_MOVED], nmoved = 0, *to = NULL, nto = g->n.n;
    uint32_t guard[MAX_GUARDS], ng = 0, i, k, blame, sure[MAX_SURE], nsure = sure_blocks(g, loop, sure), chars[4][2], nchars = 0;
    int started = 0, must;
    SlotWrites sw;

    slot_writes(g, loop, &sw, 0);
    blame = g->snaps.v[L->snap].fn << 16 | g->snaps.v[L->snap].pc;
    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i], p, c, next;

        if (b == L->header)
            started = 1;
        if (!started || !in_loop(g, b, loop))
            continue;
        for (must = 0, k = 0; k < nsure; k++)
            must |= sure[k] == b;
        for (p = JN_NONE, c = g->b.v[b].first; c != JN_NONE; c = next) {
            JNode *n = jj_at(g, c);
            const JJOpInfo *oi = &jj_ops[n->op];
            int ok, load, check = (oi->flags & OF_CHECK) != 0, nin = jj_ninputs(n);
            uint32_t *in = jj_inputs(g, n);

            next = n->next;
            if (n->op == J_CHARCODE && in[2] == JN_NONE && !g->b.v[b].cold) {
                /* the string is known to be flat before the loop: so is where its characters are */
                uint32_t s = in[0], data = JN_NONE;

                if (jj_at(g, s)->op == J_CHECK_FLAT && !(jj_at(g, s)->flags & NF_KNOWN) && invariant(g, s, loop)) {
                    for (k = 0; k < nchars && chars[k][0] != s; k++)
                        ;
                    if (k < nchars)
                        data = chars[k][1];
                    else if (nchars < 4 && (data = new_node(g, L->preheader, J_STR_DATA, R_PTR, s, JN_NONE, 0, JN_NONE, 0, 0)) != JN_NONE)
                        chars[nchars][0] = s, chars[nchars++][1] = data;
                    jj_at(g, c)->in[2] = data;
                }
                p = c;
                continue;
            }
            load = oi->rd != 0 || n->op == J_STR_LEN;
            /* the same was moved already: it is known here, whichever branch this is behind */
            if (nmoved != 0 && nin > 0 && (oi->flags & OF_PURE) && !jj_is_const(n) && !(oi->flags & OF_POOL) && !reads_written(g, n, loop, &sw) &&
                !(n->op == J_CHECK_OBJ && n->aux == 1)) {
                for (k = 0; k < nmoved; k++) {
                    const JNode *m = jj_at(g, moved[k]);

                    if (m->op == n->op && m->aux == n->aux && m->rep == n->rep && m->in[0] == in[0] && m->in[1] == n->in[1] && m->in[2] == n->in[2])
                        break;
                }
                if (k < nmoved && (to != NULL || (to = jj_alloc(g->a, nto * sizeof(uint32_t) + 4)) != NULL)) {
                    if (p == JN_NONE)
                        g->b.v[b].first = next;
                    else
                        jj_at(g, p)->next = next;
                    to[c] = moved[k] + 1;
                    replace_all(g, to, nto);
                    continue;
                }
            }
            /* a use that only keeps an object alive has to stay where it is */
            if (n->op == J_CHECK_OBJ && n->aux == 1) {
                p = c;
                continue;
            }
            /* "known to be an object" may be known in this block only, unless the value can be nothing else */
            if (n->op == J_CHECK_OBJ && (n->flags & NF_KNOWN) && jj_at(g, in[0])->type != JT_OBJ)
                check = 2;
            /* a guess about an access that never ran says nothing about the loop when it is wrong */
            if (n->op == J_CHECK_ARR && n->aux == 1)
                check = 2;
            /* the arrays of a loop with a way for each storage have one of them: the check of the other would fail. It goes once the loop was split */
            if (n->op == J_CHECK_ARR && !must && by_storage(g, b, in[0], L->header))
                check = 2;
            /* an element may be read before the loop only where the first turn reads it, behind the test of its index */
            ok = (oi->flags & OF_PURE) && !jj_is_const(n) && !g->b.v[b].cold && !reads_written(g, n, loop, &sw) && !(check && L->nohoist && !must) &&
                 check != 2 && ((n->op != J_LOAD_TA && n->op != J_LOAD_ELEM) || must) && n->op != J_CHARCODE &&
                 (n->op != J_STR_DATA || jj_at(g, in[0])->op == J_CHECK_FLAT);
            for (k = 0; ok && k < (uint32_t)nin; k++)
                ok = invariant(g, in[k], loop);
            if (ok && load) {
                /* a load relies on every check made of its object before it, also on one made by a branch */
                uint32_t o = n->op == J_LOAD_SLOT ? in[1] : nin > 0 ? in[0] : JN_NONE;

                if (ng == MAX_GUARDS)
                    ok = 0;
                for (k = 0; ok && k < ng; k++)
                    ok = guard[k] != o && ((n->op != J_LOAD_TA && n->op != J_LOAD_ELEM) || (guard[k] != in[1] && guard[k] != in[2]));
            }
            if (ok) {
                if (p == JN_NONE)
                    g->b.v[b].first = next;
                else
                    jj_at(g, p)->next = next;
                if (check && !(n->flags & NF_KNOWN)) {
                    n->snap = L->snap;
                    /* The first turn would fail there anyway: that is about the access, not about the loop. So is which function it is, of
                       those made in one place: the call is then built to test for its code. */
                    if (!must && n->op != J_CHECK_IS) {
                        g->reason[c] = JX_HOIST;
                        g->blame[c] = blame;
                    }
                }
                n->flags |= NF_HOISTED;
                insert_before_term(g, L->preheader, c);
                if (nmoved < MAX_MOVED)
                    moved[nmoved++] = c;
                continue;
            }
            if (check && nin > 0 && ng < MAX_GUARDS)
                guard[ng++] = in[0];
            if (n->op == J_BRANCH) {
                /* what the test of a shape says holds behind the branch only, wherever the test itself is made */
                JNode *t = jj_at(g, n->in[0]);

                while (t->op == J_BNOT)
                    t = jj_at(g, t->in[0]);
                if ((t->op == J_SHAPE_IS || t->op == J_BC_IS) && ng < MAX_GUARDS)
                    guard[ng++] = t->in[0];
            }
            p = c;
        }
    }
}

/* Does `a < m` hold whenever block `b` runs, because a branch above says so? With m == JN_NONE any bound will do, and it is returned. */
static uint32_t less_than(JGraph *g, uint32_t b, uint32_t a, uint32_t m, uint32_t stop)
{
    uint32_t k;

    for (k = 0; k < JJ_MAX_BLOCKS && b != JN_NONE && b != stop; k++) {
        uint32_t d = g->b.v[b].idom;
        JNode *t, *c;
        int taken, inv = 0;

        if (d == JN_NONE)
            break;
        t = jj_at(g, g->b.v[d].last);
        if (t->op == J_BRANCH && g->b.v[b].npreds == 1) {
            taken = g->b.v[d].succ[0] == b;
            c = jj_at(g, t->in[0]);
            while (c->op == J_BNOT) {
                c = jj_at(g, c->in[0]);
                inv ^= 1;
            }
            taken ^= inv;
            if (c->op == J_ICMP) {
                if (c->in[0] == a && (m == JN_NONE || c->in[1] == m) && c->aux == (uint32_t)(taken ? JCC_LT : JCC_GE))
                    return c->in[1];
                if (c->in[1] == a && (m == JN_NONE || c->in[0] == m) && c->aux == (uint32_t)(taken ? JCC_GT : JCC_LE))
                    return c->in[0];
            }
        }
        b = d;
    }
    return JN_NONE;
}

static void drop_check(JGraph *g, uint32_t n)
{
    JNode *x = jj_at(g, n);

    x->op = J_NOP;
    x->snap = JN_NONE;
    x->in[0] = x->in[1] = x->in[2] = JN_NONE;
}

/* Does a branch above say that `a` is not negative where block `b` runs? */
static int not_negative(JGraph *g, uint32_t b, uint32_t a)
{
    uint32_t k;

    for (k = 0; k < JJ_MAX_BLOCKS && b != JN_NONE; k++) {
        uint32_t d = g->b.v[b].idom;
        JNode *t, *c;
        int taken, cc;
        int32_t v;

        if (d == JN_NONE)
            break;
        t = jj_at(g, g->b.v[d].last);
        if (t->op == J_BRANCH && g->b.v[b].npreds == 1) {
            taken = g->b.v[d].succ[0] == b;
            c = jj_at(g, t->in[0]);
            while (c->op == J_BNOT) {
                c = jj_at(g, c->in[0]);
                taken ^= 1;
            }
            if (c->op == J_ICMP && c->in[0] == a && i32_const(g, c->in[1], &v)) {
                cc = (int)c->aux;
                if (!taken)
                    cc = cc == JCC_LT ? JCC_GE : cc == JCC_LE ? JCC_GT : JCC_EQ;
                if ((cc == JCC_GE && v >= 0) || (cc == JCC_GT && v >= -1))
                    return 1;
            }
        }
        b = d;
    }
    return 0;
}

/* The bounds checks of a loop, found once for all of its variables. */
typedef struct Bounds { uint32_t *v, n; } Bounds;

static int find_bounds(JGraph *g, uint32_t loop, Bounds *q)
{
    uint32_t i, x, cap = 0;
    int pass;

    q->v = NULL;
    q->n = 0;
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < g->order.n; i++) {
            uint32_t b = g->order.v[i];

            if (g->b.v[b].cold || !in_loop(g, b, loop))
                continue;
            for (x = g->b.v[b].first; x != JN_NONE; x = jj_at(g, x)->next)
                if (jj_at(g, x)->op == J_CHECK_BOUNDS) {
                    if (pass == 0)
                        cap++;
                    else
                        q->v[q->n++] = x;
                }
        }
        if (cap == 0)
            return 1;
        if (pass == 0 && (q->v = jj_alloc_raw(g->a, cap * sizeof(uint32_t))) == NULL)
            return 0;
    }
    return 1;
}

/* a <= b, or a < b, tested before the loop: one check for the same pair, and none for constants. 0: no room for the node. */
static int check_before(JGraph *g, JLoop *L, uint32_t a, uint32_t b, uint32_t strict, uint32_t blame)
{
    uint32_t p;
    int32_t ca, cb;

    if (a == b && !strict)
        return 1;
    if (i32_const(g, a, &ca) && i32_const(g, b, &cb) && (strict ? ca < cb : ca <= cb))
        return 1;
    /* b - 1 against b, the way a loop that counts down begins. The difference left the code unless it fits */
    if (strict && jj_at(g, a)->op == J_ISUB && jj_at(g, a)->in[0] == b && i32_const(g, jj_at(g, a)->in[1], &ca) && ca > 0)
        return 1;
    for (p = g->b.v[L->preheader].first; p != JN_NONE; p = jj_at(g, p)->next)
        if (jj_at(g, p)->op == J_CHECK_LE && jj_at(g, p)->in[0] == a && jj_at(g, p)->in[1] == b && jj_at(g, p)->aux >= strict)
            return 1;
    return new_node(g, L->preheader, J_CHECK_LE, R_NONE, a, b, strict, L->snap, JX_HOIST, blame) != JN_NONE;
}

/*
 * A loop that counts down: `i` goes down by one from a value it had before the loop, and i >= 0 holds where it is used. Then i never
 * exceeds its first value, which is compared with the count once.
 */
static void counted_down(JGraph *g, JLoop *L, uint32_t loop, uint32_t phi, uint32_t init, uint32_t stepn, const Bounds *q, uint32_t blame)
{
    uint32_t i;

    if ((jj_at(g, stepn)->op == J_ISUB || jj_at(g, stepn)->op == J_IADD) && not_negative(g, jj_at(g, stepn)->block, phi)) {
        jj_at(g, stepn)->op = jj_at(g, stepn)->op == J_ISUB ? J_ISUBW : J_IADDW;
        jj_at(g, stepn)->snap = JN_NONE;
    }
    if (L->nohoist || jj_at(g, stepn)->op == J_ISUBW || jj_at(g, stepn)->op == J_IADDW) {
        /* a step that may wrap round from the smallest number to the largest would break "never exceeds": it was proven not to above */
        if (L->nohoist || !not_negative(g, jj_at(g, stepn)->block, phi))
            return;
    }
    for (i = 0; i < q->n; i++) {
        uint32_t x = q->v[i], cnt = jj_at(g, x)->in[1];

        if (jj_at(g, x)->op != J_CHECK_BOUNDS || jj_at(g, x)->in[0] != phi || !invariant(g, cnt, loop) || !not_negative(g, jj_at(g, x)->block, phi))
            continue;
        if (!check_before(g, L, init, cnt, 1, blame))
            return;
        drop_check(g, x);
    }
}

/* How often the loop has gone round before the current turn: at most hi - lo + add. */
typedef struct Trip {
    uint32_t hi, lo;
    int32_t add;
    int late;                       /* known from the second turn on */
} Trip;

/* The constant that phi `c` of the loop's header changes by on every turn, or 0. */
static int32_t phi_step(JGraph *g, uint32_t c)
{
    JNode *x = jj_at(g, c), *s;
    int32_t by;

    if (x->op != J_PHI || x->rep != R_I32 || x->in[1] != 2)
        return 0;
    s = jj_at(g, g->pool.v[x->in[0] + 1]);
    if ((s->op != J_IADD && s->op != J_IADDW && s->op != J_ISUB && s->op != J_ISUBW) || s->in[0] != c || !i32_const(g, s->in[1], &by) ||
        by == INT32_MIN)
        return 0;
    return s->op == J_IADD || s->op == J_IADDW ? by : -by;
}

#define MAX_WRAPS 16

/* What a test that holds in the current turn, or held in the last one, says about the number of turns. `wraps`: counters that may go round. */
static int trip_test(JGraph *g, uint32_t loop, const JNode *c, int taken, int late, const uint32_t *wraps, uint32_t nwraps, Trip *t)
{
    static const uint8_t swap[] = { [JCC_LT] = JCC_GT, [JCC_LE] = JCC_GE, [JCC_GT] = JCC_LT, [JCC_GE] = JCC_LE };
    uint32_t a = c->in[0], m = c->in[1], phi, init, k;
    int cc = (int)c->aux, q = 0;
    int32_t by;

    if (c->op != J_ICMP || (cc != JCC_LT && cc != JCC_LE && cc != JCC_GT && cc != JCC_GE))
        return 0;
    if (!invariant(g, m, loop)) {
        if (!invariant(g, a, loop))
            return 0;
        k = a; a = m; m = k;
        cc = swap[cc];
    }
    if (!taken)
        cc = cc == JCC_LT ? JCC_GE : cc == JCC_LE ? JCC_GT : cc == JCC_GT ? JCC_LE : JCC_LT;
    phi = a;
    if (jj_at(g, a)->op != J_PHI) {
        if (jj_ninputs(jj_at(g, a)) < 2 || (jj_at(g, a)->op != J_IADD && jj_at(g, a)->op != J_IADDW && jj_at(g, a)->op != J_ISUB &&
                                             jj_at(g, a)->op != J_ISUBW))
            return 0;
        phi = jj_at(g, a)->in[0];           /* the value of the next turn is tested */
        q = 1;
    }
    if (jj_at(g, phi)->op != J_PHI || jj_at(g, phi)->block != g->loops.v[loop].header || (by = phi_step(g, phi)) == 0 || (by != 1 && by != -1) ||
        (q && g->pool.v[jj_at(g, phi)->in[0] + 1] != a))
        return 0;
    for (k = 0; k < nwraps; k++)
        if (wraps[k] == phi)
            return 0;
    q -= late;
    init = g->pool.v[jj_at(g, phi)->in[0]];
    if (by > 0 && (cc == JCC_LT || cc == JCC_LE)) {
        t->hi = m;
        t->lo = init;
        t->add = cc == JCC_LT ? -q - 1 : -q;
    } else if (by < 0 && (cc == JCC_GT || cc == JCC_GE)) {
        t->hi = init;
        t->lo = m;
        t->add = cc == JCC_GT ? -q - 1 : -q;
    } else {
        return 0;
    }
    t->late = late;
    return 1;
}

/* The number of turns when block `b` runs. */
static int trips(JGraph *g, uint32_t loop, uint32_t at, const uint32_t *wraps, uint32_t nwraps, Trip *t)
{
    JLoop *L = &g->loops.v[loop];
    int late;

    for (late = 0; late < 2; late++) {
        uint32_t b = late ? L->latch : at, k;

        for (k = 0; k < JJ_MAX_BLOCKS && b != JN_NONE && b != L->header; k++) {
            uint32_t d = g->b.v[b].idom;
            JNode *x, *c;
            int taken;

            if (d == JN_NONE || !in_loop(g, d, loop))
                break;
            x = jj_at(g, g->b.v[d].last);
            if (x->op == J_BRANCH && g->b.v[b].npreds == 1) {
                taken = g->b.v[d].succ[0] == b;
                c = jj_at(g, x->in[0]);
                while (c->op == J_BNOT) {
                    c = jj_at(g, c->in[0]);
                    taken ^= 1;
                }
                if (trip_test(g, loop, c, taken, late, wraps, nwraps, t))
                    return 1;
            }
            b = d;
        }
    }
    return 0;
}

static uint32_t pre_const(JGraph *g, JLoop *L, int32_t v)
{
    uint32_t n = new_node(g, L->preheader, J_CONST_I32, R_I32, JN_NONE, JN_NONE, (uint32_t)v, JN_NONE, 0, 0);

    if (n != JN_NONE)
        jj_at(g, n)->type = JT_INT;
    return n;
}

/* a + c or a - c in front of the loop, which is not entered by this code when the result is no int. */
static uint32_t pre_sum(JGraph *g, JLoop *L, int op, uint32_t a, uint32_t c, uint32_t blame)
{
    uint32_t p;

    if (a == JN_NONE || c == JN_NONE)
        return JN_NONE;
    for (p = g->b.v[L->preheader].first; p != JN_NONE; p = jj_at(g, p)->next) {
        JNode *x = jj_at(g, p);
        int32_t u, v;

        if (x->op == op && x->in[0] == a && (x->in[1] == c || (i32_const(g, x->in[1], &u) && i32_const(g, c, &v) && u == v)))
            return p;
    }
    p = new_node(g, L->preheader, op, R_I32, a, c, 0, L->snap, JX_HOIST2, blame);
    if (p != JN_NONE)
        jj_at(g, p)->type = JT_INT;
    return p;
}

/* The largest value of init + turns + add: a node, JN_NONE for none, and a constant. */
static int last_value(JGraph *g, JLoop *L, uint32_t init, int32_t off, const Trip *t, uint32_t *n, int32_t *rest, uint32_t blame)
{
    uint32_t hi = t->hi, lo = t->lo, r;
    int64_t c = (int64_t)off + t->add;
    int32_t v;

    if (i32_const(g, lo, &v))
        c -= v, lo = JN_NONE;
    if (hi == lo && hi != JN_NONE)
        hi = lo = JN_NONE;
    if (hi != JN_NONE && i32_const(g, hi, &v) && lo == JN_NONE)
        c += v, hi = JN_NONE;
    if (i32_const(g, init, &v))
        c += v, init = JN_NONE;
    if (init != JN_NONE && init == lo) {
        /* the counter itself */
        init = lo = JN_NONE;
    }
    if (c < -(1 << 30) || c > 1 << 30)
        return 0;
    r = hi;
    if (lo != JN_NONE && (r = pre_sum(g, L, J_ISUB, hi, lo, blame)) == JN_NONE)
        return 0;
    if (init != JN_NONE)
        r = r == JN_NONE ? init : pre_sum(g, L, J_IADD, init, r, blame);
    if (r == JN_NONE && (init != JN_NONE || hi != JN_NONE))
        return 0;
    *n = r;
    *rest = (int32_t)c;
    return 1;
}

static int test_before(JGraph *g, JLoop *L, uint32_t a, uint32_t b, uint32_t strict, uint32_t blame)
{
    uint32_t n0 = g->n.n;

    if (a == JN_NONE || b == JN_NONE || !check_before(g, L, a, b, strict, blame))
        return 0;
    if (g->n.n != n0)
        g->reason[n0] = JX_HOIST2;
    return 1;
}

/* n + c < cnt, tested before the loop */
static int below_before(JGraph *g, JLoop *L, uint32_t n, int32_t c, uint32_t cnt, uint32_t blame)
{
    if (n == JN_NONE)
        return test_before(g, L, pre_const(g, L, c), cnt, 1, blame);
    if (c == 0 || c == -1)
        return test_before(g, L, n, cnt, c == 0, blame);
    return test_before(g, L, pre_sum(g, L, J_IADD, n, pre_const(g, L, c), blame), cnt, 1, blame);
}

/* The product of a node and a positive constant, in front of the loop. */
static uint32_t pre_product(JGraph *g, JLoop *L, uint32_t a, int32_t by, uint32_t blame)
{
    return by == 1 || a == JN_NONE ? a : pre_sum(g, L, J_IMUL, a, pre_const(g, L, by), blame);
}

/*
 * The same for an index that changes by another constant than one: the count of turns times that is how far it gets. In the direction it moves
 * the last one is tested, in the other the first.
 */
static int strides(JGraph *g, JLoop *L, uint32_t init, int32_t off, int32_t by, const Trip *t, uint32_t cnt, uint32_t blame)
{
    uint32_t hi = t->hi, lo = t->lo, r, low;
    int32_t k = by < 0 ? -by : by, v;
    int64_t c = t->add;

    if (i32_const(g, lo, &v))
        c -= v, lo = JN_NONE;
    if (hi == lo)
        hi = lo = JN_NONE;
    if (hi != JN_NONE && lo == JN_NONE && i32_const(g, hi, &v))
        c += v, hi = JN_NONE;
    if (c < -(1 << 20) || c > 1 << 20)
        return 0;
    r = hi;
    if (lo != JN_NONE && (r = pre_sum(g, L, J_ISUB, hi, lo, blame)) == JN_NONE)
        return 0;
    if (r != JN_NONE && (r = pre_product(g, L, r, k, blame)) == JN_NONE)
        return 0;
    c *= k;
    if (t->late) {
        /* the first turn is not among those: its index is tested on both sides */
        if (by > 0 ? !below_before(g, L, init, off, cnt, blame) : !test_before(g, L, pre_const(g, L, -off), init, 0, blame))
            return 0;
    }
    if (by > 0) {
        /* 0 <= init + off and init + off + turns * by < cnt */
        if (!(i32_const(g, init, &v) && (int64_t)v + off >= 0)) {
            low = pre_const(g, L, -off);
            if (!test_before(g, L, low, init, 0, blame))
                return 0;
        }
        if (i32_const(g, init, &v) && r != JN_NONE)
            c += v;
        else
            r = r == JN_NONE ? init : pre_sum(g, L, J_IADD, init, r, blame);
        /* a start near the greatest int: the constant part alone may be more than one */
        if (c + off > 1 << 30)
            return 0;
        return r != JN_NONE && below_before(g, L, r, (int32_t)(c + off), cnt, blame);
    }
    /* turns * k <= init + off and init + off < cnt */
    if (c - off < -(1 << 28) || c - off > 1 << 28)
        return 0;
    if (r == JN_NONE)
        r = pre_const(g, L, (int32_t)(c - off));
    else if (c - off != 0)
        r = pre_sum(g, L, J_IADD, r, pre_const(g, L, (int32_t)(c - off)), blame);
    return test_before(g, L, r, init, 0, blame) && below_before(g, L, init, off, cnt, blame);
}

/*
 * Indices that go up by one on every turn, from any value: how far they get is known from the loop's counter, whatever that is. The first and the
 * last are tested before the loop. An index a constant away from such a variable is as good. A loop that is left early may never get there:
 * the test then fails, and the loop is compiled without it. An index that is the sum of such a variable and a value from outside starts at
 * another place.
 */
static int from_outside(JGraph *g, uint32_t loop, uint32_t n, uint32_t *ix, uint32_t *plus)
{
    const JNode *y = jj_at(g, n);
    int k;

    if (y->op != J_IADD && y->op != J_IADDW)
        return 0;
    for (k = 0; k < 2; k++)
        if (invariant(g, y->in[k], loop) && jj_at(g, y->in[1 - k])->op == J_PHI) {
            *plus = y->in[k];
            *ix = y->in[1 - k];
            return 1;
        }
    return 0;
}

static void indexed(JGraph *g, uint32_t loop, const Bounds *q, const uint32_t *wraps, uint32_t nwraps, uint32_t blame)
{
    JLoop *L = &g->loops.v[loop];
    uint32_t i, c, zero = JN_NONE;
    int any = 0;

    if (L->nohoist || L->noindex)
        return;
    for (i = 0; i < q->n; i++) {
        uint32_t x = q->v[i], ix = jj_at(g, x)->in[0], cnt = jj_at(g, x)->in[1], init, n, plus = JN_NONE, part[2] = { ix, JN_NONE };
        int32_t off = 0, by, rest;
        JNode *y = jj_at(g, ix);
        Trip t;
        int k;

        if (jj_at(g, x)->op != J_CHECK_BOUNDS || !invariant(g, cnt, loop) || invariant(g, ix, loop))
            continue;
        if (y->op != J_PHI && !from_outside(g, loop, ix, &ix, &plus)) {
            if ((y->op != J_IADD && y->op != J_IADDW && y->op != J_ISUB && y->op != J_ISUBW) || !i32_const(g, y->in[1], &off) || off < -4096 || off > 4096)
                continue;
            if (y->op == J_ISUB || y->op == J_ISUBW)
                off = -off;
            ix = y->in[0];
            if (from_outside(g, loop, ix, &n, &plus)) {
                part[1] = off >= 0 ? ix : JN_NONE;
                ix = n;
            }
        }
        y = jj_at(g, ix);
        if (y->op != J_PHI || y->block != L->header || (by = phi_step(g, ix)) == 0 || by > 256 || by < -256 || !trips(g, loop, jj_at(g, x)->block, wraps, nwraps, &t))
            continue;
        init = g->pool.v[y->in[0]];
        if (plus != JN_NONE && !(i32_const(g, init, &k) && k == 0))
            init = pre_sum(g, L, J_IADD, plus, init, blame);
        else if (plus != JN_NONE)
            init = plus;
        if (init == JN_NONE)
            return;
        if (by != 1) {
            uint32_t s = g->pool.v[jj_at(g, ix)->in[0] + 1], a = jj_at(g, x)->in[0];
            Trip u;

            if (!strides(g, L, init, off, by, &t, cnt, blame))
                return;
            drop_check(g, x);
            /* the index is one, so the sum that makes it exists, and so does the next value from there on: it is at most a step further */
            if ((jj_at(g, a)->op == J_IADD || jj_at(g, a)->op == J_ISUB) && a != s && trips(g, loop, jj_at(g, a)->block, wraps, nwraps, &u) && u.late <= t.late) {
                jj_at(g, a)->op = jj_at(g, a)->op == J_IADD ? J_IADDW : J_ISUBW;
                jj_at(g, a)->snap = JN_NONE;
            }
            if (by < 0 && (jj_at(g, s)->op == J_IADD || jj_at(g, s)->op == J_ISUB) && trips(g, loop, jj_at(g, s)->block, wraps, nwraps, &u) && u.late <= t.late) {
                jj_at(g, s)->op = jj_at(g, s)->op == J_IADD ? J_IADDW : J_ISUBW;
                jj_at(g, s)->snap = JN_NONE;
            }
            continue;
        }
        if (!last_value(g, L, init, off, &t, &n, &rest, blame))
            continue;
        if (off < 0 || !(i32_const(g, init, &by) && by >= 0) && !(jj_at(g, init)->flags & NF_NONNEG)) {
            uint32_t low;

            if (off >= 0 && zero == JN_NONE)
                zero = pre_const(g, L, 0);
            low = off < 0 ? pre_const(g, L, -off) : zero;
            if (!test_before(g, L, low, init, 0, blame))
                return;
        }
        if (!below_before(g, L, n, rest, cnt, blame))
            return;
        if (t.late && !below_before(g, L, init, off, cnt, blame))
            return;
        drop_check(g, x);
        any = 1;
        /* the index is one, so the sums that make it exist */
        for (k = 0; k < 2 && plus != JN_NONE; k++) {
            uint32_t a = part[k];
            Trip u;

            if (a != JN_NONE && (jj_at(g, a)->op == J_IADD || jj_at(g, a)->op == J_ISUB) && trips(g, loop, jj_at(g, a)->block, wraps, nwraps, &u) &&
                u.late <= t.late) {
                jj_at(g, a)->op = jj_at(g, a)->op == J_IADD ? J_IADDW : J_ISUBW;
                jj_at(g, a)->snap = JN_NONE;
            }
        }
    }
    /* the sums exist, too, when the last one does */
    for (c = g->b.v[L->header].first; any && c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
        uint32_t s, n;
        int32_t rest;
        Trip t;

        if (phi_step(g, c) != 1)
            continue;
        s = g->pool.v[jj_at(g, c)->in[0] + 1];
        if (jj_at(g, s)->op != J_IADD || !trips(g, loop, jj_at(g, s)->block, wraps, nwraps, &t) || t.late ||
            !last_value(g, L, g->pool.v[jj_at(g, c)->in[0]], 1, &t, &n, &rest, blame) || n == JN_NONE)
            continue;
        if (!test_before(g, L, n, pre_const(g, L, rest > 0 ? INT32_MAX - rest : INT32_MAX), 0, blame))
            return;
        jj_at(g, s)->op = J_IADDW;
        jj_at(g, s)->snap = JN_NONE;
    }
}

/*
 * Counted loops. `i` starts at a known value of at least 0 and grows by a positive constant; i < m holds where it is used.
 *   - i + 1 cannot overflow.
 *   - with m the element count the index is in range; with another value that does not change, m <= count is checked once.
 * A loop that tests at its end proves i < m for the second turn on: the first value is then checked before the loop.
 */
static void counted(JGraph *g, uint32_t loop)
{
    JLoop *L = &g->loops.v[loop];
    uint32_t c, i, blame = g->snaps.v[L->snap].fn << 16 | g->snaps.v[L->snap].pc, wraps[MAX_WRAPS], nwraps = 0;
    int full = 0;
    Bounds q;

    if (!find_bounds(g, loop, &q))
        return;
    /* counters whose step nobody checks: they may go round until something below proves the opposite */
    for (c = g->b.v[L->header].first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next)
        if (jj_at(g, c)->rep == R_I32 && jj_at(g, c)->in[1] == 2) {
            int op = jj_at(g, g->pool.v[jj_at(g, c)->in[0] + 1])->op;

            if (op == J_IADDW || op == J_ISUBW) {
                if (nwraps == MAX_WRAPS)
                    full = 1;
                else
                    wraps[nwraps++] = c;
            }
        }
    for (c = g->b.v[L->header].first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
        uint32_t init, stepn, latch_m;
        int32_t start, step;
        int wraps;

        if (jj_at(g, c)->rep != R_I32 || jj_at(g, c)->in[1] != 2)
            continue;
        init = g->pool.v[jj_at(g, c)->in[0]];
        stepn = g->pool.v[jj_at(g, c)->in[0] + 1];
        if (jj_at(g, stepn)->in[0] != c || jj_ninputs(jj_at(g, stepn)) < 2 || !i32_const(g, jj_at(g, stepn)->in[1], &step))
            continue;
        switch (jj_at(g, stepn)->op) {
        case J_IADD: case J_IADDW: break;
        case J_ISUB: case J_ISUBW: step = step == INT32_MIN ? 0 : -step; break;
        default: continue;
        }
        if (step == -1) {
            counted_down(g, L, loop, c, init, stepn, &q, blame);
            continue;
        }
        if (step <= 0 || !i32_const(g, init, &start) || start < 0)
            continue;
        latch_m = less_than(g, L->latch, stepn, JN_NONE, L->header);
        if (latch_m != JN_NONE && !invariant(g, latch_m, loop))
            latch_m = JN_NONE;
        /* i + 1 <= m: the sum exists */
        wraps = !(step == 1 && start < INT32_MAX &&
                  (latch_m != JN_NONE || less_than(g, jj_at(g, stepn)->block, c, JN_NONE, JN_NONE) != JN_NONE));
        if (jj_at(g, stepn)->op == J_IADD) {
            if (!wraps) {
                jj_at(g, stepn)->op = J_IADDW;
                jj_at(g, stepn)->snap = JN_NONE;
            }
        } else if (wraps) {
            continue;                       /* may go round to the negative numbers */
        }
        jj_at(g, c)->flags |= NF_NONNEG;
        for (i = 0; i < q.n; i++) {
            uint32_t x = q.v[i], b = jj_at(g, x)->block, cnt, m;

            if (jj_at(g, x)->op != J_CHECK_BOUNDS || jj_at(g, x)->in[0] != c)
                continue;
            cnt = jj_at(g, x)->in[1];
            /* the count may change in the loop, but the same one was compared with here */
            if (less_than(g, b, c, cnt, JN_NONE) != JN_NONE) {
                drop_check(g, x);
                continue;
            }
            if (!invariant(g, cnt, loop) || L->nohoist)
                continue;
            m = less_than(g, b, c, JN_NONE, L->header);
            if (m == JN_NONE || !invariant(g, m, loop)) {
                /* the test is at the end of the loop */
                m = latch_m;
                if (m == JN_NONE)
                    continue;
                if (!check_before(g, L, init, cnt, 1, blame))
                    return;
            }
            if (!check_before(g, L, m, cnt, 0, blame))
                return;
            drop_check(g, x);
        }
    }
    if (!full)
        indexed(g, loop, &q, wraps, nwraps, blame);
}

/* x + 1 where a branch says x < m, outside the pattern above. */
static void small_steps(JGraph *g)
{
    uint32_t i, c;
    int32_t v;

    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c);

            if (n->op == J_IADD && i32_const(g, n->in[1], &v) && v == 1 &&
                less_than(g, n->block, n->in[0], JN_NONE, JN_NONE) != JN_NONE) {
                n->op = J_IADDW;
                n->snap = JN_NONE;
            }
        }
}

/* ---- what values an int can have ---- */

void jj_range(JGraph *g, uint32_t n, int64_t *lo, int64_t *hi, int depth)
{
    const JNode *x = jj_at(g, n);
    int64_t a, b, c, d;
    int32_t v;

    *lo = INT32_MIN;
    *hi = INT32_MAX;
    if (x->op == J_CONST_I32) {
        *lo = *hi = (int32_t)x->aux;
        return;
    }
    if (x->flags & NF_NONNEG)
        *lo = 0;
    if (x->op == J_CLZ) {
        *lo = 0;
        *hi = 32;
        return;
    }
    if (x->op == J_CHARCODE || x->op == J_ICLAMP8 || (x->op == J_LOAD_TA && x->aux <= TA_U16)) {
        int k = x->op == J_CHARCODE ? TA_U16 : x->op == J_ICLAMP8 ? TA_U8 : (int)x->aux;

        *lo = k == TA_I8 ? -128 : k == TA_I16 ? -32768 : 0;
        *hi = k == TA_I8 ? 127 : k == TA_I16 ? 32767 : k == TA_U16 ? 0xffff : 0xff;
        return;
    }
    if (depth == 0)
        return;
    switch (x->op) {
    case J_IAND:
        /* a mask bounds it whatever the other side is */
        jj_range(g, x->in[0], &a, &b, depth - 1);
        jj_range(g, x->in[1], &c, &d, depth - 1);
        if (a >= 0 && c >= 0) {
            *lo = 0;
            *hi = b < d ? b : d;
        } else if (a >= 0 || c >= 0) {
            *lo = 0;
            *hi = a >= 0 ? b : d;
        }
        return;
    case J_ISAR:
        if (!i32_const(g, x->in[1], &v))
            return;
        jj_range(g, x->in[0], &a, &b, depth - 1);
        *lo = a >> (v & 31);
        *hi = b >> (v & 31);
        return;
    case J_ISHR:
        if (i32_const(g, x->in[1], &v) && (v & 31) != 0) {
            *lo = 0;
            *hi = (int64_t)(0xffffffffu >> (v & 31));
        }
        return;
    case J_IADD: case J_ISUB: case J_IADDW: case J_ISUBW: case J_IMUL: case J_IMULW:
        jj_range(g, x->in[0], &a, &b, depth - 1);
        jj_range(g, x->in[1], &c, &d, depth - 1);
        if (x->op == J_IADD || x->op == J_IADDW) {
            a += c;
            b += d;
        } else if (x->op == J_ISUB || x->op == J_ISUBW) {
            a -= d;
            b -= c;
        } else {
            int64_t t[4] = { a * c, a * d, b * c, b * d };
            int k;

            a = b = t[0];
            for (k = 1; k < 4; k++) {
                a = t[k] < a ? t[k] : a;
                b = t[k] > b ? t[k] : b;
            }
        }
        if (a >= INT32_MIN && b <= INT32_MAX) {
            *lo = a;
            *hi = b;
        }
        return;
    default:
        return;
    }
}

/* The nodes a snapshot names see the sign of a zero, except for the operands `a` and `b` of the instruction itself, which is redone. */
static void zero_seen(JGraph *g, uint8_t *z, uint32_t s, uint32_t a, uint32_t b)
{
    uint32_t j, f, na = 0, nb = 0;

    for (; s != JN_NONE; s = g->snaps.v[s].parent) {
        const JSnap *q = &g->snaps.v[s];

        for (j = 0; j < q->n; j++) {
            uint32_t v = g->ents.v[q->first + j].node;

            if (v == a && na++ == 0)
                continue;
            if (v == b && nb++ == 0)
                continue;
            z[v] = 1;
        }
        for (j = 0; j < q->nv; j++) {
            const JSnapV *v = &g->vsnaps.v[q->vfirst + j];

            for (f = 0; f < v->n; f++)
                z[g->pool.v[v->first + f]] = 1;
        }
    }
}

/*
 * Products of ints that cannot leave the range of an int. What is left to look at is -0, which an int is not: it does not matter where every
 * user of the product takes it for 0. Of a sum that is so unless both sides are -0.
 */
static void small_products(JGraph *g)
{
    uint8_t *z = jj_alloc(g->a, 2 * ((size_t)g->n.n + 1)), *fit;
    uint32_t i, c, n = 0;
    int round, again = 1;

    if (z == NULL)
        return;
    fit = z + g->n.n + 1;               /* 1: -0 does not matter; 2: and there is none */
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            const JNode *x = jj_at(g, c);
            int64_t a, b, e, f, m;

            if (x->op != J_IMUL)
                continue;
            jj_range(g, x->in[0], &a, &b, 5);
            jj_range(g, x->in[1], &e, &f, 5);
            m = (-a > b ? -a : b) * (-e > f ? -e : f);
            fit[c] = (a >= 0 && e >= 0) || (a > 0 || b < 0) * (e > 0 || f < 0) ? 2 : 1;
            if (m > INT32_MAX)
                fit[c] |= 4;                /* may leave the range: that is still tested */
            n++;
        }
    if (n == 0)
        return;
    for (round = 0; again && round < 5; round++) {
        again = 0;
        memset(z, 0, g->n.n + 1);
        for (i = 0; i < g->order.n; i++)
            for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
                const JNode *x = jj_at(g, c);
                uint32_t *in = jj_inputs(g, x), k, nin = jj_ninputs(x), a = JN_NONE, b = JN_NONE;

                switch (x->op) {
                case J_IADD: case J_ISUB: case J_IADDW: case J_ISUBW: case J_IMULW: case J_IAND: case J_IOR: case J_IXOR: case J_ISHL: case J_ISAR:
                case J_ISHR: case J_ICMP: case J_CHECK_BOUNDS: case J_CHECK_LE:
                    a = in[0];
                    b = in[1];
                    if (x->op == J_IADD && jj_at(g, a)->op == J_IMUL && jj_at(g, b)->op == J_IMUL && (fit[b] & 3) != 2)
                        z[a] = 1;
                    if (x->op == J_ISUB)
                        z[a] = 1;
                    break;
                default:
                    for (k = 0; k < nin; k++)
                        z[in[k]] = 1;
                }
                if (x->snap != JN_NONE && ((jj_ops[x->op].flags & OF_CHECK) || g->reason[c] == JX_CATCH) && (fit[c] == 0 || fit[c] & 4))
                    zero_seen(g, z, x->snap, a, b);
            }
        for (i = 0; i < g->n.n; i++)
            if ((fit[i] & 3) == 1 && z[i]) {
                fit[i] = 0;
                again = 1;
            }
    }
    if (again)
        return;
    for (i = 0; i < g->n.n; i++)
        if (fit[i] & 4) {
            jj_at(g, i)->aux = 1;
        } else if (fit[i] != 0) {
            jj_at(g, i)->op = J_IMULW;
            jj_at(g, i)->snap = JN_NONE;
        }
}

/* ---- dead nodes and uses ---- */

typedef struct MarkSnap { uint32_t full, pos; uint8_t seen; } MarkSnap;     /* how often all of a snapshot is needed, and how often only its functions; what was marked of it */
typedef struct Mark { JGraph *g; uint32_t *stack; uint32_t n; MarkSnap *snap; } Mark;

static void mark(Mark *m, uint32_t n)
{
    JNode *x;

    if (n == JN_NONE)
        return;
    x = jj_at(m->g, n);
    if (!(x->flags & NF_USED)) {
        x->flags |= NF_USED;
        m->stack[m->n++] = n;
    }
}

/* Is it needed although nothing uses its value? */
static int is_root(const JNode *n)
{
    const JJOpInfo *oi = &jj_ops[n->op];

    if (n->op == J_VOBJ)
        return 0;
    if (oi->wr & E_KEEP || (oi->flags & OF_TERM))
        return 1;
    if (!(oi->flags & OF_CHECK))
        return 0;
    if (n->op == J_CHECK_OBJ && n->aux == 1)
        return 1;
    if (n->flags & NF_KNOWN)
        return 0;
    switch (n->op) {
    case J_IADD: case J_ISUB: case J_IMUL: case J_INEG: case J_IDIV: case J_IMOD: case J_F64_TO_I32: case J_CHECK_NONNEG:
        return 0;               /* the exit is about the form of the result, not about the program */
    default:
        return 1;
    }
}

/* Every node a snapshot chain names. A call only needs the functions, for a backtrace. Many checks share a snapshot, and more share its callers':
   each is gone through once, and count_snaps notes the uses. */
static void mark_snap(Mark *m, uint32_t s, int full)
{
    JGraph *g = m->g;
    uint32_t i, k;

    if (full)
        m->snap[s].full++;
    else
        m->snap[s].pos++;
    for (; s != JN_NONE && m->snap[s].seen < 1 + full; s = g->snaps.v[s].parent) {
        JSnap *q = &g->snaps.v[s];

        m->snap[s].seen = (uint8_t)(1 + full);
        mark(m, q->callee);
        if (!full)
            continue;
        mark(m, q->thisv);
        for (i = 0; i < q->n; i++)
            mark(m, g->ents.v[q->first + i].node);
        for (i = 0; i < q->nv; i++) {
            JSnapV *v = &g->vsnaps.v[q->vfirst + i];
            for (k = 0; k < v->n; k++)
                mark(m, g->pool.v[v->first + k]);
        }
    }
}

static inline void add_uses(JGraph *g, uint32_t n, uint32_t by)
{
    if (n != JN_NONE)
        g->uses[n] += by;
}

/* The uses in snapshots, one for each time a snapshot is needed. A caller's is made before those of the functions called from there. */
static void count_snaps(Mark *m)
{
    JGraph *g = m->g;
    uint32_t s, i, k;

    for (s = g->snaps.n; s-- > 0;) {
        const JSnap *q = &g->snaps.v[s];
        uint32_t f = m->snap[s].full, p = m->snap[s].pos;

        if ((f | p) == 0)
            continue;
        if (q->parent != JN_NONE) {
            m->snap[q->parent].full += f;
            m->snap[q->parent].pos += p;
        }
        add_uses(g, q->callee, f + p);
        if (f == 0)
            continue;
        add_uses(g, q->thisv, f);
        for (i = 0; i < q->n; i++)
            add_uses(g, g->ents.v[q->first + i].node, f);
        for (i = 0; i < q->nv; i++) {
            const JSnapV *v = &g->vsnaps.v[q->vfirst + i];
            for (k = 0; k < v->n; k++)
                add_uses(g, g->pool.v[v->first + k], f);
        }
    }
}

static void mark_all(JGraph *g)
{
    Mark m;
    uint32_t i, c;
    int k, nin;

    m.g = g;
    m.n = 0;
    m.stack = jj_alloc_raw(g->a, (g->n.n + 1) * sizeof(uint32_t));
    m.snap = jj_alloc(g->a, (g->snaps.n + 1) * sizeof(MarkSnap));
    g->nuses = g->n.n + 1;
    g->uses = jj_alloc(g->a, g->nuses * sizeof(uint32_t));
    if (g->a->oom)
        return;
    for (i = 0; i < g->n.n; i++)
        jj_at(g, i)->flags &= (uint8_t)~NF_USED;
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next)
            if (is_root(jj_at(g, c)) && !(jj_at(g, c)->flags & NF_USED)) {
                jj_at(g, c)->flags |= NF_USED;
                m.stack[m.n++] = c;
            }
    while (m.n > 0) {
        uint32_t id = m.stack[--m.n], *in;
        JNode *n = jj_at(g, id);
        const JJOpInfo *oi = &jj_ops[n->op];

        in = jj_inputs(g, n);
        for (k = 0, nin = jj_ninputs(n); k < nin; k++) {
            add_uses(g, in[k], 1);
            mark(&m, in[k]);
        }
        if (n->snap != JN_NONE)
            mark_snap(&m, n->snap, ((oi->flags & OF_CHECK) && !(n->flags & NF_KNOWN)) || g->reason[id] == JX_CATCH);
    }
    count_snaps(&m);
}

/* Unlink what nothing needs. */
static void sweep(JGraph *g)
{
    uint32_t i, c, p, next;

    for (i = 0; i < g->order.n; i++) {
        JBlock *b = &g->b.v[g->order.v[i]];

        for (p = JN_NONE, c = b->first; c != JN_NONE; c = next) {
            next = jj_at(g, c)->next;
            if ((jj_at(g, c)->flags & NF_USED) && jj_at(g, c)->op != J_NOP) {
                p = c;
                continue;
            }
            if (p == JN_NONE)
                b->first = next;
            else
                jj_at(g, p)->next = next;
        }
        b->last = p;
    }
}

static int is_bitop(int op)
{
    return op == J_IAND || op == J_IOR || op == J_IXOR || op == J_ISHL || op == J_ISAR || op == J_ISHR || op == J_IROR;
}

/* Sums whose users look at the low 32 bits only do not need their overflow exit. Uses come after their definition in the block order,
   except for the back edges into PHIs, which need the exact value anyway. */
static void truncate_sums(JGraph *g)
{
    uint32_t i, c, *nodes = jj_alloc(g->a, (g->n.n + 1) * sizeof(uint32_t)), n = 0;
    int k, nin;

    if (nodes == NULL)
        return;
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *x = jj_at(g, c);
            uint32_t s, j;

            nodes[n++] = c;
            if (x->op == J_PHI)
                for (k = 0; k < (int)x->in[1]; k++)
                    jj_at(g, g->pool.v[x->in[0] + k])->flags |= NF_EXACT;
            if (!(jj_ops[x->op].flags & OF_CHECK) && g->reason[c] != JX_CATCH)
                continue;
            for (s = x->snap; s != JN_NONE; s = g->snaps.v[s].parent) {
                JSnap *q = &g->snaps.v[s];

                for (j = 0; j < q->n; j++)
                    jj_at(g, g->ents.v[q->first + j].node)->flags |= NF_EXACT;
                for (j = 0; j < q->nv; j++) {
                    JSnapV *v = &g->vsnaps.v[q->vfirst + j];
                    uint32_t f;
                    for (f = 0; f < v->n; f++)
                        jj_at(g, g->pool.v[v->first + f])->flags |= NF_EXACT;
                }
            }
        }
    while (n-- > 0) {
        JNode *x = jj_at(g, nodes[n]);
        uint32_t *in;

        if ((x->op == J_IADD || x->op == J_ISUB) && !(x->flags & NF_EXACT)) {
            x->op = x->op == J_IADD ? J_IADDW : J_ISUBW;
            x->flags |= NF_TRUNC;
            x->snap = JN_NONE;
        }
        if (is_bitop(x->op) || (x->flags & NF_TRUNC))
            continue;
        in = jj_inputs(g, x);
        for (k = 0, nin = jj_ninputs(x); k < nin; k++)
            if (k != 2 || x->op != J_STORE_TA || x->aux >= TA_F32 || x->aux == TA_U8C)     /* an array of ints takes the low bits */
                jj_at(g, in[k])->flags |= NF_EXACT;
    }
}

/* How many values a string joined of primitives has, 0: it is not one. */
static int joined(JGraph *g, uint32_t n)
{
    enum { PRIM = JT_NUM | JT_STR | JT_UNDEF | JT_NULL | JT_BOOL };
    JNode *x = jj_at(g, n);
    uint32_t *in, k;

    if (x->op != J_CALL_P)
        return 0;
    if (x->aux >= JH_JOIN3 && x->aux <= JH_JOIN5)
        return (int)(x->aux - JH_JOIN3) + 3;
    if (x->aux == JH_JOINN)
        return (int)x->in[1] - 2;
    if (x->aux != JH_BINARY || x->type != JT_STR)
        return 0;
    in = jj_inputs(g, x);
    if (jj_at(g, in[2])->op != J_CONST || g->consts.v[jj_at(g, in[2])->aux] != REG_BIN_ADD)
        return 0;
    for (k = 0; k < 2; k++)
        if (jj_at(g, in[k])->type & ~PRIM)
            return 0;
    return 2;
}

/* The value it was given, looked at. */
static int is_same(const JNode *x) { return x->op == J_CHECK_PRIM || x->op == J_CHECK_TEXT; }

/*
 * `v += x` where `v` is a variable of an outer function and a string: one helper makes the string and stores it. The variable takes the only
 * count of the new string, so that it is not parked in between, and the old one is let go without a call of its own.
 */
static void add_to_vars(JGraph *g)
{
    uint32_t i, c, s, a, at, *in;
    int k;

    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            const JNode *st, *ld;

            if (joined(g, c) != 2)
                continue;
            for (s = jj_at(g, c)->next, k = 0; s != JN_NONE && k < 8; s = jj_at(g, s)->next, k++)
                if (jj_ops[jj_at(g, s)->op].rd != 0 || jj_ops[jj_at(g, s)->op].wr != 0 || !(jj_ops[jj_at(g, s)->op].flags & OF_PURE) || jj_at(g, s)->snap != JN_NONE)
                    break;
            if (s == JN_NONE || jj_at(g, s)->op != J_STORE_VAR || jj_at(g, s)->in[1] != c)
                continue;
            st = jj_at(g, s);
            for (a = jj_inputs(g, jj_at(g, c))[0]; is_same(jj_at(g, a)); a = jj_inputs(g, jj_at(g, a))[0])
                ;
            ld = jj_at(g, a);
            if (ld->op != J_LOAD_VAR || ld->in[0] != st->in[0] || ld->aux != st->aux || jj_at(g, st->in[0])->rep != R_PTR ||
                (st->aux != 0 && st->aux != (uint32_t)g->lay->off_varref_value))
                continue;
            at = g->pool.n;
            for (k = 0; k < 2; k++) {
                in = jj_inputs(g, jj_at(g, c));
                if (!jj_push(g->a, &g->pool, in[k]))
                    return;
            }
            if (!jj_push(g->a, &g->pool, jj_at(g, s)->in[0]))
                return;
            jj_at(g, c)->op = J_CALL_V;
            jj_at(g, c)->in[0] = at;
            jj_at(g, c)->in[1] = 3;
            jj_at(g, c)->aux = jj_at(g, s)->aux == 0 ? JH_ADD_VAR : JH_ADD_CELL;
            jj_at(g, s)->op = J_NOP;
            jj_at(g, s)->in[0] = jj_at(g, s)->in[1] = JN_NONE;
        }
}

/* Does the state `s` or one around it name `n`? */
static int snap_names(JGraph *g, uint32_t s, uint32_t n)
{
    uint32_t i, k;

    for (; s != JN_NONE; s = g->snaps.v[s].parent) {
        const JSnap *q = &g->snaps.v[s];

        if (q->callee == n || q->thisv == n)
            return 1;
        for (i = 0; i < q->n; i++)
            if (g->ents.v[q->first + i].node == n)
                return 1;
        for (i = 0; i < q->nv; i++) {
            const JSnapV *v = &g->vsnaps.v[q->vfirst + i];

            if (v->node == n)
                return 1;
            for (k = 0; k < v->n; k++)
                if (g->pool.v[v->first + k] == n)
                    return 1;
        }
    }
    return 0;
}

/* Is `c`, a sum of add_to_vars, the only one that ever sees what the variable held before, and does nobody look at what it makes? */
static int own_sum(JGraph *g, uint32_t c)
{
    enum { MOST = 4 };
    uint32_t v[MOST], n = 0, a = jj_inputs(g, jj_at(g, c))[0], i, x, b = jj_at(g, c)->block;
    int j, k, behind;

    for (;; a = jj_inputs(g, jj_at(g, a))[0]) {
        if (n == MOST || jj_at(g, a)->block != b)
            return 0;
        v[n++] = a;
        if (!is_same(jj_at(g, a)))
            break;
    }
    for (i = 0; i < g->order.n; i++)
        for (behind = 1, x = g->b.v[g->order.v[i]].first; x != JN_NONE; x = jj_at(g, x)->next) {
            const JNode *y = jj_at(g, x);
            uint32_t *in = jj_inputs(g, jj_at(g, x));
            int nin = jj_ninputs(jj_at(g, x)), mine = x == c;

            for (k = 0; k < (int)n; k++)
                mine |= x == v[k];
            if (x == v[n - 1])
                behind = 0;                 /* from the load to the sum an exit may take the old string along: it is not changed any more then */
            for (j = 0; j < nin; j++) {
                if (in[j] == c)
                    return 0;
                for (k = 0; k < (int)n; k++)
                    if (in[j] == v[k] && (!mine || j != 0))
                        return 0;
            }
            if (y->snap != JN_NONE) {
                if (snap_names(g, y->snap, c))
                    return 0;
                for (k = 0; behind && k < (int)n; k++)
                    if (snap_names(g, y->snap, v[k]))
                        return 0;
            }
            if (x == c)
                behind = 1;
        }
    return 1;
}

/* A variable read in a loop: the value is an object or a number, which a test in the same block says before a sum can run. */
static int no_string(JGraph *g, uint32_t n)
{
    uint32_t c;

    if (!(jj_at(g, n)->type & JT_STR))
        return 1;
    for (c = jj_at(g, n)->next; c != JN_NONE; c = jj_at(g, c)->next) {
        const JNode *x = jj_at(g, c);

        if ((x->op == J_CHECK_OBJ || x->op == J_UNBOX_I32 || x->op == J_UNBOX_F64) && x->in[0] == n)
            return 1;
        if (jj_ops[x->op].flags & (OF_CALL | OF_JCALL))
            return 0;
    }
    return 0;
}

/*
 * `v += x` in a loop that runs no code but its own and reads `v` for the sums only: the string a turn made is made longer in the next one.
 * It cannot be known here what `v` holds when the loop begins, so the first turn makes a string.
 */
static void own_strings(JGraph *g)
{
    enum { MOST = 8 };
    uint32_t k, i, c, v[MOST], n, j;

    for (k = 0; k < g->loops.n; k++) {
        JLoop *L = &g->loops.v[k];

        if (L->latch == JN_NONE || L->preheader == JN_NONE)
            continue;
        for (i = 0, n = 0; i < g->order.n && n <= MOST; i++) {
            if (!in_loop(g, g->order.v[i], k))
                continue;
            for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
                const JNode *x = jj_at(g, c);

                if (x->op == J_CALL_V && (x->aux == JH_ADD_VAR || x->aux == JH_ADD_CELL) && n < MOST)
                    v[n++] = c;
                else if ((jj_ops[x->op].flags & (OF_CALL | OF_JCALL)) && (x->op != J_CALL_P || x->aux == JH_PARK || x->aux == JH_LEAVE))
                    n = MOST + 1;
                if (n > MOST)
                    break;
            }
        }
        if (n == 0 || n > MOST)
            continue;
        for (j = 0; j < n && own_sum(g, v[j]); j++)
            ;
        for (i = 0; j == n && i < g->order.n; i++) {
            if (!in_loop(g, g->order.v[i], k))
                continue;
            for (c = g->b.v[g->order.v[i]].first; c != JN_NONE && j == n; c = jj_at(g, c)->next) {
                uint32_t q, a;

                if (jj_at(g, c)->op != J_LOAD_VAR && jj_at(g, c)->op != J_FR_LD)
                    continue;
                for (q = 0; q < n; q++) {
                    for (a = jj_inputs(g, jj_at(g, v[q]))[0]; is_same(jj_at(g, a)); a = jj_inputs(g, jj_at(g, a))[0])
                        ;
                    if (a == c)
                        break;
                }
                if (q == n && !no_string(g, c))
                    j = 0;
            }
        }
        if (j != n || new_node(g, L->preheader, J_CALL_V, R_TAG, g->pool.n, 0, JH_OWN_NONE, JN_NONE, JX_TYPE, 0) == JN_NONE)
            continue;
        for (j = 0; j < n; j++)
            jj_at(g, v[j])->aux = jj_at(g, v[j])->aux == JH_ADD_VAR ? JH_OWN_VAR : JH_OWN_CELL;
    }
}

/* How often the state `s` with those around it holds `n`, as count_snaps counts it. */
static uint32_t snap_holds(JGraph *g, uint32_t s, uint32_t n)
{
    uint32_t i, k, m = 0;

    for (; s != JN_NONE; s = g->snaps.v[s].parent) {
        const JSnap *q = &g->snaps.v[s];

        m += (q->callee == n) + (q->thisv == n);
        for (i = 0; i < q->n; i++)
            m += g->ents.v[q->first + i].node == n;
        for (i = 0; i < q->nv; i++) {
            const JSnapV *v = &g->vsnaps.v[q->vfirst + i];

            for (k = 0; k < v->n; k++)
                m += g->pool.v[v->first + k] == n;
        }
    }
    return m;
}

/*
 * a[i] + b[j] + c[k]: the checks of a later piece leave the code with the string joined so far, and only for them is it made. They take the state from
 * before the first join instead, and the interpreter joins again: nothing was changed in between. Returns whether a check got another state; the uses
 * are to be counted again then.
 */
static int join_later(JGraph *g)
{
    enum { MANY = 24, CHECKS = 64 };
    struct { uint32_t node, snap, from; } js[MANY];
    uint32_t check[CHECKS], i, c, k, q;
    int made = 0;

    for (i = 0; i < g->order.n; i++) {
        uint32_t last = JN_NONE, njs = 0, nchecks = 0;

        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c);
            const JJOpInfo *oi = &jj_ops[n->op];
            uint32_t snap = last;

            if (joined(g, c) == 0) {
                if (oi->wr != 0 || (n->op == J_CALL_P && n->aux == JH_STR_ADD)) {
                    last = JN_NONE;
                    njs = nchecks = 0;
                } else if ((oi->flags & OF_CHECK) && !(n->flags & NF_KNOWN) && n->snap != JN_NONE) {
                    last = n->snap;
                    if (njs != 0 && nchecks < CHECKS)
                        check[nchecks++] = c;
                }
                continue;
            }
            for (k = 0; k < 2 && n->aux == JH_BINARY; k++) {
                uint32_t part = jj_inputs(g, n)[k], held = 0;

                for (q = 0; q < njs && js[q].node != part; q++)
                    ;
                if (q == njs || js[q].snap == JN_NONE)
                    continue;
                for (uint32_t t = js[q].from; t < nchecks; t++)
                    held += snap_holds(g, jj_at(g, check[t])->snap, part);
                if (held + 1 != g->uses[part])
                    continue;
                for (uint32_t t = js[q].from; t < nchecks && held != 0; t++)
                    if (snap_holds(g, jj_at(g, check[t])->snap, part)) {
                        jj_at(g, check[t])->snap = js[q].snap;
                        made = 1;
                    }
                snap = js[q].snap;
                if (nchecks != 0)
                    last = jj_at(g, check[nchecks - 1])->snap;
            }
            if (njs < MANY) {
                js[njs].node = c;
                js[njs].snap = snap;
                js[njs++].from = nchecks;
            }
        }
    }
    return made;
}

/* a + b + c with strings: the string in the middle is not made when nothing else needs it. */
static void join_strings(JGraph *g)
{
    uint32_t i, c, last[2], v[JJ_JOIN_MAX], start;
    int k, j, n, m;

    for (i = 0; i < g->order.n; i++)
        for (last[0] = last[1] = JN_NONE, c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            m = joined(g, c);
            if (m == 0) {
                if (jj_ops[jj_at(g, c)->op].wr != 0)
                    last[0] = last[1] = JN_NONE;
                continue;
            }
            if (m == 2) {
                uint32_t in[2] = { jj_inputs(g, jj_at(g, c))[0], jj_inputs(g, jj_at(g, c))[1] };
                int with = 0, gone[2];

                for (n = 0, k = 0; k < 2; k++) {
                    int part = (in[k] == last[0] || in[k] == last[1]) && in[k] != JN_NONE && g->uses[in[k]] == 1 ? joined(g, in[k]) : 0;

                    if (part + n + (k == 0) > JJ_JOIN_MAX)
                        part = 0;
                    gone[k] = part != 0;
                    if (part == 0) {
                        v[n++] = in[k];
                        continue;
                    }
                    for (j = 0; j < part; j++)
                        v[n++] = jj_inputs(g, jj_at(g, in[k]))[j + (jj_at(g, in[k])->aux == JH_JOINN ? 2 : 0)];
                    with = 1;
                }
                if (with) {
                    uint32_t sub = jj_inputs(g, jj_at(g, c))[2];

                    start = g->pool.n;
                    /* the first two operands of a call that passes the others in memory say nothing here */
                    for (k = 0; k < 2 && n > 5; k++)
                        if (!jj_push(g->a, &g->pool, sub))
                            return;
                    for (k = 0; k < n; k++)
                        if (!jj_push(g->a, &g->pool, v[k]))
                            return;
                    for (k = 0; k < 2; k++)
                        if (gone[k])
                            jj_at(g, in[k])->op = J_NOP;
                    jj_at(g, c)->in[0] = start;
                    jj_at(g, c)->in[1] = (uint32_t)(n > 5 ? n + 2 : n);
                    jj_at(g, c)->aux = n > 5 ? JH_JOINN : (uint32_t)(JH_JOIN3 + n - 3);
                }
            }
            last[1] = last[0];
            last[0] = c;
        }
}

/*
 * A string that a loop builds up, as `s += c`: when no other value of the loop can name what `s` was before, the string is made longer where
 * it is, in place of making a new one each turn (jh_str_add). The values that `s` goes through are the PHI of the loop, the sums, and the PHIs
 * that join ways through its body. They may be used by each other and by the states of exits, and none of them where a later sum may already
 * have run.
 */
#define GROW_MAX 12
typedef struct Grow {
    JGraph *g;
    uint32_t v[GROW_MAX], n;        /* the values */
    uint8_t *after;                 /* for each block and sum: it can run behind the sum in the same turn */
    uint32_t *pos, npos;
} Grow;

static int grow_at(const Grow *w, uint32_t n)
{
    uint32_t i;

    for (i = 0; i < w->n; i++)
        if (w->v[i] == n)
            return (int)i;
    return -1;
}

/* The sum `n` appends part of a string that was cut out just before it and that nothing else uses: the part need not become a string. */
static void short_cut(JGraph *g, uint32_t n)
{
    uint32_t cut = jj_inputs(g, jj_at(g, n))[1], c;
    JNode *x = jj_at(g, cut);

    if (x->op != J_CALL_W || x->aux != JH_SUBSTR || g->uses[cut] != 1 || x->block != jj_at(g, n)->block)
        return;
    for (c = x->next; c != n; c = jj_at(g, c)->next)
        if (c == JN_NONE || !(jj_ops[jj_at(g, c)->op].flags & OF_PURE) || (jj_ops[jj_at(g, c)->op].flags & OF_CALL))
            return;
    x->aux = JH_SUBSTR_HERE;
}

static int is_append(JGraph *g, uint32_t n) { return joined(g, n) == 2 && jj_at(g, n)->aux == JH_BINARY; }

/* Whether value `k` is still what it was at a place: `at` in block `b` (the end of the block: JN_NONE). */
static int grow_holds(const Grow *w, uint32_t k, uint32_t b, uint32_t at)
{
    JGraph *g = w->g;
    uint32_t i, nb = g->b.n, d = w->v[k], db = jj_at(g, d)->block;

    for (i = 0; i < w->n; i++) {
        uint32_t s = w->v[i], sb = jj_at(g, s)->block;

        if (jj_at(g, s)->op != J_CALL_P || s == d)
            continue;
        /* made behind the sum: it is the sum's own string or a later one */
        if (w->after[i * nb + db] || (db == sb && w->pos[d] > w->pos[s]))
            continue;
        if (w->after[i * nb + b] || (b == sb && (at == JN_NONE || w->pos[at] > w->pos[s])))
            return 0;
    }
    return 1;
}

static int grow_snap(const Grow *w, uint32_t s, uint32_t b, uint32_t at)
{
    JGraph *g = w->g;
    uint32_t i, j;
    int k;

#define SEEN(x) do { if ((x) != JN_NONE && (k = grow_at(w, x)) >= 0 && !grow_holds(w, (uint32_t)k, b, at)) return 0; } while (0)
    for (; s != JN_NONE; s = g->snaps.v[s].parent) {
        const JSnap *q = &g->snaps.v[s];

        SEEN(q->callee);
        SEEN(q->thisv);
        for (i = 0; i < q->n; i++)
            SEEN(g->ents.v[q->first + i].node);
        for (i = 0; i < q->nv; i++) {
            const JSnapV *v = &g->vsnaps.v[q->vfirst + i];

            SEEN(v->node);
            for (j = 0; j < v->n; j++)
                SEEN(g->pool.v[v->first + j]);
        }
    }
#undef SEEN
    return 1;
}

static int grow_one(JGraph *g, uint32_t loop, uint32_t phi, Grow *w, uint32_t *stack)
{
    JLoop *L = &g->loops.v[loop];
    JBlock *h = &g->b.v[L->header];
    uint32_t i, c, k, sums = 0, nb = g->b.n, *in = jj_inputs(g, jj_at(g, phi)), pre, id;
    int j;

    if (jj_at(g, phi)->in[1] != 2 || h->npreds != 2)
        return 0;
    pre = g->pool.v[h->preds] == L->preheader ? 0 : 1;
    if (g->pool.v[h->preds + pre] != L->preheader)
        return 0;
    w->n = 1;
    w->v[0] = phi;
    /* from the value for the next turn back to the PHI; everything on the way belongs to this loop itself */
    for (i = 0; i < w->n; i++) {
        uint32_t from = i == 0 ? in[pre ^ 1] : w->v[i];
        JNode *x = jj_at(g, from);

        if (i == 0) {
            if (from == phi)
                return 0;
            w->v[w->n++] = from;
            continue;
        }
        if (g->b.v[x->block].loop != loop + 1 || x->rep != R_TAG)
            return 0;
        if (x->op == J_PHI) {
            if (x->block == L->header)
                return 0;
            for (k = 0; k < x->in[1]; k++) {
                id = jj_inputs(g, x)[k];
                if (grow_at(w, id) < 0) {
                    if (w->n == GROW_MAX)
                        return 0;
                    w->v[w->n++] = id;
                }
            }
        } else if (is_append(g, from) || is_same(x)) {
            id = jj_inputs(g, x)[0];
            if (grow_at(w, id) < 0) {
                if (w->n == GROW_MAX)
                    return 0;
                w->v[w->n++] = id;
            }
            sums += !is_same(x);
        } else {
            return 0;
        }
    }
    if (sums == 0)
        return 0;
    /* what can run behind each sum before the loop begins its next turn */
    memset(w->after, 0, (size_t)w->n * nb);
    for (i = 0; i < w->n; i++) {
        uint32_t sp = 0, b = jj_at(g, w->v[i])->block;
        uint8_t *a = w->after + i * nb;

        if (jj_at(g, w->v[i])->op != J_CALL_P)
            continue;
        for (;;) {
            for (k = 0; k < 2; k++) {
                uint32_t t = g->b.v[b].succ[k];

                if (t != JN_NONE && t != L->header && !a[t]) {
                    a[t] = 1;
                    stack[sp++] = t;
                }
            }
            if (sp == 0)
                break;
            b = stack[--sp];
        }
    }
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *x = jj_at(g, c);
            uint32_t *ip = jj_inputs(g, x);
            int nin = jj_ninputs(x), mine = grow_at(w, c);

            for (j = 0; j < nin; j++) {
                int v = grow_at(w, ip[j]);

                if (v < 0)
                    continue;
                if (x->op == J_PHI) {
                    if (mine < 0 && in_loop(g, x->block, loop))
                        return 0;
                    if (!grow_holds(w, (uint32_t)v, g->pool.v[g->b.v[x->block].preds + j], JN_NONE))
                        return 0;
                    continue;
                }
                if (in_loop(g, x->block, loop) && (mine < 0 || j != 0))
                    return 0;
                if (!grow_holds(w, (uint32_t)v, x->block, c))
                    return 0;
            }
            if (x->snap != JN_NONE && !grow_snap(w, x->snap, x->block, c))
                return 0;
        }
    if (jj_at(g, in[pre])->op != J_CONST) {
        uint32_t at = g->pool.n, init = in[pre];

        if (!jj_push(g->a, &g->pool, init))
            return 0;
        if (g->n.n >= w->npos || (id = new_node(g, L->preheader, J_CALL_P, R_TAG, at, 1, JH_STR_KEEP, JN_NONE, JX_TYPE, 0)) == JN_NONE)
            return 0;
        w->pos[id] = w->pos[g->b.v[L->preheader].last];
        jj_at(g, id)->type = jj_at(g, init)->type;
        jj_inputs(g, jj_at(g, phi))[pre] = id;
    }
    for (i = 0; i < w->n; i++)
        if (jj_at(g, w->v[i])->op == J_CALL_P) {
            jj_at(g, w->v[i])->aux = JH_STR_ADD;
            short_cut(g, w->v[i]);
        }
    return 1;
}

static void grow_strings(JGraph *g)
{
    Grow w;
    uint32_t k, c, i, p = 0, *stack;

    memset(&w, 0, sizeof(w));
    w.g = g;
    for (k = 0; k < g->loops.n; k++) {
        if (g->loops.v[k].latch == JN_NONE || g->loops.v[k].preheader == JN_NONE)
            continue;
        for (c = g->b.v[g->loops.v[k].header].first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
            uint32_t *in = jj_inputs(g, jj_at(g, c)), n = jj_at(g, c)->in[1];

            if (jj_at(g, c)->rep != R_TAG || n != 2 || !(jj_at(g, c)->type & JT_STR) || !((jj_at(g, in[0])->type & jj_at(g, in[1])->type) & JT_STR) ||
                (jj_at(g, in[0])->op != J_CALL_P && jj_at(g, in[1])->op != J_CALL_P && jj_at(g, in[0])->op != J_PHI && jj_at(g, in[1])->op != J_PHI))
                continue;
            if (w.pos == NULL) {
                w.npos = g->n.n + 32;           /* a node is added for a loop that does not begin with a constant */
                w.pos = jj_alloc(g->a, w.npos * sizeof(uint32_t));
                w.after = jj_alloc(g->a, (size_t)GROW_MAX * g->b.n + 1);
                stack = jj_alloc(g->a, (g->b.n + 1) * sizeof(uint32_t));
                if (w.pos == NULL || w.after == NULL || stack == NULL)
                    return;
                for (i = 0; i < g->order.n; i++) {
                    uint32_t q;

                    for (q = g->b.v[g->order.v[i]].first; q != JN_NONE; q = jj_at(g, q)->next)
                        w.pos[q] = ++p;
                }
            }
            grow_one(g, k, c, &w, stack);
        }
    }
}

/*
 * An int that a loop carries to the next turn only to make a double of it there, as `prev` in `prev * a + cur * b; prev = cur`: when the new
 * value is made a double in the loop anyway, that is what is carried. Exits still get an int.
 */
static void carry_doubles(JGraph *g)
{
    uint32_t i, c, k, n = g->n.n, *to = NULL, *conv = NULL, made = 0;
    uint8_t *other = NULL;

    for (i = 0; i < g->loops.n && !(to != NULL); i++)
        if (g->loops.v[i].latch != JN_NONE)
            for (c = g->b.v[g->loops.v[i].header].first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next)
                if (jj_at(g, c)->rep == R_I32 && jj_at(g, c)->in[1] == 2) {
                    to = jj_alloc(g->a, n * sizeof(uint32_t) + 4);
                    conv = jj_alloc(g->a, n * sizeof(uint32_t) + 4);
                    other = jj_alloc(g->a, n + 1);
                    break;
                }
    if (to == NULL || conv == NULL || other == NULL)
        return;
    /* conv: a value as a double, plus one; other: it is used as something else, too */
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *x = jj_at(g, c);
            uint32_t *in = jj_inputs(g, x);
            int nin = jj_ninputs(x), q;

            for (q = 0; q < nin; q++)
                if (x->op != J_I32_TO_F64)
                    other[in[q]] = 1;
                else if (conv[in[q]] == 0)
                    conv[in[q]] = c + 1;
        }
    for (i = 0; i < g->loops.n; i++) {
        JLoop *L = &g->loops.v[i];

        if (L->latch == JN_NONE)
            continue;
        for (c = g->b.v[L->header].first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
            uint32_t next, first, q, at;
            JNode m;

            if (c >= n || jj_at(g, c)->rep != R_I32 || jj_at(g, c)->in[1] != 2 || other[c] || conv[c] == 0)
                continue;
            first = g->pool.v[jj_at(g, c)->in[0]];
            next = g->pool.v[jj_at(g, c)->in[0] + 1];
            if (next >= n || conv[next] == 0 || next == c || g->pool.v[g->b.v[L->header].preds + 1] != L->latch ||
                !in_loop(g, jj_at(g, conv[next] - 1)->block, i) || !jj_dominates(g, jj_at(g, conv[next] - 1)->block, L->latch))
                continue;
            at = g->pool.n;
            q = new_node(g, g->pool.v[g->b.v[L->header].preds], J_I32_TO_F64, R_F64, first, JN_NONE, 0, JN_NONE, 0, 0);
            if (q == JN_NONE || !jj_push(g->a, &g->pool, q) || !jj_push(g->a, &g->pool, conv[next] - 1))
                return;
            jj_at(g, q)->type = JT_DBL;
            m = *jj_at(g, c);
            m.rep = R_F64;
            m.type = JT_DBL;
            m.flags = NF_TRUNC;
            m.in[0] = at;
            q = g->n.n;
            if (q >= JJ_MAX_NODES || !jj_push(g->a, &g->n, m))
                return;
            g->reason[q] = 0;
            g->blame[q] = 0;
            jj_at(g, c)->next = q;
            to[c] = q + 1;
            made++;
        }
    }
    if (made == 0)
        return;
    /* the doubles made of the old ones are the new ones, and snapshots name those as well */
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next)
            if (jj_at(g, c)->op == J_I32_TO_F64 && jj_at(g, c)->in[0] < n && to[jj_at(g, c)->in[0]] != 0 && c < n)
                to[c] = to[jj_at(g, c)->in[0]];
#define TO(x) do { if ((x) < n && to[x] != 0) (x) = to[x] - 1; } while (0)
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *x = jj_at(g, c);
            uint32_t *in = jj_inputs(g, x);
            int nin = jj_ninputs(x), q;

            for (q = 0; q < nin; q++)
                if (x->op != J_I32_TO_F64)
                    TO(in[q]);
        }
    for (i = 0; i < g->snaps.n; i++) {
        TO(g->snaps.v[i].thisv);
        for (k = 0; k < g->snaps.v[i].n; k++)
            TO(g->ents.v[g->snaps.v[i].first + k].node);
        for (k = 0; k < g->snaps.v[i].nv; k++) {
            JSnapV *v = &g->vsnaps.v[g->snaps.v[i].vfirst + k];

            for (c = 0; c < v->n; c++)
                TO(g->pool.v[v->first + c]);
        }
    }
#undef TO
}

/* ---- a loop per case ---- */

/*
 * A branch in a loop on something that is the same in every turn, such as which of two classes the receiver of a call has: the loop is made
 * twice, one for each way, and the branch goes in front of them. In each, what was behind the branch is run in every turn, so it can be moved
 * out of the loop, and tests that say the same are gone. The blocks of the old loop are left; both loops are new ones, so that a block still
 * comes after the one that dominates it.
 */
#define UNSW_NODES 400
#define UNSW_BLOCKS 48
#define UNSW_GRAPH 9000

typedef struct UnswEdges { uint32_t v[2 * UNSW_BLOCKS], n; } UnswEdges;

typedef struct Unsw {
    JGraph *g;
    uint32_t loop, n0, nb0;         /* the graph's nodes and blocks before */
    uint32_t blk[UNSW_BLOCKS], nblk;
    uint8_t *at;                    /* per old block: its place in blk plus one, or 0 */
    uint32_t base;                  /* what is tested in front of the loops */
    int flip;                       /* the branch wants it negated */
    uint32_t *map[2];               /* per old node: the new one plus one */
    uint32_t *smap[2], ns0;         /* per old snapshot */
    uint32_t to[2][UNSW_BLOCKS];    /* the new blocks, or JN_NONE */
    int8_t way[2][UNSW_BLOCKS];     /* the one way a branch goes, or -1 */
    int bad;
} Unsw;

static int unsw_in(const Unsw *u, uint32_t n)
{
    return n < u->n0 && u->at[jj_at(u->g, n)->block] != 0 && !jj_is_const(jj_at(u->g, n));
}

/* The value under negations. */
static uint32_t unsw_base(JGraph *g, uint32_t c, int *flip)
{
    for (*flip = 0; jj_at(g, c)->op == J_BNOT; c = jj_at(g, c)->in[0])
        *flip ^= 1;
    return c;
}

static uint32_t unsw_node(Unsw *u, int k, uint32_t n)
{
    if (n == JN_NONE || !unsw_in(u, n))
        return n;
    if (u->map[k][n] == 0) {
        if (jj_at(u->g, n)->flags & NF_USED)
            u->bad = 1;
        return n;                           /* a snapshot that is only looked at for its functions may name what is gone */
    }
    return u->map[k][n] - 1;
}

static uint32_t unsw_snap(Unsw *u, int k, uint32_t s)
{
    JGraph *g = u->g;
    JSnap q;
    uint32_t i, j, r, at;
    int same;

    if (s == JN_NONE || s >= u->ns0)
        return s;
    if (u->smap[k][s] != 0)
        return u->smap[k][s] - 1;
    q = g->snaps.v[s];
    q.parent = unsw_snap(u, k, q.parent);
    q.callee = unsw_node(u, k, q.callee);
    q.thisv = unsw_node(u, k, q.thisv);
    same = q.parent == g->snaps.v[s].parent && q.callee == g->snaps.v[s].callee && q.thisv == g->snaps.v[s].thisv;
    for (i = 0; same && i < q.n; i++)
        same = !unsw_in(u, g->ents.v[q.first + i].node);
    for (i = 0; same && i < q.nv; i++) {
        const JSnapV *v = &g->vsnaps.v[q.vfirst + i];

        same = !unsw_in(u, v->node);
        for (j = 0; same && j < v->n; j++)
            same = g->pool.v[v->first + j] == JN_NONE || !unsw_in(u, g->pool.v[v->first + j]);
    }
    if (same) {
        u->smap[k][s] = s + 1;
        return s;
    }
    at = g->ents.n;
    for (i = 0; i < q.n; i++) {
        JSnapEnt e = g->ents.v[q.first + i];

        e.node = unsw_node(u, k, e.node);
        jj_push(g->a, &g->ents, e);
    }
    q.first = at;
    at = g->vsnaps.n;
    for (i = 0; i < q.nv; i++) {
        JSnapV v = g->vsnaps.v[q.vfirst + i];
        uint32_t p = g->pool.n;

        for (j = 0; j < v.n; j++) {
            uint32_t w = unsw_node(u, k, g->pool.v[v.first + j]);
            jj_push(g->a, &g->pool, w);
        }
        v.first = p;
        v.node = unsw_node(u, k, v.node);
        jj_push(g->a, &g->vsnaps, v);
    }
    q.vfirst = at;
    r = g->snaps.n;
    if (g->a->oom || !jj_push(g->a, &g->snaps, q)) {
        u->bad = 1;
        return s;
    }
    u->smap[k][s] = r + 1;
    return r;
}

/* Does copy `k` go from the loop's block `i` to the old block `t`? */
static int unsw_goes(const Unsw *u, int k, uint32_t i, uint32_t t)
{
    const JBlock *b = &u->g->b.v[u->blk[i]];
    int w = u->way[k][i];

    return u->to[k][i] != JN_NONE && ((b->succ[0] == t && w != 1) || (b->succ[1] == t && w != 0));
}

static uint32_t unsw_block(Unsw *u, const JBlock *like)
{
    JGraph *g = u->g;
    JBlock b = *like;

    b.first = b.last = JN_NONE;
    if (g->b.n >= JJ_MAX_BLOCKS || !jj_push(g->a, &g->b, b)) {
        u->bad = 1;
        return 0;
    }
    return g->b.n - 1;
}

/* Node `n`, put last in block `b`. */
static uint32_t unsw_add(Unsw *u, uint32_t b, JNode n, uint32_t like)
{
    JGraph *g = u->g;
    uint32_t id = g->n.n;

    n.next = JN_NONE;
    n.block = (uint16_t)b;
    if (id >= JJ_MAX_NODES || !jj_push(g->a, &g->n, n)) {
        u->bad = 1;
        return 0;
    }
    g->reason[id] = like != JN_NONE ? g->reason[like] : 0;
    g->blame[id] = like != JN_NONE ? g->blame[like] : 0;
    if (g->b.v[b].first == JN_NONE)
        g->b.v[b].first = id;
    else
        jj_at(g, g->b.v[b].last)->next = id;
    g->b.v[b].last = id;
    return id;
}

/* Which way does the branch at the end of the loop's block `i` go in copy `k`? -1: that is not known. */
static int unsw_way(Unsw *u, int k, uint32_t i)
{
    JGraph *g = u->g;
    const JNode *t = jj_at(g, g->b.v[u->blk[i]].last), *x, *o;
    int flip, val = -1;
    uint32_t c, j;

    if (t->op != J_BRANCH)
        return -1;
    c = unsw_base(g, t->in[0], &flip);
    x = jj_at(g, c);
    if (c == u->base) {
        val = k == 0;                       /* copy 0 is the one where the branch is taken */
        val ^= u->flip;
    } else if (x->op == J_BC_IS) {
        c = x->in[0];
        if (unsw_in(u, c) && u->map[k][c] != 0)
            c = u->map[k][c] - 1;
        o = jj_at(g, c);
        if (o->op == J_CONST && o->rep == R_OBJ)
            for (j = 0; j < g->in->nfobjs; j++)
                if ((uint64_t)(uintptr_t)g->in->fobjs[j].obj == (g->consts.v[o->aux] & 0xffffffffffffull))
                    val = (uint64_t)(uintptr_t)g->in->fobjs[j].bc == g->consts.v[x->aux];
    }
    return val < 0 ? -1 : (val ^ flip) ? 0 : 1;
}

/* Make copy `k` behind the new block `pre`. */
static void unsw_copy(Unsw *u, int k, uint32_t pre)
{
    JGraph *g = u->g;
    uint32_t i, j, c;

    for (i = 0; i < u->nblk; i++)
        u->to[k][i] = JN_NONE;
    for (i = 0; i < u->nblk && !u->bad && !g->a->oom; i++) {
        uint32_t b = u->blk[i], nb, at = 0, np = 0, only = 0;
        JBlock old = g->b.v[b];

        /* the ways into it that are left; the header has the one from in front and the back edge */
        for (j = 0; j < old.npreds && i != 0; j++) {
            uint32_t w = g->pool.v[old.preds + j];

            if (u->at[w] == 0 || u->at[w] > i + 1u)
                u->bad = 1;                 /* not in an order this can follow */
            else if (unsw_goes(u, k, u->at[w] - 1u, b))
                np++, only = j;
        }
        if (u->bad)
            return;
        if (i != 0 && np == 0)
            continue;
        nb = unsw_block(u, &old);
        if (u->bad)
            return;
        u->to[k][i] = nb;
        for (c = old.first; c != JN_NONE && !u->bad; c = jj_at(g, c)->next) {
            JNode n = *jj_at(g, c);
            uint32_t id;

            if (jj_is_const(&n))
                continue;                   /* one is enough */
            if (n.op == J_CHECK_CLASS && k == u->flip && jj_at(g, u->base)->op == J_ICMP && jj_at(g, u->base)->aux == JCC_EQ) {
                /* it is what was asked in front of the loop */
                const JNode *q = jj_at(g, u->base), *o = jj_at(g, q->in[0]);
                int32_t v;

                if (o->op == J_LOAD_CLASS && o->in[0] == n.in[0] && i32_const(g, q->in[1], &v) && (uint32_t)v == n.aux)
                    continue;
            }
            if (n.op == J_PHI && i != 0) {
                uint32_t start = g->pool.n;

                if (np == 1 && jj_at(g, g->pool.v[n.in[0] + only])->rep == n.rep) {
                    u->map[k][c] = unsw_node(u, k, g->pool.v[n.in[0] + only]) + 1;
                    continue;
                }
                for (j = 0; j < old.npreds; j++)
                    if (unsw_goes(u, k, u->at[g->pool.v[old.preds + j]] - 1u, b)) {
                        uint32_t w = unsw_node(u, k, g->pool.v[n.in[0] + j]);
                        jj_push(g->a, &g->pool, w);
                    }
                n.in[0] = start;
                n.in[1] = np;
            } else if (n.op == J_PHI) {
                uint32_t start = g->pool.n, v[2];

                v[0] = g->pool.v[n.in[0]];
                v[1] = g->pool.v[n.in[0] + 1];      /* the copy's own once it is there */
                jj_push(g->a, &g->pool, v[0]);
                jj_push(g->a, &g->pool, v[1]);
                n.in[0] = start;
            } else if (jj_ops[n.op].flags & OF_POOL) {
                uint32_t start = g->pool.n;

                for (j = 0; j < n.in[1]; j++) {
                    uint32_t w = unsw_node(u, k, g->pool.v[n.in[0] + j]);
                    jj_push(g->a, &g->pool, w);
                }
                n.in[0] = start;
            } else {
                for (j = 0; j < 3; j++)
                    n.in[j] = unsw_node(u, k, n.in[j]);
                if ((n.op == J_UNBOX_I32 || n.op == J_UNBOX_F64) && jj_at(g, n.in[0])->op == J_BOX && jj_at(g, jj_at(g, n.in[0])->in[0])->rep == n.rep) {
                    /* it was a value because of the other way */
                    u->map[k][c] = jj_at(g, n.in[0])->in[0] + 1;
                    continue;
                }
            }
            n.snap = unsw_snap(u, k, n.snap);
            id = unsw_add(u, nb, n, c);
            u->map[k][c] = id + 1;
        }
        if (u->bad || g->a->oom)
            return;
        u->way[k][i] = (int8_t)unsw_way(u, k, i);
        if (u->way[k][i] >= 0) {
            JNode *t = jj_at(g, g->b.v[nb].last);

            t->op = J_JUMP;
            t->in[0] = t->in[1] = t->in[2] = JN_NONE;
            t->aux = 0;
            g->b.v[nb].succ[0] = old.succ[u->way[k][i]];
            g->b.v[nb].succ[1] = JN_NONE;
        }
        at = g->pool.n;
        if (i == 0) {
            jj_push(g->a, &g->pool, pre);
            jj_push(g->a, &g->pool, JN_NONE);
            np = 2;
            g->b.v[nb].idom = pre;
        } else {
            uint32_t dom = u->to[k][u->at[g->pool.v[old.preds + only]] - 1u];

            for (j = 0; j < old.npreds; j++)
                if (unsw_goes(u, k, u->at[g->pool.v[old.preds + j]] - 1u, b)) {
                    uint32_t w = u->to[k][u->at[g->pool.v[old.preds + j]] - 1u], d = dom;

                    jj_push(g->a, &g->pool, w);
                    while (d != w && w != JN_NONE && d != JN_NONE)      /* the first block both come through */
                        if (d > w)
                            d = g->b.v[d].idom;
                        else
                            w = g->b.v[w].idom;
                    dom = d;
                }
            g->b.v[nb].idom = dom;
        }
        g->b.v[nb].preds = at;
        g->b.v[nb].npreds = np;
    }
    if (u->bad || g->a->oom)
        return;
    /* the ways out of each block, and the back edge */
    for (i = 0; i < u->nblk; i++)
        for (j = 0; j < 2 && u->to[k][i] != JN_NONE; j++) {
            uint32_t *s = &g->b.v[u->to[k][i]].succ[j];

            if (*s != JN_NONE && u->at[*s] != 0)
                *s = u->to[k][u->at[*s] - 1u];
        }
    i = u->at[g->loops.v[u->loop].latch] - 1u;
    if (u->to[k][i] == JN_NONE || g->b.v[u->to[k][i]].succ[0] != u->to[k][0]) {
        u->bad = 1;                         /* it is no loop any more */
        return;
    }
    g->pool.v[g->b.v[u->to[k][0]].preds + 1] = u->to[k][i];
    for (c = g->b.v[u->to[k][0]].first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
        uint32_t *v = &g->pool.v[jj_at(g, c)->in[0] + 1];

        *v = unsw_node(u, k, *v);
    }
}

/* A block of its own on the way from block `a` to block `b`. */
static uint32_t unsw_edge(Unsw *u, uint32_t a, uint32_t b, UnswEdges *all)
{
    JGraph *g = u->g;
    JBlock e = g->b.v[b];
    uint32_t id, at = g->pool.n, s;
    JNode j;

    e.succ[0] = b;
    e.succ[1] = JN_NONE;
    e.preds = at;
    e.npreds = 1;
    e.idom = a;
    jj_push(g->a, &g->pool, a);
    id = unsw_block(u, &e);
    memset(&j, 0, sizeof(j));
    j.op = J_JUMP;
    j.in[0] = j.in[1] = j.in[2] = j.snap = JN_NONE;
    j.flags = NF_USED;
    if (u->bad || all->n == 2 * UNSW_BLOCKS)
        u->bad = 1;
    else
        unsw_add(u, id, j, JN_NONE);
    if (u->bad)
        return a;
    all->v[all->n++] = id;
    for (s = 0; s < 2; s++)
        if (g->b.v[a].succ[s] == b)
            g->b.v[a].succ[s] = id;
    return id;
}

typedef struct UnswOut { Unsw *u; uint32_t e, *phi; int set, any; } UnswOut;

/* A value of the loop that is used behind it: the one of the copy it was left from. With `set` unset it is only noted that there is one. */
static void unsw_use(UnswOut *o, uint32_t *n)
{
    Unsw *u = o->u;
    JGraph *g = u->g;
    uint32_t old = *n, start, k, i, x = JN_NONE, id;
    JNode p;

    if (old == JN_NONE || !unsw_in(u, old))
        return;
    o->any = 1;
    if (!o->set)
        return;
    if (o->phi[old] == 0) {
        JBlock *e = &g->b.v[o->e];

        if (e->npreds == 1) {
            for (k = 0; k < 2; k++)
                for (i = 0; i < u->nblk; i++)
                    if (u->to[k][i] == g->pool.v[e->preds])
                        x = unsw_node(u, (int)k, old);
            o->phi[old] = x + 1;
        } else if (jj_at(g, old)->op == J_VOBJ) {
            /* An object that was not made: it has no value to join, only a name in the records of the ways out, whose fields are joined one by one. */
            p = *jj_at(g, old);
            p.block = (uint16_t)o->e;
            for (i = JN_NONE, k = e->first; k != JN_NONE && jj_at(g, k)->op == J_PHI; k = jj_at(g, k)->next)
                i = k;
            p.next = k;
            id = g->n.n;
            if (id >= JJ_MAX_NODES || !jj_push(g->a, &g->n, p)) {
                g->failed = 1;
                g->why = "too much code";
                return;
            }
            g->reason[id] = 0;
            g->blame[id] = 0;
            if (i == JN_NONE)
                g->b.v[o->e].first = id;
            else
                jj_at(g, i)->next = id;
            o->phi[old] = id + 1;
        } else {
            start = g->pool.n;
            for (k = 0; k < 2; k++) {
                x = unsw_node(u, (int)k, old);
                jj_push(g->a, &g->pool, x);
            }
            memset(&p, 0, sizeof(p));
            p.op = J_PHI;
            p.rep = jj_at(g, old)->rep;
            p.type = jj_at(g, old)->type;
            p.in[0] = start;
            p.in[1] = 2;
            p.in[2] = p.snap = JN_NONE;
            p.flags = NF_USED;
            p.block = (uint16_t)o->e;
            p.next = e->first;
            id = g->n.n;
            if (id >= JJ_MAX_NODES || !jj_push(g->a, &g->n, p)) {
                g->failed = 1;
                g->why = "too much code";
                return;
            }
            g->reason[id] = 0;
            g->blame[id] = 0;
            g->b.v[o->e].first = id;
            o->phi[old] = id + 1;
        }
    }
    *n = o->phi[old] - 1;
}

static void unsw_use_snap(UnswOut *o, uint32_t s, uint8_t *seen)
{
    JGraph *g = o->u->g;
    uint32_t i, j, x;

    for (; s != JN_NONE && s < o->u->ns0 && !(seen[s] & (1 + o->set)); s = g->snaps.v[s].parent) {
        JSnap q = g->snaps.v[s];

        seen[s] |= (uint8_t)(1 + o->set);
        unsw_use(o, &q.callee);
        unsw_use(o, &q.thisv);
        g->snaps.v[s].callee = q.callee;
        g->snaps.v[s].thisv = q.thisv;
        for (i = 0; i < q.n; i++) {
            x = g->ents.v[q.first + i].node;
            unsw_use(o, &x);
            g->ents.v[q.first + i].node = x;
        }
        for (i = 0; i < q.nv; i++) {
            JSnapV v = g->vsnaps.v[q.vfirst + i];

            unsw_use(o, &v.node);
            g->vsnaps.v[q.vfirst + i].node = v.node;
            for (j = 0; j < v.n; j++) {
                x = g->pool.v[v.first + j];
                unsw_use(o, &x);
                g->pool.v[v.first + j] = x;
            }
        }
    }
}

/* Every use behind the loop. A PHI that joins the ways out takes its values where it is told which way that is. */
static void unsw_outside(UnswOut *o, uint8_t *seen)
{
    Unsw *u = o->u;
    JGraph *g = u->g;
    uint32_t i, c, j, x;

    for (i = 0; i < g->order.n && !g->failed; i++) {
        uint32_t b = g->order.v[i];

        if (b >= u->nb0 || u->at[b] != 0)
            continue;
        for (c = g->b.v[b].first; c != JN_NONE && !g->failed; c = jj_at(g, c)->next) {
            JNode n = *jj_at(g, c);

            if (c >= u->n0)
                continue;
            if (n.op == J_PHI) {
                for (j = 0; j < n.in[1]; j++) {
                    uint32_t w = g->pool.v[g->b.v[b].preds + j];

                    if (w < u->nb0 && u->at[w] != 0)
                        continue;
                    x = g->pool.v[n.in[0] + j];
                    unsw_use(o, &x);
                    g->pool.v[n.in[0] + j] = x;
                }
                continue;
            }
            if (jj_ops[n.op].flags & OF_POOL) {
                for (j = 0; j < n.in[1]; j++) {
                    x = g->pool.v[n.in[0] + j];
                    unsw_use(o, &x);
                    g->pool.v[n.in[0] + j] = x;
                }
            } else {
                for (j = 0; j < 3; j++) {
                    x = n.in[j];
                    unsw_use(o, &x);
                    jj_at(g, c)->in[j] = x;
                }
            }
            unsw_use_snap(o, n.snap, seen);
        }
    }
    for (i = 0; i < g->loops.n; i++)
        if (i != u->loop && g->loops.v[i].latch != JN_NONE && !(g->loops.v[i].latch < u->nb0 && u->at[g->loops.v[i].latch] != 0))
            unsw_use_snap(o, g->loops.v[i].snap, seen);
}

/* Is it worth it? Tests and loads of things that do not change, which a branch keeps in the loop. */
static int unsw_gain(Unsw *u)
{
    JGraph *g = u->g;
    uint32_t i, c, k, n = 0;
    SlotWrites sw;

    slot_writes(g, u->loop, &sw, 0);
    for (i = 1; i < u->nblk; i++)
        for (c = g->b.v[u->blk[i]].first; c != JN_NONE && !g->b.v[u->blk[i]].cold; c = jj_at(g, c)->next) {
            JNode *x = jj_at(g, c);
            uint32_t *in = jj_inputs(g, x);
            int nin = jj_ninputs(x), ok = nin > 0 && x->op != J_PHI && ((jj_ops[x->op].flags & OF_CHECK) || jj_ops[x->op].rd != 0) &&
                                          !reads_written(g, x, u->loop, &sw);

            for (k = 0; ok && k < (uint32_t)nin; k++)
                ok = invariant(g, in[k], u->loop);
            n += (uint32_t)ok;
        }
    return n >= 2;
}

/* Blocks that only follow one another become one: `v` is the order, the first of the new blocks is `from`. The number of blocks left. */
static uint32_t unsw_join(JGraph *g, uint32_t *v, uint32_t n, uint32_t from)
{
    uint32_t i, j, k, c, p;

    for (i = 0; i < n; i++) {
        JBlock *b = &g->b.v[v[i]];

        while (v[i] >= from && b->last != JN_NONE && jj_at(g, b->last)->op == J_JUMP && b->succ[0] >= from && b->succ[0] != v[i] &&
               g->b.v[b->succ[0]].npreds == 1 && jj_at(g, g->b.v[b->succ[0]].first)->op != J_PHI &&
               g->b.v[b->succ[0]].loop == b->loop && g->b.v[b->succ[0]].cold == b->cold) {
            uint32_t s = b->succ[0];
            JBlock *t = &g->b.v[s];

            for (p = JN_NONE, c = b->first; c != b->last; c = jj_at(g, c)->next)
                p = c;
            if (p == JN_NONE)
                b->first = t->first;
            else
                jj_at(g, p)->next = t->first;
            for (c = t->first; c != JN_NONE; c = jj_at(g, c)->next)
                jj_at(g, c)->block = (uint16_t)v[i];
            b->last = t->last;
            for (j = 0; j < 2; j++) {
                b->succ[j] = t->succ[j];
                for (k = 0; b->succ[j] != JN_NONE && k < g->b.v[b->succ[j]].npreds; k++)
                    if (g->pool.v[g->b.v[b->succ[j]].preds + k] == s)
                        g->pool.v[g->b.v[b->succ[j]].preds + k] = v[i];
            }
            memcpy(b->ver, t->ver, sizeof(b->ver));
            for (j = 0; j < n; j++)
                if (g->b.v[v[j]].idom == s)
                    g->b.v[v[j]].idom = v[i];
            for (j = 0; j < g->loops.n; j++) {
                if (g->loops.v[j].latch == s)
                    g->loops.v[j].latch = v[i];
                if (g->loops.v[j].preheader == s)
                    g->loops.v[j].preheader = v[i];
            }
            for (j = 0; v[j] != s; j++)
                ;
            memmove(&v[j], &v[j + 1], (n - j - 1) * sizeof(*v));
            n--;
            if (j < i)
                i--;
        }
    }
    return n;
}

/* The number of the second loop, or 0 when nothing was done. */
static uint32_t unswitch(JGraph *g, uint32_t loop)
{
    JLoop L = g->loops.v[loop];
    uint32_t i, j, k, c, nodes = 0, nexit = 0, e = JN_NONE, br = JN_NONE, first = JN_NONE, pre[2] = { 0, 0 }, n, loops = g->loops.n, from;
    UnswEdges edges;
    UnswOut o;
    uint8_t *seen;
    JNode t;
    Unsw *u;
    JLoop M;

    if (g->n.n > UNSW_GRAPH || g->b.v[L.header].cold || g->b.v[L.header].small > 1 || g->b.v[L.header].npreds != 2 ||
        g->pool.v[g->b.v[L.header].preds] != L.preheader)
        return 0;
    /* most loops have no such branch: that is found out first */
    for (i = 0; i < g->order.n && br == JN_NONE; i++) {
        const JBlock *b = &g->b.v[g->order.v[i]];

        if (b->loop != loop + 1 || b->cold || b->last == JN_NONE || jj_at(g, b->last)->op != J_BRANCH || b->succ[0] == b->succ[1])
            continue;
        c = jj_at(g, b->last)->in[0];
        if (invariant(g, c, loop) && !jj_is_const(jj_at(g, c)) && !g->b.v[b->succ[0]].cold && !g->b.v[b->succ[1]].cold &&
            in_loop(g, b->succ[0], loop) && in_loop(g, b->succ[1], loop))
            br = b->last;
    }
    if (br == JN_NONE)
        return 0;
    u = jj_alloc(g->a, sizeof(*u));
    if (u == NULL)
        return 0;
    u->g = g;
    u->loop = loop;
    u->n0 = g->n.n;
    u->nb0 = g->b.n;
    u->ns0 = g->snaps.n;
    u->base = unsw_base(g, jj_at(g, br)->in[0], &u->flip);
    u->at = jj_alloc(g->a, g->b.n + 1);
    if (u->at == NULL)
        return 0;
    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i];
        const JBlock *bl = &g->b.v[b];
        /* a way out that only leaves the code goes with it */
        int out = bl->last != JN_NONE && bl->succ[0] == JN_NONE && bl->npreds == 1 && u->at[g->pool.v[bl->preds]] != 0;

        if (!out && !in_loop(g, b, loop))
            continue;
        if ((!out && bl->loop != loop + 1) || u->nblk == UNSW_BLOCKS || (u->nblk == 0) != (b == L.header))
            return 0;                       /* a loop in it, or not in order */
        if (first == JN_NONE)
            first = i;
        u->blk[u->nblk++] = b;
        u->at[b] = (uint8_t)u->nblk;
        for (c = bl->first; c != JN_NONE; c = jj_at(g, c)->next)
            nodes++;
    }
    /* which storage an array of numbers has is asked at each of its elements: not to ask is a gain already */
    k = jj_at(g, br)->in[0];
    k = jj_at(g, k)->op == J_ICMP && jj_at(g, jj_at(g, k)->in[0])->op == J_LOAD_STORE_KIND;
    if (nodes > UNSW_NODES || u->at[L.latch] == 0 || (!k && !unsw_gain(u)))
        return 0;
    for (i = 0; i < u->nblk; i++)
        for (j = 0; j < 2; j++) {
            uint32_t s = g->b.v[u->blk[i]].succ[j];

            if (s != JN_NONE && u->at[s] == 0)
                nexit++, e = s;
        }
    memset(&o, 0, sizeof(o));
    o.u = u;
    o.e = e;
    seen = jj_alloc(g->a, u->ns0 + 1);
    o.phi = jj_alloc(g->a, u->n0 * sizeof(uint32_t) + 4);
    for (k = 0; k < 2; k++) {
        u->map[k] = jj_alloc(g->a, u->n0 * sizeof(uint32_t) + 4);
        u->smap[k] = jj_alloc(g->a, u->ns0 * sizeof(uint32_t) + 4);
    }
    if (g->a->oom)
        return 0;
    unsw_outside(&o, seen);
    if (o.any && (nexit != 1 || g->b.v[e].npreds != 1))
        return 0;                           /* what is used behind the loop would have to be joined in several places */
    for (k = 0; k < 2 && !u->bad; k++) {
        JBlock p = g->b.v[L.preheader];

        p.idom = L.preheader;
        p.succ[0] = p.succ[1] = JN_NONE;
        p.npreds = 1;
        p.preds = g->pool.n;
        jj_push(g->a, &g->pool, L.preheader);
        pre[k] = unsw_block(u, &p);
        if (u->bad)
            break;
        t = *jj_at(g, g->b.v[L.preheader].last);
        unsw_add(u, pre[k], t, JN_NONE);
        unsw_copy(u, (int)k, pre[k]);
        if (!u->bad)
            g->b.v[pre[k]].succ[0] = u->to[k][0];
    }
    /* every way out has to be left in one of them */
    for (n = 1, i = 0; i < u->nblk && !u->bad; i++)
        for (j = 0; j < 2; j++) {
            uint32_t s = g->b.v[u->blk[i]].succ[j];

            if (s != JN_NONE && u->at[s] == 0 && !unsw_goes(u, 0, i, s) && !unsw_goes(u, 1, i, s))
                n = 0;
        }
    M = L;
    if (u->bad || n == 0 || g->a->oom || jj_at(g, g->b.v[L.preheader].last)->op != J_JUMP || !jj_push(g->a, &g->loops, M))
        return 0;                           /* what was made is in no list, so it is not there */
    /* from here on the graph changes */
    for (k = 0; k < 2; k++) {
        JLoop *q = &g->loops.v[k == 0 ? loop : loops];

        q->header = u->to[k][0];
        q->preheader = pre[k];
        q->latch = u->to[k][u->at[L.latch] - 1u];
        for (i = 0; i < u->nblk; i++)
            if (u->to[k][i] != JN_NONE && g->b.v[u->to[k][i]].loop == loop + 1)
                g->b.v[u->to[k][i]].loop = (uint16_t)((k == 0 ? loop : loops) + 1);
    }
    {
        JNode *x = jj_at(g, g->b.v[L.preheader].last), *y = jj_at(g, br);

        x->op = J_BRANCH;
        x->in[0] = y->in[0];
        x->aux = y->aux;
        x->flags = y->flags;
        g->b.v[L.preheader].succ[0] = pre[0];
        g->b.v[L.preheader].succ[1] = pre[1];
    }
    /* the blocks behind it have other ways in */
    edges.n = 0;
    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i], np = 0, at, had = g->b.v[b].npreds, preds = g->b.v[b].preds;

        if (u->at[b] != 0)
            continue;
        if (g->b.v[b].idom != JN_NONE && g->b.v[b].idom < u->nb0 && u->at[g->b.v[b].idom] != 0)
            g->b.v[b].idom = L.preheader;
        for (j = 0; j < had && u->at[g->pool.v[preds + j]] == 0; j++)
            ;
        if (j == had)
            continue;
        for (c = g->b.v[b].first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
            at = g->pool.n;
            for (j = 0; j < had; j++) {
                uint32_t w = g->pool.v[preds + j], v = g->pool.v[jj_at(g, c)->in[0] + j], x;

                if (u->at[w] == 0)
                    jj_push(g->a, &g->pool, v);
                else
                    for (k = 0; k < 2; k++)
                        if (unsw_goes(u, (int)k, u->at[w] - 1u, b)) {
                            x = unsw_node(u, (int)k, v);
                            jj_push(g->a, &g->pool, x);
                        }
            }
            jj_at(g, c)->in[0] = at;
            jj_at(g, c)->in[1] = g->pool.n - at;
        }
        for (j = 0; j < had; j++) {
            uint32_t w = g->pool.v[preds + j];

            np += u->at[w] == 0 ? 1u : (uint32_t)(unsw_goes(u, 0, u->at[w] - 1u, b) + unsw_goes(u, 1, u->at[w] - 1u, b));
        }
        at = g->pool.n;
        for (j = 0; j < np; j++)
            jj_push(g->a, &g->pool, JN_NONE);
        for (j = 0, n = at; j < had && !g->a->oom; j++) {
            uint32_t w = g->pool.v[preds + j];

            if (u->at[w] == 0)
                g->pool.v[n++] = w;
            else
                for (k = 0; k < 2; k++)
                    if (unsw_goes(u, (int)k, u->at[w] - 1u, b)) {
                        from = u->to[k][u->at[w] - 1u];
                        /* values are moved at the end of a block that goes nowhere else */
                        if (np > 1 && jj_at(g, g->b.v[from].last)->op != J_JUMP)
                            from = unsw_edge(u, from, b, &edges);
                        g->pool.v[n++] = from;
                    }
        }
        g->b.v[b].preds = at;
        g->b.v[b].npreds = np;
    }
    o.set = 1;
    if (o.any)
        unsw_outside(&o, seen);
    for (i = 0; i < u->nblk; i++) {
        uint32_t next;

        for (c = g->b.v[u->blk[i]].first; c != JN_NONE; c = next) {
            next = jj_at(g, c)->next;
            if (jj_is_const(jj_at(g, c)))
                insert_before_term(g, L.preheader, c);
        }
    }
    /* the order: both loops where the old one was */
    {
        uint32_t *v = jj_alloc(g->a, (g->order.n + 2 * u->nblk + 2 + edges.n) * sizeof(uint32_t));

        if (v == NULL || u->bad || g->a->oom) {
            g->failed = 1;
            g->why = "memory";
            return 0;
        }
        for (i = 0, n = 0; i < g->order.n; i++) {
            if (i == first)
                for (k = 0; k < 2; k++) {
                    v[n++] = pre[k];
                    for (j = 0; j < u->nblk; j++)
                        if (u->to[k][j] != JN_NONE)
                            v[n++] = u->to[k][j];
                }
            if (i == first)
                for (j = 0; j < edges.n; j++)
                    v[n++] = edges.v[j];
            if (u->at[g->order.v[i]] == 0)
                v[n++] = g->order.v[i];
        }
        n = unsw_join(g, v, n, u->nb0);
        g->order.v = v;
        g->order.cap = g->order.n + 2 * u->nblk + 2 + edges.n;
        g->order.n = n;
    }
    return loops;
}

static void one_loop(JGraph *g, uint32_t loop, int depth)
{
    uint32_t other;

    hoist(g, loop);
    if (depth < 2 && !g->failed && (other = unswitch(g, loop)) != 0) {
        g->nsplit++;
        one_loop(g, loop, depth + 1);
        one_loop(g, other, depth + 1);
        return;
    }
    if (!g->failed)
        counted(g, loop);
}

/* ---- equal nodes, once more ---- */

/*
 * Where a loop became one per case, values that two ways met for have one way left. Loads and checks behind them that differed are equal now:
 * the later one goes, in a block where nothing was written between the two. A number that is only boxed for the states that exits go back to
 * is kept there as it is.
 */
static int equal_again(JGraph *g)
{
    enum { HASH = 256 };
    uint32_t heads[HASH], wrote[E_NCLASS], i, c, k, h, e, n0 = g->n.n, at = 1, done = 0, *to, *chain, *pos, *real;

    to = jj_alloc(g->a, 4 * (n0 + 1) * sizeof(uint32_t));
    if (to == NULL)
        return 0;
    chain = to + n0 + 1;
    pos = chain + n0 + 1;
    real = pos + n0 + 1;                    /* the uses by nodes */
    for (i = 0; i < g->order.n; i++) {
        memset(heads, 0, sizeof(heads));
        memset(wrote, 0, sizeof(wrote));
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c);
            const JJOpInfo *oi = &jj_ops[n->op];
            uint32_t *in = jj_inputs(g, n);
            int q, nin = jj_ninputs(n);

            pos[c] = at++;
            for (q = 0; q < nin; q++) {
                while (in[q] != JN_NONE && to[in[q]] != 0)
                    in[q] = to[in[q]] - 1;
                if (in[q] != JN_NONE)
                    real[in[q]]++;
            }
            for (k = 0; k < E_NCLASS; k++)
                if (oi->wr >> k & 1)
                    wrote[k] = pos[c];
            if (!(oi->flags & OF_PURE) || (oi->flags & OF_POOL) || nin == 0 || jj_is_const(n) || n->op == J_PHI)
                continue;
            h = (n->op * 0x9e3779b1u ^ n->in[0] * 0x85ebca6bu ^ n->in[1] * 0xc2b2ae35u ^ n->aux * 0x165667b1u) >> 24;
            for (e = heads[h]; e != 0; e = chain[e - 1]) {
                const JNode *o = jj_at(g, e - 1);

                if (o->op != n->op || o->in[0] != n->in[0] || o->in[1] != n->in[1] || o->in[2] != n->in[2] || o->aux != n->aux ||
                    o->rep != n->rep || o->type != n->type || ((o->flags ^ n->flags) & NF_KNOWN))
                    continue;
                for (k = 0; k < E_NCLASS; k++)
                    if ((oi->rd >> k & 1) && wrote[k] > pos[e - 1])
                        break;
                if (k == E_NCLASS)
                    break;
            }
            if (e == 0) {
                chain[c] = heads[h];
                heads[h] = c + 1;
                continue;
            }
            for (q = 0; q < nin; q++)
                if (in[q] != JN_NONE)
                    real[in[q]]--;
            to[c] = e;
            n->op = J_NOP;
            n->snap = JN_NONE;
            n->in[0] = n->in[1] = n->in[2] = JN_NONE;
            done++;
        }
    }
    if (done != 0)
        replace_all(g, to, n0);
    for (i = 0; i < g->ents.n; i++) {
        uint32_t *v = &g->ents.v[i].node;
        const JNode *b;

        if (*v == JN_NONE || *v >= n0 || real[*v] != 0 || (b = jj_at(g, *v))->op != J_BOX || b->aux != 0)
            continue;
        if (jj_at(g, b->in[0])->rep == R_I32 || jj_at(g, b->in[0])->rep == R_F64) {
            *v = b->in[0];
            done++;
        }
    }
    return done != 0;
}

/* ---- sums in ints ---- */

/* Every use of a node `to` names becomes one of the node it names. */
static void replace_all(JGraph *g, const uint32_t *to, uint32_t n)
{
    uint32_t i, c, k, q;

#define TO(x) do { while ((x) < n && to[x] != 0) (x) = to[x] - 1; } while (0)
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *x = jj_at(g, c);
            uint32_t *in = jj_inputs(g, x);
            int nin = jj_ninputs(x);

            for (q = 0; q < (uint32_t)nin; q++)
                TO(in[q]);
        }
    for (i = 0; i < g->snaps.n; i++) {
        JSnap *s = &g->snaps.v[i];

        TO(s->callee);
        TO(s->thisv);
        for (k = 0; k < s->n; k++)
            TO(g->ents.v[s->first + k].node);
        for (k = 0; k < s->nv; k++) {
            JSnapV *v = &g->vsnaps.v[s->vfirst + k];

            for (c = 0; c < v->n; c++)
                TO(g->pool.v[v->first + c]);
        }
    }
#undef TO
}

/*
 * `a + b + c | 0` is computed in doubles once a sum has left the ints, but only its low 32 bits are wanted: when every term is a whole number,
 * and there are so few of them that the double would be exact, wrapping ints give the same. A term that is only known to be a number is
 * tested for being whole, and when it is not, the place is marked and the sum stays one of doubles.
 *
 * A check between the parts of the sum would need the exact partial sum for the interpreter. It goes back to an older state instead, from which
 * the interpreter adds again: that of an earlier check with nothing in between that anybody could notice.
 */
#define WRAP_WIDE 256                       /* a tested term is under 2^40, the others are under 2^32 */
#define WRAP_UNITS (1u << 20)               /* so the sum is under 2^52 */

typedef struct Wrap {
    JGraph *g;
    uint32_t n;
    uint8_t *good;                          /* per node: a sum that can be one of ints */
    uint8_t *insnap;                        /* named by a snapshot */
    uint32_t *units, *old, *total, *insum, *bits;   /* bits: uses by F64_WRAP; old: an earlier snapshot plus one; the uses, and those by sums that are good */
} Wrap;

static int is_fsum(const JNode *x) { return x->op == J_FADD || x->op == J_FSUB; }

/* The int under a double that is made of one, or JN_NONE. */
static uint32_t wrap_int(JGraph *g, uint32_t y)
{
    const JNode *x = jj_at(g, y);

    if (x->op == J_UNBOX_F64 && jj_at(g, x->in[0])->op == J_BOX) {
        y = jj_at(g, x->in[0])->in[0];
        x = jj_at(g, y);
        if (x->rep == R_I32)
            return y;
    }
    return x->op == J_I32_TO_F64 || x->op == J_U32_TO_F64 ? x->in[0] : JN_NONE;
}

static int wrap_const(JGraph *g, uint32_t y, int32_t *v)
{
    const JNode *x = jj_at(g, y);
    double d;

    if (x->op != J_CONST_F64)
        return 0;
    memcpy(&d, &g->consts.v[x->aux], 8);
    if (!(d >= -4294967296.0 && d <= 4294967296.0) || d != (double)(int64_t)d)
        return 0;
    *v = (int32_t)(uint32_t)(uint64_t)(int64_t)d;
    return 1;
}

/* How large a term may be; 0: it cannot be one. */
static uint32_t wrap_units(Wrap *w, uint32_t y)
{
    JGraph *g = w->g;
    const JNode *x = jj_at(g, y);
    const JJFn *fn;
    int32_t v;

    if (is_fsum(x))
        return w->good[y] ? w->units[y] : 0;
    if (wrap_int(g, y) != JN_NONE || wrap_const(g, y, &v))
        return 1;
    if (x->op != J_UNBOX_F64 || (x->flags & NF_KNOWN) || w->insnap[y] || w->total[y] != w->insum[y] || x->snap == JN_NONE)
        return 0;
    fn = &g->in->fns[g->blame[y] >> 16];
    return fn->fbx != NULL && !(fn->fbx[g->blame[y] & 0xffff] & 8) ? WRAP_WIDE : 0;
}

/* Does a snapshot name a sum that is good? With `drop` it is not from then on. */
static int wrap_snap(Wrap *w, uint32_t s, int drop)
{
    JGraph *g = w->g;
    uint32_t i, k, r = 0, y;

#define SEE(e) do { y = (e); if (y < w->n && w->good[y]) { r = 1; if (drop) w->good[y] = 0; } } while (0)
    for (; s != JN_NONE; s = g->snaps.v[s].parent) {
        const JSnap *q = &g->snaps.v[s];

        SEE(q->thisv);
        for (i = 0; i < q->n; i++)
            SEE(g->ents.v[q->first + i].node);
        for (i = 0; i < q->nv; i++) {
            const JSnapV *v = &g->vsnaps.v[q->vfirst + i];

            for (k = 0; k < v->n; k++)
                SEE(g->pool.v[v->first + k]);
        }
    }
#undef SEE
    return (int)r;
}

static void wrap_named(Wrap *w, uint32_t s)
{
    JGraph *g = w->g;
    uint32_t i, k;

    for (; s != JN_NONE; s = g->snaps.v[s].parent) {
        const JSnap *q = &g->snaps.v[s];

        for (i = 0; i < q->n; i++)
            w->insnap[g->ents.v[q->first + i].node] = 1;
        for (i = 0; i < q->nv; i++)
            for (k = 0; k < g->vsnaps.v[q->vfirst + i].n; k++)
                if (g->pool.v[g->vsnaps.v[q->vfirst + i].first + k] != JN_NONE)
                    w->insnap[g->pool.v[g->vsnaps.v[q->vfirst + i].first + k]] = 1;
    }
}

/* Is the whole state in the snapshot of `c` looked at? */
static int wrap_full(JGraph *g, uint32_t c)
{
    const JNode *x = jj_at(g, c);

    return x->snap != JN_NONE && (((jj_ops[x->op].flags & OF_CHECK) && !(x->flags & NF_KNOWN)) || g->reason[c] == JX_CATCH || x->op == J_EXIT ||
                                  x->op == J_POLL || x->op == J_PATCH);
}

/* A check whose snapshot can be another one. */
static int wrap_moves(JGraph *g, uint32_t c)
{
    const JNode *x = jj_at(g, c);

    return (jj_ops[x->op].flags & OF_CHECK) && !jj_ops[x->op].wr && x->op != J_PATCH && x->op != J_POLL && g->reason[c] != JX_CATCH;
}

static void wrap_older(Wrap *w)
{
    JGraph *g = w->g;
    uint32_t *end = jj_alloc(g->a, (g->b.n + 1) * sizeof(uint32_t)), i, k, c;

    if (end == NULL)
        return;
    for (i = 0; i < g->order.n; i++) {
        const JBlock *b = &g->b.v[g->order.v[i]];
        uint32_t cur = 0;                   /* plus one; end: plus one again */

        for (k = 0; k < b->npreds; k++) {
            uint32_t e = end[g->pool.v[b->preds + k]];

            if (e == 0 || (k != 0 && e - 1 != cur)) {
                cur = 0;
                break;
            }
            cur = e - 1;
        }
        for (c = b->first; c != JN_NONE; c = jj_at(g, c)->next) {
            const JNode *x = jj_at(g, c);

            if (jj_ops[x->op].wr || (jj_ops[x->op].flags & (OF_CALL | OF_JCALL))) {
                cur = 0;
            } else if (wrap_full(g, c) && wrap_moves(g, c)) {
                w->old[c] = cur;
                if (cur == 0)
                    cur = x->snap + 1;
            }
        }
        end[g->order.v[i]] = cur + 1;
    }
}

static void wrap_sums(JGraph *g)
{
    Wrap w;
    uint32_t i, c, n = g->n.n, *to, changed, round = 0, any = 0, sums = 0;
    int k, nin;

    memset(&w, 0, sizeof(w));
    w.g = g;
    w.n = n;
    to = jj_alloc(g->a, n * sizeof(uint32_t) + 4);
    w.good = jj_alloc(g->a, n + 1);
    w.insnap = jj_alloc(g->a, n + 1);
    w.units = jj_alloc(g->a, n * sizeof(uint32_t) + 4);
    w.old = jj_alloc(g->a, n * sizeof(uint32_t) + 4);
    w.total = jj_alloc(g->a, n * sizeof(uint32_t) + 4);
    w.insum = jj_alloc(g->a, n * sizeof(uint32_t) + 4);
    w.bits = jj_alloc(g->a, n * sizeof(uint32_t) + 4);
    if (g->a->oom)
        return;
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *x = jj_at(g, c);
            uint32_t *in = jj_inputs(g, x);

            if (is_fsum(x))
                w.good[c] = 1, sums++;
            for (k = 0, nin = jj_ninputs(x); k < nin; k++)
                w.total[in[k]]++;
            if (wrap_full(g, c))
                wrap_named(&w, x->snap);
            if (x->op == J_F64_WRAP) {
                w.bits[x->in[0]]++;
                any |= is_fsum(jj_at(g, x->in[0]));
            }
        }
    if (any) {
        wrap_older(&w);
        do {
            changed = 0;
            memset(w.insum, 0, n * sizeof(uint32_t));
            for (i = 0; i < g->order.n; i++)
                for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next)
                    if (w.good[c]) {
                        w.insum[jj_at(g, c)->in[0]]++;
                        w.insum[jj_at(g, c)->in[1]]++;
                    }
            for (i = 0; i < g->order.n; i++)
                for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
                    JNode *x = jj_at(g, c);
                    uint32_t *in = jj_inputs(g, x);

                    if (w.good[c]) {
                        uint32_t p = wrap_units(&w, in[0]), q = wrap_units(&w, in[1]);

                        w.units[c] = p + q;
                        if (p == 0 || q == 0 || p + q > WRAP_UNITS)
                            w.good[c] = 0, changed = 1;
                    }
                    if (!w.good[c] && x->op != J_F64_WRAP)
                        for (k = 0, nin = jj_ninputs(x); k < nin; k++)
                            if (w.good[in[k]])
                                w.good[in[k]] = 0, changed = 1;
                    if (wrap_full(g, c) && wrap_snap(&w, x->snap, 0) && (w.old[c] == 0 || wrap_snap(&w, w.old[c] - 1, 0))) {
                        wrap_snap(&w, x->snap, 1);
                        changed = 1;
                    }
                }
        } while (changed && ++round < 12);
        if (changed)
            memset(w.good, 0, n);
    } else if (sums != 0) {
        memset(w.good, 0, n);
    }
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE && !g->a->oom; c = jj_at(g, c)->next) {
            uint32_t y, z;

            if (c >= n)
                continue;
            if (wrap_full(g, c) && w.old[c] != 0 && wrap_snap(&w, jj_at(g, c)->snap, 0))
                jj_at(g, c)->snap = w.old[c] - 1;
            if (w.good[c]) {
                for (k = 0; k < 2; k++) {
                    int32_t v;

                    y = jj_at(g, c)->in[k];
                    z = wrap_int(g, y);
                    if (y < n && w.good[y]) {
                        z = y;
                    } else if (z != JN_NONE) {
                        ;
                    } else if (wrap_const(g, y, &v)) {
                        z = new_node(g, jj_at(g, c)->block, J_CONST_I32, R_I32, JN_NONE, JN_NONE, (uint32_t)v, JN_NONE, 0, 0);
                        if (z == JN_NONE) {
                            g->failed = 1;
                            g->why = "too much code";
                            return;
                        }
                        jj_at(g, z)->type = JT_INT;
                    } else {
                        JNode *x = jj_at(g, y);

                        z = y;
                        x->op = J_UNBOX_I32;
                        x->rep = R_I32;
                        x->type = JT_INT;
                        x->aux = 1;
                        g->reason[y] = JX_WIDE;
                    }
                    jj_at(g, c)->in[k] = z;
                }
                jj_at(g, c)->op = jj_at(g, c)->op == J_FADD ? J_IADDW : J_ISUBW;
                jj_at(g, c)->rep = R_I32;
                jj_at(g, c)->type = JT_INT;
            } else if (jj_at(g, c)->op == J_F64_WRAP) {
                y = jj_at(g, c)->in[0];
                z = wrap_int(g, y);
                if (w.good[y])
                    z = y;
                if (z == JN_NONE && (jj_at(g, y)->op == J_TO_BITS ||
                                     (jj_at(g, y)->op == J_UNBOX_F64 && !(jj_at(g, y)->flags & NF_KNOWN) && w.bits[y] == w.total[y] && !w.insnap[y]))) {
                    JNode *x = jj_at(g, y);

                    x->op = J_TO_BITS;      /* an int then is never made a double */
                    x->rep = R_I32;
                    x->type = JT_INT;
                    z = y;
                }
                if (z != JN_NONE)
                    to[c] = z + 1;
            } else if (jj_at(g, c)->op == J_UNBOX_I32 && jj_at(g, jj_at(g, c)->in[0])->op == J_BOX) {
                y = jj_at(g, jj_at(g, c)->in[0])->in[0];
                if (jj_at(g, y)->rep == R_I32)
                    to[c] = y + 1;
            }
        }
    replace_all(g, to, n);
}

/* ---- rotations ---- */

#define ROT_LEAVES 16

static int rot_shift(JGraph *g, uint32_t n, int op, int32_t *by)
{
    return n < g->n.n && jj_at(g, n)->op == op && i32_const(g, jj_at(g, n)->in[1], by) && (*by &= 31) != 0;
}

/* `x >>> 6 ^ x >>> 11 ^ x << 26 ^ x << 21`: the parts of a rotation may be anywhere in the chain. */
static int rotations(JGraph *g)
{
    uint32_t i, c, n = g->n.n, made = 0;

    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i], prev = JN_NONE;

        for (c = g->b.v[b].first; c != JN_NONE; prev = c, c = jj_at(g, c)->next) {
            uint32_t leaf[ROT_LEAVES], nl = 0, todo[ROT_LEAVES], nt = 0, j, k, last, found = 0;
            int op = jj_at(g, c)->op, big = 0;

            if (c >= n || (op != J_IXOR && op != J_IOR))
                continue;
            /* one whose only use is the next of the same kind is a part of that */
            if (g->uses[c] == 1 && jj_at(g, c)->next != JN_NONE) {
                uint32_t u = jj_at(g, c)->next;

                for (k = 0; k < 8 && u != JN_NONE && jj_at(g, u)->in[0] != c && jj_at(g, u)->in[1] != c; k++)
                    u = jj_at(g, u)->next;
                if (k < 8 && u != JN_NONE && jj_at(g, u)->op == op)
                    continue;
            }
            todo[nt++] = c;
            while (nt > 0 && !big) {
                uint32_t t = todo[--nt];

                for (k = 0; k < 2 && !big; k++) {
                    uint32_t y = jj_at(g, t)->in[k];

                    if (y < n && jj_at(g, y)->op == op && g->uses[y] == 1 && jj_at(g, y)->block == b && nt < ROT_LEAVES)
                        todo[nt++] = y;
                    else if (nl < ROT_LEAVES)
                        leaf[nl++] = y;
                    else
                        big = 1;
                }
            }
            for (j = 0; j < nl && !big; j++)
                for (k = 0; k < nl; k++) {
                    int32_t up, down;

                    if (j == k || leaf[j] == JN_NONE || leaf[k] == JN_NONE || leaf[j] >= n || leaf[k] >= n || g->uses[leaf[j]] != 1 ||
                        g->uses[leaf[k]] != 1 || !rot_shift(g, leaf[j], J_ISHR, &down) || !rot_shift(g, leaf[k], J_ISHL, &up) || up + down != 32 ||
                        jj_at(g, leaf[j])->in[0] != jj_at(g, leaf[k])->in[0])
                        continue;
                    jj_at(g, leaf[j])->op = J_IROR;
                    jj_at(g, leaf[j])->in[1] = JN_NONE;
                    jj_at(g, leaf[j])->aux = (uint32_t)down;
                    leaf[k] = JN_NONE;
                    found++;
                    break;
                }
            if (found == 0)
                continue;
            for (j = 0, k = 0; j < nl; j++)
                if (leaf[j] != JN_NONE)
                    leaf[k++] = leaf[j];
            nl = k;
            if (nl == 1) {                  /* nothing else in it: x | 0 is the value */
                uint32_t z = new_node(g, b, J_CONST_I32, R_I32, JN_NONE, JN_NONE, 0, JN_NONE, 0, 0);

                if (z == JN_NONE)
                    return -1;
                jj_at(g, z)->type = JT_INT;
                jj_at(g, c)->op = J_IOR;
                jj_at(g, c)->in[0] = leaf[0];
                jj_at(g, c)->in[1] = z;
                made++;
                continue;
            }
            /* the chain again, right in front of its last part */
            for (last = leaf[0], j = 1; j + 1 < nl; j++) {
                JNode x = *jj_at(g, c);
                uint32_t id = g->n.n;

                x.in[0] = last;
                x.in[1] = leaf[j];
                x.next = c;
                if (id >= JJ_MAX_NODES || !jj_push(g->a, &g->n, x))
                    return -1;
                g->reason[id] = 0;
                g->blame[id] = g->blame[c];
                if (prev == JN_NONE)
                    g->b.v[b].first = id;
                else
                    jj_at(g, prev)->next = id;
                prev = last = id;
            }
            jj_at(g, c)->in[0] = last;
            jj_at(g, c)->in[1] = leaf[nl - 1];
            made++;
        }
    }
    return (int)made;
}

/* ---- checks of a shape that hold already ---- */

/* The value itself: the check that it is an object gives it another name, not another shape. */
static uint32_t shape_owner(JGraph *g, uint32_t n)
{
    while (jj_at(g, n)->op == J_CHECK_OBJ)
        n = jj_at(g, n)->in[0];
    return n;
}

enum { SHAPE_FACTS = 12, OBJ_FACTS = 16 };
typedef struct ShapeFact { uint32_t n, op, aux; } ShapeFact;
typedef struct ShapeFacts { ShapeFact v[SHAPE_FACTS]; uint32_t n, done, nobj, obj[OBJ_FACTS]; } ShapeFacts;  /* obj: values that are objects */

static int shape_fact(const ShapeFacts *s, uint32_t n, uint32_t op, uint32_t aux)
{
    uint32_t i;

    for (i = 0; i < s->n; i++)
        if (s->v[i].n == n && s->v[i].op == op && s->v[i].aux == aux)
            return 1;
    return 0;
}

static void shape_learn(ShapeFacts *s, uint32_t n, uint32_t op, uint32_t aux)
{
    if (shape_fact(s, n, op, aux))
        return;
    if (s->n == SHAPE_FACTS) {
        memmove(s->v, s->v + 1, (SHAPE_FACTS - 1) * sizeof(s->v[0]));
        s->n--;
    }
    s->v[s->n].n = n;
    s->v[s->n].op = op;
    s->v[s->n++].aux = aux;
}

static int obj_fact(JGraph *g, const ShapeFacts *s, uint32_t n)
{
    uint32_t i;

    if (jj_at(g, n)->rep == R_OBJ || jj_at(g, n)->type == JT_OBJ)
        return 1;
    for (i = 0; i < s->nobj; i++)
        if (s->obj[i] == n)
            return 1;
    return 0;
}

static void obj_learn(JGraph *g, ShapeFacts *s, uint32_t n)
{
    if (obj_fact(g, s, n))
        return;
    if (s->nobj == OBJ_FACTS) {
        memmove(s->obj, s->obj + 1, (OBJ_FACTS - 1) * sizeof(s->obj[0]));
        s->nobj--;
    }
    s->obj[s->nobj++] = n;
}

/*
 * The builder finds a check again when the one before it dominates this one. Here also those are found that every way to the block has made,
 * each for itself: above all at the start of a loop that makes a call, where the check in front of the loop and the one behind the call
 * leave nothing to be tested. The first walk takes nothing for granted at the start of a loop, the second what the first found at its end.
 * That a value is an object stays true whatever runs; a branch on `instanceof` or on the tag says it too. Returns how many checks went.
 */
static uint32_t shape_checks(JGraph *g)
{
    ShapeFacts *out;
    uint32_t i, k, c, j, turn, gone = 0, any = 0;

    for (i = 0; i < g->order.n && any < 2; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next)
            any += jj_at(g, c)->op == J_CHECK_SHAPE || jj_at(g, c)->op == J_CHECK_SHAPES || jj_at(g, c)->op == J_SHAPE_IS ||
                   (jj_at(g, c)->op == J_CHECK_OBJ && !(jj_at(g, c)->flags & NF_KNOWN)) || jj_at(g, c)->op == J_INSTOF;
    if (any < 2 || (out = jj_alloc(g->a, (g->b.n + 1) * sizeof(*out))) == NULL)
        return 0;
    for (turn = 0; turn < 2; turn++) {
        for (i = 0; i < g->order.n; i++) {
            uint32_t b = g->order.v[i], p0;
            JBlock *bl = &g->b.v[b];
            ShapeFacts s;

            s.n = 0;
            s.nobj = 0;
            s.done = 1;
            for (k = 0; k < bl->npreds && out[g->pool.v[bl->preds + k]].done; k++)
                ;
            if (bl->npreds != 0 && k == bl->npreds) {
                p0 = g->pool.v[bl->preds];
                if (bl->npreds == 1) {
                    const JNode *br = jj_at(g, g->b.v[p0].last);

                    s = out[p0];
                    if (br->op == J_BRANCH && g->b.v[p0].succ[0] == b && g->b.v[p0].succ[1] != b && jj_at(g, br->in[0])->op == J_SHAPE_IS &&
                        jj_at(g, br->in[0])->block == p0)
                        shape_learn(&s, shape_owner(g, jj_at(g, br->in[0])->in[0]), J_CHECK_SHAPE, jj_at(g, br->in[0])->aux);
                    if (br->op == J_BRANCH && g->b.v[p0].succ[0] != g->b.v[p0].succ[1]) {
                        const JNode *t = jj_at(g, br->in[0]);
                        int yes = g->b.v[p0].succ[0] == b;

                        if ((t->op == J_INSTOF && yes) || (t->op == J_TAGCMP && t->aux == (JJ_TAG_OBJECT | (uint32_t)!yes << 8)))
                            obj_learn(g, &s, shape_owner(g, t->in[0]));
                    }
                } else {
                    for (j = 0; j < out[p0].nobj; j++) {
                        for (k = 1; k < bl->npreds && obj_fact(g, &out[g->pool.v[bl->preds + k]], out[p0].obj[j]); k++)
                            ;
                        if (k == bl->npreds)
                            obj_learn(g, &s, out[p0].obj[j]);
                    }
                    for (c = bl->first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
                        if (jj_at(g, c)->rep != R_TAG || jj_at(g, c)->in[1] != bl->npreds)
                            continue;
                        for (k = 0; k < bl->npreds; k++) {
                            uint32_t v = shape_owner(g, g->pool.v[jj_at(g, c)->in[0] + k]);

                            if (v != c && !obj_fact(g, &out[g->pool.v[bl->preds + k]], v))
                                break;
                        }
                        if (k == bl->npreds)
                            obj_learn(g, &s, c);
                    }
                    for (j = 0; j < out[p0].n; j++) {
                        const ShapeFact *f = &out[p0].v[j];

                        for (k = 1; k < bl->npreds && shape_fact(&out[g->pool.v[bl->preds + k]], f->n, f->op, f->aux); k++)
                            ;
                        if (k == bl->npreds)
                            shape_learn(&s, f->n, f->op, f->aux);
                        /* the same of a value that comes from there */
                        for (c = bl->first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
                            const uint32_t *in = &g->pool.v[jj_at(g, c)->in[0]];

                            if (jj_at(g, c)->in[1] != bl->npreds || shape_owner(g, in[0]) != f->n)
                                continue;
                            for (k = 1; k < bl->npreds && shape_fact(&out[g->pool.v[bl->preds + k]], shape_owner(g, in[k]), f->op, f->aux); k++)
                                ;
                            if (k == bl->npreds)
                                shape_learn(&s, c, f->op, f->aux);
                        }
                    }
                }
            }
            for (c = bl->first; c != JN_NONE; c = jj_at(g, c)->next) {
                JNode *n = jj_at(g, c);

                if (n->op == J_CHECK_SHAPE || n->op == J_CHECK_SHAPES) {
                    uint32_t o = shape_owner(g, n->in[0]);

                    if (!shape_fact(&s, o, n->op, n->aux)) {
                        shape_learn(&s, o, n->op, n->aux);
                    } else if (turn == 1) {
                        n->op = J_NOP;
                        n->snap = JN_NONE;
                        n->in[0] = JN_NONE;
                        gone++;
                    }
                } else if (n->op == J_CHECK_OBJ && !(n->flags & NF_KNOWN) && n->aux == 0) {
                    uint32_t o = shape_owner(g, n->in[0]);

                    if (!obj_fact(g, &s, o)) {
                        obj_learn(g, &s, o);
                    } else if (turn == 1) {
                        n->flags |= NF_KNOWN;
                        n->snap = JN_NONE;
                        gone++;
                    }
                } else if (n->op == J_INSTOF && turn == 1 && n->aux == 0 && obj_fact(g, &s, shape_owner(g, n->in[0]))) {
                    n->aux = 1;             /* it needs no test of the tag */
                } else if (jj_ops[n->op].wr & E_SHAPE) {
                    s.n = 0;
                }
            }
            out[b] = s;
        }
    }
    return gone;
}

/* ---- branches on a truth value that two ways meet for ---- */

/*
 * `a || b` and functions that return a truth value end in a block that only joins the values and branches on them. Each way into it takes the
 * branch itself: the test is then made with the comparison before it, and a way whose value is known goes where that leads. From the last
 * block to the first, so that a branch moves up through several such blocks.
 */
enum { SPLIT_WAYS = 32 };
enum { SPLIT_ANY, SPLIT_TRUE, SPLIT_FALSE };

/* What the way from block `p` brings for the value `v`: a constant, or what the branch into `p` was made on. */
static int known_truth(JGraph *g, uint32_t p, uint32_t v)
{
    const JNode *n = jj_at(g, v), *br;
    uint32_t q;

    if (n->op == J_CONST_BOOL)
        return n->aux ? SPLIT_TRUE : SPLIT_FALSE;
    if (g->b.v[p].npreds != 1)
        return SPLIT_ANY;
    q = g->pool.v[g->b.v[p].preds];
    br = jj_at(g, g->b.v[q].last);
    if (br->op != J_BRANCH || br->in[0] != v || g->b.v[q].succ[0] == g->b.v[q].succ[1])
        return SPLIT_ANY;
    return g->b.v[q].succ[0] == p ? SPLIT_TRUE : SPLIT_FALSE;
}

static void split_joins(JGraph *g)
{
    uint8_t *special = jj_alloc(g->a, g->b.n + 1), *dead = jj_alloc(g->a, g->b.n + 1), kind[SPLIT_WAYS];
    uint32_t i, k, j, made = 0;

    if (g->a->oom)
        return;
    for (i = 0; i < g->loops.n; i++) {
        special[g->loops.v[i].header] = 1;
        if (g->loops.v[i].latch != JN_NONE)
            special[g->loops.v[i].latch] = 1;
        if (g->loops.v[i].preheader != JN_NONE)
            special[g->loops.v[i].preheader] = 1;
    }
    for (i = g->order.n; i-- > 1;) {
        uint32_t b = g->order.v[i], phi = g->b.v[b].first, c, inv = 0, np = g->b.v[b].npreds, *in, nt[2] = { 0, 0 }, at[2], to[2];
        JBlock *bl = &g->b.v[b];

        if (special[b] || np < 2 || np > SPLIT_WAYS || jj_at(g, phi)->op != J_PHI || jj_at(g, phi)->rep != R_BOOL || jj_at(g, bl->last)->op != J_BRANCH || g->uses[phi] != 1)
            continue;
        /* the condition, behind the negations; nothing else but constants, which make no code */
        for (c = jj_at(g, bl->last)->in[0]; c != phi && jj_at(g, c)->op == J_BNOT && jj_at(g, c)->block == b && g->uses[c] == 1; c = jj_at(g, c)->in[0])
            inv ^= 1;
        if (c != phi)
            continue;
        for (c = jj_at(g, phi)->next; c != bl->last && (jj_at(g, c)->op == J_BNOT || jj_is_const(jj_at(g, c))); c = jj_at(g, c)->next)
            ;
        if (c != bl->last)
            continue;
        in = &g->pool.v[jj_at(g, phi)->in[0]];
        to[0] = bl->succ[inv];                  /* where a true value of the PHI leads */
        to[1] = bl->succ[!inv];
        for (k = 0; k < np; k++) {
            uint32_t p = g->pool.v[bl->preds + k];

            if (jj_at(g, g->b.v[p].last)->op != J_JUMP || jj_at(g, in[k])->rep != R_BOOL)
                break;
            kind[k] = (uint8_t)known_truth(g, p, in[k]);
            nt[0] += kind[k] != SPLIT_FALSE;
            nt[1] += kind[k] != SPLIT_TRUE;
        }
        if (k < np || nt[0] == 0 || nt[1] == 0 || to[0] == to[1] || g->b.v[to[0]].npreds != 1 || g->b.v[to[1]].npreds != 1 || special[to[0]] == 2)
            continue;
        if (jj_at(g, g->b.v[to[0]].first)->op == J_PHI || jj_at(g, g->b.v[to[1]].first)->op == J_PHI)
            continue;
        for (j = 0; j < 2; j++) {
            at[j] = g->pool.n;
            for (k = 0; k < np; k++) {
                if (kind[k] != (j ? SPLIT_TRUE : SPLIT_FALSE) && !jj_push(g->a, &g->pool, g->pool.v[bl->preds + k]))
                    return;
            }
        }
        in = &g->pool.v[jj_at(g, phi)->in[0]];
        for (k = 0; k < np; k++) {
            uint32_t p = g->pool.v[bl->preds + k], v = in[k];
            JNode *j1 = jj_at(g, g->b.v[p].last);

            if (kind[k] != SPLIT_ANY) {
                g->b.v[p].succ[0] = to[kind[k] == SPLIT_TRUE ? 0 : 1];
                g->uses[v]--;
                continue;
            }
            j1->op = J_BRANCH;
            j1->in[0] = v;
            g->b.v[p].succ[0] = to[0];
            g->b.v[p].succ[1] = to[1];
        }
        for (j = 0; j < 2; j++) {
            g->b.v[to[j]].preds = at[j];
            g->b.v[to[j]].npreds = nt[j];
            g->b.v[to[j]].idom = bl->idom;
        }
        dead[b] = 1;
        made++;
    }
    if (!made)
        return;
    for (i = k = 0; i < g->order.n; i++)
        if (!dead[g->order.v[i]])
            g->order.v[k++] = g->order.v[i];
    g->order.n = k;
}

/* Is `n` a constant string that names properties? */
static int is_name(JGraph *g, uint32_t n)
{
    const JNode *x = jj_at(g, n);
    uint64_t v;

    if (x->op != J_CONST || x->rep == R_PTR || g->consts.v[x->aux] >> 48 != JJ_TAG_STRING)
        return 0;
    memcpy(&v, (const uint8_t *)(uintptr_t)(g->consts.v[x->aux] & 0xffffffffffffull) + g->lay->off_str_len, 8);
    return v >> 62 == 1;
}

/*
 * A value compared with several constant strings, as a `switch` does. Strings that name properties are the same object when they have the same
 * text, so the value is made such a string first, which most often it is, and each comparison is one of two pointers.
 */
static void compare_names(JGraph *g)
{
    enum { MOST = 8, FROM = 3 };
    struct { uint32_t v, at, b, name, n; } t[MOST];
    uint32_t i, c, p, n = 0, k;
    int side, pass;

    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < g->order.n; i++) {
            uint32_t b = g->order.v[i];

            for (p = JN_NONE, c = g->b.v[b].first; c != JN_NONE; p = c, c = jj_at(g, c)->next) {
                JNode *x = jj_at(g, c);

                if (x->op != J_SEQ)
                    continue;
                side = is_name(g, x->in[1]) ? 0 : is_name(g, x->in[0]) ? 1 : 2;
                if (side == 2 || jj_is_const(jj_at(g, x->in[side])) || jj_at(g, x->in[side])->rep != R_TAG)
                    continue;
                for (k = 0; k < n && t[k].v != x->in[side]; k++)
                    ;
                if (pass == 0) {
                    if (k == n && n < MOST) {
                        t[n].v = x->in[side];
                        t[n].at = c;
                        t[n].b = b;
                        t[n].name = JN_NONE;
                        t[n++].n = 1;
                    } else if (k < n) {
                        t[k].n += t[k].b == b || jj_dominates(g, t[k].b, b);
                    }
                    continue;
                }
                if (k == n || t[k].n < FROM || !(t[k].b == b || jj_dominates(g, t[k].b, b)))
                    continue;
                if (c == t[k].at) {
                    JNode m;

                    memset(&m, 0, sizeof(m));
                    m.op = J_NAME;
                    m.rep = R_PTR;
                    m.in[0] = t[k].v;
                    m.in[1] = m.in[2] = JN_NONE;
                    m.next = c;
                    m.block = (uint16_t)b;
                    m.snap = JN_NONE;
                    t[k].name = g->n.n;
                    if (g->n.n >= JJ_MAX_NODES || !jj_push(g->a, &g->n, m)) {
                        t[k].name = JN_NONE;
                        continue;
                    }
                    if (p == JN_NONE)
                        g->b.v[b].first = t[k].name;
                    else
                        jj_at(g, p)->next = t[k].name;
                    x = jj_at(g, c);
                }
                if (t[k].name == JN_NONE)
                    continue;
                x->op = J_VCMP;
                x->in[1] = x->in[1 - side];
                x->in[0] = t[k].name;
                x->aux = x->aux ? JCC_NE : JCC_EQ;
            }
        }
        for (k = 0; k < n && t[k].n < FROM; k++)
            ;
        if (k == n)
            return;
    }
}

/* Code that is left right behind a branch: the state it takes along has the condition as what it was found to be, so that nothing but the branch
   wants it and it need not be made a value. */
static void decided(JGraph *g)
{
    uint8_t *used = NULL;
    uint32_t i, c, k, c1;

    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i], d, t;
        int yes;

        if (g->b.v[b].npreds != 1 || !g->b.v[b].cold)
            continue;
        d = g->pool.v[g->b.v[b].preds];
        t = g->b.v[d].last;
        if (t == JN_NONE || jj_at(g, t)->op != J_BRANCH || g->b.v[d].succ[0] == g->b.v[d].succ[1])
            continue;
        for (c = g->b.v[b].first; c != JN_NONE && jj_at(g, c)->op != J_EXIT; c = jj_at(g, c)->next)
            ;
        if (c == JN_NONE || jj_at(g, c)->snap == JN_NONE)
            continue;
        if (used == NULL) {
            uint32_t q, x;

            used = jj_alloc(g->a, g->snaps.n + 1);
            if (used == NULL)
                return;
            for (q = 0; q < g->order.n; q++)
                for (x = g->b.v[g->order.v[q]].first; x != JN_NONE; x = jj_at(g, x)->next)
                    if (jj_at(g, x)->snap != JN_NONE)
                        used[jj_at(g, x)->snap] += used[jj_at(g, x)->snap] < 2;
            for (q = 0; q < g->snaps.n; q++)
                if (g->snaps.v[q].parent != JN_NONE)
                    used[g->snaps.v[q].parent] = 2;
        }
        if (used[jj_at(g, c)->snap] != 1)
            continue;
        yes = g->b.v[d].succ[0] == b;
        for (c1 = jj_at(g, t)->in[0]; ; c1 = jj_at(g, c1)->in[0], yes = !yes) {
            const JSnap *s = &g->snaps.v[jj_at(g, c)->snap];
            uint32_t known = JN_NONE;

            if (jj_at(g, c1)->rep != R_BOOL || jj_is_const(jj_at(g, c1)))
                break;
            for (k = 0; k < s->n; k++)
                if (g->ents.v[s->first + k].node == c1) {
                    if (known == JN_NONE && (known = new_node(g, b, J_CONST_BOOL, R_BOOL, JN_NONE, JN_NONE, (uint32_t)yes, JN_NONE, JX_TYPE, 0)) == JN_NONE)
                        return;
                    jj_at(g, known)->type = JT_BOOL;
                    g->ents.v[s->first + k].node = known;
                }
            if (jj_at(g, c1)->op != J_BNOT)
                break;
        }
    }
}

/* A PHI that joins one value with itself is that value: what would change it was never reached, so the way there leaves the code. A check that a constant is a
   string goes with it. */
static void plain_phis(JGraph *g)
{
    uint32_t i, c, k, p, n = g->n.n, *to = NULL;
    int again;

#define TO(x) do { while (to != NULL && (x) < n && to[x] != 0) (x) = to[x] - 1; } while (0)
    do {
        again = 0;
        for (i = 0; i < g->order.n; i++) {
            JBlock *b = &g->b.v[g->order.v[i]];

            for (p = JN_NONE, c = b->first; c != JN_NONE; c = jj_at(g, c)->next) {
                JNode *x = jj_at(g, c);
                uint32_t *in, one = JN_NONE;

                if (x->op == J_CHECK_TEXT || x->op == J_CHECK_PRIM) {
                    one = x->in[0];
                    TO(one);
                    if (jj_at(g, one)->op != J_CONST || jj_at(g, one)->rep != R_TAG || g->consts.v[jj_at(g, one)->aux] >> 48 != JJ_TAG_STRING)
                        one = JN_NONE;
                } else if (x->op == J_PHI) {
                    in = jj_inputs(g, x);
                    for (k = 0; k < b->npreds; k++) {
                        uint32_t y = in[k];

                        TO(y);
                        if (y == c || y == one)
                            continue;
                        if (one != JN_NONE || jj_at(g, y)->rep != x->rep)
                            break;
                        one = y;
                    }
                    if (k < b->npreds)
                        one = JN_NONE;
                }
                if (one == JN_NONE || (to == NULL && (to = jj_alloc(g->a, n * sizeof(uint32_t) + 4)) == NULL)) {
                    p = c;
                    continue;
                }
                to[c] = one + 1;
                if (p == JN_NONE)
                    b->first = x->next;
                else
                    jj_at(g, p)->next = x->next;
                again |= x->op == J_PHI;
            }
        }
    } while (again);
#undef TO
    if (to != NULL)
        replace_all(g, to, n);
}

/*
 * const c = s[i]; if (c === "x") ...: the comparison looks at the number of the character, and the text is only named by the states that leave the code.
 * It is made there, from the number, if the code is left. Not if the state of a call names it: a debugger can look at the variable meanwhile.
 * Returns whether there was one; the uses are to be counted again then.
 */
static int chars_at_exits(JGraph *g)
{
    enum { MANY = 8 };
    uint32_t cand[MANY], code[MANY], n = 0, m, i, k, c, s, *in;
    int nin, q;

    for (i = 0; i < g->order.n && n < MANY; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE && n < MANY; c = jj_at(g, c)->next) {
            JNode *x = jj_at(g, c), *y;

            if (x->op != J_CALL_P || x->aux != JH_FROM_CHAR)
                continue;
            y = jj_at(g, code[n] = jj_inputs(g, x)[0]);
            if (y->op == J_BOX)
                y = jj_at(g, code[n] = y->in[0]);
            if (y->rep == R_I32)
                cand[n++] = c;
        }
    for (i = 0; i < g->order.n && n != 0; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE && n != 0; c = jj_at(g, c)->next) {
            JNode *x = jj_at(g, c);
            int held = (jj_ops[x->op].flags & OF_SITE) && x->snap != JN_NONE;

            in = jj_inputs(g, x);
            nin = jj_ninputs(x);
            for (k = 0; k < n;) {
                for (q = 0; q < nin && in[q] != cand[k]; q++)
                    ;
                if (q == nin && (!held || c == cand[k] || snap_holds(g, x->snap, cand[k]) == 0)) {
                    k++;
                    continue;
                }
                n--;
                cand[k] = cand[n];
                code[k] = code[n];
            }
        }
    if (n == 0)
        return 0;
    for (s = 0; s < g->snaps.n; s++) {
        JSnap sn = g->snaps.v[s];
        uint32_t add[MANY];

        /* only what this level names: the callers' levels have their own lists */
        for (k = m = 0; k < n; k++) {
            int named = sn.callee == cand[k] || sn.thisv == cand[k];

            for (i = 0; i < sn.n && !named; i++)
                named = g->ents.v[sn.first + i].node == cand[k];
            for (i = 0; i < sn.nv && !named; i++) {
                const JSnapV *v = &g->vsnaps.v[sn.vfirst + i];

                for (c = 0; c < v->n; c++)
                    named |= g->pool.v[v->first + c] == cand[k];
            }
            if (named)
                add[m++] = k;
        }
        if (m == 0)
            continue;
        sn.vfirst = g->vsnaps.n;
        for (i = 0; i < sn.nv; i++) {
            JSnapV v = g->vsnaps.v[g->snaps.v[s].vfirst + i];

            jj_push(g->a, &g->vsnaps, v);
        }
        for (i = 0; i < m; i++) {
            JSnapV v = { .node = cand[add[i]], .shape = JV_CHAR, .first = g->pool.n, .n = 1 };

            jj_push(g->a, &g->pool, code[add[i]]);
            jj_push(g->a, &g->vsnaps, v);
        }
        if (g->a->oom)
            return 0;
        g->snaps.v[s].vfirst = sn.vfirst;
        g->snaps.v[s].nv = sn.nv + m;
    }
    for (k = 0; k < n; k++) {
        JNode *x = jj_at(g, cand[k]);

        x->op = J_VOBJ;
        x->rep = R_OBJ;
        x->in[0] = x->in[1] = x->in[2] = JN_NONE;
        x->aux = JN_NONE;
        x->snap = JN_NONE;
    }
    return 1;
}

void jj_passes(JGraph *g)
{
    uint32_t k, checks = 0;
    int more;

    if ((g->feats & GF_SEQ) && !g->cabi && !g->in->link)
        compare_names(g);
    if (!g->cabi) {
        decided(g);
        plain_phis(g);
    }
    mark_all(g);
    if (g->a->oom)
        return;
    sweep(g);
    if (g->feats & GF_JOIN) {
        if (g->loops.n != 0 && !g->cabi)
            grow_strings(g);
        add_to_vars(g);
        if (g->loops.n != 0 && !g->cabi)
            own_strings(g);
        if (join_later(g)) {
            mark_all(g);
            if (g->a->oom)
                return;
        }
        join_strings(g);
        mark_all(g);
        if (g->a->oom)
            return;
        sweep(g);
    }
    for (k = g->loops.n; k-- > 0;)
        if (g->loops.v[k].latch != JN_NONE)
            one_loop(g, k, 0);
    if (g->failed)
        return;
    if (g->nsplit != 0 && equal_again(g)) {
        mark_all(g);
        if (g->a->oom)
            return;
        sweep(g);
    }
    if (!g->cabi)
        checks = shape_checks(g);
    if (g->feats & GF_WRAP)
        wrap_sums(g);
    if (g->failed)
        return;
    if (g->loops.n != 0)
        small_steps(g);
    if (g->feats & GF_MUL)
        small_products(g);
    if ((g->feats & (GF_SUM | GF_BITOP)) == (GF_SUM | GF_BITOP))
        truncate_sums(g);
    if (g->loops.n != 0)
        carry_doubles(g);
    if (checks != 0 || g->loops.n != 0 || (g->feats & (GF_MUL | GF_WRAP | GF_SUM))) {
        mark_all(g);
        if (g->a->oom)
            return;
        sweep(g);
    }                               /* else nothing moved and nothing was replaced */
    more = (g->feats & GF_ROT) ? rotations(g) : 0;
    if (more < 0) {
        g->failed = 1;
        g->why = "too much code";
    } else if (more > 0) {
        mark_all(g);
        if (g->a->oom)
            return;
        sweep(g);
    }
    if ((g->feats & GF_CHAR) && !g->failed && chars_at_exits(g)) {
        mark_all(g);
        if (g->a->oom)
            return;
        sweep(g);
    }
}

/* ---- loads with a check ---- */

/* Is every value snapshot `s` names there before position `before` of the walk? */
static int snap_older(JGraph *g, const uint32_t *pos, uint32_t s, uint32_t before)
{
    uint32_t i, k;

#define YOUNG(n) ((n) != JN_NONE && pos[n] >= before)
    for (; s != JN_NONE; s = g->snaps.v[s].parent) {
        const JSnap *q = &g->snaps.v[s];

        if (YOUNG(q->callee) || YOUNG(q->thisv))
            return 0;
        for (i = 0; i < q->n; i++)
            if (YOUNG(g->ents.v[q->first + i].node))
                return 0;
        for (i = 0; i < q->nv; i++) {
            const JSnapV *v = &g->vsnaps.v[q->vfirst + i];

            for (k = 0; k < v->n; k++)
                if (YOUNG(g->pool.v[v->first + k]))
                    return 0;
        }
    }
#undef YOUNG
    return 1;
}

/*
 * A load whose value is checked next becomes one node with the check. The check then looks at memory, a hole needs no test of its own, and
 * a number never is in a general register. When it fails, the load has to run again in the interpreter: the code is left with a state from
 * before it, which is that of the last check in front of the load, as long as nothing was changed in between.
 */
static void typed_loads(JGraph *g)
{
    uint32_t *pos, *cnt, *to, *back, i, c, at = 1, made = 0;

    pos = jj_alloc(g->a, 4 * (g->n.n + 1) * sizeof(uint32_t));
    if (pos == NULL)
        return;
    cnt = pos + g->n.n + 1;
    to = cnt + g->n.n + 1;
    back = to + g->n.n + 1;                 /* the state to go back to at a load, plus one */
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c);
            uint32_t *in = jj_inputs(g, n);
            int k, nin = jj_ninputs(n);

            for (k = 0; k < nin; k++)
                if (in[k] != JN_NONE)
                    cnt[in[k]]++;
        }
    for (i = 0; i < g->order.n; i++) {
        uint32_t base = at, last = JN_NONE;       /* the first position nothing was changed since, and the state to go back to */

        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c), *ld;
            const JJOpInfo *oi = &jj_ops[n->op];
            uint32_t id, snap;
            int op;

            pos[c] = at++;
            if (n->op == J_CHECK_OBJ || (n->op == J_UNBOX_I32 && n->aux == 0) || n->op == J_UNBOX_F64) {
                id = n->in[0];
                ld = jj_at(g, id);
                op = ld->op == J_LOAD_SLOT ? J_TLOAD_SLOT : ld->op == J_LOAD_ELEM ? J_TLOAD_ELEM : ld->op == J_LOAD_VAR ? J_TLOAD_VAR :
                     ld->op == J_LOAD_ABS ? J_TLOAD_ABS : 0;
                if (op != 0 && pos[id] >= base && !(n->flags & NF_KNOWN) && (n->op != J_CHECK_OBJ || n->aux == 0) &&
                    (n->op == J_CHECK_OBJ || cnt[id] == 1)) {
                    snap = ld->op == J_LOAD_ELEM ? ld->snap : back[id] ? back[id] - 1 : snap_older(g, pos, n->snap, pos[id]) ? n->snap : JN_NONE;
                    if (snap != JN_NONE) {
                        ld->op = (uint16_t)op;
                        ld->rep = n->rep;
                        ld->type = n->type;
                        ld->snap = snap;
                        g->reason[id] = g->reason[c];
                        g->blame[id] = g->blame[c];
                        g->uses[id] += g->uses[c];
                        to[c] = id + 1;
                        n->op = J_NOP;
                        n->snap = JN_NONE;
                        made = 1;
                        continue;
                    }
                }
            }
            back[c] = last + 1;
            if (oi->wr != 0 || (n->op == J_CALL_P && n->aux == JH_STR_ADD)) {       /* that one changes the string of the state before */
                base = at;
                last = JN_NONE;
            } else if ((oi->flags & OF_CHECK) && !(n->flags & NF_KNOWN) && n->snap != JN_NONE) {
                last = n->snap;
            }
        }
    }
    if (!made)
        return;
#define TO(x) do { if ((x) != JN_NONE && to[x]) (x) = to[x] - 1; } while (0)
    for (i = 0; i < g->order.n; i++) {
        JBlock *b = &g->b.v[g->order.v[i]];
        uint32_t prev = JN_NONE, next;

        for (c = b->first; c != JN_NONE; c = next) {
            JNode *n = jj_at(g, c);
            uint32_t *in = jj_inputs(g, n);
            int k, nin = jj_ninputs(n);

            next = n->next;
            if (to[c]) {
                if (prev == JN_NONE)
                    b->first = next;
                else
                    jj_at(g, prev)->next = next;
                continue;
            }
            prev = c;
            for (k = 0; k < nin; k++)
                TO(in[k]);
        }
        b->last = prev;
    }
    for (i = 0; i < g->snaps.n; i++) {
        TO(g->snaps.v[i].callee);
        TO(g->snaps.v[i].thisv);
    }
    for (i = 0; i < g->ents.n; i++)
        TO(g->ents.v[i].node);
    for (i = 0; i < g->vsnaps.n; i++) {
        const JSnapV *v = &g->vsnaps.v[i];
        uint32_t k;

        for (k = 0; k < v->n; k++)
            TO(g->pool.v[v->first + k]);
    }
#undef TO
}

/* A store into an element that was just read as a number, written with one or made has no value to release: `aux` of the store says so. */
static void unmark_snap(JGraph *g, uint32_t s)
{
    uint32_t i, k;

#define LESS(n) do { if ((n) != JN_NONE) g->uses[n]--; } while (0)
    for (; s != JN_NONE; s = g->snaps.v[s].parent) {
        const JSnap *q = &g->snaps.v[s];

        LESS(q->callee);
        LESS(q->thisv);
        for (i = 0; i < q->n; i++)
            LESS(g->ents.v[q->first + i].node);
        for (i = 0; i < q->nv; i++) {
            const JSnapV *v = &g->vsnaps.v[q->vfirst + i];
            for (k = 0; k < v->n; k++)
                LESS(g->pool.v[v->first + k]);
        }
    }
#undef LESS
}

/* A store over a number that was just read: with the address the read used, and for an int over an int the lower half alone. */
static void store_num(JGraph *g, uint32_t c, uint32_t e, int ints)
{
    JNode *x = jj_at(g, c), *b = jj_at(g, x->in[2]);

    unmark_snap(g, x->snap);
    g->uses[x->in[0]]--;
    g->uses[e]++;
    x->op = J_STORE_NUM;
    x->snap = JN_NONE;
    x->in[0] = e;
    x->aux = 0;
    if (!ints)
        return;
    if (b->op == J_BOX && jj_at(g, b->in[0])->rep == R_I32) {
        x->aux = 1;
        if (--g->uses[x->in[2]] == 0)
            b->op = J_NOP;                  /* its use of the int passes to the store */
        else
            g->uses[b->in[0]]++;
        x->in[2] = b->in[0];
        if (b->op == J_NOP)
            b->in[0] = JN_NONE;
    }
}

static void number_stores(JGraph *g)
{
    enum { MANY = 8 };
    uint32_t i, c;

    for (i = 0; i < g->order.n; i++) {
        struct { uint32_t o, k, e; int ints; } at[MANY];
        uint32_t n = 0, j;

        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *x = jj_at(g, c);
            uint32_t o, k, e = JN_NONE;
            int ints = 0;

            if (x->op == J_TLOAD_ELEM && x->rep != R_OBJ && x->rep != R_TAG) {
                k = x->in[1], o = x->in[2], e = x->in[0], ints = x->rep == R_I32;
            } else if (x->op == J_STORE_ELEM) {
                k = x->in[1], o = x->in[0];
                for (j = 0; j < n; j++)
                    if (at[j].o == o && at[j].k == k) {
                        x->aux = 1;
                        e = at[j].e;
                        ints = at[j].ints;
                    }
                if (jj_at(g, x->in[2])->type & ~JT_NUM) {
                    n = 0;
                    continue;
                }
                {
                    int now = jj_at(g, x->in[2])->type == JT_INT;

                    if (e != JN_NONE)
                        store_num(g, c, e, ints);
                    ints = now;
                }
                /* the same place may have been read under another name */
                for (j = 0; j < n && !ints; j++)
                    at[j].ints = 0;
            } else if (x->op == J_GROW && jj_at(g, x->in[1])->op == J_LOAD_COUNT && jj_at(g, x->in[1])->in[0] == x->in[0]) {
                n = 0;                  /* the element behind the last one, just made: it holds undefined */
                k = x->in[1], o = x->in[0];
            } else {
                if (jj_ops[x->op].wr & (E_ELEMS | E_COUNT))
                    n = 0;
                continue;
            }
            if (n < MANY)
                n++;
            at[n - 1].k = k, at[n - 1].o = o, at[n - 1].e = e, at[n - 1].ints = ints;           /* the last one makes room */
        }
    }
}

/*
 * On every way to a store the field was read as a number, or one was stored there: bit 0 of the store's `aux`. A store of a number to the same offset of
 * another object leaves it a number, whichever objects they are. What comes over the way back to a loop's start is not known here.
 */
enum { SF_MANY = 16 };
typedef struct SlotFacts { uint32_t n, o[SF_MANY], off[SF_MANY]; uint8_t next, done; } SlotFacts;

static int sf_find(const SlotFacts *f, uint32_t o, uint32_t off)
{
    uint32_t k;

    for (k = 0; k < f->n; k++)
        if (f->o[k] == o && f->off[k] == off)
            return (int)k;
    return -1;
}

static void sf_add(SlotFacts *f, uint32_t o, uint32_t off)
{
    uint32_t k;

    if (sf_find(f, o, off) >= 0)
        return;
    k = f->n < SF_MANY ? f->n++ : f->next++ % SF_MANY;
    f->o[k] = o;
    f->off[k] = off;
}

static void slot_facts(JGraph *g)
{
    SlotFacts *out, f;
    uint32_t i, c, k, j;

    for (i = 0, k = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next)
            k += jj_at(g, c)->op == J_STORE_SLOT;
    if (k == 0 || g->b.n > 4096 || (out = jj_alloc(g->a, g->b.n * sizeof(*out))) == NULL)
        return;
    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i];
        const JBlock *bl = &g->b.v[b];

        memset(&f, 0, sizeof(f));
        for (k = 0; k < bl->npreds; k++) {
            const SlotFacts *p = &out[g->pool.v[bl->preds + k]];

            if (!p->done) {
                f.n = 0;
                break;
            }
            if (k == 0) {
                f = *p;
                continue;
            }
            for (j = 0; j < f.n;)
                if (sf_find(p, f.o[j], f.off[j]) >= 0) {
                    j++;
                } else {
                    f.n--;
                    f.o[j] = f.o[f.n];
                    f.off[j] = f.off[f.n];
                }
        }
        for (c = bl->first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *x = jj_at(g, c);
            const JNode *ld = x->op == J_TLOAD_SLOT ? x : (x->op == J_UNBOX_I32 || x->op == J_UNBOX_F64) ? jj_at(g, x->in[0]) : NULL;

            if (ld != NULL && ld->op == J_TLOAD_SLOT && (x->rep == R_I32 || x->rep == R_F64) && ld == x) {
                sf_add(&f, ld->in[1], JJ_PLACE(ld->aux));
                continue;
            }
            /* a value that is taken for a number some time after it was read: only when it was read in this block and nothing was written since */
            if (ld != NULL && ld != x && ld->op == J_LOAD_SLOT && jj_at(g, x->in[0])->next == c) {
                sf_add(&f, ld->in[1], JJ_PLACE(ld->aux));
                continue;
            }
            if (x->op == J_STORE_SLOT) {
                int num = is_number(jj_at(g, x->in[1]));

                if (num && sf_find(&f, x->in[0], JJ_PLACE(x->aux)) >= 0)
                    x->aux |= 1;
                for (j = 0; !num && j < f.n;)
                    if (f.off[j] != JJ_PLACE(x->aux)) {
                        j++;
                    } else {
                        f.n--;
                        f.o[j] = f.o[f.n];
                        f.off[j] = f.off[f.n];
                    }
                if (num)
                    sf_add(&f, x->in[0], JJ_PLACE(x->aux));
                continue;
            }
            if (jj_ops[x->op].wr & E_SLOT)
                f.n = 0;
        }
        f.done = 1;
        out[b] = f;
    }
}

/*
 * The same for fields: bit 0 of the store's `aux`. The field was read as a number, and since then only numbers were stored at its offset, whatever the object:
 * between the two in one block, or anywhere in the innermost loop that has both. The way from the last read to the store cannot leave that loop, or it would
 * come by the read again.
 */
static void number_fields(JGraph *g)
{
    enum { MANY = 32 };
    struct { uint32_t o, off, b, loop; int other; } at[MANY];
    uint32_t i, c, j, k, n = 0, next = 0, known = 0;
    SlotWrites sw;

    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i], loop = g->b.v[b].loop;

        for (c = g->b.v[b].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *x = jj_at(g, c);
            const JNode *ld = x->op == J_TLOAD_SLOT ? x : (x->op == J_UNBOX_I32 || x->op == J_UNBOX_F64) ? jj_at(g, x->in[0]) : NULL;

            if (ld != NULL && (ld->op == J_LOAD_SLOT || (ld->op == J_TLOAD_SLOT && (x->rep == R_I32 || x->rep == R_F64)))) {
                /* a value read before the loop says nothing about the field in it; one read in another block, nothing about this block alone */
                j = n < MANY ? n++ : next++ % MANY;
                at[j].o = ld->in[1], at[j].off = JJ_PLACE(ld->aux), at[j].b = b, at[j].loop = g->b.v[ld->block].loop, at[j].other = ld->block != b;
                continue;
            }
            if (!(jj_ops[x->op].wr & E_SLOT))
                continue;
            if (x->op == J_STORE_SLOT && is_number(jj_at(g, x->in[1]))) {
                for (j = 0; j < n && !(x->aux & 1); j++) {
                    if (at[j].o != x->in[0] || at[j].off != JJ_PLACE(x->aux) || !jj_dominates(g, at[j].b, b))
                        continue;
                    if (at[j].b == b && !at[j].other) {
                        x->aux |= 1;
                    } else if (loop != 0 && at[j].loop == loop) {
                        if (known != loop)
                            slot_writes(g, loop - 1, &sw, 1);
                        known = loop;
                        for (k = 0; k < sw.n && sw.n != SLOT_ANY && sw.off[k] != at[j].off; k++)
                            ;
                        if (k == sw.n)
                            x->aux |= 1;
                    }
                }
                continue;
            }
            for (j = 0; j < n; j++)
                at[j].other |= x->op != J_STORE_SLOT || at[j].off == JJ_PLACE(x->aux);
        }
    }
}

/*
 * Fields added to one object one after the other, as a constructor does it: nothing between them can see the object, so the steps in between
 * are left out. One node checks once, stores all the values and gives the object its last shape. The values that are read in between are
 * global ones, which an added field does not change.
 */
static int is_add(const JNode *x) { return x->op == J_CALL_S && x->aux == JH_ADD_SLOT; }

static uint64_t add_const(JGraph *g, uint32_t n, int k) { return g->consts.v[jj_at(g, jj_inputs(g, jj_at(g, n))[k])->aux]; }

static int add_plain(JGraph *g, uint32_t n)
{
    uint64_t sh = add_const(g, n, 2);
    uint32_t k;

    for (k = 0; k < g->in->nshapes; k++)
        if ((uint64_t)(uintptr_t)g->in->shapes[k].sh == sh)
            return 1;
    return 0;
}

/* Is `v` made behind `c`, in front of `d`? */
static int between(JGraph *g, uint32_t v, uint32_t c, uint32_t d)
{
    for (; c != d; c = jj_at(g, c)->next)
        if (c == v)
            return 1;
    return 0;
}

/* Take `v` from behind `c` and put it in front of it. `*front`: the node that is there now */
static void to_front(JGraph *g, JBlock *b, uint32_t v, uint32_t c, uint32_t *front)
{
    uint32_t q = c;

    while (jj_at(g, q)->next != v)
        q = jj_at(g, q)->next;
    jj_at(g, q)->next = jj_at(g, v)->next;
    jj_at(g, v)->next = c;
    if (*front == JN_NONE)
        b->first = v;
    else
        jj_at(g, *front)->next = v;
    *front = v;
}

static void add_runs(JGraph *g)
{
    uint32_t i, c, d, k, n, at[31], start, plain, sure, front;

    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first, plain = sure = front = JN_NONE; c != JN_NONE; front = c, c = jj_at(g, c)->next) {
            if (jj_at(g, c)->op == J_CHECK_PLAIN)
                plain = c;
            /* the state to go back to from in front of `c`: that of a check since which nothing was written */
            if ((jj_ops[jj_at(g, c)->op].flags & OF_CHECK) && jj_at(g, c)->snap != JN_NONE && !(jj_at(g, c)->flags & NF_KNOWN))
                sure = jj_at(g, c)->snap;
            else if (!is_add(jj_at(g, c)) && (jj_ops[jj_at(g, c)->op].wr != 0 || (jj_ops[jj_at(g, c)->op].flags & (OF_CALL | OF_JCALL))))
                sure = JN_NONE;
            if (!is_add(jj_at(g, c)) || !add_plain(g, c)) {
                if (is_add(jj_at(g, c)))
                    sure = JN_NONE;
                continue;
            }
            n = 0;
            at[n++] = c;
            for (d = jj_at(g, c)->next; d != JN_NONE && n < 31; d = jj_at(g, d)->next) {
                const JNode *x = jj_at(g, d);

                if (x->op == J_NOP || x->op == J_PATCH || x->op == J_LOAD_ABS || x->op == J_BOX || jj_is_const(x))
                    continue;
                /* the look at the room for the first ones is one for all of them */
                if (x->op == J_CHECK_PLAIN && plain != JN_NONE && jj_at(g, plain)->in[0] == x->in[0] && x->in[0] == jj_inputs(g, jj_at(g, c))[0] &&
                    ((x->aux | jj_at(g, plain)->aux) & JJ_NO_ROOM) == 0)        /* that there is no room says nothing about less of it */
                    continue;
                /* a look at a value that does not depend on them goes in front */
                if (x->op == J_CHECK_WORD && sure != JN_NONE &&
                    (!between(g, x->in[0], c, d) || jj_at(g, x->in[0])->op == J_LOAD_ABS ||
                     (jj_at(g, x->in[0])->op == J_BOX && !between(g, jj_at(g, x->in[0])->in[0], c, d))))
                    continue;
                if (!is_add(x) || jj_inputs(g, x)[0] != jj_inputs(g, jj_at(g, c))[0] ||
                    add_const(g, d, 3) != add_const(g, at[n - 1], 3) + 8 || !add_plain(g, d))
                    break;
                at[n++] = d;
            }
            if (n < 2) {
                sure = JN_NONE;
                continue;
            }
            d = at[n - 1];
            start = g->pool.n;
            for (k = 0; k < n + 2; k++)
                if (!jj_push(g->a, &g->pool, k == 0 ? jj_inputs(g, jj_at(g, c))[0] : k == 1 ? jj_inputs(g, jj_at(g, d))[2] :
                             jj_inputs(g, jj_at(g, at[k - 2]))[1]))
                    return;
            for (k = c; k != d; k = jj_at(g, k)->next)
                if (jj_at(g, k)->op == J_CHECK_PLAIN && jj_at(g, k)->aux > jj_at(g, plain)->aux)
                    jj_at(g, plain)->aux = jj_at(g, k)->aux;
            for (k = c; k != d; k = jj_at(g, k)->next)
                if (is_add(jj_at(g, k)) || jj_at(g, k)->op == J_PATCH || jj_at(g, k)->op == J_CHECK_PLAIN) {
                    jj_at(g, k)->op = J_NOP;
                    jj_at(g, k)->in[0] = jj_at(g, k)->in[1] = JN_NONE;
                }
            for (k = c; k != d;) {
                const uint32_t next = jj_at(g, k)->next, v = jj_at(g, k)->in[0];

                if (jj_at(g, k)->op == J_CHECK_WORD) {
                    if (between(g, v, c, k))
                        to_front(g, &g->b.v[g->order.v[i]], v, c, &front);
                    jj_at(g, k)->snap = sure;
                    to_front(g, &g->b.v[g->order.v[i]], k, c, &front);
                }
                k = next;
            }
            sure = JN_NONE;
            jj_at(g, d)->op = J_CALL_W;
            jj_at(g, d)->aux = JH_ADD_RUN;
            jj_at(g, d)->in[0] = start;
            jj_at(g, d)->in[1] = n + 2;
            c = d;
        }
}

/* Which loops leave values to be freed later, by calls or by stores over them? Only those look at how many there are. */
static void quiet_polls(JGraph *g)
{
    uint8_t *parks = jj_alloc(g->a, g->loops.n + 1);
    uint32_t i, c, k;
    int any = 0;

    if (parks == NULL)
        return;
    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i];

        for (c = g->b.v[b].first; c != JN_NONE; c = jj_at(g, c)->next) {
            const JNode *x = jj_at(g, c);

            if (x->op == J_POLL)
                any = 1;
            else if (!parks[g->b.v[b].loop] && ((jj_ops[x->op].flags & (OF_CALL | OF_JCALL)) || (jj_ops[x->op].wr & (E_ANY | E_KEEP))) &&
                     !(jj_ops[x->op].flags & OF_TERM) && x->op != J_STORE_TA && x->op != J_DV_ST && x->op != J_STORE_NUM && x->op != J_FCALL && x->op != J_FCALLP)
                for (k = g->b.v[b].loop; k != 0; k = g->loops.v[k - 1].parent)
                    parks[k] = 1;
        }
    }
    for (i = 0; any && i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next)
            if (jj_at(g, c)->op == J_POLL && g->b.v[g->order.v[i]].loop != 0 && !parks[g->b.v[g->order.v[i]].loop])
                jj_at(g, c)->aux = 0;
}

/* A poll writes to memory in each turn of its loop and waits for what it wrote in the turn before, which is what a short loop then takes. Where a
   counter goes up or down by one, the low bits of that say when it is time: the counter is the poll's operand (emit_poll). */
static void polls_by_counter(JGraph *g)
{
    uint32_t i, c, k;

    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i];
        const JLoop *L;

        if (g->b.v[b].loop == 0)
            continue;
        L = &g->loops.v[g->b.v[b].loop - 1];
        for (c = g->b.v[b].first; c != JN_NONE; c = jj_at(g, c)->next) {
            uint32_t h, way;

            if (jj_at(g, c)->op != J_POLL || jj_at(g, c)->in[0] != JN_NONE || L->latch == JN_NONE || !jj_dominates(g, b, L->latch))
                continue;
            for (way = 0; way < g->b.v[L->header].npreds && g->pool.v[g->b.v[L->header].preds + way] != L->latch; way++)
                ;
            if (way == g->b.v[L->header].npreds)
                continue;
            for (h = g->b.v[L->header].first; h != JN_NONE && jj_at(g, h)->op == J_PHI; h = jj_at(g, h)->next) {
                uint32_t y, q;
                int32_t v;

                if (jj_at(g, h)->rep != R_I32)
                    continue;
                y = g->pool.v[jj_at(g, h)->in[0] + way];
                if ((jj_at(g, y)->op != J_IADDW && jj_at(g, y)->op != J_ISUBW && jj_at(g, y)->op != J_IADD && jj_at(g, y)->op != J_ISUB) ||
                    jj_at(g, y)->in[0] != h || !i32_const(g, jj_at(g, y)->in[1], &v) || (v != 1 && v != -1) || !jj_dominates(g, jj_at(g, y)->block, b))
                    continue;
                if (jj_at(g, y)->block == b) {
                    /* made after the poll: what the turn began with does as well */
                    for (q = g->b.v[b].first, k = 0; q != c; q = jj_at(g, q)->next)
                        k |= q == y;
                    if (!k)
                        y = h;
                }
                jj_at(g, c)->in[0] = y;
                break;
            }
        }
    }
}

/* ---- checking and printing the graph ---- */

#if QJS_JIT_DEBUG
static int jj_after_phi(JGraph *g, const JBlock *bl, uint32_t c)
{
    uint32_t q;

    for (q = bl->first; q != c && jj_at(g, q)->op == J_PHI; q = jj_at(g, q)->next)
        ;
    return q == c;
}

int jj_verify(JGraph *g, const char *when)
{
    uint32_t i, k, c, *pos = jj_alloc(g->a, (g->n.n + 1) * sizeof(uint32_t)), p = 0;

    if (pos == NULL)
        return 1;
#define BAD(...) do { fprintf(stderr, "jit graph (%s): ", when); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); return 0; } while (0)
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next)
            pos[c] = ++p;
    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i];
        JBlock *bl = &g->b.v[b];

        if (bl->last == JN_NONE || !(jj_ops[jj_at(g, bl->last)->op].flags & OF_TERM))
            BAD("block %u has no terminator", b);
        for (c = bl->first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c);
            uint32_t *in = jj_inputs(g, n);

            if (n->block != b)
                BAD("node %u is not in block %u", c, b);
            if ((jj_ops[n->op].flags & OF_TERM) && c != bl->last)
                BAD("terminator %u inside block %u", c, b);
            if ((jj_ops[n->op].flags & OF_CHECK) && !(n->flags & NF_KNOWN) && n->snap == JN_NONE)
                BAD("check %u without a snapshot", c);
            if (n->op == J_PHI) {
                if (!jj_after_phi(g, bl, c))
                    BAD("phi %u is not at the start of block %u", c, b);
                if (n->in[1] != bl->npreds)
                    BAD("phi %u has %u inputs, block %u has %u predecessors", c, n->in[1], b, bl->npreds);
                for (k = 0; k < n->in[1]; k++)
                    if (jj_at(g, in[k])->rep != n->rep && !((n->rep == R_TAG || n->rep == R_WORD) && jj_at(g, in[k])->rep == R_OBJ))
                        BAD("phi %u input %u has another form", c, k);
                continue;
            }
            for (k = 0; k < (uint32_t)jj_ninputs(n); k++) {
                if (in[k] >= g->n.n)
                    BAD("node %u input %u", c, k);
                if (jj_is_const(jj_at(g, in[k])))
                    continue;
                if (pos[in[k]] == 0 || pos[in[k]] >= pos[c] || !jj_dominates(g, jj_at(g, in[k])->block, b))
                    BAD("node %u (%s) uses %u before its definition", c, jj_ops[n->op].name, in[k]);
            }
            for (k = n->snap; k != JN_NONE; k = g->snaps.v[k].parent) {
                uint32_t f = g->snaps.v[k].callee;

                if (f != JN_NONE && !jj_is_const(jj_at(g, f)) && jj_at(g, f)->op != J_VOBJ &&
                    (pos[f] == 0 || pos[f] > pos[c] || !jj_dominates(g, jj_at(g, f)->block, b)))
                    BAD("the snapshot of node %u (%s) is in the function %u before its definition", c, jj_ops[n->op].name, f);
            }
        }
        for (k = 0; k < 2; k++)
            if (bl->succ[k] != JN_NONE) {
                JBlock *t = &g->b.v[bl->succ[k]];
                uint32_t j;

                for (j = 0; j < t->npreds && g->pool.v[t->preds + j] != b; j++)
                    ;
                if (j == t->npreds)
                    BAD("block %u is no predecessor of %u", b, bl->succ[k]);
                if (jj_at(g, t->first)->op == J_PHI && jj_at(g, bl->last)->op != J_JUMP)
                    BAD("block %u branches to %u, which joins values", b, bl->succ[k]);
            }
    }
#undef BAD
    return 1;
}

static void dump_snap(JGraph *g, uint32_t s)
{
    FILE *to = g->in->log != NULL ? g->in->log : stderr;

    for (; s != JN_NONE; s = g->snaps.v[s].parent) {
        JSnap *q = &g->snaps.v[s];
        uint32_t i;

        fprintf(to, " {fn%u@%u:", q->fn, q->pc);
        for (i = 0; i < q->n; i++) {
            JSnapEnt *e = &g->ents.v[q->first + i];
            if (JD_KIND(e->dst) == JD_MORE)
                fprintf(to, " %s%u=%u", JD_KIND2(e->dst) == JD_CELLV ? "cv" : JD_KIND2(e->dst) == JD_CELLA ? "ca" : JD_KIND2(e->dst) == JD_NT ? "newt" : "ctl", JD_IDX2(e->dst), e->node);
            else
                fprintf(to, " %c%u=%u", JD_KIND(e->dst) == JD_REG ? 'r' : JD_KIND(e->dst) == JD_VAR ? 'v' : 'a', JD_IDX(e->dst), e->node);
        }
        fprintf(to, "}");
    }
}

void jj_dump(JGraph *g, const char *when)
{
    static const char *const reps[] = { "-", "tag", "i32", "f64", "bool", "obj", "ptr", "vec", "f32", "word" };
    FILE *to = g->in->log != NULL ? g->in->log : stderr;
    uint32_t i, c;
    int k;

    fprintf(to, "== jit graph, %s: %u nodes, %u blocks, %u loops\n", when, g->n.n, g->b.n, g->loops.n);
    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i];
        JBlock *bl = &g->b.v[b];

        fprintf(to, "b%u: loop %u depth %u idom %d%s\n", b, bl->loop, bl->depth, (int)bl->idom, bl->cold ? " cold" : "");
        for (c = bl->first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c);
            uint32_t *in = jj_inputs(g, n);

            fprintf(to, "  %5u %-4s %s", c, reps[n->rep], jj_ops[n->op].name);
            for (k = 0; k < jj_ninputs(n); k++)
                fprintf(to, " %u", in[k]);
            if (n->op == J_CONST || n->op == J_CONST_F64)
                fprintf(to, " #%llx", (unsigned long long)g->consts.v[n->aux]);
            else
                fprintf(to, " [%u]", n->aux);
            if (n->snap != JN_NONE && (jj_ops[n->op].flags & OF_CHECK))
                dump_snap(g, n->snap);
            fputc('\n', to);
        }
        if (bl->succ[0] != JN_NONE)
            fprintf(to, "        -> b%u", bl->succ[0]);
        if (bl->succ[1] != JN_NONE)
            fprintf(to, " else b%u", bl->succ[1]);
        fputc('\n', to);
    }
    if (g->in->log != NULL)
        for (i = 0; i < g->n.n; i++)
            if (jj_ops[jj_at(g, i)->op].flags & (OF_CALL | OF_JCALL))
                fprintf(to, "from %u %u %u\n", i, g->blame[i] >> 16, g->blame[i] & 0xffff);
}
#else
int jj_verify(JGraph *g, const char *when) { (void)g; (void)when; return 1; }
void jj_dump(JGraph *g, const char *when) { (void)g; (void)when; }
#endif

/* ---- properties that are words of 32 bits ---- */

/* A property of 32 bits that is or can be kept as it is in the object. */
static int word_load(JGraph *g, uint32_t n)
{
    const JNode *x = jj_at(g, n);

    return x->rep == R_WORD || (x->op == J_LOAD_SLOT && (x->aux & JJ_NARROW) != 0 && x->rep == R_TAG);
}

/* Does `n` store its operand `k` to a property of 32 bits? */
static int stores_word(JGraph *g, const JNode *n, int k)
{
    uint32_t i;
    uint64_t sh;

    if (n->op == J_STORE_SLOT)
        return k == 1 && (n->aux & JJ_NARROW) != 0;
    if (n->op == J_CALL_S)
        return k == 1 && n->aux == JH_ADD_SLOT && (g->consts.v[jj_at(g, jj_inputs(g, n)[3])->aux] & JJ_NARROW) != 0;
    if (k < 2 || !((n->op == J_CALL_W && n->aux == JH_ADD_RUN) || (n->op == J_CALL_A && n->aux == JH_NEW_FILLED)))
        return 0;
    sh = g->consts.v[jj_at(g, jj_inputs(g, n)[n->op == J_CALL_W])->aux];
    for (i = 0; i < g->in->nshapes; i++)
        if ((uint64_t)(uintptr_t)g->in->shapes[i].sh == sh)
            return (g->in->shapes[i].at & JJ_NARROW) != 0;
    return 0;
}

/* Does operand `k` of `n` do with the word of a property (R_WORD)? */
static int takes_word(JGraph *g, const JNode *n, int k)
{
    const JNode *c;
    uint64_t v;
    uint32_t w;

    switch (n->op) {
    case J_CHECK_OBJ: return n->aux == 0;
    case J_UNBOX_I32: return n->aux == 0;
    case J_UNBOX_F64: case J_NULLISH: case J_CHECK_STR: case J_CHECK_WORD: case J_WORD_FITS: case J_WORD_VALUE: return 1;
    case J_TRUTHY: return !g->cabi;
    case J_PHI: return n->rep == R_WORD;
    case J_SEQ: return !g->cabi && word_load(g, n->in[0]) && word_load(g, n->in[1]);
    case J_TAGCMP:
        w = n->aux & 0xff;
        return w == JJ_TAG_OBJECT || w == JJ_TAG_STRING || w == JJ_TAG_ROPE || (w >= JJ_TAG_INT && w <= JJ_TAG_UNINIT);
    case J_STORE_SLOT: case J_CALL_S: case J_CALL_W: case J_CALL_A: return stores_word(g, n, k);
    case J_CHECK_VAL:
        v = g->consts.v[n->aux];
        break;
    case J_VCMP:
        c = jj_at(g, n->in[1]);
        if (c->rep == R_OBJ)
            return k == 0;
        if (k != 0 || c->op != J_CONST)
            return 0;
        v = g->consts.v[c->aux];
        break;
    default:
        return 0;
    }
    return v >> 48 == JJ_TAG_OBJECT || (v >> 48 >= JJ_TAG_COUNTED_END && jj_word(v, &w));
}

static int boxed_int(JGraph *g, uint32_t n)
{
    const JNode *x = jj_at(g, n);

    return x->op == J_BOX && jj_at(g, x->in[0])->rep == R_I32 && !jj_is_const(jj_at(g, x->in[0]));
}

/* Has the int `n` no more than the 31 bits that a word has for it? */
static int fits_word(JGraph *g, uint32_t n, int depth)
{
    const JNode *x = jj_at(g, n);
    int32_t v;

    if (depth > 4)
        return 0;
    switch (x->op) {
    case J_CONST_I32:
        v = (int32_t)x->aux;
        return v >= -0x40000000 && v < 0x40000000;
    case J_BOOL_TO_I32: return 1;
    case J_UNBOX_I32:
        x = jj_at(g, x->in[0]);
        return x->rep == R_WORD || x->op == J_WORD_VALUE || (x->op == J_LOAD_SLOT && (x->aux & JJ_NARROW) != 0);
    case J_TLOAD_SLOT: return (x->aux & JJ_NARROW) != 0;
    case J_IAND:
        for (int k = 0; k < 2; k++)
            if (jj_at(g, x->in[k])->op == J_CONST_I32 && jj_at(g, x->in[k])->aux < 0x40000000)
                return 1;
        return fits_word(g, x->in[0], depth + 1) && fits_word(g, x->in[1], depth + 1);
    case J_IOR: case J_IXOR: return fits_word(g, x->in[0], depth + 1) && fits_word(g, x->in[1], depth + 1);
    case J_ISAR: return (jj_at(g, x->in[1])->op == J_CONST_I32 && (jj_at(g, x->in[1])->aux & 31) != 0) || fits_word(g, x->in[0], depth + 1);
    case J_ISHR: return jj_at(g, x->in[1])->op == J_CONST_I32 && (jj_at(g, x->in[1])->aux & 31) > 1;
    default: return 0;
    }
}

/* An object whose address is known to be a word: it was loaded as one, by a variable that may be one too (`cand`), or this code made it. */
static int low_object(JGraph *g, const JNode *x, const uint8_t *cand)
{
    if (x->rep != R_OBJ)
        return 0;
    if (x->op == J_CALL_A)
        return x->aux == JH_NEW_FILLED || x->aux == JH_ARRAY_FROM || x->aux == JH_CLOSURE || x->aux == JH_REGEXP;
    if (x->op == J_TLOAD_SLOT)
        return (x->aux & JJ_NARROW) != 0;
    return x->op == J_CHECK_OBJ && (word_load(g, x->in[0]) || (jj_at(g, x->in[0])->op == J_PHI && cand[x->in[0]] == 3));
}

/*
 * A variable that only ever gets words of properties, objects that came from some, and null and the like, is a word itself when something looks at it as one: what walks a list does.
 * Returns how many constants may be made for them, or -1 when there is no memory.
 */
static int word_phis(JGraph *g, uint8_t *cand)
{
    const uint32_t nn = g->n.n;
    uint32_t i, c, w;
    uint8_t *from = jj_alloc(g->a, nn);         /* it is one only because another variable asks for it */
    int again, k, nin, consts = 0;
    bool low = false;                           /* something here has narrow properties, so all objects are below 4 GB (jit_low) */

    if (from == NULL)
        return -1;

    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            const JNode *n = jj_at(g, c);
            const uint32_t *in = jj_inputs(g, n);

            if (n->op == J_PHI) {
                if (n->rep == R_TAG)
                    cand[c] |= 1;
                continue;
            }
            if ((n->op == J_LOAD_SLOT || n->op == J_TLOAD_SLOT) && (n->aux & JJ_NARROW))
                low = true;
            for (k = 0, nin = jj_ninputs(n); k < nin; k++)
                if (in[k] != JN_NONE && jj_at(g, in[k])->op == J_PHI && n->op != J_SEQ && takes_word(g, n, k))
                    cand[in[k]] |= 2;
        }
    if (!low) {
        memset(cand, 0, nn);
        return 0;
    }
    /* what goes into such a variable is asked for as a word, too */
    do {
        again = 0;
        for (c = 0; c < nn; c++) {
            const uint32_t *in;

            if (cand[c] != 3)
                continue;
            in = jj_inputs(g, jj_at(g, c));
            for (k = 0, nin = jj_ninputs(jj_at(g, c)); k < nin; k++)
                if (cand[in[k]] == 1) {
                    cand[in[k]] = 3;
                    from[in[k]] = 1;
                    again = 1;
                }
        }
    } while (again);
    do {
        again = 0;
        for (c = 0; c < nn; c++) {
            const JNode *n = jj_at(g, c);
            const uint32_t *in;
            int loads = 0;

            if (cand[c] != 3)
                continue;
            in = jj_inputs(g, n);
            for (k = 0, nin = jj_ninputs(n); k < nin; k++) {
                const JNode *x = jj_at(g, in[k]);

                if ((x->op == J_LOAD_SLOT && word_load(g, in[k])) || (x->op == J_PHI && in[k] != c && cand[in[k]] == 3) || low_object(g, x, cand))
                    loads++;
                else if (in[k] != c &&
                         !(x->op == J_CONST && x->rep == R_TAG && g->consts.v[x->aux] >> 48 >= JJ_TAG_COUNTED_END && jj_word(g->consts.v[x->aux], &w)))
                    break;
            }
            if (k < nin || loads == 0) {
                cand[c] = 0;
                again = 1;
            }
        }
    } while (again);
    /* and not when that one is none after all */
    do {
        again = 0;
        for (c = 0; c < nn; c++) {
            const uint32_t *in;

            if (cand[c] != 3 || from[c] == 1)
                continue;
            in = jj_inputs(g, jj_at(g, c));
            for (k = 0, nin = jj_ninputs(jj_at(g, c)); k < nin; k++)
                if (from[in[k]] == 1 && cand[in[k]] == 3) {
                    from[in[k]] = 0;
                    again = 1;
                }
        }
    } while (again);
    for (c = 0; c < nn; c++)
        if (from[c] == 1)
            cand[c] = 0;
    for (c = 0; c < nn; c++)
        if (cand[c] == 3) {
            const uint32_t *in = jj_inputs(g, jj_at(g, c));

            for (k = 0, nin = jj_ninputs(jj_at(g, c)); k < nin; k++)
                consts += jj_at(g, in[k])->op == J_CONST;
        }
    return consts;
}

/* The block all ways to `a` and to `b` come through; either may be JN_NONE: the other. */
static uint32_t both_behind(JGraph *g, uint32_t a, uint32_t b)
{
    if (a == JN_NONE || b == JN_NONE)
        return a == JN_NONE ? b : a;
    while (a != b) {
        if (a > b)
            a = g->b.v[a].idom;
        else
            b = g->b.v[b].idom;
        if (a == JN_NONE || b == JN_NONE)
            return 0;
    }
    return a;
}

/* Is what was found out in block `a` known in block `b`, and in `a` itself when `here`? */
static int found_in(JGraph *g, uint32_t a, uint32_t b, int here) { return a == b ? here : jj_dominates(g, a, b); }

/* Where the value of the word `c` is made when all that want it are behind `t`, which is behind the block of `c`: in `t`, or on the way to it when `t`
   runs more often. */
static uint32_t value_block(JGraph *g, uint32_t c, uint32_t t, const uint8_t *live)
{
    const uint32_t from = jj_at(g, c)->block;
    uint32_t q;

    while (t != from && t > from) {
        for (q = g->b.v[from].loop; q != 0 && q != g->b.v[t].loop; q = g->loops.v[q - 1].parent)
            ;
        if (live[t] && q == g->b.v[t].loop)
            return t;
        t = g->b.v[t].idom;
    }
    return from;
}

/* The node of block `t` that the value of `c` is made behind, JN_NONE for its start: in front of the first that wants it, or of the branch and its test. */
static uint32_t value_behind(JGraph *g, uint32_t t, uint32_t c)
{
    uint32_t p = JN_NONE, pp = JN_NONE, x;
    int k, nin;

    for (x = g->b.v[t].first; x != g->b.v[t].last; pp = p, p = x, x = jj_at(g, x)->next) {
        const JNode *n = jj_at(g, x);

        if (n->op == J_PHI)
            continue;
        for (k = 0, nin = jj_ninputs(n); k < nin; k++)
            if (jj_inputs(g, jj_at(g, x))[k] == c && !takes_word(g, n, k))
                return p;
    }
    return jj_at(g, x)->op == J_BRANCH && p != JN_NONE && jj_at(g, x)->in[0] == p && jj_at(g, p)->op != J_PHI ? pp : p;
}

/*
 * A property that is a word is looked at, compared and stored as it is. Its value is made where something else wants it: in front of the first that
 * does when that is in the block of the load, else in the last block that all of them are behind. States may name the word, and so may the list of what
 * the collector looks at.
 */
static void stay_words(JGraph *g)
{
    const uint32_t nn = g->n.n;
    uint32_t *uses, *others, *at, *prev, *val, *made, *want, *chk, i, c, p;
    uint8_t *cand, *live, *seen;
    int any = 0, consts;

    for (i = 0; i < g->in->nshapes && !any; i++)
        any = (g->in->shapes[i].at & JJ_NARROW) != 0;
    if (!any || (uses = jj_alloc(g->a, 7 * nn * sizeof(*uses))) == NULL || (live = jj_alloc(g->a, g->b.n)) == NULL || (seen = jj_alloc(g->a, nn)) == NULL)
        return;
    if ((cand = jj_alloc(g->a, nn)) == NULL)
        return;
    if ((consts = word_phis(g, cand)) < 0)
        return;
    /* each load and variable can get one node more, and so can each store */
    if ((at = jj_alloc(g->a, (2 * nn + 1 + (uint32_t)consts) * sizeof(*at))) == NULL)
        return;
    memcpy(at, g->uses, (g->nuses < nn ? g->nuses : nn) * sizeof(*at));
    g->uses = at;
    g->nuses = 2 * nn + 1 + (uint32_t)consts;
    if (2 * nn + (uint32_t)consts < JJ_MAX_NODES)
        for (c = 0; c < nn; c++) {
            int k, nin;

            if (cand[c] != 3)
                continue;
            jj_at(g, c)->rep = R_WORD;
            for (k = 0, nin = jj_ninputs(jj_at(g, c)); k < nin; k++) {
                const uint32_t y = jj_inputs(g, jj_at(g, c))[k];
                uint32_t z, w = 0;

                if (jj_at(g, y)->op != J_CONST)
                    continue;
                jj_word(g->consts.v[jj_at(g, y)->aux], &w);
                z = new_node(g, jj_at(g, y)->block, J_CONST_I32, R_WORD, JN_NONE, JN_NONE, w, JN_NONE, 0, 0);
                if (z == JN_NONE) {
                    g->failed = 1;
                    g->why = "too much code";
                    return;
                }
                jj_at(g, z)->type = jj_at(g, y)->type;
                g->uses[z] = 1;
                jj_inputs(g, jj_at(g, c))[k] = z;
            }
        }
    others = uses + nn;             /* uses that want the value */
    at = others + nn;               /* the first one in the same block */
    prev = at + nn;                 /* and what is in front of that one */
    val = prev + nn;
    want = val + nn;                /* the block that all of them are behind, plus one */
    chk = want + nn;                /* the first that found an object in it */
    for (i = 0; i < g->order.n; i++)
        live[g->order.v[i]] = 1;
#define IS(x) ((x) < nn && ((jj_at(g, x)->op == J_LOAD_SLOT && (jj_at(g, x)->aux & JJ_NARROW) != 0 && jj_at(g, x)->rep == R_TAG) || \
                           (jj_at(g, x)->op == J_PHI && jj_at(g, x)->rep == R_WORD)))
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            const JNode *n = jj_at(g, c);

            if (n->op == J_CHECK_OBJ && n->aux == 0 && IS(n->in[0]) && chk[n->in[0]] == 0)
                chk[n->in[0]] = c;
        }
    for (i = 0; i < g->order.n; i++)
        for (p = JN_NONE, c = g->b.v[g->order.v[i]].first; c != JN_NONE; p = c, c = jj_at(g, c)->next) {
            const JNode *n = jj_at(g, c);
            uint32_t *in = jj_inputs(g, jj_at(g, c));
            int k, nin = jj_ninputs(n);

            if (c < nn)
                seen[c] = 1;
            for (k = 0; k < nin; k++) {
                if (in[k] == JN_NONE || !IS(in[k]))
                    continue;
                if (takes_word(g, n, k)) {
                    uses[in[k]]++;
                } else if (chk[in[k]] != 0 && (n->op == J_PHI || n->op == J_STORE_ELEM || n->op == J_STORE_VAR || (jj_ops[n->op].flags & (OF_CALL | OF_JCALL))) &&
                           found_in(g, jj_at(g, chk[in[k]])->block, n->op == J_PHI ? g->pool.v[g->b.v[n->block].preds + k] : n->block, n->op == J_PHI || seen[chk[in[k]]])) {
                    /* it is an object here, whose word is its value */
                    g->uses[in[k]]--;
                    in[k] = chk[in[k]];
                    g->uses[in[k]]++;
                } else {
                    others[in[k]]++;
                    want[in[k]] = 1 + both_behind(g, want[in[k]] - 1, n->op == J_PHI ? g->pool.v[g->b.v[n->block].preds + k] : n->block);
                    if (at[in[k]] == 0 && n->op != J_PHI && n->block == jj_at(g, in[k])->block && !(jj_ops[n->op].flags & OF_TERM)) {
                        at[in[k]] = c;
                        prev[in[k]] = p;
                    }
                }
            }
        }
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            uint32_t v, next;

            if (!IS(c) || (uses[c] == 0 && others[c] != 0 && jj_at(g, c)->op != J_PHI))
                continue;
            if (others[c] != 0) {
                JNode x;

                if (g->n.n >= JJ_MAX_NODES)
                    continue;
                memset(&x, 0, sizeof(x));
                x.op = J_WORD_VALUE;
                x.rep = R_TAG;
                x.type = jj_at(g, c)->type;
                x.block = jj_at(g, c)->block;
                x.in[0] = c;
                x.in[1] = x.in[2] = x.snap = JN_NONE;
                v = g->n.n;
                if (at[c] == 0 && (x.block = (uint16_t)value_block(g, c, want[c] - 1, live)) != jj_at(g, c)->block) {
                    JBlock *b = &g->b.v[x.block];

                    p = value_behind(g, x.block, c);
                    x.next = p == JN_NONE ? b->first : jj_at(g, p)->next;
                    if (!jj_push(g->a, &g->n, x))
                        return;
                    if (p == JN_NONE)
                        b->first = v;
                    else
                        jj_at(g, p)->next = v;
                    goto placed;
                }
                p = at[c] != 0 ? prev[c] : c;
                while (at[c] != 0 ? (next = jj_at(g, p)->next) != at[c] : (next = jj_at(g, p)->next) != JN_NONE && jj_at(g, next)->op == J_PHI)
                    p = next;
                x.next = jj_at(g, p)->next;
                if (!jj_push(g->a, &g->n, x))
                    return;
                jj_at(g, p)->next = v;
placed:
                g->reason[v] = 0;
                g->blame[v] = g->blame[c];
                g->uses[v] = others[c];
                g->uses[c] -= others[c] - 1;
                val[c] = v;
            }
            jj_at(g, c)->rep = R_WORD;
        }
#undef IS
    memset(at, 0, nn * sizeof(*at));        /* the word of a boxed int, made in this block */
    if ((made = jj_alloc(g->a, (g->n.n + nn) * sizeof(*made))) == NULL)        /* ... and of any other value */
        return;
    memset(prev, 0, nn * sizeof(*prev));                /* is it stored to a property of 32 bits? */
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            const JNode *n = jj_at(g, c);

            if (n->op == J_STORE_SLOT || n->op == J_CALL_S || n->op == J_CALL_W || n->op == J_CALL_A)
                for (int k = 0, nin = jj_ninputs(n); k < nin; k++)
                    if (jj_inputs(g, n)[k] < nn && stores_word(g, n, k))
                        prev[jj_inputs(g, n)[k]] = 1;
        }
#define HERE(x) (jj_at(g, x)->block == n->block || jj_dominates(g, jj_at(g, x)->block, n->block))
    for (i = 0; i < g->order.n; i++) {
        JBlock *b = &g->b.v[g->order.v[i]];

        for (p = JN_NONE, c = b->first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c);
            uint32_t *in = jj_inputs(g, n);
            int k, nin = jj_ninputs(n);

            if (n->op == J_CHECK_WORD && jj_at(g, n->in[0])->rep == R_WORD) {
                g->uses[n->in[0]]--;
                if (p == JN_NONE)
                    b->first = n->next;
                else
                    jj_at(g, p)->next = n->next;
                continue;
            }
            /* an int goes from its register into the word, without becoming a value first */
            if (n->op == J_CHECK_WORD && boxed_int(g, n->in[0]) && prev[n->in[0]]) {
                const uint32_t box = n->in[0];

                n->op = J_WORD_OF;
                n->rep = R_WORD;
                n->type = JT_INT;
                n->aux = (uint32_t)fits_word(g, jj_at(g, box)->in[0], 0);
                if (n->aux)
                    n->flags |= NF_KNOWN;
                n->in[0] = jj_at(g, box)->in[0];
                g->uses[n->in[0]]++;
                g->uses[box]--;
                at[box] = c;
            }
            /* any other value is looked at and made a word at once */
            if (n->op == J_CHECK_WORD && jj_at(g, n->in[0])->rep == R_TAG && n->in[0] < nn && prev[n->in[0]] &&
                !jj_is_const(jj_at(g, n->in[0])) && (jj_at(g, n->in[0])->type & ~JT_OBJ) != 0 &&
                (jj_at(g, n->in[0])->type & ~JT_DBL) != 0) {
                n->op = J_WORD_OF;
                n->rep = R_WORD;
                n->type = jj_at(g, n->in[0])->type & ~JT_DBL;
                n->aux = 0;
                made[n->in[0]] = c;
            }
            for (k = 0; k < nin && (n->op == J_STORE_SLOT || n->op == J_CALL_S || n->op == J_CALL_W || n->op == J_CALL_A); k++) {
                const uint32_t v = in[k];

                if (v >= nn || !stores_word(g, n, k))
                    continue;
                if (boxed_int(g, v)) {
                    if (at[v] == 0 || !HERE(at[v])) {
                        JNode x;

                        if (g->n.n >= JJ_MAX_NODES || g->n.n >= g->nuses)
                            continue;
                        memset(&x, 0, sizeof(x));
                        x.op = J_WORD_OF;
                        x.rep = R_WORD;
                        x.type = JT_INT;
                        x.aux = 1;              /* it has been looked at */
                        x.flags = NF_USED | NF_KNOWN;
                        x.block = n->block;
                        x.in[0] = jj_at(g, v)->in[0];
                        x.in[1] = x.in[2] = x.snap = JN_NONE;
                        x.next = c;
                        at[v] = g->n.n;
                        if (!jj_push(g->a, &g->n, x))
                            return;
                        n = jj_at(g, c);
                        in = jj_inputs(g, n);
                        g->reason[at[v]] = 0;
                        g->blame[at[v]] = g->blame[c];
                        g->uses[at[v]] = 0;
                        g->uses[x.in[0]]++;
                        if (p == JN_NONE)
                            b->first = at[v];
                        else
                            jj_at(g, p)->next = at[v];
                        p = at[v];
                    }
                    in[k] = at[v];
                } else if (made[v] != 0 && HERE(made[v])) {
                    in[k] = made[v];
                } else {
                    continue;
                }
                g->uses[in[k]]++;
                g->uses[v]--;
            }
            in = jj_inputs(g, n);
            p = c;
            for (k = 0; k < nin; k++)
                if (in[k] != JN_NONE && in[k] < nn && val[in[k]] != 0 && !takes_word(g, n, k))
                    in[k] = val[in[k]];
        }
    }
#undef HERE
    /* the values that nobody asks for now */
    for (i = 0; i < g->order.n; i++) {
        JBlock *b = &g->b.v[g->order.v[i]];

        for (p = JN_NONE, c = b->first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c);

            if (n->op != J_BOX || c >= nn || at[c] == 0 || g->uses[c] != 0) {
                p = c;
                continue;
            }
            g->uses[n->in[0]]--;
            if (p == JN_NONE)
                b->first = n->next;
            else
                jj_at(g, p)->next = n->next;
        }
    }
}

/* ---- one compile ---- */

int jj_compile(JJInput *in, JJOutput *out)
{
    JJArena *a = &in->arena;
    JGraph *g = NULL;
    JAlloc al;
    int k, i, total = in->inline_total;
    size_t mark0, top0;
    const uint8_t **argcap;

    memset(out, 0, sizeof(*out));
    in->widen = jj_alloc(a, sizeof(*in->widen));
    /* the pre-scan of the function itself outlives one try, so it is made before the arena is marked. The others are looked at when a call of
       them comes up, which for many never happens, and again in each try */
    g = jj_alloc(a, sizeof(*g));
    if (g == NULL) {
        out->why = "memory";
        return 0;
    }
    g->in = in;
    g->a = a;
    g->lay = in->lay;
    if (jb_scan(g, &in->fns[0]) == NULL || (argcap = jj_alloc_raw(a, in->nfns * sizeof(*argcap))) == NULL) {
        out->why = "pre-scan";
        return 0;
    }
    jb_cap_scan(g, &in->fns[0]);
    for (i = 0; i < (int)in->nfns; i++)
        argcap[i] = in->fns[i].argcap;
    mark0 = a->used;
    top0 = a->top;
    in->novec = 0;
again:
    for (k = 0; k < JJ_MAX_BUILD_TRIES; k++) {
        /* what one try left behind is dropped; the arena hands out zeroed memory */
        memset(a->base + mark0, 0, a->used - mark0);
        a->used = mark0;
        a->top = top0;
        a->oom = 0;
        for (i = 1; i < (int)in->nfns; i++) {
            in->fns[i].scan = NULL;
            in->fns[i].argcap = argcap[i];
        }
        in->widen->again = 0;
        memset(g, 0, sizeof(*g));
        g->in = in;
        g->a = a;
        g->lay = in->lay;
        if (jj_build(g, in))
            break;
        if (jit_cancelled(in))
            break;
        if (in->widen->again)
            continue;
        if (in->inline_total == 0)
            break;
        /* most reasons to fail lie in inlined code or in its size: once without */
        in->inline_total = in->inline_total > JJ_INL_ALWAYS ? JJ_INL_ALWAYS : 0;
    }
    in->inline_total = total;
    if (g->failed || k == JJ_MAX_BUILD_TRIES) {
        out->why = g->why ? g->why : "too many tries";
        return 0;
    }
    if (in->dump)
        jj_dump(g, "built");
    if (in->verify && !jj_verify(g, "built")) {
        if (in->log != NULL)
            jj_dump(g, "wrong");
        out->why = "graph check";
        return 0;
    }
    jj_passes(g);
    if (g->failed) {
        out->why = g->why;
        return 0;
    }
    if (!a->oom) {
        typed_loads(g);
        number_stores(g);
        slot_facts(g);
        number_fields(g);
        quiet_polls(g);
        if (!g->failed && !g->a->oom)
            jj_join_selects(g);
        if (g->loops.n != 0 && !in->novec)
            jj_vectorize(g);
        polls_by_counter(g);
        split_joins(g);
        add_runs(g);
        if (!g->a->oom)
            stay_words(g);
    }
    if (in->dump)
        jj_dump(g, "cleaned");
    if (in->verify && !jj_verify(g, "cleaned")) {
        out->why = "graph check";
        return 0;
    }
    memset(&al, 0, sizeof(al));
    if (!g->failed && !a->oom)
        jj_join_selects(g);
    if (g->failed || a->oom || !jj_regalloc(g, &al)) {
        if (g->nvec != 0) {
            /* once more without vectors */
            in->novec = 1;
            in->inline_total = total;
            goto again;
        }
        out->why = "register allocation";
        return 0;
    }
    if (!jj_lower(g, &al, out)) {
        if (out->why == NULL)
            out->why = a->oom ? "memory" : "code size";
        return 0;
    }
    out->uses_put_epoch = g->put_epoch_used != 0;
    out->uses_iter = g->iter_used != 0;
    out->uses_ta_put = g->ta_put_used != 0;
    out->ok = 1;
    return 1;
}
#endif /* QJS_JIT */
