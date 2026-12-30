/*
 * JIT for the register VM: register allocation.
 *
 * Linear scan over one interval per value, from its definition to its last use, and through whole loops where the value comes from
 * outside. A value keeps one place for its whole life: a register, a slot, or both. Constants have no place; they are made at each use.
 *
 * Calls: an ordinary one leaves only the registers C functions keep; a value that the collector must see lives in a slot as well, which
 * the slot map of the call names. A call of compiled code leaves no register. Helpers on paths seldom taken do not count: their stubs save
 * what is live.
 */
#include "quickjs-jit.h"

#if QJS_JIT
#include "quickjs-jit-asm.h"

typedef struct RA {
    JGraph *g;
    JAlloc *al;
    uint32_t npos;
    uint32_t *loop_first, *loop_last;       /* positions per loop */
    uint32_t *ccalls, *jcalls;              /* calls before each position, counted */
    uint32_t *weight;
    uint32_t *hint;                         /* a node whose register would save a move */
    uint32_t *lastin;                       /* of the values a loop carries: the last use inside the loop */
    uint32_t *with;                         /* the value whose place this one shares, which is live wherever this one is, or 0 */
    int keep;                               /* the uses being noted belong to a handler: they must be in memory */
    uint32_t back[2];                       /* operands of the node whose uses are being noted that its way out puts back, or JN_NONE */
    int named;                              /* they are only looked at when the code is left: a slot is as good as a register */
    uint32_t *bweight;                      /* per block: what a use there counts */
    uint32_t *seen;                         /* per snapshot: the last block its uses were noted for, twice, and one more when that was for all of them */
} RA;

/* The value is needed until `p` (even: by the node there; odd: after it), in block `b`. */
static void use(RA *ra, uint32_t n, uint32_t p, uint32_t b)
{
    JGraph *g = ra->g;
    JLoc *l = &ra->al->loc[n];
    uint32_t k;

    if (n == JN_NONE || jj_is_const(jj_at(g, n)) || jj_at(g, n)->op == J_VOBJ)
        return;
    if (n == ra->back[0] || n == ra->back[1])
        p &= ~(uint32_t)1;
    for (k = g->b.v[b].loop; k != 0; k = g->loops.v[k - 1].parent)
        if (g->loops.v[k - 1].latch != JN_NONE && l->start < ra->loop_first[k - 1] && ra->loop_last[k - 1] > p)
            p = ra->loop_last[k - 1];
    if (p > l->end)
        l->end = p;
    k = g->b.v[jj_at(g, n)->block].loop;
    if (jj_at(g, n)->op == J_PHI && k != 0 && p > ra->lastin[n] && p <= ra->loop_last[k - 1])
        ra->lastin[n] = p;
    l->in_slot |= (uint8_t)(ra->keep != 0);
    if (!ra->named)
        ra->weight[n] += ra->bweight[b];
}

/* The uses in a snapshot. A block's are noted from its end on, so that one it has met says nothing new in front of there. */
static void use_snap(RA *ra, uint32_t s, uint32_t p, uint32_t b, int full)
{
    JGraph *g = ra->g;
    uint32_t i, k, at = 2 * (b + 1);

    for (; s != JN_NONE; s = g->snaps.v[s].parent) {
        JSnap *q = &g->snaps.v[s];

        if (!ra->keep) {
            if (ra->seen[s] >= at + (uint32_t)full && ra->seen[s] <= at + 1)
                return;
            ra->seen[s] = at + (uint32_t)full;
        }
        use(ra, q->callee, p, b);
#if !QJS_EMBED      /* there a backtrace tells the receivers too */
        if (!full)
            continue;
#endif
        use(ra, q->thisv, p, b);
#if QJS_EMBED
        if (!full)
            continue;
#endif
        for (i = 0; i < q->n; i++)
            use(ra, g->ents.v[q->first + i].node, p, b);
        for (i = 0; i < q->nv; i++) {
            JSnapV *v = &g->vsnaps.v[q->vfirst + i];
            for (k = 0; k < v->n; k++)
                use(ra, g->pool.v[v->first + k], p, b);
        }
    }
}

