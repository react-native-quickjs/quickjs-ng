/*
 * WebAssembly: from its own nodes to machine code. Included by quickjs-jit-lower.c.
 *
 * The frame, downwards from the frame pointer: the instance, when calls may change its register; the function to be called, while the arguments
 * are moved; the slots; the locals of a function that keeps them in memory; the registers saved for the caller; the outgoing arguments.
 */
#include "quickjs-wasm.h"

#define WASM_SAVED_G(l) (JJ_GPR_CALLEE & (l)->used_g)
#define WASM_SAVED_F(l) (JJ_FPR_CALLEE & (l)->used_f)
#define WASM_BIG_FRAME  1024        /* a function that calls nothing and needs less than this does not look at the stack */

static int no_moves(L *l, uint32_t from, uint32_t to);
static void other_instance(L *l, int base, int32_t off);

static uint32_t trap_label(L *l, int kind)
{
    _Static_assert(JWTR_COUNT <= sizeof(l->wtrap) / sizeof(l->wtrap[0]), "a place for each kind of trap");
    if (l->wtrap[kind] == 0)
        l->wtrap[kind] = ja_label(&l->A) + 1;
    return l->wtrap[kind] - 1;
}

/* Right behind a call: where the exceptions go that it throws. */
static void pad_mark(L *l, uint32_t pad)
{
    if (pad == 0)
        return;
    if (l->wpads[pad].label == 0)
        l->wpads[pad].label = ja_label(&l->A) + 1;
    ja_wpad(&l->A, l->wpads[pad].label - 1);
}

static void wasm_saved(L *l, int restore)
{
    uint32_t g = WASM_SAVED_G(l), f = WASM_SAVED_F(l);
    int32_t at = (int32_t)(l->al->nslots + l->g->wlocals);
    int r;

    for (r = 0; r < 32; r++)
        if (g >> r & 1) {
            if (restore)
                ja_ld(&l->A, JSZ_64, r, JR_SLOT, slot_off(l, at++));
            else
                ja_st(&l->A, JSZ_64, r, JR_SLOT, slot_off(l, at++));
        }
    for (r = 0; r < 32; r++)
        if (f >> r & 1) {
            if (restore)
                ja_fld(&l->A, r, JR_SLOT, slot_off(l, at++));
            else
                ja_fst(&l->A, r, JR_SLOT, slot_off(l, at++));
        }
}

/* A function that calls nothing, has no loop and keeps nothing in memory needs no frame. */
static int wasm_bare(L *l)
{
    const JGraph *g = l->g;

    return g->loops.n == 0 && g->wcalls.n == 0 && g->wlocals == 0 && g->wargs == 0 && l->total == 0 && l->al->out_words == 0;
}

typedef struct QV { uint8_t kind; uint32_t arg; uint64_t c; } QV;       /* kind 1: the parameter `arg`, 2: a constant, 0: anything else */
typedef struct QWay { uint32_t n, phi[8]; QV v[8]; } QWay;

/* The value of a node on one way through the function. */
static QV quick_value(L *l, const QWay *w, uint32_t n, int depth)
{
    const JNode *x = jj_at(l->g, n);
    QV none = { 0 }, a, b;
    uint32_t i;

    if (jj_is_const(x)) {
        a.kind = JJ_IS_FP(x->rep) ? 0 : 2;
        a.arg = 0;
        a.c = const_bits(l, x);
        return a;
    }
    if (x->op == J_LPARAM) {
        a.kind = 1;
        a.arg = n;
        a.c = 0;
        return a;
    }
    if (x->op == J_PHI) {
        for (i = 0; i < w->n; i++)
            if (w->phi[i] == n)
                return w->v[i];
        return none;
    }
    if (depth == 4 || (x->op != J_IADDW && x->op != J_IOR && x->op != J_IXOR))
        return none;
    a = quick_value(l, w, x->in[0], depth + 1);
    b = quick_value(l, w, x->in[1], depth + 1);
    if (a.kind == 2 && a.c == 0)
        return b;
    if (b.kind == 2 && b.c == 0)
        return a;
    return none;
}

/*
 * Many calls of a function that calls itself end at once: with a parameter or a constant for a result, after one look at a parameter. That is
 * done before there is a frame.
 */
