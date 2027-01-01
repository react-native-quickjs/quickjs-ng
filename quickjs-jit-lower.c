/*
 * JIT for the register VM: from the graph to machine code, for both processors.
 *
 * One walk over the nodes emits the main path. Whatever is seldom taken goes behind it: stubs that call a helper and come back, stubs that
 * leave the code, and the blocks marked cold.
 *
 * The frame, downwards from the frame pointer: the code object, the number of the call being made, the slots, the save area for calls on
 * cold paths, the outgoing arguments. Slot i is at fp - 24 - 8 * i; the save area continues the slot numbers, one per register.
 */
#include <stdlib.h>

#include "quickjs-jit.h"

#if QJS_JIT
#include "quickjs-jit-asm.h"

#ifndef QJS_EMBED
#define QJS_EMBED 0
#endif

/* ---- labels ---- */

void ja_bytes(JAsm *A, const void *p, uint32_t n)
{
    if (A->len + n > A->cap) {
        A->failed = 1;
        return;
    }
    memcpy(A->buf + A->len, p, n);
    A->len += n;
}

uint32_t ja_label(JAsm *A)
{
    if (!jj_push(A->a, &A->pos, JN_NONE))
        A->failed = 1;
    return A->pos.n - 1;
}

/* A patch written over the bytes before a label must not reach behind it. */
static void pad(JAsm *A)
{
    if (A->len < A->guard && !A->failed)
        ja_nops(A, A->guard - A->len);
}

void ja_bind(JAsm *A, uint32_t label)
{
    pad(A);
    A->zat = 0;
    A->sat = 0;
    A->stop = JN_NONE;              /* a jump arrives here */
    if (!A->failed)
        A->pos.v[label] = A->len;
}

void ja_need_fix(JAsm *A, uint32_t at, uint32_t label, int kind)
{
    JAFix f;

    f.at = at;
    f.label = label;
    f.end = 0;
    f.kind = (uint8_t)kind;
    f.cmp = A->cmp1 != 0 && A->cmp1 == at - 2 ? (uint8_t)(A->cmp1 - A->cmp0) : 0;
    f.fill = 0;
    f.via = 0;
    if (!jj_push(A->a, &A->fix, f))
        A->failed = 1;
}

uint32_t ja_moved(const JAsm *A, uint32_t at)
{
    uint32_t lo = 0, hi = A->moves.n;

    if (A->movedix != NULL && at >> 6 < A->nmovedix) {
        for (lo = A->movedix[at >> 6]; lo < hi && A->moves.v[lo].at <= at; lo++)
            ;
        return lo == 0 ? at : at - A->moves.v[lo - 1].by;
    }
    while (lo < hi) {
        uint32_t m = (lo + hi) / 2;

        if (A->moves.v[m].at <= at)
            lo = m + 1;
        else
            hi = m;
    }
    return lo == 0 ? at : at - A->moves.v[lo - 1].by;
}

/* ---- state ---- */

typedef struct LExit { uint32_t snap, blame, label, prev, at, no; uint8_t reason; } LExit;     /* prev: the last one with this snapshot, plus one; at: where it was asked
                                                                                               for; no: its number, by where its stub is, or JN_NONE */

#define EXITS_SPARE 6
#define EXITS_REACH 118

typedef struct LCold {
    uint32_t node, in, back;
    uint32_t gsave, fsave;          /* registers to keep across the call */
    uint32_t site;                  /* JN_NONE: not an observable call */
    uint32_t exit;                  /* label to leave through, for a poll */
    int dst;                        /* register of the result, or -1 */
    uint32_t t, f;                  /* where to go on for a result that is true and one that is not, when a branch is all that wants it */
    uint32_t last;                  /* of a store: come here with the new value counted, when the old one may have had its last count */
    uint32_t less;                  /* and go on here when it only has to be counted down: an object that waits already for being looked at */
    int32_t off;                    /* where the old one is: from S1, by this or by the register `idx` */
    int8_t old, idx;
    uint8_t asked;                  /* of a missing element: the code in front looked, and there is none */
} LCold;

/* The way out of a sum that did not fit, which took the place of one of its operands: that one is put back first. */
typedef struct LBack { uint32_t node, in, exit; } LBack;

/* A nursery value to note before it is counted for its place: register `v` has it, or the first scratch register when -1. */
/* The word in front of the object in `o` is not that of an object of the shape without flags: it may have some. */
typedef struct LFlag { uint32_t in, back, exit; int o; const void *sh; } LFlag;

typedef struct LNote { uint32_t in, back, slow; int v; } LNote;

/* The value in register `v`, of one of the types `t`, is no object, or no int when it cannot be an object: its word, in the first scratch register. */
typedef struct LWordOf { uint32_t in, back; int v, t; } LWordOf;

enum { SNAP_REGS, SNAP_SAVED, SNAP_BT, SNAP_MODES };       /* values in registers; in the save area; only what a backtrace needs */

#if QJS_WASM
typedef struct LWNear { uint32_t in, back, end; int reg, shift; } LWNear;       /* an address above mem_near, in `reg`: is it plus `end` inside? */
typedef struct LWPoll { uint32_t in, back; int tick; uint32_t turns; } LWPoll;     /* tick: the register of a count, or -1 */
typedef struct LWTable { uint32_t at, first, n; } LWTable;     /* where the table is; its targets, blocks, in the pool */
#endif

typedef struct L {
    JGraph *g;
    JAlloc *al;
    JAsm A;
    const JJLayout *lay;
    uint32_t frame, total;          /* bytes; slots with the save area */
    uint32_t *blabel;
    uint32_t used_g, used_f;        /* registers values of a C function are in: it has to keep those its callers want back */
    uint32_t common, throw_label, overflow;
    JJ_VEC(LExit) exits;
    JJ_VEC(LCold) colds;
    JJ_VEC(LBack) backs;
    JJ_VEC(LNote) notes;
    JJ_VEC(LFlag) flagged;
    JJ_VEC(LWordOf) wordofs;
    uint32_t *memo[SNAP_MODES];     /* per snapshot: what encode_snap made of it, plus one */
    uint32_t *lastexit;             /* per snapshot: its last exit, plus one */
    JJ_VEC(JSJitSite) sites;
    JJ_VEC(uint32_t) maps;
    JJ_VEC(JSJitSnap) snaps;
    JJ_VEC(uint32_t) words;
    JJ_VEC(JSJitVObj) vobjs;
    JJ_VEC(uint64_t) consts;
    JJ_VEC(JSJitPatch) patches;
    JJ_VEC(JReloc) marks;           /* debug builds, and WebAssembly's notes */
    uint32_t pos;                   /* of the current node */
    uint32_t nchecks;               /* so far, for the stress mode */
    uint32_t *act, nact, actnext, actpos;   /* the values alive around the current node, and maybe some that no longer are */
    uint32_t soonest;               /* no value in `act` ends before */
    uint32_t regs_g, regs_f;        /* their registers */
    uint32_t live_g, live_f;        /* registers in use around the current node, its operands and result included */
    uint32_t skipto;                /* the branch that was made with the test before it: no code until there */
    uint32_t nplaced;               /* stubs of exits */
    struct { uint32_t label, no, at; } spare[EXITS_SPARE];      /* stubs that have no exit yet, */
    int nspare;                     /* the last ones of the group placed last */
    int small;                      /* the current block seldom runs */
    int few;                        /* its long sequences are shared routines */
    int some;                       /* its allocations and calls are */
    uint32_t nextlab;               /* the label of the block that comes next */
#if QJS_WASM
    int bare;                       /* it has no frame */
    uint32_t wtrap[24];             /* labels of the stubs for traps, plus one */
    struct { uint32_t label, to; } *wpads;      /* where exceptions come to, by the number of the block that catches: a label plus one, and the block for them */
    JJ_VEC(LWPoll) wpolls;
    JJ_VEC(LWNear) wnears;
    JJ_VEC(LWTable) wtables;
#endif
    uint32_t plain_obj;             /* the object a store was made into last in this block: known to be no prototype, and watched by nobody */
    uint32_t grown_at, grown;       /* the store of an element that has been made by the node that made room for it, and the label behind it */
} L;

static void lfail(L *l) { l->A.failed = 1; }

#define ALL_GPR (JJ_GPR_CALLER | JJ_GPR_CALLEE)
#define ALL_FPR (JJ_FPR_CALLER | JJ_FPR_CALLEE)

static uint32_t rank_of(uint32_t set, int r) { return (uint32_t)__builtin_popcount(set & ((1u << r) - 1)); }
static uint32_t save_g(L *l, int r) { return l->al->nslots + rank_of(ALL_GPR, r); }
static uint32_t save_f(L *l, int r) { return l->al->nslots + (uint32_t)__builtin_popcount(ALL_GPR) + rank_of(ALL_FPR, r); }

/* Offset of a slot, or of an argument's place, from the register slots are addressed by. */
static int32_t slot_off(L *l, int32_t slot)
{
    int32_t o = slot >= 0 ? -24 - 8 * slot : 16 + 8 * (-2 - slot);
    return JR_SLOT == JR_FP ? o : o + (int32_t)l->frame;
}

#if QJS_WASM_SIMD
/* A vector has two slots, the one it is named by and the next, which is below it. */
static int is_wide(L *l, uint32_t n) { return l->g->wasm && jj_at(l->g, n)->rep == R_VEC; }
static void wide_slot(L *l, int st, int r, int32_t slot) { ja_wmem(&l->A, st, JWM_V128, r, JR_SLOT, -1, slot_off(l, slot) - 8); }
#else
static int is_wide(L *l, uint32_t n) { (void)l; (void)n; return 0; }
static void wide_slot(L *l, int st, int r, int32_t slot) { (void)l; (void)st; (void)r; (void)slot; }
#endif

static uint64_t const_bits(L *l, const JNode *n)
{
    switch (n->op) {
    case J_CONST_I32: case J_CONST_BOOL: return n->aux;
    default: return l->g->consts.v[n->aux];
    }
}

uint32_t ja_link_slot(JAsm *A, uint64_t v, int kind)
{
    JLink k;
    uint32_t i;

    for (i = 0; i < A->links.n; i++)
        if (A->links.v[i].v == v && A->links.v[i].kind == (uint32_t)kind)
            return i;
    k.v = v;
    k.kind = (uint32_t)kind;
    if (!jj_push(A->a, &A->links, k)) {
        A->failed = 1;
        return 0;
    }
    return A->links.n - 1;
}
static uint32_t link_slot(L *l, uint64_t v, int kind) { return ja_link_slot(&l->A, v, kind); }

/* A constant into a register. `raw`: an operand for the engine itself, which is an address when it is not small, or a marked atom or number.
   In code for another process neither is known yet, and both come from the table its loader fills. */
/* What a constant is: a value, something a helper takes as it is, or a number as it is in a register */
enum { K_VALUE, K_RAW, K_NUMBER };
static int const_kind(const JNode *x) { return x->op == J_CONST_I32 || x->op == J_CONST_BOOL ? K_NUMBER : x->rep == R_PTR ? K_RAW : K_VALUE; }
/* A reference is an address in the lower 48 bits, which can be a small one */
static int is_ref_const(uint64_t v) { return v > 0xffff && v >> 48 < JJ_TAG_COUNTED_END; }

static void load_const(L *l, int d, uint64_t v, int kind)
{
    const int raw = kind == K_RAW;

#if QJS_WASM
    if (l->g->wasm) {
        ja_movi(&l->A, d, v);               /* any 64 bits: there are no marks */
        return;
    }
#endif
    if (raw && JJ_IS_ATOM(v)) {
        if (l->A.link)
            ja_ldlink(&l->A, d, link_slot(l, (uint32_t)v, JLK_ATOM));
        else
            ja_movi(&l->A, d, (uint32_t)v);
        return;
    }
    if (raw && JJ_IS_NUM(v)) {
        ja_movi(&l->A, d, v & ~((uint64_t)1 << 63));
        return;
    }
    /* numbers for helpers are marked as such, so what is left is an address, also where it is a small one, such as that of a shape or an object */
    if (l->A.link && (raw ? v > 0xffff : kind == K_VALUE && is_ref_const(v)))
        ja_ldlink(&l->A, d, link_slot(l, v, raw ? JLK_RAW : JLK_VALUE));
#if JJ_X64
    else if (!raw && !l->g->cabi && (v == JJ_EXCEPTION || v == JJ_UNDEFINED || v == JJ_FALSE || v == (uint64_t)JJ_TAG_COUNTED_END << 48))
        /* the context has them close by, which takes less room than writing them out */
        ja_ld(&l->A, JSZ_64, d, JR_CTX, v == JJ_EXCEPTION ? l->lay->off_ctx_exc : v == JJ_UNDEFINED ? l->lay->off_ctx_undef : v == JJ_FALSE ? l->lay->off_ctx_false : l->lay->off_ctx_counted);
#endif
    else
        ja_movi(&l->A, d, v);
}
static void load_addr(L *l, int d, const void *p) { load_const(l, d, (uint64_t)(uintptr_t)p, 1); }

static void cmp_const(L *l, int r, uint64_t v, int kind);
static void cmp_shape(L *l, int r, const void *sh);
#include "quickjs-jit-obj.h"

/* A general register holding `n`; `scratch` when it has none of its own. */
static int gp(L *l, uint32_t n, int scratch)
{
    JNode *x = jj_at(l->g, n);
    JLoc *o = &l->al->loc[n];

    if (jj_is_const(x)) {
        load_const(l, scratch, const_bits(l, x), const_kind(x));
        return scratch;
    }
    if (o->reg != JJ_NOREG && !o->fp)
        return o->reg;
    if (o->slot == -1 || o->fp) {
        lfail(l);
        return scratch;
    }
    if (l->A.sat == l->A.len && l->A.sat != 0 && l->A.sslot == o->slot)
        ja_mov(&l->A, scratch, (int)l->A.sr);           /* it was stored by the instruction before, which every way here has run */
    else
        ja_ld(&l->A, JSZ_64, scratch, JR_SLOT, slot_off(l, o->slot));
    return scratch;
}

/* The characters of a constant that is a string of its own, not a part of another one; NULL for anything else. */
static const uint8_t *flat_const(L *l, uint32_t n)
{
    JNode *x = jj_at(l->g, n);
    const uint8_t *s;
    uint16_t kind;

    if (x->op != J_CONST || x->rep == R_PTR || l->g->consts.v[x->aux] >> 48 != JJ_TAG_STRING)
        return NULL;
    s = (const uint8_t *)(uintptr_t)(l->g->consts.v[x->aux] & 0xffffffffffffull);
    memcpy(&kind, s + l->lay->off_str_kind, 2);
    return kind & l->lay->str_other ? NULL : s;
}

/* The register `v` of the double `n`, for a store into a typed array; else JF_S0 has it as that keeps it. */
static int stored(L *l, uint32_t n, int v)
{
    const JNode *x = jj_at(l->g, n);

    if (!QJS_EMBED || x->op == J_I32_TO_F64 || x->op == J_U32_TO_F64)
        return v;
    if (jj_is_const(x)) {
        uint64_t bits = const_bits(l, jj_at(l->g, n));

        if ((bits & ~((uint64_t)1 << 63)) <= 0x7ff0000000000000ull)
            return v;
    }
    return ja_fstored(&l->A, JF_S0, v);
}

static int fpr(L *l, uint32_t n, int scratch)
{
    JNode *x = jj_at(l->g, n);
    JLoc *o = &l->al->loc[n];

    if (jj_is_const(x)) {
        ja_movi(&l->A, JR_S0, const_bits(l, x));
        ja_g2f(&l->A, scratch, JR_S0);
        return scratch;
    }
    if (o->reg != JJ_NOREG && o->fp)
        return o->reg;
    if (o->slot == -1) {
        lfail(l);
        return scratch;
    }
    if (is_wide(l, n))
        wide_slot(l, 0, scratch, o->slot);
    else
        ja_fld(&l->A, scratch, JR_SLOT, slot_off(l, o->slot));
    return scratch;
}

/* Where the result of `n` is computed, and putting it in its place. */
static int gdst(L *l, uint32_t n, int scratch)
{
    JLoc *o = &l->al->loc[n];
    return o->reg != JJ_NOREG && !o->fp ? o->reg : scratch;
}
static int fdst(L *l, uint32_t n, int scratch)
{
    JLoc *o = &l->al->loc[n];
    return o->reg != JJ_NOREG && o->fp ? o->reg : scratch;
}
static void gput(L *l, uint32_t n, int r)
{
    JLoc *o = &l->al->loc[n];

    if (o->reg != JJ_NOREG)
        ja_mov(&l->A, o->reg, r);
    if (o->slot_live) {
        ja_st(&l->A, JSZ_64, r, JR_SLOT, slot_off(l, o->slot));
        l->A.sat = l->A.len;
        l->A.sr = (uint32_t)r;
        l->A.sslot = o->slot;
    }
}
static void fput(L *l, uint32_t n, int r)
{
    JLoc *o = &l->al->loc[n];

    if (o->reg != JJ_NOREG)
        ja_fmov(&l->A, o->reg, r);
    if (o->slot_live && is_wide(l, n))
        wide_slot(l, 1, r, o->slot);
    else if (o->slot_live)
        ja_fst(&l->A, r, JR_SLOT, slot_off(l, o->slot));
}

/* ---- snapshots ---- */

static uint32_t out_const(L *l, uint64_t v)
{
    uint32_t i;

    for (i = l->consts.n; i-- > 0 && l->consts.n - i < 64;)
        if (l->consts.v[i] == v)
            return i;
    if (!jj_push(l->g->a, &l->consts, v))
        lfail(l);
    return l->consts.n - 1;
}

static uint32_t loc_of(L *l, uint32_t n, int mode)
{
    JNode *x = jj_at(l->g, n);
    JLoc *o = &l->al->loc[n];
    int rep = x->op == J_PHI && x->rep == R_F64 && (x->flags & NF_TRUNC) ? R_VEC : x->rep;      /* the former: an int held as a double */

    if (jj_is_const(x))
        return JLOC(JL_CONST, x->rep, out_const(l, x->op == J_CONST_I32 ? JJ_VAL(JJ_TAG_INT, x->aux) : x->op == J_CONST_BOOL ? JJ_VAL(JJ_TAG_BOOL, x->aux) : const_bits(l, x)));
    if (x->op == J_VOBJ)
        return JLOC(JL_VOBJ, R_OBJ, n);
    if (o->reg != JJ_NOREG && mode == SNAP_REGS)
        return JLOC(o->fp ? JL_FPR : JL_GPR, rep, o->reg);
    if (o->slot >= 0)
        return JLOC(JL_SLOT, rep, o->slot);
    if (o->slot != -1)
        return JLOC(JL_PARAM, x->rep, -2 - o->slot);
    if (o->reg != JJ_NOREG && mode == SNAP_SAVED)
        return JLOC(JL_SLOT, rep, o->fp ? save_f(l, o->reg) : save_g(l, o->reg));
    if (x->op == J_CALLEE || x->op == J_THIS)
        return JLOC(JL_SLOT, x->rep, x->op == J_CALLEE ? JJ_SLOT_CALLEE : JJ_SLOT_THIS);
    if (mode != SNAP_BT)
        lfail(l);
    /* a backtrace can do without it */
    return JLOC(JL_CONST, R_TAG, out_const(l, JJ_UNDEFINED));
}

static uint32_t encode_snap(L *l, uint32_t s, int mode)
{
    JSnap *q;
    JSJitSnap o;
    uint32_t i, j;

    if (s == JN_NONE || l->A.failed)
        return JN_NONE;
    if (l->memo[mode][s] != 0)
        return l->memo[mode][s] - 1;
    q = &l->g->snaps.v[s];
    memset(&o, 0, sizeof(o));
    o.parent = encode_snap(l, q->parent, mode);
    o.fn = q->fn;
    o.pc = q->pc;
    o.cur_pc = q->cur_pc;
    o.argc = q->argc;
    o.dst = q->dst;
    o.flags = q->flags;
    o.callee = loc_of(l, q->callee, mode);
#if QJS_EMBED
    o.thisv = loc_of(l, q->thisv, mode);
#else
    o.thisv = mode == SNAP_BT ? 0 : loc_of(l, q->thisv, mode);
#endif
    o.first = l->words.n;
    if (mode != SNAP_BT) {
        for (i = 0; i < q->n; i++) {
            JSnapEnt *e = &l->g->ents.v[q->first + i];
            uint32_t w = loc_of(l, e->node, mode);

            if (!jj_push(l->g->a, &l->words, e->dst) || !jj_push(l->g->a, &l->words, w))
                lfail(l);
        }
        o.n = q->n;
        o.vfirst = l->vobjs.n;
        o.nv = q->nv;
        for (i = 0; i < q->nv; i++) {
            JSnapV *v = &l->g->vsnaps.v[q->vfirst + i];
            JSJitVObj vo;

            vo.shape = v->shape;
            vo.id = v->node;
            vo.n = v->n;
            vo.first = l->words.n;
            for (j = 0; j < v->n; j++)
                if (!jj_push(l->g->a, &l->words, loc_of(l, l->g->pool.v[v->first + j], mode)))
                    lfail(l);
            if (!jj_push(l->g->a, &l->vobjs, vo))
                lfail(l);
        }
    }
#if QJS_EMBED
    if (mode == SNAP_BT && JLOC_KIND(o.thisv) == JL_VOBJ) {     /* its shape tells a backtrace the receiver's class */
        for (i = 0; i < q->nv && l->g->vsnaps.v[q->vfirst + i].node != q->thisv; i++)
            ;
        if (i < q->nv) {
            JSJitVObj vo = { .shape = l->g->vsnaps.v[q->vfirst + i].shape, .id = q->thisv, .n = 0, .first = l->words.n };

            o.vfirst = l->vobjs.n;
            o.nv = 1;
            if (!jj_push(l->g->a, &l->vobjs, vo))
                lfail(l);
        }
    }
#endif
    if (!jj_push(l->g->a, &l->snaps, o))
        lfail(l);
    l->memo[mode][s] = l->snaps.n;
    return l->snaps.n - 1;
}

/* For a debugger, the variables of the state of call `n` whose values are in memory while it runs. `gsaved`: see new_site. */
static uint32_t encode_shown(L *l, uint32_t n, uint32_t s, uint32_t gsaved)
{
    const JSnap *q;
    JSJitSnap o;
    uint32_t i;

    if (s == JN_NONE || l->A.failed)
        return JN_NONE;
    memset(&o, 0, sizeof(o));
    o.parent = encode_shown(l, n, l->g->snaps.v[s].parent, gsaved);
    q = &l->g->snaps.v[s];
    o.fn = q->fn;
    o.pc = q->pc;
    o.cur_pc = q->cur_pc;
    o.argc = q->argc;
    o.dst = q->dst;
    o.flags = q->flags | JSF_SHOWN;
    o.callee = loc_of(l, q->callee, SNAP_BT);
    o.first = l->words.n;
    for (i = 0; i < q->n; i++) {
        const JSnapEnt *e = &l->g->ents.v[q->first + i];
        const JNode *x = jj_at(l->g, e->node);
        const JLoc *a = &l->al->loc[e->node];
        uint32_t w;

        if (JD_KIND(e->dst) == JD_REG || x->op == J_VOBJ ||
            (JD_KIND(e->dst) == JD_MORE && JD_KIND2(e->dst) != JD_CELLV && JD_KIND2(e->dst) != JD_CELLA))
            continue;
        if (jj_is_const(x) || a->slot < -1) {
            w = loc_of(l, e->node, SNAP_BT);
        } else {
            /* a place may hold something else before and after the time the value needs it */
            if (a->start >= l->pos || a->end <= l->pos ||
                (x->block != jj_at(l->g, n)->block && !jj_dominates(l->g, x->block, jj_at(l->g, n)->block)))
                continue;
            if (a->slot >= 0 && a->slot_live)
                w = loc_of(l, e->node, SNAP_BT);
            else if (a->reg != JJ_NOREG && !a->fp && (gsaved >> a->reg & 1))
                w = JLOC(JL_SLOT, x->rep, save_g(l, a->reg));
            else
                continue;
        }
        if (!jj_push(l->g->a, &l->words, e->dst) || !jj_push(l->g->a, &l->words, w))
            lfail(l);
        o.n++;
    }
    o.vfirst = l->vobjs.n;
    if (!jj_push(l->g->a, &l->snaps, o))
        lfail(l);
    return l->snaps.n - 1;
}

/* The label of a stub that leaves the code for the reason and state of node `n`. */
/* The label of a stub for exit `e`, which `lastexit` may know. */
static uint32_t exit_for(L *l, LExit e)
{
    uint32_t i;

    for (i = l->lastexit[e.snap]; i != 0; i = l->exits.v[i - 1].prev)
        if (l->exits.v[i - 1].reason == e.reason && l->exits.v[i - 1].blame == e.blame) {
            const LExit *o = &l->exits.v[i - 1];

            /* another stub takes less room than a long jump to one that is far away */
            if (JJ_X64 && l->A.link && l->A.len - (o->no != JN_NONE ? l->A.pos.v[o->label] : o->at) > EXITS_REACH + 40)
                break;
            return o->label;
        }
    e.at = l->A.len;
    while (l->nspare > 0 && l->spare[l->nspare - 1].at + EXITS_REACH + (l->A.link ? 40 : 0) < e.at)
        l->nspare--;                /* a jump would not reach it any more */
    if (l->nspare > 0) {
        l->nspare--;
        e.label = l->spare[l->nspare].label;
        e.no = l->spare[l->nspare].no;
    } else {
        e.label = ja_label(&l->A);
        e.no = JN_NONE;
    }
    e.prev = l->lastexit[e.snap];
    if (!jj_push(l->g->a, &l->exits, e))
        lfail(l);
    l->lastexit[e.snap] = l->exits.n;
    return e.label;
}

static uint32_t exit_label(L *l, uint32_t n)
{
    LExit e;

    memset(&e, 0, sizeof(e));
    e.snap = jj_at(l->g, n)->snap;
    e.reason = l->g->reason[n];
    e.blame = l->g->blame[n];
    if (e.snap == JN_NONE) {
        lfail(l);
        return ja_label(&l->A);
    }
    return exit_for(l, e);
}

/* The stubs of exits asked for lately, where the short form of the jumps to them reaches. Nothing may run into this place. With `over`, code runs here and
   jumps over them, when the first of the jumps would soon be too far away. */
static void exits_here(L *l, int over)
{
    JAsm *A = &l->A;
    uint32_t reach = EXITS_REACH + (A->link ? 70 : 0), i, m = 0, from = l->exits.n, done = JN_NONE;
    int k;

    if (!JJ_X64 || l->g->cabi || A->failed || (!over && A->stop != A->len))
        return;
    /* those behind which a jump has gone short by then are nearer than they look */
    while (from > 0 && m < 60 && l->exits.v[from - 1].at + reach > A->len) {
        from--;
        m += l->exits.v[from].no == JN_NONE;
    }
    if (m < (over ? 3 : 1) || (over && l->exits.v[from].at + reach > A->len + 40) || l->nplaced + m + EXITS_SPARE > 0xffff)
        return;
    if (over)
        ja_jmp(A, done = ja_label(A));
    for (i = from; i < l->exits.n; i++) {
        LExit *e = &l->exits.v[i];

        if (e->no != JN_NONE)
            continue;
        e->no = l->nplaced++;
        ja_bind(A, e->label);
        ja_exit_jump(A, l->common, 0, 0);
    }
    /* some more, for exits of the code that follows */
    for (k = 0; k < EXITS_SPARE; k++) {
        l->spare[k].label = ja_label(A);
        l->spare[k].no = l->nplaced++;
        l->spare[k].at = A->len;
        ja_bind(A, l->spare[k].label);
        ja_exit_jump(A, l->common, l->lay->off_ctx_exit, k + 1 == EXITS_SPARE ? l->nplaced : 0);
    }
    l->nspare = EXITS_SPARE;
    if (over)
        ja_bind(A, done);
}

/* ---- calls ---- */

/* A record of an observable call at the current node; its map names every slot that holds a counted value afterwards. `gsaved`: general
   registers whose place in the save area is written by the stub. */
static uint32_t new_site(L *l, uint32_t n, uint32_t gsaved)
{
    JSJitSite s;
    uint32_t i;

    s.map = l->maps.n;
    for (i = 0; i < l->nact; i++) {
        uint32_t v = l->act[i];
        JLoc *o = &l->al->loc[v];

        if (o->start >= l->pos)
            continue;
        if (o->end <= l->pos || !jj_counted(jj_at(l->g, v)))
            continue;
        if (o->slot_live ? o->slot < 0 : o->reg == JJ_NOREG || !(gsaved >> o->reg & 1))
            continue;                       /* below 0 it is an argument in the caller's frame, and those are looked at anyway */
        /* the block order may put a block between a value's definition and its uses that is reached another way: nothing was written there */
        if (jj_at(l->g, v)->block != jj_at(l->g, n)->block && !jj_dominates(l->g, jj_at(l->g, v)->block, jj_at(l->g, n)->block))
            continue;
        if (!jj_push(l->g->a, &l->maps, (o->slot_live ? (uint32_t)o->slot : save_g(l, o->reg)) | (jj_at(l->g, v)->rep == R_WORD ? JJ_MAP_WORD : 0)))
            lfail(l);
    }
    s.nmap = l->maps.n - s.map;
    s.bt = encode_snap(l, jj_at(l->g, n)->snap, gsaved && jj_at(l->g, n)->op == J_POLL ? SNAP_SAVED : SNAP_BT);
    /* every value a handler reads has a slot (JLoc.in_slot) */
    s.snap = l->g->reason[n] == JX_CATCH ? encode_snap(l, jj_at(l->g, n)->snap, SNAP_SAVED) : JN_NONE;
    if (s.snap == JN_NONE && l->g->in != NULL && l->g->in->debug)
        s.snap = encode_shown(l, n, jj_at(l->g, n)->snap, gsaved);
    if (!jj_push(l->g->a, &l->sites, s))
        lfail(l);
    return l->sites.n - 1;
}

/* Say where this frame is: its call number, and the frame itself as the innermost one of the context. */
static void publish(L *l, uint32_t site)
{
    ja_sti32(&l->A, site, JR_FP, -16);
    ja_st(&l->A, JSZ_64, JR_FP, JR_CTX, l->lay->off_ctx_jitfp);
}

static void check_exception(L *l)
{
    ja_cmpm64(&l->A, JR_RET, JR_CTX, l->lay->off_ctx_exc);
    ja_jcc(&l->A, JCC_EQ, l->throw_label);
}

/* ---- moves that happen at once ---- */

enum { PK_G, PK_F, PK_M, PK_C };        /* general, double, slot, constant */
typedef struct PMove { uint8_t dk, sk, done, raw; uint8_t vec /* only in the code of WebAssembly functions */; int32_t d, s; uint64_t imm; } PMove;

static void move_one(L *l, const PMove *m)
{
    JAsm *A = &l->A;

#if QJS_WASM_SIMD
    if (l->g->wasm && m->vec && (m->dk == PK_M || m->sk == PK_M)) {
        int r = m->dk == PK_F ? m->d : m->sk == PK_F ? m->s : JF_S0;

        if (m->sk == PK_M)
            wide_slot(l, 0, r, m->s);
        if (m->dk == PK_M)
            wide_slot(l, 1, r, m->d);
        return;
    }
#endif
    switch (m->dk) {
    case PK_G:
        if (m->sk == PK_G) ja_mov(A, m->d, m->s);
        else if (m->sk == PK_M) ja_ld(A, JSZ_64, m->d, JR_SLOT, slot_off(l, m->s));
        else if (m->sk == PK_F) ja_f2g(A, m->d, m->s);
        else load_const(l, m->d, m->imm, m->raw);
        break;
    case PK_F:
        if (m->sk == PK_F) {
            ja_fmov(A, m->d, m->s);
        } else if (m->sk == PK_M) {
            ja_fld(A, m->d, JR_SLOT, slot_off(l, m->s));
        } else if (m->sk == PK_G) {
            ja_g2f(A, m->d, m->s);          /* a ring through a slot was opened with a general register */
        } else {
            ja_movi(A, JR_S0, m->imm);
            ja_g2f(A, m->d, JR_S0);
        }
        break;
    default:
        if (m->sk == PK_G) {
            ja_st(A, JSZ_64, m->s, JR_SLOT, slot_off(l, m->d));
        } else if (m->sk == PK_F) {
            ja_fst(A, m->s, JR_SLOT, slot_off(l, m->d));
        } else {
#if JJ_X64
            if (m->sk == PK_C && m->raw != K_RAW && !(l->A.link && m->raw == K_VALUE && is_ref_const(m->imm)) && m->imm == (uint64_t)(int64_t)(int32_t)m->imm) {
                ja_sti(A, JR_SLOT, slot_off(l, m->d), (int32_t)m->imm);
                break;
            }
#endif
            if (m->sk == PK_M)
                ja_ld(A, JSZ_64, JR_S0, JR_SLOT, slot_off(l, m->s));
            else
                load_const(l, JR_S0, m->imm, m->raw);
            ja_st(A, JSZ_64, JR_S0, JR_SLOT, slot_off(l, m->d));
        }
        break;
    }
}

/* Do all moves as if at the same time: a place is written only when nobody still reads it, and a ring is opened with a scratch. */
static void parallel(L *l, PMove *m, uint32_t n)
{
    uint32_t left = 0, i, j;

    for (i = 0; i < n; i++) {
        m[i].done = m[i].sk != PK_C && m[i].sk == m[i].dk && m[i].s == m[i].d;
        left += !m[i].done;
    }
    while (left > 0) {
        int progress = 0;

        for (i = 0; i < n; i++) {
            int blocked = 0;

            if (m[i].done)
                continue;
            for (j = 0; j < n && !blocked; j++)
                blocked = j != i && !m[j].done && m[j].sk == m[i].dk && m[j].s == m[i].d;
            if (blocked)
                continue;
            move_one(l, &m[i]);
            m[i].done = 1;
            left--;
            progress = 1;
        }
        if (!progress) {
            PMove t;
            int32_t d;
            uint8_t dk;

            for (i = 0; m[i].done; i++)
                ;
            d = m[i].d;
            dk = m[i].dk;
            t.vec = 0;
#if QJS_WASM
            t.vec = l->g->wasm && m[i].vec;
#endif
            t.dk = dk == PK_F || t.vec ? PK_F : PK_G;
            t.d = t.dk == PK_F ? JF_S1 : JR_S1;
            t.sk = dk;
            t.s = d;
            move_one(l, &t);
            for (j = 0; j < n; j++)
                if (!m[j].done && m[j].sk == dk && m[j].s == d) {
                    m[j].sk = t.dk;
                    m[j].s = t.d;
                }
        }
    }
}

static void src_of(L *l, uint32_t n, PMove *m)
{
    JNode *x = jj_at(l->g, n);
    JLoc *o = &l->al->loc[n];

    m->vec = (uint8_t)is_wide(l, n);
    if (jj_is_const(x)) {
        m->sk = PK_C;
        m->s = 0;
        m->imm = const_bits(l, x);
        m->raw = (uint8_t)const_kind(x);
    } else if (o->reg != JJ_NOREG) {
        m->sk = o->fp ? PK_F : PK_G;
        m->s = o->reg;
    } else {
        m->sk = PK_M;
        m->s = o->slot;
        if (o->slot == -1)
            lfail(l);
    }
}

/* The values the PHIs of `to` get when it is entered from `from`. */
static void phi_moves(L *l, uint32_t from, uint32_t to)
{
    JGraph *g = l->g;
    JBlock *b = &g->b.v[to];
    uint32_t k, c, n = 0, np = 0;
    PMove *m;

    for (k = 0; k < b->npreds && g->pool.v[b->preds + k] != from; k++)
        ;
    for (c = b->first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next)
        np++;
    if (np == 0)
        return;
    m = jj_alloc(g->a, np * sizeof(*m));
    if (m == NULL || k == b->npreds) {
        lfail(l);
        return;
    }
    for (c = b->first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
        JLoc *o = &l->al->loc[c];

        if (o->reg == JJ_NOREG && o->slot == -1)
            continue;
        src_of(l, g->pool.v[jj_at(g, c)->in[0] + k], &m[n]);
        if (o->reg != JJ_NOREG) {
            m[n].dk = o->fp ? PK_F : PK_G;
            m[n].d = o->reg;
        } else {
            m[n].dk = PK_M;
            m[n].d = o->slot;
        }
        if (m[n].sk == PK_C || m[n].sk != m[n].dk || m[n].s != m[n].d)
            n++;                            /* most are where they should be */
    }
    parallel(l, m, n);
    for (c = b->first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
        JLoc *o = &l->al->loc[c];

        if (o->reg == JJ_NOREG || !o->slot_live)
            continue;
        if (!jj_is_const(jj_at(g, g->pool.v[jj_at(g, c)->in[0] + k]))) {
            const JLoc *p = &l->al->loc[g->pool.v[jj_at(g, c)->in[0] + k]];

            if (p->reg == o->reg && p->fp == o->fp && p->slot == o->slot && p->slot_live)
                continue;                   /* it was stored where it was made */
        }
        if (is_wide(l, c))
            wide_slot(l, 1, o->reg, o->slot);
        else if (o->fp)
            ja_fst(&l->A, o->reg, JR_SLOT, slot_off(l, o->slot));
        else
            ja_st(&l->A, JSZ_64, o->reg, JR_SLOT, slot_off(l, o->slot));
    }
}

static const uint8_t arg_regs[] = JJ_ARG_REGS;

static void emit_call(L *l, uint32_t n);
static void untag(L *l, int d, int v, const JNode *x);
static void if_free(L *l, int v, uint32_t to);
static void tag_of(L *l, int d, int v);

/* ---- properties of 32 bits (JJ_NARROW) ---- */

/* Where one is, from the object or from the address of those of one that has outgrown its block */
static int32_t word_at(const L *l, uint32_t aux)
{
    const int32_t off = JJ_OFF(aux);

    return aux & JJ_AWAY ? off / 2 : l->lay->off_fields + (off - l->lay->off_fields) / 2;
}
static int32_t slot_at(const L *l, uint32_t aux) { return aux & JJ_NARROW ? word_at(l, aux) : JJ_OFF(aux); }
/* The number of a place for the helpers that keep the registers; ~0: it has none */
static uint32_t slot_no(uint32_t aux)
{
    const uint32_t no = (uint32_t)JJ_OFF(aux) >> 3;

    return (aux & (JJ_AWAY | JJ_AWAY_FN)) != 0 || no >= JK_NARROW ? ~0u : aux & JJ_NARROW ? no | JK_NARROW : no;
}

/* A constant whose word is only known where the code runs */
static int word_late(const L *l, const JNode *x) { return x->op == J_CONST && l->A.link && l->g->consts.v[x->aux] >> 48 < JJ_TAG_COUNTED_END; }

/* The first scratch register has the tag of the value in `v`, which is no object and has a word: the word takes its place. */
static void word_from_tag(L *l, int t, int v, uint32_t done)
{
    JAsm *A = &l->A;
    uint32_t next;

    if (t & JT_INT) {
        next = ja_label(A);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_INT);
        ja_jcc(A, JCC_NE, next);
        ja_op(A, JA_ADD, 0, JR_S0, v, v);
        ja_opi(A, JA_ADD, 0, JR_S0, JR_S0, 1);
        ja_jmp(A, done);
        ja_bind(A, next);
    }
    if (t & (JT_BOOL | JT_NULL | JT_UNDEF | JT_UNINIT)) {
        next = ja_label(A);
        if (t & (JT_STR | JT_OTHER)) {
            ja_cmpi(A, 0, JR_S0, JJ_TAG_COUNTED_END);
            ja_jcc(A, JCC_B, next);
        }
        /* 16 * tag + 8 * the value, for only that of `true` has a lower half */
        ja_op(A, JA_ADD, 0, JR_S0, JR_S0, JR_S0);
        ja_op(A, JA_ADD, 0, JR_S0, JR_S0, v);
        ja_opi(A, JA_SHL, 0, JR_S0, JR_S0, 3);
        ja_opi(A, JA_ADD, 0, JR_S0, JR_S0, 6 - 16 * JJ_TAG_BOOL);
        if (t & (JT_STR | JT_OTHER))
            ja_jmp(A, done);
        ja_bind(A, next);
    }
    if (t & (JT_STR | JT_OTHER)) {
        /* 10 - 2 * tag: 2 for a string and 4 for a rope */
        ja_op(A, JA_ADD, 0, JR_S0, JR_S0, JR_S0);
        ja_opi(A, JA_XOR, 0, JR_S0, JR_S0, -1);
        ja_opi(A, JA_ADD, 0, JR_S0, JR_S0, 11);
        ja_op(A, JA_OR, 0, JR_S0, JR_S0, v);
    }
}
/* The register with the word of the value in register `v`, which fits: `v` or the first scratch register, which `v` may only be when it is an int, an object or a word. */
static int word_from(L *l, const JNode *x, int v)
{
    JAsm *A = &l->A;
    const int t = x->type;
    LWordOf w;

    if (x->rep == R_F64) {
        lfail(l);
        return JR_S0;
    }
    if (x->rep == R_WORD || x->rep == R_OBJ || (x->rep == R_TAG && (t & ~JT_OBJ) == 0))
        return v;
    if (x->rep == R_I32 || (x->rep == R_TAG && (t & ~JT_INT) == 0)) {
        ja_twice1(A, JR_S0, v);
        return JR_S0;
    }
    if (x->rep == R_BOOL) {
        ja_opi(A, JA_SHL, 0, JR_S0, v, 3);
        ja_opi(A, JA_OR, 0, JR_S0, JR_S0, 6);
        return JR_S0;
    }
    w.in = ja_label(A);
    w.back = ja_label(A);
    w.v = v;
    w.t = t;
    tag_of(l, JR_S0, v);
    if (t & JT_OBJ) {
        ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
        ja_jcc(A, JCC_NE, w.in);
        ja_mov32(A, JR_S0, v);
    } else if (t & JT_INT) {
        ja_cmpi(A, 0, JR_S0, JJ_TAG_INT);
        ja_jcc(A, JCC_NE, w.in);
        ja_twice1(A, JR_S0, v);
        w.t &= ~JT_INT;
    } else {
        word_from_tag(l, t, v, w.back);
        ja_bind(A, w.back);
        return JR_S0;
    }
    ja_bind(A, w.back);
    if (!jj_push(l->g->a, &l->wordofs, w))
        lfail(l);
    return JR_S0;
}

/* Whether the word of `n` needs a register besides the first scratch register */
static int word_two(L *l, uint32_t n)
{
    const JNode *x = jj_at(l->g, n);

    if (jj_is_const(x))
        return word_late(l, x);
    return (l->al->loc[n].reg == JJ_NOREG || l->al->loc[n].fp) && x->rep == R_TAG && (x->type & ~JT_INT) != 0 && (x->type & ~JT_OBJ) != 0;
}
static int is_double(L *l, uint32_t n) { return jj_at(l->g, n)->rep == R_F64; }

/* The same of a node's value, which is loaded into `t` when it is in no register. */
static int word_of(L *l, uint32_t n, int t)
{
    const JNode *x = jj_at(l->g, n);
    uint32_t w = 0;
    uint64_t c;

    if (!jj_is_const(x) || word_late(l, x)) {
        const int v = gp(l, n, t);

        if (!jj_is_const(x))
            return word_from(l, x, v);
        if (l->g->consts.v[x->aux] >> 48 == JJ_TAG_OBJECT)
            return v;
        ja_opi(&l->A, JA_OR, 0, JR_S0, v, l->g->consts.v[x->aux] >> 48 == JJ_TAG_STRING ? 2 : 4);
        return JR_S0;
    }
    c = const_bits(l, x);
    if (x->op == J_CONST_I32)
        c = JJ_VAL(JJ_TAG_INT, (uint32_t)c);
    else if (x->op == J_CONST_BOOL)
        c = JJ_VAL(JJ_TAG_BOOL, c);
    if (x->op == J_CONST_F64 || !jj_word(c, &w))
        lfail(l);
    ja_movi(&l->A, JR_S0, w);
    return JR_S0;
}
static void store_word(L *l, uint32_t n, int t, int base, int32_t off)
{
    const JNode *x = jj_at(l->g, n);
    uint32_t w;

    if (x->op == J_CONST_I32 || x->op == J_CONST_BOOL || (x->op == J_CONST && !word_late(l, x))) {
        if (!jj_word(x->op == J_CONST_I32 ? JJ_VAL(JJ_TAG_INT, x->aux) : x->op == J_CONST_BOOL ? JJ_VAL(JJ_TAG_BOOL, x->aux) : l->g->consts.v[x->aux], &w))
            lfail(l);
        ja_sti32(&l->A, w, base, off);
        return;
    }
    ja_st(&l->A, JSZ_32, word_of(l, n, t), base, off);
}

/* To `ex` when the value has no word. */
static void check_word(L *l, uint32_t n, uint32_t ex)
{
    const JNode *x = jj_at(l->g, n);
    JAsm *A = &l->A;
    const int t = x->rep == R_I32 ? JT_INT : x->type;
    uint32_t ok, next;
    uint32_t w;
    int v;

    if (x->op == J_CONST_I32 || (x->op == J_CONST && !word_late(l, x))) {
        if (!jj_word(x->op == J_CONST_I32 ? JJ_VAL(JJ_TAG_INT, x->aux) : l->g->consts.v[x->aux], &w))
            ja_jmp(A, ex);
        return;
    }
    if (x->rep == R_BOOL || x->rep == R_WORD)
        return;
    if (x->rep == R_F64) {
        ja_jmp(A, ex);
        return;
    }
    v = gp(l, n, JR_S1);
    if (x->rep == R_OBJ) {
        ja_opi(A, JA_SHR, 1, JR_S0, v, 32);
        ja_cmpi(A, 0, JR_S0, 0);
        ja_jcc(A, JCC_NE, ex);
        return;
    }
    ok = ja_label(A);
    if ((t & ~JT_INT) != 0)
        ja_opi(A, JA_SHR, 1, JR_S0, v, 32);
    if (t & JT_OBJ) {
        ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT << 16);
        ja_jcc(A, JCC_EQ, ok);
    }
    if (t & JT_INT) {
        next = ja_label(A);
        if ((t & ~JT_INT) != 0) {
            ja_cmpi(A, 0, JR_S0, JJ_TAG_INT << 16);
            ja_jcc(A, JCC_NE, next);
        }
        ja_opi(A, JA_ADD, 0, JR_S0, v, 0x40000000);
        ja_cmpi(A, 0, JR_S0, 0);
        ja_jcc(A, JCC_LT, ex);
        if ((t & ~JT_INT) != 0)
            ja_jmp(A, ok);
        ja_bind(A, next);
    }
    if (t & JT_STR) {
        uint32_t text = ja_label(A);

        next = ja_label(A);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_STRING << 16);
        ja_jcc(A, JCC_EQ, text);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_ROPE << 16);
        ja_jcc(A, JCC_NE, next);
        ja_bind(A, text);
        ja_tsti(A, v, 7);
        ja_jcc(A, JCC_NE, ex);
        ja_jmp(A, ok);
        ja_bind(A, next);
    }
    if (t & (JT_BOOL | JT_NULL | JT_UNDEF | JT_UNINIT)) {
        ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, JJ_TAG_BOOL << 16);
        ja_cmpi(A, 0, JR_S0, (JJ_TAG_UNINIT - JJ_TAG_BOOL) << 16);
        ja_jcc(A, JCC_A, ex);
    } else if ((t & ~JT_INT) != 0) {
        ja_jmp(A, ex);
    }
    ja_bind(A, ok);
}

/* The word in `r` is no object: what its value is, in the same register. `t` is lost. */
static void word_rest(L *l, int r, int t, uint32_t done)
{
    JAsm *A = &l->A;
    const uint32_t more = ja_label(A);

    ja_tsti(A, r, 1);
    ja_jcc(A, JCC_EQ, more);
    ja_opi(A, JA_SAR, 0, r, r, 1);
    ja_movi(A, t, (uint64_t)JJ_TAG_INT << 48);
    ja_op(A, JA_OR, 1, r, r, t);
    ja_jmp(A, done);
    ja_bind(A, more);
    ja_opi(A, JA_AND, 0, t, r, 63);
    ja_addx(A, r, JR_CTX, t, l->lay->off_ctx_more);
    ja_jmp(A, done);
}
static void word_value(L *l, int r, int t)
{
    const uint32_t done = ja_label(&l->A);

    ja_tsti(&l->A, r, 7);
    ja_jcc(&l->A, JCC_EQ, done);
    word_rest(l, r, t, done);
    ja_bind(&l->A, done);
}

/* To `to` when the word in `w` is no reference. */
static void word_free(L *l, int w, uint32_t to)
{
    JAsm *A = &l->A;

    ja_tsti(A, w, 1);
    ja_jcc(A, JCC_NE, to);
    ja_cmpi(A, 0, w, 64);
    ja_jcc(A, JCC_B, to);
}
/* To `to` when the value in `v`, which is that of `x`, is no reference. */
static void free_value(L *l, const JNode *x, int v, uint32_t to)
{
    if (x->rep == R_WORD)
        word_free(l, v, to);
    else
        if_free(l, v, to);
}
/* To `ex` when the word is no string; it is one in `d` then */
static void word_text(L *l, int d, int w, uint32_t ex)
{
    JAsm *A = &l->A;

    ja_opi(A, JA_AND, 0, JR_S0, w, 7);
    ja_cmpi(A, 0, JR_S0, 2);
    ja_jcc(A, JCC_NE, ex);
    ja_movi(A, JR_S0, ((uint64_t)JJ_TAG_STRING << 48) - 2);
    ja_op(A, JA_ADD, 1, d, w, JR_S0);
}
static inline int is_narrow_store(const JNode *x) { return x->op == J_STORE_SLOT && (x->aux & JJ_NARROW) != 0; }

/* helper(ctx, args...) with the operands in registers, or with a window in memory behind the first two. */
/* y_plain_cls, y_plain_cap */
static uint32_t plain_cls(uint32_t cap) { return cap <= 4 ? cap : cap <= 8 ? cap + 11 : cap <= 12 ? 20 : cap <= 16 ? 21 : cap <= 24 ? 22 : cap <= 31 ? 23 : cap <= 47 ? JJ_CLS_WIDE : JJ_CLS_WIDE + 1; }
static uint32_t plain_cap(uint32_t cap) { return cap <= 8 ? cap : cap <= 12 ? 12 : cap <= 16 ? 16 : cap <= 24 ? 24 : cap <= 31 ? 31 : cap <= 47 ? 47 : 63; }

/*
 * A plain object with its fields, from the nursery: the next cell is taken when there is one and the objects made here usually die young.
 * What is written is what js_new_plain_object_ex writes. Everything else goes to the helper behind it. 0: there is no short way.
 * With `empty` the call is that of jh_new_object: no fields, and the place has a nursery record of its own instead of the shape's, which also says how
 * much room the objects made here needed so far. One that comes to need more than this code gives goes to the helper from then on.
 */
static int emit_new(L *l, uint32_t n, uint32_t slow, int empty)
{
    JNode *x = jj_at(l->g, n);
    const JJLayout *lay = l->lay;
    const JJInput *input = l->g->in;
    JAsm *A = &l->A;
    uint32_t *in = jj_inputs(l->g, x), cnt = x->in[1], k, cap, cls, used = 0, no, narrow;
    uint64_t sh = l->g->consts.v[jj_at(l->g, in[0])->aux];
    const JJShape *s = NULL;
    int t[2], i = 0, r, val = JR_S1;
    int64_t site, ep;
    const char *sitep;

    if (lay->y_cls == NULL)
        return 0;
    if (empty) {
        const int32_t from = sh & JJ_NEW_NULL ? input->null_shape : input->object_shape;

        if (input->link || l->some || lay->objsite == NULL || from < 0)
            return 0;
        no = lay->objsite[sh % lay->nobjsite];      /* the argument is the number of the place */
        if (no == 0)
            return 0;
        s = &input->shapes[from];
        sh = (uint64_t)(uintptr_t)s->sh;
        cap = *(const uint16_t *)((const char *)lay->y_site + (size_t)no * lay->y_site_size + lay->off_y_pad);
        cap = cap > s->psize ? cap : s->psize;
        cnt = 2;
        if (s->nprops != 0)
            return 0;
    } else {
        for (k = 0; k < input->nshapes && s == NULL; k++)
            if ((uint64_t)(uintptr_t)input->shapes[k].sh == sh)
                s = &input->shapes[k];
        cap = (uint32_t)l->g->consts.v[jj_at(l->g, in[1])->aux];
        no = s != NULL ? s->ysite : 0;
    }
    if (s == NULL || no == 0)
        return 0;
    /* the learned cap is not used above what js_plain_block_cached and its like have a class for */
    if (cap == 0 || cap > JJ_PLAIN_ROOM_MAX || cap < s->psize || (s->at & ~JJ_NARROW) != (uint32_t)lay->off_fields || cnt - 2 > s->nprops)
        return 0;
    narrow = s->at & JJ_NARROW;
    for (k = 2; k < cnt && narrow; k++)
        if (is_double(l, in[k]))
            return 0;
    if (narrow)
        cap = (cap + 1) / 2;
    cls = plain_cls(cap);
    cap = plain_cap(cap);
    if (lay->y_stride[cls] == 0)
        return 0;
    sitep = (const char *)lay->y_site + (size_t)no * lay->y_site_size;
    site = sitep - ((const char *)lay->y_cls + cls * lay->y_cls_size);
    ep = (const char *)lay->y_epoch - ((const char *)lay->y_cls + cls * lay->y_cls_size);
    if (site != (int32_t)site || ep != (int32_t)ep || site > 0x7fffff00 || site < -0x7fffff00)
        return 0;
    for (k = 2; k < cnt; k++) {
        JLoc *o = &l->al->loc[in[k]];

        if (!jj_is_const(jj_at(l->g, in[k])) && o->reg != JJ_NOREG && !o->fp)
            used |= 1u << o->reg;
    }
    for (r = 0; r < 32 && i < 2; r++)
        if (JJ_GPR_CALLER >> r & ~(used >> r) & 1)
            t[i++] = r;
    if (i < 2)
        return 0;
    load_addr(l, t[0], (const char *)lay->y_cls + cls * lay->y_cls_size);
    if (input->link) {
        /* in another process the shape has another one */
        load_addr(l, JR_S0, sitep);
        ja_testi(A, JSZ_8, JR_S0, (int32_t)lay->off_y_pre, 0xff);
    } else {
        ja_testi(A, JSZ_8, t[0], (int32_t)site + (int32_t)lay->off_y_pre, 0xff);
    }
    ja_jcc(A, JCC_NE, slow);
    if (empty) {
        ja_ld(A, JSZ_16, JR_S0, t[0], (int32_t)site + (int32_t)lay->off_y_pad);
        ja_cmpi(A, 0, JR_S0, (int32_t)(narrow ? 2 * cap : cap));
        ja_jcc(A, JCC_A, slow);
    }
    ja_ld(A, JSZ_64, t[1], t[0], (int32_t)lay->off_y_bump);
    ja_opi(A, JA_ADD, 1, JR_S1, t[1], (int32_t)lay->y_stride[cls]);
    ja_ld(A, JSZ_64, JR_S0, t[0], (int32_t)lay->off_y_end);
    ja_cmp(A, 1, JR_S1, JR_S0);
    ja_jcc(A, JCC_A, slow);
    ja_st(A, JSZ_64, JR_S1, t[0], (int32_t)lay->off_y_bump);
    if (input->link) {
        load_addr(l, JR_S0, sitep);
        ja_addm32(A, JR_S0, (int32_t)lay->off_y_made, 1);
    } else {
        ja_addm32(A, t[0], (int32_t)site + (int32_t)lay->off_y_made, 1);
    }
    if (cell_has_head(lay)) {
        if (input->link) {
            ja_ldlink(A, val, link_slot(l, (uint64_t)(uintptr_t)sitep, JLK_SITE));
            ja_movi(A, JR_S0, lay->y_head[cls]);
            ja_op(A, JA_ADD, 1, val, val, JR_S0);
        } else {
            ja_movi(A, val, lay->y_head[cls] + no);
        }
        ja_st(A, JSZ_64, val, t[1], 0);
    }
    cell_word(l, t[1], t[0], t[0], (int32_t)ep, plain_word(lay, cap), 0);
    if (!lay->one_head) {
        load_const(l, val, sh, 1);
        cell_shape(l, t[1], val, cls, 0);
    } else if (!input->link) {
        ja_movi(A, val, lay->y_head[cls] | (uint64_t)no << 48 | sh);
        ja_st(A, JSZ_64, val, t[1], 0);
    } else {
        if (empty)
            ja_movi(A, JR_S0, no);
        else
            ja_ldlink(A, JR_S0, link_slot(l, (uint64_t)(uintptr_t)sitep, JLK_SITE));
        load_const(l, val, sh, 1);
        cell_shape_site(l, t[1], val, cls, JR_S0);
    }
    for (k = 0; k < s->nprops; k++) {
        if (narrow) {
            const int32_t to = 8 + lay->off_fields + 4 * (int32_t)k;
            uint32_t w = 0;

            if (k + 2 < cnt) {
                store_word(l, in[k + 2], val, t[1], to);
            } else {
                (void)jj_word(JJ_UNDEFINED, &w);
                ja_sti32(A, w, t[1], to);
            }
            continue;
        }
        if (k + 2 < cnt) {
            r = gp(l, in[k + 2], val);
        } else {
            ja_movi(A, val, JJ_UNDEFINED);
            r = val;
        }
        ja_st(A, JSZ_64, r, t[1], 8 + lay->off_fields + 8 * (int32_t)k);
    }
    ja_opi(A, JA_ADD, 1, t[1], t[1], 8);
    gput(l, n, t[1]);
    return 1;
}

/* The next cell of a size class: its address in t[1], the table's entry in t[0]. */
static void young_cell(L *l, uint32_t cls, const int *t, uint32_t slow)
{
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;

    load_addr(l, t[0], (const char *)lay->y_cls + cls * lay->y_cls_size);
    ja_ld(A, JSZ_64, t[1], t[0], (int32_t)lay->off_y_bump);
    ja_opi(A, JA_ADD, 1, JR_S1, t[1], (int32_t)lay->y_stride[cls]);
    ja_ld(A, JSZ_64, JR_S0, t[0], (int32_t)lay->off_y_end);
    ja_cmp(A, 1, JR_S1, JR_S0);
    ja_jcc(A, JCC_A, slow);
    ja_st(A, JSZ_64, JR_S1, t[0], (int32_t)lay->off_y_bump);
}

/* Two registers a call loses that hold none of the operands from `k` on. */
static int young_regs(L *l, const uint32_t *in, uint32_t k, uint32_t cnt, int *t)
{
    uint32_t used = 0;
    int r, i = 0;

    for (; k < cnt; k++) {
        JLoc *o = &l->al->loc[in[k]];

        if (!jj_is_const(jj_at(l->g, in[k])) && o->reg != JJ_NOREG && !o->fp)
            used |= 1u << o->reg;
    }
    for (r = 0; r < 32 && i < 2; r++)
        if (JJ_GPR_CALLER >> r & ~(used >> r) & 1)
            t[i++] = r;
    return i == 2;
}

/* An array literal of up to 8 elements: what js_new_young_array makes. */
static int emit_new_array(L *l, uint32_t n, uint32_t slow)
{
    JNode *x = jj_at(l->g, n);
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    uint32_t *in = jj_inputs(l->g, x), cnt = x->in[1], room = cnt == 2 ? JJ_ARRAY_EMPTY : cnt - 2, cls = 4 + room, k;
    int64_t ep = (int64_t)((uintptr_t)lay->y_epoch - (uintptr_t)lay->y_cls - cls * lay->y_cls_size);     /* of no use without a nursery */
    int32_t body = 8 + lay->off_arr_body;
    int t[2];

    /* one with more room than elements is made by the helper */
    if (lay->y_cls == NULL || cnt > 10 || l->g->consts.v[jj_at(l->g, in[1])->aux] != 0 || lay->y_stride[cls] == 0 || ep != (int32_t)ep || !young_regs(l, in, 2, cnt, t))
        return 0;
    young_cell(l, cls, t, slow);
    if (cell_has_head(lay)) {
        ja_movi(A, JR_S1, lay->y_head[cls]);
        ja_st(A, JSZ_64, JR_S1, t[1], 0);
    }
    cell_word(l, t[1], t[0], t[0], (int32_t)ep, lay->y_arr_word, 0);
    ja_ld(A, JSZ_64, JR_S1, JR_CTX, lay->off_ctx_array_shape);
    cell_shape(l, t[1], JR_S1, cls, lay->y_arr_word);
    ja_opi(A, JA_ADD, 1, JR_S1, t[1], body + 8);
    ja_st(A, JSZ_64, JR_S1, t[1], 8 + lay->off_arr_values);
    ja_movi(A, JR_S1, (uint64_t)JJ_TAG_INT << 48 | (cnt - 2));
    ja_st(A, JSZ_64, JR_S1, t[1], body);
    ja_st(A, JSZ_32, JR_S1, t[1], 8 + lay->off_arr_count);
    if (cnt == 2)
        ja_movi(A, JR_S1, room);
    ja_st(A, JSZ_32, JR_S1, t[1], 8 + lay->off_arr_size);
    ja_movi(A, JR_S1, 0);
    ja_st(A, JSZ_32, JR_S1, t[1], 8 + lay->off_arr_holes);
    for (k = 2; k < cnt; k++)
        ja_st(A, JSZ_64, gp(l, in[k], JR_S1), t[1], body + 8 * (int32_t)(k - 1));
    ja_opi(A, JA_ADD, 1, t[1], t[1], 8);
    gput(l, n, t[1]);
    return 1;
}

/* The home of a captured variable: what jit_cell_new makes. */
static int emit_new_cell(L *l, uint32_t n, uint32_t slow)
{
    JNode *x = jj_at(l->g, n);
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    uint32_t *in = jj_inputs(l->g, x), cls = JJ_CLS_CELL;
    int64_t ep = (int64_t)((uintptr_t)lay->y_epoch - (uintptr_t)lay->y_cls - cls * lay->y_cls_size);     /* of no use without a nursery */
    int t[2];

    if (lay->y_cls == NULL || lay->y_stride[cls] == 0 || ep != (int32_t)ep || !young_regs(l, in, 0, x->in[1], t))
        return 0;
    young_cell(l, cls, t, slow);
    ja_movi(A, JR_S1, lay->y_head[cls]);
    ja_st(A, JSZ_64, JR_S1, t[1], 0);
    cell_word(l, t[1], t[0], t[0], (int32_t)ep, lay->y_var_word, 1);
    ja_opi(A, JA_ADD, 1, JR_S1, t[1], 8 + lay->off_varref_value);
    ja_st(A, JSZ_64, JR_S1, t[1], 8 + lay->off_varref_pvalue);
    ja_st(A, JSZ_64, gp(l, in[0], JR_S1), t[1], 8 + lay->off_varref_value);
    ja_opi(A, JA_ADD, 1, t[1], t[1], 8);
    gput(l, n, t[1]);
    return 1;
}

/* A function object: what js_young_fn makes. */
static int emit_new_func(L *l, uint32_t n, uint32_t slow)
{
    JNode *x = jj_at(l->g, n);
    const JJInput *input = l->g->in;
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    uint32_t *in = jj_inputs(l->g, x), cnt = x->in[1], i, k, cls;
    uint64_t b = l->g->consts.v[jj_at(l->g, in[1])->aux];
    const JJClos *c = NULL;
    int64_t site, ep;
    int32_t f, refs;
    int t[2], maker = 0;

    for (i = 0; i < input->nfns && c == NULL; i++)
        for (k = 0; k < input->fns[i].nclos && c == NULL; k++)
            if ((uint64_t)(uintptr_t)input->fns[i].clos[k].b == b)
                c = &input->fns[i].clos[k];
    if (lay->y_cls == NULL || input->link || c == NULL || (cls = c->y.cls) == 0 || lay->y_stride[cls] == 0 || !young_regs(l, in, 0, cnt, t))
        return 0;
    site = (const char *)lay->y_site + (size_t)c->y.site * lay->y_site_size - ((const char *)lay->y_cls + cls * lay->y_cls_size);
    ep = (const char *)lay->y_epoch - ((const char *)lay->y_cls + cls * lay->y_cls_size);
    if (site != (int32_t)site || ep != (int32_t)ep || site > 0x7fffff00 || site < -0x7fffff00)
        return 0;
    f = 8 + lay->off_func_props;
    refs = f + 8 * c->y.room;
    load_addr(l, t[0], (const char *)lay->y_cls + cls * lay->y_cls_size);
    ja_testi(A, JSZ_8, t[0], (int32_t)site + (int32_t)lay->off_y_pre, 0xff);
    ja_jcc(A, JCC_NE, slow);
    young_cell(l, cls, t, slow);
    ja_addm32(A, t[0], (int32_t)site + (int32_t)lay->off_y_made, 1);
    if (cell_has_head(lay)) {
        ja_movi(A, JR_S1, lay->y_head[cls] + c->y.site);
        ja_st(A, JSZ_64, JR_S1, t[1], 0);
    }
    cell_word(l, t[1], t[0], t[0], (int32_t)ep, c->y.word, 0);
    load_addr(l, JR_S1, c->y.shape);
    cell_shape(l, t[1], JR_S1, cls, lay->one_head ? (uint64_t)c->y.site << 48 : 0);
    load_const(l, JR_S1, b, 1);
    ja_st(A, JSZ_64, JR_S1, t[1], 8 + lay->off_fn_bc);
    if (c->ncv != 0)
        ja_opi(A, JA_ADD, 1, JR_S1, t[1], refs);
    else
        ja_movi(A, JR_S1, 0);
    ja_st(A, JSZ_64, JR_S1, t[1], 8 + lay->off_fn_varrefs);
    if (c->ncv != 0)
        ja_movi(A, JR_S1, 0);
    ja_st(A, JSZ_64, JR_S1, t[1], 8 + lay->off_home);
    ja_movi(A, JR_S1, (uint64_t)JJ_TAG_INT << 48 | c->y.len);
    ja_st(A, JSZ_64, JR_S1, t[1], f);
    load_const(l, JR_S1, c->y.name, 0);
    ja_st(A, JSZ_64, JR_S1, t[1], f + 8);
    if (c->y.proto) {
        ja_movi(A, JR_S1, c->y.realm);
        ja_st(A, JSZ_64, JR_S1, t[1], f + 16);
    }
    for (k = 0; k < c->ncv; k++) {
        int r = JR_S1;

        if (c->cv[k] >= 0) {
            r = gp(l, in[2 + c->cv[k]], JR_S1);
        } else {
            if (!maker)
                ja_ld(A, JSZ_64, t[0], gp(l, in[0], JR_S1), lay->off_fn_varrefs);
            maker = 1;
            ja_ld(A, JSZ_64, JR_S1, t[0], 8 * (int32_t)~c->cv[k]);
        }
        ja_st(A, JSZ_64, r, t[1], refs + 8 * (int32_t)k);
    }
    ja_opi(A, JA_ADD, 1, t[1], t[1], 8);
    gput(l, n, t[1]);
    return 1;
}


static int no_reg(L *l, uint32_t n) { return jj_is_const(jj_at(l->g, n)) || l->al->loc[n].reg == JJ_NOREG || l->al->loc[n].fp; }

/* What jh_add_slot does for a nursery object with room for the field: it owns neither its shape nor what its fields name. */
static int emit_add(L *l, uint32_t n, uint32_t slow)
{
    const JJInput *input = l->g->in;
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    uint32_t *in = jj_inputs(l->g, jj_at(l->g, n)), k;
    uint64_t sh = l->g->consts.v[jj_at(l->g, in[2])->aux], off = l->g->consts.v[jj_at(l->g, in[3])->aux];
    const JJShape *s = NULL;
    int o, v;

    if (lay->y_cls == NULL)
        return 0;
    for (k = 0; k < input->nshapes && s == NULL; k++)
        if ((uint64_t)(uintptr_t)input->shapes[k].sh == sh)
            s = &input->shapes[k];
    /* the room was looked at before (J_CHECK_PLAIN) */
    if (s == NULL || (s->at & ~JJ_NARROW) != (uint32_t)lay->off_fields || lay->flags_watched == 0 || (lay->one_head && input->link))
        return 0;
    if ((off & JJ_NARROW) && (is_double(l, in[1]) || (no_reg(l, in[0]) && word_two(l, in[1]))))
        return 0;
    o = gp(l, in[0], JR_S1);
    rc_cmp(l, o, 0);
    ja_jcc(A, JCC_GE, slow);
    ob_test(l, o, lay->flags_watched);
    ja_jcc(A, JCC_NE, slow);
    ob_set_shape(l, o, sh);
    if (off & JJ_NARROW) {
        store_word(l, in[1], word_two(l, in[1]) ? JR_S1 : JR_S0, o, word_at(l, (uint32_t)off));
        return 1;
    }
    v = gp(l, in[1], JR_S0);
    ja_st(A, JSZ_64, v, o, JJ_OFF(off));
    return 1;
}

/* The same for a run of fields (add_runs), with the shape after the last one. An object with room for them has its fields inside. */
static int emit_adds(L *l, uint32_t n, uint32_t slow)
{
    const JJInput *input = l->g->in;
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    JNode *x = jj_at(l->g, n);
    uint32_t *in = jj_inputs(l->g, x), cnt = x->in[1], k;
    uint64_t sh = l->g->consts.v[jj_at(l->g, in[1])->aux], c, have = JJ_EXCEPTION, vhave = JJ_EXCEPTION;
    const JJShape *s = NULL;
    int32_t off;
    int o;

    if (lay->y_cls == NULL)
        return 0;
    for (k = 0; k < input->nshapes && s == NULL; k++)
        if ((uint64_t)(uintptr_t)input->shapes[k].sh == sh)
            s = &input->shapes[k];
    if (s == NULL || (s->at & ~JJ_NARROW) != (uint32_t)lay->off_fields || lay->flags_watched == 0 || (lay->one_head && input->link))
        return 0;
    for (k = 2; k < cnt && (s->at & JJ_NARROW); k++)
        if (is_double(l, in[k]) || (no_reg(l, in[0]) && word_two(l, in[k])))
            return 0;
    o = gp(l, in[0], JR_S1);
    rc_cmp(l, o, 0);
    ja_jcc(A, JCC_GE, slow);
    ob_test(l, o, lay->flags_watched);
    ja_jcc(A, JCC_NE, slow);
    ob_set_shape(l, o, sh);
    if (s->at & JJ_NARROW) {
        off = (int32_t)lay->off_fields + 4 * (int32_t)(s->nprops - (cnt - 2));
        for (k = 2; k < cnt; k++, off += 4)
            store_word(l, in[k], word_two(l, in[k]) ? JR_S1 : JR_S0, o, off);
        return 1;
    }
    off = (int32_t)lay->off_fields + 8 * (int32_t)(s->nprops - (cnt - 2));
    for (k = 2; k < cnt; k++, off += 8) {
        if (!jj_is_const(jj_at(l->g, in[k]))) {
            int v = gp(l, in[k], JR_S0);

            if (v == JR_S0)
                have = JJ_EXCEPTION;
            ja_st(A, JSZ_64, v, o, off);
            continue;
        }
        c = const_bits(l, jj_at(l->g, in[k]));
        if (c != have && c != vhave) {
            load_const(l, JR_S0, c, const_kind(jj_at(l->g, in[k])));
            have = c;
        }
        if (k + 1 < cnt && jj_is_const(jj_at(l->g, in[k + 1])) && const_bits(l, jj_at(l->g, in[k + 1])) == c) {
            /* rows of the same value, `null` most often: two at a time */
            if (c != vhave) {
                ja_g2f(A, JF_S0, JR_S0);
                ja_vsplat(A, 1, JF_S0, JF_S0);
                vhave = c;
            }
            ja_vmem(A, 1, JF_S0, o, -1, 0, off);
            k++;
            off += 8;
        } else if (c == have) {
            ja_st(A, JSZ_64, JR_S0, o, off);
        } else {
            ja_fst(A, JF_S0, o, off);
        }
    }
    return 1;
}

/* The string of one character: the runtime keeps those below 256 once they were made. */
static int emit_char(L *l, uint32_t n, uint32_t slow)
{
    JAsm *A = &l->A;

    ja_opi(A, JA_AND, 0, JR_S1, gp(l, jj_inputs(l->g, jj_at(l->g, n))[0], JR_S1), 0xffff);
    ja_cmpi(A, 0, JR_S1, 256);
    ja_jcc(A, JCC_AE, slow);
    ja_ld(A, JSZ_64, JR_S0, JR_CTX, l->lay->off_ctx_rt);
    ja_opi(A, JA_ADD, 1, JR_S0, JR_S0, l->lay->off_rt_onechar);
    ja_ldx(A, JSZ_64, JR_S0, JR_S0, JR_S1);
    ja_cmpi(A, 1, JR_S0, 0);
    ja_jcc(A, JCC_EQ, slow);
    ja_movi(&l->A, JR_S1, (uint64_t)JJ_TAG_STRING << 48);         /* the tag alone is a number, no address a saved file has to name */
    ja_op(A, JA_OR, 1, JR_S0, JR_S0, JR_S1);
    gput(l, n, JR_S0);
    return 1;
}

/* The key of the routine that does the most frequent case of this call and goes on with the call itself, or 0. */
static uint32_t own_routine(L *l, uint32_t n)
{
    JNode *x = jj_at(l->g, n);
    const JJLayout *lay = l->lay;
    uint32_t *in = jj_inputs(l->g, x), cnt = x->in[1], cap, k;

    if (x->op == J_CALL_D)
        return x->aux > 0xff ? 0 : JSK_KEY(JSK_DIRECT, x->aux, (jj_at(l->g, in[0])->type & ~JT_OBJ) == 0, 0);
    if (lay->y_cls == NULL || (x->op != J_CALL_A && x->op != J_CALL_H))
        return 0;
    switch (x->aux) {
    case JH_ARRAY_FROM:
        return cnt < 3 || cnt > 10 || lay->y_stride[4 + cnt - 2] == 0 || l->g->consts.v[jj_at(l->g, in[1])->aux] != 0 ? 0 : JSK_KEY(JSK_ARRAY, cnt - 2, 0, 0);
    case JH_NEW_CELL:
        return lay->y_stride[JJ_CLS_CELL] == 0 ? 0 : JSK_KEY(JSK_CELL, 0, 0, 0);
    case JH_NEW_FILLED:
        cap = (uint32_t)l->g->consts.v[jj_at(l->g, in[1])->aux];
        if (cap == 0 || cap > JJ_PLAIN_ROOM_MAX || cnt < 3 || cnt - 2 > 31 || lay->y_stride[plain_cls(cap)] == 0 || (lay->y_site_size & (lay->y_site_size - 1)) != 0)
            return 0;
        for (k = 0; k < l->g->in->nshapes; k++)
            if ((uint64_t)(uintptr_t)l->g->in->shapes[k].sh == l->g->consts.v[jj_at(l->g, in[0])->aux])
                return l->g->in->shapes[k].ysite == 0 || (l->g->in->shapes[k].at & JJ_NARROW) != 0 || cap < l->g->in->shapes[k].psize || l->g->in->shapes[k].nprops != cnt - 2 ? 0 :
                       JSK_KEY(JSK_NEW, plain_cap(cap) | (cnt - 2) << 6, 0, 0);
        return 0;
    }
    return 0;
}

/* The short way first, then the call, which it jumps over. */
static int emit_alloc(L *l, uint32_t n)
{
    uint32_t slow = ja_label(&l->A), done;

    if (l->small || (l->some && own_routine(l, n)))
        return 0;
    switch (jj_at(l->g, n)->aux) {
    case JH_ADD_SLOT:
        if (!emit_add(l, n, slow))
            return 0;
        break;
    case JH_ADD_RUN:
        if (!emit_adds(l, n, slow))
            return 0;
        break;
    case JH_NEW_FILLED: case JH_NEW_OBJECT:
        if (!emit_new(l, n, slow, jj_at(l->g, n)->aux == JH_NEW_OBJECT))
            return 0;
        break;
    case JH_ARRAY_FROM:
        if (!emit_new_array(l, n, slow))
            return 0;
        break;
    case JH_NEW_CELL:
        if (!emit_new_cell(l, n, slow))
            return 0;
        break;
    case JH_CLOSURE:
        if (!emit_new_func(l, n, slow))
            return 0;
        break;
    case JH_FROM_CHAR:
        emit_char(l, n, slow);
        break;
    default:
        return 0;
    }
    done = ja_label(&l->A);
    ja_jmp(&l->A, done);
    ja_bind(&l->A, slow);
    emit_call(l, n);
    ja_bind(&l->A, done);
    return 1;
}

/*
 * A C function called from here. What the engine wants to find while it runs is made in place: its arguments, as many as it may read, and
 * behind them the frame that names it. The values stay in this frame's own slots too, where the collector looks for them.
 * `base`: how far the arguments are above the stack pointer; `room`: how many there are; `cls`: for NK_CLASS, where its function is in the table, or
 * -1: that is in the second scratch register.
 */
/* Call the C function whose address is at the first scratch register + `off`: a builtin, or one of a host. */
static void call_host(L *l, int32_t off)
{
#if JJ_HOST_STUB
    ja_ld(&l->A, JSZ_64, JR_S1, JR_S0, off);
    ja_ld(&l->A, JSZ_64, JR_S0, JR_CTX, l->lay->off_ctx_keep + 8 * JSK_HELPERS);
    ja_call_mem(&l->A, JR_S0, 8 * JH_HOST);
#else
    ja_call_mem(&l->A, JR_S0, off);
#endif
}

static void native_body(L *l, int kind, int argc, uint32_t room, int32_t cls, int32_t base)
{
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    int32_t f = base + 8 * (int32_t)room;
    int func = arg_regs[kind == NK_CLASS ? 1 : 5];

    ja_ld(A, JSZ_64, JR_S0, JR_CTX, lay->off_ctx_rt);
    if (kind == NK_CLASS) {
        ja_ld(A, JSZ_64, JR_S0, JR_S0, lay->off_rt_classes);
        if (cls < 0)
            ja_op(A, JA_ADD, 1, JR_S0, JR_S0, JR_S1);
        ja_movi(A, arg_regs[3], (uint64_t)argc);
        ja_mov(A, arg_regs[4], JR_SP);
        if (base != 0)
            ja_opi(A, JA_ADD, 1, arg_regs[4], arg_regs[4], base);
        ja_movi(A, arg_regs[5], 0);
        ja_mov(A, arg_regs[0], JR_CTX);
        call_host(l, cls < 0 ? 0 : cls);
    } else {
        int magic = 4;

        ja_ld(A, JSZ_64, JR_S1, JR_S0, lay->off_rt_frame);
        ja_st(A, JSZ_64, JR_S1, JR_SP, f + lay->off_frame_prev);
        ja_ld(A, JSZ_64, JR_S1, JR_S0, lay->off_rt_cur);
        ja_st(A, JSZ_64, JR_S1, JR_SP, f + lay->off_frame_light);
        ja_movi(A, JR_S1, 0);
        ja_st(A, JSZ_64, JR_S1, JR_SP, f + lay->off_frame_regs);
        ja_st(A, JSZ_64, JR_S1, JR_SP, f + lay->off_frame_rec);
        ja_st(A, JSZ_64, JR_S1, JR_S0, lay->off_rt_cur);
        ja_st(A, JSZ_64, func, JR_SP, f + lay->off_frame_func);
        ja_mov(A, JR_S1, JR_SP);
        if (base != 0)
            ja_opi(A, JA_ADD, 1, JR_S1, JR_S1, base);
        ja_st(A, JSZ_64, JR_S1, JR_SP, f + lay->off_frame_argv);
        if (f != base)
            ja_opi(A, JA_ADD, 1, JR_S1, JR_S1, f - base);
        ja_st(A, JSZ_64, JR_S1, JR_S0, lay->off_rt_frame);
        /* no references to its variables, the arguments it can read, and not strict */
        ja_movi(A, JR_S1, (uint64_t)room << 16 | (uint64_t)(kind == NK_NEW || kind == NK_NEW_MAGIC) << 40);
        ja_st(A, JSZ_64, JR_S1, JR_SP, f + lay->off_frame_counts);
        untag(l, JR_S0, func, NULL);
        if (kind == NK_GETTER || kind == NK_GETTER_MAGIC) {
            magic = 2;
        } else if (kind == NK_SETTER || kind == NK_SETTER_MAGIC) {
            ja_ld(A, JSZ_64, arg_regs[2], JR_SP, base);
            magic = 3;
        } else {
            ja_movi(A, arg_regs[2], (uint64_t)argc);
            ja_mov(A, arg_regs[3], JR_SP);
            if (base != 0)
                ja_opi(A, JA_ADD, 1, arg_regs[3], arg_regs[3], base);
        }
        if (kind == NK_GENERIC_MAGIC || kind == NK_FUNC_MAGIC || kind == NK_GETTER_MAGIC || kind == NK_SETTER_MAGIC || kind == NK_NEW_MAGIC)
            ja_ld(A, JSZ_16S, arg_regs[magic], JR_S0, lay->off_cfn_magic);
        ja_mov(A, arg_regs[0], JR_CTX);
        call_host(l, lay->off_cfn);
        ja_ld(A, JSZ_64, JR_S0, JR_CTX, lay->off_ctx_rt);
        ja_ld(A, JSZ_64, JR_S1, JR_SP, f + lay->off_frame_prev);
        ja_st(A, JSZ_64, JR_S1, JR_S0, lay->off_rt_frame);
        ja_ld(A, JSZ_64, JR_S1, JR_SP, f + lay->off_frame_light);
        ja_st(A, JSZ_64, JR_S1, JR_S0, lay->off_rt_cur);
    }
}

/* The result of a C function is a reference of its own, and a register holds none: at the last one the value waits for the collector to look at it.
   Jumps to `end` when nothing is left to do, and behind this the value has to be given to JH_ADOPT. */
static void native_result(L *l, uint32_t end)
{
    JAsm *A = &l->A;
    uint32_t last = ja_label(A);

    if_free(l, JR_RET, end);
    untag(l, JR_S0, JR_RET, NULL);
#if JJ_X64
    rc_step(l, JR_S0, 1);
    ja_jcc(A, JCC_GT, end);
    ja_jcc(A, JCC_EQ, last);
    rc_cmp(l, JR_S0, -1);       /* -1: an object in the table of a collection in pieces; less: one in the nursery */
#else
    rc_ld(l, JR_S1, JR_S0);
    ja_opi(A, JA_SUB, 0, JR_S1, JR_S1, 1);
    rc_st(l, JR_S0, JR_S1);
    ja_cmpi(A, 0, JR_S1, 0);
    ja_jcc(A, JCC_GT, end);
    ja_jcc(A, JCC_EQ, last);
    ja_cmpi(A, 0, JR_S1, -1);
#endif
    ja_jcc(A, JCC_NE, end);
    ja_bind(A, last);
    ja_mov(A, arg_regs[1], JR_RET);
    ja_mov(A, arg_regs[0], JR_CTX);
}

#if QJS_EMBED
/* Where C wants the arguments of the entry. The stack has 8 bytes for each, but on Apple's arm64 only as many as the type has. */
void jj_fast_places(JJFast *f)
{
    uint32_t g = 0, fp = 0, at = 0, k;

    for (k = 0; k < f->n; k++) {
        int t = f->args[k], real = t == JFT_F32 || t == JFT_F64;
#if defined(__APPLE__) && !JJ_X64
        uint32_t size = t == JFT_BOOL || t == JFT_U8 ? 1 : t == JFT_I32 || t == JFT_U32 || t == JFT_F32 ? 4 : 8;
#else
        uint32_t size = 8;
#endif

        if (real ? fp < 8 : g < sizeof(arg_regs)) {
            f->at[k] = (int16_t)(real ? fp++ : g++);
        } else {
            at = (at + size - 1) & ~(size - 1);
            f->at[k] = (int16_t)(JJ_FAST_STACK + at);
            at += size;
        }
    }
    f->stack = (uint16_t)((at + 15) & ~15u);
}

/* `d` = the number at the stack pointer + `off` as a double; to `slow` when it is none. */
static void fast_double(L *l, int d, int32_t off, uint32_t slow)
{
    JAsm *A = &l->A;
    uint32_t whole = ja_label(A), done = ja_label(A);

    ja_ld(A, JSZ_64, JR_S1, JR_SP, off);
    ja_opi(A, JA_SHR, 1, JR_S0, JR_S1, 48);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_INT);
    ja_jcc(A, JCC_EQ, whole);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE);
    ja_jcc(A, JCC_B, slow);
    ja_g2f(A, d, JR_S1);
    ja_fjcc(A, JCC_EQ, d, d, done);
    /* NaN, or one of the few numbers that are not stored as they are */
    ja_movi(A, JR_S0, l->lay->canon_nan);
    ja_cmp(A, 1, JR_S0, JR_S1);
    ja_jcc(A, JCC_NE, slow);
    ja_jmp(A, done);
    ja_bind(A, whole);
    ja_i2f(A, 0, d, JR_S1);
    ja_bind(A, done);
}

/* `r` = the number there as the integer type `t`; to `slow` when it is not exactly one of its values. */
static void fast_int(L *l, int t, int r, int32_t off, uint32_t slow)
{
    JAsm *A = &l->A;
    uint32_t real = ja_label(A), done = ja_label(A);

    ja_ld(A, JSZ_64, r, JR_SP, off);
    ja_opi(A, JA_SHR, 1, JR_S0, r, 48);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_INT);
    ja_jcc(A, JCC_NE, real);
    ja_sxt(A, r, r);
    if (t != JFT_I32 && t != JFT_I64) {
        ja_cmpi(A, 1, r, 0);
        ja_jcc(A, JCC_LT, slow);
    }
    ja_jmp(A, done);
    ja_bind(A, real);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE);
    ja_jcc(A, JCC_B, slow);
    ja_g2f(A, JF_S0, r);
    ja_f2i(A, 1, r, JF_S0);
    ja_i2f(A, 1, JF_S1, r);
    ja_fjcc(A, JCC_NE, JF_S0, JF_S1, slow);
    ja_cmpi(A, 1, r, 0);
    ja_jcc(A, t == JFT_I32 || t == JFT_I64 ? JCC_EQ : JCC_LE, slow);        /* -0 is no integer */
    if (t == JFT_I32) {
        ja_sxt(A, JR_S0, r);
        ja_cmp(A, 1, JR_S0, r);
        ja_jcc(A, JCC_NE, slow);
    } else if (t == JFT_I64 || t == JFT_U64) {
        /* up to 2 to the 53rd, where a double is one integer only */
        ja_opi(A, JA_SAR, 1, JR_S0, r, 53);
        ja_opi(A, JA_ADD, 1, JR_S0, JR_S0, 1);
        ja_cmpi(A, 1, JR_S0, 1);
        ja_jcc(A, JCC_A, slow);
    } else {
        ja_opi(A, JA_SHR, 1, JR_S0, r, 32);
        ja_cmpi(A, 1, JR_S0, 0);
        ja_jcc(A, JCC_NE, slow);
    }
    ja_bind(A, done);
    if (t == JFT_U8) {
        ja_cmpi(A, 1, r, 255);
        ja_jcc(A, JCC_A, slow);
    }
}

/* `r` = the BigInt there as a 64-bit integer with (`t` JFT_I64) or without sign; to `slow` when it is none or has other values. */
static void fast_bigint(L *l, int t, int r, int32_t off, uint32_t slow)
{
    JAsm *A = &l->A;
    uint32_t small = ja_label(A), one = ja_label(A), done = ja_label(A);

    ja_ld(A, JSZ_64, r, JR_SP, off);
    ja_opi(A, JA_SHR, 1, JR_S0, r, 48);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_SHORTBIG);
    ja_jcc(A, JCC_EQ, small);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_BIGINT);
    ja_jcc(A, JCC_NE, slow);
    untag(l, JR_S0, r, NULL);
    ja_ld(A, JSZ_32, JR_S1, JR_S0, l->lay->off_big_len);
    ja_ld(A, JSZ_64, r, JR_S0, l->lay->off_big_tab);
    ja_cmpi(A, 0, JR_S1, 1);
    if (t == JFT_I64) {
        ja_jcc(A, JCC_NE, slow);
        ja_jmp(A, done);
    } else {
        ja_jcc(A, JCC_EQ, one);
        /* from 2 to the 63rd on there is a second word for the sign */
        ja_cmpi(A, 0, JR_S1, 2);
        ja_jcc(A, JCC_NE, slow);
        ja_ld(A, JSZ_64, JR_S1, JR_S0, l->lay->off_big_tab + 8);
        ja_cmpi(A, 1, JR_S1, 0);
        ja_jcc(A, JCC_NE, slow);
        ja_jmp(A, done);
    }
    ja_bind(A, small);
    ja_opi(A, JA_SHL, 1, r, r, 16);
    ja_opi(A, JA_SAR, 1, r, r, 16);
    ja_bind(A, one);
    if (t == JFT_U64) {
        ja_cmpi(A, 1, r, 0);
        ja_jcc(A, JCC_LT, slow);
    }
    ja_bind(A, done);
}

/* The object at `off`, which becomes the global object if there is no `this`, comes from the template the function wants. */
static void fast_this(L *l, const JJFast *f, int32_t off, uint32_t slow)
{
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    uint32_t object = ja_label(A), none = ja_label(A), few = ja_label(A);

    ja_ld(A, JSZ_64, JR_S0, JR_SP, off);
    ja_opi(A, JA_SHR, 1, JR_S1, JR_S0, 48);
    ja_cmpi(A, 0, JR_S1, JJ_TAG_OBJECT);
    ja_jcc(A, JCC_EQ, object);
    ja_cmpi(A, 0, JR_S1, JJ_TAG_UNDEFINED);
    ja_jcc(A, JCC_EQ, none);
    ja_cmpi(A, 0, JR_S1, JJ_TAG_NULL);
    ja_jcc(A, JCC_NE, slow);
    ja_bind(A, none);
    load_addr(l, JR_S0, lay->p_global_obj);
    ja_ld(A, JSZ_64, JR_S0, JR_S0, 0);
    ja_st(A, JSZ_64, JR_S0, JR_SP, off);
    ja_bind(A, object);
    if (f->receiver == NULL)
        return;             /* in code for another process, too: an entry whose function has one there is another entry */
    /* the four classes with fields: 0, 1, 4 and 5 from the first one on */
    ob_class(l, JR_S1, JR_S0);
    ja_opi(A, JA_SUB, 0, JR_S1, JR_S1, lay->cls_host);
    ja_opi(A, JA_AND, 0, JR_S1, JR_S1, ~5);
    ja_cmpi(A, 0, JR_S1, 0);
    ja_jcc(A, JCC_NE, slow);
    /* the template is behind the fields, of which there is room for two at least */
    ja_ld(A, JSZ_8, JR_S1, JR_S0, lay->off_host_data);
    ja_opi(A, JA_SUB, 0, JR_S1, JR_S1, 2);
    ja_cmpi(A, 0, JR_S1, 0);
    ja_jcc(A, JCC_GE, few);
    ja_movi(A, JR_S1, 0);
    ja_bind(A, few);
    ja_lea(A, JR_S0, JR_S0, JR_S1, 3, lay->off_host_data + 24);
    ja_ld(A, JSZ_64, JR_S0, JR_S0, 0);
    ja_ld(A, JSZ_32, JR_S1, JR_S0, lay->off_tpl_depth);
    ja_cmpi(A, 0, JR_S1, (int32_t)f->depth);
    ja_jcc(A, JCC_B, slow);
    ja_ld(A, JSZ_64, JR_S0, JR_S0, lay->off_tpl_chain);
    ja_cmpi(A, 1, JR_S0, 0);
    ja_jcc(A, JCC_EQ, slow);
    ja_ld(A, JSZ_64, JR_S0, JR_S0, 8 * (int32_t)f->depth);
    if (l->A.link) {
        load_addr(l, JR_S1, f->receiver_at);
        ja_ld(A, JSZ_64, JR_S1, JR_S1, 0);
    } else {
        load_addr(l, JR_S1, f->receiver);
    }
    ja_cmp(A, 1, JR_S0, JR_S1);
    ja_jcc(A, JCC_NE, slow);
}

/* The result of such an entry, in the register C returns it in, as a value there. */
static void fast_result(L *l, int t)
{
    JAsm *A = &l->A;
    uint32_t done = ja_label(A), real = ja_label(A), number = ja_label(A);

    switch (t) {
    case JFT_VOID:
        load_const(l, JR_RET, JJ_UNDEFINED, 0);
        break;
    case JFT_BOOL: case JFT_U8: case JFT_I32:
        if (t == JFT_I32)
            ja_mov32(A, JR_RET, JR_RET);
        else
            ja_opi(A, JA_AND, 0, JR_RET, JR_RET, 255);
        ja_movi(A, JR_S0, (uint64_t)(t == JFT_BOOL ? JJ_TAG_BOOL : JJ_TAG_INT) << 48);
        ja_op(A, JA_OR, 1, JR_RET, JR_S0, JR_RET);
        break;
    case JFT_U32: case JFT_I64: case JFT_U64:
        if (t == JFT_U32)
            ja_mov32(A, JR_RET, JR_RET);
        ja_sxt(A, JR_S0, JR_RET);
        ja_cmp(A, 1, JR_S0, JR_RET);
        ja_jcc(A, JCC_NE, real);
        if (t == JFT_U64) {
            ja_cmpi(A, 1, JR_RET, 0);
            ja_jcc(A, JCC_LT, real);
        }
        ja_mov32(A, JR_RET, JR_RET);
        ja_movi(A, JR_S0, (uint64_t)JJ_TAG_INT << 48);
        ja_op(A, JA_OR, 1, JR_RET, JR_S0, JR_RET);
        ja_jmp(A, done);
        ja_bind(A, real);
        if (t == JFT_U64) {
            uint32_t low = ja_label(A);

            ja_cmpi(A, 1, JR_RET, 0);
            ja_jcc(A, JCC_GE, low);
            /* half of it, with the lost bit kept for the rounding, and then twice that */
            ja_opi(A, JA_SHR, 1, JR_S0, JR_RET, 1);
            ja_opi(A, JA_AND, 1, JR_RET, JR_RET, 1);
            ja_op(A, JA_OR, 1, JR_S0, JR_S0, JR_RET);
            ja_i2f(A, 1, 0, JR_S0);
            ja_fop(A, JFO_ADD, 0, 0, 0);
            ja_jmp(A, number);
            ja_bind(A, low);
        }
        ja_i2f(A, 1, 0, JR_RET);
        ja_bind(A, number);
        ja_f2g(A, JR_RET, 0);           /* no integer that large is among the doubles stored in another way */
        ja_bind(A, done);
        break;
    default:
        if (t == JFT_F32) {
            ja_f2g(A, JR_S1, 0);
            ja_single(A, 0, JR_S1, 0);
        }
        ja_fjcc(A, JCC_NE, 0, 0, real);
        ja_f2g(A, JR_RET, 0);
        ja_opi(A, JA_SHR, 1, JR_S0, JR_RET, 48);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE);
        ja_jcc(A, JCC_AE, done);
        ja_bind(A, real);
        ja_call_helper(A, JH_BOX_F64);
        ja_bind(A, done);
        break;
    }
}

/* The same for a pointer and for a BigInt. Most become objects, which the engine makes: it may collect then, and the memory may be missing. */
static void fast_boxed(L *l, uint32_t n, int t)
{
    JAsm *A = &l->A;
    uint32_t done = ja_label(A), large = ja_label(A);

    if (t == JFT_PTR) {
        ja_cmpi(A, 1, JR_RET, 0);
        ja_jcc(A, JCC_NE, large);
        load_const(l, JR_RET, JJ_NULL, 0);
    } else {
        /* 48 bits are in the value itself */
        ja_opi(A, JA_SHL, 1, JR_S0, JR_RET, 16);
        ja_opi(A, JA_SAR, 1, JR_S1, JR_S0, 16);
        ja_cmp(A, 1, JR_S1, JR_RET);
        ja_jcc(A, JCC_NE, large);
        if (t == JFT_U64) {
            ja_cmpi(A, 1, JR_RET, 0);
            ja_jcc(A, JCC_LT, large);
        }
        ja_opi(A, JA_SHR, 1, JR_RET, JR_S0, 16);
        ja_movi(A, JR_S0, (uint64_t)JJ_TAG_SHORTBIG << 48);
        ja_op(A, JA_OR, 1, JR_RET, JR_S0, JR_RET);
    }
    ja_jmp(A, done);
    ja_bind(A, large);
    ja_mov(A, arg_regs[1], JR_RET);
    ja_mov(A, arg_regs[0], JR_CTX);
    ja_movi(A, arg_regs[2], (uint64_t)t);
    publish(l, new_site(l, n, 0));
    ja_call_helper(A, JH_FAST_BOX);
    check_exception(l);
    ja_bind(A, done);
}

static LCold *cold(L *l, uint32_t n, int dst, int dst_fp);

/* Call such an entry, with its arguments in their registers. The host sees which context calls, which nearly always is the one it knows already. */
static void fast_enter(L *l, uint32_t n, const JJFast *f, int32_t at)
{
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    LCold *c = cold(l, n, -1, 0);
    uint32_t back;

    if (c == NULL)
        return;
    c->off = at;
    back = c->back;
    load_addr(l, JR_S0, lay->host_state);
    ja_cmpm64(A, JR_CTX, JR_S0, lay->off_hs_ctx);
    ja_jcc(A, JCC_NE, c->in);
    load_addr(l, JR_S0, f->address);
    ja_call_mem(A, JR_S0, 0);
    ja_bind(A, back);
}

/* The same call for a host that knows another context. */
static void fast_cold(L *l, const LCold *c)
{
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    const int32_t state[2] = { lay->off_hs_ctx, lay->off_hs_slot };
    int32_t at = c->off;
    int k;

    for (k = 0; k < 2; k++) {
        ja_ld(A, JSZ_64, JR_S1, JR_S0, state[k]);
        ja_st(A, JSZ_64, JR_S1, JR_SP, at + 16 + 8 * k);
    }
    ja_st(A, JSZ_64, JR_CTX, JR_S0, lay->off_hs_ctx);
    ja_mov(A, JR_S1, JR_CTX);
    ja_opi(A, JA_ADD, 1, JR_S1, JR_S1, lay->off_ctx_host);
    ja_st(A, JSZ_64, JR_S1, JR_S0, lay->off_hs_slot);
    load_addr(l, JR_S0, l->g->in->fasts[jj_at(l->g, c->node)->aux >> 16].address);
    ja_call_mem(A, JR_S0, 0);
    load_addr(l, JR_S0, lay->host_state);
    for (k = 0; k < 2; k++) {
        ja_ld(A, JSZ_64, JR_S1, JR_SP, at + 16 + 8 * k);
        ja_st(A, JSZ_64, JR_S1, JR_S0, state[k]);
    }
    ja_jmp(A, c->back);
}

/* The data of the function and the host's state, for an entry that asks for them. */
static void fast_options(L *l, const JJFast *f, int r, int32_t at)
{
    JAsm *A = &l->A;

    load_addr(l, JR_S0, l->lay->host_state);
    ja_st(A, JSZ_64, JR_S0, JR_SP, at + 48);
    load_addr(l, JR_S0, f->data);
    ja_st(A, JSZ_64, JR_S0, JR_SP, at + 56);
    ja_mov(A, r, JR_SP);
    ja_opi(A, JA_ADD, 1, r, r, at + 48);
}

/* An argument that C wants on the stack: from a general register, and from a double's. */
static void fast_push(L *l, const JJFast *f, uint32_t k, int r)
{
    int t = f->args[k], sz = JSZ_64;

#if defined(__APPLE__) && !JJ_X64
    sz = t == JFT_BOOL || t == JFT_U8 ? JSZ_8 : t == JFT_I32 || t == JFT_U32 || t == JFT_F32 ? JSZ_32 : JSZ_64;
#endif
    if (t == JFT_F32 || t == JFT_F64) {
        ja_f2g(&l->A, JR_S1, r);
        r = JR_S1;
    }
    ja_st(&l->A, sz, r, JR_SP, f->at[k] - JJ_FAST_STACK);
}

/* A call whose values all have the types of the entry, known when it is compiled: numbers and booleans come and go as they are. */
static void fast_sure(L *l, uint32_t n)
{
    static const uint8_t regs[] = JJ_ARG_REGS;
    const JJLayout *lay = l->lay;
    JNode *x = jj_at(l->g, n);
    JAsm *A = &l->A;
    uint32_t *in = jj_inputs(l->g, x), room = x->in[1] - 2, k, nm = 0;
    const JJFast *f = &l->g->in->fasts[x->aux >> 16];
    int32_t vals = f->stack, at = vals + 8 * (int32_t)room;
    PMove m[JJ_MAX_CALL_ARGS + 2];

    int none = (jj_at(l->g, in[1])->type & JT_NULLISH) != 0;

    if (!none)
        ja_st(A, JSZ_64, gp(l, in[1], JR_S1), JR_SP, at);
    for (k = 1; k < f->n; k++) {
        int t = f->args[k], stack = f->at[k] >= JJ_FAST_STACK, r;

        if (t == JFT_VALUE)
            ja_st(A, JSZ_64, gp(l, in[1 + k], JR_S1), JR_SP, vals + 8 * (int32_t)(k - 1));
        if (stack) {
            /* only the scratch registers are free yet */
            switch (t) {
            case JFT_VALUE:
                ja_opi(A, JA_ADD, 1, JR_S1, JR_SP, vals + 8 * (int32_t)(k - 1));
                fast_push(l, f, k, JR_S1);
                break;
            case JFT_OPTIONS:
                fast_options(l, f, JR_S1, at);
                fast_push(l, f, k, JR_S1);
                break;
            case JFT_F64: case JFT_F32:
                r = fpr(l, in[1 + k], JF_S0);
                if (t == JFT_F32) {
                    ja_single(A, 1, JR_S0, r);
                    ja_g2f(A, JF_S0, JR_S0);
                    r = JF_S0;
                }
                fast_push(l, f, k, r);
                break;
            default:
                r = gp(l, in[1 + k], JR_S1);
                if (t == JFT_BOOL)
                    ja_mov32(A, JR_S1, r);
                else
                    ja_sxt(A, JR_S1, r);
                fast_push(l, f, k, JR_S1);
                break;
            }
        } else if (t != JFT_OPTIONS && t != JFT_VALUE) {
            src_of(l, in[1 + k], &m[nm]);
            m[nm].dk = t == JFT_F32 || t == JFT_F64 ? PK_F : PK_G;
            m[nm].d = t == JFT_F32 || t == JFT_F64 ? f->at[k] : regs[f->at[k]];
            nm++;
        }
    }
    parallel(l, m, nm);
    /* a handle is the address of a value; without `this` it is that of the global object, which the context has */
    if (none)
        load_addr(l, regs[0], lay->p_global_obj);
    else
        ja_opi(A, JA_ADD, 1, regs[0], JR_SP, at);
    for (k = 1; k < f->n; k++) {
        int t = f->args[k], r;

        if (f->at[k] >= JJ_FAST_STACK)
            continue;
        r = t == JFT_F32 || t == JFT_F64 ? f->at[k] : regs[f->at[k]];
        if (t == JFT_I64) {
            ja_sxt(A, r, r);
        } else if (t == JFT_BOOL) {
            ja_mov32(A, r, r);
        } else if (t == JFT_F32) {
            ja_single(A, 1, JR_S0, r);
            ja_g2f(A, r, JR_S0);
        } else if (t == JFT_VALUE) {
            ja_opi(A, JA_ADD, 1, r, JR_SP, vals + 8 * (int32_t)(k - 1));
        } else if (t == JFT_OPTIONS) {
            fast_options(l, f, r, at);
        }
    }
    fast_enter(l, n, f, at);
    if (x->rep == R_NONE)
        return;
    if (x->rep == R_F64) {
        if (f->result == JFT_F32) {
            ja_f2g(A, JR_S1, 0);
            ja_single(A, 0, JR_S1, 0);
        }
        fput(l, n, 0);
        return;
    }
    if (x->rep == R_TAG)
        fast_result(l, f->result);
    else if (f->result == JFT_I32)
        ja_mov32(A, JR_RET, JR_RET);
    else
        ja_opi(A, JA_AND, 0, JR_RET, JR_RET, 255);
    gput(l, n, JR_RET);
}

/*
 * A call of a host function through its entry with C types. All values are put where the ordinary call wants them; if one of them does not have its
 * type, that call is made. Below them is what C wants on the stack. Behind the arguments are `this`, the function, what the host's state had (two words, and two that are free), the options
 * (two words), and the strings (two words each). The entry neither runs JS nor throws, so nothing says where this frame is, the host's state neither;
 * only what is made of its result after that may collect. Code for another process finds no address where the function there has another entry.
 */
static void emit_fast(L *l, uint32_t n)
{
    static const uint8_t regs[] = JJ_ARG_REGS;
    const JJLayout *lay = l->lay;
    JNode *x = jj_at(l->g, n);
    JAsm *A = &l->A;
    uint32_t *in = jj_inputs(l->g, x), room = x->in[1] - 2, k, i;
    const JJFast *f = &l->g->in->fasts[x->aux >> 16];
    int32_t vals = f->stack, at = vals + 8 * (int32_t)room, str = at + JJ_FAST_AREA;
    uint32_t slow = ja_label(A), done = ja_label(A), zero = ja_label(A), site;

    for (k = 0; k < room; k++)
        ja_st(A, JSZ_64, gp(l, in[2 + k], JR_S1), JR_SP, vals + 8 * (int32_t)k);
    ja_st(A, JSZ_64, gp(l, in[1], JR_S1), JR_SP, at);
    ja_st(A, JSZ_64, gp(l, in[0], JR_S1), JR_SP, at + 8);

    if (A->link) {
        load_addr(l, JR_S0, f->address);
        ja_ld(A, JSZ_64, JR_S0, JR_S0, 0);
        ja_cmpi(A, 1, JR_S0, 0);
        ja_jcc(A, JCC_EQ, slow);
    }
    fast_this(l, f, at, slow);
    /* first those on the stack, by way of registers that get theirs afterwards */
    for (i = 0; i < 2 * f->n; i++) {
        int t, r, stack;
        int32_t off;

        k = i < f->n ? i : i - f->n;
        stack = f->at[k] >= JJ_FAST_STACK;
        if (stack != (i < f->n))
            continue;
        t = f->args[k];
        r = t == JFT_F32 || t == JFT_F64 ? (stack ? 0 : f->at[k]) : regs[stack ? 0 : f->at[k]];
        off = k == 0 ? at : vals + 8 * (int32_t)(k - 1);
        switch (t) {
        case JFT_VALUE:             /* a handle is the address of a value */
            ja_mov(A, r, JR_SP);
            if (off != 0)
                ja_opi(A, JA_ADD, 1, r, r, off);
            break;
        case JFT_BOOL:
            ja_ld(A, JSZ_64, r, JR_SP, off);
            ja_opi(A, JA_SHR, 1, JR_S0, r, 48);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_BOOL);
            ja_jcc(A, JCC_NE, slow);
            ja_mov32(A, r, r);
            break;
        case JFT_F64: case JFT_F32:
            fast_double(l, r, off, slow);
            if (t == JFT_F32) {
                ja_single(A, 1, JR_S0, r);
                ja_g2f(A, r, JR_S0);
            }
            break;
        case JFT_PTR:
            ja_ld(A, JSZ_64, r, JR_SP, off);
            ja_opi(A, JA_SHR, 1, JR_S0, r, 48);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
            ja_jcc(A, JCC_NE, slow);
            ob_class(l, JR_S0, r);
            ja_cmpi(A, 0, JR_S0, lay->cls_host_data);
            ja_jcc(A, JCC_NE, slow);
            ja_ld(A, JSZ_64, r, r, lay->off_host_data);
            break;
        case JFT_STRING:
            ja_ld(A, JSZ_64, r, JR_SP, off);
            ja_opi(A, JA_SHR, 1, JR_S0, r, 48);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_STRING);
            ja_jcc(A, JCC_NE, slow);
            untag(l, JR_S0, r, NULL);
            ja_testi(A, JSZ_16, JR_S0, lay->off_str_kind, lay->str_other);
            ja_jcc(A, JCC_NE, slow);
            ja_ld(A, JSZ_32, JR_S1, JR_S0, lay->off_str_len);
            ja_cmpi(A, 0, JR_S1, 0);
            ja_jcc(A, JCC_LT, slow);        /* characters of 16 bits */
            ja_opi(A, JA_ADD, 1, JR_S0, JR_S0, lay->str_header);
            ja_st(A, JSZ_64, JR_S0, JR_SP, str);
            ja_st(A, JSZ_64, JR_S1, JR_SP, str + 8);
            ja_mov(A, r, JR_SP);
            ja_opi(A, JA_ADD, 1, r, r, str);
            str += 16;
            break;
        case JFT_OPTIONS:
            fast_options(l, f, r, at);
            break;
        default:
            if (f->bigint && (t == JFT_I64 || t == JFT_U64))
                fast_bigint(l, t, r, off, slow);
            else
                fast_int(l, t, r, off, slow);
            break;
        }
        if (stack)
            fast_push(l, f, k, r);
    }
    fast_enter(l, n, f, at);
    if (JJ_FAST_BOXED(f))
        fast_boxed(l, n, f->result);
    else
        fast_result(l, f->result);
    ja_jmp(A, done);

    ja_bind(A, slow);
    site = new_site(l, n, 0);
    ja_ld(A, JSZ_64, regs[1], JR_SP, at + 8);
    ja_ld(A, JSZ_64, regs[2], JR_SP, at);
    publish(l, site);
    native_body(l, NK_CLASS, (int)room, room, lay->cls_host_fn * lay->class_size + lay->off_class_call, vals);
    check_exception(l);
    native_result(l, zero);
    ja_call_helper(A, JH_ADOPT);
    ja_bind(A, zero);
    ja_bind(A, done);
    gput(l, n, JR_RET);
}
#endif

static void emit_native(L *l, uint32_t n)
{
    const JJLayout *lay = l->lay;
    JNode *x = jj_at(l->g, n);
    JAsm *A = &l->A;
    uint32_t *in = jj_inputs(l->g, x), cnt = x->in[1], k, zero, site, room = cnt - 2;
    int kind = (int)(x->aux & 0xff), argc = (int)(x->aux >> 8 & 0xff);
    int32_t cls = kind == NK_CLASS ? (int32_t)(x->aux >> 16) * lay->class_size + lay->off_class_call : 0;
    PMove m[2];

    for (k = 2; k < cnt; k++)
        ja_st(A, JSZ_64, gp(l, in[k], JR_S1), JR_SP, 8 * (int32_t)(k - 2));
    src_of(l, in[0], &m[0]);
    src_of(l, in[1], &m[1]);
    m[0].dk = m[1].dk = PK_G;
    m[0].d = arg_regs[kind == NK_CLASS ? 1 : 5];
    m[1].d = arg_regs[kind == NK_CLASS ? 2 : 1];
    parallel(l, m, 2);
    site = new_site(l, n, 0);
    if (l->some && kind < 16 && argc < 16 && room < 16) {
        if (kind == NK_CLASS)
            ja_movi(A, JR_S1, (uint64_t)cls);
        ja_movi(A, JR_S0, site);
        ja_call_shared(A, JSK_KEY(JSK_NATIVE, kind | argc << 4 | room << 8, 0, 0));
        ja_jcc(A, JCC_EQ, l->throw_label);
        gput(l, n, JR_RET);
        return;
    }
    zero = ja_label(A);
    publish(l, site);
    native_body(l, kind, argc, room, cls, 0);
    check_exception(l);
    native_result(l, zero);
    ja_call_helper(A, JH_ADOPT);
    ja_bind(A, zero);
    gput(l, n, JR_RET);
}

/* The usual step of a for-in: the object still has the shape the walk began with, the step before was one of the same loop, and the next field has
   a name and is enumerable. The iterator is the first argument, which stays as it is, like those behind it, for the helper. */
/* An addition of the empty string that a constant holds: which of its other operands is the value, counted from 1, or 0. */
static int adds_nothing(L *l, const JNode *x)
{
    const uint32_t *in = jj_inputs(l->g, (JNode *)x);
    const JNode *c;
    int k;

    if (x->aux != JH_BINARY || l->small || l->lay->no_text == NULL || (c = jj_at(l->g, in[2]))->op != J_CONST || l->g->consts.v[c->aux] != REG_BIN_ADD)
        return 0;
    for (k = 0; k < 2; k++) {
        c = jj_at(l->g, in[k]);
        if (c->op == J_CONST && c->rep == R_TAG && l->g->consts.v[c->aux] == ((uint64_t)JJ_TAG_STRING << 48 | (uint64_t)(uintptr_t)l->lay->no_text))
            return 2 - k;
    }
    return 0;
}

static void forin_step(L *l, uint32_t slow, uint32_t done)
{
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    int ev = arg_regs[1], it = arg_regs[4], pin = arg_regs[5], rt = JR_RET, i = arg_regs[JJ_NARG_REGS > 6 ? 6 : 0];
    uint32_t over = ja_label(A);

    ja_mov(A, JR_S0, ev);
    ja_opi(A, JA_SHR, 1, JR_S0, JR_S0, 48);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
    ja_jcc(A, JCC_NE, slow);
    ob_class(l, JR_S0, ev);
    ja_cmpi(A, 0, JR_S0, lay->cls_forin);
    ja_jcc(A, JCC_NE, slow);
    ja_ld(A, JSZ_64, it, ev, lay->off_forin);
    ja_ld(A, JSZ_64, pin, it, lay->off_forin_pin);
    ja_cmpi(A, 1, pin, 0);
    ja_jcc(A, JCC_EQ, slow);
    ja_ld(A, JSZ_64, JR_S0, it, lay->off_forin_obj);
    ob_shape(l, JR_S0, JR_S0);
    ja_cmp(A, 1, JR_S0, pin);
    ja_jcc(A, JCC_NE, slow);
    ja_ld(A, JSZ_64, rt, JR_CTX, lay->off_ctx_rt);
    ja_ld(A, JSZ_64, JR_S0, rt, lay->off_rt_forin_shape);
    ja_cmp(A, 1, JR_S0, pin);
    ja_jcc(A, JCC_NE, slow);
    ja_ld(A, JSZ_32, i, it, lay->off_forin_idx);
    sh_ld(l, JSZ_32, JR_S0, pin, l->lay->off_shape_count);
    ja_cmp(A, 0, i, JR_S0);
    ja_jcc(A, JCC_AE, over);
    /* the fields follow the hash table */
    if (lay->one_head) {
        ja_ld(A, JSZ_64, JR_S1, pin, lay->off_shape_prop);
    } else {
        sh_ld(l, JSZ_32, JR_S0, pin, l->lay->off_shape_mask);
        ja_lea(A, JR_S1, pin, JR_S0, 2, lay->off_shape_table + 4);
    }
    ja_lea(A, JR_S1, JR_S1, i, 3, 0);
    ja_ld(A, JSZ_32, JR_S0, JR_S1, 0);
    ja_ld(A, JSZ_32, JR_S1, JR_S1, 4);
    /* the flags are the top six bits: enumerable, and a plain value */
    ja_opi(A, JA_SHR, 0, JR_S0, JR_S0, 28);
    ja_opi(A, JA_AND, 0, JR_S0, JR_S0, 13);
    ja_cmpi(A, 0, JR_S0, 1);
    ja_jcc(A, JCC_NE, slow);
    ja_cmpi(A, 0, JR_S1, 0);
    ja_jcc(A, JCC_LE, slow);        /* a deleted field, or an index */
    ja_ld(A, JSZ_64, JR_S0, rt, lay->off_rt_atoms);
    ja_ldx(A, JSZ_64, JR_S0, JR_S0, JR_S1);
    ja_ld(A, JSZ_32, pin, JR_S0, lay->off_str_hash);
    ja_opi(A, JA_SHR, 0, pin, pin, 30);
    ja_cmpi(A, 0, pin, 1);
    ja_jcc(A, JCC_NE, slow);
    ja_st(A, JSZ_32, JR_S1, rt, lay->off_rt_forin_atom);
    ja_st(A, JSZ_32, i, rt, lay->off_rt_forin_idx);
    ja_st(A, JSZ_64, JR_S0, rt, lay->off_rt_forin_key);
    ja_opi(A, JA_ADD, 0, i, i, 1);
    ja_st(A, JSZ_32, i, it, lay->off_forin_idx);
    ja_mov(A, it, JR_S0);
    load_addr(l, pin, lay->step_out);
    ja_movi(A, i, JJ_FALSE);
    ja_st(A, JSZ_64, i, pin, 0);
    ja_movi(A, i, (uint64_t)JJ_TAG_STRING << 48);
    ja_op(A, JA_OR, 1, JR_RET, it, i);
    ja_jmp(A, done);
    /* no field is left: the iterator is kept for the next loop, unless there is one already */
    ja_bind(A, over);
    load_addr(l, pin, lay->step_out);
    ja_movi(A, JR_RET, JJ_UNDEFINED);
    ja_ld(A, JSZ_64, JR_S0, pin, 8 * JJ_STEP_REGS);
    ja_cmp(A, 1, JR_S0, JR_RET);
    ja_jcc(A, JCC_NE, slow);
    ja_st(A, JSZ_64, ev, pin, 8 * JJ_STEP_REGS);
    ja_ld(A, JSZ_32, i, ev, -4);
    ja_opi(A, JA_ADD, 0, i, i, 1);
    ja_st(A, JSZ_32, i, ev, -4);
    ja_movi(A, i, JJ_TRUE);
    ja_st(A, JSZ_64, i, pin, 0);
    ja_jmp(A, done);
}

/* One step of a for-of over a Map or a Set, from the record the iterator is at to the next one: jh_map_pair with `pair`, else jh_iter_step. Goes to
   `slow` with the arguments in place for the first and the last step, for records that were deleted, and when it is something else. */
static void map_step(L *l, uint32_t slow, uint32_t done, int pair)
{
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    int it = arg_regs[1], nx = arg_regs[2], data = arg_regs[JJ_NARG_REGS > 6 ? 6 : 0], out = arg_regs[5];
    uint32_t key = ja_label(A);

    ja_opi(A, JA_SHR, 1, JR_S0, it, 48);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
    ja_jcc(A, JCC_NE, slow);
    ja_opi(A, JA_SHR, 1, JR_S0, nx, 48);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
    ja_jcc(A, JCC_NE, slow);
    ob_class(l, JR_S0, it);
    ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, lay->cls_mapit);
    ja_cmpi(A, 0, JR_S0, 1);
    ja_jcc(A, JCC_A, slow);
    ob_class(l, JR_S1, nx);
    ja_cmpi(A, 0, JR_S1, lay->cls_c_fn);
    ja_jcc(A, JCC_NE, slow);
    ja_ld(A, JSZ_16, JR_S1, nx, lay->off_cfn_magic);
    ja_cmp(A, 0, JR_S1, JR_S0);
    ja_jcc(A, JCC_NE, slow);
    load_addr(l, out, lay->step_out);
    ja_ld(A, JSZ_64, JR_S0, nx, lay->off_cfn);
    ja_ld(A, JSZ_64, JR_S1, out, 8 * (JJ_STEP_REGS + JIT_FORIN_SPARES));
    ja_cmp(A, 1, JR_S0, JR_S1);
    ja_jcc(A, JCC_NE, slow);
    ja_ld(A, JSZ_64, data, it, lay->off_mapit);
    ja_ld(A, JSZ_32, JR_S1, data, lay->off_mapit_kind);
    ja_cmpi(A, 0, JR_S1, 2);
    ja_jcc(A, pair ? JCC_NE : JCC_AE, slow);
    ja_ld(A, JSZ_64, JR_RET, data, lay->off_mapit_cur);
    ja_cmpi(A, 1, JR_RET, 0);
    ja_jcc(A, JCC_EQ, slow);
    ja_ld(A, JSZ_64, JR_S1, JR_RET, lay->off_rec_map);
    ja_ld(A, JSZ_64, JR_S0, JR_RET, lay->off_rec_next);
    ja_opi(A, JA_ADD, 1, JR_S1, JR_S1, lay->off_map_records);
    ja_cmp(A, 1, JR_S0, JR_S1);
    ja_jcc(A, JCC_EQ, slow);
    ja_opi(A, JA_SUB, 1, JR_S0, JR_S0, lay->off_rec_link);
    ja_ld(A, JSZ_8, JR_S1, JR_S0, lay->off_rec_empty);
    ja_cmpi(A, 0, JR_S1, 0);
    ja_jcc(A, JCC_NE, slow);
    /* a deleted record is freed by the last one that leaves it */
    ja_ld(A, JSZ_32, JR_S1, JR_RET, lay->off_rec_count);
    ja_cmpi(A, 0, JR_S1, 1);
    ja_jcc(A, JCC_LE, slow);
    ja_opi(A, JA_SUB, 0, JR_S1, JR_S1, 1);
    ja_st(A, JSZ_32, JR_S1, JR_RET, lay->off_rec_count);
    ja_ld(A, JSZ_32, JR_S1, JR_S0, lay->off_rec_count);
    ja_opi(A, JA_ADD, 0, JR_S1, JR_S1, 1);
    ja_st(A, JSZ_32, JR_S1, JR_S0, lay->off_rec_count);
    ja_st(A, JSZ_64, JR_S0, data, lay->off_mapit_cur);
    ja_ld(A, JSZ_64, JR_RET, JR_S0, lay->off_rec_key);
    if (pair) {
        ja_mov(A, JR_S1, JR_RET);
        ja_ld(A, JSZ_16, data, nx, lay->off_cfn_magic);
        ja_cmpi(A, 0, data, 0);
        ja_jcc(A, JCC_NE, key);
        ja_ld(A, JSZ_64, JR_S1, JR_S0, lay->off_rec_value);
        ja_bind(A, key);
        ja_st(A, JSZ_64, JR_S1, out, 0);
        ja_movi(A, JR_S1, JJ_TRUE);
        ja_st(A, JSZ_64, JR_S1, out, 8);
    } else {
        ja_ld(A, JSZ_32, JR_S1, data, lay->off_mapit_kind);
        ja_cmpi(A, 0, JR_S1, 1);
        ja_jcc(A, JCC_NE, key);
        ja_ld(A, JSZ_16, JR_S1, nx, lay->off_cfn_magic);
        ja_cmpi(A, 0, JR_S1, 0);
        ja_jcc(A, JCC_NE, key);
        ja_ld(A, JSZ_64, JR_RET, JR_S0, lay->off_rec_value);
        ja_bind(A, key);
        ja_st(A, JSZ_64, arg_regs[3], out, 0);
        ja_st(A, JSZ_64, it, out, 8);
    }
    ja_jmp(A, done);
}

/* The function that the constant `n` is, when the compiler has read it: it belongs to this realm, and its code is there as long as this one is. */
static const JJFn *const_fn(L *l, uint32_t n)
{
    const JNode *x = jj_at(l->g, n);
    const JJInput *input = l->g->in;
    uint32_t k, i;

    if (x->op != J_CONST || x->rep != R_OBJ || input->link)
        return NULL;
    for (k = 0; k < input->nfobjs; k++)
        if ((uint64_t)(uintptr_t)input->fobjs[k].obj == l->g->consts.v[x->aux])
            for (i = 0; i < input->nfns; i++)
                if (input->fns[i].b == input->fobjs[k].bc)
                    return &input->fns[i];
    return NULL;
}

static void emit_call(L *l, uint32_t n)
{
    JNode *x = jj_at(l->g, n);
    JAsm *A = &l->A;
    uint32_t *in = jj_inputs(l->g, x), cnt = x->in[1], k, site, inregs = cnt, done = JN_NONE;
    PMove m[8];
    int window = jj_windowed(x), shared, plus = x->op == J_CALL_H || x->op == J_CALL_P ? adds_nothing(l, x) : 0;
    uint32_t own = l->some ? own_routine(l, n) : 0;

    if (window || x->op == J_CALL_JIT) {
        /* the memory part first: it only reads */
        for (k = 2; k < cnt; k++) {
            int r = gp(l, in[k], JR_S1);
            ja_st(A, JSZ_64, r, JR_SP, 8 * (int32_t)(k - 2));
        }
        inregs = cnt < 2 ? cnt : 2;
    }
    if (inregs + 1 > JJ_NARG_REGS || inregs > 7) {
        lfail(l);
        return;
    }
    for (k = 0; k < inregs; k++) {
        src_of(l, in[k], &m[k]);
        m[k].dk = PK_G;
        m[k].d = arg_regs[x->op == J_CALL_JIT ? k : k + 1];
    }
    parallel(l, m, inregs);
    site = new_site(l, n, 0);
    if (site >= JSK_CALL_SITES || cnt >= 256)
        own = 0;
    shared = own != 0 || (l->few && x->op != J_CALL_JIT && site < JSK_CALL_SITES && cnt < 256);
    if (!shared || (!l->small && !own && ((x->op == J_CALL_H && (x->aux == JH_FOR_IN_NEXT || x->aux == JH_GET_NAMED || x->aux == JH_HAS_OWN || x->aux == JH_MAP_PAIR || x->aux == JH_MAP_STEP)) || x->op == J_CALL_D || plus)))
        publish(l, site);
    if (x->op == J_CALL_H && x->aux == JH_FOR_IN_NEXT && !l->small) {
        uint32_t slow = ja_label(A);

        done = ja_label(A);
        forin_step(l, slow, done);
        ja_bind(A, slow);
    }
    if (x->op == J_CALL_H && (x->aux == JH_MAP_PAIR || x->aux == JH_MAP_STEP) && !l->small) {
        uint32_t slow = ja_label(A);

        done = ja_label(A);
        map_step(l, slow, done, x->aux == JH_MAP_PAIR);
        ja_bind(A, slow);
    }
    if (plus) {
        /* `"" + v` of a string is that string */
        uint32_t slow = ja_label(A);

        done = ja_label(A);
        ja_mov(A, JR_S0, arg_regs[plus]);
        ja_opi(A, JA_SHR, 1, JR_S0, JR_S0, 48);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_STRING);
        ja_jcc(A, JCC_NE, slow);
        ja_mov(A, JR_RET, arg_regs[plus]);
        ja_jmp(A, done);
        ja_bind(A, slow);
    }
    if (x->op == J_CALL_H && (x->aux == JH_GET_NAMED || x->aux == JH_HAS_OWN) && !l->small) {
        /* `o[k]` and `has.call(o, k)` in a for-in loop: `k` is the name that the loop is at, and `o` has the shape of the object the loop is over */
        const JJLayout *lay = l->lay;
        uint32_t slow = ja_label(A);
        int o = arg_regs[1], has = x->aux == JH_HAS_OWN, a = arg_regs[has ? 5 : 3], b = arg_regs[4], f = arg_regs[3];

        done = ja_label(A);
        if (jj_at(l->g, in[0])->type & ~JT_OBJ) {
            ja_mov(A, JR_S0, o);
            ja_opi(A, JA_SHR, 1, JR_S0, JR_S0, 48);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
            ja_jcc(A, JCC_NE, slow);
        }
        if (has) {
            if (jj_at(l->g, in[2])->type & ~JT_OBJ) {
                ja_mov(A, JR_S0, f);
                ja_opi(A, JA_SHR, 1, JR_S0, JR_S0, 48);
                ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
                ja_jcc(A, JCC_NE, slow);
            }
            ob_class(l, JR_S0, f);
            ja_cmpi(A, 0, JR_S0, lay->cls_c_fn);
            ja_jcc(A, JCC_NE, slow);
            load_addr(l, b, lay->step_out);
            ja_ld(A, JSZ_64, b, b, 8 * (JJ_STEP_REGS + JIT_FORIN_SPARES + 1));
            ja_ld(A, JSZ_64, JR_S0, f, lay->off_cfn);
            ja_cmp(A, 1, JR_S0, b);
            ja_jcc(A, JCC_NE, slow);
        }
        ja_ld(A, JSZ_64, a, JR_CTX, lay->off_ctx_rt);
        ob_shape(l, JR_S0, o);
        ja_ld(A, JSZ_64, b, a, lay->off_rt_forin_shape);
        ja_cmp(A, 1, JR_S0, b);
        ja_jcc(A, JCC_NE, slow);
        ja_ld(A, JSZ_64, b, a, lay->off_rt_forin_key);
        ja_movi(A, JR_S0, (uint64_t)JJ_TAG_STRING << 48);
        ja_op(A, JA_OR, 1, b, b, JR_S0);
        ja_cmp(A, 1, b, arg_regs[2]);
        ja_jcc(A, JCC_NE, slow);
        if (has) {
            ja_movi(A, JR_RET, JJ_TRUE);
        } else {
            ja_ld(A, JSZ_32, b, a, lay->off_rt_forin_idx);
            ob_shape(l, JR_S0, o);
            sh_ld(l, JSZ_16, a, JR_S0, lay->off_shape_at);
            ja_opi(A, JA_AND, 0, JR_S0, a, 1);
            ja_cmpi(A, 0, JR_S0, 0);
            ja_jcc(A, JCC_NE, slow);
#if QJS_FIELD4
            {
                uint32_t wide = ja_label(A);

                ja_tsti(A, a, 2);
                ja_jcc(A, JCC_EQ, wide);
                ja_op(A, JA_ADD, 1, JR_S0, a, o);
                ja_opi(A, JA_SHL, 0, b, b, 2);
                ja_op(A, JA_ADD, 1, JR_S0, JR_S0, b);
                ja_ld(A, JSZ_32, JR_RET, JR_S0, -2);
                word_value(l, JR_RET, JR_S0);
                ja_jmp(A, done);
                ja_bind(A, wide);
            }
#endif
            ja_op(A, JA_ADD, 1, JR_S0, a, o);
            ja_ldx(A, JSZ_64, JR_RET, JR_S0, b);
        }
        ja_jmp(A, done);
        ja_bind(A, slow);
    }
    if (x->op == J_CALL_D && !l->small && !own) {
        /* any function with code that does not count its arguments is entered from here */
        const JJLayout *lay = l->lay;
        uint32_t slow = ja_label(A), given = cnt - 2, pad = given < JJ_PAD_ARGS ? ja_label(A) : slow, full = ja_label(A);

        const JJFn *kf = const_fn(l, in[0]);

        done = ja_label(A);
        if (kf != NULL && kf->nargs <= (given > JJ_PAD_ARGS ? given : JJ_PAD_ARGS)) {
            if (kf->nargs > given)
                ja_movi(A, JR_S1, JJ_UNDEFINED);
            for (k = given; k < kf->nargs; k++)
                ja_st(A, JSZ_64, JR_S1, JR_SP, 8 * (int32_t)k);
            load_addr(l, JR_S0, kf->b);
            ja_ld(A, JSZ_64, JR_S1, JR_S0, lay->off_bc_jitany);
            ja_cmpi(A, 1, JR_S1, 0);
            ja_jcc(A, JCC_EQ, slow);
            goto enter;
        }
        if (jj_at(l->g, in[0])->type & ~JT_OBJ) {
            ja_mov(A, JR_S0, arg_regs[1]);
            ja_opi(A, JA_SHR, 1, JR_S0, JR_S0, 48);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
            ja_jcc(A, JCC_NE, slow);
        }
        ob_class(l, JR_S0, arg_regs[1]);
        ja_cmpi(A, 0, JR_S0, lay->cls_bytecode_fn);
        ja_jcc(A, JCC_NE, slow);
        ja_ld(A, JSZ_64, JR_S0, arg_regs[1], lay->off_fn_bc);
        ja_ld(A, JSZ_64, JR_S1, JR_S0, lay->off_bc_jitany);
        ja_cmpi(A, 1, JR_S1, 0);
        ja_jcc(A, JCC_EQ, slow);
        ja_ld(A, JSZ_16, JR_S1, JR_S0, lay->off_bc_nargs);
        ja_cmpi(A, 0, JR_S1, (int32_t)given);
        ja_jcc(A, JCC_A, pad);
        ja_bind(A, full);
        ja_ld(A, JSZ_64, JR_S1, JR_S0, lay->off_bc_realm);
        ja_cmp(A, 1, JR_S1, JR_CTX);
        ja_jcc(A, JCC_NE, slow);
    enter:
        ja_mov(A, arg_regs[0], arg_regs[1]);
        ja_mov(A, arg_regs[1], arg_regs[2]);
        ja_call_mem(A, JR_S0, lay->off_bc_jitany);
        ja_jmp(A, done);
        if (given < JJ_PAD_ARGS && kf == NULL) {
            /* the area for arguments always has room for them */
            ja_bind(A, pad);
            ja_cmpi(A, 0, JR_S1, JJ_PAD_ARGS);
            ja_jcc(A, JCC_A, slow);
            ja_movi(A, JR_S1, JJ_UNDEFINED);
            for (k = given; k < JJ_PAD_ARGS; k++)
                ja_st(A, JSZ_64, JR_S1, JR_SP, 8 * (int32_t)k);
            ja_jmp(A, full);
        }
        ja_bind(A, slow);
    }
    if (x->op == J_CALL_JIT) {
        load_const(l, JR_S0, l->g->consts.v[x->aux], 0);
        ja_call_mem(A, JR_S0, l->lay->off_bc_jitnat);
    } else if (shared) {
        ja_movi(A, JR_S0, site | (window ? (cnt - 2) * (uint64_t)JSK_CALL_SITES : 0));
        ja_call_shared(A, own ? own : JSK_KEY(JSK_CALL, x->aux, window != 0, 0));
        if (done == JN_NONE && own >> 24 != JSK_DIRECT) {
            ja_jcc(A, JCC_EQ, l->throw_label);  /* the routine compared the result */
            if (x->rep != R_NONE)
                gput(l, n, JR_RET);
            return;
        }
    } else {
        if (window) {
            ja_mov(A, arg_regs[3], JR_SP);
            ja_movi(A, arg_regs[4], cnt - 2);
        }
        ja_mov(A, arg_regs[0], JR_CTX);
        ja_call_helper(A, (int)x->aux);
    }
    if (done != JN_NONE)
        ja_bind(A, done);
    check_exception(l);
    if (x->rep != R_NONE)
        gput(l, n, JR_RET);
}

/* ---- cold stubs ---- */

/* Register a stub for the current node. The code jumps to `in`; the stub comes back at `back`, which the caller binds. */
/* Turns of a loop between two looks at whether something waits, where its counter says when (polls_by_counter): fewer when it leaves values to be
   freed later. Powers of two. */
#define POLL_TURNS 64
#define POLL_TURNS_PARK 16

static LCold *cold(L *l, uint32_t n, int dst, int dst_fp)
{
    LCold c;
    uint32_t i;

    memset(&c, 0, sizeof(c));
    c.node = n;
    c.t = c.f = c.last = c.less = JN_NONE;
    c.in = ja_label(&l->A);
    c.back = ja_label(&l->A);
    c.site = JN_NONE;
    c.dst = dst;
    /* what lives on behind the node, and its operands, which the stub reads from their places */
    for (i = 0; i < l->nact; i++) {
        uint32_t v = l->act[i];
        JLoc *o = &l->al->loc[v];

        if (o->start >= l->pos)
            continue;
        if (o->end <= l->pos || o->reg == JJ_NOREG)
            continue;
        if (o->fp)
            c.fsave |= 1u << o->reg;
        else
            c.gsave |= 1u << o->reg;
    }
    if (dst >= 0) {
        if (dst_fp)
            c.fsave &= ~(1u << dst);
        else
            c.gsave &= ~(1u << dst);
    }
    if (!jj_push(l->g->a, &l->colds, c)) {
        lfail(l);
        return NULL;
    }
    return &l->colds.v[l->colds.n - 1];
}

static void save_regs(L *l, uint32_t g, uint32_t f, int restore)
{
    int r;

    for (r = 0; r < 32; r++) {
        if (g >> r & 1) {
            if (restore)
                ja_ld(&l->A, JSZ_64, r, JR_SLOT, slot_off(l, (int32_t)save_g(l, r)));
            else
                ja_st(&l->A, JSZ_64, r, JR_SLOT, slot_off(l, (int32_t)save_g(l, r)));
        }
        if (f >> r & 1) {
            if (restore)
                ja_fld(&l->A, r, JR_SLOT, slot_off(l, (int32_t)save_f(l, r)));
            else
                ja_fst(&l->A, r, JR_SLOT, slot_off(l, (int32_t)save_f(l, r)));
        }
    }
}

static void place_of(L *l, const JNode *x, int *base, int *idx, int32_t *off);
static int elem_at(L *l, uint32_t n, int32_t *off);
static void tag_of(L *l, int d, int v);

static void whole_int(L *l, int d, int a, uint32_t ex);

/* A store whose old value had its last count: when that is an object that waits already for being looked at, the store goes on in its place. */
static void old_waits(L *l, LCold *c)
{
    JAsm *A = &l->A;
    uint32_t no;

    if (c->less == JN_NONE)
        return;
    no = ja_label(A);
    if (is_narrow_store(jj_at(l->g, c->node))) {
        ja_ld(A, JSZ_32, JR_S0, JR_S1, c->off);
        ja_opi(A, JA_AND, 0, JR_S0, JR_S0, 7);
        ja_cmpi(A, 0, JR_S0, 0);
    } else {
        if (c->idx >= 0)
            ja_ldx(A, JSZ_64, JR_S0, JR_S1, c->idx);
        else
            ja_ld(A, JSZ_64, JR_S0, JR_S1, c->off);
        ja_opi(A, JA_SHR, 1, JR_S0, JR_S0, 48);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
    }
    ja_jcc(A, JCC_NE, no);
    ob_if_parked(l, c->old, c->less);
    ja_bind(A, no);
}

/* The word for a call of a helper that keeps the registers, and which operand has to be put into the second scratch register. 0: it does not fit. */
static int keep_word(L *l, const uint32_t *in, uint32_t n, uint32_t aux, uint32_t *pw, uint32_t *paway)
{
    uint32_t w = JK_AUX(aux), i, away = JN_NONE;

    if (l->g->cabi || aux > JK_AUX_MAX)
        return 0;
    for (i = 0; i < n; i++) {
        const JNode *x = jj_at(l->g, in[i]);
        const JLoc *o = &l->al->loc[in[i]];

        if (!jj_is_const(x) && o->reg != JJ_NOREG && !o->fp && (ALL_GPR >> o->reg & 1) && rank_of(ALL_GPR, o->reg) < JK_S1) {
            w |= JK_ARG(i, rank_of(ALL_GPR, o->reg));
        } else if (away == JN_NONE || away == in[i]) {
            away = in[i];
            w |= JK_ARG(i, JK_S1);
        } else {
            return 0;
        }
    }
    *pw = w;
    *paway = away;
    return 1;
}

/*
 * Call a helper that keeps the registers (JK_ARG). At most one operand may be somewhere else than in a general register: it goes through the second
 * scratch register, where the result comes back too. 0, and nothing emitted, when the call does not fit.
 */
static int keep_call(L *l, int helper, const uint32_t *in, uint32_t n, uint32_t aux, uint32_t fsave)
{
    uint32_t w, away;

    if (l->few && helper == JH_K_SEQ && !l->g->cabi && aux < 2 && jj_at(l->g, in[0])->rep != R_WORD) {
        ja_mov(&l->A, JR_S0, gp(l, in[0], JR_S0));
        ja_mov(&l->A, JR_S1, gp(l, in[1], JR_S1));
        ja_call_shared(&l->A, JSK_KEY(JSK_SEQ, 0, aux, (fsave & ALL_FPR) != 0));
        return 1;
    }
    if (!keep_word(l, in, n, aux, &w, &away))
        return 0;
    if (away != JN_NONE)
        ja_mov(&l->A, JR_S1, gp(l, away, JR_S1));
    if (l->few && (aux & JK_LAST) == 0 && (helper != JH_K_STORE_ELEM || aux == JK_HOLE)) {
        int kind = helper == JH_K_STORE_SLOT ? JSK_STORE_SLOT : helper == JH_K_STORE_ELEM ? JSK_STORE_ELEM : helper == JH_K_GROW ? JSK_GROW :
                   helper == JH_K_TRUTHY ? JSK_TRUTHY : helper == JH_K_SEQ && jj_at(l->g, in[0])->rep != R_WORD ? JSK_SEQ : -1, fp = (fsave & ALL_FPR) != 0;

        if (kind == JSK_STORE_SLOT) {
            ja_movi(&l->A, JR_S0, w | (fp ? JK_FP : 0));        /* it says which field */
            aux = fp = 0;
        }
        if (kind >= 0) {
            ja_call_shared(&l->A, JSK_KEY(kind, w & 0xfff, aux, fp));
            return 1;
        }
    }
    ja_movi(&l->A, JR_S0, w | (fsave & ALL_FPR ? JK_FP : 0));
    ja_call_keep(&l->A, helper);
    return 1;
}
/* The property has been read of an object with this shape before, wherever: js_look, as far as it finds a value. Goes on behind this when not. */
static void slot_looked(L *l, LCold *c, const JNode *x)
{
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    uint32_t slow = ja_label(A), plain = ja_label(A), own = ja_label(A), none = ja_label(A), away = ja_label(A), have = ja_label(A), words = QJS_FIELD4 ? ja_label(A) : slow;
    uint32_t atom = (uint32_t)l->g->consts.v[jj_at(l->g, x->in[1])->aux];
    int a, k;

    /* the entry js_look_slot names, 32 bytes each */
    a = gp(l, x->in[0], JR_S1);
    ob_shape(l, JR_S0, a);
    if (A->link) {
        sh_ld(l, JSZ_32, JR_S0, JR_S0, l->lay->off_shape_hash);
        a = gp(l, x->in[1], JR_S1);
        ja_opi(A, JA_MUL, 0, JR_S1, a, (int32_t)JJ_LOOK_NAME);
        ja_op(A, JA_XOR, 0, JR_S1, JR_S1, JR_S0);
    } else {
        sh_ld(l, JSZ_32, JR_S1, JR_S0, l->lay->off_shape_hash);
        ja_opi(A, JA_XOR, 0, JR_S1, JR_S1, (int32_t)(atom * JJ_LOOK_NAME));
    }
    ja_opi(A, JA_SHR, 0, JR_S1, JR_S1, 32 - JJ_LOOK_BITS);
    ja_opi(A, JA_SHL, 0, JR_S1, JR_S1, 5);
    ja_ld(A, JSZ_64, JR_S0, JR_CTX, lay->off_ctx_rt);
    ja_ld(A, JSZ_64, JR_S0, JR_S0, lay->off_rt_look);
    ja_cmpi(A, 1, JR_S0, 0);
    ja_jcc(A, JCC_EQ, slow);
    ja_op(A, JA_ADD, 1, JR_S1, JR_S1, JR_S0);
    a = gp(l, x->in[0], JR_S0);
    ob_shape(l, JR_S0, a);
    ja_cmpm64(A, JR_S0, JR_S1, 0);
    ja_jcc(A, JCC_NE, slow);
    a = gp(l, x->in[1], JR_S0);
    ja_cmpm32(A, a, JR_S1, 16);
    ja_jcc(A, JCC_NE, slow);
    ja_ld(A, JSZ_64, JR_S0, JR_CTX, lay->off_ctx_rt);
    ja_ld(A, JSZ_32, JR_S0, JR_S0, lay->off_rt_chain);
    ja_cmpm32(A, JR_S0, JR_S1, 20);
    ja_jcc(A, JCC_NE, slow);
    a = gp(l, x->in[0], JR_S0);
    ob_class(l, JR_S0, a);
    ja_cmpi(A, 0, JR_S0, lay->cls_array);
    ja_jcc(A, JCC_EQ, plain);
    a = gp(l, x->in[0], JR_S0);
    ob_test(l, a, JJ_FLAG_EXOTIC);
    ja_jcc(A, JCC_NE, slow);
    ja_bind(A, plain);
    ja_ld(A, JSZ_8, JR_S0, JR_S1, 28);
    ja_cmpi(A, 0, JR_S0, JJ_LOOK_GETTER);
    ja_jcc(A, JCC_EQ, slow);
    ja_jcc(A, JCC_A, none);
    ja_ld(A, JSZ_8, JR_S0, JR_S1, 29);
    ja_cmpi(A, 0, JR_S0, 1);
    ja_jcc(A, JCC_A, words);
    ja_jcc(A, JCC_EQ, away);
    for (k = 0; k < 2; k++) {
        if (k == 1) {
            ja_bind(A, away);
            own = ja_label(A);
        }
        ja_ld(A, JSZ_64, JR_S0, JR_S1, 8);
        ja_cmpi(A, 1, JR_S0, 0);
        ja_jcc(A, JCC_NE, own);
        a = gp(l, x->in[0], JR_S0);
        if (a != JR_S0)
            ja_mov(A, JR_S0, a);
        ja_bind(A, own);
        if (k == 1)
            ob_props(l, JR_S0, JR_S0, JJ_AWAY);
        ja_ld(A, JSZ_16, JR_S1, JR_S1, 30);
        ja_ldx(A, JSZ_64, JR_S1, JR_S0, JR_S1);
        if (k == 0)
            ja_jmp(A, have);
    }
    ja_bind(A, have);
    tag_of(l, JR_S0, JR_S1);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_UNINIT);
    ja_jcc(A, JCC_EQ, slow);
    ja_mov(A, c->dst, JR_S1);
    ja_jmp(A, c->back);
    ja_bind(A, none);
    ja_movi(A, c->dst, JJ_UNDEFINED);
    ja_jmp(A, c->back);
#if QJS_FIELD4
    ja_bind(A, words);
    ja_cmpi(A, 0, JR_S0, 3);
    ja_jcc(A, JCC_NE, slow);
    own = ja_label(A);
    ja_ld(A, JSZ_64, JR_S0, JR_S1, 8);
    ja_cmpi(A, 1, JR_S0, 0);
    ja_jcc(A, JCC_NE, own);
    ja_mov(A, JR_S0, gp(l, x->in[0], JR_S0));
    ja_bind(A, own);
    ja_ld(A, JSZ_16, JR_S1, JR_S1, 30);
    ja_ldx(A, JSZ_32, JR_S1, JR_S0, JR_S1);
    word_value(l, JR_S1, JR_S0);
    ja_jmp(A, have);
#endif
    ja_bind(A, slow);
}

/* The array has no element there. It reads as undefined when nothing on the way up has one either: the array's prototype is the realm's
   Array.prototype, which is still an array without elements. Goes on behind this when that is not so. */
static void elem_absent(L *l, LCold *c, const JNode *x)
{
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    uint32_t slow = ja_label(A);

    ja_cmpi(A, 0, gp(l, x->in[1], JR_S1), 0);
    ja_jcc(A, JCC_LT, slow);                    /* the name of an ordinary property */
    ob_shape(l, JR_S0, gp(l, x->in[0], JR_S1));
    sh_ld(l, JSZ_64, JR_S0, JR_S0, l->lay->off_shape_proto);
    ja_ld(A, JSZ_64, JR_S1, JR_CTX, lay->off_ctx_array_shape);
    ja_cmpm64(A, JR_S0, JR_S1, lay->off_shape_proto);
    ja_jcc(A, JCC_NE, slow);
    ja_testi(A, JSZ_8, JR_CTX, lay->off_ctx_std, lay->std_mask);
    ja_jcc(A, JCC_EQ, slow);
    ob_test_fast(l, JR_S0);
    ja_jcc(A, JCC_EQ, slow);
    ja_cmpmi32(A, JR_S0, lay->off_arr_count, 0);
    ja_jcc(A, JCC_NE, slow);
    if (c->dst >= 0)
        ja_movi(A, c->dst, x->aux ? JJ_FALSE : JJ_UNDEFINED);
    ja_jmp(A, c->back);
    ja_bind(A, slow);
}

/* The characters of a joined string `v` that was made flat before are read from it; its tag was tested. Any other one goes on below. */
static void rope_made_flat(L *l, const LCold *c, uint32_t v)
{
    JAsm *A = &l->A;
    uint32_t other = ja_label(A);

    untag(l, JR_S1, gp(l, v, JR_S1), NULL);
    ja_ld(A, JSZ_8, JR_S0, JR_S1, l->lay->off_rope_depth);
    ja_cmpi(A, 0, JR_S0, 0);
    ja_jcc(A, JCC_NE, other);
    ja_ld(A, JSZ_64, c->dst, JR_S1, l->lay->off_rope_left);
    ja_jmp(A, c->back);
    ja_bind(A, other);
}

/* The seldom taken part of an operation through such a helper. */
static int keep_cold(L *l, LCold *c, const JNode *x, int here)
{
    JAsm *A = &l->A;
    uint32_t f = c->fsave & JJ_FPR_CALLER, leave = JN_NONE;
    int cc = JCC_EQ;

    switch (x->op) {
    case J_POLL:
        if (l->g->cabi || c->site > JK_SITE_MAX)
            return 0;
        if (x->in[0] != JN_NONE) {
            /* the turns since the last time, at once */
            ja_addm32(A, JR_CTX, x->aux ? l->lay->off_ctx_tick : l->lay->off_ctx_counter, -(x->aux ? POLL_TURNS_PARK : POLL_TURNS));
            ja_jcc(A, JCC_GT, c->back);
        }
        ja_movi(A, JR_S0, c->site | (x->aux ? JK_TICK : 0) | (c->fsave ? JK_FP : 0));
        ja_call_keep(A, JH_K_POLL);
        ja_jcc(A, JCC_NE, c->exit);
        ja_jmp(A, c->back);
        return 1;
    case J_UNBOX_I32:
        if (l->g->cabi)
            return 0;
        ja_mov(A, JR_S1, gp(l, x->in[0], JR_S1));
        ja_call_keep(A, x->aux ? JH_K_WIDE : JH_K_WHOLE);
        ja_jcc(A, JCC_NE, c->exit);
        ja_mov32(A, c->dst, JR_S1);
        ja_jmp(A, c->back);
        return 1;
    case J_STORE_SLOT:
        if (c->last != JN_NONE) {
            keep_call(l, JH_K_STORE_SLOT, x->in, 2, slot_no(x->aux), f);
            ja_jmp(A, c->back);
            ja_bind(A, c->last);
            old_waits(l, c);
            keep_call(l, JH_K_STORE_SLOT, x->in, 2, slot_no(x->aux) | JK_LAST, f);
            break;
        }
        if (slot_no(x->aux) == ~0u || !keep_call(l, JH_K_STORE_SLOT, x->in, 2, slot_no(x->aux), f))
            return 0;
        break;
    case J_STORE_ELEM:
        if (c->last != JN_NONE) {
            keep_call(l, JH_K_STORE_ELEM, x->in, 3, 0, f);
            ja_jmp(A, c->back);
            ja_bind(A, c->last);
            old_waits(l, c);
            keep_call(l, JH_K_STORE_ELEM, x->in, 3, JK_LAST, f);
            break;
        }
        if (!keep_call(l, JH_K_STORE_ELEM, x->in, 3, here ? JK_HOLE : 0, f))
            return 0;
        if (here) {
            leave = c->exit;
            cc = JCC_NE;
        }
        break;
    case J_STORE_VAR:
        if (!keep_call(l, JH_K_SET_VAR, x->in, 2, x->aux, f))
            return 0;
        break;
    case J_SEQ:
        if ((here && jj_at(l->g, x->in[0])->rep == R_WORD) || !keep_call(l, JH_K_SEQ, x->in, 2, x->aux, f))
            return 0;
        break;
    case J_LEQ:
        if (!keep_call(l, JH_K_LEQ, x->in, 2, x->aux, f))
            return 0;
        leave = c->exit;
        cc = JCC_LT;
        break;
    case J_TRUTHY:
        if (!here) {
            /* a string is true unless it is empty; what was compared last is still in the first scratch register */
            uint32_t slow = ja_label(A);

            if (jj_at(l->g, x->in[0])->rep == R_WORD) {
                ja_opi(A, JA_AND, 0, JR_S0, gp(l, x->in[0], JR_S1), 7);
                ja_cmpi(A, 0, JR_S0, 2);
            } else {
                if (jj_at(l->g, x->in[0])->type & JT_DBL) {
                    /* a double is true unless it is 0; NaN, and the few that are not stored as they are, go to the engine */
                    const uint32_t other = ja_label(A);
                    const int v = gp(l, x->in[0], JR_S1);

                    ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE - JJ_TAG_INT);
                    ja_jcc(A, JCC_LT, other);
                    ja_g2f(A, JF_S0, v);
                    ja_fjcc(A, JCC_NE, JF_S0, JF_S0, slow);
                    ja_op(A, JA_ADD, 1, JR_S0, v, v);
                    ja_cmpi(A, 1, JR_S0, 0);
                    if (c->t != JN_NONE) {
                        ja_jcc(A, JCC_NE, c->t);
                        ja_jmp(A, c->f);
                    } else {
                        ja_setcc(A, JCC_NE, c->dst);
                        ja_jmp(A, c->back);
                    }
                    ja_bind(A, other);
                }
                ja_cmpi(A, 0, JR_S0, JJ_TAG_STRING - JJ_TAG_INT);
            }
            ja_jcc(A, JCC_NE, slow);
            untag(l, JR_S0, gp(l, x->in[0], JR_S1), jj_at(l->g, x->in[0])->rep == R_WORD ? jj_at(l->g, x->in[0]) : NULL);
            ja_testi(A, JSZ_32, JR_S0, l->lay->off_str_len, 0x7fffffff);
            if (c->t != JN_NONE) {
                ja_jcc(A, JCC_NE, c->t);
                ja_jmp(A, c->f);
            } else {
                ja_setcc(A, JCC_NE, c->dst);
                ja_jmp(A, c->back);
            }
            ja_bind(A, slow);
        }
        if (!keep_call(l, JH_K_TRUTHY, x->in, 1, 0, f))
            return 0;
        break;
    case J_TYPEOF:
        if (!keep_call(l, JH_K_TYPEOF, x->in, 1, 0, f))
            return 0;
        break;
    case J_TYPEOF_IS:
        if (!keep_call(l, JH_K_TYPEOF_IS, x->in, 1, x->aux, f))
            return 0;
        break;
    case J_CHECK_FLAT:
        /* the tag is in the first scratch register: only a string of parts can be made one of characters */
        if (l->g->cabi || x->aux > JK_AUX_MAX)
            return 0;
        ja_cmpi(A, 0, JR_S0, JJ_TAG_ROPE);
        ja_jcc(A, JCC_NE, c->exit);
        rope_made_flat(l, c, x->in[0]);
        keep_call(l, JH_K_FLAT, x->in, 1, x->aux, f);
        leave = c->exit;
        break;
    case J_NAME:
        if (!keep_call(l, JH_K_FLAT, x->in, 1, JK_NAME, f))
            return 0;
        break;
    case J_GROW: case J_ELEM_OR: case J_SLOT_OR:
        if (x->op == J_ELEM_OR && c->asked)
            elem_absent(l, c, x);
        if (x->op == J_ELEM_OR && x->aux != 0)
            return 0;
        if (x->op == J_SLOT_OR && !here && c->dst >= 0 && !l->few && !l->g->cabi && jj_is_const(jj_at(l->g, x->in[1])))
            slot_looked(l, c, x);
        if (!keep_call(l, x->op == J_GROW ? JH_K_GROW : x->op == J_ELEM_OR ? JH_K_ELEM_OR : JH_K_SLOT_OR, x->in, 2, x->op == J_GROW ? x->aux : 0, f))
            return 0;
        leave = c->exit;
        break;
    default:
        return 0;
    }
    if (c->t != JN_NONE) {
        if (here && c->t == l->nextlab) {
            ja_jcc(A, JCC_EQ, c->f);
        } else {
            ja_jcc(A, JCC_NE, c->t);
            if (!here || c->f != l->nextlab)
                ja_jmp(A, c->f);
        }
        return 1;
    }
    if (leave != JN_NONE)
        ja_jcc(A, cc, leave);
    if (c->dst >= 0 && (x->op == J_TYPEOF || x->op == J_NAME || x->op == J_CHECK_FLAT || x->op == J_ELEM_OR || x->op == J_SLOT_OR))
        ja_mov(A, c->dst, JR_S1);
    else if (c->dst >= 0)
        ja_mov32(A, c->dst, JR_S1);
    if (!here)
        ja_jmp(A, c->back);
    return 1;
}

/* The whole operation through it, where the code seldom comes. `ex`: how it leaves the code, for one that can. */
static int keep_here(L *l, uint32_t n, int dst, uint32_t t, uint32_t f, uint32_t ex)
{
    LCold c;

    memset(&c, 0, sizeof(c));
    c.node = n;
    c.dst = dst;
    c.t = t;
    c.f = f;
    c.exit = ex;
    c.last = c.less = JN_NONE;
    c.fsave = l->live_f;
    return keep_cold(l, &c, jj_at(l->g, n), 1);
}

static void both_names(L *l);

/* Two words that are not the same: only strings can be equal, when they have the same length and are not both names. Goes on behind this for those. */
static void words_differ(L *l, LCold *c, const JNode *x)
{
    JAsm *A = &l->A;
    const uint32_t not_same = ja_label(A), ask = ja_label(A);
    const int a = gp(l, x->in[0], JR_S0), d = c->dst;
    int b;

    /* a string has 2 in the lowest three bits, one made of parts has 4 */
    ja_opi(A, JA_SUB, 0, JR_S0, a, 2);
    ja_tsti(A, JR_S0, 5);
    ja_jcc(A, JCC_NE, not_same);
    b = gp(l, x->in[1], JR_S1);
    ja_opi(A, JA_SUB, 0, JR_S1, b, 2);
    ja_tsti(A, JR_S1, 5);
    ja_jcc(A, JCC_NE, not_same);
    if (d >= 0 && d != a && d != b && d != JR_S0 && d != JR_S1) {
        ja_op(A, JA_OR, 0, d, JR_S0, JR_S1);
        ja_tsti(A, d, 7);
        ja_jcc(A, JCC_NE, ask);
        ja_ld(A, JSZ_64, JR_S0, JR_S0, l->lay->off_str_len);
        ja_ld(A, JSZ_64, JR_S1, JR_S1, l->lay->off_str_len);
        ja_op(A, JA_XOR, 1, d, JR_S0, JR_S1);
        ja_opi(A, JA_SHL, 0, d, d, 1);          /* without the bit that says the characters are wide */
        ja_cmpi(A, 0, d, 0);
        ja_jcc(A, JCC_NE, not_same);
        both_names(l);
        ja_jcc(A, JCC_NE, ask);
    } else {
        ja_jmp(A, ask);
    }
    ja_bind(A, not_same);
    if (c->t != JN_NONE) {
        ja_jmp(A, x->aux ? c->t : c->f);
    } else {
        ja_movi(A, d, x->aux ? 1 : 0);
        ja_jmp(A, c->back);
    }
    ja_bind(A, ask);
}

static void emit_cold(L *l, LCold *c)
{
    JNode *x = jj_at(l->g, c->node);
    JAsm *A = &l->A;
    PMove m[4];
    uint32_t g = c->gsave & JJ_GPR_CALLER, f = c->fsave & JJ_FPR_CALLER;
    uint32_t k, nargs = 0;

    ja_bind(A, c->in);
    if (x->op == J_LOAD_SLOT || x->op == J_WORD_VALUE) {
        word_rest(l, c->dst, c->dst == JR_S0 ? JR_S1 : JR_S0, c->back);
        return;
    }
    if (x->op == J_WORD_OF) {
        /* the first scratch register has the upper half of the value, 65536 * tag for all that have a word: a text, an int, null and the like, a rope */
        const int v = gp(l, x->in[0], JR_S1), may = jj_at(l->g, x->in[0])->type;
        int32_t less = 0;
        uint32_t next;

        if (may & JT_STR) {
            next = ja_label(A);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_STRING << 16);
            ja_jcc(A, JCC_NE, next);
            ja_tsti(A, v, 7);
            ja_jcc(A, JCC_NE, c->exit);
            ja_opi(A, JA_ADD, 0, c->dst, v, 2);
            ja_jmp(A, c->back);
            ja_bind(A, next);
        }
        if ((may & JT_INT) && (may & JT_OBJ)) {
            next = ja_label(A);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_INT << 16);
            ja_jcc(A, JCC_NE, next);
            ja_ovf(A, JA_ADD, JR_S0, v, v, c->exit);
            ja_opi(A, JA_ADD, 0, c->dst, JR_S0, 1);
            ja_jmp(A, c->back);
            ja_bind(A, next);
        }
        if (may & (JT_BOOL | JT_NULL | JT_UNDEF | JT_UNINIT)) {
            next = ja_label(A);
            less = JJ_TAG_BOOL;
            ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, JJ_TAG_BOOL << 16);
            ja_cmpi(A, 0, JR_S0, (JJ_TAG_UNINIT - JJ_TAG_BOOL) << 16);
            ja_jcc(A, JCC_A, next);
            ja_opi(A, JA_SHR, 0, JR_S0, JR_S0, 15);     /* only `true` has a lower half */
            ja_op(A, JA_ADD, 0, JR_S0, JR_S0, v);
            ja_opi(A, JA_SHL, 0, JR_S0, JR_S0, 3);
            ja_opi(A, JA_ADD, 0, c->dst, JR_S0, 6);
            ja_jmp(A, c->back);
            ja_bind(A, next);
        }
        if (may & JT_STR) {
            ja_cmpi(A, 0, JR_S0, (int32_t)((uint32_t)(JJ_TAG_ROPE - less) << 16));
            ja_jcc(A, JCC_NE, c->exit);
            ja_tsti(A, v, 7);
            ja_jcc(A, JCC_NE, c->exit);
            ja_opi(A, JA_ADD, 0, c->dst, v, 4);
            ja_jmp(A, c->back);
        } else {
            ja_jmp(A, c->exit);
        }
        return;
    }
    if (x->op == J_SEQ && jj_at(l->g, x->in[0])->rep == R_WORD)
        words_differ(l, c, x);
    if (keep_cold(l, c, x, 0))
        return;
#if QJS_EMBED
    if (x->op == J_CALL_N || x->op == J_CALL_F) {
        fast_cold(l, c);
        return;
    }
#endif
    if (x->op == J_IMUL) {
        int p = gp(l, x->in[0], JR_S0), q = gp(l, x->in[1], JR_S1);

        ja_op(A, JA_OR, 0, JR_S0, p, q);
        ja_cmpi(A, 0, JR_S0, 0);
        ja_jcc(A, JCC_LT, c->exit);
        ja_jmp(A, c->back);
        return;
    }
    if (x->op == J_TLOAD_SLOT || x->op == J_TLOAD_ELEM || x->op == J_TLOAD_VAR || x->op == J_TLOAD_ABS) {
        /* an int, or a double that is not stored as it is */
        uint32_t dbl = ja_label(A);
        int base, idx;
        int32_t off;

        place_of(l, x, &base, &idx, &off);
        if (idx < 0)
            ja_ld(A, JSZ_64, JR_S1, base, off);
        else
            ja_ldx(A, JSZ_64, JR_S1, base, idx);
        ja_opi(A, JA_SHR, 1, JR_S0, JR_S1, 48);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_INT);
        ja_jcc(A, JCC_NE, dbl);
        ja_i2f(A, 0, c->dst, JR_S1);
        ja_jmp(A, c->back);
        ja_bind(A, dbl);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE);
        ja_jcc(A, JCC_B, c->exit);
        save_regs(l, g, f, 0);
        ja_mov(A, arg_regs[0], JR_S1);
        ja_call_helper(A, JH_UNBOX_F64);
        ja_fmov(A, c->dst, 0);
        save_regs(l, g, f, 1);
        ja_jmp(A, c->back);
        return;
    }
    if (x->op == J_UNBOX_I32) {
        /* a double that is a whole number is as good as an int */
        int a = gp(l, x->in[0], JR_S1);

        ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE);
        ja_jcc(A, JCC_B, c->exit);
        ja_g2f(A, JF_S0, a);
        whole_int(l, c->dst, JF_S0, c->exit);
        ja_jmp(A, c->back);
        return;
    }
    if (x->op == J_CHECK_FLAT) {
        int a;

        ja_cmpi(A, 0, JR_S0, JJ_TAG_ROPE);
        ja_jcc(A, JCC_NE, c->exit);
        if (!l->g->cabi)
            rope_made_flat(l, c, x->in[0]);
        a = gp(l, x->in[0], JR_S1);
        save_regs(l, g, f, 0);
        ja_mov(A, arg_regs[1], a);
        ja_mov(A, arg_regs[0], JR_CTX);
        ja_movi(A, arg_regs[2], x->aux);
        ja_call_helper(A, JH_FLAT);
        ja_mov(A, JR_S1, JR_RET);
        save_regs(l, g, f, 1);
        ja_cmpi(A, 1, JR_S1, 0);
        ja_jcc(A, JCC_EQ, c->exit);
        ja_mov(A, c->dst, JR_S1);
        ja_jmp(A, c->back);
        return;
    }
    if (x->op == J_POLL) {
        uint32_t slow = ja_label(A);

        if (x->in[0] != JN_NONE) {
            ja_addm32(A, JR_CTX, x->aux ? l->lay->off_ctx_tick : l->lay->off_ctx_counter, -(x->aux ? POLL_TURNS_PARK : POLL_TURNS));
            ja_jcc(A, JCC_GT, c->back);
        }
        if (x->aux) {
            ja_movi(A, JR_S0, JIT_POLL_EVERY);
            ja_st(A, JSZ_32, JR_S0, JR_CTX, l->lay->off_ctx_tick);
            ja_addm32(A, JR_CTX, l->lay->off_ctx_counter, -JIT_POLL_EVERY);
            ja_jcc(A, JCC_LE, slow);
            /* too many values parked by the loop's stores and calls */
            const uint8_t *len = l->lay->p_zct_len;

            load_addr(l, JR_S0, len);
            ja_ld(A, JSZ_32, JR_S1, JR_S0, 0);
            ja_ld(A, JSZ_32, JR_S0, JR_S0, (int32_t)((const uint8_t *)l->lay->p_zct_nobj - len));
            ja_op(A, JA_ADD, 0, JR_S1, JR_S0, JR_S1);
            load_addr(l, JR_S0, len);
            ja_ld(A, JSZ_32, JR_S0, JR_S0, (int32_t)((const uint8_t *)l->lay->p_zct_limit - len));
            ja_cmp(A, 0, JR_S1, JR_S0);
            ja_jcc(A, JCC_BE, c->back);
        }
        ja_bind(A, slow);
        /* the collector may run: kept registers with values are written as well, for the map */
        save_regs(l, c->gsave, c->fsave, 0);
        publish(l, c->site);
        ja_mov(A, arg_regs[0], JR_CTX);
        ja_call_helper(A, JH_POLL);
        ja_cmpi(A, 0, JR_RET, 2);
        ja_jcc(A, JCC_EQ, l->throw_label);
        ja_mov(A, JR_S1, JR_RET);
        save_regs(l, g, f, 1);
        ja_cmpi(A, 0, JR_S1, 0);
        ja_jcc(A, JCC_EQ, c->back);
        ja_jmp(A, c->exit);
        return;
    }
    if (x->op == J_ITER) {
        save_regs(l, c->gsave, c->fsave, 0);
        src_of(l, x->in[0], &m[0]);
        m[0].dk = PK_G;
        m[0].d = arg_regs[1];
        parallel(l, m, 1);
        publish(l, c->site);
        ja_movi(A, arg_regs[2], x->aux);
        ja_mov(A, arg_regs[0], JR_CTX);
        ja_call_helper(A, JH_ITER_NEXT);
        check_exception(l);
        ja_mov(A, c->dst, JR_RET);
        save_regs(l, g, f, 1);
        ja_jmp(A, c->back);
        return;
    }
    save_regs(l, g, f, 0);
    switch (x->op) {
    case J_TYPEOF:
        ja_mov(A, arg_regs[1], gp(l, x->in[0], JR_S0));
        ja_mov(A, arg_regs[0], JR_CTX);
        ja_call_helper(A, JH_TYPEOF);
        ja_mov(A, c->dst, JR_RET);
        break;
    case J_TYPEOF_IS:
        ja_mov(A, arg_regs[1], gp(l, x->in[0], JR_S0));
        ja_movi(A, arg_regs[2], x->aux);
        ja_mov(A, arg_regs[0], JR_CTX);
        ja_call_helper(A, JH_TYPEOF_IS);
        ja_mov32(A, c->dst, JR_RET);
        break;
    case J_ELEM_OR: case J_SLOT_OR:
        for (k = 0; k < 2; k++) {
            src_of(l, x->in[k], &m[k]);
            m[k].dk = PK_G;
            m[k].d = arg_regs[k + 1];
        }
        parallel(l, m, 2);
        ja_mov(A, arg_regs[0], JR_CTX);
        ja_call_helper(A, x->op != J_ELEM_OR ? JH_SLOT_OR : x->aux ? JH_HAS_ELEM : JH_ELEM_OR);
        ja_mov(A, JR_S1, JR_RET);
        save_regs(l, g, f, 1);
        tag_of(l, JR_S0, JR_S1);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_UNINIT);
        ja_jcc(A, JCC_EQ, c->exit);
        ja_mov(A, c->dst, JR_S1);
        ja_jmp(A, c->back);
        return;
    case J_LEQ:
        for (k = 0; k < 2; k++) {
            src_of(l, x->in[k], &m[k]);
            m[k].dk = PK_G;
            m[k].d = arg_regs[k + 1];
        }
        parallel(l, m, 2);
        ja_movi(A, arg_regs[3], x->aux);
        ja_mov(A, arg_regs[0], JR_CTX);
        ja_call_helper(A, JH_LEQ);
        ja_mov32(A, JR_S1, JR_RET);
        save_regs(l, g, f, 1);
        ja_cmpi(A, 0, JR_S1, 2);
        ja_jcc(A, JCC_EQ, c->exit);
        ja_mov32(A, c->dst, JR_S1);
        ja_jmp(A, c->back);
        return;
    case J_GROW:
        for (k = 0; k < 2; k++) {
            src_of(l, x->in[k], &m[k]);
            m[k].dk = PK_G;
            m[k].d = arg_regs[k + 1];
        }
        parallel(l, m, 2);
        ja_movi(A, arg_regs[3], x->aux);
        ja_mov(A, arg_regs[0], JR_CTX);
        ja_call_helper(A, JH_GROW);
        ja_mov(A, JR_S1, JR_RET);
        save_regs(l, g, f, 1);
        ja_cmpi(A, 0, JR_S1, 0);
        ja_jcc(A, JCC_EQ, c->exit);
        ja_jmp(A, c->back);
        return;
    case J_BOX: case J_F64_WRAP: {
        int s = fpr(l, x->in[0], JF_S0);

        ja_fmov(A, 0, s);
        ja_call_helper(A, x->op == J_BOX ? JH_BOX_F64 : JH_F64_WRAP);
        if (x->op == J_BOX)
            ja_mov(A, c->dst, JR_RET);
        else
            ja_mov32(A, c->dst, JR_RET);
        break;
    }
    case J_TO_NUM: {
        uint32_t other = ja_label(A), nan = ja_label(A);
        int a = gp(l, x->in[0], JR_S1);

        ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE);
        ja_jcc(A, JCC_B, other);
        ja_mov(A, JR_S1, a);
        save_regs(l, g, f, 0);
        ja_mov(A, arg_regs[0], JR_S1);
        ja_call_helper(A, JH_UNBOX_F64);
        ja_fmov(A, c->dst, 0);
        save_regs(l, g, f, 1);
        ja_jmp(A, c->back);
        ja_bind(A, other);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_UNDEFINED);
        ja_jcc(A, JCC_EQ, nan);
        if (x->aux) {
            ja_cmpi(A, 0, JR_S0, JJ_TAG_NULL);
            ja_jcc(A, JCC_EQ, nan);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_BOOL);
            ja_jcc(A, JCC_NE, c->exit);
        } else {
            ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, JJ_TAG_BOOL);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_NULL - JJ_TAG_BOOL);
            ja_jcc(A, JCC_A, c->exit);
        }
        ja_i2f(A, 0, c->dst, a);        /* false and null have 0 in the low half, true has 1 */
        ja_jmp(A, c->back);
        ja_bind(A, nan);
        load_const(l, JR_S0, 0x7ff8000000000000ull, 0);
        ja_g2f(A, c->dst, JR_S0);
        ja_jmp(A, c->back);
        return;
    }
    case J_TO_BITS: {
        uint32_t other = ja_label(A);
        int a = gp(l, x->in[0], JR_S1);

        if (x->aux == 1) {
            /* as a number: true, false and null only */
            ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, JJ_TAG_BOOL);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_NULL - JJ_TAG_BOOL);
            ja_jcc(A, JCC_A, c->exit);
            ja_mov32(A, c->dst, a);
            ja_jmp(A, c->back);
            return;
        }
        ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE);
        ja_jcc(A, JCC_B, other);
        ja_mov(A, JR_S1, a);
        save_regs(l, g, f, 0);
        ja_g2f(A, 0, JR_S1);
        ja_call_helper(A, JH_F64_WRAP);
        ja_mov32(A, c->dst, JR_RET);
        save_regs(l, g, f, 1);
        ja_jmp(A, c->back);
        ja_bind(A, other);
        /* false, null and undefined have 0 in the low half, true has 1 */
        ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, JJ_TAG_BOOL);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_UNDEFINED - JJ_TAG_BOOL);
        ja_jcc(A, JCC_A, c->exit);
        ja_mov32(A, c->dst, a);
        ja_jmp(A, c->back);
        return;
    }
    case J_UNBOX_F64:
        ja_mov(A, arg_regs[0], gp(l, x->in[0], JR_S0));
        ja_call_helper(A, JH_UNBOX_F64);
        ja_fmov(A, c->dst, 0);
        break;
    case J_TRUTHY:
        ja_mov(A, arg_regs[1], gp(l, x->in[0], JR_S0));
        ja_mov(A, arg_regs[0], JR_CTX);
        ja_call_helper(A, JH_TRUTHY);
        ja_mov32(A, c->dst, JR_RET);
        break;
    case J_STORE_SLOT: case J_STORE_ELEM:
        nargs = x->op == J_STORE_SLOT ? 2 : 3;
        for (k = 0; k < nargs; k++) {
            src_of(l, x->in[k], &m[k]);
            m[k].dk = PK_G;
            m[k].d = arg_regs[k + 1];
        }
        parallel(l, m, nargs);
        if (x->op == J_STORE_SLOT)
            ja_movi(A, arg_regs[3], x->aux & ~1u);
        ja_mov(A, arg_regs[0], JR_CTX);
        ja_call_helper(A, x->op == J_STORE_SLOT ? JH_STORE_SLOT : JH_STORE_ELEM);
        break;
    case J_SEQ:
        src_of(l, x->in[0], &m[0]);
        src_of(l, x->in[1], &m[1]);
        m[0].dk = m[1].dk = PK_G;
        m[0].d = arg_regs[1];
        m[1].d = arg_regs[2];
        parallel(l, m, 2);
        ja_movi(A, arg_regs[3], x->aux);
        ja_mov(A, arg_regs[0], JR_CTX);
        ja_call_helper(A, JH_SEQ);
        ja_mov32(A, c->dst, JR_RET);
        break;
    case J_STORE_VAR:
        src_of(l, x->in[0], &m[0]);
        src_of(l, x->in[1], &m[1]);
        m[0].dk = m[1].dk = PK_G;
        m[0].d = arg_regs[1];
        m[1].d = arg_regs[2];
        parallel(l, m, 2);
        ja_movi(A, arg_regs[3], x->aux);
        ja_mov(A, arg_regs[0], JR_CTX);
        ja_call_helper(A, JH_SET_VAR);
        break;
    case J_STORE_ABS:
        src_of(l, x->in[0], &m[0]);
        m[0].dk = PK_G;
        m[0].d = arg_regs[2];
        parallel(l, m, 1);
        load_const(l, arg_regs[1], l->g->consts.v[x->aux], 0);
        ja_movi(A, arg_regs[3], 0);
        ja_mov(A, arg_regs[0], JR_CTX);
        ja_call_helper(A, JH_SET_VAR);
        break;
    default:
        lfail(l);
        break;
    }
    save_regs(l, g, f, 1);
    if (c->t != JN_NONE) {          /* the branch that wants the answer is part of it: `back` is where the test begins */
        ja_cmpi(A, 0, c->dst, 0);
        ja_jcc(A, JCC_NE, c->t);
        ja_jmp(A, c->f);
        return;
    }
    ja_jmp(A, c->back);
}

/* ---- nodes ---- */

/*
 * Registers in use at the current node, for finding a free one. The set of living values moves along with the walk, so the cost of a node
 * does not grow with the function. It starts over once, for the blocks marked cold.
 */
static void find_live(L *l)
{
    uint32_t i, n = 0;
    int changed = 0;

    if (l->pos < l->actpos) {
        l->nact = l->actnext = 0;
        l->soonest = JN_NONE;
        changed = 1;
    }
    l->actpos = l->pos;
    if (l->pos > l->soonest) {
        l->soonest = JN_NONE;
        for (i = 0; i < l->nact; i++) {
            uint32_t end = l->al->loc[l->act[i]].end;

            if (end >= l->pos) {
                l->act[n++] = l->act[i];
                if (end < l->soonest)
                    l->soonest = end;
            }
        }
        l->nact = n;
        changed = 1;
    }
    for (; l->actnext < l->al->live.n && l->al->loc[l->al->live.v[l->actnext]].start <= l->pos; l->actnext++) {
        uint32_t v = l->al->live.v[l->actnext], end = l->al->loc[v].end;

        if (end >= l->pos) {
            l->act[l->nact++] = v;
            if (end < l->soonest)
                l->soonest = end;
            changed = 1;
        }
    }
    if (changed) {
        l->regs_g = l->regs_f = 0;
        for (i = 0; i < l->nact; i++) {
            JLoc *o = &l->al->loc[l->act[i]];

            if (o->reg == JJ_NOREG)
                continue;
            if (o->fp)
                l->regs_f |= 1u << o->reg;
            else
                l->regs_g |= 1u << o->reg;
        }
    }
    l->live_g = l->regs_g;
    l->live_f = l->regs_f;
}

/* A register nobody uses here, or -1. */
static int temp(L *l)
{
    uint32_t free = ALL_GPR & ~l->live_g;
    int r;

    if (free == 0)
        return -1;
    r = __builtin_ctz(free);
    l->live_g |= 1u << r;
    return r;
}

static void tag_of(L *l, int d, int v)
{
    ja_opi(&l->A, JA_SHR, 1, d, v, 48);
#if JJ_X64
    l->A.zat = l->A.len;                    /* tag 0, an object, is tested for with no comparison */
    l->A.zr = (uint32_t)d;
#endif
}

/* The address in a tagged value. */
static void untag(L *l, int d, int v, const JNode *x)
{
    if (x != NULL && x->rep == R_OBJ) {
        ja_mov(&l->A, d, v);
        return;
    }
    if (x != NULL && x->rep == R_WORD) {
        ja_opi(&l->A, JA_AND, 0, d, v, -8);
        return;
    }
#if JJ_X64
    if (d != v) {
        ja_ld(&l->A, JSZ_64, d, JR_CTX, l->lay->off_ctx_ptr);
        ja_op(&l->A, JA_AND, 1, d, d, v);
    } else {
        ja_andm64(&l->A, d, JR_CTX, l->lay->off_ctx_ptr);
    }
#else
    ja_opi(&l->A, JA_SHL, 1, d, v, 16);
    ja_opi(&l->A, JA_SHR, 1, d, d, 16);
#endif
}

/* The first words of two strings are in the scratch registers: "equal" when both are names of properties. The text of a symbol is kept in the same
   way, with another number in the two highest bits, and may be that of a name or of another symbol. */
static void both_names(L *l)
{
    JAsm *A = &l->A;

    ja_opi(A, JA_SHR, 1, JR_S0, JR_S0, 62);
    ja_opi(A, JA_SHR, 1, JR_S1, JR_S1, 62);
    ja_opi(A, JA_SHL, 0, JR_S1, JR_S1, 2);
    ja_op(A, JA_OR, 0, JR_S0, JR_S0, JR_S1);
    ja_cmpi(A, 0, JR_S0, 5);
}

/* Strict equality with the constant string that is operand `k`. Only a long text with the same length and the same start is left to the call. */
static void seq_const(L *l, JNode *x, int d, uint32_t k, uint32_t in, uint32_t back, uint32_t tt, uint32_t tf)
{
    JAsm *A = &l->A;
    const JJLayout *lay = l->lay;
    const uint8_t *s = flat_const(l, x->in[k]);
    uint64_t sv = l->g->consts.v[jj_at(l->g, x->in[k])->aux];
    uint32_t yes, no, head, len, lead;
    int v = gp(l, x->in[1 - k], JR_S0);

    if (tt != JN_NONE) {                        /* only a branch wants it: go where it goes */
        yes = x->aux ? tf : tt;
        no = x->aux ? tt : tf;
        ja_bind(A, back);
    } else {
        yes = ja_label(A);
        no = ja_label(A);
    }
    memcpy(&head, s + lay->off_str_len, 4);
    len = head & 0x7fffffff;
    if (A->link) {
        ja_cmplink(A, v, link_slot(l, sv, JLK_VALUE));
    } else {
        load_const(l, JR_S1, sv, 0);
        ja_cmp(A, 1, v, JR_S1);
    }
    ja_jcc(A, JCC_EQ, yes);
    tag_of(l, JR_S1, v);
    ja_opi(A, JA_SUB, 0, JR_S1, JR_S1, JJ_TAG_ROPE);
    ja_cmpi(A, 0, JR_S1, 0);
    ja_jcc(A, JCC_EQ, in);
    ja_cmpi(A, 0, JR_S1, JJ_TAG_STRING - JJ_TAG_ROPE);
    ja_jcc(A, JCC_NE, no);
    untag(l, JR_S0, v, NULL);
    ja_ld(A, JSZ_32, JR_S1, JR_S0, lay->off_str_len);
    if (head >> 31 || len == 0) {
        ja_opi(A, JA_SHL, 0, JR_S1, JR_S1, 1);  /* the bit that goes says whether the characters are wide */
        ja_cmpi(A, 0, JR_S1, (int32_t)(len << 1));
        ja_jcc(A, JCC_NE, no);
        if (len != 0)
            ja_jmp(A, in);
    } else {
#if JJ_X64
        ja_opi(A, JA_XOR, 0, JR_S1, JR_S1, (int32_t)head);
        ja_twice(A, JR_S1);                     /* what differs in the length, and as the carry whether the characters are wide */
        ja_jcc(A, JCC_NE, no);
        ja_jcc(A, JCC_B, in);
#else
        uint32_t same = ja_label(A);

        ja_cmpi(A, 0, JR_S1, (int32_t)len);
        ja_jcc(A, JCC_EQ, same);
        ja_opi(A, JA_SHL, 0, JR_S1, JR_S1, 1);
        ja_cmpi(A, 0, JR_S1, (int32_t)(len << 1));
        ja_jcc(A, JCC_EQ, in);
        ja_jmp(A, no);
        ja_bind(A, same);
#endif
        ja_testi(A, JSZ_16, JR_S0, lay->off_str_kind, lay->str_other);
        ja_jcc(A, JCC_NE, in);                  /* a part of another string: its characters are elsewhere */
        /* the first characters: as many as one load takes */
        lead = len >= 4 ? 4 : len >= 2 ? 2 : 1;
        for (k = 0; k < 2; k++) {
            /* and the last ones, which may overlap them */
            uint32_t at = k ? len - lead : 0, c4 = 0;

            if (k && (len <= lead || len > 2 * lead))
                break;
            memcpy(&c4, s + lay->str_header + at, lead);
#if JJ_X64
            if (lead == 4) {
                ja_cmpmi32(A, JR_S0, lay->str_header + (int32_t)at, (int32_t)c4);
            } else
#endif
            {
                ja_ld(A, lead == 4 ? JSZ_32 : lead == 2 ? JSZ_16 : JSZ_8, JR_S1, JR_S0, lay->str_header + (int32_t)at);
                ja_cmpi(A, 0, JR_S1, (int32_t)c4);
            }
            ja_jcc(A, JCC_NE, no);
        }
        if (len > 2 * lead)
            ja_jmp(A, in);
    }
    if (tt != JN_NONE) {
        if (yes != l->nextlab && !(len > 8))
            ja_jmp(A, yes);
        return;
    }
    ja_bind(A, yes);
    ja_movi(A, d, x->aux ? 0 : 1);
    ja_jmp(A, back);
    ja_bind(A, no);
    ja_movi(A, d, x->aux ? 1 : 0);
    ja_bind(A, back);
}

/* Jumps when the value in `v` has no count. S0 is lost. */
static void if_free(L *l, int v, uint32_t to)
{
#if JJ_X64
    ja_cmpm64(&l->A, v, JR_CTX, l->lay->off_ctx_counted);
#else
    tag_of(l, JR_S0, v);
    ja_cmpi(&l->A, 0, JR_S0, JJ_TAG_COUNTED_END);
#endif
    ja_jcc(&l->A, JCC_AE, to);
}

/*
 * A store into the heap, with its counting. S1 holds the array the value goes into, a part of the object `o` (-1: something that is
 * never in the nursery); `idx` is the element's register, or -1 and `off` is
 * used. Everything that can send the store to the helper is tested before anything is changed.
 */
static void counted_store(L *l, uint32_t n, int o, int v, int old, int idx, int32_t off, uint32_t toc, uint32_t valn, uint32_t hole, LCold *lc)
{
    JAsm *A = &l->A;
    JNode *val = jj_at(l->g, valn);
    int maybe = (val->type & JT_COUNTED) != 0 && !jj_is_const(val), cval = 0;
    uint32_t plain = ja_label(A), v_ok = ja_label(A), o_ok = ja_label(A), stored = ja_label(A), more = ja_label(A), undo = ja_label(A);
    const int narrow = is_narrow_store(jj_at(l->g, n));

    if (jj_is_const(val) && val->op == J_CONST && (l->g->consts.v[val->aux] >> 48) < JJ_TAG_COUNTED_END)
        cval = maybe = 1;               /* a constant object or string is counted like any other */
    if (idx >= 0)
        ja_ldx(A, JSZ_64, old, JR_S1, idx);
    else
        ja_ld(A, narrow ? JSZ_32 : JSZ_64, old, JR_S1, off);
    if (hole != JN_NONE) {
        tag_of(l, JR_S0, old);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_UNINIT);
        ja_jcc(A, JCC_EQ, hole);
    }
    if (maybe && !cval && !narrow) {
        /* the value that is there already, as when one object is brought up to date with another: nothing changes */
        ja_cmp(A, 1, old, v);
        ja_jcc(A, JCC_EQ, stored);
    } else if (maybe && !cval && (val->rep == R_WORD || val->rep == R_OBJ)) {
        ja_cmp(A, 1, old, v);               /* both have nothing in the upper half that the other may not have */
        ja_jcc(A, JCC_EQ, stored);
    }
    if (!maybe && narrow)
        word_free(l, old, plain);
    else if (!maybe)
        if_free(l, old, plain);             /* neither value is counted */
    /* the fields of a nursery object hold no counts */
    if (o >= 0) {
#if JJ_X64
        rc_cmp(l, o, 0);
#else
        rc_ld(l, JR_S0, o);
        ja_cmpi(A, 0, JR_S0, 0);
#endif
        ja_jcc(A, JCC_LT, plain);
    }
    if (maybe) {
        if (!cval && val->rep != R_OBJ)
            free_value(l, val, v, v_ok);
#if JJ_X64
        if (val->rep != R_OBJ)
            untag(l, JR_S0, v, val);
        if (l->lay->one_head && !l->g->cabi)
            rc_step(l, val->rep != R_OBJ ? JR_S0 : v, 0);       /* of a cell in the nursery the sign stays, and it is looked at behind this */
        else if (l->lay->one_head)
            rc_room(l, val->rep != R_OBJ ? JR_S0 : v, toc);
        else
            rc_cmp(l, val->rep != R_OBJ ? JR_S0 : v, l->lay->rc_noted);
#else
        untag(l, JR_S0, v, val);
        rc_room(l, JR_S0, toc);
#endif
        /* the first uses of a nursery value in old objects have to be noted */
#if JJ_X64
        if (!l->g->cabi) {
            LNote o;

            o.v = val->rep != R_OBJ ? -1 : v;
            o.slow = toc;
            o.in = ja_label(A);
            o.back = ja_label(A);
            if (!jj_push(l->g->a, &l->notes, o))
                lfail(l);
            ja_jcc(A, l->lay->one_head ? JCC_S : JCC_LT, o.in);
            ja_bind(A, o.back);
        } else if (!l->lay->one_head)
            ja_jcc(A, JCC_LT, toc);
#endif
    }
#if JJ_X64
    if (maybe && (!l->lay->one_head || l->g->cabi))                          /* the new value is counted while its address is at hand */
        rc_step(l, val->rep != R_OBJ ? JR_S0 : v, 0);
#endif
    ja_bind(A, v_ok);
    if (maybe && narrow)
        word_free(l, old, o_ok);
    else if (maybe)
        if_free(l, old, o_ok);
    if (narrow)
        ja_opi(A, JA_AND, 0, old, old, -8);
    else
        untag(l, old, old, NULL);
#if JJ_X64
    rc_cmp(l, old, 1);
#else
    rc_ld(l, JR_S0, old);
    ja_cmpi(A, 0, JR_S0, 1);
#endif
#if JJ_X64
    if (lc != NULL && lc->last != JN_NONE) {
        lc->old = (int8_t)old;
        lc->idx = (int8_t)idx;
        lc->off = off;
        ja_jcc(A, JCC_BE, lc->last);
        ja_bind(A, lc->less = ja_label(A));
        rc_step(l, old, 1);
        ja_bind(A, o_ok);
        ja_bind(A, plain);
        goto store;
    }
#endif
    ja_jcc(A, JCC_A, more);             /* a nursery cell is above too: its count reaching zero means nothing */
    /* its last count: an object that waits already for being looked at goes on waiting */
    if (idx >= 0)
        ja_ldx(A, JSZ_64, JR_S0, JR_S1, idx);
    else
        ja_ld(A, narrow ? JSZ_32 : JSZ_64, JR_S0, JR_S1, off);
    if (narrow) {
        ja_opi(A, JA_AND, 0, JR_S0, JR_S0, 7);
        ja_cmpi(A, 0, JR_S0, 0);
    } else {
        ja_opi(A, JA_SHR, 1, JR_S0, JR_S0, 48);
        ja_cmpi(A, 0, JR_S0, 0);
    }
#if JJ_X64
    ja_jcc(A, JCC_NE, undo);
    ob_if_parked(l, old, more);
    ja_bind(A, undo);
    if (maybe) {
        /* the helper counts both values itself */
        if (!cval && val->rep != R_OBJ)
            free_value(l, val, v, toc);
        if (val->rep != R_OBJ)
            untag(l, JR_S0, v, val);
        rc_step(l, val->rep != R_OBJ ? JR_S0 : v, 1);
    }
    ja_jmp(A, toc);
#else
    ja_jcc(A, JCC_NE, toc);
    ob_parked(l, JR_S0, old);
    ja_opi(A, JA_AND, 0, JR_S0, JR_S0, l->lay->parked_bit | l->lay->more_bit);
    ja_cmpi(A, 0, JR_S0, l->lay->parked_bit);
    ja_jcc(A, JCC_NE, toc);         /* or it has more references than its 16 bits say */
#endif
#if JJ_X64
    ja_bind(A, more);
    rc_step(l, old, 1);
#else
    ja_movi(A, JR_S0, 1);
    ja_bind(A, more);
    ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, 1);
    rc_st(l, old, JR_S0);
#endif
    ja_bind(A, o_ok);
#if !JJ_X64
    if (maybe) {
        if (!cval && val->rep != R_OBJ)
            free_value(l, val, v, plain);
        untag(l, JR_S0, v, val);
        rc_ld(l, old, JR_S0);
        ja_opi(A, JA_ADD, 0, old, old, 1);
        rc_st(l, JR_S0, old);
    }
#endif
    ja_bind(A, plain);
#if JJ_X64
store:
#endif
    if (narrow) {
        if (jj_is_const(val) && !word_late(l, val)) {
            store_word(l, valn, JR_S0, JR_S1, off);
        } else if (jj_is_const(val)) {
            ja_opi(A, JA_OR, 0, JR_S0, v, l->g->consts.v[val->aux] >> 48 == JJ_TAG_OBJECT ? 0 : l->g->consts.v[val->aux] >> 48 == JJ_TAG_STRING ? 2 : 4);
            ja_st(A, JSZ_32, JR_S0, JR_S1, off);
        } else {
            ja_st(A, JSZ_32, word_from(l, val, v), JR_S1, off);
        }
    } else if (idx >= 0)
        ja_stx(A, JSZ_64, v, JR_S1, idx);
    else
        ja_st(A, JSZ_64, v, JR_S1, off);
    ja_bind(A, stored);
}

static int is_i32c(L *l, uint32_t n, int32_t *v)
{
    if (jj_at(l->g, n)->op != J_CONST_I32)
        return 0;
    *v = (int32_t)jj_at(l->g, n)->aux;
    return 1;
}

/* Is the index `n` a constant with a place among the elements that an instruction can say? Far ones go through a register. */
static int elem_at(L *l, uint32_t n, int32_t *off)
{
    if (!is_i32c(l, n, off) || *off < 0 || *off > INT32_MAX / 8)
        return 0;
    *off *= 8;
    return 1;
}

/* The value of `n` is in memory: where. */
static int in_slot(L *l, uint32_t n, int32_t *off)
{
    JLoc *o = &l->al->loc[n];

    if (jj_is_const(jj_at(l->g, n)) || o->reg != JJ_NOREG || o->slot == -1)
        return 0;
    *off = slot_off(l, o->slot);
    return 1;
}

/* A store of a value that is not counted, with nothing but the scratch registers: the address is made in S1, and the value comes last. One that can be
   counted, too, is looked at first, and goes to the engine when it is. */
static void spare_store(L *l, uint32_t n, uint32_t valn, int over, uint32_t slow, uint32_t hole)
{
    JNode *x = jj_at(l->g, n);
    JAsm *A = &l->A;
    const JJLayout *lay = l->lay;
    int elem = x->op == J_STORE_ELEM, a;
    int32_t off = elem ? 0 : slot_at(l, x->aux), v;
    const int narrow = is_narrow_store(x);

    if (jj_at(l->g, valn)->rep == R_WORD && (jj_at(l->g, valn)->type & JT_COUNTED)) {
        const uint32_t ok = ja_label(A);
        const int w = gp(l, valn, JR_S0);

        ja_tsti(A, w, 1);
        ja_jcc(A, JCC_NE, ok);
        ja_cmpi(A, 0, w, 64);
        ja_jcc(A, JCC_AE, slow);
        ja_bind(A, ok);
    } else if (!jj_is_const(jj_at(l->g, valn)) && (jj_at(l->g, valn)->type & JT_COUNTED)) {
        tag_of(l, JR_S0, gp(l, valn, JR_S0));
        ja_cmpi(A, 0, JR_S0, JJ_TAG_COUNTED_END);
        ja_jcc(A, JCC_B, slow);
    }
    a = gp(l, x->in[0], JR_S1);
    ob_test(l, a, lay->flags_event);
    ja_jcc(A, JCC_NE, slow);
#if !JJ_X64
    a = gp(l, x->in[0], JR_S1);             /* the test may have taken it */
#endif
    if (!elem)
        ob_props(l, JR_S1, a, x->aux);
    else
        ob_elems(l, JR_S1, a);
    if (elem) {
        if (is_i32c(l, x->in[1], &v) && v >= 0 && v < 4096) {
            off = 8 * v;
        } else {
            ja_opi(A, JA_SHL, 1, JR_S0, gp(l, x->in[1], JR_S0), 3);
            ja_op(A, JA_ADD, 1, JR_S1, JR_S1, JR_S0);
        }
    }
    if (narrow) {
        if (!over) {
            uint32_t ok = ja_label(A);

            ja_ld(A, JSZ_32, JR_S0, JR_S1, off);
            ja_tsti(A, JR_S0, 1);
            ja_jcc(A, JCC_NE, ok);
            ja_cmpi(A, 0, JR_S0, 64);
            ja_jcc(A, JCC_AE, slow);
            ja_bind(A, ok);
        }
        store_word(l, valn, JR_S0, JR_S1, off);
        return;
    }
    if (!over) {
        ja_ld(A, JSZ_16, JR_S0, JR_S1, off + 6);
        if (elem) {
            ja_cmpi(A, 0, JR_S0, JJ_TAG_UNINIT);
            ja_jcc(A, JCC_EQ, hole);
        }
        ja_cmpi(A, 0, JR_S0, JJ_TAG_COUNTED_END);
        ja_jcc(A, JCC_B, slow);
    }
    ja_st(A, JSZ_64, gp(l, valn, JR_S0), JR_S1, off);
}

static void emit_store(L *l, uint32_t n)
{
    JNode *x = jj_at(l->g, n);
    JAsm *A = &l->A;
    const JJLayout *lay = l->lay;
    int elem = x->op == J_STORE_ELEM, o, v, k = -1, old;
    uint32_t valn = x->in[elem ? 2 : 1], in, back, hole = JN_NONE;
    LCold *c;

    uint32_t kw, kaway;
    int over = (x->aux & 1) != 0 && (!(jj_at(l->g, valn)->type & JT_COUNTED) || jj_at(l->g, valn)->op == J_CONST_I32);
    /* a constant without a count whose word is part of the instruction: it needs no register */
    const int said = is_narrow_store(x) && jj_is_const(jj_at(l->g, valn)) && !word_late(l, jj_at(l->g, valn)) &&
                     (jj_at(l->g, valn)->op != J_CONST || l->g->consts.v[jj_at(l->g, valn)->aux] >> 48 >= JJ_TAG_COUNTED_END);

    if ((l->small || l->few) && keep_here(l, n, -1, JN_NONE, JN_NONE, elem ? exit_label(l, n) : JN_NONE))
        return;
    c = cold(l, n, -1, 0);
    if (c == NULL)
        return;
    in = c->in;
    back = c->back;
#define PLACE(node, r) do { \
        JLoc *p_ = &l->al->loc[node]; \
        r = !jj_is_const(jj_at(l->g, node)) && p_->reg != JJ_NOREG ? p_->reg : temp(l); \
    } while (0)
    PLACE(x->in[0], o);
    if (said)
        v = JR_S0;
    else
        PLACE(valn, v);
    if (elem)
        PLACE(x->in[1], k);
#undef PLACE
    if (over && o >= 0 && v >= 0 && (!elem || k >= 0)) {
        /* a number over a number: nothing to count, and no hole */
        gp(l, x->in[0], o);
        if (!said)
            gp(l, valn, v);
        if (elem)
            gp(l, x->in[1], k);
        if (elem || l->plain_obj != x->in[0]) {
            ob_test(l, o, lay->flags_event);
            ja_jcc(A, JCC_NE, in);
            if (!elem)
                l->plain_obj = x->in[0];
        }
        if (elem) {
            ob_elems(l, JR_S1, o);
            ja_stx(A, JSZ_64, v, JR_S1, k);
        } else if (x->aux & JJ_NARROW) {
            if (x->aux & JJ_AWAY)
                ob_props(l, JR_S1, o, x->aux);
            if (jj_is_const(jj_at(l->g, valn)))
                store_word(l, valn, v, x->aux & JJ_AWAY ? JR_S1 : o, word_at(l, x->aux));
            else
                ja_st(A, JSZ_32, word_from(l, jj_at(l->g, valn), v), x->aux & JJ_AWAY ? JR_S1 : o, word_at(l, x->aux));
        } else if (x->aux & JJ_AWAY) {
            ob_props(l, JR_S1, o, x->aux);
            ja_st(A, JSZ_64, v, JR_S1, JJ_OFF(x->aux));
        } else {
            ja_st(A, JSZ_64, v, o, JJ_OFF(x->aux));
        }
        ja_bind(A, back);
        return;
    }
    if (elem)
        hole = exit_label(l, n);
    old = temp(l);
    if ((o < 0 || v < 0 || old < 0 || (elem && k < 0)) && (!is_narrow_store(x) || !word_two(l, valn)) &&
        (jj_is_const(jj_at(l->g, valn)) ? jj_at(l->g, valn)->op != J_CONST || (l->g->consts.v[jj_at(l->g, valn)->aux] >> 48) >= JJ_TAG_COUNTED_END :
         (jj_at(l->g, valn)->rep != R_OBJ && (jj_at(l->g, valn)->type & ~JT_COUNTED)))) {
        spare_store(l, n, valn, over, in, hole);
        ja_bind(A, back);
        return;
    }
    if (o < 0 || v < 0 || old < 0 || (elem && k < 0)) {
        if (elem) {
            /* the helper cannot leave the code for a hole, so it is tested here */
            int kr;

            o = gp(l, x->in[0], JR_S1);
            ob_elems(l, JR_S1, o);
            kr = gp(l, x->in[1], JR_S0);
            ja_ldx(A, JSZ_64, JR_S1, JR_S1, kr);
            tag_of(l, JR_S1, JR_S1);
            ja_cmpi(A, 0, JR_S1, JJ_TAG_UNINIT);
            ja_jcc(A, JCC_EQ, hole);
        }
        ja_jmp(A, in);
        ja_bind(A, back);
        return;
    }
    gp(l, x->in[0], o);
    if (!said)
        gp(l, valn, v);
    if (elem)
        gp(l, x->in[1], k);
#if JJ_X64
    if ((elem || slot_no(x->aux) != ~0u) && keep_word(l, x->in, elem ? 3 : 2, 0, &kw, &kaway))
        l->colds.v[l->colds.n - 1].last = ja_label(A);
#else
    (void)kw;
    (void)kaway;
#endif
    c = &l->colds.v[l->colds.n - 1];
    /* a prototype or a watched object: the engine wants to know. Only calls and polls make one of an object. */
    if (l->plain_obj != x->in[0]) {
        ob_test(l, o, lay->flags_event);
        ja_jcc(A, JCC_NE, in);
        l->plain_obj = x->in[0];
    }
    if (elem)
        ob_elems(l, JR_S1, o);
    else
        ob_props(l, JR_S1, o, x->aux);
    counted_store(l, n, o, v, old, k, elem ? 0 : slot_at(l, x->aux), in, valn, hole, c);
    ja_bind(A, back);
}

/* Room for one more element of the array `a` at its end, `b`; `t` is free. To `ex` when the element is there already, to `ok` when that is for the
   engine to do; goes on at `ex`. `how`: 1, the array's length is its number of elements; 2, an element that is a hole goes to the engine.
   With `val`, a value without a count, that one is stored, and it goes on at `end` behind the store. From bit 2 on `how` has the kind of a
   storage of numbers: the new element is written by the store behind this. */
static void append_fast(L *l, int a, int b, int t, uint32_t how, uint32_t ok, uint32_t ex, uint32_t val, uint32_t end)
{
    JAsm *A = &l->A;
    const JJLayout *lay = l->lay;
    uint32_t bad = val != JN_NONE ? lay->flags_event : 0;
    const uint32_t kind = how >> 2;

    how &= 3;
    ja_ld(A, JSZ_32, JR_S0, a, lay->off_arr_count);
    ja_cmp(A, 0, b, JR_S0);
    if (how == 2) {
        uint32_t end = ja_label(A);

        ja_jcc(A, JCC_AE, end);
        ob_elems(l, JR_S1, a);
        ja_ldx(A, JSZ_64, JR_S1, JR_S1, b);
        tag_of(l, JR_S0, JR_S1);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_UNINIT);
        ja_jcc(A, JCC_EQ, ok);
        ja_jmp(A, ex);
        ja_bind(A, end);
    } else {
        ja_jcc(A, JCC_B, ex);
    }
    ja_jcc(A, JCC_NE, ok);
    ja_ld(A, JSZ_32, JR_S1, a, lay->off_arr_size);
    ja_cmp(A, 0, JR_S0, JR_S1);
    ja_jcc(A, JCC_AE, ok);
    ob_shape(l, JR_S1, a);
    ja_ld(A, JSZ_64, t, JR_CTX, lay->off_ctx_array_shape);
    ja_cmp(A, 1, JR_S1, t);
    ja_jcc(A, JCC_NE, ok);
    ob_flags(l, JR_S1, a);
    ja_opi(A, JA_AND, 0, JR_S1, JR_S1, (int32_t)(lay->flags_plain | lay->fast_mask | bad));
    ja_cmpi(A, 0, JR_S1, (int32_t)(lay->flags_arr | lay->fast_mask));
    ja_jcc(A, JCC_NE, ok);
    ja_testi(A, JSZ_8, JR_CTX, lay->off_ctx_std, lay->std_mask);
    ja_jcc(A, JCC_EQ, ok);
    ja_opi(A, JA_ADD, 1, t, a, lay->off_arr_body);
    ja_ldt(A, JR_S1, t, -1, 0, JJ_TAG_INT, ok);
    ja_cmp(A, 0, JR_S1, b);
    if (how == 1) {
        ja_jcc(A, JCC_NE, ok);
        ja_opi(A, JA_ADD, 0, JR_S1, JR_S1, 1);
        ja_st(A, JSZ_32, JR_S1, t, 0);
    } else {
        /* `new Array(n)` filled from its start has its length before it has the elements */
        uint32_t longer = ja_label(A);

        ja_jcc(A, JCC_LT, ok);
        ja_jcc(A, JCC_NE, longer);
        ja_opi(A, JA_ADD, 0, JR_S1, JR_S1, 1);
        ja_st(A, JSZ_32, JR_S1, t, 0);
        ja_bind(A, longer);
        ja_opi(A, JA_ADD, 0, JR_S1, b, 1);
    }
    ja_st(A, JSZ_32, JR_S1, a, lay->off_arr_count);
    if (kind != 0) {
        ja_bind(A, ex);
        return;
    }
    ob_elems(l, t, a);
    if (val != JN_NONE) {
        ja_stx(A, JSZ_64, gp(l, val, JR_S1), t, b);
        ja_jmp(A, end);
    } else {
        load_const(l, JR_S1, (uint64_t)JJ_TAG_UNDEFINED << 48, 0);
        ja_stx(A, JSZ_64, JR_S1, t, b);
    }
    ja_bind(A, ex);
}

/* The value the store behind the node `n` puts into the element that `n` makes room for, when nothing comes between the two and the value has no
   count. JN_NONE: that store is made by itself. */
static uint32_t grown_value(L *l, uint32_t n)
{
    JGraph *g = l->g;
    JNode *x = jj_at(g, n), *y;
    uint32_t s = x->next;

    while (s != JN_NONE && jj_is_const(jj_at(g, s)))
        s = jj_at(g, s)->next;
    if (s == JN_NONE)
        return JN_NONE;
    y = jj_at(g, s);
    if (y->op != J_STORE_ELEM || y->in[0] != x->in[0] || y->in[1] != x->in[1] ||
        ((jj_at(g, y->in[2])->type & JT_COUNTED) && jj_at(g, y->in[2])->op != J_CONST_I32))
        return JN_NONE;
    l->grown_at = s;
    l->grown = ja_label(&l->A);
    return y->in[2];
}

/* The string in S0 is a slice of another one, or its characters are somewhere else: put into S0 what lies as far in front of its characters
   as the string itself does when they follow it. Takes S1. */
static void string_base(L *l)
{
    JAsm *A = &l->A;
    const JJLayout *lay = l->lay;
    uint32_t away = ja_label(A), end = ja_label(A);

    ja_testi(A, JSZ_16, JR_S0, lay->off_str_kind, lay->str_slice);
    ja_jcc(A, JCC_EQ, away);
    ja_ld(A, JSZ_32, JR_S1, JR_S0, lay->str_header + 8);
    ja_ld(A, JSZ_64, JR_S0, JR_S0, lay->str_header);
    ja_op(A, JA_ADD, 1, JR_S0, JR_S0, JR_S1);
    ja_jmp(A, end);
    ja_bind(A, away);
    ja_ld(A, JSZ_64, JR_S0, JR_S0, lay->str_header);
    ja_opi(A, JA_ADD, 1, JR_S0, JR_S0, -lay->str_header);
    ja_bind(A, end);
}

/* Is the comparison `n` made by the branch behind it? `c` is the branch's condition; negations in between are counted in `inv`. */
static int fusable(L *l, uint32_t br, uint32_t *cmp, int *inv)
{
    JGraph *g = l->g;
    uint32_t c = jj_at(g, br)->in[0], after = br;

    *inv = 0;
    for (;;) {
        JNode *x = jj_at(g, c);
        uint32_t s;

        if (g->uses[c] != 1 || x->block != jj_at(g, br)->block)
            return 0;
        /* only constants, which make no code, may stand between the two */
        for (s = x->next; s != after; s = jj_at(g, s)->next)
            if (s == JN_NONE || !jj_is_const(jj_at(g, s)))
                return 0;
        switch (x->op) {
        case J_BNOT:
            *inv ^= 1;
            after = c;
            c = x->in[0];
            continue;
        case J_ICMP: case J_FCMP: case J_VCMP: case J_LCMP: case J_TAGCMP: case J_NULLISH: case J_SHAPE_IS: case J_BC_IS:
        case J_WORD_FITS:
            *cmp = c;
            return 1;
        default:
            return 0;
        }
    }
}

/* Is a branch at the end of the block, or negations and then the branch, all that wants the truth value `n`? Then where it goes on when that is
   true and when it is not. */
static int fusable_test(L *l, uint32_t n, uint32_t *t, uint32_t *f, uint32_t *br)
{
    JGraph *g = l->g;
    JBlock *b = &g->b.v[jj_at(g, n)->block];
    uint32_t c, after = b->last;
    int inv = 0;

    if (l->g->cabi || jj_at(g, b->last)->op != J_BRANCH)
        return 0;
    for (c = jj_at(g, b->last)->in[0];; c = jj_at(g, c)->in[0]) {
        JNode *x = jj_at(g, c);
        uint32_t s;

        if (g->uses[c] != 1 || jj_at(g, c)->block != jj_at(g, n)->block)
            return 0;
        for (s = x->next; s != after; s = jj_at(g, s)->next)
            if (s == JN_NONE || !jj_is_const(jj_at(g, s)))
                return 0;
        if (c == n)
            break;
        if (x->op != J_BNOT)
            return 0;
        inv ^= 1;
        after = c;
    }
    *t = l->blabel[b->succ[inv]];
    *f = l->blabel[b->succ[!inv]];
    *br = b->last;
    return 1;
}

static int cc_not(int cc)
{
    switch (cc) {
    case JCC_EQ: return JCC_NE;
    case JCC_NE: return JCC_EQ;
    case JCC_LT: return JCC_GE;
    case JCC_LE: return JCC_GT;
    case JCC_GT: return JCC_LE;
    case JCC_GE: return JCC_LT;
    case JCC_B: return JCC_AE;
    case JCC_BE: return JCC_A;
    case JCC_A: return JCC_BE;
    case JCC_AE: return JCC_B;
    case JCC_O: return JCC_NO;
    default: return JCC_O;
    }
}

static int fcc_not(int cc)
{
    switch (cc) {
    case JCC_EQ: return JCC_NE;
    case JCC_NE: return JCC_EQ;
    case JCC_LT: return JCC_NLT;
    case JCC_LE: return JCC_NLE;
    case JCC_GT: return JCC_NGT;
    case JCC_GE: return JCC_NGE;
    case JCC_NLT: return JCC_LT;
    case JCC_NLE: return JCC_LE;
    case JCC_NGT: return JCC_GT;
    default: return JCC_GE;
    }
}

/* Compare a register with a 64-bit constant. `r` is not S1. */
static void cmp_const(L *l, int r, uint64_t v, int kind)
{
    if ((int64_t)v == (int32_t)v && !(l->A.link && kind == K_VALUE && is_ref_const(v))) {
        ja_cmpi(&l->A, 1, r, (int32_t)v);
        return;
    }
    load_const(l, JR_S1, v, kind);
    ja_cmp(&l->A, 1, r, JR_S1);
}
/* The same with the address of a shape: code for another process has it from its table, however small it is. */
static void cmp_shape(L *l, int r, const void *sh)
{
    if (!l->A.link) {
        cmp_const(l, r, (uint64_t)(uintptr_t)sh, K_VALUE);
        return;
    }
    load_const(l, JR_S1, (uint64_t)(uintptr_t)sh, 1);
    ja_cmp(&l->A, 1, r, JR_S1);
}

/* Compare node `n`, which is in register `a`, with a constant value. The word of an object is its value. */
static void cmp_value(L *l, uint32_t n, int a, uint64_t v, int kind)
{
    uint32_t w;

    if (jj_at(l->g, n)->rep == R_WORD && v >> 48 != JJ_TAG_OBJECT) {
        if (!jj_word(v, &w))
            lfail(l);
        ja_cmpi(&l->A, 0, a, (int32_t)w);
        return;
    }
    cmp_const(l, a, v, kind);
}

/* Set the flags for a comparison other than of doubles; returns the condition under which it holds. */
static int emit_flags(L *l, uint32_t n)
{
    JNode *x = jj_at(l->g, n);
    JAsm *A = &l->A;
    int a, b;
    int32_t mo;

#if QJS_WASM
    if (l->g->wasm && (x->flags & NF_BITS) && (x->op == J_ICMP || x->op == J_LCMP)) {
        a = gp(l, x->in[0], JR_S0);
        mo = 0;
        b = is_i32c(l, x->in[1], &mo) ? -1 : gp(l, x->in[1], JR_S1);
        ja_wtest(A, x->op == J_LCMP, a, b, mo);
        return (int)x->aux;
    }
#endif
    switch (x->op) {
    case J_ICMP:
        a = gp(l, x->in[0], JR_S0);
        if (jj_at(l->g, x->in[1])->op == J_CONST_I32) {
            ja_cmpi(A, 0, a, (int32_t)jj_at(l->g, x->in[1])->aux);
        } else if (in_slot(l, x->in[1], &mo)) {
            ja_cmpm32(A, a, JR_SLOT, mo);
        } else {
            b = gp(l, x->in[1], JR_S1);
            ja_cmp(A, 0, a, b);
        }
        return (int)x->aux;
    case J_VCMP: case J_LCMP:
        a = gp(l, x->in[0], JR_S0);
        if (jj_is_const(jj_at(l->g, x->in[1]))) {
            cmp_value(l, x->in[0], a, const_bits(l, jj_at(l->g, x->in[1])), const_kind(jj_at(l->g, x->in[1])));
        } else {
            b = gp(l, x->in[1], JR_S1);
            ja_cmp(A, 1, a, b);
        }
        return (int)x->aux;
    case J_TAGCMP:
        if (jj_at(l->g, x->in[0])->rep == R_WORD) {
            const uint32_t t = x->aux & 0xff;
            const int eq = x->aux >> 8 ? JCC_NE : JCC_EQ;

            a = gp(l, x->in[0], JR_S0);
            if (t == JJ_TAG_OBJECT) {
                ja_tsti(A, a, 7);
                return eq;
            }
            if (t == JJ_TAG_INT) {
                ja_tsti(A, a, 1);
                return x->aux >> 8 ? JCC_EQ : JCC_NE;
            }
            if (t == JJ_TAG_STRING || t == JJ_TAG_ROPE) {
                ja_opi(A, JA_AND, 0, JR_S0, a, 7);
                ja_cmpi(A, 0, JR_S0, t == JJ_TAG_STRING ? 2 : 4);
            } else if (t == JJ_TAG_BOOL) {
                ja_opi(A, JA_AND, 0, JR_S0, a, ~8);
                ja_cmpi(A, 0, JR_S0, 6);
            } else {
                ja_cmpi(A, 0, a, (int32_t)((t - JJ_TAG_BOOL) << 4 | 6));
            }
            return eq;
        }
        tag_of(l, JR_S0, gp(l, x->in[0], JR_S0));
        ja_cmpi(A, 0, JR_S0, (int32_t)(x->aux & 0xff));
        return x->aux >> 8 ? JCC_NE : JCC_EQ;
    case J_NULLISH:
        if (jj_at(l->g, x->in[0])->rep == R_WORD) {
            /* the two words are one bit apart */
            ja_opi(A, JA_SUB, 0, JR_S0, gp(l, x->in[0], JR_S0), 0x16);
            ja_tsti(A, JR_S0, ~0x10u);
            return x->aux ? JCC_NE : JCC_EQ;
        }
        tag_of(l, JR_S0, gp(l, x->in[0], JR_S0));
        ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, JJ_TAG_NULL);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_UNDEFINED - JJ_TAG_NULL);
        return x->aux ? JCC_A : JCC_BE;
    case J_SHAPE_IS:
        ob_shape_is(l, gp(l, x->in[0], JR_S0), l->g->in->shapes[x->aux].sh);
        return JCC_EQ;
    default:                            /* J_BC_IS */
        a = gp(l, x->in[0], JR_S0);
        ja_ld(A, JSZ_64, JR_S0, a, l->lay->off_fn_bc);
        cmp_const(l, JR_S0, l->g->consts.v[x->aux], K_VALUE);
        return JCC_EQ;
    }
}

static void emit_branch(L *l, uint32_t n, uint32_t nextb)
{
    JNode *x = jj_at(l->g, n);
    JBlock *b = &l->g->b.v[x->block];
    uint32_t t = b->succ[0], f = b->succ[1], cmp;
    int inv = 0, cc;

#if QJS_WASM
    if (l->g->wasm && x->aux != 0) {
        l->wpads[x->aux].to = f;
        if (t != nextb)
            ja_jmp(&l->A, l->blabel[t]);
        return;
    }
#endif
    if (fusable(l, n, &cmp, &inv)) {
        JNode *c = jj_at(l->g, cmp);

        if (c->op == J_FCMP) {
            int a = fpr(l, c->in[0], JF_S0), d = fpr(l, c->in[1], JF_S1);

#if QJS_WASM
            l->A.single = jj_at(l->g, c->in[0])->rep == R_F32;
#endif
            cc = inv ? fcc_not((int)c->aux) : (int)c->aux;
            if (t == nextb) {
                cc = fcc_not(cc);
                t = f;
                f = nextb;
            }
            ja_fjcc(&l->A, cc, a, d, l->blabel[t]);
            if (f != nextb)
                ja_jmp(&l->A, l->blabel[f]);
            return;
        }
        if (c->op == J_WORD_FITS) {
            if (inv) {
                t = b->succ[1];
                f = b->succ[0];
            }
            check_word(l, c->in[0], l->blabel[f]);
            if (t != nextb)
                ja_jmp(&l->A, l->blabel[t]);
            return;
        }
        cc = emit_flags(l, cmp);
        if (inv)
            cc = cc_not(cc);
    } else {
        ja_cmpi(&l->A, 0, gp(l, x->in[0], JR_S0), 0);
        cc = JCC_NE;
    }
    if (t == nextb) {
        cc = cc_not(cc);
        t = f;
        f = nextb;
    }
    ja_jcc(&l->A, cc, l->blabel[t]);
    if (f != nextb)
        ja_jmp(&l->A, l->blabel[f]);
}

/* A whole double as an int32: leaves for a fraction, a value out of range, and -0. `d` is not S0. */
static void whole_int(L *l, int d, int a, uint32_t ex)
{
    JAsm *A = &l->A;
    uint32_t ok = ja_label(A);

    ja_f2i(A, 0, d, a);
    ja_i2f(A, 0, JF_S1, d);
    ja_fjcc(A, JCC_NE, JF_S1, a, ex);
    ja_cmpi(A, 0, d, 0);
    ja_jcc(A, JCC_NE, ok);
    ja_f2g(A, JR_S0, a);
    ja_cmpi(A, 1, JR_S0, 0);
    ja_jcc(A, JCC_NE, ex);
    ja_bind(A, ok);
}

/* S0 *= c, with S1 kept: on arm64 a multiplication by a constant needs a register for it. */
static void mul_scratch(L *l, int32_t c)
{
#if JJ_X64
    ja_opi(&l->A, JA_MUL, 0, JR_S0, JR_S0, c);
#else
    /* the link register is free between calls */
    ja_movi(&l->A, 30, (uint32_t)c);
    ja_op(&l->A, JA_MUL, 0, JR_S0, JR_S0, 30);
#endif
}

/*
 * S0 = the value of the int32 node `n` divided by `c` >= 2, cut off. Multiplies by the reciprocal, scaled so that the error stays below one
 * (Granlund and Montgomery); the product fits 64 bits. Uses S1.
 */
static void div_const(L *l, uint32_t n, uint32_t c)
{
    JAsm *A = &l->A;
    int bits = 32 - __builtin_clz(c - 1), a = gp(l, n, JR_S0);
    uint64_t m = ((uint64_t)1 << (31 + bits)) / c + 1;

    ja_mov32(A, JR_S0, a);
    if (!(jj_at(l->g, n)->flags & NF_NONNEG)) {
        ja_opi(A, JA_SHL, 1, JR_S0, JR_S0, 32);
        ja_opi(A, JA_SAR, 1, JR_S0, JR_S0, 32);
    }
    ja_movi(A, JR_S1, m);
    ja_op(A, JA_MUL, 1, JR_S0, JR_S0, JR_S1);
    ja_opi(A, JA_SAR, 1, JR_S0, JR_S0, 31 + bits);
    if (!(jj_at(l->g, n)->flags & NF_NONNEG)) {
        /* towards zero: a negative quotient was rounded down */
        ja_opi(A, JA_SHR, 1, JR_S1, JR_S0, 63);
        ja_op(A, JA_ADD, 0, JR_S0, JR_S0, JR_S1);
    }
}

static int alu_of(int op)
{
    switch (op) {
    case J_IADD: case J_IADDW: return JA_ADD;
    case J_ISUB: case J_ISUBW: return JA_SUB;
    case J_IMUL: case J_IMULW: return JA_MUL;
    case J_IAND: return JA_AND;
    case J_IOR: return JA_OR;
    case J_IXOR: return JA_XOR;
    case J_ISHL: return JA_SHL;
    case J_ISAR: return JA_SAR;
    default: return JA_SHR;
    }
}

static int ta_size(int kind)
{
    switch (kind) {
    case TA_I8: return JSZ_8S;
    case TA_U8: case TA_U8C: return JSZ_8;
    case TA_I16: return JSZ_16S;
    case TA_U16: return JSZ_16;
    default: return JSZ_32;
    }
}

/* Is the value of a node in general register `r`? */
static int holds(L *l, uint32_t n, int r)
{
    const JLoc *o = &l->al->loc[n];

    return !jj_is_const(jj_at(l->g, n)) && o->reg == r && !o->fp;
}

static void emit_backs(L *l)
{
    JAsm *A = &l->A;
    uint32_t i;

    for (i = 0; i < l->notes.n; i++) {
        const LNote *o = &l->notes.v[i];

        ja_bind(A, o->in);
        if (o->v >= 0)
            ja_mov(A, JR_S0, o->v);
#if JJ_X64
        if (l->lay->one_head) {                 /* js_rc_usual */
            const uint32_t look = ja_label(A);

            rc_cmp(l, JR_S0, (int16_t)0x8002);
            ja_jcc(A, JCC_LE, look);
            rc_cmp(l, JR_S0, (int16_t)0xc000);
            ja_jcc(A, JCC_LT, o->back);
            ja_bind(A, look);
        }
#endif
        ja_call_keep(A, JH_K_NOTE);
#if JJ_X64
        if (l->lay->one_head) {
            ja_jcc(A, JCC_EQ, o->back);
            rc_step(l, JR_S0, 1);               /* the helper counts it itself */
            ja_jmp(A, o->slow);
            continue;
        }
#endif
        ja_jcc(A, JCC_NE, o->slow);
        ja_jmp(A, o->back);
    }
    for (i = 0; i < l->backs.n; i++) {
        const LBack *o = &l->backs.v[i];
        JNode *x = jj_at(l->g, o->node);
        int d = l->al->loc[o->node].reg, sub = x->op == J_ISUB;
        int32_t v;

        ja_bind(A, o->in);
        if (!holds(l, x->in[0], d))
            ja_op(A, JA_SUB, 0, d, sub ? gp(l, x->in[0], JR_S1) : d, sub ? d : gp(l, x->in[0], JR_S1));
        else if (is_i32c(l, x->in[1], &v))
            ja_opi(A, sub ? JA_ADD : JA_SUB, 0, d, d, v);
        else
            ja_op(A, sub ? JA_ADD : JA_SUB, 0, d, d, gp(l, x->in[1], JR_S1));
        ja_jmp(A, o->exit);
    }
}

static void emit_poll(L *l, uint32_t n)
{
    JAsm *A = &l->A;
    LCold *c = cold(l, n, -1, 0);
    uint32_t in, back;

    if (c == NULL)
        return;
    c->exit = exit_label(l, n);
    /* registers C keeps are written too when they hold counted values; writing all is as good */
    c->site = new_site(l, n, c->gsave | 0x80000000u);
    in = c->in;
    back = c->back;
    if (jj_at(l->g, n)->in[0] != JN_NONE) {
        /* the loop's counter says when: the stub does the count for all the turns since */
        ja_tsti(A, gp(l, jj_at(l->g, n)->in[0], JR_S1), (jj_at(l->g, n)->aux ? POLL_TURNS_PARK : POLL_TURNS) - 1);
        ja_jcc(A, JCC_EQ, in);
        ja_bind(A, back);
        return;
    }
    /* one count; what else there is to look at is looked at every so many turns, in the stub. A loop that parks nothing has nothing else */
    ja_addm32(A, JR_CTX, jj_at(l->g, n)->aux ? l->lay->off_ctx_tick : l->lay->off_ctx_counter, -1);
    ja_jcc(A, JCC_LE, in);
    ja_bind(A, back);
}

/* Where a load with a check reads: a register, and an index or an offset. */
static void place_of(L *l, const JNode *x, int *base, int *idx, int32_t *off)
{
    int32_t cv;

    *idx = -1;
    *off = 0;
    if (x->op == J_TLOAD_ABS) {
        load_const(l, JR_S0, l->g->consts.v[x->aux], 0);
        *base = JR_S0;
        return;
    }
    *base = gp(l, x->in[0], JR_S0);
    if (x->op != J_TLOAD_ELEM)
        *off = x->op == J_TLOAD_SLOT ? JJ_OFF(x->aux) : (int32_t)x->aux;
    else if (elem_at(l, x->in[1], &cv))
        *off = cv;
    else
        *idx = gp(l, x->in[1], JR_S1);
}

#if QJS_WASM
#include "quickjs-wasm-lower.inc"
#endif

static void emit_node(L *l, uint32_t n, uint32_t nextb)
{
    JNode *x = jj_at(l->g, n);
    JAsm *A = &l->A;
    const JJLayout *lay = l->lay;
    uint32_t ex = JN_NONE, ok;
    int a, b, d, k;
    int32_t cv;
    LCold *c;

    l->pos = l->al->pos[n];
    if ((jj_ops[x->op].flags & (OF_CALL | OF_JCALL | OF_SITE)) || (jj_ops[x->op].wr != 0 && x->op != J_STORE_SLOT && x->op != J_STORE_ELEM && x->op != J_STORE_NUM && x->op != J_PATCH))
        l->plain_obj = JN_NONE;
#if QJS_WASM
    if (l->g->wasm && emit_wasm(l, n))
        return;
#endif
    if (jj_ops[x->op].flags & (OF_COLD | OF_SITE))
        find_live(l);                       /* for the stub, the slot map, and registers to work with */
    if ((jj_ops[x->op].flags & OF_CHECK) && !(x->flags & NF_KNOWN) && x->op != J_PATCH && x->op != J_EXIT && x->op != J_POLL &&
        x->op != J_STORE_ELEM) {
        ex = exit_label(l, n);
#if QJS_JIT_DEBUG
        /* a stress mode: every so many checks fail although they hold */
        if (l->g->in->exit_every > 0 && !(x->op == J_CHECK_NOTUNINIT && x->aux != 0) && ++l->nchecks % (uint32_t)l->g->in->exit_every == 0)
            ja_jmp(A, ex);
#endif
    }
    switch (x->op) {
    case J_NOP: case J_CONST: case J_CONST_I32: case J_CONST_BOOL: case J_CONST_F64: case J_PHI: case J_VOBJ:
        break;
    case J_PARAM: case J_THIS: case J_CALLEE:
        /* already in memory */
        if (l->al->loc[n].reg != JJ_NOREG)
            ja_ld(A, JSZ_64, l->al->loc[n].reg, JR_SLOT, slot_off(l, l->al->loc[n].slot));
        break;
    case J_OSR: {
        d = gdst(l, n, JR_S1);
        ja_ld(A, JSZ_64, JR_S0, JR_CTX, lay->off_ctx_osr);
        ja_ld(A, JSZ_64, JR_S0, JR_S0, JD_KIND(x->aux) == JD_VAR ? lay->off_run_var_buf : lay->off_run_fr);
        ja_ld(A, JSZ_64, d, JR_S0, 8 * (int32_t)JD_IDX(x->aux));
        gput(l, n, d);
        break;
    }

    case J_OSRPTR:
        d = gdst(l, n, JR_S0);
        ja_ld(A, JSZ_64, d, JR_CTX, lay->off_ctx_osr);
        if (x->aux != 0)
            ja_ld(A, JSZ_64, d, d, x->aux == 1 ? lay->off_run_fr : x->aux == 2 ? lay->off_run_var_buf : lay->off_run_arg_buf);
        gput(l, n, d);
        break;
    case J_ACT_ARGC: case J_ACT_ARGV:
        d = gdst(l, n, JR_S0);
        ja_ld(A, JSZ_64, JR_S0, JR_CTX, lay->off_ctx_rt);
        ja_ld(A, JSZ_64, JR_S0, JR_S0, lay->off_rt_act);
        if (x->op == J_ACT_ARGC)
            ja_ld(A, JSZ_32, d, JR_S0, lay->off_act_argc);
        else
            ja_ld(A, JSZ_64, d, JR_S0, lay->off_act_argv);
        gput(l, n, d);
        break;
    case J_RUN_ARGC:
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S0);
        ja_ld(A, JSZ_16, d, a, lay->off_run_argc);
        gput(l, n, d);
        break;
    case J_ARG_EL: {
        /* a declared one is where the function assigns to it */
        int ix = gp(l, x->in[1], JR_S1);

        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S0);
        if (x->aux == JN_NONE) {
            ja_ldx(A, JSZ_64, d, a, ix);
            gput(l, n, d);
            break;
        }
        if (x->aux != 0) {
            uint32_t far = ja_label(A), end = ja_label(A);

            ja_cmpi(A, 0, ix, (int32_t)x->aux);
            ja_jcc(A, JCC_AE, far);
            ja_ld(A, JSZ_64, JR_S0, a, lay->off_run_arg_buf);
            ja_jmp(A, end);
            ja_bind(A, far);
            ja_ld(A, JSZ_64, JR_S0, a, lay->off_run_argv);
            ja_bind(A, end);
        } else {
            ja_ld(A, JSZ_64, JR_S0, a, lay->off_run_argv);
        }
        ja_ldx(A, JSZ_64, d, JR_S0, ix);
        gput(l, n, d);
        break;
    }
    case J_FR_LD: case J_LOAD_VAR:
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S0);
        ja_ld(A, JSZ_64, d, a, (int32_t)x->aux);
        gput(l, n, d);
        break;
    case J_RELOAD:
        if (l->al->loc[n].reg == JJ_NOREG && !l->al->loc[n].slot_live)
            break;                          /* read from the place of the value itself */
        if (JJ_IS_FP(x->rep))
            fput(l, n, fpr(l, x->in[0], fdst(l, n, JF_S0)));
        else
            gput(l, n, gp(l, x->in[0], gdst(l, n, JR_S0)));
        break;
    case J_UNHOLE: {
        uint32_t whole = ja_label(A);

        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S1);
        ja_mov(A, d, a);
        tag_of(l, JR_S0, d);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_UNINIT);
        ja_jcc(A, JCC_NE, whole);
        ja_movi(A, d, JJ_UNDEFINED);
        ja_bind(A, whole);
        gput(l, n, d);
        break;
    }
    case J_ITER: {
        int32_t w = 8 * (int32_t)x->aux;
        int t, ix, arr;
        uint32_t in, back, site;

        d = gdst(l, n, JR_S1);
        c = cold(l, n, d, 0);
        if (c == NULL)
            break;
        in = c->in;
        back = c->back;
        site = new_site(l, n, c->gsave | 0x80000000u);
        l->colds.v[l->colds.n - 1].site = site;
        t = temp(l);
        ix = temp(l);
        if (t < 0 || ix < 0) {
            ja_jmp(A, in);
            ja_bind(A, back);
            gput(l, n, d);
            break;
        }
        arr = t;
        a = gp(l, x->in[0], JR_S0);
        /* the innermost control entry is this loop's */
        ja_ld(A, JSZ_16, ix, a, lay->off_run_nctl);
        ja_cmpi(A, 0, ix, 0);
        ja_jcc(A, JCC_EQ, in);
        ja_ld(A, JSZ_64, t, a, lay->off_run_ctl);
        ja_opi(A, JA_SHL, 0, ix, ix, __builtin_ctz((uint32_t)lay->ctl_size));     /* 32 bytes */
        ja_op(A, JA_ADD, 1, JR_S0, t, ix);
        ja_opi(A, JA_SUB, 1, JR_S0, JR_S0, lay->ctl_size);
        ja_ld(A, JSZ_8, JR_S1, JR_S0, lay->off_ctl_kind);
        ja_cmpi(A, 0, JR_S1, lay->ctl_iter);
        ja_jcc(A, JCC_NE, in);
        /* and it walks a plain array that has its elements in a row */
        b = gp(l, x->in[1], JR_S1);
        ja_ld(A, JSZ_64, arr, b, w);
        ja_ld(A, JSZ_64, JR_S1, b, w + 8);
        tag_of(l, JR_S1, JR_S1);
        ja_cmpi(A, 0, JR_S1, 12);                       /* the marker of a cursor */
        ja_jcc(A, JCC_NE, in);
        tag_of(l, JR_S1, arr);
        ja_cmpi(A, 0, JR_S1, JJ_TAG_OBJECT);
        ja_jcc(A, JCC_NE, in);
        ob_test_fast(l, arr);
        ja_jcc(A, JCC_EQ, in);
        if (lay->off_arr_store != 0) {
            uint32_t values = ja_label(A);

            ja_testi(A, JSZ_8, arr, lay->off_fast_byte, lay->holey_mask);
            ja_jcc(A, JCC_EQ, values);
            ja_cmpmi32(A, arr, lay->off_arr_store, 0);
            ja_jcc(A, JCC_NE, in);
            ja_bind(A, values);
        } else {
            ob_kind(l, JR_S1, arr);
            ja_opi(A, JA_AND, 0, JR_S1, JR_S1, 0x3f);
            ja_cmpi(A, 0, JR_S1, 0);
            ja_jcc(A, JCC_NE, in);
        }
        ja_ld(A, JSZ_32, ix, JR_S0, lay->off_ctl_pc);
        ja_ld(A, JSZ_32, JR_S1, arr, lay->off_arr_count);
        ja_cmp(A, 0, ix, JR_S1);
        ja_jcc(A, JCC_AE, in);
        ob_elems(l, arr, arr);
        ja_ldx(A, JSZ_64, arr, arr, ix);
        tag_of(l, JR_S1, arr);
        ja_cmpi(A, 0, JR_S1, JJ_TAG_UNINIT);
        ja_jcc(A, JCC_EQ, in);                          /* a hole */
        ja_opi(A, JA_ADD, 0, ix, ix, 1);
        ja_st(A, JSZ_32, ix, JR_S0, lay->off_ctl_pc);
        ja_mov(A, d, arr);
        ja_bind(A, back);
        gput(l, n, d);
        break;
    }
    case J_FR_ST:
        a = gp(l, x->in[0], JR_S0);
        ja_st(A, JSZ_64, gp(l, x->in[1], JR_S1), a, (int32_t)x->aux);
        break;
    case J_STORE_VAR: case J_STORE_ABS: {
        /* the variable owns its value: plain only when neither the old nor the new one is counted */
        uint32_t vn = x->in[x->op == J_STORE_VAR];
        JNode *val = jj_at(l->g, vn);
        int32_t off = x->op == J_STORE_VAR ? (int32_t)x->aux : 0;

        if (l->small && x->op == J_STORE_VAR && keep_here(l, n, -1, JN_NONE, JN_NONE, JN_NONE))
            break;
        c = cold(l, n, -1, 0);
        if (c == NULL)
            break;
        ok = c->in;
        k = (int)c->back;
        if (x->op == J_STORE_VAR)
            a = gp(l, x->in[0], JR_S0);
        else
            load_const(l, a = JR_S0, l->g->consts.v[x->aux], 0);
        b = !jj_is_const(val) && l->al->loc[vn].reg != JJ_NOREG ? l->al->loc[vn].reg : temp(l);
        d = b < 0 ? -1 : temp(l);
        if (d >= 0) {
            ja_mov(A, JR_S1, a);
            gp(l, vn, b);
            if (x->op == J_STORE_VAR && jj_at(l->g, x->in[0])->op == J_CELL_PTR && l->lay->y_cls != NULL) {
                /* a value in a nursery cell is not counted: the helper makes the cell an ordinary one first */
                uint32_t old_free = ja_label(A);

                if (!(val->type & JT_COUNTED)) {
                    ja_ld(A, JSZ_64, d, JR_S1, off);
                    if_free(l, d, old_free);
                }
                ja_mov(A, JR_S0, JR_S1);
                ja_opi(A, JA_SHR, 1, JR_S0, JR_S0, 30);
                ja_cmpi(A, 0, JR_S0, (int32_t)l->lay->y_region);
                ja_jcc(A, JCC_EQ, ok);
                ja_bind(A, old_free);
            }
            /* the cell itself: what a nursery cell names is not counted */
            counted_store(l, n, jj_at(l->g, x->in[0])->type & JT_CELL && x->op == J_STORE_VAR ? JR_S1 : -1, b, d, -1, off, ok, vn, JN_NONE, NULL);
            ja_bind(A, (uint32_t)k);
            break;
        }
        ja_ld(A, JSZ_64, JR_S1, a, off);
        tag_of(l, JR_S1, JR_S1);
        ja_cmpi(A, 0, JR_S1, JJ_TAG_COUNTED_END);
        ja_jcc(A, JCC_B, ok);
        b = gp(l, vn, JR_S1);
        if (val->type & JT_COUNTED) {
            /* b may be the second scratch, which holds the tag for a moment */
            tag_of(l, JR_S1, b);
            ja_cmpi(A, 0, JR_S1, JJ_TAG_COUNTED_END);
            ja_jcc(A, JCC_B, ok);
            b = gp(l, vn, JR_S1);
        }
        ja_st(A, JSZ_64, b, a, off);
        ja_bind(A, (uint32_t)k);
        break;
    }

    /* control */
    case J_JUMP: {
        uint32_t to = l->g->b.v[x->block].succ[0];

        phi_moves(l, x->block, to);
        if (to != nextb)
            ja_jmp(A, l->blabel[to]);
        break;
    }
    case J_BRANCH: emit_branch(l, n, nextb); break;
    case J_RETURN:
        ja_mov(A, JR_RET, gp(l, x->in[0], JR_RET));
        ja_epilogue(A);
        break;
    case J_EXIT: ja_jmp(A, exit_label(l, n)); break;
    case J_PATCH: {
        JSJitPatch p;

        if (A->far) {
            ja_testlink(A, JJ_LINK_DEAD);
            ja_jcc(A, JCC_NE, exit_label(l, n));
            break;
        }
        pad(A);
        p.at = A->len;
        p.stub = exit_label(l, n);          /* its position is filled in at the end */
        if (!jj_push(l->g->a, &l->patches, p) || !jj_push(A->a, &A->keep, p.at))
            lfail(l);
        A->guard = A->len + JJ_PATCH_BYTES;
        break;
    }
    case J_POLL: emit_poll(l, n); break;
    case J_COUNT: ja_addm32(A, gp(l, x->in[0], JR_S0), 0, 1); break;

    /* checks */
    case J_CHECK_OBJ:
        if (x->aux == 1)
            break;                          /* only keeps the object */
        a = gp(l, x->in[0], JR_S1);
        if (jj_at(l->g, x->in[0])->rep == R_WORD) {
            if (!(x->flags & NF_KNOWN)) {
                ja_tsti(A, a, 7);
                ja_jcc(A, JCC_NE, ex);
            }
        } else if (!(x->flags & NF_KNOWN)) {
            tag_of(l, JR_S0, a);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
            ja_jcc(A, JCC_NE, ex);
        }
        gput(l, n, a);
        break;
    case J_CHECK_STR: case J_CHECK_NOTUNINIT:
        a = gp(l, x->in[0], JR_S1);
        if (jj_at(l->g, x->in[0])->rep == R_WORD) {
            d = gdst(l, n, JR_S1);
            word_text(l, d, a, ex);
            gput(l, n, d);
            break;
        }
        tag_of(l, JR_S0, a);
        ja_cmpi(A, 0, JR_S0, x->op == J_CHECK_STR ? JJ_TAG_STRING : JJ_TAG_UNINIT);
        ja_jcc(A, x->op == J_CHECK_STR ? JCC_NE : JCC_EQ, ex);
        gput(l, n, a);
        break;
    case J_CHECK_PRIM: {
        uint32_t ok = ja_label(A);

        a = gp(l, x->in[0], JR_S1);
        tag_of(l, JR_S0, a);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE);
        ja_jcc(A, JCC_AE, ok);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_STRING);
        ja_jcc(A, JCC_EQ, ok);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_ROPE);
        ja_jcc(A, JCC_EQ, ok);
        ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, JJ_TAG_INT);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_UNDEFINED - JJ_TAG_INT);
        ja_jcc(A, JCC_A, ex);
        ja_bind(A, ok);
        gput(l, n, a);
        break;
    }
    case J_CHECK_NUM: {
        uint32_t ok = ja_label(A);

        a = gp(l, x->in[0], JR_S1);
        tag_of(l, JR_S0, a);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE);
        ja_jcc(A, JCC_AE, ok);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_INT);
        ja_jcc(A, JCC_NE, ex);
        ja_bind(A, ok);
        gput(l, n, a);
        break;
    }
    case J_CHECK_TEXT:
        a = gp(l, x->in[0], JR_S1);
        tag_of(l, JR_S0, a);
        ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, JJ_TAG_ROPE);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_STRING - JJ_TAG_ROPE);
        ja_jcc(A, JCC_A, ex);
        gput(l, n, a);
        break;
    case J_CHECK_FLAT:
        d = gdst(l, n, JR_S1);
        c = cold(l, n, d, 0);
        if (c == NULL)
            break;
        c->exit = ex;
        k = (int)c->back;
        a = gp(l, x->in[0], JR_S1);
        tag_of(l, JR_S0, a);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_STRING);
        ja_jcc(A, JCC_NE, c->in);
        ja_mov(A, d, a);
        ja_bind(A, (uint32_t)k);
        gput(l, n, d);
        break;
    case J_UNBOX_I32: case J_TO_BITS: {
        uint32_t back;

        d = gdst(l, n, JR_S1);
        if (jj_at(l->g, x->in[0])->rep == R_WORD) {
            a = gp(l, x->in[0], JR_S1);
            ja_tsti(A, a, 1);
            ja_jcc(A, JCC_EQ, ex);
            ja_opi(A, JA_SAR, 0, d, a, 1);
            gput(l, n, d);
            break;
        }
        c = cold(l, n, d, 0);
        if (c == NULL)
            break;
        c->exit = ex;
        back = c->back;
        a = gp(l, x->in[0], JR_S1);
        tag_of(l, JR_S0, a);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_INT);
        ja_jcc(A, JCC_NE, c->in);
        ja_mov32(A, d, a);
        ja_bind(A, back);
        gput(l, n, d);
        break;
    }
    case J_UNBOX_F64: case J_TO_NUM: {
        uint32_t dbl = ja_label(A), in, back;

        d = fdst(l, n, JF_S0);
        if (jj_at(l->g, x->in[0])->rep == R_WORD) {
            a = gp(l, x->in[0], JR_S1);
            ja_tsti(A, a, 1);
            ja_jcc(A, JCC_EQ, ex);
            ja_opi(A, JA_SAR, 0, JR_S0, a, 1);
            ja_i2f(A, 0, d, JR_S0);
            fput(l, n, d);
            break;
        }
        c = cold(l, n, d, 1);
        if (c == NULL)
            break;
        c->exit = ex;
        in = c->in;
        back = c->back;
        ok = ja_label(A);
        a = gp(l, x->in[0], JR_S1);
        tag_of(l, JR_S0, a);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE);
        ja_jcc(A, JCC_AE, dbl);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_INT);
        ja_jcc(A, JCC_NE, x->op == J_TO_NUM ? in : ex);
        ja_i2f(A, 0, d, a);
        ja_jmp(A, ok);
        ja_bind(A, dbl);
        ja_g2f(A, d, a);
        ja_fjcc(A, JCC_NE, d, d, in);       /* NaN, or a subnormal stored in a NaN pattern */
        ja_bind(A, ok);
        ja_bind(A, back);
        fput(l, n, d);
        break;
    }
    case J_CHECK_SHAPE:
#if JJ_X64
        if (lay->one_head && !l->g->in->link) {
            LFlag f = { ja_label(A), ja_label(A), ex, gp(l, x->in[0], JR_S0), l->g->in->shapes[x->aux].sh };

            ja_cmpmi32(A, f.o, lay->off_shape, (int32_t)((uint32_t)(uintptr_t)f.sh | 0x80000000u));
            ja_jcc(A, JCC_NE, f.in);
            ja_bind(A, f.back);
            if (!jj_push(l->g->a, &l->flagged, f))
                lfail(l);
            break;
        }
#endif
        ob_shape_is(l, gp(l, x->in[0], JR_S0), l->g->in->shapes[x->aux].sh);
        ja_jcc(A, JCC_NE, ex);
        break;
    case J_CHECK_SHAPES:
        a = gp(l, x->in[0], JR_S0);
        ob_shape(l, JR_S0, a);
        ok = ja_label(A);
        for (k = 0; k < (int)(x->aux & 15); k++) {
            cmp_shape(l, JR_S0, l->g->in->shapes[l->g->shlist.v[(x->aux >> 4) + (uint32_t)k]].sh);
            if (k + 1 < (int)(x->aux & 15))
                ja_jcc(A, JCC_EQ, ok);
            else
                ja_jcc(A, JCC_NE, ex);
        }
        ja_bind(A, ok);
        break;
    case J_CHECK_CLASS:
        a = gp(l, x->in[0], JR_S0);
        ob_class(l, JR_S0, a);
        ja_cmpi(A, 0, JR_S0, (int32_t)x->aux);
        ja_jcc(A, JCC_NE, ex);
        break;
    case J_CHECK_LENGTH:
        ob_has_length(l, gp(l, x->in[0], JR_S0));
        ja_jcc(A, JCC_AE, ex);
        break;
    case J_CHECK_ARR:
        ob_is_array(l, gp(l, x->in[0], JR_S0), x->aux >> 1 == JJ_ANY_STORE ? 2 : x->aux > 1);
        if (lay->off_arr_store == 0) {
            ja_jcc(A, JCC_NE, ex);
        } else if (x->aux >> 1 == JJ_ANY_STORE) {
            ja_jcc(A, JCC_NE, ex);
        } else if (x->aux > 1) {
            ja_jcc(A, JCC_NE, ex);
            a = gp(l, x->in[0], JR_S0);
            ja_ld(A, JSZ_32, JR_S0, a, lay->off_arr_store);
            ja_cmpi(A, 0, JR_S0, (int32_t)(x->aux >> 1));
            ja_jcc(A, JCC_NE, ex);
        } else {
            uint32_t ok = ja_label(A);

            /* one without holes, as most are, passes with one comparison; the other may have holes or another storage */
            ja_jcc(A, JCC_EQ, ok);
            ob_is_array(l, gp(l, x->in[0], JR_S0), 1);
            ja_jcc(A, JCC_NE, ex);
            a = gp(l, x->in[0], JR_S0);
            ja_ld(A, JSZ_32, JR_S0, a, lay->off_arr_store);
            ja_cmpi(A, 0, JR_S0, 0);
            ja_jcc(A, JCC_NE, ex);
            ja_bind(A, ok);
        }
        break;
    case J_CHECK_PLAIN: {
        const uint32_t room = x->aux & ~JJ_NO_ROOM;
        const int without = x->aux & JJ_NO_ROOM ? JCC_AE : JCC_B;

        a = gp(l, x->in[0], JR_S0);
        if (room != 0 && lay->one_head) {
            ob_room(l, a, room);
            ja_jcc(A, without, ex);
            a = gp(l, x->in[0], JR_S0);
        } else if (room != 0 && lay->small_head) {      /* a block of this size or a larger one */
            ja_ld(A, JSZ_8, JR_S1, a, lay->off_bsi);
            ja_cmpi(A, 0, JR_S1, lay->plain_bsi[room]);
            ja_jcc(A, without, ex);
        }
        ob_flags(l, JR_S0, a);
        if (room != 0 && !lay->small_head) {    /* the room is what lies above the flags in their word */
            ja_cmpi(A, 0, JR_S0, (int32_t)(room * lay->flags_watched * 2));
            ja_jcc(A, without, ex);
        }
        ja_opi(A, JA_AND, 0, JR_S0, JR_S0, (int32_t)lay->flags_plain);
        ja_cmpi(A, 0, JR_S0, (int32_t)lay->flags_ext);
        ja_jcc(A, JCC_NE, ex);
        break;
    }
    case J_CHECK_WORD:
        check_word(l, x->in[0], ex);
        break;
    case J_WORD_OF:
        if (jj_at(l->g, x->in[0])->rep == R_TAG) {
            /* an object's value is its word; where there can be none an int comes first, and the rest is out of the way */
            const int may = jj_at(l->g, x->in[0])->type;

            find_live(l);
            a = gp(l, x->in[0], JR_S1);
            d = gdst(l, n, JR_S0);
            c = cold(l, n, d, 0);
            if (c == NULL)
                break;
            c->exit = ex;
            ok = c->back;
            ja_opi(A, JA_SHR, 1, JR_S0, a, 32);
            if ((may & JT_OBJ) || !(may & JT_INT)) {
                ja_cmpi(A, 0, JR_S0, 0);
                ja_jcc(A, JCC_NE, c->in);
                ja_mov32(A, d, a);
            } else {
                ja_cmpi(A, 0, JR_S0, JJ_TAG_INT << 16);
                ja_jcc(A, JCC_NE, c->in);
                ja_ovf(A, JA_ADD, JR_S0, a, a, ex);
                ja_opi(A, JA_ADD, 0, d, JR_S0, 1);
            }
            ja_bind(A, ok);
            gput(l, n, d);
            break;
        }
        a = gp(l, x->in[0], JR_S1);
        if (x->aux) {
            d = gdst(l, n, JR_S0);
            ja_twice1(A, d, a);
        } else {
            ja_ovf(A, JA_ADD, JR_S0, a, a, ex);
            d = gdst(l, n, JR_S0);
            ja_opi(A, JA_ADD, 0, d, JR_S0, 1);
        }
        gput(l, n, d);
        break;
    case J_CHECK_BC:
        a = gp(l, x->in[0], JR_S1);
        ob_class(l, JR_S0, a);
        ja_cmpi(A, 0, JR_S0, lay->cls_bytecode_fn);
        ja_jcc(A, JCC_NE, ex);
        ja_ld(A, JSZ_64, JR_S0, a, lay->off_fn_bc);
        cmp_const(l, JR_S0, l->g->consts.v[x->aux], K_VALUE);
        ja_jcc(A, JCC_NE, ex);
        break;
    case J_CHECK_IS: case J_CHECK_VAL:
        a = gp(l, x->in[0], JR_S0);
        cmp_value(l, x->in[0], a, l->g->consts.v[x->aux], K_VALUE);
        ja_jcc(A, JCC_NE, ex);
        break;
    case J_CHECK_BOUNDS:
        if (is_i32c(l, x->in[0], &cv)) {
            ja_cmpi(A, 0, gp(l, x->in[1], JR_S0), cv);
            ja_jcc(A, JCC_BE, ex);
        } else {
            a = gp(l, x->in[0], JR_S0);
            if (is_i32c(l, x->in[1], &cv)) {
                ja_cmpi(A, 0, a, cv);
            } else if (in_slot(l, x->in[1], &cv)) {
                ja_cmpm32(A, a, JR_SLOT, cv);
            } else {
                b = gp(l, x->in[1], JR_S1);
                ja_cmp(A, 0, a, b);
            }
            ja_jcc(A, JCC_AE, ex);
        }
        break;
    case J_CHECK_LE:
        a = gp(l, x->in[0], JR_S0);
        b = gp(l, x->in[1], JR_S1);
        ja_cmp(A, 0, a, b);
        ja_jcc(A, x->aux ? JCC_GE : JCC_GT, ex);
        break;

    /* forms */
    case J_BOX:
        if (jj_at(l->g, x->in[0])->rep == R_F64) {
            uint32_t in, back;

            d = gdst(l, n, JR_S1);
            c = cold(l, n, d, 0);
            if (c == NULL)
                break;
            in = c->in;
            back = c->back;
            a = fpr(l, x->in[0], JF_S0);
            if (x->aux) {
                /* a whole number other than 0 becomes an int */
                uint32_t dbl = ja_label(A);
                int f = a == JF_S1 ? JF_S0 : JF_S1;

                ja_f2i(A, 0, JR_S0, a);
                ja_i2f(A, 0, f, JR_S0);
                ja_fjcc(A, JCC_NE, f, a, dbl);
                ja_cmpi(A, 0, JR_S0, 0);
                ja_jcc(A, JCC_EQ, dbl);
                ja_mov32(A, d, JR_S0);
                ja_movi(A, JR_S0, (uint64_t)JJ_TAG_INT << 48);
                ja_op(A, JA_OR, 1, d, d, JR_S0);
                ja_jmp(A, back);
                ja_bind(A, dbl);
            }
            ja_fjcc(A, JCC_NE, a, a, in);           /* one pattern of NaN only */
            ja_f2g(A, d, a);
            tag_of(l, JR_S0, d);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE);
            ja_jcc(A, JCC_B, in);                   /* +0 and small subnormals */
            ja_bind(A, back);
        } else {
            a = gp(l, x->in[0], JR_S1);
            d = gdst(l, n, JR_S1);
            k = d != a ? d : JR_S0;
            ja_movi(A, k, (uint64_t)(jj_at(l->g, x->in[0])->rep == R_BOOL ? JJ_TAG_BOOL : JJ_TAG_INT) << 48);
            /* the constant as the first operand: the second one may not be S0 */
            ja_op(A, JA_OR, 1, d, k, a);
        }
        gput(l, n, d);
        break;
    case J_I32_TO_F64: case J_U32_TO_F64:
        a = gp(l, x->in[0], JR_S0);
        d = fdst(l, n, JF_S0);
        ja_i2f(A, x->op == J_U32_TO_F64, d, a);
        fput(l, n, d);
        break;
    case J_F64_TO_I32:
        a = fpr(l, x->in[0], JF_S0);
        d = gdst(l, n, JR_S1);
        whole_int(l, d, a, ex);
        gput(l, n, d);
        break;
    case J_F64_WRAP: {
        uint32_t back;

        d = gdst(l, n, JR_S1);
        c = cold(l, n, d, 0);
        if (c == NULL)
            break;
        back = c->back;
        a = fpr(l, x->in[0], JF_S0);
        ja_f2wrap(A, d, a, c->in);
        ja_bind(A, back);
        gput(l, n, d);
        break;
    }
    case J_BOOL_TO_I32:
        gput(l, n, gp(l, x->in[0], JR_S0));
        break;

    /* integers */
    case J_IADD: case J_ISUB: case J_IMUL: {
        uint32_t p = x->in[0], q = x->in[1], t;

        if (x->op != J_ISUB && jj_at(l->g, p)->op == J_CONST_I32) {
            t = p;
            p = q;
            q = t;
        }
        d = gdst(l, n, JR_S0);
        a = gp(l, p, JR_S0);
        if (x->op != J_IMUL && l->al->loc[n].reg != JJ_NOREG && (holds(l, p, d) || holds(l, q, d))) {
            LBack o;

            o.node = n;
            o.exit = ex;
            o.in = ex = ja_label(A);
            if (!jj_push(l->g->a, &l->backs, o))
                lfail(l);
        }
        if (is_i32c(l, q, &cv)) {
            ja_ovfi(A, alu_of(x->op), d, a, cv, ex);
        } else {
            b = gp(l, q, JR_S1);
            ja_ovf(A, alu_of(x->op), d, a, b, ex);
        }
        gput(l, n, d);
        if (x->op == J_IMUL && x->aux == 0 && !(is_i32c(l, q, &cv) && cv > 0)) {
            /* a zero from a negative factor is -0: the stub looks */
            c = cold(l, n, d, 0);
            if (c == NULL)
                break;
            c->exit = ex;
            ja_cmpi(A, 0, d, 0);
            ja_jcc(A, JCC_EQ, c->in);
            ja_bind(A, c->back);
        }
        break;
    }
    case J_ITDIV:
        div_const(l, x->in[0], x->aux);
        gput(l, n, JR_S0);
        break;
    case J_IDIV:
        if (is_i32c(l, x->in[1], &cv) && cv >= 2 && l->al->loc[x->in[0]].reg != JJ_NOREG) {
            div_const(l, x->in[0], (uint32_t)cv);
            ja_mov32(A, JR_S1, JR_S0);
            mul_scratch(l, cv);
            ja_cmp(A, 0, JR_S0, gp(l, x->in[0], JR_S0));
            ja_jcc(A, JCC_NE, ex);          /* a fraction */
            gput(l, n, JR_S1);
            break;
        }
        ja_i2f(A, 0, JF_S0, gp(l, x->in[0], JR_S0));
        ja_i2f(A, 0, JF_S1, gp(l, x->in[1], JR_S0));
        ja_fop(A, JFO_DIV, JF_S0, JF_S0, JF_S1);
        d = gdst(l, n, JR_S1);
        whole_int(l, d, JF_S0, ex);
        gput(l, n, d);
        break;
    case J_IMOD:
        if (is_i32c(l, x->in[1], &cv) && cv >= 2) {
            int pos = (jj_at(l->g, x->in[0])->flags & NF_NONNEG) != 0;

            if (pos && (cv & (cv - 1)) == 0) {
                ja_opi(A, JA_AND, 0, JR_S1, gp(l, x->in[0], JR_S1), cv - 1);
                gput(l, n, JR_S1);
                break;
            }
            div_const(l, x->in[0], (uint32_t)cv);
            mul_scratch(l, cv);
            a = gp(l, x->in[0], JR_S1);
            ja_op(A, JA_SUB, 0, JR_S0, a, JR_S0);
            if (!pos) {
                ok = ja_label(A);
                ja_cmpi(A, 0, JR_S0, 0);
                ja_jcc(A, JCC_NE, ok);
                ja_cmpi(A, 0, gp(l, x->in[0], JR_S1), 0);
                ja_jcc(A, JCC_LT, ex);      /* -0 */
                ja_bind(A, ok);
            }
            gput(l, n, JR_S0);
            break;
        }
        /* the quotient of two int32 as doubles, cut off, is exact */
        ok = ja_label(A);
        b = gp(l, x->in[1], JR_S1);
        ja_cmpi(A, 0, b, 0);
        ja_jcc(A, JCC_EQ, ex);
        ja_i2f(A, 0, JF_S1, b);
        ja_i2f(A, 0, JF_S0, gp(l, x->in[0], JR_S0));
        ja_fop(A, JFO_DIV, JF_S0, JF_S0, JF_S1);
        ja_f2i(A, 1, JR_S0, JF_S0);             /* the smallest integer by -1 is one more than fits in 32 bits, and arm64 would give the largest */
        ja_op(A, JA_MUL, 0, JR_S0, JR_S0, b);
        ja_neg(A, JR_S0, JR_S0);
        a = gp(l, x->in[0], JR_S1);
        ja_op(A, JA_ADD, 0, JR_S0, JR_S0, a);
        ja_cmpi(A, 0, JR_S0, 0);
        ja_jcc(A, JCC_NE, ok);
        ja_cmpi(A, 0, a, 0);
        ja_jcc(A, JCC_LT, ex);              /* -0 */
        ja_bind(A, ok);
        gput(l, n, JR_S0);
        break;
    case J_INEG:
        a = gp(l, x->in[0], JR_S0);
        ja_cmpi(A, 0, a, 0);
        ja_jcc(A, JCC_EQ, ex);
        d = gdst(l, n, JR_S0);
        if (d == JR_S0)
            ja_mov32(A, JR_S0, a);
        ja_cmpi(A, 0, a, INT32_MIN);
        ja_jcc(A, JCC_EQ, ex);
        a = gp(l, x->in[0], JR_S0);
        ja_neg(A, d, a);
        gput(l, n, d);
        break;
    case J_IADDW: case J_ISUBW: case J_IMULW: case J_IAND: case J_IOR: case J_IXOR: case J_ISHL: case J_ISAR: case J_ISHR:
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S0);
        if (is_i32c(l, x->in[1], &cv)) {
            ja_opi(A, alu_of(x->op), 0, d, a, cv);
            if (cv == 0 || (x->op >= J_ISHL && x->op <= J_ISHR && (cv & 31) == 0))
                ja_mov32(A, d, d);
        } else {
            b = gp(l, x->in[1], JR_S1);
#if QJS_WASM && JJ_X64
            if (l->g->wasm && x->op == J_IADDW && d != a && d != b)
                ja_add3(A, d, a, b);
            else
#endif
            ja_op(A, alu_of(x->op), 0, d, a, b);
        }
        gput(l, n, d);
        break;
    case J_IROR:
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S0);
        ja_opi(A, JA_ROR, 0, d, a, (int32_t)x->aux);
        gput(l, n, d);
        break;
    case J_CHECK_NONNEG:
        a = gp(l, x->in[0], JR_S0);
        ja_cmpi(A, 0, a, 0);
        ja_jcc(A, JCC_LT, ex);
        gput(l, n, a);
        break;
    case J_ICLAMP8:
        ok = ja_label(A);
        ja_mov32(A, JR_S0, gp(l, x->in[0], JR_S0));
        ja_cmpi(A, 0, JR_S0, 255);
        ja_jcc(A, JCC_BE, ok);
        /* negative: 0; too large: 255 */
        ja_opi(A, JA_SAR, 0, JR_S0, JR_S0, 31);
        ja_opi(A, JA_XOR, 0, JR_S0, JR_S0, -1);
        ja_opi(A, JA_AND, 0, JR_S0, JR_S0, 255);
        ja_bind(A, ok);
        gput(l, n, JR_S0);
        break;

    /* comparisons; one that the branch or select behind it makes emits nothing */
    case J_ICMP: case J_VCMP: case J_LCMP: case J_TAGCMP: case J_NULLISH: case J_SHAPE_IS: case J_BC_IS: case J_FCMP: case J_BNOT: case J_WORD_FITS: {
        uint32_t last = l->g->b.v[x->block].last, cmp = JN_NONE, s;
        int inv, part = 0;

        if (jj_at(l->g, last)->op == J_BRANCH && fusable(l, last, &cmp, &inv))
            for (s = cmp; s != last; s = jj_at(l->g, s)->next)
                part |= s == n;
        if (x->next != JN_NONE && jj_at(l->g, x->next)->op == J_LSEL && jj_at(l->g, x->next)->in[0] == n)
            part |= jj_at(l->g, x->next)->aux == JJ_SEL_FUSED;
        if (part)
            break;
        if (x->op == J_FCMP) {
            a = fpr(l, x->in[0], JF_S0);
            b = fpr(l, x->in[1], JF_S1);
            d = gdst(l, n, JR_S1);
            ja_fsetcc(A, (int)x->aux, d, a, b);
        } else if (x->op == J_BNOT) {
            a = gp(l, x->in[0], JR_S1);
            d = gdst(l, n, JR_S1);
            ja_opi(A, JA_XOR, 0, d, a, 1);
        } else if (x->op == J_WORD_FITS) {
            const uint32_t no = ja_label(A), out = ja_label(A);

            check_word(l, x->in[0], no);
            d = gdst(l, n, JR_S1);
            ja_movi(A, d, 1);
            ja_jmp(A, out);
            ja_bind(A, no);
            ja_movi(A, d, 0);
            ja_bind(A, out);
        } else {
            k = emit_flags(l, n);
            d = gdst(l, n, JR_S1);
            ja_setcc(A, k, d);
        }
        gput(l, n, d);
        break;
    }
    case J_TRUTHY: {
        uint32_t one = ja_label(A), in, back, tt = JN_NONE, tf = JN_NONE, br;

        d = gdst(l, n, JR_S0);
        if (fusable_test(l, n, &tt, &tf, &br))
            l->skipto = br;
        if (jj_at(l->g, x->in[0])->type == JT_BOOL) {
            ja_cmpi(A, 0, gp(l, x->in[0], JR_S1), 0);
            if (tt == JN_NONE) {
                ja_setcc(A, JCC_NE, d);
                gput(l, n, d);
            } else if (tt == l->nextlab) {
                ja_jcc(A, JCC_EQ, tf);
            } else {
                ja_jcc(A, JCC_NE, tt);
                if (tf != l->nextlab)
                    ja_jmp(A, tf);
            }
            break;
        }
        if ((l->small || l->few) && keep_here(l, n, d, tt, tf, JN_NONE)) {
            if (tt == JN_NONE)
                gput(l, n, d);
            break;
        }
        c = cold(l, n, d, 0);
        if (c == NULL)
            break;
        in = c->in;
        back = c->back;
        a = gp(l, x->in[0], JR_S1);
        if (jj_at(l->g, x->in[0])->rep == R_WORD) {
            uint32_t yes = tt != JN_NONE ? tt : one, no = tt != JN_NONE ? tf : ja_label(A);

            if (tt != JN_NONE) {
                c->t = tt;
                c->f = tf;
                ja_bind(A, back);
            }
            ja_tsti(A, a, 7);
            ja_jcc(A, JCC_EQ, yes);
            ja_cmpi(A, 0, a, 1);                /* 0 */
            ja_jcc(A, JCC_EQ, no);
            ja_tsti(A, a, 1);
            ja_jcc(A, JCC_NE, yes);
            ja_cmpi(A, 0, a, 64);
            ja_jcc(A, JCC_AE, in);
            ja_tsti(A, a, 8);                   /* only `true` is left that is */
            if (tt == JN_NONE) {
                ja_jcc(A, JCC_NE, one);
                ja_bind(A, no);
                ja_movi(A, d, 0);
                ja_jmp(A, back);
                ja_bind(A, one);
                ja_movi(A, d, 1);
                ja_bind(A, back);
                gput(l, n, d);
            } else if (tt == l->nextlab) {
                ja_jcc(A, JCC_EQ, tf);
            } else {
                ja_jcc(A, JCC_NE, tt);
                if (tf != l->nextlab)
                    ja_jmp(A, tf);
            }
            break;
        }
        if (tt != JN_NONE) {
            c->t = tt;
            c->f = tf;
            ja_bind(A, back);
            tag_of(l, JR_S0, a);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
            ja_jcc(A, JCC_EQ, tt);
            ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, JJ_TAG_INT);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_UNDEFINED - JJ_TAG_INT);
            ja_jcc(A, JCC_A, in);
            ja_cmpi(A, 0, a, 0);
            if (tt == l->nextlab) {
                ja_jcc(A, JCC_EQ, tf);
            } else {
                ja_jcc(A, JCC_NE, tt);
                if (tf != l->nextlab)
                    ja_jmp(A, tf);
            }
            break;
        }
        tag_of(l, JR_S0, a);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
        ja_jcc(A, JCC_EQ, one);
        /* int, bool, null, undefined: the low half decides */
        ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, JJ_TAG_INT);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_UNDEFINED - JJ_TAG_INT);
        ja_jcc(A, JCC_A, in);
        ja_cmpi(A, 0, a, 0);
        ja_setcc(A, JCC_NE, d);
        ja_jmp(A, back);
        ja_bind(A, one);
        ja_movi(A, d, 1);
        ja_bind(A, back);
        gput(l, n, d);
        break;
    }

    /* doubles */
    case J_FADD: case J_FSUB: case J_FMUL: case J_FDIV:
        a = fpr(l, x->in[0], JF_S0);
        b = fpr(l, x->in[1], JF_S1);
        d = fdst(l, n, JF_S0);
        ja_fop(A, x->op == J_FADD ? JFO_ADD : x->op == J_FSUB ? JFO_SUB : x->op == J_FMUL ? JFO_MUL : JFO_DIV, d, a, b);
        fput(l, n, d);
        break;
    case J_FMINMAX:
        a = fpr(l, x->in[0], JF_S0);
        b = fpr(l, x->in[1], JF_S1);
        d = fdst(l, n, JF_S0);
        ja_fminmax(A, (int)x->aux, d, a, b);
        fput(l, n, d);
        break;
    case J_FNEG: case J_FABS: case J_FSQRT: case J_FROUND:
        /* the sign operations build their mask in the first scratch */
        a = fpr(l, x->in[0], JF_S1);
        d = fdst(l, n, JF_S1);
        if (x->op == J_FNEG)
            ja_fneg(A, d, a);
        else if (x->op == J_FABS)
            ja_fabs(A, d, a);
        else if (x->op == J_FSQRT)
            ja_fsqrt(A, d, a);
        else if (!ja_fround(A, (int)x->aux, d, a))
            lfail(l);
        fput(l, n, d);
        break;
    case J_FCALL: case J_FCALLP: {
        PMove m[2];
        uint32_t cnt = (uint32_t)jj_ninputs(x), i;

        for (i = 0; i < cnt; i++) {
            src_of(l, x->in[i], &m[i]);
            m[i].dk = PK_F;
            m[i].d = (int32_t)i;
        }
        parallel(l, m, cnt);
        if (x->op == J_FCALLP) {
            load_const(l, JR_S0, l->g->consts.v[x->aux], 0);
            call_host(l, 0);
        } else {
            ja_call_helper(A, (int)x->aux);
        }
        fput(l, n, 0);
        break;
    }
    case J_SEQ: {
        uint32_t in, back, tt = JN_NONE, tf = JN_NONE, br;

        d = gdst(l, n, JR_S0);
        if (jj_at(l->g, x->in[0])->rep == R_WORD || jj_at(l->g, x->in[1])->rep == R_WORD) {
            /* the same word is the same value: there is none for a double. An object differs from all others, the rest is seldom */
            uint32_t yes, no;

            c = cold(l, n, d, 0);
            if (c == NULL || jj_at(l->g, x->in[0])->rep != jj_at(l->g, x->in[1])->rep) {
                lfail(l);
                break;
            }
            a = gp(l, x->in[0], JR_S0);
            b = gp(l, x->in[1], JR_S1);
            if (fusable_test(l, n, &tt, &tf, &br)) {
                l->skipto = br;
                c->t = tt;
                c->f = tf;
                yes = x->aux ? tf : tt;
                no = x->aux ? tt : tf;
                ja_bind(A, c->back);
                ja_cmp(A, 0, a, b);
                ja_jcc(A, JCC_EQ, yes);
                ja_tsti(A, a, 7);
                ja_jcc(A, JCC_NE, c->in);
                if (no != l->nextlab)
                    ja_jmp(A, no);
                break;
            }
            yes = ja_label(A);
            ja_cmp(A, 0, a, b);
            ja_jcc(A, JCC_EQ, yes);
            ja_tsti(A, a, 7);
            ja_jcc(A, JCC_NE, c->in);
            ja_movi(A, d, x->aux ? 1 : 0);
            ja_jmp(A, c->back);
            ja_bind(A, yes);
            ja_movi(A, d, x->aux ? 0 : 1);
            ja_bind(A, c->back);
            gput(l, n, d);
            break;
        }
        if (l->small || l->few) {
            if (fusable_test(l, n, &tt, &tf, &br))
                l->skipto = br;
            if (keep_here(l, n, d, tt, tf, JN_NONE)) {
                if (tt == JN_NONE)
                    gput(l, n, d);
                break;
            }
            tt = tf = l->skipto = JN_NONE;
        }
        c = cold(l, n, d, 0);
        if (c == NULL)
            break;
        in = c->in;
        back = c->back;
        k = flat_const(l, x->in[1]) ? 1 : flat_const(l, x->in[0]) ? 0 : 2;
        if (k != 2 && !jj_is_const(jj_at(l->g, x->in[1 - k]))) {
            if (fusable_test(l, n, &tt, &tf, &br)) {
                l->skipto = br;
                c->t = tt;
                c->f = tf;
            }
            seq_const(l, x, d, k, in, back, tt, tf);
            if (tt == JN_NONE)
                gput(l, n, d);
            break;
        }
        a = gp(l, x->in[0], JR_S0);
        b = gp(l, x->in[1], JR_S1);
        ok = ja_label(A);
        if (d != a && fusable_test(l, n, &tt, &tf, &br)) {
            /* only a branch wants it: the same tests, which go where that goes */
            uint32_t yes = x->aux ? tf : tt, no = x->aux ? tt : tf;

            l->skipto = br;
            c->t = tt;
            c->f = tf;
            ja_bind(A, back);
            ja_cmp(A, 1, a, b);
            ja_jcc(A, JCC_NE, ok);
            tag_of(l, JR_S1, a);
            ja_cmpi(A, 0, JR_S1, JJ_TAG_DOUBLE);
            ja_jcc(A, JCC_AE, in);
            ja_jmp(A, yes);
            ja_bind(A, ok);
            if (a != JR_S0 && b != JR_S1 && jj_at(l->g, x->in[0])->type & jj_at(l->g, x->in[1])->type & JT_STR) {
                uint32_t rest = ja_label(A);

                tag_of(l, JR_S1, a);
                ja_cmpi(A, 0, JR_S1, JJ_TAG_STRING);
                ja_jcc(A, JCC_NE, rest);
                tag_of(l, JR_S1, b);
                ja_cmpi(A, 0, JR_S1, JJ_TAG_STRING);
                ja_jcc(A, JCC_NE, in);
                untag(l, JR_S0, a, NULL);
                ja_ld(A, JSZ_64, JR_S0, JR_S0, lay->off_str_len);
                untag(l, JR_S1, b, NULL);
                ja_ld(A, JSZ_64, JR_S1, JR_S1, lay->off_str_len);
                ja_op(A, JA_XOR, 1, d, JR_S0, JR_S1);
                ja_opi(A, JA_SHL, 0, d, d, 1);
                ja_cmpi(A, 0, d, 0);
                ja_jcc(A, JCC_NE, no);
                both_names(l);
                ja_jcc(A, JCC_EQ, no);
                ja_jmp(A, in);
                ja_bind(A, rest);
            } else {
                tag_of(l, JR_S1, a);
            }
            ja_cmpi(A, 0, JR_S1, JJ_TAG_OBJECT);
            ja_jcc(A, JCC_EQ, no);
            ja_cmpi(A, 0, JR_S1, JJ_TAG_SYMBOL);
            ja_jcc(A, JCC_EQ, no);
            if (jj_at(l->g, x->in[1])->type == JT_INT) {
                /* another integer, or a string */
                ja_cmpi(A, 0, JR_S1, JJ_TAG_INT);
                ja_jcc(A, JCC_EQ, no);
                ja_cmpi(A, 0, JR_S1, JJ_TAG_STRING);
                ja_jcc(A, JCC_EQ, no);
            } else if (b != JR_S1 && jj_at(l->g, x->in[0])->type & jj_at(l->g, x->in[1])->type & JT_INT) {
                uint32_t rest = ja_label(A);

                /* two integers that are not the same one */
                ja_cmpi(A, 0, JR_S1, JJ_TAG_INT);
                ja_jcc(A, JCC_NE, rest);
                tag_of(l, JR_S1, b);
                ja_cmpi(A, 0, JR_S1, JJ_TAG_INT);
                ja_jcc(A, JCC_NE, in);
                ja_jmp(A, no);
                ja_bind(A, rest);
            }
            ja_opi(A, JA_SUB, 0, JR_S1, JR_S1, JJ_TAG_BOOL);
            ja_cmpi(A, 0, JR_S1, JJ_TAG_UNDEFINED - JJ_TAG_BOOL);
            ja_jcc(A, JCC_A, in);
            if (no != l->nextlab)
                ja_jmp(A, no);
            break;
        }
        ja_cmp(A, 1, a, b);
        ja_jcc(A, JCC_NE, ok);
        tag_of(l, JR_S1, a);
        ja_cmpi(A, 0, JR_S1, JJ_TAG_DOUBLE);
        ja_jcc(A, JCC_AE, in);                  /* the same double, or the same NaN */
        ja_movi(A, d, x->aux ? 0 : 1);
        ja_jmp(A, back);
        ja_bind(A, ok);
        /* an object, a symbol, true, null or undefined equals nothing but itself */
        tag_of(l, JR_S1, a);
        ja_cmpi(A, 0, JR_S1, JJ_TAG_OBJECT);
        if (d != a) {
            ja_movi(A, d, x->aux ? 1 : 0);      /* a move leaves the flags alone */
            ja_jcc(A, JCC_EQ, back);
            ja_cmpi(A, 0, JR_S1, JJ_TAG_SYMBOL);
            ja_jcc(A, JCC_EQ, back);
            if (a != JR_S0 && b != JR_S1 && jj_at(l->g, x->in[0])->type & jj_at(l->g, x->in[1])->type & JT_STR) {
                /* two strings: with other lengths they differ, and so do two names, of which there is one for each text */
                uint32_t rest = ja_label(A);

                ja_cmpi(A, 0, JR_S1, JJ_TAG_STRING);
                ja_jcc(A, JCC_NE, rest);
                tag_of(l, JR_S1, b);
                ja_cmpi(A, 0, JR_S1, JJ_TAG_STRING);
                ja_jcc(A, JCC_NE, in);
                untag(l, JR_S0, a, NULL);
                ja_ld(A, JSZ_64, JR_S0, JR_S0, lay->off_str_len);
                untag(l, JR_S1, b, NULL);
                ja_ld(A, JSZ_64, JR_S1, JR_S1, lay->off_str_len);
                ja_op(A, JA_XOR, 1, d, JR_S0, JR_S1);
                ja_opi(A, JA_SHL, 0, d, d, 1);          /* without the bit that says the characters are wide */
                ja_cmpi(A, 0, d, 0);
                ja_movi(A, d, x->aux ? 1 : 0);
                ja_jcc(A, JCC_NE, back);
                both_names(l);
                ja_jcc(A, JCC_EQ, back);
                ja_jmp(A, in);
                ja_bind(A, rest);
            }
            if (jj_at(l->g, x->in[1])->type == JT_INT) {
                ja_cmpi(A, 0, JR_S1, JJ_TAG_INT);
                ja_jcc(A, JCC_EQ, back);
                ja_cmpi(A, 0, JR_S1, JJ_TAG_STRING);
                ja_jcc(A, JCC_EQ, back);
            } else if (b != JR_S1 && jj_at(l->g, x->in[0])->type & jj_at(l->g, x->in[1])->type & JT_INT) {
                uint32_t rest = ja_label(A);

                ja_cmpi(A, 0, JR_S1, JJ_TAG_INT);
                ja_jcc(A, JCC_NE, rest);
                tag_of(l, JR_S1, b);
                ja_cmpi(A, 0, JR_S1, JJ_TAG_INT);
                ja_jcc(A, JCC_EQ, back);
                ja_jmp(A, in);
                ja_bind(A, rest);
            }
            ja_opi(A, JA_SUB, 0, JR_S1, JR_S1, JJ_TAG_BOOL);
            ja_cmpi(A, 0, JR_S1, JJ_TAG_UNDEFINED - JJ_TAG_BOOL);
            ja_jcc(A, JCC_A, in);
        } else {
            ja_jcc(A, JCC_NE, in);
            ja_movi(A, d, x->aux ? 1 : 0);
        }
        ja_bind(A, back);
        gput(l, n, d);
        break;
    }
    case J_LEQ: {
        uint32_t in, back, differ;

        d = gdst(l, n, JR_S0);
        c = cold(l, n, d, 0);
        if (c == NULL)
            break;
        c->exit = ex;
        in = c->in;
        back = c->back;
        a = gp(l, x->in[0], JR_S0);
        b = gp(l, x->in[1], JR_S1);
        ok = ja_label(A);
        ja_cmp(A, 1, a, b);
        if (d == a || d == b) {
            /* the operands have to be there for the helper */
            ja_jmp(A, in);
            ja_bind(A, back);
            gput(l, n, d);
            break;
        }
        ja_jcc(A, JCC_NE, ok);
        tag_of(l, JR_S1, a);
        ja_cmpi(A, 0, JR_S1, JJ_TAG_DOUBLE);
        ja_jcc(A, JCC_AE, in);
        ja_movi(A, d, x->aux ? 0 : 1);
        ja_jmp(A, back);
        ja_bind(A, ok);
        /* two objects that are not the same one, or true and false */
        differ = ja_label(A);
        ja_op(A, JA_OR, 1, JR_S1, b, a);
        ja_opi(A, JA_SHR, 1, JR_S1, JR_S1, 48);
        ja_cmpi(A, 0, JR_S1, JJ_TAG_OBJECT);
        ja_jcc(A, JCC_EQ, differ);
        ja_op(A, JA_XOR, 1, JR_S1, b, a);
        ja_opi(A, JA_SHR, 1, JR_S1, JR_S1, 48);
        ja_cmpi(A, 0, JR_S1, 0);
        ja_jcc(A, JCC_NE, in);
        tag_of(l, JR_S1, a);
        ja_cmpi(A, 0, JR_S1, JJ_TAG_BOOL);
        ja_jcc(A, JCC_NE, in);
        ja_bind(A, differ);
        ja_movi(A, d, x->aux ? 1 : 0);
        ja_bind(A, back);
        gput(l, n, d);
        break;
    }
    case J_STR_DATA: {
        uint32_t wide = ja_label(A), end = ja_label(A);

        untag(l, JR_S0, gp(l, x->in[0], JR_S0), NULL);
        ja_ld(A, JSZ_32, JR_S1, JR_S0, lay->off_str_len);
        ja_cmpi(A, 0, JR_S1, 0);
        ja_jcc(A, JCC_LT, wide);
        for (k = 0; k < 2; k++) {
            uint32_t here = ja_label(A);

            if (k == 1)
                ja_bind(A, wide);
            ja_testi(A, JSZ_16, JR_S0, lay->off_str_kind, lay->str_other);
            ja_jcc(A, JCC_EQ, here);
            string_base(l);
            ja_bind(A, here);
            ja_opi(A, JA_ADD, 1, JR_S0, JR_S0, lay->str_header);
            if (k == 0)
                ja_jmp(A, end);
        }
        ja_opi(A, JA_XOR, 1, JR_S0, JR_S0, -1);
        ja_bind(A, end);
        gput(l, n, JR_S0);
        break;
    }
    case J_CHARCODE: {
        uint32_t wide, end, far[2], back[2], w, away;

        if (x->in[2] != JN_NONE) {
            /* the characters were found before the loop */
            a = gp(l, x->in[2], JR_S0);
            b = gp(l, x->in[1], JR_S1);
            d = gdst(l, n, JR_S1);
            wide = ja_label(A);
            end = ja_label(A);
            ja_cmpi(A, 1, a, 0);
            ja_jcc(A, JCC_LT, wide);
            ja_ldx(A, JSZ_8, d, a, b);
            ja_jmp(A, end);
            ja_bind(A, wide);
            ja_opi(A, JA_XOR, 1, JR_S0, a, -1);
            ja_ldx(A, JSZ_16, d, JR_S0, b);
            ja_bind(A, end);
            gput(l, n, d);
            break;
        }
        if (l->few && keep_word(l, x->in, 2, 0, &w, &away)) {
            if (away != JN_NONE)
                ja_mov(A, JR_S1, gp(l, away, JR_S1));
            ja_call_shared(A, JSK_KEY(JSK_CHARCODE, w & 0xff, 0, 0));
            d = gdst(l, n, JR_S1);
            if (d != JR_S1)
                ja_mov32(A, d, JR_S1);
            gput(l, n, d);
            break;
        }
        wide = ja_label(A);
        end = ja_label(A);
        untag(l, JR_S0, gp(l, x->in[0], JR_S0), NULL);
        d = gdst(l, n, JR_S0);
        ja_ld(A, JSZ_32, JR_S1, JR_S0, lay->off_str_len);
        ja_cmpi(A, 0, JR_S1, 0);                /* the top bit says how wide the characters are */
        ja_jcc(A, JCC_LT, wide);
        for (k = 0; k < 2; k++) {
            far[k] = ja_label(A);
            back[k] = ja_label(A);
            if (k == 1)
                ja_bind(A, wide);
            ja_testi(A, JSZ_16, JR_S0, lay->off_str_kind, lay->str_other);
            ja_jcc(A, JCC_NE, far[k]);
            ja_bind(A, back[k]);
            ja_opi(A, JA_ADD, 1, JR_S0, JR_S0, lay->str_header);
            b = gp(l, x->in[1], JR_S1);
            ja_ldx(A, k ? JSZ_16 : JSZ_8, d, JR_S0, b);
            ja_jmp(A, end);
        }
        for (k = 0; k < 2; k++) {
            ja_bind(A, far[k]);
            string_base(l);
            ja_jmp(A, back[k]);
        }
        ja_bind(A, end);
        gput(l, n, d);
        break;
    }

    /* memory */
    case J_LOAD_PROPS: case J_LOAD_ELEMS:
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S0);
        if (x->op == J_LOAD_PROPS)
            ob_props(l, d, a, x->aux);
        else
            ob_elems(l, d, a);
        gput(l, n, d);
        break;
    case J_LOAD_OPAQUE:
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S0);
        ja_ld(A, JSZ_64, d, a, lay->off_opaque);
        ja_cmpi(A, 1, d, 0);
        ja_jcc(A, JCC_EQ, ex);
        gput(l, n, d);
        break;
    case J_LOAD_ROOM: {
        uint32_t not = ja_label(A);

        a = gp(l, x->in[0], JR_S0);
        ob_flags(l, JR_S1, a);
        ja_opi(A, JA_AND, 0, JR_S1, JR_S1, lay->holey_mask);
        ja_opi(A, JA_XOR, 0, JR_S1, JR_S1, lay->holey_mask);
        ja_cmpi(A, 0, JR_S1, 0);
        ja_jcc(A, JCC_EQ, not);
        ja_ld(A, JSZ_32, JR_S1, a, lay->off_arr_size);
        ja_ld(A, JSZ_32, JR_S0, a, lay->off_arr_count);
        ja_op(A, JA_SUB, 0, JR_S1, JR_S1, JR_S0);
        ja_bind(A, not);
        d = gdst(l, n, JR_S0);
        ja_mov(A, d, JR_S1);
        gput(l, n, d);
        break;
    }
    case J_LOAD_STORE_KIND: {
        uint32_t not = ja_label(A);

        a = gp(l, x->in[0], JR_S0);
        ob_flags(l, JR_S1, a);
        ja_opi(A, JA_AND, 0, JR_S1, JR_S1, lay->holey_mask);
        ja_cmpi(A, 0, JR_S1, 0);
        ja_jcc(A, JCC_EQ, not);
        ja_ld(A, JSZ_32, JR_S1, a, lay->off_arr_store);
        ja_bind(A, not);
        d = gdst(l, n, JR_S0);
        ja_mov(A, d, JR_S1);
        gput(l, n, d);
        break;
    }
    case J_LOAD_CLASS:
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S0);
        ob_class(l, d, a);
        gput(l, n, d);
        break;
    case J_LOAD_COUNT:
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S0);
        ja_ld(A, JSZ_32, d, a, lay->off_arr_count);
        gput(l, n, d);
        break;
    case J_LOAD_SLOT:
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S0);
        if (x->rep == R_WORD) {
            ja_ld(A, JSZ_32, d, a, word_at(l, x->aux));
            gput(l, n, d);
            break;
        }
        if (x->aux & JJ_NARROW) {
            /* the word of an object is its value */
            find_live(l);
            c = cold(l, n, d, 0);
            if (c == NULL)
                break;
            ok = c->back;
            ex = c->in;
            ja_ld(A, JSZ_32, d, a, word_at(l, x->aux));
            ja_tsti(A, d, 7);
            ja_jcc(A, JCC_NE, ex);
            ja_bind(A, ok);
            gput(l, n, d);
            break;
        }
        ja_ld(A, JSZ_64, d, a, JJ_OFF(x->aux));
        gput(l, n, d);
        break;
    case J_WORD_VALUE:
        find_live(l);
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S0);
        c = cold(l, n, d, 0);
        if (c == NULL)
            break;
        ok = c->back;
        ex = c->in;
        ja_mov(A, d, a);
        ja_tsti(A, d, 7);
        ja_jcc(A, JCC_NE, ex);
        ja_bind(A, ok);
        gput(l, n, d);
        break;
    case J_LOAD_ELEM:
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S1);
        if (elem_at(l, x->in[1], &cv)) {
            ja_ld(A, JSZ_64, d, a, cv);
        } else {
            b = gp(l, x->in[1], JR_S1);
            ja_ldx(A, JSZ_64, d, a, b);
        }
        tag_of(l, JR_S0, d);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_UNINIT);
        ja_jcc(A, JCC_EQ, ex);              /* a hole */
        gput(l, n, d);
        break;
    case J_LOAD_TA:
        a = gp(l, x->in[0], JR_S0);
        b = gp(l, x->in[1], JR_S1);
        if (x->aux >= TA_F32) {
            d = fdst(l, n, JF_S0);
            ja_fldx(A, x->aux == TA_F32, d, a, b);
            fput(l, n, d);
        } else {
            d = gdst(l, n, JR_S0);
            ja_ldx(A, ta_size((int)x->aux), d, a, b);
            gput(l, n, d);
        }
        break;
    case J_DV_LD: {
        int kind = (int)(x->aux & 255), swap = (int)(x->aux >> 8);

        ja_lea(A, JR_S1, gp(l, x->in[0], JR_S0), gp(l, x->in[1], JR_S1), 0, 0);
        if (kind >= TA_F32) {
            d = fdst(l, n, JF_S0);
            if (kind == TA_F64 && !swap) {
                ja_fld(A, d, JR_S1, 0);
            } else {
                ja_ld(A, kind == TA_F64 ? JSZ_64 : JSZ_32, JR_S0, JR_S1, 0);
                if (swap)
                    ja_bits(A, JB_SWAP, kind == TA_F64, JR_S0, JR_S0);
                if (kind == TA_F64)
                    ja_g2f(A, d, JR_S0);
                else
                    ja_single(A, 0, JR_S0, d);
            }
            fput(l, n, d);
            break;
        }
        d = gdst(l, n, JR_S0);
        ja_ld(A, swap && kind <= TA_U16 ? JSZ_16 : ta_size(kind), d, JR_S1, 0);
        if (swap) {
            ja_bits(A, JB_SWAP, 0, d, d);
            if (kind <= TA_U16)
                ja_opi(A, kind == TA_I16 ? JA_SAR : JA_SHR, 0, d, d, 16);
        }
        gput(l, n, d);
        break;
    }
    case J_DV_SWAP:
        d = gdst(l, n, JR_S0);
        ja_bits(A, JB_SWAP, 0, d, gp(l, x->in[0], JR_S0));
        if (x->aux <= TA_U16)
            ja_opi(A, x->aux == TA_I16 ? JA_SAR : JA_SHR, 0, d, d, 16);
        gput(l, n, d);
        break;
    case J_DV_ST: {
        int kind = (int)(x->aux & 255), swap = (int)(x->aux >> 8), v;

        ja_lea(A, JR_S1, gp(l, x->in[0], JR_S0), gp(l, x->in[1], JR_S1), 0, 0);
        if (kind >= TA_F32) {
            v = stored(l, x->in[2], fpr(l, x->in[2], JF_S1));
            if (kind == TA_F64 && !swap) {
                ja_fst(A, v, JR_S1, 0);
                break;
            }
            if (kind == TA_F64)
                ja_f2g(A, JR_S0, v);
            else
                ja_single(A, 1, JR_S0, v);
            if (swap)
                ja_bits(A, JB_SWAP, kind == TA_F64, JR_S0, JR_S0);
            ja_st(A, kind == TA_F64 ? JSZ_64 : JSZ_32, JR_S0, JR_S1, 0);
            break;
        }
        v = gp(l, x->in[2], JR_S0);
        if (swap) {
            ja_bits(A, JB_SWAP, 0, JR_S0, v);
            v = JR_S0;
            if (kind <= TA_U16)
                ja_opi(A, JA_SHR, 0, v, v, 16);
        }
        ja_st(A, ta_size(kind), v, JR_S1, 0);
        break;
    }
    case J_CLZ:
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S0);
        ja_bits(A, JB_CLZ, 0, d, a);
        gput(l, n, d);
        break;
    case J_STORE_NUM: {
        int v = l->al->loc[x->in[2]].reg, sz = x->aux ? JSZ_32 : JSZ_64;

        a = gp(l, x->in[0], JR_S0);
        if (jj_is_const(jj_at(l->g, x->in[2])) || v == JJ_NOREG) {
            ja_lea(A, JR_S1, a, gp(l, x->in[1], JR_S1), 3, 0);
            ja_st(A, sz, gp(l, x->in[2], JR_S0), JR_S1, 0);
        } else {
            b = gp(l, x->in[1], JR_S1);
            if (!ja_mema(A, 1, sz, v, a, b, 3, 0)) {
                ja_lea(A, JR_S1, a, b, 3, 0);
                ja_st(A, sz, v, JR_S1, 0);
            }
        }
        break;
    }
    case J_STORE_TA:
        a = gp(l, x->in[0], JR_S0);
        b = gp(l, x->in[1], JR_S1);
        if (x->aux >= TA_F32) {
            int v = l->al->loc[x->in[2]].reg;

            if (jj_is_const(jj_at(l->g, x->in[2])) || v == JJ_NOREG) {
                /* a constant would take S0: the address is made once more behind it */
                v = fpr(l, x->in[2], JF_S1);
                a = gp(l, x->in[0], JR_S0);
            }
            ja_fstx(A, x->aux == TA_F32, stored(l, x->in[2], v), a, b);
        } else {
            int v = l->al->loc[x->in[2]].reg;

            if (jj_is_const(jj_at(l->g, x->in[2])) || v == JJ_NOREG) {
                /* three operands without registers: the element's address in S1, the value in S0 */
                ja_opi(A, JA_SHL, 1, JR_S1, b, (int)(ta_size((int)x->aux) >= JSZ_32 ? 2 : ta_size((int)x->aux) >= JSZ_16 ? 1 : 0));
                ja_op(A, JA_ADD, 1, JR_S1, a, JR_S1);
                v = gp(l, x->in[2], JR_S0);
                ja_st(A, ta_size((int)x->aux), v, JR_S1, 0);
            } else {
                ja_stx(A, ta_size((int)x->aux), v, a, b);
            }
        }
        break;
    case J_STORE_SLOT: case J_STORE_ELEM:
        emit_store(l, n);
        if (l->grown_at == n) {
            ja_bind(A, l->grown);
            l->grown_at = JN_NONE;
        }
        break;
    case J_SLOT_OR:
        d = gdst(l, n, JR_S1);
        c = cold(l, n, d, 0);
        if (c == NULL)
            break;
        c->exit = ex;
        ok = c->in;
        ex = c->back;
        if ((x->aux & 15) == 0) {
            ja_jmp(A, ok);
        } else {
            uint32_t hit = ja_label(A);

            a = gp(l, x->in[0], JR_S0);
            ob_shape(l, JR_S0, a);
            for (k = 0; k < (int)(x->aux & 15); k++) {
                cmp_shape(l, JR_S0, l->g->in->shapes[l->g->shlist.v[(x->aux >> 4) + (uint32_t)k]].sh);
                if (k + 1 < (int)(x->aux & 15))
                    ja_jcc(A, JCC_EQ, hit);
                else
                    ja_jcc(A, JCC_NE, ok);
            }
            ja_bind(A, hit);
            a = gp(l, x->in[0], JR_S0);
            {
                const uint32_t off = (uint32_t)l->g->consts.v[jj_at(l->g, x->in[2])->aux];

                if (off & JJ_AWAY) {
                    ob_props(l, JR_S0, a, off);
                    a = JR_S0;
                }
                if (off & JJ_NARROW) {
                    ja_ld(A, JSZ_32, d, a, word_at(l, off));
                    word_value(l, d, JR_S0);
                } else {
                    ja_ld(A, JSZ_64, d, a, JJ_OFF(off));
                }
            }
        }
        ja_bind(A, ex);
        gput(l, n, d);
        break;
    case J_ELEM_OR: {
        int t;

        d = gdst(l, n, JR_S1);
        c = cold(l, n, d, 0);
        if (c == NULL)
            break;
        c->exit = ex;
        ok = c->in;
        ex = c->back;
        t = temp(l);
        a = t < 0 && d == JR_S1 ? 0 : gp(l, x->in[0], JR_S0);
        b = t < 0 && d == JR_S1 ? 0 : gp(l, x->in[1], JR_S1);
        if (t < 0 && d != JR_S1 && d != a && d != b)
            t = d;                              /* no other is free, but the result's own */
        c->asked = t >= 0;
        if (t < 0) {
            ja_jmp(A, ok);
        } else {
            ja_ld(A, JSZ_32, t, a, lay->off_arr_count);
            ja_cmp(A, 0, b, t);
            ja_jcc(A, JCC_AE, ok);
            ob_elems(l, t, a);
            ja_ldx(A, JSZ_64, t, t, b);
            tag_of(l, JR_S0, t);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_UNINIT);
            ja_jcc(A, JCC_EQ, ok);
            if (x->aux)
                ja_movi(A, d, JJ_TRUE);
            else
                ja_mov(A, d, t);
        }
        ja_bind(A, ex);
        gput(l, n, d);
        break;
    }
    case J_HOME: {
        uint32_t have = ja_label(A);

        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S1);
        ja_ld(A, JSZ_64, d, a, lay->off_home);
        ja_cmpi(A, 1, d, 0);
        ja_jcc(A, JCC_NE, have);
        ja_movi(A, d, JJ_UNDEFINED);
        ja_bind(A, have);
        gput(l, n, d);
        break;
    }
    case J_ACCESSOR:
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S1);
        ja_ld(A, JSZ_64, JR_S1, a, JJ_OFF(x->aux));
        ja_ld(A, JSZ_64, d, JR_S1, (x->aux & 1) != 0 ? 8 : 0);
        ja_cmpi(A, 1, d, 0);
        ja_jcc(A, JCC_EQ, ex);
        gput(l, n, d);
        break;
    case J_PROTO:
        a = gp(l, x->in[0], JR_S0);
        d = gdst(l, n, JR_S1);
        ob_shape(l, JR_S1, a);
        sh_ld(l, JSZ_64, d, JR_S1, l->lay->off_shape_proto);
        ja_cmpi(A, 1, d, 0);
        ja_jcc(A, JCC_EQ, ex);
        gput(l, n, d);
        break;
    case J_INSTOF: {
        uint32_t loop = ja_label(A), yes, no, end = ja_label(A), tt = JN_NONE, tf = JN_NONE, br;
        JLoc *q = &l->al->loc[x->in[1]];

        d = gdst(l, n, JR_S1);
        if (fusable_test(l, n, &tt, &tf, &br))
            l->skipto = br;             /* only a branch wants it: go where it goes */
        yes = tt != JN_NONE ? tt : ja_label(A);
        no = tt != JN_NONE ? tf : ja_label(A);
        b = q->reg != JJ_NOREG ? q->reg : temp(l);
        if (b < 0) {
            ja_jmp(A, ex);
            gput(l, n, d);
            break;
        }
        gp(l, x->in[1], b);
        a = gp(l, x->in[0], JR_S0);
        if (x->aux == 0) {                  /* else it is known to be an object */
            tag_of(l, JR_S1, a);
            ja_cmpi(A, 0, JR_S1, JJ_TAG_OBJECT);
            ja_jcc(A, JCC_NE, no);
        }
        ja_mov(A, JR_S0, a);
        ja_bind(A, loop);
        ob_shape(l, JR_S1, JR_S0);
        sh_ld(l, JSZ_64, JR_S1, JR_S1, l->lay->off_shape_proto);
        ja_cmp(A, 1, JR_S1, b);
        ja_jcc(A, JCC_EQ, yes);
        ja_cmpi(A, 1, JR_S1, 0);
        ja_jcc(A, JCC_EQ, end);
        ja_mov(A, JR_S0, JR_S1);
        ja_jmp(A, loop);
        ja_bind(A, end);
        ob_class(l, JR_S0, JR_S0);
        ja_cmpi(A, 0, JR_S0, lay->cls_proxy);
        ja_jcc(A, JCC_EQ, ex);
        if (tt != JN_NONE) {
            if (no != l->nextlab)
                ja_jmp(A, no);
            break;
        }
        ja_bind(A, no);
        end = ja_label(A);
        ja_movi(A, d, 0);
        ja_jmp(A, end);
        ja_bind(A, yes);
        ja_movi(A, d, 1);
        ja_bind(A, end);
        gput(l, n, d);
        break;
    }
    case J_TYPEOF: {
        uint32_t small = ja_label(A);

        d = gdst(l, n, JR_S1);
        c = cold(l, n, d, 0);
        if (c == NULL)
            break;
        ok = c->in;
        ex = c->back;
        a = gp(l, x->in[0], JR_S1);
        tag_of(l, JR_S0, a);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
        ja_jcc(A, JCC_EQ, ok);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE);
        ja_jcc(A, JCC_BE, small);
        ja_movi(A, JR_S0, JJ_TAG_DOUBLE);
        ja_bind(A, small);
        load_addr(l, d, lay->p_typeof_tag);
        ja_ldx(A, JSZ_64, d, d, JR_S0);
        ja_cmpi(A, 1, d, 0);
        ja_jcc(A, JCC_EQ, ok);
        ja_bind(A, ex);
        gput(l, n, d);
        break;
    }
    case J_NAME: {
        uint32_t other = ja_label(A);

        d = gdst(l, n, JR_S1);
        c = cold(l, n, d, 0);
        if (c == NULL)
            break;
        ok = c->in;
        ex = c->back;
        a = gp(l, x->in[0], JR_S1);
        tag_of(l, JR_S0, a);
        ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, JJ_TAG_ROPE);
        ja_cmpi(A, 0, JR_S0, 0);
        ja_jcc(A, JCC_EQ, ok);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_STRING - JJ_TAG_ROPE);
        ja_jcc(A, JCC_NE, other);
        untag(l, JR_S0, a, NULL);
        ja_ld(A, JSZ_64, JR_S0, JR_S0, lay->off_str_len);
        ja_opi(A, JA_SHR, 1, JR_S0, JR_S0, 62);     /* what kind of name the string is */
        ja_cmpi(A, 0, JR_S0, 1);
        ja_jcc(A, JCC_NE, ok);
        ja_bind(A, other);
        ja_mov(A, d, a);
        ja_bind(A, ex);
        gput(l, n, d);
        break;
    }
    case J_TYPEOF_IS: {
        int kind = x->aux & 0xff, inv = (int)(x->aux >> 8);
        uint32_t no, tt = JN_NONE, tf = JN_NONE, br;

        d = gdst(l, n, JR_S1);
        c = cold(l, n, d, 0);
        if (c == NULL)
            break;
        ok = c->in;
        ex = c->back;
        if (fusable_test(l, n, &tt, &tf, &br)) {        /* only a branch wants it: go where it goes */
            l->skipto = br;
            c->t = tt;
            c->f = tf;
            ja_bind(A, ex);
            ex = inv ? tf : tt;
            no = inv ? tt : tf;
        } else {
            no = ja_label(A);
        }
        a = gp(l, x->in[0], JR_S1);
        if (a == d && tt == JN_NONE) {
            /* the value goes before the result is there */
            ja_jmp(A, ok);
            ja_bind(A, no);
            ja_bind(A, ex);
            gput(l, n, d);
            break;
        }
        tag_of(l, JR_S0, a);
        if (tt == JN_NONE)
            ja_movi(A, d, !inv);
        switch (kind) {
        case TO_NUMBER:
            ja_cmpi(A, 0, JR_S0, JJ_TAG_INT);
            ja_jcc(A, JCC_EQ, ex);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE);
            ja_jcc(A, JCC_AE, ex);
            break;
        case TO_STRING:
            ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, JJ_TAG_ROPE);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_STRING - JJ_TAG_ROPE);
            ja_jcc(A, JCC_BE, ex);
            break;
        case TO_BOOLEAN: case TO_SYMBOL:
            ja_cmpi(A, 0, JR_S0, kind == TO_BOOLEAN ? JJ_TAG_BOOL : JJ_TAG_SYMBOL);
            ja_jcc(A, JCC_EQ, ex);
            break;
        case TO_BIGINT:
            ja_cmpi(A, 0, JR_S0, JJ_TAG_BIGINT);
            ja_jcc(A, JCC_EQ, ex);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_SHORTBIG);
            ja_jcc(A, JCC_EQ, ex);
            break;
        case TO_UNDEFINED:
            ja_cmpi(A, 0, JR_S0, JJ_TAG_UNDEFINED);
            ja_jcc(A, JCC_EQ, ex);
            ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
            ja_jcc(A, JCC_NE, no);
            ob_test_dda(l, a);
            ja_jcc(A, JCC_NE, ex);
            break;
        default:
            if (kind == TO_OBJECT) {
                ja_cmpi(A, 0, JR_S0, JJ_TAG_NULL);
                ja_jcc(A, JCC_EQ, ex);
            }
            ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
            ja_jcc(A, JCC_NE, no);
            ob_test_dda(l, a);
            ja_jcc(A, JCC_NE, no);
            ob_class(l, JR_S0, a);
            ja_cmpi(A, 0, JR_S0, kind == TO_OBJECT ? lay->cls_object : lay->cls_bytecode_fn);
            ja_jcc(A, JCC_EQ, ex);
            ja_cmpi(A, 0, JR_S0, kind == TO_OBJECT ? lay->cls_array : lay->cls_c_fn);
            ja_jcc(A, JCC_EQ, ex);
            ja_cmpi(A, 0, JR_S0, kind == TO_OBJECT ? lay->cls_bytecode_fn : lay->cls_object);
            ja_jcc(A, JCC_EQ, no);
            ja_jmp(A, ok);
            break;
        }
        if (tt != JN_NONE) {
            if (no != l->nextlab)
                ja_jmp(A, no);
            break;
        }
        ja_bind(A, no);
        ja_movi(A, d, inv);
        ja_bind(A, ex);
        gput(l, n, d);
        break;
    }
    case J_GROW: {
        JLoc *p = &l->al->loc[x->in[0]], *q = &l->al->loc[x->in[1]];
        int kc = jj_is_const(jj_at(l->g, x->in[1])), t;
        uint32_t v;

        if (l->few && keep_here(l, n, -1, JN_NONE, JN_NONE, ex))
            break;
        c = cold(l, n, -1, 0);
        if (c == NULL)
            break;
        c->exit = ex;
        ok = c->in;
        ex = c->back;
        a = p->reg != JJ_NOREG ? p->reg : temp(l);
        b = !kc && q->reg != JJ_NOREG ? q->reg : temp(l);
        t = temp(l);
        if (a < 0 || b < 0 || t < 0) {
            ja_jmp(A, ok);
            ja_bind(A, ex);
            break;
        }
        gp(l, x->in[0], a);
        gp(l, x->in[1], b);
        v = x->aux != 1 && x->aux < 4 ? grown_value(l, n) : JN_NONE;
        append_fast(l, a, b, t, x->aux, ok, ex, v, l->grown);
        break;
    }
    case J_CHECK_END:
        a = gp(l, x->in[0], JR_S1);
        ob_flags(l, JR_S0, a);
        ja_opi(A, JA_AND, 0, JR_S0, JR_S0, (int32_t)(lay->flags_plain | lay->fast_mask | (x->aux ? 0 : lay->holey_mask)));
        ja_cmpi(A, 0, JR_S0, (int32_t)(lay->flags_arr | lay->fast_mask));
        ja_jcc(A, JCC_NE, ex);
        ob_shape(l, JR_S0, a);
        ja_ld(A, JSZ_64, JR_S1, JR_CTX, lay->off_ctx_array_shape);
        ja_cmp(A, 1, JR_S0, JR_S1);
        ja_jcc(A, JCC_NE, ex);
        ja_testi(A, JSZ_8, JR_CTX, lay->off_ctx_std, lay->std_mask);
        ja_jcc(A, JCC_EQ, ex);
        a = gp(l, x->in[0], JR_S0);
        ja_ldt(A, JR_S1, a, -1, lay->off_arr_body, JJ_TAG_INT, ex);
        a = gp(l, x->in[0], JR_S0);
        ja_ld(A, JSZ_32, JR_S0, a, lay->off_arr_count);
        ja_cmp(A, 0, JR_S0, JR_S1);
        ja_jcc(A, JCC_NE, ex);
        break;
    case J_SHRINK:
        a = gp(l, x->in[0], JR_S1);
        ja_ld(A, JSZ_32, JR_S0, a, lay->off_arr_count);
        ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, 1);
        ja_st(A, JSZ_32, JR_S0, a, lay->off_arr_count);
        ja_st(A, JSZ_32, JR_S0, a, lay->off_arr_body);
        break;
    case J_CELL_PTR:
        a = gp(l, x->in[0], JR_S0);
        ja_ld(A, JSZ_64, JR_S0, a, lay->off_fn_varrefs);
        ja_ld(A, JSZ_64, JR_S0, JR_S0, 8 * (int32_t)x->aux);
        d = gdst(l, n, JR_S0);
        ja_ld(A, JSZ_64, d, JR_S0, lay->off_varref_pvalue);
        gput(l, n, d);
        break;
    case J_TLOAD_SLOT: case J_TLOAD_ELEM: case J_TLOAD_VAR: case J_TLOAD_ABS:
        if (x->op == J_TLOAD_SLOT && (x->aux & JJ_NARROW)) {
#if JJ_X64
            if (x->rep == R_OBJ) {
                a = gp(l, x->in[0], JR_S0);
                ja_testi(A, JSZ_32, a, word_at(l, x->aux), 7);
                ja_jcc(A, JCC_NE, ex);
                d = gdst(l, n, JR_S0);
                ja_ld(A, JSZ_32, d, a, word_at(l, x->aux));
                gput(l, n, d);
                break;
            }
#endif
            ja_ld(A, JSZ_32, JR_S0, gp(l, x->in[0], JR_S0), word_at(l, x->aux));
            if (x->rep == R_OBJ) {
                ja_tsti(A, JR_S0, 7);
                ja_jcc(A, JCC_NE, ex);
                d = gdst(l, n, JR_S0);
                ja_mov(A, d, JR_S0);
                gput(l, n, d);
                break;
            }
#if JJ_X64
            ja_opi(A, JA_SAR, 0, JR_S0, JR_S0, 1);
            ja_jcc(A, JCC_AE, ex);              /* the carry is the bit that went out */
            if (x->rep != R_F64) {
                d = gdst(l, n, JR_S0);
                ja_mov32(A, d, JR_S0);
                gput(l, n, d);
                break;
            }
#else
            ja_tsti(A, JR_S0, 1);
            ja_jcc(A, JCC_EQ, ex);
#endif
            if (x->rep == R_F64) {
#if !JJ_X64
                ja_opi(A, JA_SAR, 0, JR_S0, JR_S0, 1);
#endif
                d = fdst(l, n, JF_S0);
                ja_i2f(A, 0, d, JR_S0);
                fput(l, n, d);
            } else {
                d = gdst(l, n, JR_S0);
                ja_opi(A, JA_SAR, 0, d, JR_S0, 1);
                gput(l, n, d);
            }
            break;
        }
        if (x->rep != R_F64) {
            place_of(l, x, &a, &b, &cv);
            d = gdst(l, n, JR_S1);
            ja_ldt(A, d, a, b, cv, x->rep == R_I32 ? JJ_TAG_INT : JJ_TAG_OBJECT, ex);
            gput(l, n, d);
        } else {
            uint32_t in, back;

            d = fdst(l, n, JF_S0);
            c = cold(l, n, d, 1);
            if (c == NULL)
                break;
            c->exit = ex;
            in = c->in;
            back = c->back;
            place_of(l, x, &a, &b, &cv);
            ja_fldt(A, d, a, b, cv, in, in);
            ja_bind(A, back);
            fput(l, n, d);
        }
        break;
    case J_LOAD_ABS:
        load_const(l, JR_S0, l->g->consts.v[x->aux], 0);
        d = gdst(l, n, JR_S0);
        ja_ld(A, JSZ_64, d, JR_S0, 0);
        gput(l, n, d);
        break;
    case J_STR_LEN:
        a = gp(l, x->in[0], JR_S0);
        untag(l, JR_S0, a, NULL);
        d = gdst(l, n, JR_S0);
        ja_ld(A, JSZ_32, d, JR_S0, lay->off_str_len);
        ja_opi(A, JA_SHL, 0, d, d, 1);
        ja_opi(A, JA_SHR, 0, d, d, 1);
        gput(l, n, d);
        break;

    case J_LPARAM: break;                   /* put in its place at the entry */
    case J_LRET:
        if (x->in[0] != JN_NONE) {
            if (jj_at(l->g, x->in[0])->rep == R_F64)
                ja_fmov(A, 0, fpr(l, x->in[0], 0));
            else
                ja_mov(A, JR_RET, gp(l, x->in[0], JR_RET));
        }
        save_regs(l, JJ_GPR_CALLEE & l->used_g, JJ_FPR_CALLEE & l->used_f, 1);
        ja_epilogue(A);
        break;
    case J_LBIN:
        d = gdst(l, n, JR_S0);
        if (is_i32c(l, x->in[1], &cv)) {
            ja_opi(A, (int)x->aux, 1, d, gp(l, x->in[0], JR_S0), cv);
        } else {
            a = gp(l, x->in[0], JR_S0);
            ja_op(A, (int)x->aux, 1, d, a, gp(l, x->in[1], JR_S1));
        }
        gput(l, n, d);
        break;
    case J_LEXT:
        d = gdst(l, n, JR_S0);
        a = gp(l, x->in[0], JR_S0);
        if (x->aux)
            ja_sxt(A, d, a);
        else
            ja_mov32(A, d, a);
        gput(l, n, d);
        break;
    case J_LLD: case J_LST: {
        int32_t off = (int32_t)(x->aux << 8) >> 8;
        int kind = (int)(x->aux >> 24 & 31), sh = (int)(x->aux >> 29), st = x->op == J_LST, fp = kind == JM_F64;
        uint32_t idx = x->in[1 + st], val = st ? x->in[1] : JN_NONE;

        a = gp(l, x->in[0], JR_S0);
        if (idx != JN_NONE) {
            JLoc *o = st ? &l->al->loc[val] : NULL;

            b = gp(l, idx, JR_S1);
            if (fp)
                d = st ? fpr(l, val, JF_S0) : fdst(l, n, JF_S0);
            else
                d = !st ? gdst(l, n, JR_S0) : !jj_is_const(jj_at(l->g, val)) && o->reg != JJ_NOREG ? o->reg : -1;
            if (d < 0 || !ja_mema(A, st, kind, d, a, b, sh, off)) {
                ja_lea(A, JR_S0, a, b, sh, off);
                a = JR_S0;
                off = 0;
                idx = JN_NONE;
            }
        }
        if (idx == JN_NONE) {
            if (fp) {
                d = st ? fpr(l, val, JF_S0) : fdst(l, n, JF_S0);
                if (st)
                    ja_fst(A, d, a, off);
                else
                    ja_fld(A, d, a, off);
            } else if (st) {
                ja_st(A, kind, gp(l, val, JR_S1), a, off);
            } else {
                d = gdst(l, n, JR_S0);
                ja_ld(A, kind, d, a, off);
            }
        }
        if (!st && fp)
            fput(l, n, d);
        else if (!st)
            gput(l, n, d);
        break;
    }
    case J_LSEL: {
        JNode *cn = jj_at(l->g, x->in[0]);
        uint32_t end;

        if (x->aux == JJ_SEL_FUSED) {
            if (cn->op == J_FCMP && x->rep == R_F64 && (cn->aux == JCC_LT || cn->aux == JCC_GT) && cn->in[0] == x->in[1] && cn->in[1] == x->in[2]) {
                d = fdst(l, n, JF_S0);
                ja_fpick(A, cn->aux == JCC_GT, d, fpr(l, x->in[1], JF_S0), fpr(l, x->in[2], JF_S1));
                fput(l, n, d);
                break;
            }
            k = emit_flags(l, x->in[0]);
        } else {
            ja_cmpi(A, 0, gp(l, x->in[0], JR_S0), 0);
            k = JCC_NE;
        }
        /* neither a load nor a move touches the flags; constants use moves only */
        if (!JJ_IS_FP(x->rep)) {
            d = gdst(l, n, JR_S1);
            ja_mov(A, d, gp(l, x->in[2], d));
#if QJS_WASM
            if (l->g->wasm && x->type != 0) {
                /* guessed by the processor, so that what follows does not wait for the comparison */
                end = ja_label(A);
                ja_jcc(A, cc_not(k), end);
                ja_mov(A, d, gp(l, x->in[1], d));
                ja_bind(A, end);
                gput(l, n, d);
                break;
            }
#endif
            ja_cmov(A, k, d, gp(l, x->in[1], JR_S0));
            gput(l, n, d);
            break;
        }
        end = ja_label(A);
        d = fdst(l, n, JF_S0);
        ja_fmov(A, d, fpr(l, x->in[2], d));
        ja_jcc(A, cc_not(k), end);
        ja_fmov(A, d, fpr(l, x->in[1], d));
        ja_bind(A, end);
        fput(l, n, d);
        break;
    }
    case J_VLD: case J_VST: {
        int st = x->op == J_VST, way = (int)(x->aux >> 24 & 31), r = st ? fpr(l, x->in[1], JF_S1) : fdst(l, n, JF_S0);

        if (QJS_EMBED && st && !l->g->cabi && (way == VK_F32X2 || (way == VK_FULL && x->aux >> 29 == 3)))
            r = ja_fstored(A, JF_S0, r);
        a = gp(l, x->in[0], JR_S0);
        ja_vway(A, st, way, r, a, gp(l, x->in[1 + st], JR_S1), (int)(x->aux >> 29),
                (int32_t)(x->aux << 8) >> 8);
        break;
    }
    case J_VBIN: ja_vop(A, (int)x->aux, fdst(l, n, JF_S0), fpr(l, x->in[0], JF_S0), fpr(l, x->in[1], JF_S1)); break;
    case J_VSHIFT: ja_vshift(A, (int)(x->aux >> 8), fdst(l, n, JF_S0), fpr(l, x->in[0], JF_S0), (int)(x->aux & 255)); break;
    case J_VSPLAT:
        k = jj_at(l->g, x->in[0])->rep == R_F64;
        ja_vsplat(A, k, fdst(l, n, JF_S0), k ? fpr(l, x->in[0], JF_S0) : gp(l, x->in[0], JR_S0));
        break;
    case J_VCVT: ja_vcvt(A, (int)x->aux, fdst(l, n, JF_S0), fpr(l, x->in[0], JF_S0)); break;
    case J_VBAD:
        d = gdst(l, n, JR_S0);
        ja_vbad(A, d, fpr(l, x->in[0], JF_S0));
        gput(l, n, d);
        break;
    case J_VRED:
        d = gdst(l, n, JR_RET);
        ja_vred(A, (int)x->aux, d, fpr(l, x->in[0], JF_S0));
        gput(l, n, d);
        break;
    case J_LCALL: {
        PMove m[16];
        uint32_t *in = jj_inputs(l->g, x), cnt = x->in[1], i, ng = 0, nf = 0;

        if (cnt > 16) {
            lfail(l);
            break;
        }
        for (i = 0; i < cnt; i++) {
            int fp = jj_at(l->g, in[i])->rep == R_F64;

            if (fp ? nf == 8 : ng == JJ_NARG_REGS) {
                lfail(l);                   /* arguments on the stack are not supported */
                return;
            }
            src_of(l, in[i], &m[i]);
            m[i].dk = fp ? PK_F : PK_G;
            m[i].d = fp ? (int32_t)nf++ : arg_regs[ng++];
        }
        parallel(l, m, cnt);
        ja_call_helper(A, JRL_SYMBOL + (int)x->aux);
        if (x->rep == R_F64)
            fput(l, n, 0);
        else if (x->rep != R_NONE)
            gput(l, n, JR_RET);
        break;
    }

    case J_CALL_S:
        if (x->aux != JH_ADD_SLOT || !emit_alloc(l, n))
            emit_call(l, n);
        break;
    case J_CALL_P:
        if (x->aux != JH_FROM_CHAR || !emit_alloc(l, n))
            emit_call(l, n);
        break;
#if QJS_EMBED
    case J_CALL_F: fast_sure(l, n); break;
#endif
    case J_CALL_N:
#if QJS_EMBED
        if ((x->aux & 0xff) == NK_FAST) {
            emit_fast(l, n);
            break;
        }
#endif
        emit_native(l, n);
        break;
    case J_CALL_W:
        if (x->aux != JH_ADD_RUN || !emit_alloc(l, n))
            emit_call(l, n);
        break;
    case J_CALL_H: case J_CALL_V: case J_CALL_D: case J_CALL_JIT: emit_call(l, n); break;
    case J_CALL_A:
        if (!emit_alloc(l, n))
            emit_call(l, n);
        break;
    default: lfail(l); break;
    }
}

/* Is every value that `to` takes from `from` in its place already? */
static int no_moves(L *l, uint32_t from, uint32_t to)
{
    JGraph *g = l->g;
    JBlock *b = &g->b.v[to];
    uint32_t k, c;

    for (k = 0; k < b->npreds && g->pool.v[b->preds + k] != from; k++)
        ;
    if (k == b->npreds)
        return 0;
    for (c = b->first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
        uint32_t v = g->pool.v[jj_at(g, c)->in[0] + k];
        const JLoc *o = &l->al->loc[c], *p = &l->al->loc[v];

        if (o->reg == JJ_NOREG && o->slot == -1)
            continue;
        if (v == c)
            continue;
        if (jj_is_const(jj_at(g, v)) || jj_at(g, v)->op == J_VOBJ || p->fp != o->fp || p->reg != o->reg ||
            ((o->reg == JJ_NOREG || o->slot_live) && (p->slot != o->slot || (o->reg != JJ_NOREG && !p->slot_live))))
            return 0;
    }
    return 1;
}

/* Every branch to block `from` goes to `to`: once blocks are left out there can be others than that of its predecessor. 0, with nothing changed: a
   block that jumps there has values to move, which it would not find among those `to` joins. */
static int branches_to(JGraph *g, const uint8_t *gone, uint32_t from, uint32_t to)
{
    uint32_t i, k;

    for (i = 0; i < g->b.n; i++)
        if (!gone[i] && g->b.v[i].succ[0] == from && g->b.v[i].last != JN_NONE && jj_at(g, g->b.v[i].last)->op == J_JUMP)
            return 0;
    for (i = 0; i < g->b.n; i++) {
        JBlock *b = &g->b.v[i];

        for (k = 0; k < 2; k++)
            if (b->succ[k] == from)
                b->succ[k] = to;
#if QJS_WASM
        if (g->wasm && b->last != JN_NONE && jj_at(g, b->last)->op == J_WTABLE)
            for (k = 0; k < jj_at(g, b->last)->type; k++)
                if (g->pool.v[jj_at(g, b->last)->aux + k] == from)
                    g->pool.v[jj_at(g, b->last)->aux + k] = to;
#endif
    }
    return 1;
}

/* Whether going from block `from` to block `to` moves nothing (phi_moves). */
static int phi_quiet(L *l, uint32_t from, uint32_t to)
{
    JGraph *g = l->g;
    JBlock *b = &g->b.v[to];
    uint32_t k, c;

    for (k = 0; k < b->npreds && g->pool.v[b->preds + k] != from; k++)
        ;
    if (k == b->npreds)
        return 0;
    for (c = b->first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next) {
        const JLoc *o = &l->al->loc[c], *p;
        uint32_t v = g->pool.v[jj_at(g, c)->in[0] + k];

        if (o->reg == JJ_NOREG && o->slot == -1)
            continue;
        p = &l->al->loc[v];
        if (jj_is_const(jj_at(g, v)) || p->reg != o->reg || p->fp != o->fp ||
            ((o->reg == JJ_NOREG || o->slot_live) && (p->slot != o->slot || (o->reg != JJ_NOREG && !p->slot_live))))
            return 0;
    }
    return 1;
}

/* Whether every way into the block is a branch: a jump would have to move for the block behind it. */
static int from_branches(JGraph *g, uint32_t b)
{
    uint32_t k;

    for (k = 0; k < g->b.v[b].npreds; k++)
        if (jj_at(g, g->b.v[g->pool.v[g->b.v[b].preds + k]].last)->op != J_BRANCH)
            return 0;
    return 1;
}

/*
 * The order of the code. A loop whose test comes first is turned round: the block with the test goes behind the last one of the loop, which
 * then runs into it, so a turn takes one jump instead of two. A block that only jumps on is not written; jumps to it go where it goes.
 */
static uint32_t place_blocks(L *l, uint32_t *emit, uint32_t ne)
{
    JGraph *g = l->g;
    uint32_t *at = jj_alloc(g->a, (g->b.n + 1) * sizeof(uint32_t)), *out = jj_alloc(g->a, (ne + 1) * sizeof(uint32_t)), i, k, n = 0;
    uint8_t *gone = jj_alloc(g->a, g->b.n + 1), *latch = jj_alloc(g->a, g->b.n + 1);

    if (g->a->oom)
        return 0;
    /* A block that only jumps on is left out and the branches to it go straight to its target. A latch stays: the loop's test is placed
       behind it. */
    for (i = 0; i < g->loops.n; i++)
        if (g->loops.v[i].latch != JN_NONE)
            latch[g->loops.v[i].latch] = 1;
    for (i = 1; i < ne; i++) {
        JBlock *b = &g->b.v[emit[i]];

        gone[emit[i]] = b->first == b->last && jj_at(g, b->last)->op == J_JUMP && !latch[emit[i]] &&
                        b->succ[0] != emit[i] &&
                        (jj_at(g, g->b.v[b->succ[0]].first)->op != J_PHI || (from_branches(g, emit[i]) && phi_quiet(l, emit[i], b->succ[0])));
#if QJS_WASM
        if (g->wasm)
            gone[emit[i]] = !latch[emit[i]] && wasm_skips(l, emit[i]);
#endif
    }
    for (i = 0; i < ne; i++) {
        JBlock *b = &g->b.v[emit[i]];
        int s;

        if (gone[emit[i]])
            continue;
        for (s = 0; s < 2; s++)
            for (k = 0; b->succ[s] != JN_NONE && gone[b->succ[s]] && k < ne; k++)
                b->succ[s] = g->b.v[b->succ[s]].succ[0];
#if QJS_WASM
        if (g->wasm && jj_at(g, b->last)->op == J_WTABLE) {
            const JNode *t = jj_at(g, b->last);

            for (k = 0; k < t->type; k++)
                while (gone[g->pool.v[t->aux + k]])
                    g->pool.v[t->aux + k] = g->b.v[g->pool.v[t->aux + k]].succ[0];
        }
#endif
        out[n++] = emit[i];
    }
    memcpy(emit, out, n * sizeof(uint32_t));
    ne = n;
    /* at[b]: the loop, plus one, whose test is to follow block b */
    for (i = 0; i < g->loops.n; i++) {
        JLoop *lp = &g->loops.v[i];
        uint32_t h = lp->header, t = lp->latch;
        JBlock *b;

        if (t == JN_NONE || h == t || h == emit[0] || g->b.v[h].cold || g->b.v[t].cold || at[t] != 0)
            continue;
        b = &g->b.v[h];
        if (b->last == JN_NONE || jj_at(g, b->last)->op != J_BRANCH || jj_at(g, g->b.v[t].last)->op != J_JUMP)
            continue;
        /* one way out of the loop, the other into it */
        if (g->b.v[b->succ[0]].depth >= b->depth && g->b.v[b->succ[1]].depth >= b->depth)
            continue;
        at[t] = i + 1;
    }
    /* A loop with its test at the end: the block that jumps back has nothing to do when every value is where the next turn wants it. */
    for (i = 1, n = 1; i < ne; i++) {
        JBlock *b = &g->b.v[emit[i]], *p = &g->b.v[emit[i - 1]];

        if (latch[emit[i]] && at[emit[i]] == 0 && b->first == b->last && jj_at(g, b->last)->op == J_JUMP && jj_at(g, p->last)->op == J_BRANCH &&
            b->npreds == 1 && (p->succ[0] == emit[i] || p->succ[1] == emit[i]) && no_moves(l, emit[i], b->succ[0]) &&
            branches_to(g, gone, emit[i], b->succ[0]))
            continue;
        emit[n++] = emit[i];
    }
    ne = n;
    n = 0;
    for (i = 0; i < ne; i++) {
        uint32_t lp = g->b.v[emit[i]].loop;

        if (lp != 0 && g->loops.v[lp - 1].header == emit[i] && g->loops.v[lp - 1].latch != JN_NONE && at[g->loops.v[lp - 1].latch] == lp)
            continue;
        out[n++] = emit[i];
        /* the test of an outer loop may follow that of the inner one */
        for (k = emit[i]; at[k] != 0 && n < ne;) {
            uint32_t w = at[k];

            at[k] = 0;
            k = g->loops.v[w - 1].header;
            out[n++] = k;
        }
    }
    if (n != ne)
        return 0;
    memcpy(emit, out, ne * sizeof(uint32_t));
    return ne;
}

/* The code of a node starts here; JN_NONE: that of none. */
static inline void mark_code(L *l, JJOutput *out, uint32_t node)
{
#if QJS_JIT_DEBUG || QJS_WASM
    JReloc at = { l->A.len, node };
    int on = 0;

#if QJS_JIT_DEBUG
    on = l->g->in->log != NULL;
#endif
#if QJS_WASM
    on |= l->g->notes;
#endif
    if (unlikely(on) && jj_push(l->A.a, &l->marks, at))
        out->marks = l->marks.v, out->nmarks = l->marks.n;
#else
    (void)l, (void)out, (void)node;
#endif
}

int jj_lower(JGraph *g, JAlloc *al, JJOutput *out)
{
    L *l = jj_alloc(g->a, sizeof(*l));
    JAsm *A;
    uint32_t i, k, *exit_of = NULL, *emit, ne = 0, c;

    if (l == NULL)
        return 0;
    A = &l->A;
    l->g = g;
    l->al = al;
    l->lay = g->lay;
    A->a = g->a;
    A->sse41 = g->lay->has_sse41;
    A->link = g->in->link;
    A->lines = g->lay->slow_jumps && !A->link;
    A->far = A->link && !g->cabi;
    if (g->cabi)
        for (i = 0; i < al->live.n; i++) {
            const JLoc *o = &al->loc[al->live.v[i]];

            if (o->reg != JJ_NOREG)
                *(o->fp ? &l->used_f : &l->used_g) |= 1u << o->reg;
        }
    A->cap = g->n.n * 96 + 65536;
    if (A->cap > JJ_MAX_CODE)
        A->cap = JJ_MAX_CODE;
#if QJS_WASM
    if (g->wasm) {
        uint64_t cap = (uint64_t)g->n.n * 48 + (uint64_t)g->pool.n * 16 + 65536;

        A->cap = cap > 48u << 20 ? 48u << 20 : (uint32_t)cap;
        A->wide = g->n.n * 24ull + g->pool.n * 8ull > 700000;
    }
#endif
    A->buf = jj_alloc_raw(g->a, A->cap);
    l->act = jj_alloc_raw(g->a, (al->live.n + 1) * sizeof(uint32_t));
    l->soonest = JN_NONE;
    for (k = 0; k < SNAP_MODES; k++)
        l->memo[k] = jj_alloc(g->a, (g->snaps.n + 1) * sizeof(uint32_t));
    l->lastexit = jj_alloc(g->a, (g->snaps.n + 1) * sizeof(uint32_t));
    l->blabel = jj_alloc(g->a, (g->b.n + 1) * sizeof(uint32_t));
    emit = jj_alloc(g->a, (g->b.n + 1) * sizeof(uint32_t));
    if (g->a->oom)
        return 0;
    l->total = al->nslots + (al->any_cold || g->cabi ? (uint32_t)(__builtin_popcount(ALL_GPR) + __builtin_popcount(ALL_FPR)) : 0);
#if QJS_WASM
    if (g->wasm) {
        if (g->wcatches) {
            /* calls that did not return have lost what the caller has in them */
            l->used_g |= JJ_GPR_CALLEE;
            l->used_f |= JJ_FPR_CALLEE;
            l->wpads = jj_alloc(g->a, ((size_t)g->wcalls.n + 1) * sizeof(*l->wpads));
            if (l->wpads == NULL)
                return 0;
            memset(l->wpads, 0, ((size_t)g->wcalls.n + 1) * sizeof(*l->wpads));
        }
        l->total = al->nslots + g->wlocals + (uint32_t)(__builtin_popcount(WASM_SAVED_G(l)) + __builtin_popcount(WASM_SAVED_F(l)));
    }
#endif
    l->frame = (16 + 8 * l->total + 8 * al->out_words + 15) & ~15u;
    for (i = 0; i < g->b.n; i++)
        l->blabel[i] = ja_label(A);
    l->common = ja_label(A);
    l->throw_label = ja_label(A);
    l->overflow = ja_label(A);

    /* entry: link the frame, name the code, test the stack, store what the caller passed in registers */
#if QJS_WASM
    if (g->wasm) {
        l->bare = wasm_bare(l);
        wasm_quick(l);
        if (!l->bare)
            ja_prologue(A, l->frame);
        wasm_entry(l);
        goto body;
    }
#endif
    ja_prologue(A, l->frame);
    if (g->cabi) {
        PMove m[16];
        uint32_t n = 0;

        save_regs(l, JJ_GPR_CALLEE & l->used_g, JJ_FPR_CALLEE & l->used_f, 0);
        for (c = g->b.v[g->order.v[0]].first; c != JN_NONE && jj_at(g, c)->op == J_LPARAM; c = jj_at(g, c)->next) {
            JLoc *o = &al->loc[c];

            if (o->end <= o->start)
                continue;
            if (n == 16)
                return 0;
            m[n].raw = K_VALUE;
            m[n].sk = jj_at(g, c)->rep == R_F64 ? PK_F : PK_G;
            m[n].s = m[n].sk == PK_F ? (int32_t)jj_at(g, c)->aux : arg_regs[jj_at(g, c)->aux];
            m[n].dk = o->reg != JJ_NOREG ? m[n].sk : PK_M;
            m[n].d = o->reg != JJ_NOREG ? o->reg : o->slot;
            n++;
        }
        parallel(l, m, n);
        for (c = g->b.v[g->order.v[0]].first; c != JN_NONE && jj_at(g, c)->op == J_LPARAM; c = jj_at(g, c)->next)
            if (al->loc[c].reg != JJ_NOREG && al->loc[c].slot_live) {
                if (al->loc[c].fp)
                    ja_fst(A, al->loc[c].reg, JR_SLOT, slot_off(l, al->loc[c].slot));
                else
                    ja_st(A, JSZ_64, al->loc[c].reg, JR_SLOT, slot_off(l, al->loc[c].slot));
            }
        goto body;
    }
    if (A->far) {
        if (ja_link_slot(A, 0, JLK_SELF) != JJ_LINK_SELF || ja_link_slot(A, 0, JLK_DEAD) != JJ_LINK_DEAD)
            return 0;
        ja_ldlink(A, JR_S0, JJ_LINK_SELF);
        out->self_pos = JN_NONE;
    } else {
        out->self_pos = ja_movi_patch(A, JR_S0);
    }
    ja_st(A, JSZ_64, JR_S0, JR_FP, -8);
    load_addr(l, JR_S0, g->lay->p_stack_limit);
    ja_ld(A, JSZ_64, JR_S0, JR_S0, 0);
    ja_cmp(A, 1, JR_SP, JR_S0);
    ja_jcc(A, JCC_B, l->overflow);
    ja_st(A, JSZ_64, arg_regs[0], JR_SLOT, slot_off(l, JJ_SLOT_CALLEE));
    ja_st(A, JSZ_64, arg_regs[1], JR_SLOT, slot_off(l, JJ_SLOT_THIS));

body:
    for (k = 0; k < 2; k++)
        for (i = 0; i < g->order.n; i++)
            if (g->b.v[g->order.v[i]].cold == k && g->b.v[g->order.v[i]].first != JN_NONE)
                emit[ne++] = g->order.v[i];
    if (ne == 0 || emit[0] != g->order.v[0])
        return 0;
    ne = place_blocks(l, emit, ne);
    if (ne == 0)
        return 0;
    for (i = 0; i < ne && !A->failed; i++) {
        uint32_t lp = g->b.v[emit[i]].loop;

        l->small = g->b.v[emit[i]].small == 3;
        l->few = g->b.v[emit[i]].small > 1 && A->far;
        l->some = g->b.v[emit[i]].small != 0 && A->far;
        l->nextlab = i + 1 < ne ? l->blabel[emit[i + 1]] : JN_NONE;
        l->skipto = JN_NONE;
        l->plain_obj = JN_NONE;
        l->grown_at = JN_NONE;
        /* the first block of a loop that is entered by a jump: the filling is never run */
        if (lp != 0 && !g->b.v[emit[i]].cold && i > 0 && g->b.v[emit[i - 1]].loop != lp && !g->loops.v[lp - 1].has_call) {
            pad(A);
            if (!l->small)
                ja_align(A, 16);
        }
        ja_bind(A, l->blabel[emit[i]]);
        for (c = g->b.v[emit[i]].first; c != JN_NONE && !A->failed; c = jj_at(g, c)->next) {
            mark_code(l, out, c);
            if (l->skipto != JN_NONE) {
                if (c == l->skipto)
                    l->skipto = JN_NONE;
                continue;
            }
            emit_node(l, c, i + 1 < ne ? emit[i + 1] : JN_NONE);
            if (l->some)
                exits_here(l, 1);
        }
        exits_here(l, 0);
    }
    pad(A);
    out->at_cold = A->hot = A->len;
    emit_backs(l);
    /* the exits of these pieces were asked for far from here */
    k = JJ_X64 && A->link && !g->cabi ? A->pos.n : 0;
    if (k != 0) {
        exit_of = jj_alloc(g->a, k * sizeof(uint32_t));
        if (exit_of == NULL)
            return 0;
        for (i = 0; i < l->exits.n; i++)
            exit_of[l->exits.v[i].label] = i + 1;
    }
    for (i = 0; i < l->colds.n && !A->failed; i++) {
        if (l->colds.v[i].exit < k && exit_of[l->colds.v[i].exit] != 0)
            l->colds.v[i].exit = exit_for(l, l->exits.v[exit_of[l->colds.v[i].exit] - 1]);
        mark_code(l, out, l->colds.v[i].node);
        emit_cold(l, &l->colds.v[i]);
        exits_here(l, 0);
    }
    for (i = 0; i < l->wordofs.n && !A->failed; i++) {
        const LWordOf w = l->wordofs.v[i];

        ja_bind(A, w.in);
        word_from_tag(l, w.t, w.v, w.back);
        ja_jmp(A, w.back);
        exits_here(l, 0);
    }
    for (i = 0; i < l->flagged.n && !A->failed; i++) {
        const LFlag *f = &l->flagged.v[i];
        const int d = f->o == JR_S0 ? JR_S1 : JR_S0;

        ja_bind(A, f->in);
        ob_shape(l, d, f->o);
        ja_cmpi(A, 0, d, (int32_t)(uint32_t)(uintptr_t)f->sh);
        ja_jcc(A, JCC_EQ, f->back);
        ja_jmp(A, f->exit < k && exit_of[f->exit] != 0 ? exit_for(l, l->exits.v[exit_of[f->exit] - 1]) : f->exit);
        exits_here(l, 0);
    }
#if QJS_WASM
    if (g->wasm) {
        mark_code(l, out, JN_NONE);
        wasm_stubs(l);
        out->bare = (uint8_t)l->bare;
    }
#endif

    pad(A);                             /* before the first stub, which the others follow at once */
    out->at_exits = A->ends = A->len;
    if (g->cabi)
        goto fix;
    /* leaving: the numbers index the exit table, in the order the stubs were asked for */
    for (i = k = 0; i < l->exits.n; i++)
        k += l->exits.v[i].no == JN_NONE;
    for (i = 0; i < l->exits.n && !A->failed; i++) {
        LExit *e = &l->exits.v[i];

        if (e->no != JN_NONE)
            continue;
        e->no = l->nplaced++;
        ja_bind(A, e->label);
        ja_exit_jump(A, l->common, g->lay->off_ctx_exit, --k % JJ_EXIT_GROUP == 0 ? l->nplaced : 0);
    }
    if (l->nplaced > 0xffff)
        return 0;
    ja_bind(A, l->common);
    ja_tail_helper(A, JH_EXIT);

    /* a helper reported an exception: the backtrace is added if the error still needs one */
    ja_bind(A, l->throw_label);
    ja_tail_helper(A, JH_THROW_STUB);

    /* no room for the frame: the function, `this` and the frame are where the caller put them */
    ja_bind(A, l->overflow);
    ja_tail_helper(A, JH_STACK_OVERFLOW);
fix:
    if (A->failed)
        return 0;
    if (!ja_fixup(A)) {
#if QJS_JIT_DEBUG
        if (g->in->verify && !g->a->oom)
            abort();                    /* code that is whole has a layout */
#endif
        return 0;
    }
#if QJS_WASM
    if (g->wasm)
        wasm_tables(l);
#endif
    out->at_cold = ja_moved(A, out->at_cold);
    out->at_exits = ja_moved(A, out->at_exits);
    if (out->self_pos != JN_NONE)
        out->self_pos = ja_moved(A, out->self_pos);
#if QJS_JIT_DEBUG || QJS_WASM
    for (i = 0; i < l->marks.n; i++)
        l->marks.v[i].pos = ja_moved(A, l->marks.v[i].pos);
#endif

    out->exits = jj_alloc(g->a, (l->nplaced + 1) * sizeof(JSJitExit));
    if (out->exits == NULL)
        return 0;
    for (i = 0; i < l->nplaced; i++)
        out->exits[i].flags = 0xff;
    for (i = 0; i < l->exits.n; i++) {
        const LExit *e = &l->exits.v[i];
        JSJitExit *q = &out->exits[e->no];

        q->flags = 0;
        q->snap = encode_snap(l, e->snap, SNAP_REGS);
        q->blame = e->blame;
        q->reason = e->reason;
    }
    /* the numbers nobody has: as the one before, which takes the least room in a file */
    for (i = 1; i < l->nplaced; i++)
        if (out->exits[i].flags == 0xff)
            out->exits[i] = out->exits[i - 1];
    if (l->nplaced != 0 && out->exits[0].flags == 0xff)
        memset(&out->exits[0], 0, sizeof(out->exits[0]));
    out->nexits = l->nplaced;
    for (i = 0; i < l->patches.n; i++) {
        l->patches.v[i].at = ja_moved(A, l->patches.v[i].at);
        l->patches.v[i].stub = A->pos.v[l->patches.v[i].stub];
    }
    if (A->failed || g->a->oom)
        return 0;
    out->code = A->buf;
    out->code_len = A->len;
    out->frame_size = l->frame;
    out->save_at = -24 - 8 * (int32_t)al->nslots;       /* from the frame pointer, whatever slots are addressed from */
    out->slots_off = 24;
    out->save_off = al->nslots;
    out->sites = l->sites.v;        out->nsites = l->sites.n;
    out->maps = l->maps.v;          out->nmaps = l->maps.n;
    out->snaps = l->snaps.v;        out->nsnaps = l->snaps.n;
    out->words = l->words.v;        out->nwords = l->words.n;
    out->vobjs = l->vobjs.v;        out->nvobjs = l->vobjs.n;
    out->consts = l->consts.v;      out->nconsts = l->consts.n;
    out->patches = l->patches.v;    out->npatches = l->patches.n;
    out->links = A->links.v;        out->nlinks = A->links.n;
    out->lrelocs = A->lrel.v;       out->nlrelocs = A->lrel.n;
    out->shared = A->shared.v;      out->nshared = A->shared.n;
    out->relocs = A->rel.v;         out->nrelocs = A->rel.n;
    return 1;
}

/*
 * The routines a file has once for all its code, one for each choice of registers. They are called as the helpers that keep the registers are: the
 * operands stay where they are, one may be in the second scratch register, and that is where a result comes back, with "equal" when it is zero.
 * What they do not do themselves the engine's helper does, which gets everything as the caller left it.
 */
typedef struct LShared {
    L *l;
    int t0, t1;                     /* registers that are kept in the frame; t1 has the operand from the second scratch register */
    int framed, two;
} LShared;

enum { SHARED_WORD = 16, SHARED_LINK = 24, SHARED_FRAME = JJ_X64 ? 24 : 32 };

static void shared_enter(LShared *h)
{
    JAsm *A = &h->l->A;

    h->framed = 1;
    ja_opi(A, JA_SUB, 1, JR_SP, JR_SP, SHARED_FRAME);
    ja_st(A, JSZ_64, h->t0, JR_SP, 0);
    if (h->two) {
        ja_st(A, JSZ_64, h->t1, JR_SP, 8);
        ja_mov(A, h->t1, JR_S1);
    }
}

static void shared_leave(LShared *h, int whole)
{
    JAsm *A = &h->l->A;

    if (!h->framed)
        return;
    if (h->two) {
        if (whole)
            ja_mov(A, JR_S1, h->t1);
        ja_ld(A, JSZ_64, h->t1, JR_SP, 8);
    }
    ja_ld(A, JSZ_64, h->t0, JR_SP, 0);
    ja_opi(A, JA_ADD, 1, JR_SP, JR_SP, SHARED_FRAME);
}

/* Go on in the engine: it returns to the caller. */
static void shared_engine(LShared *h, int kind)
{
    JAsm *A = &h->l->A;
    int32_t at = h->l->lay->off_ctx_keep + 8 * kind;

#if JJ_X64
    ja_jmp_mem(A, JR_CTX, at);
#else
    ja_opi(A, JA_SUB, 1, JR_SP, JR_SP, 16);
    ja_st(A, JSZ_64, 30, JR_SP, 0);
    ja_call_mem(A, JR_CTX, at);
    ja_ld(A, JSZ_64, 30, JR_SP, 0);
    ja_opi(A, JA_ADD, 1, JR_SP, JR_SP, 16);
    ja_ret_link(A);
#endif
}

#if QJS_FIELD4 && JJ_X64
/* The same for a field of 32 bits, of the value in `v` or its word. */
static void shared_word_store(LShared *h, int o, int v)
{
    L *l = h->l;
    JAsm *A = &l->A;
    const JJLayout *lay = l->lay;
    const int t = h->t0;
    const uint32_t conv = ja_label(A), made = ja_label(A), have = ja_label(A), note = ja_label(A), noted = ja_label(A), v_ok = ja_label(A), last = ja_label(A),
                   less = ja_label(A), store = ja_label(A), done = ja_label(A), out = ja_label(A);

    ja_st(A, JSZ_64, JR_S0, JR_SP, SHARED_WORD);
    ja_opi(A, JA_SHL, 0, t, JR_S0, 3);
    ja_opi(A, JA_SHR, 0, t, t, 15);             /* the field's number, without the three marks above it */
    ja_lea(A, JR_S1, o, t, 2, lay->off_fields / 2);     /* word_at, for an offset of 8 times the number */
    tag_of(l, JR_S0, v);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
    ja_jcc(A, JCC_NE, conv);
    ja_mov32(A, t, v);
    ja_bind(A, have);
    ja_cmpm32(A, t, JR_S1, 0);
    ja_jcc(A, JCC_EQ, done);
    rc_cmp(l, o, 0);                    /* the fields of a nursery object hold no counts */
    ja_jcc(A, JCC_LT, store);
    word_free(l, t, v_ok);
    ja_opi(A, JA_AND, 0, JR_S0, t, -8);
    if (lay->one_head) {
        rc_step(l, JR_S0, 0);
        ja_jcc(A, JCC_S, note);
        ja_bind(A, noted);
    } else {
        rc_cmp(l, JR_S0, lay->rc_noted);
        ja_jcc(A, JCC_LT, note);
        ja_bind(A, noted);
        rc_step(l, JR_S0, 0);
    }
    ja_bind(A, v_ok);
    ja_ld(A, JSZ_32, JR_S0, JR_S1, 0);
    word_free(l, JR_S0, store);
    ja_opi(A, JA_AND, 0, JR_S0, JR_S0, -8);
    rc_cmp(l, JR_S0, 1);
    ja_jcc(A, JCC_BE, last);
    ja_bind(A, less);
    rc_step(l, JR_S0, 1);
    ja_bind(A, store);
    ja_st(A, JSZ_32, t, JR_S1, 0);
    ja_bind(A, done);
    shared_leave(h, 0);
    ja_ret_link(A);
    ja_bind(A, conv);
    word_from_tag(l, JT_INT | JT_BOOL | JT_NULL | JT_UNDEF | JT_UNINIT | JT_STR, v, made);
    ja_bind(A, made);
    ja_mov32(A, t, JR_S0);
    ja_jmp(A, have);
    ja_bind(A, note);
    ja_call_mem(A, JR_CTX, lay->off_ctx_keep + 8 * JSK_NOTE);
    ja_jcc(A, JCC_EQ, noted);
    if (lay->one_head)
        rc_step(l, JR_S0, 1);                   /* the helper counts it itself */
    ja_ld(A, JSZ_64, JR_S0, JR_SP, SHARED_WORD);
    shared_leave(h, 1);
    shared_engine(h, JSK_STORE_SLOT);
    /* the old value's last count: an object that waits already for being looked at goes on waiting */
    ja_bind(A, last);
    ja_testi(A, JSZ_32, JR_S1, 0, 7);
    ja_jcc(A, JCC_NE, out);
    ob_if_parked(l, JR_S0, less);
    ja_bind(A, out);
    ja_ld(A, JSZ_64, JR_S0, JR_SP, SHARED_WORD);
    ja_opi(A, JA_OR, 0, JR_S0, JR_S0, (int32_t)JK_AUX(JK_LAST));
    shared_leave(h, 1);
    shared_engine(h, JSK_STORE_SLOT);
}
#endif

/* `k`: the register of an element's number, or -1 for a field, whose number is in the first scratch register. The result for an element that is a
   hole is 1, and nothing was done. */
static void shared_store(LShared *h, int o, int v, int k, uint32_t word)
{
    L *l = h->l;
    JAsm *A = &l->A;
    const JJLayout *lay = l->lay;
    int t = h->t0, saved = !JJ_X64 || k >= 0;   /* is the word in the frame? */
    uint32_t slow = ja_label(A), last = ja_label(A), less = ja_label(A), store = ja_label(A), done = ja_label(A), v_ok = ja_label(A), out = ja_label(A);
#if JJ_X64
    uint32_t note = ja_label(A), noted = ja_label(A);
#endif
#if QJS_FIELD4
    const uint32_t narrow = JJ_X64 ? ja_label(A) : slow;
#endif

    shared_enter(h);
    if (k >= 0)
        ja_movi(A, JR_S0, word);
    if (saved)
        ja_st(A, JSZ_64, JR_S0, JR_SP, SHARED_WORD);
    /* a prototype or a watched object: the engine wants to know */
    ob_test(l, o, lay->flags_event);
    ja_jcc(A, JCC_NE, slow);
    if (k < 0) {
#if QJS_FIELD4
        ja_tsti(A, JR_S0, (int32_t)JK_AUX(JK_NARROW));
        ja_jcc(A, JCC_NE, narrow);
#endif
        ja_opi(A, JA_SHL, 0, t, JR_S0, 2);
        ja_opi(A, JA_SHR, 0, t, t, 14);         /* the field's number, without the two marks above it */
        ja_lea(A, JR_S1, o, t, 3, 0);           /* of an object that has its fields inside */
        ja_cmpm64(A, v, JR_S1, 0);
        ja_jcc(A, JCC_EQ, done);
    } else {
        ob_elems(l, JR_S1, o);
        ja_lea(A, JR_S1, JR_S1, k, 3, 0);
        ja_ld(A, JSZ_64, t, JR_S1, 0);
        ja_cmp(A, 1, v, t);
        ja_jcc(A, JCC_EQ, done);                /* no value is a hole */
        tag_of(l, JR_S0, t);
        ja_cmpi(A, 0, JR_S0, JJ_TAG_UNINIT);
        ja_jcc(A, JCC_EQ, slow);                /* the helper finds the hole again */
    }
    rc_cmp(l, o, 0);                    /* the fields of a nursery object hold no counts */
    ja_jcc(A, JCC_LT, store);
    if_free(l, v, v_ok);
    untag(l, t, v, NULL);
    /* the first uses of a nursery value in old objects have to be noted */
#if JJ_X64
    if (lay->one_head) {
        rc_step(l, t, 0);
        ja_jcc(A, JCC_S, note);
        ja_bind(A, noted);
    } else {
        rc_cmp(l, t, lay->rc_noted);
        ja_jcc(A, JCC_LT, note);
        ja_bind(A, noted);
        rc_step(l, t, 0);
    }
#else
    rc_room(l, t, slow);
    rc_add(l, t, 1);
#endif
    ja_bind(A, v_ok);
    ja_ld(A, JSZ_64, t, JR_S1, 0);
    if_free(l, t, store);
    untag(l, t, t, NULL);
    rc_cmp(l, t, 1);
    ja_jcc(A, JCC_BE, last);
    ja_bind(A, less);
#if JJ_X64
    rc_step(l, t, 1);
#else
    rc_add(l, t, -1);
#endif
    ja_bind(A, store);
    ja_st(A, JSZ_64, v, JR_S1, 0);
    ja_bind(A, done);
    shared_leave(h, 0);
    if (k >= 0) {
        ja_movi(A, JR_S1, 0);
        ja_cmpi(A, 0, JR_S1, 0);
    }
    ja_ret_link(A);
#if JJ_X64
    ja_bind(A, note);
    if (!saved)
        ja_st(A, JSZ_64, JR_S0, JR_SP, SHARED_WORD);
    ja_mov(A, JR_S0, t);
    ja_call_mem(A, JR_CTX, lay->off_ctx_keep + 8 * JSK_NOTE);
    if (!saved)
        ja_ld(A, JSZ_64, JR_S0, JR_SP, SHARED_WORD);
    ja_jcc(A, JCC_EQ, noted);
    if (lay->one_head)
        rc_step(l, t, 1);                       /* the helper counts it itself */
    ja_jmp(A, slow);
#endif
    /* the old value's last count: an object that waits already for being looked at goes on waiting */
    ja_bind(A, last);
    ja_testi(A, JSZ_16, JR_S1, 6, 0xffff);
    ja_jcc(A, JCC_NE, out);
    ob_if_parked(l, t, less);
    ja_bind(A, out);
    out = ja_label(A);
    if (saved)
        ja_ld(A, JSZ_64, JR_S0, JR_SP, SHARED_WORD);
    if (k >= 0)                                 /* it is known that there is no hole */
        ja_opi(A, JA_XOR, 0, JR_S0, JR_S0, (int32_t)JK_AUX(JK_LAST | JK_HOLE));
    else
        ja_opi(A, JA_OR, 0, JR_S0, JR_S0, (int32_t)JK_AUX(JK_LAST));
    ja_jmp(A, out);
    ja_bind(A, slow);
    if (saved)
        ja_ld(A, JSZ_64, JR_S0, JR_SP, SHARED_WORD);
    ja_bind(A, out);
    shared_leave(h, 1);
    shared_engine(h, k >= 0 ? JSK_STORE_ELEM : JSK_STORE_SLOT);
#if QJS_FIELD4 && JJ_X64
    if (k < 0) {
        ja_bind(A, narrow);
        shared_word_store(h, o, v);
    }
#endif
}

static void shared_grow(LShared *h, int a, int b, uint32_t how, uint32_t word)
{
    JAsm *A = &h->l->A;
    uint32_t slow = ja_label(A), done = ja_label(A);

    shared_enter(h);
    append_fast(h->l, a, b, h->t0, how, slow, done, JN_NONE, 0);
    shared_leave(h, 0);
    ja_movi(A, JR_S1, 1);
    ja_cmpi(A, 0, JR_S1, 0);
    ja_ret_link(A);
    ja_bind(A, slow);
    shared_leave(h, 1);
    ja_movi(A, JR_S0, word);
    shared_engine(h, JSK_GROW);
}

/* The character of the string `s` at `i`, which it has. */
static void shared_charcode(LShared *h, int s, int i)
{
    L *l = h->l;
    JAsm *A = &l->A;
    const JJLayout *lay = l->lay;
    uint32_t far = ja_label(A), near = ja_label(A), wide = ja_label(A);

    if (h->two)
        shared_enter(h);
    untag(l, JR_S0, s, NULL);
    ja_testi(A, JSZ_16, JR_S0, lay->off_str_kind, lay->str_other);
    ja_ld(A, JSZ_32, JR_S1, JR_S0, lay->off_str_len);       /* leaves the flags alone */
    ja_jcc(A, JCC_NE, far);
    ja_bind(A, near);
    ja_opi(A, JA_ADD, 1, JR_S0, JR_S0, lay->str_header);
    ja_cmpi(A, 0, JR_S1, 0);                    /* the top bit says how wide the characters are */
    ja_jcc(A, JCC_LT, wide);
    ja_ldx(A, JSZ_8, JR_S1, JR_S0, i);
    shared_leave(h, 0);
    ja_ret_link(A);
    ja_bind(A, wide);
    ja_ldx(A, JSZ_16, JR_S1, JR_S0, i);
    shared_leave(h, 0);
    ja_ret_link(A);
    ja_bind(A, far);
    /* its characters are somewhere else: as string_base, and how wide they are is kept in the meantime */
    if (!h->framed) {
        h->framed = 1;
        ja_opi(A, JA_SUB, 1, JR_SP, JR_SP, SHARED_FRAME);
        ja_st(A, JSZ_64, JR_S1, JR_SP, SHARED_WORD);
        string_base(l);
        ja_ld(A, JSZ_64, JR_S1, JR_SP, SHARED_WORD);
        ja_opi(A, JA_ADD, 1, JR_SP, JR_SP, SHARED_FRAME);
        h->framed = 0;
    } else {
        ja_st(A, JSZ_64, JR_S1, JR_SP, SHARED_WORD);
        string_base(l);
        ja_ld(A, JSZ_64, JR_S1, JR_SP, SHARED_WORD);
    }
    ja_jmp(A, near);
}

/* What stands around every call of a helper: the call's number and the frame are noted, and the result is compared with the mark of an exception. */
static void shared_call(L *l, int helper, int window)
{
    JAsm *A = &l->A;

    if (window) {
        ja_mov32(A, arg_regs[4], JR_S0);
        ja_opi(A, JA_SHR, 0, arg_regs[4], arg_regs[4], 24);
        ja_opi(A, JA_AND, 0, JR_S0, JR_S0, JSK_CALL_SITES - 1);
        ja_mov(A, arg_regs[3], JR_SP);
        if (JJ_X64)                             /* the arguments are above the return address */
            ja_opi(A, JA_ADD, 1, arg_regs[3], arg_regs[3], 8);
    }
    ja_st(A, JSZ_32, JR_S0, JR_FP, -16);
    ja_st(A, JSZ_64, JR_FP, JR_CTX, l->lay->off_ctx_jitfp);
    ja_mov(A, arg_regs[0], JR_CTX);
    ja_opi(A, JA_SUB, 1, JR_SP, JR_SP, JJ_X64 ? 8 : 16);
    if (!JJ_X64)
        ja_st(A, JSZ_64, 30, JR_SP, 0);
    ja_ld(A, JSZ_64, JR_S0, JR_CTX, l->lay->off_ctx_keep + 8 * JSK_HELPERS);
    ja_call_mem(A, JR_S0, 8 * helper);
    if (!JJ_X64)
        ja_ld(A, JSZ_64, 30, JR_SP, 0);
    ja_opi(A, JA_ADD, 1, JR_SP, JR_SP, JJ_X64 ? 8 : 16);
    ja_cmpm64(A, JR_RET, JR_CTX, l->lay->off_ctx_exc);
    ja_ret_link(A);
}

/* The next cell of a class of the nursery, whose table of classes is at `tab`: its address in `t`. */
static void shared_cell(L *l, uint32_t cls, int tab, int t, uint32_t slow)
{
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    int32_t at = (int32_t)(cls * lay->y_cls_size);

    ja_ld(A, JSZ_64, t, tab, at + (int32_t)lay->off_y_bump);
    ja_opi(A, JA_ADD, 1, JR_S1, t, (int32_t)lay->y_stride[cls]);
    ja_cmpm64(A, JR_S1, tab, at + (int32_t)lay->off_y_end);
    ja_jcc(A, JCC_A, slow);
    ja_st(A, JSZ_64, JR_S1, tab, at + (int32_t)lay->off_y_bump);
}

/* The two words every cell starts with. The register `no` has the number of its site, -1: it has none. */
static void shared_head(L *l, uint32_t cls, int tab, int t, uint64_t word, int no, int var)
{
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;

    if (var || cell_has_head(lay)) {
        ja_movi(A, JR_S1, lay->y_head[cls]);
        if (no >= 0)
            ja_op(A, JA_ADD, 1, JR_S1, JR_S1, no);
        ja_st(A, JSZ_64, JR_S1, t, 0);
    }
    cell_word(l, t, JR_S0, tab, (int32_t)((const char *)lay->y_epoch - (const char *)lay->y_cls), word, var);
}

/* The arguments a call passes in memory, from the routine it calls. */
#define SHARED_ARGS (JJ_X64 ? 8 : 0)

/* What jh_array_from, jh_new_filled and jh_new_cell do most often: the object is made in the nursery, which counts no references, from the arguments of
   the helper as they are. The first scratch register is kept for the call. */
static void shared_make(L *l, int kind, uint32_t num)
{
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    uint32_t slow = ja_label(A), cnt = 0, cls, cap, k;
    int tab = arg_regs[5], t = JR_RET, keep = arg_regs[3], s = arg_regs[4];
    int32_t body = 0, site = lay->y_cls != NULL ? (int32_t)((const char *)lay->y_site - (const char *)lay->y_cls) : 0;

    cls = kind == JSK_ARRAY ? 4 + num : kind == JSK_NEW ? plain_cls(num & 63) : JJ_CLS_CELL;
    if (lay->y_cls == NULL || lay->y_stride[cls] == 0)
        goto call;                              /* no nursery any more */
    ja_mov(A, keep, JR_S0);
    ja_ld(A, JSZ_64, tab, JR_CTX, lay->off_ctx_keep + 8 * JSK_YOUNG);
    if (kind == JSK_ARRAY) {
        cnt = num;
        body = 8 + lay->off_arr_body;
        shared_cell(l, cls, tab, t, slow);
        shared_head(l, cls, tab, t, lay->y_arr_word, -1, 0);
        ja_movi(A, JR_S1, 0);
        ja_st(A, JSZ_32, JR_S1, t, 8 + lay->off_arr_holes);
        ja_ld(A, JSZ_64, JR_S1, JR_CTX, lay->off_ctx_array_shape);
        cell_shape(l, t, JR_S1, cls, lay->y_arr_word);
        ja_opi(A, JA_ADD, 1, JR_S1, t, body + 8);
        ja_st(A, JSZ_64, JR_S1, t, 8 + lay->off_arr_values);
        ja_movi(A, JR_S1, (uint64_t)JJ_TAG_INT << 48 | cnt);
        ja_st(A, JSZ_64, JR_S1, t, body);
        ja_st(A, JSZ_32, JR_S1, t, 8 + lay->off_arr_size);
        ja_st(A, JSZ_32, JR_S1, t, 8 + lay->off_arr_count);
        body += 8;
    } else if (kind == JSK_NEW) {
        cap = num & 63;
        cnt = num >> 6;
        body = 8 + lay->off_fields;
        /* the shape's site says whether its objects are better made old */
        sh_ld(l, JSZ_16, s, arg_regs[1], l->lay->off_shape_ysite);
        ja_cmpi(A, 0, s, 0);
        ja_jcc(A, JCC_EQ, slow);
        ja_opi(A, JA_SHL, 1, s, s, __builtin_ctz(lay->y_site_size));
        ja_op(A, JA_ADD, 1, s, s, tab);
        ja_testi(A, JSZ_8, s, site + (int32_t)lay->off_y_pre, 0xff);
        ja_jcc(A, JCC_NE, slow);
        shared_cell(l, cls, tab, t, slow);
        ja_addm32(A, s, site + (int32_t)lay->off_y_made, 1);
        sh_ld(l, JSZ_16, s, arg_regs[1], l->lay->off_shape_ysite);
        shared_head(l, cls, tab, t, plain_word(lay, cap), s, 0);
        if (lay->one_head)
            cell_shape_site(l, t, arg_regs[1], cls, s);
        else
            cell_shape(l, t, arg_regs[1], cls, 0);
    } else {
        shared_cell(l, cls, tab, t, slow);
        shared_head(l, cls, tab, t, lay->y_var_word, -1, 1);
        ja_opi(A, JA_ADD, 1, JR_S1, t, 8 + lay->off_varref_value);
        ja_st(A, JSZ_64, JR_S1, t, 8 + lay->off_varref_pvalue);
        ja_st(A, JSZ_64, arg_regs[1], t, 8 + lay->off_varref_value);
    }
    for (k = 0; k < cnt; k++) {
        ja_ld(A, JSZ_64, JR_S1, JR_SP, SHARED_ARGS + 8 * (int32_t)k);
        ja_st(A, JSZ_64, JR_S1, t, body + 8 * (int32_t)k);
    }
    ja_opi(A, JA_ADD, 1, t, t, 8);
    ja_cmpi(A, 1, t, 0);                        /* no exception */
    ja_ret_link(A);
    ja_bind(A, slow);
    ja_mov(A, JR_S0, keep);
call:
    shared_call(l, kind == JSK_ARRAY ? JH_ARRAY_FROM : kind == JSK_NEW ? JH_NEW_FILLED : JH_NEW_CELL, kind != JSK_CELL);
}

/* A call of any function: one with code that is not given too few arguments is entered from here, and returns to the caller. Otherwise the helper. */
static void shared_direct(L *l, int helper, int object)
{
    const JJLayout *lay = l->lay;
    JAsm *A = &l->A;
    uint32_t slow = ja_label(A);
    int keep = arg_regs[3], t = arg_regs[4];

    ja_mov(A, keep, JR_S0);
    if (!object) {
        ja_mov(A, JR_S1, arg_regs[1]);
        ja_opi(A, JA_SHR, 1, JR_S1, JR_S1, 48);
        ja_cmpi(A, 0, JR_S1, JJ_TAG_OBJECT);
        ja_jcc(A, JCC_NE, slow);
    }
    ob_class(l, JR_S1, arg_regs[1]);
    ja_cmpi(A, 0, JR_S1, lay->cls_bytecode_fn);
    ja_jcc(A, JCC_NE, slow);
    ja_ld(A, JSZ_64, t, arg_regs[1], lay->off_fn_bc);
    ja_ld(A, JSZ_64, JR_S1, t, lay->off_bc_jitany);
    ja_cmpi(A, 1, JR_S1, 0);
    ja_jcc(A, JCC_EQ, slow);
    ja_mov32(A, JR_S0, keep);
    ja_opi(A, JA_SHR, 0, JR_S0, JR_S0, 24);
    ja_ld(A, JSZ_16, JR_S1, t, lay->off_bc_nargs);
    ja_cmp(A, 0, JR_S1, JR_S0);
    ja_jcc(A, JCC_A, slow);
    ja_ld(A, JSZ_64, JR_S1, t, lay->off_bc_realm);
    ja_cmp(A, 1, JR_S1, JR_CTX);
    ja_jcc(A, JCC_NE, slow);
    ja_opi(A, JA_AND, 0, JR_S0, keep, JSK_CALL_SITES - 1);
    ja_st(A, JSZ_32, JR_S0, JR_FP, -16);
    ja_st(A, JSZ_64, JR_FP, JR_CTX, lay->off_ctx_jitfp);
    ja_mov(A, arg_regs[0], arg_regs[1]);
    ja_mov(A, arg_regs[1], arg_regs[2]);
    ja_jmp_mem(A, t, lay->off_bc_jitany);
    ja_bind(A, slow);
    ja_mov(A, JR_S0, keep);
    shared_call(l, helper, 1);
}

static void shared_native(L *l, int kind, int argc, uint32_t room)
{
    JAsm *A = &l->A;
    uint32_t end = ja_label(A);
    int32_t frame = JJ_X64 ? 8 : 16;

    ja_st(A, JSZ_32, JR_S0, JR_FP, -16);
    ja_st(A, JSZ_64, JR_FP, JR_CTX, l->lay->off_ctx_jitfp);
    ja_opi(A, JA_SUB, 1, JR_SP, JR_SP, frame);
    if (!JJ_X64)
        ja_st(A, JSZ_64, 30, JR_SP, 0);
    native_body(l, kind, argc, room, -1, frame + SHARED_ARGS);
    ja_cmpm64(A, JR_RET, JR_CTX, l->lay->off_ctx_exc);
    ja_jcc(A, JCC_EQ, end);
    native_result(l, end);
    ja_ld(A, JSZ_64, JR_S0, JR_CTX, l->lay->off_ctx_keep + 8 * JSK_HELPERS);
    ja_call_mem(A, JR_S0, 8 * JH_ADOPT);
    ja_bind(A, end);
    if (!JJ_X64)
        ja_ld(A, JSZ_64, 30, JR_SP, 0);
    ja_opi(A, JA_ADD, 1, JR_SP, JR_SP, frame);
    ja_cmpm64(A, JR_RET, JR_CTX, l->lay->off_ctx_exc);
    ja_ret_link(A);
}

static void shared_truthy(LShared *h, int v, uint32_t word)
{
    L *l = h->l;
    JAsm *A = &l->A;
    uint32_t yes = ja_label(A), str = ja_label(A), slow = ja_label(A);

    tag_of(l, JR_S0, v);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
#if QJS_FIELD4
    {
        /* it may be the word of a property */
        const uint32_t none = ja_label(A);

        ja_jcc(A, JCC_NE, none);
        ja_tsti(A, v, 7);
        ja_jcc(A, JCC_EQ, yes);
        ja_tsti(A, v, 1);
        ja_jcc(A, JCC_EQ, slow);
        ja_cmpi(A, 0, v, 1);
        ja_setcc(A, JCC_NE, JR_S1);
        ja_ret_link(A);
        ja_bind(A, none);
    }
#else
    ja_jcc(A, JCC_EQ, yes);
#endif
    ja_cmpi(A, 0, JR_S0, JJ_TAG_STRING);
    ja_jcc(A, JCC_EQ, str);
    /* int, bool, null, undefined: the low half decides */
    ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, JJ_TAG_INT);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_UNDEFINED - JJ_TAG_INT);
    ja_jcc(A, JCC_A, slow);
    ja_cmpi(A, 0, v, 0);
    ja_setcc(A, JCC_NE, JR_S1);
    ja_ret_link(A);
    ja_bind(A, str);
    untag(l, JR_S0, v, NULL);
    ja_ld(A, JSZ_32, JR_S0, JR_S0, l->lay->off_str_len);
    ja_tsti(A, JR_S0, 0x7fffffff);
    ja_setcc(A, JCC_NE, JR_S1);
    ja_ret_link(A);
    ja_bind(A, yes);
    ja_movi(A, JR_S1, 1);
    ja_cmpi(A, 0, JR_S1, 0);
    ja_ret_link(A);
    ja_bind(A, slow);
    ja_movi(A, JR_S0, word);
    shared_engine(h, JSK_TRUTHY);
}

/* What equals nothing but itself: an object, a symbol, true, false, null, undefined. The tag is in the first scratch register. */
static void only_itself(L *l, uint32_t ne)
{
    JAsm *A = &l->A;
    uint32_t no = ja_label(A);

    ja_cmpi(A, 0, JR_S0, JJ_TAG_OBJECT);
    ja_jcc(A, JCC_EQ, ne);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_SYMBOL);
    ja_jcc(A, JCC_EQ, ne);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_BOOL);
    ja_jcc(A, JCC_B, no);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_UNDEFINED);
    ja_jcc(A, JCC_BE, ne);
    ja_bind(A, no);
}

/* The operands are in the two scratch registers. */
static void shared_seq(LShared *h, int neg, uint32_t fp)
{
    L *l = h->l;
    JAsm *A = &l->A;
    uint32_t eq = ja_label(A), ne = ja_label(A), slow = ja_label(A), other = ja_label(A);
    int t = JR_S1, a = h->t0, b = h->t1;

    h->two = 1;
    shared_enter(h);
    ja_mov(A, a, JR_S0);
    tag_of(l, JR_S0, a);
    ja_cmp(A, 1, a, b);
    ja_jcc(A, JCC_NE, other);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_DOUBLE);
    ja_jcc(A, JCC_AE, slow);                    /* the same double, or the same NaN */
    ja_jmp(A, eq);
    ja_bind(A, other);
    only_itself(l, ne);
    tag_of(l, JR_S0, b);
    only_itself(l, ne);
    other = ja_label(A);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_INT);
    ja_jcc(A, JCC_NE, other);
    tag_of(l, JR_S0, a);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_INT);
    ja_jcc(A, JCC_EQ, ne);
    ja_jmp(A, slow);
    ja_bind(A, other);
    /* two strings: with other lengths they differ, and so do two names, of which there is one for each text */
    ja_cmpi(A, 0, JR_S0, JJ_TAG_STRING);
    ja_jcc(A, JCC_NE, slow);
    tag_of(l, JR_S0, a);
    ja_cmpi(A, 0, JR_S0, JJ_TAG_STRING);
    ja_jcc(A, JCC_NE, slow);
    untag(l, JR_S0, a, NULL);
    ja_ld(A, JSZ_64, JR_S0, JR_S0, l->lay->off_str_len);
    untag(l, t, b, NULL);
    ja_ld(A, JSZ_64, t, t, l->lay->off_str_len);
    ja_op(A, JA_XOR, 1, JR_S0, JR_S0, t);
    ja_tsti(A, JR_S0, 0x7fffffff);              /* without the bit that says the characters are wide */
    ja_jcc(A, JCC_NE, ne);
    /* the two highest bits say whether it is the name of a property: 1 in both */
    ja_opi(A, JA_SHR, 1, JR_S0, JR_S0, 62);
    ja_cmpi(A, 0, JR_S0, 0);
    ja_jcc(A, JCC_NE, slow);
    ja_opi(A, JA_SHR, 1, t, t, 62);
    ja_cmpi(A, 0, t, 1);
    ja_jcc(A, JCC_EQ, ne);
    ja_bind(A, slow);
    ja_movi(A, JR_S0, fp | JK_AUX(neg) | JK_ARG(0, rank_of(ALL_GPR, a)) | JK_ARG(1, rank_of(ALL_GPR, b)));
    if (!JJ_X64)
        ja_st(A, JSZ_64, 30, JR_SP, SHARED_LINK);
    ja_call_mem(A, JR_CTX, l->lay->off_ctx_keep + 8 * JSK_SEQ);
    if (!JJ_X64)
        ja_ld(A, JSZ_64, 30, JR_SP, SHARED_LINK);
    shared_leave(h, 0);
    ja_cmpi(A, 0, JR_S1, 0);
    ja_ret_link(A);
    ja_bind(A, eq);
    shared_leave(h, 0);
    ja_movi(A, JR_S1, !neg);
    ja_cmpi(A, 0, JR_S1, 0);
    ja_ret_link(A);
    ja_bind(A, ne);
    shared_leave(h, 0);
    ja_movi(A, JR_S1, neg);
    ja_cmpi(A, 0, JR_S1, 0);
    ja_ret_link(A);
}

/* The routine for a key. NULL when there is no memory. */
const uint8_t *jj_shared(JJArena *a, const JJLayout *lay, uint32_t key, uint32_t *plen)
{
    L *l = jj_alloc(a, sizeof(*l));
    LShared h;
    int r[3], k, i, kind = (int)(key >> 24), num = JSK_NUM(key), n = kind == JSK_SEQ || (kind >= JSK_CALL && kind != JSK_CHARCODE) ? 0 : kind == JSK_TRUTHY ? 1 : kind == JSK_STORE_ELEM ? 3 : 2;
    uint32_t word = (key & 0xfff) | (key >> 14 & 1 ? JK_FP : 0) | JK_AUX(num), set = ALL_GPR;

    if (l == NULL || (l->g = jj_alloc(a, sizeof(*l->g))) == NULL || (l->A.buf = jj_alloc_raw(a, l->A.cap = 2048)) == NULL)
        return NULL;
    l->g->a = a;
    l->lay = l->g->lay = lay;
    l->A.a = a;
    l->A.link = l->A.far = 1;
    memset(&h, 0, sizeof(h));
    h.l = l;
    for (k = 0; k < n; k++) {
        uint32_t rank = key >> 4 * k & 15;

        r[k] = JR_S1;
        if (rank == JK_S1) {
            h.two = 1;
            continue;
        }
        for (i = 0; i < 32; i++)
            if ((uint32_t)ALL_GPR >> i & 1 && rank_of(ALL_GPR, i) == rank)
                r[k] = i;
        set &= ~(1u << r[k]);
    }
    h.t0 = __builtin_ctz(set);
    h.t1 = __builtin_ctz(set & (set - 1));
    if (kind != JSK_TRUTHY)
        for (k = 0; k < n; k++)
            if (r[k] == JR_S1)
                r[k] = h.t1;
    switch (kind) {
    case JSK_STORE_SLOT: shared_store(&h, r[0], r[1], -1, 0); break;
    case JSK_STORE_ELEM: shared_store(&h, r[0], r[2], r[1], word); break;
    case JSK_GROW: shared_grow(&h, r[0], r[1], (uint32_t)num, word); break;
    case JSK_CHARCODE: shared_charcode(&h, r[0], r[1]); break;
    case JSK_TRUTHY:
        h.two = 0;
        shared_truthy(&h, r[0], word);
        break;
    case JSK_SEQ:
        shared_seq(&h, num, word & JK_FP);
        break;
    case JSK_CALL: shared_call(l, (int)(key & 0xff), num); break;
    case JSK_ARRAY: case JSK_NEW: case JSK_CELL: shared_make(l, kind, key & 0xfff); break;
    case JSK_NATIVE: shared_native(l, (int)(key & 15), (int)(key >> 4 & 15), key >> 8 & 15); break;
    case JSK_DIRECT: shared_direct(l, (int)(key & 0xff), num); break;
    default: return NULL;
    }
    if (l->A.failed || !ja_fixup(&l->A) || a->oom || l->A.lrel.n != 0)
        return NULL;
    *plen = l->A.len;
    return l->A.buf;
}
#endif /* QJS_JIT */