/* Operations that write their result before they have read every operand. */
static int late_inputs(JGraph *g, const JNode *n, int k)
{
    if (jj_undoable(g, n))
        return 0;
    if (jj_ops[n->op].flags & (OF_COLD | OF_CHECK))
        return 1;
#if QJS_WASM
    if (n->op == J_WDIV || n->op == J_WUN)
        return 1;
    if (n->op == J_WBI)
        return n->aux > JWB_MUL || (k != 0 && n->aux == JWB_SUB);
    if (n->op == J_WFM || n->op == J_WIM)
        return k != 0;
#endif
    if (n->op == J_LSEL && k == 2)
        return 0;
    switch (n->op) {
    case J_LOAD_TA: case J_STORE_TA: case J_DV_LD: case J_DV_ST: case J_DV_SWAP: case J_CLZ: case J_CHARCODE: case J_F64_WRAP: case J_FCMP: case J_NULLISH: case J_ICLAMP8: case J_CELL_PTR: case J_BC_IS:
    case J_U32_TO_F64: case J_LSEL: case J_LBIN:
        return 1;
    default:
        return 0;
    }
}

static int inside(JGraph *g, uint32_t b, uint32_t loop);

/*
 * What a loop carries from one turn to the next, `s` in `s = s + x`, is named by a PHI, and the new value has a name of its own. When the old
 * value is also used behind the loop its interval covers the whole loop, as intervals have no holes, and the two would get different
 * places with a move between them on every turn. The new value takes the place of the PHI if that is not looked at any more once the new one
 * exists: no use in the loop comes after it, and neither does a way out of the loop.
 */
static void share_places(RA *ra)
{
    JGraph *g = ra->g;
    JAlloc *al = ra->al;
    uint32_t i, k, c;

    for (i = 0; i < g->loops.n; i++) {
        JLoop *lp = &g->loops.v[i];
        uint32_t b = lp->header, np, bad = 0;

        if (lp->latch == JN_NONE)
            continue;
        np = g->b.v[b].npreds;
        for (k = 0; k < np && g->pool.v[g->b.v[b].preds + k] != lp->latch; k++)
            ;
        if (k == np)
            continue;
        for (c = g->b.v[b].first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
            uint32_t v = g->pool.v[jj_at(g, c)->in[0] + k], q, j;
            JNode *n = jj_at(g, v);
            JLoc *p = &al->loc[c], *o = &al->loc[v];

            if (jj_is_const(n) || n->op == J_PHI || n->op == J_VOBJ || n->op == J_RELOAD || n->op == J_PARAM || n->op == J_CALLEE || n->op == J_THIS ||
                n->rep != jj_at(g, c)->rep || (jj_ops[n->op].flags & (OF_CALL | OF_JCALL | OF_COLD)) || ((jj_ops[n->op].flags & OF_CHECK) && !jj_undoable(g, n)) || g->b.v[n->block].loop != i + 1 ||
                g->b.v[n->block].cold || ra->with[v] != 0 || jj_counted(n) != jj_counted(jj_at(g, c)))
                continue;
            if (p->end <= ra->loop_last[i] || o->end > ra->loop_last[i] || ra->lastin[c] > al->pos[v] || o->start < ra->loop_first[i])
                continue;
            for (j = 0; j < g->order.n && !bad; j++) {
                uint32_t w = g->order.v[j];

                if (inside(g, w, i + 1) && (al->block_pos[w] < ra->loop_first[i] || al->block_pos[w] > ra->loop_last[i]))
                    bad = 1;
            }
            if (bad)
                break;
            for (q = 0, j = 0; j < g->order.n && !q; j++) {
                JBlock *w = &g->b.v[g->order.v[j]];

                if (inside(g, g->order.v[j], i + 1) && w->last != JN_NONE && al->pos[w->last] > al->pos[v])
                    q = (w->succ[0] != JN_NONE && !inside(g, w->succ[0], i + 1)) || (w->succ[1] != JN_NONE && !inside(g, w->succ[1], i + 1));
            }
            if (q)
                continue;
            ra->with[v] = c;
            ra->weight[c] += ra->weight[v];
            p->in_slot |= o->in_slot;
        }
    }
}