static void wasm_quick(L *l)
{
    JGraph *g = l->g;
    JAsm *A = &l->A;
    uint32_t b0 = g->order.v[0], c, k, to, from, skip, p;
    const JNode *t = jj_at(g, g->b.v[b0].last), *x;
    int s, i, cc = JCC_NE, wide = 0;
    int32_t with = 0;
    QV v = { 0 };
    static const uint8_t other[] = { [JCC_EQ] = JCC_NE, [JCC_NE] = JCC_EQ, [JCC_LT] = JCC_GE, [JCC_GE] = JCC_LT, [JCC_LE] = JCC_GT, [JCC_GT] = JCC_LE,
                                     [JCC_B] = JCC_AE, [JCC_AE] = JCC_B, [JCC_BE] = JCC_A, [JCC_A] = JCC_BE };

    if (!g->wcallsany || t->op != J_BRANCH || g->b.v[b0].npreds != 0)
        return;
    for (c = g->b.v[b0].first; c != g->b.v[b0].last; c = jj_at(g, c)->next) {
        x = jj_at(g, c);
        if (x->op != J_LPARAM && x->op != J_WPARG && x->op != J_WIL && x->op != J_WPOLL && x->op != J_RELOAD && x->op != J_NOP && !jj_is_const(x) &&
            !(jj_ops[x->op].flags & OF_PURE))
            return;
    }
    p = t->in[0];
    x = jj_at(g, p);
    if (x->op == J_ICMP || x->op == J_LCMP) {
        if ((x->flags & NF_BITS) || !is_i32c(l, x->in[1], &with))
            return;
        wide = x->op == J_LCMP;
        cc = (int)x->aux;
        p = x->in[0];
    }
    if (jj_at(g, p)->op != J_LPARAM || JJ_IS_FP(jj_at(g, p)->rep))
        return;
    for (s = 0; s < 2; s++) {
        QWay w = { 0 };

        from = b0;
        to = g->b.v[b0].succ[s];
        for (i = 0; i < 6; i++) {
            const JBlock *b = &g->b.v[to];
            QWay old = w;

            if (b->loop != 0)
                break;
            for (k = 0; k < b->npreds && g->pool.v[b->preds + k] != from; k++)
                ;
            for (c = b->first; c != b->last; c = jj_at(g, c)->next) {
                x = jj_at(g, c);
                if (x->op == J_PHI) {
                    if (w.n == 8 || k == b->npreds)
                        break;
                    w.phi[w.n] = c;
                    w.v[w.n++] = quick_value(l, &old, g->pool.v[x->in[0] + k], 0);
                } else if (x->op != J_NOP && x->op != J_RELOAD && !jj_is_const(x) && !(jj_ops[x->op].flags & OF_PURE)) {
                    break;
                }
            }
            if (c != b->last)
                break;
            x = jj_at(g, c);
            if (x->op == J_LRET) {
                if (x->in[0] != JN_NONE)
                    v = quick_value(l, &w, x->in[0], 0);
                if (x->in[0] == JN_NONE || v.kind != 0)
                    goto found;
                break;
            }
            if (x->op != J_JUMP)
                break;
            from = to;
            to = b->succ[0];
        }
    }
    return;
found:
    /* the other way is taken when the comparison has the other result */
    skip = ja_label(A);
    ja_cmpi(A, wide, arg_regs[jj_at(g, p)->aux], with);
    ja_jcc(A, s == 0 ? other[cc] : cc, skip);
    if (v.kind == 1 && JJ_IS_FP(jj_at(g, v.arg)->rep))
        ja_fmov(A, 0, (int)jj_at(g, v.arg)->aux);
    else if (v.kind == 1)
        ja_mov(A, JR_RET, arg_regs[jj_at(g, v.arg)->aux]);
    else if (v.kind == 2)
        ja_movi(A, JR_RET, v.c);
    ja_wret_bare(A, 8 * g->wargs);
    ja_bind(A, skip);
    /* the frame is made only for the other way */
    c = g->b.v[b0].last;
    jj_at(g, c)->op = J_JUMP;
    jj_at(g, c)->in[0] = JN_NONE;
    g->b.v[b0].succ[0] = g->b.v[b0].succ[1 - s];
    g->b.v[b0].succ[1] = JN_NONE;
}

/* Behind the prologue: test the stack, save registers, put the parameters in their places. */
static void wasm_entry(L *l)
{
    JGraph *g = l->g;
    JAsm *A = &l->A;
    PMove m[16];
    uint32_t c, n = 0;

    if (g->wcallsany || l->frame > WASM_BIG_FRAME) {
        ja_cmpm64(A, JR_SP, JR_CTX, offsetof(JWInstance, stack_limit));
        ja_jcc(A, JCC_B, trap_label(l, JWTR_STACK));
    }
    wasm_saved(l, 0);
    if (g->wleaves)
        ja_st(A, JSZ_64, JR_CTX, JR_FP, -8);
    for (c = g->b.v[g->order.v[0]].first; c != JN_NONE && jj_at(g, c)->op == J_LPARAM; c = jj_at(g, c)->next) {
        JLoc *o = &l->al->loc[c];

        if (o->end <= o->start)
            continue;
        if (n == 16) {
            lfail(l);
            return;
        }
        m[n].raw = 0;
        m[n].vec = (uint8_t)is_wide(l, c);
        m[n].sk = JJ_IS_FP(jj_at(g, c)->rep) ? PK_F : PK_G;
        m[n].s = m[n].sk == PK_F ? (int32_t)jj_at(g, c)->aux : arg_regs[jj_at(g, c)->aux];
        m[n].dk = o->reg != JJ_NOREG ? m[n].sk : PK_M;
        m[n].d = o->reg != JJ_NOREG ? o->reg : o->slot;
        n++;
    }
    parallel(l, m, n);
    for (c = g->b.v[g->order.v[0]].first; c != JN_NONE && jj_at(g, c)->op == J_LPARAM; c = jj_at(g, c)->next) {
        JLoc *o = &l->al->loc[c];

        if (o->reg == JJ_NOREG || !o->slot_live)
            continue;
        if (is_wide(l, c))
            wide_slot(l, 1, o->reg, o->slot);
        else if (o->fp)
            ja_fst(A, o->reg, JR_SLOT, slot_off(l, o->slot));
        else
            ja_st(A, JSZ_64, o->reg, JR_SLOT, slot_off(l, o->slot));
    }
}

/* What is jumped to seldom. The number of the trap goes on in the first scratch register. */
static void wasm_stubs(L *l)
{
    JAsm *A = &l->A;
    uint32_t i;

    for (i = 0; i < l->wpolls.n && !A->failed; i++) {
        const LWPoll *p = &l->wpolls.v[i];
        uint32_t skip = ja_label(A);

        ja_bind(A, p->in);
        if (p->tick >= 0) {
            ja_addm32(A, JR_CTX, offsetof(JWInstance, poll_loops), -JW_TICKS_COST);
            ja_jcc(A, JCC_GT, skip);
        }
        ja_call_mem(A, JR_CTX, offsetof(JWInstance, stub_poll));
        ja_bind(A, skip);
        if (p->tick >= 0)
            ja_movi(A, p->tick, p->turns);
        ja_jmp(A, l->wpolls.v[i].back);
    }
#if !JJ_X64
    /* a call and the comparison in one place are shorter; a function without a frame still needs what the call would overwrite */
    uint32_t far = l->wnears.n > 2 && !l->bare ? ja_label(A) + 1 : 0;
#endif
    for (i = 0; i < l->wnears.n && !A->failed; i++) {
        const LWNear *p = &l->wnears.v[i];

        ja_bind(A, p->in);
        if (p->shift != 0)
            ja_opi(A, JA_SHL, 1, JR_S0, p->reg, p->shift);
        ja_opi(A, JA_ADD, 1, JR_S0, p->shift != 0 ? JR_S0 : p->reg, (int32_t)p->end);
#if !JJ_X64
        if (far != 0) {
            ja_call_label(A, far - 1);
            ja_jmp(A, p->back);
            continue;
        }
#endif
        ja_cmpm64(A, JR_S0, JR_CTX, offsetof(JWInstance, mem_size));
        ja_jcc(A, JCC_BE, p->back);
        ja_jmp(A, trap_label(l, JWTR_MEMORY));
    }
#if !JJ_X64
    if (far != 0) {
        ja_bind(A, far - 1);
        ja_cmpm64(A, JR_S0, JR_CTX, offsetof(JWInstance, mem_size));
        ja_jcc(A, JCC_A, trap_label(l, JWTR_MEMORY));
        ja_ret_link(A);
    }
#endif
    for (i = 0; l->wpads != NULL && i <= l->g->wcalls.n; i++)
        if (l->wpads[i].label != 0) {
            /* only the frame pointer is right here */
            ja_bind(A, l->wpads[i].label - 1);
            ja_opi(A, JA_SUB, 1, JR_SP, JR_FP, (int32_t)l->frame);
            other_instance(l, JR_FP, -8);
            ja_jmp(A, l->blabel[l->wpads[i].to]);
        }
    for (i = 0; i < JWTR_COUNT; i++)
        if (l->wtrap[i] != 0) {
            ja_bind(A, l->wtrap[i] - 1);
            if (i == JWTR_STACK)
                ja_mov(A, JR_SP, JR_FP);        /* the frame there is no room for */
#if !JJ_X64
            if (l->bare && i != JWTR_UNREACHABLE)
                ja_mov(A, 9, 30);               /* the way back to the caller is nowhere else */
#endif
            /* A backtrace needs an address: of an `unreachable` the one its call left, else one here, which says only what function it is. A call
               for each place would make all code 1 to 5% longer. */
            ja_movi(A, JR_S0, i | (l->bare ? JWTR_BARE : 0));
            ja_ld(A, JSZ_64, JR_S1, JR_CTX, offsetof(JWInstance, stub_trap));
            if (i == JWTR_UNREACHABLE)
                ja_jmp_reg(A, JR_S1);
            else
                ja_call_reg(A, JR_S1);
        }
}

/* The code has its final place: write the tables of the jumps with many targets. */
static void wasm_tables(L *l)
{
    uint32_t i, k;

    for (i = 0; i < l->wtables.n; i++) {
        const LWTable *t = &l->wtables.v[i];
        uint32_t at = ja_moved(&l->A, t->at);

        for (k = 0; k < t->n; k++)
            ja_wtable_set(&l->A, at, k, l->A.pos.v[l->blabel[l->g->pool.v[t->first + k]]]);
    }
}

/* May the block be left out, so that whoever branches to it goes where it only jumps on to? A block that jumps here itself would look for its
   own values among those the target joins. */
static int wasm_skips(L *l, uint32_t b)
{
    JGraph *g = l->g;
    JBlock *k = &g->b.v[b];
    uint32_t to = k->succ[0], i;

    if (k->first != k->last || jj_at(g, k->last)->op != J_JUMP || to == b)
        return 0;
    if (jj_at(g, g->b.v[to].first)->op != J_PHI)
        return 1;
    if (k->npreds == 0)
        return 0;
    for (i = 0; i < k->npreds; i++)
        if (jj_at(g, g->b.v[g->pool.v[k->preds + i]].last)->op == J_JUMP)
            return 0;
    return no_moves(l, b, to);
}

/* A call that returns for this function. The arguments are in their registers, those on the stack at its lower end behind two free words. The
   frame goes: the arguments on the stack take the place of this function's own, with the return address and the caller's frame pointer in front.
   Then there is no trace of it. */
static void wasm_tail(L *l, const JWCallN *c)
{
    JAsm *A = &l->A;
    int32_t old = (int32_t)l->g->wargs, now = (int32_t)(c->nstack + 1) & ~1, by = 8 * (old - now), i;

    wasm_saved(l, 1);
    if (old != 0 || now != 0) {
        for (i = 0; i < 2; i++) {
            ja_ld(A, JSZ_64, JR_S0, JR_FP, 8 * i);
            ja_st(A, JSZ_64, JR_S0, JR_SP, 8 * i);
        }
        /* they move upwards: the last one first */
        for (i = (int32_t)c->nstack + 1; i >= 0; i--) {
            ja_ld(A, JSZ_64, JR_S0, JR_SP, 8 * i);
            ja_st(A, JSZ_64, JR_S0, JR_FP, by + 8 * i);
        }
    }
    if (by != 0)
        ja_opi(A, JA_ADD, 1, JR_SP, JR_FP, by);
    else
        ja_mov(A, JR_SP, JR_FP);
    ja_wpop(A);
    if (c->kind == JWC_DIRECT) {
        ja_wjump(A, (int)(JRL_SYMBOL + c->target));
    } else {
        ja_ld(A, JSZ_64, JR_S0, JR_S1, offsetof(JWFunc, code));
        ja_jmp_reg(A, JR_S0);
    }
}

/* Values that live on in registers a call loses: stored in front of it, and loaded behind it. */
static void wasm_around(L *l, uint32_t n, int behind)
{
    uint32_t i = l->al->around_at[n];
    const JAround *a;

    for (; i != 0; i = a->end ? 0 : i + 1) {
        a = &l->al->around.v[i - 1];
        if (!(behind ? a->load : a->store))
            continue;
        if (a->vec)
            wide_slot(l, !behind, a->reg, a->slot);
        else if (a->fp && behind)
            ja_fld(&l->A, a->reg, JR_SLOT, slot_off(l, a->slot));
        else if (a->fp)
            ja_fst(&l->A, a->reg, JR_SLOT, slot_off(l, a->slot));
        else if (behind)
            ja_ld(&l->A, JSZ_64, a->reg, JR_SLOT, slot_off(l, a->slot));
        else
            ja_st(&l->A, JSZ_64, a->reg, JR_SLOT, slot_off(l, a->slot));
    }
}

/* The memory may have got larger, or it is another one. */
static void near_again(L *l)
{
#if !JJ_X64
    ja_ld(&l->A, JSZ_64, JW_NEAR_REG, JR_CTX, offsetof(JWInstance, mem_near));
#else
    (void)l;
#endif
}
static void other_instance(L *l, int base, int32_t off)
{
    ja_ld(&l->A, JSZ_64, JR_CTX, base, off);
    near_again(l);
}

/*
 * The first comparison is only good for addresses that are not near the end of the memory, and is as short as one can be. The rest goes on
 * where the traps are, with the comparison that counts.
 */