static int crossed(const uint32_t *calls, uint32_t start, uint32_t end)
{
    /* a call at position c is crossed when start < c < end */
    return end > start + 1 && calls[end] != calls[start + 1];
}

static int pick(uint32_t mask) { return mask ? __builtin_ctz(mask) : -1; }

static int allocate(JGraph *g, JAlloc *al)
{
    RA ra;
    uint32_t i, j, c, p, nn = g->n.n, nact = 0, *act, nfree = 0, *freeslot, out = 0, soonest = JN_NONE;
    uint32_t gfree = JJ_GPR_CALLER | JJ_GPR_CALLEE, ffree = JJ_FPR_CALLER | JJ_FPR_CALLEE;
    int k, nin;

    memset(&ra, 0, sizeof(ra));
    ra.g = g;
    ra.al = al;
    ra.back[0] = ra.back[1] = JN_NONE;
    al->loc = jj_alloc(g->a, (nn + 1) * sizeof(JLoc));
    al->pos = jj_alloc(g->a, (nn + 1) * sizeof(uint32_t));
    al->block_pos = jj_alloc(g->a, (g->b.n + 1) * sizeof(uint32_t));
    ra.weight = jj_alloc(g->a, (nn + 1) * sizeof(uint32_t));
    ra.hint = jj_alloc(g->a, (nn + 1) * sizeof(uint32_t));
    ra.lastin = jj_alloc(g->a, (nn + 1) * sizeof(uint32_t));
    ra.with = jj_alloc(g->a, (nn + 1) * sizeof(uint32_t));
    ra.loop_first = jj_alloc(g->a, (g->loops.n + 1) * sizeof(uint32_t));
    ra.loop_last = jj_alloc(g->a, (g->loops.n + 1) * sizeof(uint32_t));
    act = jj_alloc_raw(g->a, (nn + 1) * sizeof(uint32_t));
    freeslot = jj_alloc_raw(g->a, (nn + 1) * sizeof(uint32_t));
    ra.bweight = jj_alloc(g->a, (g->b.n + 1) * sizeof(uint32_t));
    ra.seen = jj_alloc(g->a, (g->snaps.n + 1) * sizeof(uint32_t));
    if (g->a->oom)
        return 0;
    /* positions; every node has an even one, and the odd one behind it is "after it" */
    for (i = 0, p = 2; i < g->order.n; i++) {
        uint32_t b = g->order.v[i], bp = p;

        al->block_pos[b] = p;
        if (!g->b.v[b].cold)
            for (ra.bweight[b] = 1, j = g->b.v[b].depth; j > 0 && ra.bweight[b] < 100000; j--)
                ra.bweight[b] *= 8;
        for (c = g->b.v[b].first; c != JN_NONE; c = jj_at(g, c)->next, p += 2) {
            JLoc *l = &al->loc[c];

            al->pos[c] = p;
            l->start = l->end = jj_at(g, c)->op == J_PHI ? bp : p;
            l->reg = JJ_NOREG;
            l->slot = -1;
            ra.hint[c] = JN_NONE;
        }
    }
    ra.npos = p + 2;
    ra.ccalls = jj_alloc(g->a, (ra.npos + 2) * sizeof(uint32_t));
    ra.jcalls = jj_alloc(g->a, (ra.npos + 2) * sizeof(uint32_t));
    if (g->a->oom)
        return 0;
    for (i = 0; i < g->loops.n; i++)
        if (g->loops.v[i].latch != JN_NONE) {
            ra.loop_first[i] = al->block_pos[g->loops.v[i].header];
            ra.loop_last[i] = al->pos[g->b.v[g->loops.v[i].latch].last] + 1;
        }
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            int f = jj_ops[jj_at(g, c)->op].flags;

            /* noted one position further, so that calls[x] counts those before x */
            if (f & (OF_CALL | OF_JCALL))
                ra.ccalls[al->pos[c] + 1]++;
            if (f & OF_JCALL)
                ra.jcalls[al->pos[c] + 1]++;
        }
    for (p = 1; p < ra.npos + 2; p++) {
        ra.ccalls[p] += ra.ccalls[p - 1];
        ra.jcalls[p] += ra.jcalls[p - 1];
    }
    /* uses */
    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i], ns = 0;

        for (c = g->b.v[b].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c);
            uint32_t *in = jj_inputs(g, n);
            int f = jj_ops[n->op].flags, late = late_inputs(g, n, 0);

            p = al->pos[c];
            nin = jj_ninputs(n);
            if (n->op == J_PHI) {
                for (k = 0; k < nin; k++) {
                    uint32_t pb = g->pool.v[g->b.v[b].preds + (uint32_t)k];

                    use(&ra, in[k], al->pos[g->b.v[pb].last], pb);
                    ra.hint[in[k]] = c;
                    if (ra.hint[c] == JN_NONE)
                        ra.hint[c] = in[k];
                }
                continue;
            }
            for (k = 0; k < nin; k++) {
                int l = late_inputs(g, n, k);

                if (f & (OF_CALL | OF_JCALL))
                    l = jj_counted(jj_at(g, in[k]));
                use(&ra, in[k], p + (uint32_t)l, b);
            }
            if (!(f & OF_POOL) && nin > 0 && ra.hint[c] == JN_NONE && !late)
                ra.hint[c] = in[0];
            if (n->op == J_LSEL && n->aux == JJ_SEL_FUSED) {
                /* the comparison is made here; a value may have been loaded in between */
                use(&ra, jj_at(g, n->in[0])->in[0], p, b);
                use(&ra, jj_at(g, n->in[0])->in[1], p, b);
            }
            if (n->op == J_LSEL)
                ra.hint[c] = n->in[2];
            if (n->snap != JN_NONE)
                act[ns++] = c;
            if (f & OF_COLD)
                al->any_cold = 1;
            if (jj_windowed(n) || n->op == J_CALL_JIT || n->op == J_CALL_N || n->op == J_CALL_F) {
                uint32_t w = n->in[1] - 2 + (n->op == J_CALL_N || n->op == J_CALL_F ? ((uint32_t)g->lay->frame_size + 7) / 8 : 0);

                if (n->op == J_CALL_D && w < JJ_PAD_ARGS)
                    w = JJ_PAD_ARGS;
#if QJS_EMBED
                if ((n->op == J_CALL_N && (n->aux & 0xff) == NK_FAST) || n->op == J_CALL_F)
                    w = n->in[1] - 2 + g->in->fasts[n->aux >> 16].room;
#endif
                if (w > out)
                    out = w;
            }
        }
        for (ra.named = 1; ns-- > 0;) {
            JNode *n = jj_at(g, act[ns]);

            /* for a debugger, all calls keep the variables in memory */
            ra.keep = g->reason[act[ns]] == JX_CATCH || (g->in != NULL && g->in->debug && (jj_ops[n->op].flags & (OF_SITE | OF_JCALL)));
            if (jj_undoable(g, n) && !ra.keep) {
                ra.back[0] = n->in[0];
                ra.back[1] = n->in[1];
            }
            use_snap(&ra, n->snap, al->pos[act[ns]] + 1, b, ((jj_ops[n->op].flags & OF_CHECK) && !(n->flags & NF_KNOWN)) || ra.keep);
            ra.back[0] = ra.back[1] = JN_NONE;
        }
        ra.keep = ra.named = 0;
    }
    /* a value lives as long as the registers loaded from it */
    for (i = g->order.n; i-- > 0;)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next)
            if (jj_at(g, c)->op == J_RELOAD) {
                if (al->loc[jj_at(g, c)->in[0]].end < al->loc[c].end)
                    al->loc[jj_at(g, c)->in[0]].end = al->loc[c].end;
                ra.lastin[jj_at(g, c)->in[0]] = JN_NONE;
            }
    share_places(&ra);
    al->out_words = out;
    al->nslots = 2;                         /* the function object and `this` */
    /* places */
    for (i = 0; i < g->order.n; i++)
        for (c = g->b.v[g->order.v[i]].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c);
            JLoc *l = &al->loc[c];
            int fp = JJ_IS_FP(n->rep) || n->rep == R_VEC, cc, jc, r = -1, need_slot;
            uint32_t *fr = fp ? &ffree : &gfree, caller = fp ? JJ_FPR_CALLER : JJ_GPR_CALLER, callee = fp ? JJ_FPR_CALLEE : JJ_GPR_CALLEE;
            /* a call keeps only the lower half of a vector */
            uint32_t across = n->rep == R_VEC ? 0 : callee;

            if (n->rep == R_NONE || jj_is_const(n) || n->op == J_VOBJ || l->end <= l->start || ra.with[c] != 0)
                continue;
            /* nothing ends before `soonest`, so the values in use are looked through only from there on */
            if (l->start >= soonest) {
                soonest = JN_NONE;
                j = 0;
            } else {
                j = nact;
            }
            while (j < nact) {
                JLoc *o = &al->loc[act[j]];

                if (o->end > l->start) {
                    if (o->end < soonest)
                        soonest = o->end;
                    j++;
                    continue;
                }
                if (o->reg != JJ_NOREG)
                    *(o->fp ? &ffree : &gfree) |= 1u << o->reg;
                if (o->slot >= 2)
                    freeslot[nfree++] = (uint32_t)o->slot;
                act[j] = act[--nact];
            }
            l->fp = (uint8_t)fp;
            cc = crossed(ra.ccalls, l->start, l->end);
            jc = crossed(ra.jcalls, l->start, l->end);
            if (!jc) {
                uint32_t avail = *fr & (cc ? across : caller | callee), h;

                for (h = ra.hint[c], j = 0; h != JN_NONE && j < 2; h = ra.hint[h], j++) {
                    if (ra.with[h] != 0)
                        h = ra.with[h];
                    if (al->loc[h].reg != JJ_NOREG && al->loc[h].fp == fp && !jj_is_const(jj_at(g, h)) && al->pos[h] != 0 &&
                        (avail >> al->loc[h].reg & 1)) {
                        r = al->loc[h].reg;
                        break;
                    }
                }
                if (r < 0)
                    r = pick(avail & caller);
                if (r < 0)
                    r = pick(avail & callee);
                if (r < 0) {
                    /* take the register of the value that gains least from it */
                    uint32_t best = JN_NONE, bi = 0;
                    double bw = (double)ra.weight[c] / (l->end - l->start);

                    for (j = 0; j < nact; j++) {
                        JLoc *o = &al->loc[act[j]];
                        double w;

                        if (o->reg == JJ_NOREG || o->fp != fp || (cc && !(across >> o->reg & 1)))
                            continue;
                        w = (double)ra.weight[act[j]] / (o->end - o->start);
                        if (w < bw) {
                            bw = w;
                            best = act[j];
                            bi = j;
                        }
                    }
                    if (best != JN_NONE) {
                        JLoc *o = &al->loc[best];

                        r = o->reg;
                        o->reg = JJ_NOREG;
                        if (jj_at(g, best)->op == J_RELOAD && al->loc[jj_at(g, best)->in[0]].slot != -1) {
                            o->slot = al->loc[jj_at(g, best)->in[0]].slot;
                            act[bi] = act[--nact];
                        } else if (o->slot == -1) {
                            /* a slot nobody had during the whole life of that value: a new one */
                            o->slot = (int32_t)al->nslots++;
                            o->slot_live = 1;
                        }
                    }
                }
            }
            if (n->op == J_RELOAD && r < 0 && al->loc[n->in[0]].slot != -1) {
                /* no register to spare: its uses read the place of the value, which lives as long */
                l->slot = al->loc[n->in[0]].slot;
                continue;
            }
            need_slot = r < 0 || (cc && jj_counted(n) && n->op != J_RELOAD) || l->in_slot;     /* what a reload copies is in memory */
            if (r >= 0) {
                l->reg = (uint8_t)r;
                *fr &= ~(1u << r);
            }
            if (n->op == J_PARAM) {
                l->slot = JJ_ARG_SLOT(n->aux);
            } else if (n->op == J_CALLEE) {
                l->slot = JJ_SLOT_CALLEE;
            } else if (n->op == J_THIS) {
                l->slot = JJ_SLOT_THIS;
            } else if (need_slot) {
                l->slot = nfree > 0 ? (int32_t)freeslot[--nfree] : (int32_t)al->nslots++;
                l->slot_live = 1;
            }
            act[nact++] = c;
            if (l->end < soonest)
                soonest = l->end;
            if (!jj_push(g->a, &al->live, c))
                return 0;
        }
    for (c = 1; c < nn; c++)
        if (ra.with[c] != 0) {
            const JLoc *o = &al->loc[ra.with[c]];
            JLoc *l = &al->loc[c];

            l->reg = o->reg;
            l->fp = o->fp;
            l->slot = o->slot;
            l->slot_live = o->slot_live;
        }
    return !g->a->oom && al->nslots < JJ_MAX_SLOTS;
}