static int near_check(L *l, const JNode *x)
{
    JAsm *A = &l->A;
    LWNear p;
    uint32_t more = x->aux > JW_NEAR ? (x->aux - JW_NEAR + 4095) & ~4095u : 0;

    if (JJ_X64 ? more != 0 : more > 0xfff000)
        return 0;
    if (jj_at(l->g, x->in[0])->rep != R_I32 && jj_at(l->g, x->in[0])->rep != R_BOOL)
        return 0;
    p.end = x->aux;
    p.shift = x->type;
    p.reg = gp(l, x->in[0], JR_S0);
    p.in = ja_label(A);
    p.back = ja_label(A);
#if JJ_X64
    ja_cmpm32(A, p.reg, JR_CTX, offsetof(JWInstance, mem_near));
#else
    if (more != 0) {
        if (p.reg == JR_S0) {
            ja_mov(A, JR_S1, JR_S0);
            p.reg = JR_S1;
        }
        ja_opi(A, JA_ADD, 1, JR_S0, p.reg, (int32_t)more);
        ja_cmp(A, 1, JR_S0, JW_NEAR_REG);
    } else if (p.shift != 0) {
        ja_cmp_shl(A, JW_NEAR_REG, p.reg, p.shift);
        ja_jcc(A, JCC_BE, p.in);
        ja_bind(A, p.back);
        return jj_push(l->g->a, &l->wnears, p);
    } else {
        ja_cmp(A, 1, p.reg, JW_NEAR_REG);
    }
#endif
    ja_jcc(A, JCC_AE, p.in);
    ja_bind(A, p.back);
    return jj_push(l->g->a, &l->wnears, p);
}

static void wasm_call(L *l, uint32_t n)
{
    JGraph *g = l->g;
    JNode *x = jj_at(g, n);
    JAsm *A = &l->A;
    const JWCallN *c = &g->wcalls.v[x->aux];
    uint32_t *in = jj_inputs(g, x), cnt = x->in[1], i, k = 0, ng = 0, nf = 0, ns = 0, callee = JN_NONE;
    PMove m[20];
    int kept = 0, tail = x->op == J_WTAIL;

    memset(m, 0, sizeof(m));
    ns = tail ? 2 : 0;
    i = 0;
    if (c->kind == JWC_REF || c->kind == JWC_LOCAL)
        callee = in[i++];
    if (c->kind == JWC_HELPER) {
        m[k].sk = m[k].dk = PK_G;
        m[k].s = JR_CTX;
        m[k++].d = arg_regs[ng++];
    }
    for (; i < cnt; i++) {
        int fp = JJ_IS_FP(jj_at(g, in[i])->rep);

        if (fp ? nf == 8 : ng == JJ_NARG_REGS) {
            if (is_wide(l, in[i])) {
                ja_wmem(A, 1, JWM_V128, fpr(l, in[i], JF_S0), JR_SP, -1, 8 * (int32_t)ns);
                ns += 2;
            } else if (fp)
                ja_fst(A, fpr(l, in[i], JF_S0), JR_SP, 8 * (int32_t)ns++);
            else
                ja_st(A, JSZ_64, gp(l, in[i], JR_S0), JR_SP, 8 * (int32_t)ns++);
            continue;
        }
        src_of(l, in[i], &m[k]);
        m[k].dk = fp ? PK_F : PK_G;
        m[k++].d = fp ? (int32_t)nf++ : arg_regs[ng++];
    }
    if (callee != JN_NONE && !jj_is_const(jj_at(g, callee)) && l->al->loc[callee].reg != JJ_NOREG)
        for (i = 0; i < k && !kept; i++)
            if (m[i].dk == PK_G && m[i].d == l->al->loc[callee].reg) {
                /* an argument goes where it is */
                ja_st(A, JSZ_64, l->al->loc[callee].reg, JR_FP, -16);
                kept = 1;
            }
    if (c->kind == JWC_TRY)
        return;
    parallel(l, m, k);
    if (tail) {
        /* the callee is of this instance, so the context register stays */
        if (c->kind == JWC_SLOT)
            ja_opi(A, JA_ADD, 1, JR_S1, JR_CTX, (int32_t)jw_off_func(c->target));
        else if (kept)
            ja_ld(A, JSZ_64, JR_S1, JR_FP, -16);
        else if (callee != JN_NONE)
            ja_mov(A, JR_S1, gp(l, callee, JR_S1));
        wasm_tail(l, c);
        return;
    }
    switch (c->kind) {
    case JWC_DIRECT:
        ja_call_helper(A, (int)(JRL_SYMBOL + c->target));
        pad_mark(l, c->pad);
        break;
    case JWC_HELPER:
        ja_call_mem(A, JR_CTX, (int32_t)(offsetof(JWInstance, helper) + 8 * c->target));
        pad_mark(l, c->pad);
        if (c->target == JWH_MEM_GROW)
            near_again(l);
        break;
    default:
        if (callee == JN_NONE)
            ja_opi(A, JA_ADD, 1, JR_S1, JR_CTX, (int32_t)jw_off_func(c->target));
        else if (kept)
            ja_ld(A, JSZ_64, JR_S1, JR_FP, -16);
        else
            ja_mov(A, JR_S1, gp(l, callee, JR_S1));
        /* the callee finds itself in S1 */
        if (c->kind == JWC_IMPORT || c->kind == JWC_REF)
            other_instance(l, JR_S1, offsetof(JWFunc, inst));
        ja_call_mem(A, JR_S1, offsetof(JWFunc, code));
        pad_mark(l, c->pad);
        if (c->kind == JWC_IMPORT || c->kind == JWC_REF)
            other_instance(l, JR_FP, -8);
        break;
    }
    if (c->nstack != 0)
        ja_opi(A, JA_SUB, 1, JR_SP, JR_SP, 8 * (int32_t)((c->nstack + 1) & ~1u));     /* the callee took them off */
    if (JJ_IS_FP(x->rep)) {
        fput(l, n, 0);
    } else if (x->rep != R_NONE) {
        if (c->kind == JWC_HELPER && x->rep == R_I32)
            ja_mov32(A, JR_RET, JR_RET);        /* C leaves anything in the upper half */
        gput(l, n, JR_RET);
    }
}

static void wasm_mem(L *l, uint32_t n)
{
    JNode *x = jj_at(l->g, n);
    JAsm *A = &l->A;
    int st = x->op == J_WST, kind = x->type & 0xff, fp = kind >= JWM_F32, a, b = -1, v = -1;

    A->scale = JWM_SCALE(x->type);
#if !JJ_X64
    A->cross = st && (x->type & JWM_CROSS);
#endif
    uint32_t idx = x->in[1 + st];

    if (st && !fp && jj_is_const(jj_at(l->g, x->in[1]))) {
        int64_t c = (int64_t)const_bits(l, jj_at(l->g, x->in[1]));

        if (kind != JWM_64)
            c = (int32_t)c;
        if (ja_wsti_fits(c)) {
            a = gp(l, x->in[0], JR_S0);
            if (idx != JN_NONE)
                b = gp(l, idx, JR_S1);
            ja_wsti(A, kind, (int32_t)c, a, b, (int32_t)x->aux);
            return;
        }
    }
    /* a constant is made in S0 on its way to a floating-point register: before the address */
    if (st && fp)
        v = fpr(l, x->in[1], JF_S0);
    a = gp(l, x->in[0], JR_S0);
    if (idx != JN_NONE)
        b = gp(l, idx, a == JR_S0 ? JR_S1 : JR_S0);
    if (st && !fp) {
        const JLoc *o = &l->al->loc[x->in[1]];

        if (b == JR_S1 && (jj_is_const(jj_at(l->g, x->in[1])) || o->reg == JJ_NOREG)) {
            if (A->scale != 0)
                ja_opi(A, JA_SHL, 1, JR_S1, JR_S1, A->scale);
            ja_op(A, JA_ADD, 1, JR_S0, JR_S0, JR_S1);
            b = -1;
        }
        v = gp(l, x->in[1], JR_S1);
    }
    if (st) {
        ja_wmem(A, 1, kind, v, a, b, (int32_t)x->aux);
    } else if (fp) {
        v = fdst(l, n, JF_S0);
        ja_wmem(A, 0, kind, v, a, b, (int32_t)x->aux);
        fput(l, n, v);
    } else {
        v = gdst(l, n, JR_S0);
        ja_wmem(A, 0, kind, v, a, b, (int32_t)x->aux);
        gput(l, n, v);
    }
}

/* One value at a register and an offset: the instance, the frame. */
static void wasm_at(L *l, uint32_t n, int st, int base, int32_t off)
{
    JNode *x = jj_at(l->g, n);
    int kind = x->type & 0xff, fp = kind >= JWM_F32, v;

    if (st) {
        ja_wmem(&l->A, 1, kind, fp ? fpr(l, x->in[0], JF_S0) : gp(l, x->in[0], JR_S0), base, -1, off);
    } else if (fp) {
        v = fdst(l, n, JF_S0);
        ja_wmem(&l->A, 0, kind, v, base, -1, off);
        fput(l, n, v);
    } else {
        v = gdst(l, n, JR_S0);
        ja_wmem(&l->A, 0, kind, v, base, -1, off);
        gput(l, n, v);
    }
}

#if QJS_WASM_GC
/* Compare the type of a reference with another one: afterwards "equal" says that it is of it. Goes to `null` or `no` when that is known before. */
static void wasm_isa(L *l, const JNode *x, uint32_t null, uint32_t no)
{
    JAsm *A = &l->A;
    int a = gp(l, x->in[0], JR_S0);

    if (!(x->aux & JW_ISA_NONNULL)) {
        ja_cmpi(A, 1, a, 0);
        ja_jcc(A, JCC_EQ, null);
    }
    if ((x->aux & JW_ISA_KIND) && x->type == JWT_I31REF) {
        ja_opi(A, JA_SHR, 1, JR_S1, a, 48);
        ja_cmpi(A, 0, JR_S1, (int32_t)(JW_I31 >> 48));
        return;
    }
    if (!(x->aux & JW_ISA_OBJECT)) {
        ja_opi(A, JA_SHR, 1, JR_S1, a, 48);
        ja_cmpi(A, 0, JR_S1, 0);
        ja_jcc(A, JCC_NE, no);
    }
    ja_ld(A, JSZ_64, JR_S1, a, JW_OBJ_TYPE);
    if (x->aux & JW_ISA_KIND) {
        ja_ld(A, JSZ_8, JR_S1, JR_S1, offsetof(JWType, kind));
        ja_cmpi(A, 0, JR_S1, (int32_t)x->type);
    } else {
        ja_cmpm32(A, gp(l, x->in[1], JR_S0), JR_S1, (int32_t)(sizeof(JWType) + 4 * x->type));
    }
}
#endif

static void wasm_div(L *l, uint32_t n)
{
    JNode *x = jj_at(l->g, n), *y = jj_at(l->g, x->in[1]);
    uint32_t keep = (uint32_t)l->al->around.v[l->al->around_at[n] - 1].slot;
    int a, b, d, m1 = 1;

    a = gp(l, x->in[0], JR_S0);
    b = gp(l, x->in[1], JR_S1);
    d = gdst(l, n, JR_S0);
    if (y->op == J_CONST_I32)
        m1 = y->aux == 0xffffffffu;
    else if (y->op == J_CONST)
        m1 = l->g->consts.v[y->aux] == ~(uint64_t)0;
    ja_wdiv(&l->A, (int)x->aux, d, a, b, keep & ~(1u << d), m1);
    gput(l, n, d);
}