/* ---- registers for values in memory ---- */

typedef struct Split {
    uint32_t epoch, node, first, first_prev;    /* since the last call: the register, or the first use while there is only one */
    int first_k;
    uint32_t block;                             /* of the first use */
    uint32_t loop, lnode;                       /* the loop a register was loaded for, plus one */
} Split;

static uint32_t new_reload(JGraph *g, uint32_t v)
{
    JNode n;

    memset(&n, 0, sizeof(n));
    n.op = J_RELOAD;
    n.rep = jj_at(g, v)->rep;
    n.type = jj_at(g, v)->type;
    n.in[0] = v;
    n.in[1] = n.in[2] = n.next = n.snap = JN_NONE;
#if QJS_WASM
    if (g->wasm)                            /* it has no exits, and so no reasons for them */
        return g->n.n >= g->max_nodes || !jj_push(g->a, &g->n, n) ? JN_NONE : g->n.n - 1;
#endif
    if (g->n.n >= JJ_MAX_NODES || !jj_push(g->a, &g->n, n))
        return JN_NONE;
    g->reason[g->n.n - 1] = 0;
    g->blame[g->n.n - 1] = 0;
    return g->n.n - 1;
}

static void put_behind(JGraph *g, uint32_t b, uint32_t prev, uint32_t n)
{
    jj_at(g, n)->block = (uint16_t)b;
    if (prev == JN_NONE) {
        jj_at(g, n)->next = g->b.v[b].first;
        g->b.v[b].first = n;
    } else {
        jj_at(g, n)->next = jj_at(g, prev)->next;
        jj_at(g, prev)->next = n;
    }
}