static void wasm_unary(L *l, uint32_t n)
{
    JNode *x = jj_at(l->g, n);
    JAsm *A = &l->A;
    int op = (int)x->aux, s = jj_at(l->g, x->in[0])->rep == R_F32, a, d;

    if (op <= JWU_SX16) {
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S0);
        ja_wbits(A, op, x->rep == R_PTR, d, a);
        gput(l, n, d);
    } else if (op <= JWU_SQRT) {
        a = fpr(l, x->in[0], JF_S1);
        d = fdst(l, n, JF_S1);
        ja_wf1(A, op, s, d, a);
        fput(l, n, d);
    } else if (op == JWU_FCVT) {
        a = fpr(l, x->in[0], JF_S0);
        d = fdst(l, n, JF_S0);
        ja_wcvt(A, s, d, a);
        fput(l, n, d);
    } else if (op == JWU_BITS && JJ_IS_FP(x->rep)) {
        a = gp(l, x->in[0], JR_S0);
        d = fdst(l, n, JF_S0);
        if (x->rep == R_F32)
            ja_wbitcast32(A, 1, d, a);
        else
            ja_g2f(A, d, a);
        fput(l, n, d);
    } else if (op == JWU_BITS) {
        a = fpr(l, x->in[0], JF_S0);
        d = gdst(l, n, JR_S0);
        if (x->rep == R_I32)
            ja_wbitcast32(A, 0, d, a);
        else
            ja_f2g(A, d, a);
        gput(l, n, d);
    } else if (op < JWU_I2F) {
        int sat = op >= JWU_SAT;

        a = fpr(l, x->in[0], JF_S0);
        d = gdst(l, n, JR_S1);
        ja_wf2i(A, op - (sat ? JWU_SAT : JWU_F2I), sat, s, d, a);
        gput(l, n, d);
    } else {
        a = gp(l, x->in[0], JR_S0);
        d = fdst(l, n, JF_S0);
        ja_wi2f(A, op - JWU_I2F, x->rep == R_F32, d, a);
        fput(l, n, d);
    }
}

static void wasm_binary(L *l, uint32_t n)
{
    JNode *x = jj_at(l->g, n);
    JAsm *A = &l->A;
    int op = (int)x->aux, a, b, d, w;

    if (op == JWB_ROTL || op == JWB_ROTR) {
        a = gp(l, x->in[0], JR_S0);
        b = gp(l, x->in[1], JR_S1);
        d = gdst(l, n, JR_S0);
        ja_wrot(A, op == JWB_ROTL, x->rep == R_PTR, d, a, b);
        gput(l, n, d);
        return;
    }
    a = fpr(l, x->in[0], JF_S0);
    b = fpr(l, x->in[1], JF_S1);
    d = fdst(l, n, JF_S0);
    if (op == JWB_COPYSIGN) {
        /* all bits stay as they are, also of a NaN */
        w = x->rep == R_F64;
        ja_f2g(A, JR_S0, a);
        ja_f2g(A, JR_S1, b);
        ja_opi(A, JA_SHL, w, JR_S0, JR_S0, 1);
        ja_opi(A, JA_SHR, w, JR_S0, JR_S0, 1);
        ja_opi(A, JA_SHR, w, JR_S1, JR_S1, w ? 63 : 31);
        ja_opi(A, JA_SHL, w, JR_S1, JR_S1, w ? 63 : 31);
        ja_op(A, JA_OR, w, JR_S0, JR_S0, JR_S1);
        ja_g2f(A, d, JR_S0);
    } else {
        ja_wf2(A, op, x->rep == R_F32, d, a, b);
    }
    fput(l, n, d);
}