static int inside(JGraph *g, uint32_t b, uint32_t loop)
{
    uint32_t l;

    for (l = g->b.v[b].loop; l != 0; l = g->loops.v[l - 1].parent)
        if (l == loop)
            return 1;
    return 0;
}

/*
 * The first allocation left some values in memory, most of them because they live across a call. Between two calls, and in a loop without
 * one, such a value can have a register all the same: it is loaded where it is first needed, and the uses that follow take the copy. Only
 * a value that is used twice gains from that; in a loop the load goes in front of it.
 */
static int split(JGraph *g, const JAlloc *al)
{
    uint32_t nn = g->n.n, i, epoch = 0, made = 0;
    Split *sp = NULL;
    uint32_t *ends, *up;                        /* the stretch each block ends in, plus one; the one a stretch goes on from, or 0 */

    for (i = 0; i < al->live.n; i++) {
        const JLoc *o = &al->loc[al->live.v[i]];

        if (o->reg == JJ_NOREG && o->slot != -1)
            break;
    }
    if (i == al->live.n)
        return 0;
    sp = jj_alloc(g->a, (nn + 1) * sizeof(*sp));
    ends = jj_alloc(g->a, (g->b.n + 1) * sizeof(uint32_t));
    up = jj_alloc(g->a, (g->b.n + nn + 2) * sizeof(uint32_t));
    if (sp == NULL || ends == NULL || up == NULL)
        return 0;
    for (i = 0; i < g->order.n; i++) {
        uint32_t b = g->order.v[i], c, prev = JN_NONE, next, quiet = 0, l;

        if (g->b.v[b].cold)
            continue;
        epoch++;
        /* a block with one way into it goes on with what was loaded there, unless it is in another loop */
        if (g->b.v[b].npreds == 1 && g->b.v[g->pool.v[g->b.v[b].preds]].loop == g->b.v[b].loop)
            up[epoch] = ends[g->pool.v[g->b.v[b].preds]];
        /* the outermost loop around the block that makes no call */
        for (l = g->b.v[b].loop; l != 0 && !g->loops.v[l - 1].has_call; l = g->loops.v[l - 1].parent)
            if (g->loops.v[l - 1].latch != JN_NONE)
                quiet = l;
        for (c = g->b.v[b].first; c != JN_NONE; prev = c, c = next) {
            JNode *n = jj_at(g, c);
            int k, nin = jj_ninputs(n), isphi = n->op == J_PHI;

            next = n->next;
            for (k = 0; k < nin && !isphi; k++) {
                uint32_t v = jj_inputs(g, jj_at(g, c))[k], r = JN_NONE;
                Split *s;

                if (v >= nn || jj_is_const(jj_at(g, v)) || jj_at(g, v)->op == J_VOBJ || jj_at(g, v)->op == J_RELOAD ||
                    al->loc[v].reg != JJ_NOREG || al->loc[v].slot == -1 || jj_at(g, v)->rep == R_NONE)
                    continue;
                s = &sp[v];
                if (quiet != 0 && !inside(g, jj_at(g, v)->block, quiet)) {
                    if (s->loop != quiet) {
                        uint32_t pre = g->loops.v[quiet - 1].preheader, p = JN_NONE, q;

                        r = new_reload(g, v);
                        if (r == JN_NONE)
                            return made != 0;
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
                {
                    uint32_t e = epoch, d;

                    for (d = 0; d < 6 && s->epoch != e && up[e] != 0; d++)
                        e = up[e];
                    if (s->epoch == e)
                        goto same;
                }
                s->epoch = epoch;
                s->block = b;
                s->node = JN_NONE;
                s->first = c;
                s->first_prev = prev;
                s->first_k = k;
                continue;
            same:
                if (s->node == JN_NONE) {
                    if (s->first == c)
                        continue;           /* both operands of one node */
                    r = new_reload(g, v);
                    if (r == JN_NONE)
                        return made != 0;
                    /* the first use may be the call that ends the stretch before; then the copy starts behind it */
                    put_behind(g, s->block, s->first_prev, r);
                    jj_inputs(g, jj_at(g, s->first))[s->first_k] = r;
                    s->node = r;
                    made++;
                }
                jj_inputs(g, jj_at(g, c))[k] = s->node;
            }
            if (jj_ops[jj_at(g, c)->op].flags & (OF_CALL | OF_JCALL))
                epoch++;
        }
        ends[b] = epoch;
    }
    return made != 0;
}

#if QJS_WASM
#include "quickjs-wasm-ra.inc"
#endif

/* Only the code of WebAssembly functions knows how to keep a vector in memory. */
static int vectors_fit(JGraph *g, const JAlloc *al)
{
    uint32_t c;

    if (g->nvec != 0)
        for (c = 0; c < g->n.n; c++)
            if (jj_at(g, c)->rep == R_VEC && al->loc[c].end > al->loc[c].start && (al->loc[c].reg == JJ_NOREG || al->loc[c].slot_live))
                return 0;
    return 1;
}

int jj_regalloc(JGraph *g, JAlloc *al)
{
#if QJS_WASM
    if (g->wasm)
        return wa_allocate(g, al);
#endif
    if (!allocate(g, al))
        return 0;
    if (!split(g, al))
        return !g->a->oom && vectors_fit(g, al);
    memset(al, 0, sizeof(*al));
    return !g->a->oom && allocate(g, al) && vectors_fit(g, al);
}
#endif /* QJS_JIT */