/* The node, if it is one of those that differ from the code around this. */
static int emit_wasm(L *l, uint32_t n)
{
    JNode *x = jj_at(l->g, n);
    JAsm *A = &l->A;
    int a, b, wide;
    int32_t cv;
    uint64_t lo, hi;
    uint32_t to, ok;

    switch (x->op) {
    case J_FCMP:
        A->single = jj_at(l->g, x->in[0])->rep == R_F32;
        return 0;
    case J_LRET:
        if (x->in[0] != JN_NONE) {
            if (JJ_IS_FP(jj_at(l->g, x->in[0])->rep))
                ja_fmov(A, 0, fpr(l, x->in[0], 0));
            else
                ja_mov(A, JR_RET, gp(l, x->in[0], JR_RET));
        }
        if (l->bare) {
            ja_wret_bare(A, 0);
            break;
        }
        wasm_saved(l, 1);
        ja_wret(A, 8 * l->g->wargs);
        break;
    case J_WADDR:
        a = gdst(l, n, JR_S0);
        ja_opi(A, JA_ADD, 1, a, JR_CTX, (int32_t)x->aux);
        gput(l, n, a);
        break;
    case J_WIL: wasm_at(l, n, 0, JR_CTX, (int32_t)x->aux); break;
    case J_WIS: wasm_at(l, n, 1, JR_CTX, (int32_t)x->aux); break;
    case J_WPARG: wasm_at(l, n, 0, JR_FP, 16 + 8 * (int32_t)x->aux); break;
    case J_WLGET: case J_WLSET:
        wasm_at(l, n, x->op == J_WLSET, JR_SLOT, slot_off(l, (int32_t)(l->al->nslots + x->aux)) - ((x->type & 0xff) == JWM_V128 ? 8 : 0));
        break;
    case J_WLADDR: {
        int d = gdst(l, n, JR_S0);

        ja_opi(A, JA_ADD, 1, d, JR_SLOT, slot_off(l, (int32_t)(l->al->nslots + x->aux)));
        gput(l, n, d);
        break;
    }
    case J_WLD: case J_WST: wasm_mem(l, n); break;
    case J_WAT: {
        int op = x->type & 15, log = x->type >> 4, v = -1, v2 = -1, d;

        if (x->in[0] != JN_NONE)
            ja_mov(A, JR_S0, gp(l, x->in[0], JR_S0));
#if JJ_X64
        if (op == JWAT_CMPXCHG) {
            ja_mov(A, JR_S1, gp(l, x->in[2], JR_S1));
            ja_wkeep(A, 0, 0);
            ja_mov(A, 0, gp(l, x->in[1], 0));
            ja_wat(A, op, log, JR_S1, 0, JR_S1);
            ja_wkeep(A, 0, 1);
            d = gdst(l, n, JR_S1);
            ja_mov(A, d, JR_S1);
            gput(l, n, d);
            break;
        }
#endif
        if (x->in[1] != JN_NONE)
            v = gp(l, x->in[1], JR_S1);
#if !JJ_X64
        if (x->in[2] != JN_NONE)
            v2 = gp(l, x->in[2], JR_S3);        /* nothing comes in between that would change it */
#endif
        d = x->rep != R_NONE ? gdst(l, n, JR_S0) : JR_S0;
        ja_wat(A, op, log, d, v, v2);
        if (x->rep != R_NONE)
            gput(l, n, d);
        break;
    }
    case J_WLEA: {
        int d = gdst(l, n, JR_S0);

        a = gp(l, x->in[0], JR_S0);
        b = x->in[1] == JN_NONE ? -1 : gp(l, x->in[1], JR_S1);
        ja_wlea(A, x->type >> 4, d, b, a, x->type & 15, (int32_t)x->aux);
        gput(l, n, d);
        break;
    }
    case J_WFC:
        a = fdst(l, n, JF_S0);
        ja_movi(A, JR_S0, l->g->consts.v[x->aux]);
        ja_g2f(A, a, JR_S0);
        fput(l, n, a);
        break;
#if JJ_X64
    case J_WRM: {
        int idx = -1, v = -1;

        a = gp(l, x->in[0], JR_S0);
        if (x->in[2] != JN_NONE)
            idx = gp(l, x->in[2], a == JR_S0 ? JR_S1 : JR_S0);
        cv = 0;
        A->scale = JWM_SCALE(x->type);
        if (!is_i32c(l, x->in[1], &cv)) {
            if (l->al->loc[x->in[1]].reg == JJ_NOREG && idx == JR_S1) {
                if (A->scale != 0)
                    ja_opi(A, JA_SHL, 1, JR_S1, JR_S1, A->scale);
                ja_op(A, JA_ADD, 1, JR_S0, a, idx);
                a = JR_S0;
                idx = -1;
            }
            v = gp(l, x->in[1], JR_S1);
        }
        ja_wrm(A, x->type & 15, x->type >> 4 & 1, a, idx, (int32_t)x->aux, v, cv);
        break;
    }
    case J_WFM: {
        int d = fdst(l, n, JF_S0);

        ja_fmov(A, d, fpr(l, x->in[0], JF_S0));
        a = gp(l, x->in[1], JR_S0);
        A->scale = JWM_SCALE(x->type);
        ja_wfm(A, x->type & 15, x->rep == R_F32, d, a, x->in[2] == JN_NONE ? -1 : gp(l, x->in[2], JR_S1), (int32_t)x->aux);
        fput(l, n, d);
        break;
    }
    case J_WIM: {
        int d = l->al->loc[n].reg != JJ_NOREG ? l->al->loc[n].reg : JR_S0;

        a = gp(l, x->in[1], JR_S0);
        b = x->in[2] == JN_NONE ? -1 : gp(l, x->in[2], a == JR_S0 ? JR_S1 : JR_S0);
        A->scale = JWM_SCALE(x->type);
        if (d == JR_S0) {
            /* no register for the result: the number is read first, and the other operand has the one that is free then */
            ja_wmem(A, 0, x->type & 16 ? JWM_64 : JWM_32, JR_S0, a, b, (int32_t)x->aux);
            b = gp(l, x->in[0], JR_S1);
            if ((x->type & 15) == JA_SUB) {
                ja_opi(A, JA_XOR, 1, JR_S0, JR_S0, -1);         /* a - b = a + ~b + 1 */
                ja_op(A, JA_ADD, x->type >> 4 & 1, JR_S0, JR_S0, b);
                ja_opi(A, JA_ADD, x->type >> 4 & 1, JR_S0, JR_S0, 1);
            } else {
                ja_op(A, x->type & 15, x->type >> 4 & 1, JR_S0, JR_S0, b);
            }
        } else {
            ja_mov(A, d, gp(l, x->in[0], d));
            ja_wim(A, x->type & 15, x->type >> 4 & 1, d, a, b, (int32_t)x->aux);
        }
        gput(l, n, d);
        break;
    }
#endif
    case J_WBOUND:
        if (x->in[0] != JN_NONE && near_check(l, x))
            break;
        to = trap_label(l, JWTR_MEMORY);
        if (x->in[0] == JN_NONE)
            ja_movi(A, JR_S0, x->aux);
        else
            ja_opi(A, JA_ADD, 1, JR_S0, gp(l, x->in[0], JR_S0), (int32_t)x->aux);
        ja_cmpm64(A, JR_S0, JR_CTX, offsetof(JWInstance, mem_size));
        ja_jcc(A, JCC_A, to);
        break;
    case J_WTRAPIF:
        to = trap_label(l, (int)x->aux);
        a = gp(l, x->in[0], JR_S0);
        if (is_i32c(l, x->in[1], &cv))
            ja_cmpi(A, 0, a, cv);
        else if (jj_is_const(jj_at(l->g, x->in[1])))
            cmp_const(l, a, const_bits(l, jj_at(l->g, x->in[1])), K_NUMBER);
        else
            ja_cmp(A, x->type >> 4, a, gp(l, x->in[1], JR_S1));
        ja_jcc(A, x->type & 15, to);
        break;
#if QJS_WASM_GC
    case J_WISA: {
        uint32_t null = ja_label(A), no = ja_label(A), done = ja_label(A);

        wasm_isa(l, x, null, no);
        a = gdst(l, n, JR_S0);
        ja_setcc(A, JCC_EQ, a);
        if ((x->aux & JW_ISA_NONNULL) && ((x->aux & JW_ISA_OBJECT) || ((x->aux & JW_ISA_KIND) && x->type == JWT_I31REF))) {
            gput(l, n, a);
            break;
        }
        ja_jmp(A, done);
        if (x->aux & JW_ISA_NULL) {
            ja_bind(A, null);
            ja_movi(A, a, 1);
            ja_jmp(A, done);
        } else {
            ja_bind(A, null);
        }
        ja_bind(A, no);
        ja_movi(A, a, 0);
        ja_bind(A, done);
        gput(l, n, a);
        break;
    }
    case J_WCAST:
        to = trap_label(l, JWTR_CAST);
        ok = ja_label(A);
        wasm_isa(l, x, x->aux & JW_ISA_NULL ? ok : to, to);
        ja_jcc(A, JCC_NE, to);
        ja_bind(A, ok);
        break;
    case J_WINIT:
        a = gp(l, x->in[0], JR_S0);
        b = gp(l, x->in[1], JR_S1);
        ja_st(A, JSZ_64, b, a, (int32_t)x->aux);
        ok = ja_label(A);
        if (!(x->type & JW_ISA_NONNULL)) {
            ja_cmpi(A, 1, b, 0);
            ja_jcc(A, JCC_EQ, ok);
        }
        if (!(x->type & JW_ISA_OBJECT)) {
            ja_opi(A, JA_SHR, 1, JR_S0, b, 48);
            ja_cmpi(A, 0, JR_S0, 0);
            ja_jcc(A, JCC_NE, ok);
        }
        if (!l->lay->one_head) {
            ja_addm32(A, b, JW_OBJ_COUNT, 1);
        } else {
            /* js_rc_up: what the 16 bits have no room for goes into the units above them, as long as there are more */
            uint32_t full = ja_label(A);

#if JJ_X64
            ja_stepm16(A, b, JW_OBJ_COUNT, 0);
#else
            ja_addm16(A, b, JW_OBJ_COUNT, 1);
#endif
            ja_cmpmi16(A, b, JW_OBJ_COUNT, 0);
            ja_jcc(A, JCC_GE, ok);
            ja_ld(A, JSZ_16, JR_S0, b, JW_OBJ_COUNT + 2);
            ja_cmpi(A, 0, JR_S0, 0xffc0);
            ja_jcc(A, JCC_AE, full);
            ja_opi(A, JA_ADD, 0, JR_S0, JR_S0, 0x40);
            ja_st(A, JSZ_16, JR_S0, b, JW_OBJ_COUNT + 2);
            ja_bind(A, full);
            ja_movi(A, JR_S0, 0x4000);
            ja_st(A, JSZ_16, JR_S0, b, JW_OBJ_COUNT);
        }
        ja_bind(A, ok);
        break;
#endif
    case J_WDIVO:
        to = trap_label(l, JWTR_DIV_OVER);
        ok = ja_label(A);
        wide = x->type;
        if (!jj_is_const(jj_at(l->g, x->in[1]))) {
            ja_cmpi(A, wide, gp(l, x->in[1], JR_S1), -1);
            ja_jcc(A, JCC_NE, ok);
        }
        a = gp(l, x->in[0], JR_S0);
        if (wide) {
            ja_movi(A, JR_S1, (uint64_t)1 << 63);
            ja_cmp(A, 1, a, JR_S1);
        } else {
            ja_cmpi(A, 0, a, INT32_MIN);
        }
        ja_jcc(A, JCC_EQ, to);
        ja_bind(A, ok);
        break;
    case J_WCHKF:
        to = trap_label(l, JWTR_FLOAT);
        A->single = jj_at(l->g, x->in[0])->rep == R_F32;
        a = fpr(l, x->in[0], JF_S0);
        ja_wrange((int)x->aux, A->single, &lo, &hi);
        ja_movi(A, JR_S0, lo);
        ja_g2f(A, JF_S1, JR_S0);
        ja_fjcc(A, JCC_NGT, a, JF_S1, to);
        ja_movi(A, JR_S0, hi);
        ja_g2f(A, JF_S1, JR_S0);
        ja_fjcc(A, JCC_NLT, a, JF_S1, to);
        break;
    case J_WTRAP:
        if (x->aux != JWTR_UNREACHABLE) {
            ja_jmp(A, trap_label(l, (int)x->aux));
            break;
        }
#if !JJ_X64
        if (l->bare)
            ja_mov(A, 9, 30);
#endif
        ja_call_label(A, trap_label(l, JWTR_UNREACHABLE));
        break;
    case J_WDIV: wasm_div(l, n); break;
    case J_WUN: wasm_unary(l, n); break;
    case J_WBI: wasm_binary(l, n); break;
#if QJS_WASM_SIMD
    case J_WVC:
        a = fdst(l, n, JF_S0);
        ja_wvconst(A, a, l->g->consts.v[x->aux], l->g->consts.v[x->aux + 1]);
        fput(l, n, a);
        break;
    case J_WVOP: {
        int fp = JJ_IS_FP(x->rep), d = fp ? fdst(l, n, JF_S0) : gdst(l, n, JR_S0);

        a = JJ_IS_FP(jj_at(l->g, x->in[0])->rep) ? fpr(l, x->in[0], JF_S0) : gp(l, x->in[0], JR_S0);
        b = 0;
        if (x->in[1] != JN_NONE) {
            if (is_i32c(l, x->in[1], &cv) && jw_vsig[x->aux & 0xffff] == 's')
                b = ~cv;
            else
                b = JJ_IS_FP(jj_at(l->g, x->in[1])->rep) ? fpr(l, x->in[1], JF_S1) : gp(l, x->in[1], JR_S1);
        }
        ja_wvec(A, (int)(x->aux & 0xffff), (int)(x->aux >> 16), d, a, b);
        if (fp)
            fput(l, n, d);
        else
            gput(l, n, d);
        break;
    }
#endif
    case J_WPOLL: {
        LWPoll p;

        p.in = ja_label(A);
        p.back = ja_label(A);
        p.tick = -1;
        p.turns = 0;
        if (!jj_push(l->g->a, &l->wpolls, p))
            lfail(l);
        ja_addm32(A, JR_CTX, x->aux ? offsetof(JWInstance, poll_loops) : offsetof(JWInstance, poll), -1);
        ja_jcc(A, JCC_LE, p.in);
        ja_bind(A, p.back);
        break;
    }
    case J_WTICK: {
        LWPoll p;

        p.tick = gdst(l, n, JR_S0);
        p.turns = x->aux;
        ja_mov(A, p.tick, gp(l, x->in[0], p.tick));
        ja_opi(A, JA_SUB, 0, p.tick, p.tick, 1);
#if !JJ_X64
        ja_cmpi(A, 0, p.tick, 0);
#endif
        p.in = ja_label(A);
        p.back = ja_label(A);
        if (!jj_push(l->g->a, &l->wpolls, p))
            lfail(l);
        ja_jcc(A, JCC_EQ, p.in);
        ja_bind(A, p.back);
        gput(l, n, p.tick);
        break;
    }
    case J_WTAIL: wasm_call(l, n); break;
    case J_WCALL:
        wasm_around(l, n, 0);
        wasm_call(l, n);
        wasm_around(l, n, 1);
        break;
    case J_WTABLE: {
        LWTable t;
        uint32_t k, none = 0;

        b = gp(l, x->in[0], JR_S1);
        ja_wtable(A, b, &t.at);
        t.first = x->aux;
        t.n = x->type;
        for (k = 0; k < t.n; k++)
            ja_bytes(A, &none, 4);
        if (!jj_push(l->g->a, &l->wtables, t))
            lfail(l);
        break;
    }
    default:
        return 0;
    }
    return 1;
}
