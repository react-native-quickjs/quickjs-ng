/*
 * WebAssembly: from the body of a function to the graph.
 *
 * One walk decodes, validates and builds. `gen` says whether anything is built at all; `live` whether control gets here: code behind an
 * unconditional branch is validated and builds nothing. Validation looks at types only, never at the graph.
 *
 * Values are SSA. The operand stack and the locals hold node numbers. A branch copies the locals for its target, and the end of a block makes a
 * PHI for each local that differs. The header of a loop has one for every local, as nobody knows yet which ones the loop assigns; those that
 * join nothing are taken out later (quickjs-wasm-opt.c). In a large function (`plain`) the locals live in the frame instead.
 *
 * What traps is a node of its own, in the order of the module, so all effects before the trap have happened and none behind it.
 *
 * A function that catches exceptions is `plain`, and more: whatever waits on the operand stack around a block is in the frame too (`homes`). An
 * exception comes from a call in the block; the graph has the way to the handler at the start of the block instead (JWC_TRY). So no value may live
 * from before that until then.
 *
 * An engine without the compiler has only the validation: there nothing is ever live, and all that builds falls away.
 */
#include <stdlib.h>
#include "quickjs-wasm-int.h"

#if QJS_WASM

#if QJS_WASM_INTERPRET
#define GEN(w) 0
#define LIVE(w) 0
#else
#define GEN(w) ((w)->gen)
#define LIVE(w) ((w)->live)
#endif

enum { CT_BLOCK, CT_LOOP, CT_IF, CT_ELSE, CT_FUNC, CT_TABLE /* try_table */, CT_TRY, CT_CATCH, CT_CATCH_ALL };

typedef struct Edge { uint32_t block, next; uint32_t *env, *vals; } Edge;      /* a jump to a label, with what it brings */

typedef struct Ctl {
    uint8_t op, unreach, live;      /* live: control got to its start */
    uint32_t np, nr;
    const JWVal *tp, *tr;           /* types of its parameters and results */
    uint32_t height, nenv;          /* the operand stack and the locals around it, */
    uint32_t nset;                  /* and how many locals had been set that need it */
    uint32_t edges, nedges;         /* number of the last one plus one */
    uint32_t loop, header, phis;    /* of a loop: its number plus one, its first block and that block's first PHI */
    uint32_t other;                 /* of an `if`: the block for `else`, and the state it starts with */
    uint32_t *env0, *par;
    uint32_t unit;                  /* of a block that catches: the place of what it has in the frame */
    uint32_t pad;                   /* the number of its JWC_TRY, as long as what is thrown now goes there */
    JWRd clauses;                   /* of a try_table */
    uint32_t mark, tb;              /* for a br_table: the block that goes there */
} Ctl;

typedef struct Check { uint32_t addr, end, node, block, barrier, prev; } Check;    /* prev: an earlier one of the same slot, plus one */

#define HASH 4096
#define CHASH 512

typedef struct W {
    int traps;                      /* JWM_TRAPS when the access `address` was asked for last may be outside the memory */
    JWComp *c;
    const JWModule *m;
    uint32_t mem;                   /* the memory the last instruction with one names */
    JGraph *g;
    JJArena *a;
    JWRd r;
    int gen, live, plain, direct;
    int err;                        /* JWB_* */
    uint32_t cur;
    uint32_t loop, depth;
    uint32_t func;                  /* being read; the one compiled is in[0] */
    uint32_t in[JW_INL_DEPTH + 1], ninl, inlined;
    /* locals: of the function being read from `loc0` on */
    JWVal *ltype;
    uint8_t *unset;                 /* per local: it has no value yet, and there is no null for it. Or NULL */
    JJ_VEC(uint32_t) set;           /* those that were set, in the blocks around this place */
    uint32_t nloc, loc0;
    uint32_t *env, nenv, envcap;
    uint8_t *envt;                  /* the bytes of their types */
    uint32_t copies;
    JJ_VEC(JWVal) st;               /* operand stack: types, nodes */
    JJ_VEC(uint32_t) sv;
    JJ_VEC(Ctl) ctl;
    uint32_t ctl0;                  /* the outermost one of the function being read */
    JJ_VEC(Edge) edges;
    uint32_t *tab;                  /* equal nodes, chained by JNode.snap */
    JJ_VEC(Check) checks;
    uint32_t ctab[CHASH];
    int checked;                    /* the access must not be what traps */
    uint32_t barrier;               /* counts what must not change places with a memory check */
    uint32_t entry;                 /* the node behind which values for the whole function go */
    uint32_t base, baseblk;         /* start of the memory, and where it was loaded for a plain function */
    uint32_t marks;
    uint8_t pairs;                  /* locals in the frame have two slots each, as one of them is a vector */
    uint8_t tail;                   /* the next call returns for this function */
    uint32_t pairtab, pairbase;     /* the table, plus one, whose pairs have been looked up at the start, and where they are */
    uint8_t catches;                /* the function catches exceptions */
    uint32_t tries;                 /* only blocks with a number below this get what is thrown */
    uint32_t units, unit, extra;    /* how many of its blocks are around this place, the most there were, and where the frame has them */
    uint32_t place, placeat, placeup;   /* of notes: place_here; the byte it is at, and the place of the call around the function being read */
    int calls, leaves;              /* makes calls of wasm functions; and some that change the instance register */
} W;

/* noinline here and in the files this one includes: called from many places, but not for every instruction, so the call costs nothing and copies would be large */
static __attribute__((noinline)) void bad(W *w, const char *err) { jw_fail(&w->r, err); }
static void give_up(W *w, int why)
{
    if (w->err == JWB_OK)
        w->err = why;
    w->live = w->gen = 0;
    if (why != JWB_INVALID)
        w->r.p = w->r.end;
}
static int stopped(W *w) { return w->r.err != NULL || w->err != JWB_OK; }

static void *mem(W *w, size_t n)
{
    void *p = jj_alloc(w->a, n);

    if (p == NULL)
        give_up(w, JWB_MEMORY);
    return p;
}
#define push(w, vec, ...) (jj_push((w)->a, vec, __VA_ARGS__) ? 1 : (give_up(w, JWB_MEMORY), 0))

/* ---- nodes ---- */

static int rep_of(int t)
{
    switch (t) {
    case JWT_I32: return R_I32;
    case JWT_F32: return R_F32;
    case JWT_F64: return R_F64;
    case JWT_V128: return R_VEC;
    default: return R_PTR;
    }
}
static int kind_of(int t)
{
    switch (t) {
    case JWT_I32: return JWM_32;
    case JWT_F32: return JWM_F32;
    case JWT_F64: return JWM_F64;
    case JWT_V128: return JWM_V128;
    default: return JWM_64;
    }
}
static JNode *at(W *w, uint32_t n) { return jj_at(w->g, n); }

/* The place of the instruction being read, plus one. */
static uint32_t place_here(W *w)
{
    JWPlace p = { w->placeat, w->placeup };

    if (w->place == 0 && w->placeat != 0 && push(w, &w->g->places, p))
        w->place = w->g->places.n;
    return w->place;
}
/* The node made last belongs to it. */
static __attribute__((noinline)) void note(W *w)
{
    while (w->g->placeof.n + 1 < w->g->n.n)
        if (!push(w, &w->g->placeof, 0))
            return;
    (void)push(w, &w->g->placeof, place_here(w));
}

static uint32_t make(W *w, int op, int rep, uint32_t a, uint32_t b, uint32_t c, uint32_t aux, int type)
{
    JNode n;

    if (!GEN(w))
        return JN_NONE;
    if (w->g->n.n >= w->g->max_nodes) {
        give_up(w, JWB_LARGE);
        return JN_NONE;
    }
    n.op = (uint16_t)op;
    n.rep = (uint8_t)rep;
    n.flags = 0;
    n.type = (uint16_t)type;
    n.block = (uint16_t)w->cur;
    n.in[0] = a;
    n.in[1] = b;
    n.in[2] = c;
    n.aux = aux;
    n.next = n.snap = JN_NONE;
    if (!push(w, &w->g->n, n))
        return JN_NONE;
    if (unlikely(w->g->notes))
        note(w);
    return w->g->n.n - 1;
}

static uint32_t emit(W *w, int op, int rep, uint32_t a, uint32_t b, uint32_t c, uint32_t aux, int type)
{
    JBlock *k;
    uint32_t n;

    if (!LIVE(w) || (n = make(w, op, rep, a, b, c, aux, type)) == JN_NONE)
        return JN_NONE;
    k = &w->g->b.v[w->cur];
    if (k->last == JN_NONE)
        k->first = n;
    else
        at(w, k->last)->next = n;
    k->last = n;
    return n;
}

static uint32_t hash(uint32_t op, uint32_t a, uint32_t b, uint32_t c, uint32_t aux)
{
    uint32_t h = op * 0x9e3779b1u;

    h = (h ^ a) * 0x85ebca6bu;
    h = (h ^ (h >> 15) ^ b) * 0xc2b2ae35u;
    h = (h ^ (h >> 13) ^ c) * 0x9e3779b1u;
    h = (h ^ (h >> 16) ^ aux) * 0x85ebca6bu;
    return (h ^ (h >> 14)) % HASH;
}

/* Is what block `b` computed there in the current one? No is always a safe answer. */
static int reaches(W *w, uint32_t b)
{
    uint32_t x = w->cur;
    int k;

    if (w->plain)
        return b == x;
    for (k = 0; k < 48 && x != JN_NONE && x >= b; k++) {
        if (x == b)
            return 1;
        x = w->g->b.v[x].idom;
    }
    return 0;
}

/* A node whose value only follows from its operands: the one there is, or a new one. */
static uint32_t pure(W *w, int op, int rep, uint32_t a, uint32_t b, uint32_t c, uint32_t aux, int type)
{
    uint32_t h, i, k;

    if (!LIVE(w))
        return JN_NONE;
    h = hash((uint32_t)op, a, b, c, aux);
    for (i = w->tab[h], k = 0; i != JN_NONE && k < 16; i = at(w, i)->snap, k++) {
        JNode *n = at(w, i);

        if (n->op == op && n->rep == rep && n->in[0] == a && n->in[1] == b && n->in[2] == c && n->aux == aux && n->type == type &&
            reaches(w, n->block))
            return i;
    }
    i = emit(w, op, rep, a, b, c, aux, type);
    if (i != JN_NONE) {
        at(w, i)->snap = w->tab[h];
        w->tab[h] = i;
    }
    return i;
}

/* Constants are in no block: they make no code, and are good everywhere. */
static uint32_t c32(W *w, uint32_t v)
{
    uint32_t h, i;

    if (!GEN(w))
        return JN_NONE;
    h = hash(J_CONST_I32, v, 0, 0, 0);
    for (i = w->tab[h]; i != JN_NONE; i = at(w, i)->snap)
        if (at(w, i)->op == J_CONST_I32 && at(w, i)->aux == v)
            return i;
    i = make(w, J_CONST_I32, R_I32, JN_NONE, JN_NONE, JN_NONE, v, 0);
    if (i != JN_NONE) {
        at(w, i)->snap = w->tab[h];
        w->tab[h] = i;
    }
    return i;
}

static uint32_t cwide(W *w, int op, int rep, uint64_t v)
{
    uint32_t h, i;

    if (!GEN(w))
        return JN_NONE;
    h = hash((uint32_t)op, (uint32_t)v, (uint32_t)(v >> 32), (uint32_t)rep, 0);
    for (i = w->tab[h]; i != JN_NONE; i = at(w, i)->snap)
        if (at(w, i)->op == op && at(w, i)->rep == rep && w->g->consts.v[at(w, i)->aux] == v)
            return i;
    if (!push(w, &w->g->consts, v))
        return JN_NONE;
    i = make(w, op, rep, JN_NONE, JN_NONE, JN_NONE, w->g->consts.n - 1, 0);
    if (i != JN_NONE) {
        at(w, i)->snap = w->tab[h];
        w->tab[h] = i;
    }
    return i;
}
static uint32_t c64(W *w, uint64_t v) { return cwide(w, J_CONST, R_PTR, v); }

static int is32(W *w, uint32_t n, uint32_t *v)
{
    if (n == JN_NONE || at(w, n)->op != J_CONST_I32)
        return 0;
    *v = at(w, n)->aux;
    return 1;
}
static int is64(W *w, uint32_t n, uint64_t *v)
{
    if (n == JN_NONE || at(w, n)->op != J_CONST)
        return 0;
    *v = w->g->consts.v[at(w, n)->aux];
    return 1;
}
/* A constant vector is a node in a block: it has a register, as making it again takes several instructions. */
static uint32_t vconst(W *w, uint64_t lo, uint64_t hi)
{
    uint32_t h, i, k;

    if (!LIVE(w))
        return JN_NONE;
    h = hash(J_WVC, (uint32_t)lo, (uint32_t)(lo >> 32), (uint32_t)hi, (uint32_t)(hi >> 32));
    for (i = w->tab[h], k = 0; i != JN_NONE && k < 16; i = at(w, i)->snap, k++)
        if (at(w, i)->op == J_WVC && w->g->consts.v[at(w, i)->aux] == lo && w->g->consts.v[at(w, i)->aux + 1] == hi && reaches(w, at(w, i)->block))
            return i;
    if (!push(w, &w->g->consts, lo) || !push(w, &w->g->consts, hi))
        return JN_NONE;
    i = emit(w, J_WVC, R_VEC, JN_NONE, JN_NONE, JN_NONE, w->g->consts.n - 2, 0);
    if (i != JN_NONE) {
        at(w, i)->snap = w->tab[h];
        w->tab[h] = i;
    }
    return i;
}
static uint32_t zero_of(W *w, JWVal t)
{
    switch (jw_top(t)) {
    case JWT_I32: return c32(w, 0);
    case JWT_F32: return cwide(w, J_CONST_F64, R_F32, 0);
    case JWT_F64: return cwide(w, J_CONST_F64, R_F64, 0);
    case JWT_EXTERNREF: return c64(w, JJ_NULL);
    case JWT_V128: return vconst(w, 0, 0);
    default: return c64(w, 0);
    }
}

/* ---- blocks ---- */

static uint32_t new_block(W *w, uint32_t idom)
{
    JBlock b;

    if (!GEN(w))
        return JN_NONE;
    if (w->g->b.n >= JW_MAX_BLOCKS) {
        give_up(w, JWB_LARGE);
        return JN_NONE;
    }
    memset(&b, 0, sizeof(b));
    b.first = b.last = b.succ[0] = b.succ[1] = b.pred[0] = b.pred[1] = JN_NONE;
    b.idom = idom;
    b.loop = (uint16_t)w->loop;
    b.depth = (uint16_t)w->depth;
    b.sealed = 1;
    if (!push(w, &w->g->b, b))
        return JN_NONE;
    return w->g->b.n - 1;
}

static void enter_block(W *w, uint32_t b)
{
    if (b == JN_NONE)
        return;
    w->cur = b;
    push(w, &w->g->order, b);
}

static uint32_t common_dom(W *w, uint32_t a, uint32_t b)
{
    while (a != b) {
        if (a > b)
            a = w->g->b.v[a].idom;
        else
            b = w->g->b.v[b].idom;
    }
    return a;
}

/* Copy what the locals are; there may be none, and no memory for them then. */
static void copy_env(uint32_t *to, const uint32_t *from, uint32_t n)
{
    if (n != 0)
        memcpy(to, from, n * sizeof(*to));
}

/*
 * In the frame of a function that catches, behind the locals: by turns eight slots for a block that catches, by how many are around it, and the
 * homes of four values of the operand stack, by where they are there. A value goes home before the first block that opens above it. That is ahead
 * of all code that could find it there.
 */
#define HOME        0xfffffffeu     /* instead of the node */
#define UNIT(u)     (8 * (u))
enum { U_EXN = 6 };
static uint32_t frame_get(W *w, uint32_t slot, int t) { return emit(w, J_WLGET, rep_of(t), JN_NONE, JN_NONE, JN_NONE, w->extra + slot, kind_of(t)); }
static void frame_set(W *w, uint32_t slot, int t, uint32_t v) { emit(w, J_WLSET, R_NONE, v, JN_NONE, JN_NONE, w->extra + slot, kind_of(t)); }
static void need_unit(W *w, uint32_t u) { w->unit = u >= w->unit ? u + 1 : w->unit; }
static uint32_t home_of(uint32_t i) { return UNIT(2 * (i / 4) + 1) + 2 * (i % 4); }

/* Entry `i` of the operand stack. */
static uint32_t value_at(W *w, uint32_t i)
{
    uint32_t v = w->sv.v[i];

    return v != HOME ? v : frame_get(w, home_of(i), w->st.v[i]);
}
static void go_home(W *w)
{
    uint32_t i;

    if (!w->catches || !LIVE(w))
        return;
    for (i = w->st.n; i-- > 0 && w->sv.v[i] != HOME;) {
        if (w->sv.v[i] == JN_NONE || jj_is_const(at(w, w->sv.v[i])))
            continue;
        need_unit(w, 2 * (i / 4) + 1);
        frame_set(w, home_of(i), w->st.v[i], w->sv.v[i]);
        w->sv.v[i] = HOME;
    }
}

/* The current block jumps to the label of `c`, with the values on top of the stack. The target is filled in when it is made. */
static void edge_to(W *w, Ctl *c)
{
    uint32_t n = c->op == CT_LOOP ? c->np : c->nr, i;
    Edge e;

    if (!LIVE(w))
        return;
    e.block = w->cur;
    e.next = c->edges;
    e.env = mem(w, (c->nenv + 1) * sizeof(uint32_t));
    e.vals = mem(w, (n + 1) * sizeof(uint32_t));
    if (e.env == NULL || e.vals == NULL)
        return;
    copy_env(e.env, w->env, c->nenv);
    for (i = 0; i < n; i++)
        e.vals[i] = value_at(w, w->sv.n - n + i);       /* maybe a load: ahead of the jump */
    emit(w, J_JUMP, R_NONE, JN_NONE, JN_NONE, JN_NONE, 0, 0);
    if (!push(w, &w->edges, e))
        return;
    c->edges = w->edges.n;
    c->nedges++;
    w->copies += c->nenv;
    if (w->copies > JW_MAX_COPIES && !w->plain)
        give_up(w, JWB_AGAIN);
}

/* A PHI in the current block, whose inputs are in the pool from `first` on. */
static uint32_t phi(W *w, int rep, uint32_t first, uint32_t n) { return emit(w, J_PHI, rep, first, n, JN_NONE, 0, 0); }

/* What label `c` joins: the value every edge brings, or a PHI. `env`: local `i`, else operand `i`. */
static uint32_t join(W *w, Ctl *c, int env, uint32_t i, int rep)
{
    uint32_t e, v = JN_NONE, first, k;
    int same = 1;

    for (e = c->edges; e != 0; e = w->edges.v[e - 1].next) {
        uint32_t x = env ? w->edges.v[e - 1].env[i] : w->edges.v[e - 1].vals[i];

        if (v == JN_NONE)
            v = x;
        else if (v != x)
            same = 0;
    }
    if (same)
        return v;
    first = w->g->pool.n;
    for (e = c->edges, k = 0; e != 0; e = w->edges.v[e - 1].next, k++)
        if (!push(w, &w->g->pool, env ? w->edges.v[e - 1].env[i] : w->edges.v[e - 1].vals[i]))
            return JN_NONE;
    return phi(w, rep, first, k);
}

/* ---- the operand stack ---- */

static Ctl *top(W *w) { return &w->ctl.v[w->ctl.n - 1]; }

static void put(W *w, JWVal t, uint32_t n)
{
    if (push(w, &w->st, t))
        push(w, &w->sv, n);
}

/* Take a value of type `t`; JWT_ANY takes any. `got` gets the type it has, which is JWT_ANY in code that is not reached. */
static uint32_t take(W *w, JWVal t, JWVal *got)
{
    Ctl *c = top(w);
    JWVal have;

    if (got != NULL)
        *got = t;
    if (stopped(w))
        return JN_NONE;
    if (w->st.n == c->height) {
        if (!c->unreach)
            bad(w, "type mismatch: not enough values on the stack");
        return JN_NONE;
    }
    have = w->st.v[w->st.n - 1];
    if (t != JWT_ANY && !jw_sub(w->m, have, t)) {
        bad(w, "type mismatch");
        return JN_NONE;
    }
    if (got != NULL && have != JWT_ANY)
        *got = have;
    have = value_at(w, w->sv.n - 1);
    w->st.n--;
    w->sv.n--;
    return have;
}
static uint32_t pop(W *w, JWVal t) { return take(w, t, NULL); }

static void dead(W *w)
{
    Ctl *c = top(w);

    if (stopped(w))
        return;
    c->unreach = 1;
    w->st.n = w->sv.n = c->height;
    w->live = 0;
}

/* The values label `c` wants are on top of the stack, and stay there. */
static void check_label(W *w, Ctl *c)
{
    uint32_t n = c->op == CT_LOOP ? c->np : c->nr, i;
    const JWVal *t = c->op == CT_LOOP ? c->tp : c->tr;
    uint32_t have = w->st.n - top(w)->height, base;

    if (stopped(w))
        return;
    if (have < n && !top(w)->unreach) {
        bad(w, "type mismatch: not enough values on the stack");
        return;
    }
    for (i = 0; i < n && i < have; i++)
        if (!jw_sub(w->m, w->st.v[w->st.n - 1 - i], t[n - 1 - i])) {
            bad(w, "type mismatch in the values of a branch");
            return;
        }
    if (have >= n)
        return;
    /* code that is not reached: put what is missing below what is there */
    base = top(w)->height;
    for (i = have; i < n; i++)
        put(w, JWT_ANY, JN_NONE);
    if (stopped(w))
        return;
    memmove(&w->st.v[base + n - have], &w->st.v[base], have * sizeof(JWVal));
    memmove(&w->sv.v[base + n - have], &w->sv.v[base], have * sizeof(uint32_t));
    for (i = 0; i < n - have; i++) {
        w->st.v[base + i] = JWT_ANY;
        w->sv.v[base + i] = JN_NONE;
    }
}

/* ---- integer arithmetic ---- */

static uint32_t bin64(W *w, int op, uint32_t a, uint32_t b)
{
    uint64_t x, y;
    uint32_t t;

    if (!LIVE(w))
        return JN_NONE;
    if (is64(w, a, &x) && is64(w, b, &y)) {
        switch (op) {
        case JA_ADD: return c64(w, x + y);
        case JA_SUB: return c64(w, x - y);
        case JA_MUL: return c64(w, x * y);
        case JA_AND: return c64(w, x & y);
        case JA_OR: return c64(w, x | y);
        case JA_XOR: return c64(w, x ^ y);
        case JA_SHL: return c64(w, x << (y & 63));
        case JA_SHR: return c64(w, x >> (y & 63));
        case JA_SAR: return c64(w, (uint64_t)((int64_t)x >> (y & 63)));
        default: break;
        }
    }
    if (is64(w, a, &x) && (op == JA_ADD || op == JA_MUL || op == JA_AND || op == JA_OR || op == JA_XOR)) {
        t = a;
        a = b;
        b = t;
    }
    if (is64(w, b, &y)) {
        if (op == JA_SHL || op == JA_SHR || op == JA_SAR || op == JA_ROR) {
            y &= 63;
            if (y == 0)
                return a;
            b = c32(w, (uint32_t)y);
        } else {
            if (y == 0 && (op == JA_ADD || op == JA_SUB || op == JA_OR || op == JA_XOR))
                return a;
            if (y == 0 && (op == JA_MUL || op == JA_AND))
                return b;
            if ((y == 1 && op == JA_MUL) || (y == ~(uint64_t)0 && op == JA_AND))
                return a;
            if ((int64_t)y == (int32_t)y)
                b = c32(w, (uint32_t)y);            /* an operand of this form is signed */
        }
    }
    return pure(w, J_LBIN, R_PTR, a, b, JN_NONE, (uint32_t)op, 0);
}

static uint32_t bin32(W *w, int op, uint32_t a, uint32_t b)
{
    uint32_t x, y, t;

    if (!LIVE(w))
        return JN_NONE;
    if (is32(w, a, &x) && is32(w, b, &y)) {
        switch (op) {
        case J_IADDW: return c32(w, x + y);
        case J_ISUBW: return c32(w, x - y);
        case J_IMULW: return c32(w, x * y);
        case J_IAND: return c32(w, x & y);
        case J_IOR: return c32(w, x | y);
        case J_IXOR: return c32(w, x ^ y);
        case J_ISHL: return c32(w, x << (y & 31));
        case J_ISHR: return c32(w, x >> (y & 31));
        case J_ISAR: return c32(w, (uint32_t)((int32_t)x >> (y & 31)));
        default: break;
        }
    }
    if (is32(w, a, &x) && (op == J_IADDW || op == J_IMULW || op == J_IAND || op == J_IOR || op == J_IXOR)) {
        t = a;
        a = b;
        b = t;
    }
    if (is32(w, b, &y)) {
        if (op == J_ISHL || op == J_ISHR || op == J_ISAR) {
            y &= 31;
            if (y == 0)
                return a;
            b = c32(w, y);
        } else {
            if (y == 0 && (op == J_IADDW || op == J_ISUBW || op == J_IOR || op == J_IXOR))
                return a;
            if (y == 0 && (op == J_IMULW || op == J_IAND))
                return b;
            if ((y == 1 && op == J_IMULW) || (y == ~0u && op == J_IAND))
                return a;
        }
    }
    return pure(w, op, R_I32, a, b, JN_NONE, 0, 0);
}

static __attribute__((noinline)) uint32_t un(W *w, int op, int rep, uint32_t a) { return pure(w, J_WUN, rep, a, JN_NONE, JN_NONE, (uint32_t)op, 0); }

static __attribute__((noinline)) void trap_if(W *w, int cc, int wide, uint32_t a, uint32_t b, int kind)
{
    w->barrier++;
    emit(w, J_WTRAPIF, R_NONE, a, b, JN_NONE, (uint32_t)kind, cc | wide << 4);
}

static uint64_t largest(W *w, uint32_t n);
/* A value of 32 bits that cannot be 0, as far as that is easy to see. */
static int never_zero(W *w, uint32_t n)
{
    const JNode *x = at(w, n);
    uint32_t c;

    if (x->rep != R_I32 || (x->op != J_IOR && x->op != J_IADDW) || !is32(w, x->in[1], &c) || c == 0)
        return 0;
    return x->op == J_IOR || largest(w, x->in[0]) + c <= 0xffffffffu;
}

/* A division; op: JWD_*. */
static uint32_t divide(W *w, int op, uint32_t a, uint32_t b)
{
    int wide = (op & JWD_64) != 0, uns = (op & JWD_U) != 0, rem = (op & JWD_REM) != 0, known;
    uint32_t c = 0, x;
    uint64_t v = 0;

    if (!LIVE(w))
        return JN_NONE;
    known = wide ? is64(w, b, &v) : is32(w, b, &c);
    if (!wide)
        v = c;
    if (known ? v == 0 : !never_zero(w, b))
        trap_if(w, JCC_EQ, wide, b, wide ? c64(w, 0) : c32(w, 0), rem ? JWTR_REM_ZERO : JWTR_DIV_ZERO);
    if (!uns && !rem && (!known || v == (wide ? ~(uint64_t)0 : 0xffffffffu))) {
        w->barrier++;
        emit(w, J_WDIVO, R_NONE, a, b, JN_NONE, 0, wide);
    }
    if (!wide && known && v != 0 && is32(w, a, &x) && (uns || v != 0xffffffffu)) {
        if (uns)
            return c32(w, rem ? x % c : x / c);
        return c32(w, (uint32_t)(rem ? (int32_t)x % (int32_t)c : (int32_t)x / (int32_t)c));
    }
    if (known && v != 0) {
        if (v == 1)
            return !rem ? a : wide ? c64(w, 0) : c32(w, 0);
        if (uns && (v & (v - 1)) == 0) {
            int k = __builtin_ctzll(v);

            if (wide)
                return rem ? bin64(w, JA_AND, a, c64(w, v - 1)) : bin64(w, JA_SHR, a, c64(w, (uint64_t)k));
            return rem ? bin32(w, J_IAND, a, c32(w, c - 1)) : bin32(w, J_ISHR, a, c32(w, (uint32_t)k));
        }
        if (!wide && uns) {
            /* multiply by the reciprocal, when 32 bits hold it well enough: 2^(32+s) <= m * c <= 2^(32+s) + 2^s */
            int s;

            for (s = 0; s < 31; s++) {
                uint64_t p = (uint64_t)1 << (32 + s), m = (p + c - 1) / c;

                if (m >> 32 == 0 && m * c - p <= (uint64_t)1 << s) {
                    uint32_t q = bin64(w, JA_SHR, bin64(w, JA_MUL, a, c64(w, m)), c64(w, (uint64_t)(32 + s)));

                    return rem ? bin32(w, J_ISUBW, a, bin32(w, J_IMULW, q, b)) : q;
                }
            }
            /* or with 33 bits, of which the uppermost is an addition: that always works up to 2^31 */
            for (s = 1; s < 32; s++) {
                uint64_t p = (uint64_t)1 << (32 + s), m = (p + c - 1) / c;

                if (m >> 32 == 1 && m * c - p <= (uint64_t)1 << s) {
                    uint32_t q = bin64(w, JA_SHR, bin64(w, JA_MUL, a, c64(w, (uint32_t)m)), c64(w, 32));

                    q = bin64(w, JA_SHR, bin64(w, JA_ADD, a, q), c64(w, (uint64_t)s));
                    return rem ? bin32(w, J_ISUBW, a, bin32(w, J_IMULW, q, b)) : q;
                }
            }
        }
        if (!wide && !uns && (int32_t)c >= 2) {
            uint32_t q = pure(w, J_ITDIV, R_I32, a, JN_NONE, JN_NONE, c, 0);

            return rem ? bin32(w, J_ISUBW, a, bin32(w, J_IMULW, q, b)) : q;
        }
    }
    return pure(w, J_WDIV, wide ? R_PTR : R_I32, a, b, JN_NONE, (uint32_t)op, 0);
}

static uint32_t rotate(W *w, int wide, int left, uint32_t a, uint32_t b)
{
    uint32_t y;
    uint64_t z;

    if (!LIVE(w))
        return JN_NONE;
    if (wide && is64(w, b, &z))
        return bin64(w, JA_ROR, a, c64(w, (left ? 0 - z : z) & 63));
    if (!wide && is32(w, b, &y)) {
        y = (left ? 0 - y : y) & 31;
        return y == 0 ? a : pure(w, J_IROR, R_I32, a, JN_NONE, JN_NONE, y, 0);
    }
    return pure(w, J_WBI, wide ? R_PTR : R_I32, a, b, JN_NONE, left ? JWB_ROTL : JWB_ROTR, 0);
}

static int not_cc(int op, int cc)
{
    switch (cc) {
    case JCC_EQ: return JCC_NE;
    case JCC_NE: return JCC_EQ;
    case JCC_LT: return op == J_FCMP ? JCC_NLT : JCC_GE;
    case JCC_LE: return op == J_FCMP ? JCC_NLE : JCC_GT;
    case JCC_GT: return op == J_FCMP ? JCC_NGT : JCC_LE;
    case JCC_GE: return op == J_FCMP ? JCC_NGE : JCC_LT;
    case JCC_B: return JCC_AE;
    case JCC_BE: return JCC_A;
    case JCC_A: return JCC_BE;
    case JCC_AE: return JCC_B;
    case JCC_NLT: return JCC_LT;
    case JCC_NLE: return JCC_LE;
    case JCC_NGT: return JCC_GT;
    default: return JCC_GE;
    }
}
/* The same comparison with its operands exchanged. */
static int swap_cc(int cc)
{
    switch (cc) {
    case JCC_LT: return JCC_GT;
    case JCC_LE: return JCC_GE;
    case JCC_GT: return JCC_LT;
    case JCC_GE: return JCC_LE;
    case JCC_B: return JCC_A;
    case JCC_BE: return JCC_AE;
    case JCC_A: return JCC_B;
    case JCC_AE: return JCC_BE;
    default: return cc;
    }
}
static int holds(int cc, uint64_t a, uint64_t b, int64_t x, int64_t y)
{
    switch (cc) {
    case JCC_EQ: return a == b;
    case JCC_NE: return a != b;
    case JCC_LT: return x < y;
    case JCC_LE: return x <= y;
    case JCC_GT: return x > y;
    case JCC_GE: return x >= y;
    case JCC_B: return a < b;
    case JCC_BE: return a <= b;
    case JCC_A: return a > b;
    default: return a >= b;
    }
}

static int is_compare(const JNode *n) { return n->op == J_ICMP || n->op == J_LCMP || n->op == J_FCMP; }

static uint32_t compare(W *w, int op, int cc, uint32_t a, uint32_t b)
{
    uint32_t x, y, t;
    uint64_t p, q;

    if (!LIVE(w))
        return JN_NONE;
    if (op == J_ICMP && is32(w, a, &x) && is32(w, b, &y))
        return c32(w, (uint32_t)holds(cc, x, y, (int32_t)x, (int32_t)y));
    if (op == J_LCMP && is64(w, a, &p) && is64(w, b, &q))
        return c32(w, (uint32_t)holds(cc, p, q, (int64_t)p, (int64_t)q));
    if ((op == J_ICMP && is32(w, a, &x)) || (op == J_LCMP && is64(w, a, &p))) {
        t = a;
        a = b;
        b = t;
        cc = swap_cc(cc);
    }
    return pure(w, op, R_BOOL, a, b, JN_NONE, (uint32_t)cc, 0);
}

static uint32_t eqz32(W *w, uint32_t a)
{
    JNode *n;

    if (!LIVE(w) || a == JN_NONE)
        return JN_NONE;
    n = at(w, a);
    if (is_compare(n))
        return pure(w, n->op, R_BOOL, n->in[0], n->in[1], JN_NONE, (uint32_t)not_cc(n->op, (int)n->aux), 0);
    return compare(w, J_ICMP, JCC_EQ, a, c32(w, 0));
}

/* The condition of a branch or select: a comparison is made again right in front of it, so that it only has to set the flags. */
static uint32_t condition(W *w, uint32_t n)
{
    JNode *x;

    if (!LIVE(w) || n == JN_NONE)
        return n;
    x = at(w, n);
    if (!is_compare(x))
        return n;
    return emit(w, x->op, R_BOOL, x->in[0], x->in[1], JN_NONE, x->aux, 0);
}

static uint32_t select_op(W *w, int t, uint32_t cond, uint32_t a, uint32_t b)
{
    uint32_t n, x;

    if (!LIVE(w))
        return JN_NONE;
    if (is32(w, cond, &x))
        return x != 0 ? a : b;
    if (a == b)
        return a;
    cond = condition(w, cond);
    n = emit(w, J_LSEL, rep_of(t), cond, a, b, 0, 0);
    if (n != JN_NONE && cond != JN_NONE && (at(w, cond)->op == J_ICMP || at(w, cond)->op == J_LCMP) && at(w, cond)->next == n)
        at(w, n)->aux = JJ_SEL_FUSED;
    return n;
}

/* ---- the instance and the memory ---- */

/* A field of the instance that never changes. */
static __attribute__((noinline)) uint32_t fixed(W *w, uint32_t off, int kind, int rep) { return pure(w, J_WIL, rep, JN_NONE, JN_NONE, JN_NONE, off, kind | JWM_FIXED); }
/* One that may. */
static uint32_t field(W *w, uint32_t off, int kind, int rep) { return emit(w, J_WIL, rep, JN_NONE, JN_NONE, JN_NONE, off, kind); }

static uint32_t mem_base(W *w)
{
    uint32_t n;
    JBlock *b;

    if (!LIVE(w))
        return JN_NONE;
    if (w->mem != 0)
        return fixed(w, jw_off_mem(w->m, w->mem) + offsetof(JWMemRef, base), JWM_64, R_PTR);
    if (w->plain) {
        if (w->base == JN_NONE || w->baseblk != w->cur) {
            w->base = field(w, offsetof(JWInstance, mem_base), JWM_64, R_PTR);
            w->baseblk = w->cur;
        }
        return w->base;
    }
    if (w->base != JN_NONE)
        return w->base;
    /* at the start of the function: it holds for all of it */
    n = make(w, J_WIL, R_PTR, JN_NONE, JN_NONE, JN_NONE, offsetof(JWInstance, mem_base), JWM_64 | JWM_FIXED);
    if (n == JN_NONE)
        return n;
    at(w, n)->block = 0;
    at(w, n)->next = at(w, w->entry)->next;
    at(w, w->entry)->next = n;
    b = &w->g->b.v[0];
    if (b->last == w->entry)
        b->last = n;
    w->entry = n;
    w->base = n;
    return n;
}

/* A bound for a 32-bit value. */
static uint64_t largest(W *w, uint32_t n)
{
    const JNode *x = at(w, n);
    uint32_t c;

    if (x->rep == R_BOOL)
        return 1;
    switch (x->op) {
    case J_CONST_I32: return x->aux;
    case J_IAND: return is32(w, x->in[1], &c) ? c : 0xffffffffu;
    case J_ISHR: return is32(w, x->in[1], &c) ? 0xffffffffu >> (c & 31) : 0xffffffffu;
    case J_WLD: return x->rep != R_I32 ? 0xffffffffu : (x->type & 0xff) == JWM_8U ? 0xff : (x->type & 0xff) == JWM_16U ? 0xffff : 0xffffffffu;
    default: return 0xffffffffu;
    }
}

/* Trap unless `addr` + `end` is inside the memory; without an address, `end` alone. */
static void check_bound(W *w, uint32_t addr, uint32_t end)
{
    uint32_t h = addr % CHASH, i, k;
    Check c;

    if (!LIVE(w))
        return;
    for (i = w->ctab[h], k = 0; i != 0 && k < 12; i = w->checks.v[i - 1].prev, k++) {
        Check *q = &w->checks.v[i - 1];

        if (q->addr != addr)
            continue;
        if (q->end >= end && reaches(w, q->block))
            return;
        if (q->block == w->cur && q->barrier == w->barrier) {
            /* nothing anybody could see lies in between: it might as well have asked for more */
            at(w, q->node)->aux = end;
            q->end = end;
            return;
        }
    }
    c.node = emit(w, J_WBOUND, R_NONE, addr, JN_NONE, JN_NONE, end, 0);
    c.addr = addr;
    c.end = end;
    c.block = w->cur;
    c.barrier = w->barrier;
    c.prev = w->ctab[h];
    if (c.node != JN_NONE && push(w, &w->checks, c))
        w->ctab[h] = w->checks.n;
}

/* The lower half of an i64. */
static uint32_t narrow(W *w, uint32_t a)
{
    uint64_t v;

    if (is64(w, a, &v))
        return c32(w, (uint32_t)v);
    if (LIVE(w) && a != JN_NONE && at(w, a)->rep != R_I32 && at(w, a)->rep != R_BOOL)
        return pure(w, J_LEXT, R_I32, a, JN_NONE, JN_NONE, 0, 0);
    return a;
}

/* An address, an index or a size for what `l` describes, as 32 bits. One that needs more is outside every memory and table: it traps, or with
   `trap` < 0 it becomes the largest number, which nothing can grow by. */
static uint32_t pop_index(W *w, const JWLimits *l, int trap)
{
    uint32_t a, low, high;

    if (!l->wide)
        return pop(w, JWT_I32);
    a = pop(w, JWT_I64);
    low = narrow(w, a);
    if (!LIVE(w) || a == JN_NONE || low == a)
        return low;
    high = bin64(w, JA_SHR, a, c64(w, 32));
    if (trap < 0)
        return select_op(w, JWT_I32, narrow(w, high), c32(w, UINT32_MAX), low);
    if (high != c64(w, 0))
        trap_if(w, JCC_NE, 1, high, c64(w, 0), trap);
    return low;
}
/* The number of pages or entries, or with `sign` what growing gives. */
static void numeric(W *w, uint32_t op);
static void put_size(W *w, const JWLimits *l, uint32_t n, int sign)
{
    put(w, JWT_I32, n);
    if (l->wide)
        numeric(w, sign ? 0xac : 0xad);
}

/* The access itself traps, or a check in front of it. */
static void in_bounds(W *w, uint32_t addr, uint32_t end)
{
    if (w->c->guard && !w->checked)
        w->traps = JWM_TRAPS;
    else
        check_bound(w, addr, end);
}

/* The access of `size` bytes at `a` + `*off` is inside the memory from here on. Returns the index to use, and the offset. */
static uint32_t address(W *w, uint32_t a, uint32_t *off, uint32_t size)
{
    uint64_t end = (uint64_t)*off + size, have = (uint64_t)w->m->mems[w->mem].min * JW_PAGE;
    uint32_t c;

    w->traps = 0;
    if (!LIVE(w) || a == JN_NONE)
        return JN_NONE;
    if (w->mem != 0) {
        /* The first memory has a check of its own kind, and maybe none. For the others the end is compared with the size each time. */
        a = bin64(w, JA_ADD, is32(w, a, &c) ? c64(w, c) : a, c64(w, *off));
        *off = 0;
        if (!is64(w, a, &end) || end + size > have)
            trap_if(w, JCC_A, 1, bin64(w, JA_ADD, a, c64(w, size)), field(w, jw_off_mem(w->m, w->mem) + offsetof(JWMemRef, size), JWM_64, R_PTR), JWTR_MEMORY);
        return a;
    }
    if (is32(w, a, &c) && c + end <= INT32_MAX) {
        if (c + end > have)
            in_bounds(w, JN_NONE, (uint32_t)(c + end));
        *off += c;
        return JN_NONE;
    }
    if (end > INT32_MAX) {
        /* the sum needs more than 32 bits; the upper half of the address is clear */
        a = bin64(w, JA_ADD, is32(w, a, &c) ? c64(w, c) : a, c64(w, *off));
        *off = 0;
        check_bound(w, a, size);
        return a;
    }
    if (largest(w, a) + end > have)
        in_bounds(w, a, (uint32_t)end);
    return a;
}

/* `exact`: it has to be aligned like that */
static uint32_t memarg(W *w, uint32_t max_align, int exact)
{
    uint32_t al = jw_u32(&w->r), off;

    w->mem = al & 0x40 ? jw_u32(&w->r) : 0;
    al &= ~0x40u;
    if (!stopped(w) && w->mem >= w->m->nmems)
        bad(w, "unknown memory");
    if (stopped(w))
        return 0;
    off = w->m->mems[w->mem].wide ? jw_clamp(jw_u64(&w->r)) : jw_u32(&w->r);
    if (stopped(w))
        return 0;
    if (al >= 32)
        bad(w, "malformed memop flags");
    else if (al > max_align)
        bad(w, "alignment must not be larger than natural");
    else if (exact && al != max_align)
        bad(w, "atomic alignment must be natural");
    return off;
}

/* Read 1 << `log` bytes at `a` + `off`. */
static uint32_t load_at(W *w, uint32_t a, uint32_t off, int rep, int kind, int log)
{
    uint32_t i, b;

    if (stopped(w))
        return JN_NONE;
    i = address(w, a, &off, 1u << log);
    b = mem_base(w);
    return emit(w, J_WLD, rep, b, i, JN_NONE, off, kind | w->traps);
}
static void load(W *w, int t, int kind, int log)
{
    uint32_t off = memarg(w, (uint32_t)log, 0), a;

    if (stopped(w))
        return;
    a = pop_index(w, &w->m->mems[w->mem], JWTR_MEMORY);
    if (!stopped(w))
        put(w, t, load_at(w, a, off, rep_of(t), kind, log));
}

static void store_at(W *w, uint32_t a, uint32_t off, uint32_t v, int kind, int log)
{
    uint32_t i, b;

    if (stopped(w))
        return;
    i = address(w, a, &off, 1u << log);
    b = mem_base(w);
    w->barrier++;
    emit(w, J_WST, R_NONE, b, v, i, off, kind | w->traps);
}
static void store(W *w, int t, int kind, int log)
{
    uint32_t off = memarg(w, (uint32_t)log, 0), v, a;

    if (stopped(w))
        return;
    v = pop(w, t);
    a = pop_index(w, &w->m->mems[w->mem], JWTR_MEMORY);

    store_at(w, a, off, v, kind, log);
}

/* ---- calls ---- */

static uint32_t call_node(W *w, int kind, uint32_t target, uint32_t nstack, int rep, uint32_t n, const uint32_t *args)
{
    JWCallN c;
    uint32_t first, i, l;

    if (!LIVE(w))
        return JN_NONE;
    w->barrier++;
    first = w->g->pool.n;
    for (i = 0; i < n; i++)
        if (!push(w, &w->g->pool, args[i]))
            return JN_NONE;
    c.kind = (uint8_t)kind;
    c.target = target;
    c.nstack = nstack;
    c.pad = 0;
    if (kind == JWC_TRY) {
        c.pad = w->g->wcalls.n + 1;
        w->leaves = 1;                  /* it finds the instance in its frame */
    } else if (w->catches && !w->tail && (kind != JWC_HELPER || target == JWH_THROW || target == JWH_THROW_REF || target == JWH_RAISE)) {
        for (i = w->ctl.n < w->tries ? w->ctl.n : w->tries; i-- > 0 && c.pad == 0;)
            c.pad = w->ctl.v[i].pad;
    }
    if (!push(w, &w->g->wcalls, c))
        return JN_NONE;
    for (l = w->loop; l != 0; l = w->g->loops.v[l - 1].parent) {
        if (w->g->loops.v[l - 1].has_call)
            break;                  /* so do the ones around it */
        w->g->loops.v[l - 1].has_call = 1;
    }
    if (kind != JWC_HELPER) {
        w->calls = 1;
        if (kind == JWC_IMPORT || kind == JWC_REF)
            w->leaves = 1;
    }
    return emit(w, w->tail ? J_WTAIL : J_WCALL, w->tail ? R_NONE : rep, first, n, JN_NONE, w->g->wcalls.n - 1, 0);
}

static void changes(W *w, uint32_t tab)
{
    if (tab < w->m->ntables && !w->m->tables[tab].changed)
        w->m->tables[tab].changed = 1;
}

static __attribute__((noinline)) uint32_t helper(W *w, int h, int rep, uint32_t n, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    uint32_t args[4];

    args[0] = a;
    args[1] = b;
    args[2] = c;
    args[3] = d;
    return call_node(w, JWC_HELPER, (uint32_t)h, 0, rep, n, args);
}

/* Take the arguments of a call off the stack; `args` has room for one value in front of them. */
static uint32_t *arguments(W *w, const JWType *t, uint32_t *nstack)
{
    uint32_t *args = mem(w, (t->np + 2) * sizeof(uint32_t)), i, ng = 0, nf = 0;

    *nstack = 0;
    for (i = t->np; i-- > 0;) {
        uint32_t v = pop(w, t->v[i]);

        if (args != NULL)
            args[i + 1] = v;
    }
    for (i = 0; i < t->np; i++)
        if (jw_is_fp(t->v[i]) ? nf++ >= 8 : ng++ >= JJ_NARG_REGS)
            *nstack += t->v[i] == JWT_V128 ? 2 : 1;
    return args;
}

/* The results behind a call: the first is its node, the others are read from the buffer at once. */
static void results(W *w, const JWType *t, uint32_t call)
{
    uint32_t i, p = JN_NONE;

    for (i = 0; i < t->nr; i++) {
        JWVal ty = t->v[t->np + i];

        if (i == 1)
            p = fixed(w, offsetof(JWInstance, results), JWM_64, R_PTR);
        put(w, ty, i == 0 ? call : emit(w, J_WLD, rep_of(ty), p, JN_NONE, JN_NONE, 16 * i, kind_of(ty)));
    }
}

static int inline_call(W *w, uint32_t f, const JWType *t, const uint32_t *args);

static void return_op(W *w);
static void enter_yes_no(W *w, uint32_t cond, uint32_t *no);

/* Behind `return_call`: the results have to be those of this function. */
static void check_tail(W *w, const JWType *t)
{
    const Ctl *c = &w->ctl.v[w->ctl0];

    if (!stopped(w) && (t->nr != c->nr || !jw_subs(w->m, t->nr, t->v + t->np, c->tr)))
        bad(w, "type mismatch: a tail call needs the results of its function");
}

/* `tail`: the call returns for this function. The frame of the function is gone then, so that such calls can go on without end. Not when its code
   is part of another function; the callee has a frame of its own then, but only one. Nor when the callee is in another instance: the caller
   relies on the instance register. */
static void call(W *w, uint32_t f, int tail)
{
    const JWType *t;
    uint32_t *args, ns, n;

    if (stopped(w))
        return;
    if (f >= w->m->nfuncs) {
        bad(w, "unknown function");
        return;
    }
    t = &w->m->types[w->m->ftype[f]];
    args = arguments(w, t, &ns);
    if (tail)
        check_tail(w, t);
    if (stopped(w))
        return;
    if (tail && LIVE(w) && w->ctl0 == 0 && f >= w->m->nimpf) {
        w->tail = 1;
        call_node(w, w->direct ? JWC_DIRECT : JWC_SLOT, f, ns, R_NONE, t->np, args + 1);
        w->tail = 0;
        dead(w);
        return;
    }
    if (!tail && inline_call(w, f, t, args + 1))
        return;
    if (tail)
        w->tries = 0;                   /* no block of this function is there any more for what the callee throws */
    n = call_node(w, f < w->m->nimpf ? JWC_IMPORT : w->direct ? JWC_DIRECT : JWC_SLOT, f, ns,
                  t->nr != 0 ? rep_of(t->v[t->np]) : R_NONE, t->np, args + 1);
    w->tries = UINT32_MAX;
    results(w, t, n);
    if (tail) {
        return_op(w);
        dead(w);
    }
}

static int table_arg(W *w, uint32_t i)
{
    if (!stopped(w) && i >= w->m->ntables)
        bad(w, "unknown table");
    return !stopped(w);
}
static uint32_t table_size(W *w, uint32_t i) { return field(w, jw_off_tab(w->m, i) + offsetof(JWTabRef, n), JWM_32, R_I32); }

/* The word at entry `i` of a table. */
static uint32_t entry(W *w, uint32_t t, uint32_t i, int trap)
{
    uint32_t e, c;

    if (!LIVE(w))
        return JN_NONE;
    trap_if(w, JCC_AE, 0, i, table_size(w, t), trap);
    e = field(w, jw_off_tab(w->m, t) + offsetof(JWTabRef, v), JWM_64, R_PTR);
    i = bin64(w, JA_SHL, is32(w, i, &c) ? c64(w, c) : i, c64(w, 3));
    return emit(w, J_WLD, R_PTR, e, i, JN_NONE, 0, JWM_64);
}

/* Call the function args[0], with the arguments behind it. */
static void call_ref(W *w, const JWType *t, uint32_t ns, uint32_t *args, int tail, int kind)
{
    uint32_t no;

    if (tail && LIVE(w) && w->ctl0 == 0 && kind == JWC_LOCAL) {
        w->tail = 1;
        call_node(w, kind, 0, ns, R_NONE, t->np + 1, args);
        w->tail = 0;
        dead(w);
        return;
    }
    if (tail && LIVE(w) && w->ctl0 == 0) {
        enter_yes_no(w, compare(w, J_LCMP, JCC_EQ, emit(w, J_WLD, R_PTR, args[0], JN_NONE, JN_NONE, offsetof(JWFunc, inst), JWM_64),
                                pure(w, J_WADDR, R_PTR, JN_NONE, JN_NONE, JN_NONE, 0, 0)), &no);
        if (stopped(w))
            return;
        w->tail = 1;
        call_node(w, JWC_REF, 0, ns, R_NONE, t->np + 1, args);
        w->tail = 0;
        enter_block(w, no);
    }
    if (tail)
        w->tries = 0;
    results(w, t, call_node(w, kind, 0, ns, t->nr != 0 ? rep_of(t->v[t->np]) : R_NONE, t->np + 1, args));
    w->tries = UINT32_MAX;
    if (tail) {
        return_op(w);
        dead(w);
    }
}

/* At the start of the function, where it holds for all of it. */
static uint32_t at_start(W *w, uint32_t n)
{
    if (n == JN_NONE)
        return n;
    at(w, n)->block = 0;
    if (w->entry == JN_NONE) {
        at(w, n)->next = w->g->b.v[0].first;
        w->g->b.v[0].first = n;
    } else {
        at(w, n)->next = at(w, w->entry)->next;
        at(w, w->entry)->next = n;
    }
    if (w->g->b.v[0].last == w->entry)
        w->g->b.v[0].last = n;
    w->entry = n;
    return n;
}

enum { TK_ANY, TK_LOCAL, TK_ONE };
/* What a call through a table can rely on. LOCAL: the table never changes, and all in it are functions of this module. ONE: they also have the
   type `ty`, so that only an entry without a function has to be noticed. */
static int table_kind(W *w, uint32_t tab, uint32_t ty)
{
    const JWModule *m = w->m;
    const JWTableT *t = &m->tables[tab];
    const JWType *a = &m->types[ty], *b;
    uint32_t i, k;
    int r = TK_ONE;

    if (!m->seen || !LIVE(w) || tab < m->nimpt || t->shared || t->changed || t->filled)
        return TK_ANY;
    if (tab == 0 && w->c->known == NULL)
        w->c->known = jw_calloc(m->ntypes, 1);
    if (tab == 0 && w->c->known != NULL && w->c->known[ty] != 0)
        return w->c->known[ty] - 1;
    for (i = 0; i < m->nelems && r != TK_ANY; i++) {
        const JWElem *e = &m->elems[i];

        if (e->mode != JWS_ACTIVE || e->table != tab)
            continue;
        for (k = 0; k < e->n; k++) {
            if (e->v[k].kind == JWI_NULL)
                continue;
            if (e->v[k].kind != JWI_FUNC || e->v[k].idx < m->nimpf) {
                r = TK_ANY;
                break;
            }
            b = &m->types[m->ftype[e->v[k].idx]];
            if (b->canon != a->canon)
                r = TK_LOCAL;
        }
    }
    if (r == TK_ONE && t->lim.min > JW_MAX_PAIRS)
        r = TK_LOCAL;
    if (tab == 0 && w->c->known != NULL)
        w->c->known[ty] = (uint8_t)(r + 1);
    return r;
}

/* The JWPair of an entry. */
static uint32_t pair_at(W *w, uint32_t tab, uint32_t i)
{
    uint32_t c, v, by = c32(w, jw_off_pairs(w->m->tables[tab].lim.min)), off = jw_off_tab(w->m, tab) + offsetof(JWTabRef, v);

    if (w->loop != 0 && !w->plain) {
        if (w->pairtab != tab + 1) {
            v = at_start(w, make(w, J_WIL, R_PTR, JN_NONE, JN_NONE, JN_NONE, off, JWM_64 | JWM_FIXED));
            w->pairbase = v == JN_NONE ? v : at_start(w, make(w, J_LBIN, R_PTR, v, by, JN_NONE, JA_ADD, 0));
            w->pairtab = tab + 1;
        }
        v = w->pairbase;
    } else {
        v = pure(w, J_LBIN, R_PTR, fixed(w, off, JWM_64, R_PTR), by, JN_NONE, JA_ADD, 0);
    }
    return bin64(w, JA_ADD, v, bin64(w, JA_SHL, is32(w, i, &c) ? c64(w, c) : i, c64(w, 4)));
}

static void call_indirect(W *w, int tail)
{
    uint32_t ty = jw_u32(&w->r), tab = jw_u32(&w->r), i, f, ns, *args;
    const JWType *t;
    int known;

    if (stopped(w))
        return;
    if (!jw_is_ftype(w->m, ty)) {
        bad(w, "unknown type");
        return;
    }
    if (!table_arg(w, tab))
        return;
    if (jw_top(w->m->tables[tab].type) != JWT_FUNCREF) {
        bad(w, "type mismatch: call_indirect needs a table of functions");
        return;
    }
    t = &w->m->types[ty];
    i = pop_index(w, &w->m->tables[tab].lim, JWTR_TABLE);
    args = arguments(w, t, &ns);
    if (tail)
        check_tail(w, t);
    if (stopped(w))
        return;
    known = table_kind(w, tab, ty);
    if (known == TK_ONE) {
        trap_if(w, JCC_AE, 0, i, c32(w, w->m->tables[tab].lim.min), JWTR_TABLE);
        f = LIVE(w) ? pair_at(w, tab, i) : JN_NONE;
        if (args != NULL)
            args[0] = f;
        call_ref(w, t, ns, args, tail, JWC_LOCAL);
        return;
    }
    f = entry(w, tab, i, JWTR_TABLE);
    trap_if(w, JCC_EQ, 1, f, c64(w, 0), JWTR_CALL);
    if (t->open)
        helper(w, JWH_CHECK_SIG, R_NONE, 2, f, c32(w, ty), 0, 0);
    else
        trap_if(w, JCC_NE, 0, emit(w, J_WLD, R_I32, f, JN_NONE, JN_NONE, offsetof(JWFunc, sig), JWM_32), fixed(w, jw_off_sig(w->m, ty), JWM_32, R_I32), JWTR_CALL);
    if (args != NULL)
        args[0] = f;
    call_ref(w, t, ns, args, tail, known == TK_LOCAL ? JWC_LOCAL : JWC_REF);
}

/* ---- locals and globals ---- */

static uint32_t get_local(W *w, uint32_t i)
{
    if (!LIVE(w))
        return JN_NONE;
    if (w->plain)
        return emit(w, J_WLGET, rep_of(w->ltype[i]), JN_NONE, JN_NONE, JN_NONE, i << w->pairs, kind_of(w->ltype[i]));
    return w->env[w->loc0 + i];
}
static void set_local(W *w, uint32_t i, uint32_t v)
{
    if (!LIVE(w))
        return;
    if (w->plain)
        emit(w, J_WLSET, R_NONE, v, JN_NONE, JN_NONE, i << w->pairs, kind_of(w->ltype[i]));
    else
        w->env[w->loc0 + i] = v;
}

static void global_op(W *w, int set)
{
    uint32_t i = jw_u32(&w->r), off, v;
    const JWGlobalT *g;
    int kind;

    if (stopped(w))
        return;
    if (i >= w->m->nglobals) {
        bad(w, "unknown global");
        return;
    }
    g = &w->m->globals[i];
    kind = kind_of(g->type);
    off = jw_off_global(w->m, i);
    if (!set) {
        if (g->shared)
            v = emit(w, J_WLD, rep_of(g->type), fixed(w, off, JWM_64, R_PTR), JN_NONE, JN_NONE, 0, kind);
        else
            v = g->mut ? field(w, off, kind, rep_of(g->type)) : fixed(w, off, kind, rep_of(g->type));
        put(w, g->type, v);
        return;
    }
    if (!g->mut) {
        bad(w, "global is immutable");
        return;
    }
    v = pop(w, g->type);
    if (stopped(w))
        return;
    w->barrier++;
    if (jw_is_ref(g->type))
        helper(w, JWH_GLOBAL_SET, R_NONE, 2, c32(w, i), v, 0, 0);
    else if (g->shared)
        emit(w, J_WST, R_NONE, fixed(w, off, JWM_64, R_PTR), v, JN_NONE, 0, kind);
    else
        emit(w, J_WIS, R_NONE, v, JN_NONE, JN_NONE, off, kind);
}

/* ---- control ---- */

/* The type of a block. */
static int block_type(W *w, Ctl *c)
{
    static const JWVal none[1];
    const uint8_t *p = w->r.p;
    uint32_t b = p < w->r.end ? *p : 0;
    int64_t i;

    c->np = c->nr = 0;
    c->tp = c->tr = none;
    if (b == 0x40) {
        w->r.p++;
        return !stopped(w);
    }
    if ((b & 0xc0) == 0x40) {
        JWVal t = jw_valtype(w->m, &w->r), *v = mem(w, sizeof(*v));

        if (stopped(w))
            return 0;
        *v = t;
        c->nr = 1;
        c->tr = v;
        return 1;
    }
    i = jw_s33(&w->r);
    if (stopped(w))
        return 0;
    if (i < 0 || !jw_is_ftype(w->m, (uint32_t)i)) {
        w->r.p = p;
        bad(w, i < 0 ? "malformed block type" : "unknown type");
        return 0;
    }
    c->np = w->m->types[i].np;
    c->nr = w->m->types[i].nr;
    c->tp = w->m->types[i].v;
    c->tr = c->tp + c->np;
    return 1;
}

/* What was set in block `c` alone may not have been when control comes from elsewhere. */
static void forget_set(W *w, const Ctl *c)
{
    while (w->set.n > c->nset)
        w->unset[w->set.v[--w->set.n]] = 1;
}

/* Take the parameters of a block, remember the state around it, and put them back. */
static void open_block(W *w, int op)
{
    Ctl c;
    uint32_t i, *par = NULL;

    memset(&c, 0, sizeof(c));
    c.op = (uint8_t)op;
    if (!block_type(w, &c))
        return;
    if (GEN(w) && c.np != 0 && (par = mem(w, c.np * sizeof(uint32_t))) == NULL)
        return;
    for (i = c.np; i-- > 0;) {
        uint32_t v = pop(w, c.tp[i]);

        if (par != NULL)
            par[i] = v;
    }
    if (stopped(w))
        return;
    go_home(w);
    c.height = w->st.n;
    c.nset = w->set.n;
    c.nenv = w->nenv;
    c.live = (uint8_t)LIVE(w);
    c.par = par;
    c.other = c.header = JN_NONE;
    if (!push(w, &w->ctl, c))
        return;
    for (i = 0; i < c.np; i++)
        put(w, c.tp[i], par != NULL ? par[i] : JN_NONE);
}

static void open_loop(W *w)
{
    Ctl *c;
    uint32_t from = w->cur, h, i;
    JLoop l;

    open_block(w, CT_LOOP);
    if (stopped(w) || !LIVE(w))
        return;
    c = top(w);
    emit(w, J_JUMP, R_NONE, JN_NONE, JN_NONE, JN_NONE, 0, 0);
    if (!w->plain) {
        memset(&l, 0, sizeof(l));
        l.latch = l.snap = JN_NONE;
        l.preheader = from;
        l.parent = w->loop;
        l.header = w->g->b.n;
        l.nohoist = 1;
        if (!push(w, &w->g->loops, l))
            return;
        c->loop = w->g->loops.n;
        if (w->g->loops.n >= JW_MAX_LOOPS) {
            give_up(w, JWB_AGAIN);
            return;
        }
        w->loop = w->g->loops.n;
        w->depth++;
    }
    h = new_block(w, from);
    if (h == JN_NONE)
        return;
    w->g->b.v[from].succ[0] = h;
    c->header = h;
    c->live = 1;
    c->other = from;
    enter_block(w, h);
    c->phis = w->g->n.n;
    /* the state in front of the loop is what the first way in brings */
    c->env0 = mem(w, (w->nenv + 1) * sizeof(uint32_t));
    if (c->env0 == NULL)
        return;
    copy_env(c->env0, w->env, w->nenv);
    for (i = 0; i < w->nenv; i++)
        w->env[i] = phi(w, rep_of(w->envt[i]), 0, 0);
    for (i = 0; i < c->np; i++)
        w->sv.v[c->height + i] = phi(w, rep_of(c->tp[i]), 0, 0);
    w->copies += w->nenv;
    if (w->copies > JW_MAX_COPIES && !w->plain)
        give_up(w, JWB_AGAIN);
    emit(w, J_WPOLL, R_NONE, JN_NONE, JN_NONE, JN_NONE, 1, 0);
}

/* All jumps back are known: give the PHIs of the header their inputs. */
static void close_loop(W *w, Ctl *c)
{
    JGraph *g = w->g;
    uint32_t e, i, k, n = c->nenv + c->np, preds, lp = c->loop, p, *list;

    if (c->header == JN_NONE || w->err != JWB_OK || !GEN(w))
        return;
    /* the edges are chained backwards: list them in the order they were made */
    list = mem(w, (c->nedges + 1) * sizeof(uint32_t));
    if (list == NULL)
        return;
    for (e = c->edges, k = c->nedges; e != 0; e = w->edges.v[e - 1].next)
        list[--k] = e - 1;
    preds = g->pool.n;
    if (!push(w, &g->pool, c->other))
        return;
    for (k = 0; k < c->nedges; k++) {
        if (!push(w, &g->pool, w->edges.v[list[k]].block))
            return;
        g->b.v[w->edges.v[list[k]].block].succ[0] = c->header;
    }
    g->b.v[c->header].preds = preds;
    g->b.v[c->header].npreds = c->nedges + 1;
    for (i = 0; i < n; i++) {
        uint32_t first = g->pool.n;

        if (!push(w, &g->pool, i < c->nenv ? c->env0[i] : c->par[i - c->nenv]))
            return;
        for (k = 0; k < c->nedges; k++)
            if (!push(w, &g->pool, i < c->nenv ? w->edges.v[list[k]].env[i] : w->edges.v[list[k]].vals[i - c->nenv]))
                return;
        jj_at(g, c->phis + i)->in[0] = first;
        jj_at(g, c->phis + i)->in[1] = c->nedges + 1;
    }
    if (lp == 0)
        return;
    /* blocks behind the last jump back are not in the loop */
    p = c->nedges != 0 ? w->edges.v[list[c->nedges - 1]].block : JN_NONE;
    /* a jump back out of the middle of an inner loop: all of that one is still part of this one */
    if (p != JN_NONE)
        for (k = g->b.v[p].loop, i = 0; k != lp && k != 0; i = k, k = g->loops.v[k - 1].parent)
            ;
    if (p != JN_NONE && i != 0)
        p = g->loops.v[i - 1].latch;
    g->loops.v[lp - 1].latch = p;
    for (i = g->order.n; i-- > 0 && g->order.v[i] != p;) {
        JBlock *b = &g->b.v[g->order.v[i]];

        if (b->loop == lp)
            b->loop = (uint16_t)g->loops.v[lp - 1].parent;
        else if (g->loops.v[b->loop - 1].header == g->order.v[i] && g->loops.v[b->loop - 1].parent == lp)
            g->loops.v[b->loop - 1].parent = g->loops.v[lp - 1].parent;
        b->depth--;
        if (g->order.v[i] == c->header)
            break;
    }
}

/* The label of a block that ends: control goes on in a new block with what the jumps to it bring, unless nobody jumps. */
static void bind_label(W *w, Ctl *c)
{
    JGraph *g = w->g;
    uint32_t e, i, b, dom = JN_NONE, preds, k = 0;

    /* what the block leaves is pushed by the caller, who also dropped it */
    if (c->edges == 0) {
        w->live = 0;
        for (i = 0; i < c->nr; i++)
            put(w, c->tr[i], JN_NONE);
        return;
    }
    for (e = c->edges; e != 0; e = w->edges.v[e - 1].next)
        dom = dom == JN_NONE ? w->edges.v[e - 1].block : common_dom(w, dom, w->edges.v[e - 1].block);
    b = new_block(w, dom);
    if (b == JN_NONE)
        return;
    preds = g->pool.n;
    for (e = c->edges; e != 0; e = w->edges.v[e - 1].next, k++) {
        g->b.v[w->edges.v[e - 1].block].succ[0] = b;
        if (!push(w, &g->pool, w->edges.v[e - 1].block))
            return;
    }
    g->b.v[b].preds = preds;
    g->b.v[b].npreds = k;
    w->live = 1;
    enter_block(w, b);
    for (i = 0; i < c->nenv; i++)
        w->env[i] = join(w, c, 1, i, rep_of(w->envt[i]));
    for (i = 0; i < c->nr; i++)
        put(w, c->tr[i], join(w, c, 0, i, rep_of(c->tr[i])));
}

/* `end` of a block, or `else`: exactly its results are on the stack. */
static void check_results(W *w, Ctl *c)
{
    if (stopped(w))
        return;
    forget_set(w, c);
    check_label(w, &(Ctl){ .op = CT_BLOCK, .nr = c->nr, .tr = c->tr });
    if (!stopped(w) && w->st.n != c->height + c->nr)
        bad(w, "type mismatch: values left on the stack at the end of a block");
}

static void else_op(W *w)
{
    Ctl *c = top(w);
    uint32_t i;

    if (c->op != CT_IF) {
        bad(w, "else must follow an if");
        return;
    }
    check_results(w, c);
    if (stopped(w))
        return;
    edge_to(w, c);
    w->st.n = w->sv.n = c->height;
    c->op = CT_ELSE;
    c->unreach = 0;
    w->nenv = c->nenv;
    w->live = c->live && GEN(w);
    if (LIVE(w)) {
        copy_env(w->env, c->env0, c->nenv);
        enter_block(w, c->other);
    }
    for (i = 0; i < c->np; i++)
        put(w, c->tp[i], c->par != NULL ? c->par[i] : JN_NONE);
}

static Ctl *label(W *w, uint32_t d);
static void jump(W *w, Ctl *c);
static uint32_t split(W *w, uint32_t cond, uint32_t *no);

static int is_try(const Ctl *c) { return c->op >= CT_TABLE; }

/* The helper does not come back; the block needs an end. */
static void no_return(W *w)
{
    emit(w, J_WTRAP, R_NONE, JN_NONE, JN_NONE, JN_NONE, JWTR_UNREACHABLE, 0);
}

/* An exception is there: is it one with tag `tag`, or any when `t` is NULL? Control goes on where it is, with its values on the stack; and `*no` is
   the block for when it is not. Returns the exception, if it is wanted. */
static uint32_t caught(W *w, const JWType *t, uint32_t tag, int want, uint32_t *no)
{
    uint32_t v = helper(w, JWH_CAUGHT, R_PTR, 2, c32(w, t != NULL ? tag + 1 : 0), c32(w, (uint32_t)want), 0, 0), p, i;

    *no = JN_NONE;
    if (t == NULL)
        return v;
    if (split(w, compare(w, J_LCMP, JCC_NE, v, c64(w, 0)), no) == JN_NONE || t->np == 0)
        return v;
    p = fixed(w, offsetof(JWInstance, results), JWM_64, R_PTR);
    for (i = 0; i < t->np; i++)
        put(w, t->v[i], emit(w, J_WLD, rep_of(t->v[i]), p, JN_NONE, JN_NONE, 16 * i, kind_of(t->v[i])));
    return v;
}

/* The end of a block that catches: `to` is the number of the block whose tries are the first ones to be asked for what is not caught here. */
static void end_try(W *w, uint32_t to)
{
    Ctl k;
    uint32_t i, n;

    edge_to(w, top(w));
    k = *top(w);
    w->ctl.n--;
    w->units--;
    w->nenv = k.nenv;
    w->st.n = w->sv.n = k.height;
    if (k.other != JN_NONE && !stopped(w)) {
        w->live = 1;
        enter_block(w, k.other);
        if (k.op == CT_TABLE) {
            JWRd r = w->r;

            w->r = k.clauses;
            for (n = jw_u32(&w->r); n-- > 0 && LIVE(w);) {
                uint32_t kind = jw_u8(&w->r), tag = kind < 2 ? jw_u32(&w->r) : 0, d = jw_u32(&w->r), no, v;

                v = caught(w, kind < 2 ? &w->m->types[w->m->tags[tag]] : NULL, tag, kind & 1, &no);
                if (kind & 1)
                    put(w, JWT_EXNREF, v);
                if (stopped(w))
                    return;
                jump(w, label(w, d));
                w->st.n = w->sv.n = k.height;
                w->live = no != JN_NONE;
                enter_block(w, no);
            }
            w->r = r;
        }
        if (LIVE(w)) {
            w->tries = to;
            helper(w, JWH_RAISE, R_NONE, 0, 0, 0, 0, 0);
            w->tries = UINT32_MAX;
            no_return(w);
        }
        w->live = 0;
    }
    if (GEN(w)) {
        bind_label(w, &k);
    } else {
        for (i = 0; i < k.nr; i++)
            put(w, k.tr[i], JN_NONE);
    }
}

/* What is on the stack at the end of a block has from here on the types the block says, which may be less exact, and no more any type at all. */
static void declared(W *w, const Ctl *c)
{
    uint32_t i;

    for (i = 0; i < c->nr; i++)
        w->st.v[w->st.n - c->nr + i] = c->tr[i];
}

static void end_op(W *w)
{
    Ctl *c = top(w), k;
    uint32_t i;

    if (c->op == CT_IF) {
        /* without an else, the values go through unchanged */
        if (c->np != c->nr || !jw_subs(w->m, c->np, c->tp, c->tr)) {
            bad(w, "type mismatch: an if with results needs an else");
            return;
        }
        else_op(w);
        if (stopped(w))
            return;
        c = top(w);
    }
    check_results(w, c);
    if (stopped(w))
        return;
    if (is_try(c)) {
        end_try(w, w->ctl.n);
        return;
    }
    if (c->op == CT_LOOP) {
        k = *c;
        w->ctl.n--;
        close_loop(w, &k);
        if (k.loop != 0) {
            w->loop = w->g->loops.v[k.loop - 1].parent;
            w->depth--;
        }
        w->nenv = k.nenv;
        declared(w, &k);
        return;                     /* its label is at its start: the results are what lies on the stack */
    }
    if (c->edges == 0 && LIVE(w)) {
        /* the only way here is from right in front */
        declared(w, c);
        w->nenv = c->nenv;
        w->ctl.n--;
        return;
    }
    edge_to(w, c);
    k = *c;
    w->ctl.n--;
    w->nenv = k.nenv;
    w->st.n = w->sv.n = k.height;
    if (GEN(w)) {
        bind_label(w, &k);
    } else {
        for (i = 0; i < k.nr; i++)
            put(w, k.tr[i], JN_NONE);
    }
}

static void return_op(W *w)
{
    Ctl *c = &w->ctl.v[w->ctl0];
    uint32_t i, p, v0 = w->sv.n - c->nr;

    if (!LIVE(w))
        return;
    if (w->ctl0 != 0) {
        edge_to(w, c);
        return;
    }
    if (c->nr > 1) {
        p = fixed(w, offsetof(JWInstance, results), JWM_64, R_PTR);
        for (i = 1; i < c->nr; i++)
            emit(w, J_WST, R_NONE, p, value_at(w, v0 + i), JN_NONE, 16 * i, kind_of(c->tr[i]));
    }
    emit(w, J_LRET, R_NONE, c->nr != 0 ? value_at(w, v0) : JN_NONE, JN_NONE, JN_NONE, 0, 0);
}

static Ctl *label(W *w, uint32_t d)
{
    if (stopped(w))
        return NULL;
    if (d >= w->ctl.n - w->ctl0) {
        bad(w, "unknown label");
        return NULL;
    }
    return &w->ctl.v[w->ctl.n - 1 - d];
}

/* Go to the label, or out of the function. */
static void jump(W *w, Ctl *c)
{
    if (c == &w->ctl.v[w->ctl0]) {
        return_op(w);
    } else {
        edge_to(w, c);
    }
}

/* `if` and `br_if` split here. Returns the block for a condition that holds, which is current; `*no` is the other one. */
static uint32_t split(W *w, uint32_t cond, uint32_t *no)
{
    uint32_t from = w->cur, yes;

    cond = condition(w, cond);
    emit(w, J_BRANCH, R_NONE, cond, JN_NONE, JN_NONE, 0, 0);
    yes = new_block(w, from);
    *no = new_block(w, from);
    if (yes == JN_NONE || *no == JN_NONE)
        return JN_NONE;
    w->g->b.v[from].succ[0] = yes;
    w->g->b.v[from].succ[1] = *no;
    enter_block(w, yes);
    return yes;
}

static void enter_yes_no(W *w, uint32_t cond, uint32_t *no) { (void)split(w, cond, no); }

static void if_op(W *w)
{
    uint32_t cond = pop(w, JWT_I32), no, v;
    Ctl *c;

    open_block(w, CT_IF);
    if (stopped(w) || !LIVE(w))
        return;
    c = top(w);
    c->env0 = mem(w, (c->nenv + 1) * sizeof(uint32_t));
    if (c->env0 == NULL)
        return;
    copy_env(c->env0, w->env, c->nenv);
    w->copies += c->nenv;
    if (is32(w, cond, &v)) {
        /* one of the two is never taken, and the other goes on in this block */
        c->live = v == 0;
        w->live = v != 0;
    } else if (split(w, cond, &no) != JN_NONE) {
        c->other = no;
    }
}

/* To label `c` if the condition holds. */
static void branch_if(W *w, Ctl *c, uint32_t cond)
{
    uint32_t no, v;

    if (stopped(w))
        return;
    check_label(w, c);
    if (stopped(w))
        return;
    /* the types of the label are what is left, also in code that is not reached */
    {
        uint32_t n = c->op == CT_LOOP ? c->np : c->nr;

        if (n != 0)
            memcpy(&w->st.v[w->st.n - n], c->op == CT_LOOP ? c->tp : c->tr, n * sizeof(JWVal));
    }
    if (!LIVE(w))
        return;
    if (is32(w, cond, &v)) {
        if (v != 0) {
            jump(w, c);
            w->live = 0;            /* what follows is as if it could be reached only for its types */
        }
        return;
    }
    if (split(w, cond, &no) == JN_NONE)
        return;
    jump(w, c);
    enter_block(w, no);
}
static void br_if(W *w)
{
    Ctl *c = label(w, jw_u32(&w->r));

    branch_if(w, c, pop(w, JWT_I32));
}

/* A reference that may be null, or a number that says there is none; `t`: its type. */
static uint32_t pop_ref(W *w, JWVal *t)
{
    uint32_t a = take(w, JWT_ANY, t);

    if (!stopped(w) && *t != JWT_ANY && !jw_is_ref(*t))
        bad(w, "type mismatch: the instruction needs a reference");
    if (*t == JWT_ANY)
        *t = JWT_REF;
    return a;
}
static uint32_t is_null(W *w, JWVal t, uint32_t a, int cc)
{
    if (!LIVE(w))
        return JN_NONE;
    return t & JWR_NONNULL ? c32(w, cc == JCC_NE) : compare(w, J_LCMP, cc, a, zero_of(w, t));
}
static void br_on_null(W *w)
{
    Ctl *c = label(w, jw_u32(&w->r));
    JWVal t;
    uint32_t a = pop_ref(w, &t);

    branch_if(w, c, is_null(w, t, a, JCC_EQ));
    put(w, t | JWR_NONNULL * (t != JWT_REF), a);
}
static void br_on_non_null(W *w)
{
    Ctl *c = label(w, jw_u32(&w->r));
    JWVal t;
    uint32_t a = pop_ref(w, &t);

    if (stopped(w))
        return;
    if ((c->op == CT_LOOP ? c->np : c->nr) == 0) {
        bad(w, "type mismatch: the label takes no reference");
        return;
    }
    put(w, t | JWR_NONNULL * (t != JWT_REF), a);
    branch_if(w, c, is_null(w, t, a, JCC_NE));
    take(w, JWT_ANY, NULL);
}

/* The function is on top, above its arguments. */
static void call_ref_op(W *w, int tail)
{
    uint32_t ty = jw_u32(&w->r), f, ns, *args;
    const JWType *t;
    JWVal have;

    if (stopped(w))
        return;
    if (!jw_is_ftype(w->m, ty)) {
        bad(w, "unknown type");
        return;
    }
    t = &w->m->types[ty];
    f = take(w, jw_ref_to(w->m, ty) & ~JWR_NONNULL, &have);
    if (stopped(w))
        return;
    if (LIVE(w) && !(have & JWR_NONNULL))
        trap_if(w, JCC_EQ, 1, f, c64(w, 0), JWTR_NULL);
    if (LIVE(w) && at(w, f)->op == J_WADDR) {
        call(w, (at(w, f)->aux - jw_off_func(0)) / sizeof(JWFunc), tail);       /* one of the module */
        return;
    }
    args = arguments(w, t, &ns);
    if (tail)
        check_tail(w, t);
    if (stopped(w))
        return;
    if (args != NULL)
        args[0] = f;
    call_ref(w, t, ns, args, tail, JWC_REF);
}

static void br_table(W *w)
{
    uint32_t n = jw_u32(&w->r), i, idx, arity = 0, *to = NULL, from, all, tb, only = JN_NONE;

    idx = pop(w, JWT_I32);
    if (stopped(w))
        return;
    if (n > (size_t)(w->r.end - w->r.p) || n > JW_MAX_BODY) {
        bad(w, "unexpected end");
        return;
    }
    if (n > 65000) {
        bad(w, "br_table has too many targets");
        return;
    }
    if (LIVE(w) && (to = mem(w, (n + 1) * sizeof(uint32_t))) == NULL)
        return;
    w->marks++;
    from = w->cur;
    for (i = 0; i <= n; i++) {
        uint32_t d = jw_u32(&w->r), k;
        Ctl *c = label(w, d);

        if (c == NULL)
            return;
        k = c->op == CT_LOOP ? c->np : c->nr;
        if (i == 0)
            arity = k;
        else if (k != arity) {
            bad(w, "type mismatch: the labels of a br_table differ");
            return;
        }
        if (c->mark != w->marks) {
            c->mark = w->marks;
            check_label(w, c);
            if (stopped(w))
                return;
            c->tb = LIVE(w) ? new_block(w, from) : JN_NONE;
        }
        if (stopped(w))
            return;
        if (to != NULL)
            to[i] = c->tb;
    }
    if (!LIVE(w)) {
        dead(w);
        return;
    }
    /* the test, which looks up the block for the target */
    {
        uint32_t x;

        if (is32(w, idx, &x)) {
            /* known: go there; the blocks for the others stay empty and are written nowhere */
            only = to[x < n ? x : n];
        } else if (n <= 3) {
            uint32_t b = from;

            for (i = 0; i < n; i++) {
                uint32_t next = i + 1 < n ? new_block(w, b) : to[n];

                emit(w, J_BRANCH, R_NONE, emit(w, J_ICMP, R_BOOL, idx, c32(w, i), JN_NONE, JCC_EQ, 0), JN_NONE, JN_NONE, 0, 0);
                if (stopped(w) || next == JN_NONE)
                    return;
                w->g->b.v[b].succ[0] = to[i];
                w->g->b.v[b].succ[1] = next;
                if (i + 1 < n)
                    enter_block(w, b = next);
            }
            if (n == 0)
                only = to[0];
        } else {
            tb = new_block(w, from);
            emit(w, J_BRANCH, R_NONE, emit(w, J_ICMP, R_BOOL, idx, c32(w, n), JN_NONE, JCC_B, 0), JN_NONE, JN_NONE, 0, 0);
            if (stopped(w))
                return;
            w->g->b.v[from].succ[0] = tb;
            w->g->b.v[from].succ[1] = to[n];
            enter_block(w, tb);
            all = w->g->pool.n;
            for (i = 0; i < n; i++)
                if (!push(w, &w->g->pool, to[i]))
                    return;
            emit(w, J_WTABLE, R_NONE, idx, JN_NONE, JN_NONE, all, (int)n);
        }
    }
    /* and those blocks, each once: they go on to the labels */
    for (i = 0; i < w->ctl.n - w->ctl0 && !stopped(w); i++) {
        Ctl *c = &w->ctl.v[w->ctl.n - 1 - i];

        if (c->mark != w->marks || (only != JN_NONE && c->tb != only))
            continue;
        if (only == JN_NONE)
            enter_block(w, c->tb);
        jump(w, c);                 /* a single target is reached from this block itself */
    }
    dead(w);
}

/* ---- functions ---- */

static void body(W *w);

/* The locals of a function: `args` are the first ones. */
static void locals(W *w, uint32_t f, const JWType *t, const uint32_t *args)
{
    uint32_t groups, i, n = t->np, k;
    JWRd q;

    (void)f;
    /* count first */
    q = w->r;
    groups = jw_u32(&q);
    for (i = 0; i < groups && q.err == NULL; i++) {
        uint32_t c = jw_u32(&q);

        if (q.err == NULL && c > JW_MAX_LOCALS - n) {
            jw_fail(&q, "too many locals");
            break;
        }
        n += c;
        jw_valtype(w->m, &q);
    }
    if (q.err != NULL) {
        w->r = q;
        return;
    }
    w->nloc = n;
    w->ltype = mem(w, (n + 1) * sizeof(JWVal));
    w->unset = NULL;
    if (w->ltype == NULL)
        return;
    memcpy(w->ltype, t->v, t->np * sizeof(JWVal));
    groups = jw_u32(&w->r);
    for (i = 0, k = t->np; i < groups; i++) {
        uint32_t c = jw_u32(&w->r);
        JWVal ty = jw_valtype(w->m, &w->r);

        if (jw_is_ref(ty) && (ty & JWR_NONNULL) && c != 0) {
            if (w->unset == NULL && (w->unset = mem(w, n)) == NULL)
                return;
            memset(w->unset + k, 1, c);
        }
        while (c-- > 0)
            w->ltype[k++] = ty;
    }
    if (!LIVE(w) || w->plain)
        return;
    if (w->loc0 + n > w->envcap) {
        uint32_t cap = (w->loc0 + n) * 2 + 16, *e = mem(w, cap * sizeof(uint32_t));
        uint8_t *ty = mem(w, cap);

        if (e == NULL || ty == NULL)
            return;
        if (w->loc0 != 0) {
            memcpy(e, w->env, w->loc0 * sizeof(uint32_t));
            memcpy(ty, w->envt, w->loc0);
        }
        w->env = e;
        w->envt = ty;
        w->envcap = cap;
    }
    for (i = 0; i < n; i++) {
        w->env[w->loc0 + i] = i < t->np ? args[i] : zero_of(w, w->ltype[i]);
        w->envt[w->loc0 + i] = (uint8_t)w->ltype[i];
    }
    w->nenv = w->loc0 + n;
}

static void open_function(W *w, const JWType *t)
{
    Ctl c;

    memset(&c, 0, sizeof(c));
    c.op = CT_FUNC;
    c.nr = t->nr;
    c.tr = c.tp = t->v + t->np;
    c.height = w->st.n;
    c.nset = w->set.n;
    c.nenv = w->nenv;
    c.live = (uint8_t)LIVE(w);
    c.other = c.header = JN_NONE;
    push(w, &w->ctl, c);
}

/* Build a small function of the module right here instead of calling it. */
static int inline_call(W *w, uint32_t f, const JWType *t, const uint32_t *args)
{
    const JWBody *b;
    struct { JWRd r; JWVal *ltype; uint8_t *unset; uint32_t nloc, loc0, ctl0, func; } old;
    uint32_t i, again = 0, at = w->placeat, up = w->placeup;

    if (!LIVE(w) || w->plain || f < w->m->nimpf || w->ninl >= JW_INL_DEPTH)
        return 0;
    b = &w->m->body[f - w->m->nimpf];
    if ((w->m->declared[f] & JWD_TRY) || b->len > JW_INL_BODY || w->inlined + b->len > JW_INL_TOTAL)
        return 0;
    /* a small function that calls itself does a few levels in one call */
    for (i = 0; i <= w->ninl; i++)
        again += w->in[i] == f;
    if (again > JW_INL_AGAIN || (again != 0 && (b->len > JW_INL_SELF || w->inlined > JW_INL_SELF_TOTAL)))
        return 0;
    w->inlined += b->len;
    w->in[++w->ninl] = f;
    old.r = w->r;
    old.ltype = w->ltype;
    old.unset = w->unset;
    old.nloc = w->nloc;
    old.loc0 = w->loc0;
    old.ctl0 = w->ctl0;
    old.func = w->func;
    if (w->g->notes)
        w->placeup = place_here(w);
    w->func = f;
    w->ctl0 = w->ctl.n;
    open_function(w, t);
    w->loc0 = w->nenv;
    w->r.p = w->r.start + b->off;
    w->r.end = w->r.p + b->len;
    if (!stopped(w))
        locals(w, f, t, args);
    if (!stopped(w))
        body(w);
    if (w->r.err != NULL)
        old.r.err = w->r.err, old.r.at = w->r.at, old.r.p = old.r.end;
    if (w->err != JWB_OK)
        old.r.p = old.r.end;
    w->r = old.r;
    w->ltype = old.ltype;
    w->unset = old.unset;
    w->nloc = old.nloc;
    w->loc0 = old.loc0;
    w->ctl0 = old.ctl0;
    w->func = old.func;
    w->place = 0;
    w->placeat = at;
    w->placeup = up;
    w->ninl--;
    return 1;
}

/* ---- instructions ---- */

static void numeric(W *w, uint32_t op)
{
    static const uint8_t icc[10] = { JCC_EQ, JCC_NE, JCC_LT, JCC_B, JCC_GT, JCC_A, JCC_LE, JCC_BE, JCC_GE, JCC_AE };
    static const uint8_t fcc[6] = { JCC_EQ, JCC_NE, JCC_LT, JCC_GT, JCC_LE, JCC_GE };
    static const uint16_t op32[] = { J_IADDW, J_ISUBW, J_IMULW, 0, 0, 0, 0, J_IAND, J_IOR, J_IXOR, J_ISHL, J_ISAR, J_ISHR };
    static const uint8_t op64[] = { JA_ADD, JA_SUB, JA_MUL, 0, 0, 0, 0, JA_AND, JA_OR, JA_XOR, JA_SHL, JA_SAR, JA_SHR };
    static const uint8_t f1[7] = { JWU_ABS, JWU_NEG, JWU_CEIL, JWU_FLOOR, JWU_TRUNC, JWU_NEAREST, JWU_SQRT };
    static const uint8_t f2[7] = { JWB_ADD, JWB_SUB, JWB_MUL, JWB_DIV, JWB_MIN, JWB_MAX, JWB_COPYSIGN };
    uint32_t a, b, k, v;
    uint64_t v64;
    int t;

    if (op == 0x45) {
        put(w, JWT_I32, eqz32(w, pop(w, JWT_I32)));
    } else if (op <= 0x4f) {
        b = pop(w, JWT_I32), a = pop(w, JWT_I32);
        put(w, JWT_I32, compare(w, J_ICMP, icc[op - 0x46], a, b));
    } else if (op == 0x50) {
        a = pop(w, JWT_I64);
        put(w, JWT_I32, compare(w, J_LCMP, JCC_EQ, a, c64(w, 0)));
    } else if (op <= 0x5a) {
        b = pop(w, JWT_I64), a = pop(w, JWT_I64);
        put(w, JWT_I32, compare(w, J_LCMP, icc[op - 0x51], a, b));
    } else if (op <= 0x66) {
        t = op <= 0x60 ? JWT_F32 : JWT_F64;
        b = pop(w, t), a = pop(w, t);
        put(w, JWT_I32, pure(w, J_FCMP, R_BOOL, a, b, JN_NONE, fcc[op - (t == JWT_F32 ? 0x5b : 0x61)], 0));
    } else if (op <= 0x8a) {
        int wide = op >= 0x79;

        k = op - (wide ? 0x79 : 0x67);
        t = wide ? JWT_I64 : JWT_I32;
        if (k < 3) {
            a = pop(w, t);
            put(w, t, un(w, k == 0 ? JWU_CLZ : k == 1 ? JWU_CTZ : JWU_POPCNT, rep_of(t), a));
            return;
        }
        k -= 3;
        b = pop(w, t), a = pop(w, t);
        if (stopped(w))
            return;
        if (k >= 3 && k <= 6)
            v = divide(w, (wide ? JWD_64 : 0) | (k & 1 ? 0 : JWD_U) | (k >= 5 ? JWD_REM : 0), a, b);
        else if (k >= 13)
            v = rotate(w, wide, k == 13, a, b);
        else
            v = wide ? bin64(w, op64[k], a, b) : bin32(w, op32[k], a, b);
        put(w, t, v);
    } else if (op <= 0xa6) {
        t = op <= 0x98 ? JWT_F32 : JWT_F64;
        k = op - (t == JWT_F32 ? 0x8b : 0x99);
        if (k < 7) {
            a = pop(w, t);
            put(w, t, un(w, f1[k], rep_of(t), a));
        } else {
            b = pop(w, t), a = pop(w, t);
            put(w, t, pure(w, J_WBI, rep_of(t), a, b, JN_NONE, f2[k - 7], 0));
        }
    } else {
        switch (op) {
        case 0xa7:                              /* i32.wrap_i64 */
            a = pop(w, JWT_I64);
            put(w, JWT_I32, narrow(w, a));
            break;
        case 0xa8: case 0xa9: case 0xaa: case 0xab: case 0xae: case 0xaf: case 0xb0: case 0xb1: {       /* trunc */
            int wide = op >= 0xae, u;

            k = op - (wide ? 0xae : 0xa8);
            u = (int)(k & 1);
            a = pop(w, k < 2 ? JWT_F32 : JWT_F64);
            w->barrier++;
            emit(w, J_WCHKF, R_NONE, a, JN_NONE, JN_NONE, (uint32_t)(u | wide << 1), 0);
            put(w, wide ? JWT_I64 : JWT_I32, un(w, JWU_F2I + u + 2 * wide, wide ? R_PTR : R_I32, a));
            break;
        }
        case 0xac:                              /* i64.extend_i32_s */
            a = pop(w, JWT_I32);
            put(w, JWT_I64, is32(w, a, &v) ? c64(w, (uint64_t)(int64_t)(int32_t)v) : pure(w, J_LEXT, R_PTR, a, JN_NONE, JN_NONE, 1, 0));
            break;
        case 0xad:                              /* i64.extend_i32_u: every 32-bit value has a clear upper half */
            a = pop(w, JWT_I32);
            put(w, JWT_I64, is32(w, a, &v) ? c64(w, v) : a);
            break;
        case 0xb2: case 0xb3: case 0xb4: case 0xb5: case 0xb7: case 0xb8: case 0xb9: case 0xba:         /* convert */
            t = op <= 0xb5 ? JWT_F32 : JWT_F64;
            k = op - (t == JWT_F32 ? 0xb2 : 0xb7);
            a = pop(w, k < 2 ? JWT_I32 : JWT_I64);
            put(w, t, un(w, JWU_I2F + (int)k, rep_of(t), a));
            break;
        case 0xb6: put(w, JWT_F32, un(w, JWU_FCVT, R_F32, pop(w, JWT_F64))); break;
        case 0xbb: put(w, JWT_F64, un(w, JWU_FCVT, R_F64, pop(w, JWT_F32))); break;
        case 0xbc: put(w, JWT_I32, un(w, JWU_BITS, R_I32, pop(w, JWT_F32))); break;
        case 0xbd: put(w, JWT_I64, un(w, JWU_BITS, R_PTR, pop(w, JWT_F64))); break;
        case 0xbe:
            a = pop(w, JWT_I32);
            put(w, JWT_F32, is32(w, a, &v) ? cwide(w, J_CONST_F64, R_F32, v) : un(w, JWU_BITS, R_F32, a));
            break;
        case 0xbf:
            a = pop(w, JWT_I64);
            put(w, JWT_F64, is64(w, a, &v64) ? cwide(w, J_CONST_F64, R_F64, v64) : un(w, JWU_BITS, R_F64, a));
            break;
        case 0xc0: put(w, JWT_I32, un(w, JWU_SX8, R_I32, pop(w, JWT_I32))); break;
        case 0xc1: put(w, JWT_I32, un(w, JWU_SX16, R_I32, pop(w, JWT_I32))); break;
        case 0xc2: put(w, JWT_I64, un(w, JWU_SX8, R_PTR, pop(w, JWT_I64))); break;
        case 0xc3: put(w, JWT_I64, un(w, JWU_SX16, R_PTR, pop(w, JWT_I64))); break;
        default:                                /* i64.extend32_s */
            a = pop(w, JWT_I64);
            put(w, JWT_I64, pure(w, J_LEXT, R_PTR, a, JN_NONE, JN_NONE, 1, 0));
            break;
        }
    }
}

static int data_arg(W *w, uint32_t i)
{
    if (stopped(w))
        return 0;
    if (!w->m->has_count)
        bad(w, "data count section required");
    else if (i >= w->m->ndatas)
        bad(w, "unknown data segment");
    return !stopped(w);
}
static int elem_arg(W *w, uint32_t i)
{
    if (!stopped(w) && i >= w->m->nelems)
        bad(w, "unknown elem segment");
    return !stopped(w);
}
static int memory_arg(W *w)
{
    w->mem = jw_u32(&w->r);
    if (stopped(w))
        return 0;
    if (w->mem >= w->m->nmems)
        bad(w, "unknown memory");
    return !stopped(w);
}

/* The number to copy has 64 bits only when both sides have. */
static void copy_args(W *w, const JWLimits *to, const JWLimits *from, int trap, uint32_t *a, uint32_t *b, uint32_t *c)
{
    *c = pop_index(w, to->wide ? from : to, trap);
    *b = pop_index(w, from, trap);
    *a = pop_index(w, to, trap);
}

/* An atomic operation as one instruction; JN_NONE when the address is a number that is not aligned. */
static uint32_t atomic_node(W *w, int op, int log, int rep, uint32_t a, uint32_t off, uint32_t v, uint32_t v2)
{
    uint32_t i, p, mask = (1u << log) - 1;

    w->checked = 1;
    i = address(w, a, &off, 1u << log);
    w->checked = 0;
    if (i == JN_NONE && (off & mask) != 0)
        return JN_NONE;
    if (i != JN_NONE && mask != 0)
        trap_if(w, JCC_NE, 1, bin64(w, JA_AND, off & mask ? bin64(w, JA_ADD, i, c64(w, off)) : i, c64(w, mask)), c64(w, 0), JWTR_UNALIGNED);
    p = mem_base(w);
    if (i != JN_NONE)
        p = bin64(w, JA_ADD, p, i);
    if (off != 0)
        p = bin64(w, JA_ADD, p, c64(w, off));
    w->barrier++;
    return emit(w, J_WAT, rep, p, v, v2, 0, op | log << 4);
}

/* What is behind the prefix 0xfe. */
static void atomic(W *w)
{
    uint32_t op = jw_u32(&w->r), log, off, a, v = JN_NONE, v2 = JN_NONE, what, r;
    int t;

    if (stopped(w))
        return;
    if (op == JWA_FENCE) {
        if (jw_u8(&w->r) != 0)
            bad(w, "zero byte expected");
        else
            w->barrier++, emit(w, J_WAT, R_NONE, JN_NONE, JN_NONE, JN_NONE, 0, JWAT_FENCE);
        return;
    }
    if (op >= JWA_END || (op > JWA_FENCE && op < JWA_LOAD)) {
        bad(w, "unknown atomic operation");
        return;
    }
    log = (uint32_t)jw_atomic_log(op);
    t = jw_atomic_wide(op) ? JWT_I64 : JWT_I32;
    off = memarg(w, log, 1);
    if (stopped(w))
        return;
    if (op == JWA_WAIT32 || op == JWA_WAIT64)
        v2 = pop(w, JWT_I64);
    else if (op >= JWA_CMPXCHG)
        v2 = pop(w, t);
    if (op < JWA_LOAD || op >= JWA_STORE)
        v = pop(w, t);
    a = pop_index(w, &w->m->mems[w->mem], JWTR_MEMORY);
    if (stopped(w))
        return;
    if (op >= JWA_LOAD && LIVE(w)) {
        int rep = op >= JWA_STORE && op < JWA_ADD ? R_NONE : t == JWT_I64 ? R_PTR : R_I32;

        r = atomic_node(w, (int)(op - JWA_LOAD) / 7, (int)log, rep, a, off, v, v2);
        if (r != JN_NONE || stopped(w)) {
            if (rep != R_NONE)
                put(w, t, r);
            return;
        }
    }
    what = c32(w, op | w->mem << 8);
    if (LIVE(w) && a != JN_NONE) {
        uint32_t c;

        a = bin64(w, JA_ADD, is32(w, a, &c) ? c64(w, c) : a, c64(w, off));
    }
    r = helper(w, op == JWA_WAIT32 || op == JWA_WAIT64 ? JWH_WAIT : JWH_ATOMIC, op >= JWA_STORE && op < JWA_ADD ? R_NONE : t == JWT_I64 && op >= JWA_LOAD ? R_PTR : R_I32,
               op == JWA_WAIT32 || op == JWA_WAIT64 || op >= JWA_CMPXCHG ? 4 : op >= JWA_LOAD && op < JWA_STORE ? 2 : 3, what, a, v, v2);
    if (op < JWA_STORE || op >= JWA_ADD)
        put(w, op < JWA_LOAD ? JWT_I32 : t, r);
}

static void prefixed(W *w)
{
    uint32_t op = jw_u32(&w->r), a, b, c, i, j;
    const JWLimits *l;
    JWVal t;

    if (stopped(w))
        return;
    if (op < 8) {
        int wide = op >= 4;

        a = pop(w, op & 2 ? JWT_F64 : JWT_F32);
        put(w, wide ? JWT_I64 : JWT_I32, un(w, JWU_SAT + (int)(op & 1) + 2 * wide, wide ? R_PTR : R_I32, a));
        return;
    }
    switch (op) {
    case 8:                                     /* memory.init */
        i = jw_u32(&w->r);
        if (!memory_arg(w) || !data_arg(w, i))
            return;
        c = pop(w, JWT_I32), b = pop(w, JWT_I32), a = pop_index(w, &w->m->mems[w->mem], JWTR_MEMORY);
        helper(w, JWH_MEM_INIT, R_NONE, 4, c64(w, (uint64_t)w->mem << 32 | i), a, b, c);
        break;
    case 9:
        i = jw_u32(&w->r);
        if (data_arg(w, i))
            helper(w, JWH_DATA_DROP, R_NONE, 1, c32(w, i), 0, 0, 0);
        break;
    case 10:                                    /* memory.copy */
        if (!memory_arg(w))
            return;
        i = w->mem;
        if (!memory_arg(w))
            return;
        copy_args(w, &w->m->mems[i], &w->m->mems[w->mem], JWTR_MEMORY, &a, &b, &c);
        helper(w, JWH_MEM_COPY, R_NONE, 4, a, b, c, c32(w, i << 16 | w->mem));
        break;
    case 11:                                    /* memory.fill */
        if (!memory_arg(w))
            return;
        l = &w->m->mems[w->mem];
        c = pop_index(w, l, JWTR_MEMORY), b = pop(w, JWT_I32), a = pop_index(w, l, JWTR_MEMORY);
        helper(w, JWH_MEM_FILL, R_NONE, 4, a, b, c, c32(w, w->mem));
        break;
    case 12:                                    /* table.init */
        i = jw_u32(&w->r);
        j = jw_u32(&w->r);
        if (!table_arg(w, j) || !elem_arg(w, i))
            return;
        if (!jw_sub(w->m, w->m->elems[i].type, w->m->tables[j].type)) {
            bad(w, "type mismatch between a table and its elements");
            return;
        }
        c = pop(w, JWT_I32), b = pop(w, JWT_I32), a = pop_index(w, &w->m->tables[j].lim, JWTR_TABLE_ACCESS);
        changes(w, j);
        changes(w, i);
        helper(w, JWH_TAB_INIT, R_NONE, 4, c64(w, (uint64_t)i << 32 | j), a, b, c);
        break;
    case 13:
        i = jw_u32(&w->r);
        if (elem_arg(w, i))
            helper(w, JWH_ELEM_DROP, R_NONE, 1, c32(w, i), 0, 0, 0);
        break;
    case 14:                                    /* table.copy: to i, from j */
        i = jw_u32(&w->r);
        j = jw_u32(&w->r);
        if (!table_arg(w, i) || !table_arg(w, j))
            return;
        if (!jw_sub(w->m, w->m->tables[j].type, w->m->tables[i].type)) {
            bad(w, "type mismatch between two tables");
            return;
        }
        copy_args(w, &w->m->tables[i].lim, &w->m->tables[j].lim, JWTR_TABLE_ACCESS, &a, &b, &c);
        changes(w, j);
        changes(w, i);
        helper(w, JWH_TAB_COPY, R_NONE, 4, c64(w, (uint64_t)j << 32 | i), a, b, c);
        break;
    case 15:                                    /* table.grow */
        i = jw_u32(&w->r);
        if (!table_arg(w, i))
            return;
        l = &w->m->tables[i].lim;
        b = pop_index(w, l, -1), a = pop(w, w->m->tables[i].type);
        changes(w, i);
        put_size(w, l, helper(w, JWH_TAB_GROW, R_I32, 3, c32(w, i), a, b, 0), 1);
        break;
    case 16:
        i = jw_u32(&w->r);
        if (table_arg(w, i))
            put_size(w, &w->m->tables[i].lim, table_size(w, i), 0);
        break;
    case 17:                                    /* table.fill */
        i = jw_u32(&w->r);
        if (!table_arg(w, i))
            return;
        t = w->m->tables[i].type;
        l = &w->m->tables[i].lim;
        c = pop_index(w, l, JWTR_TABLE_ACCESS), b = pop(w, t), a = pop_index(w, l, JWTR_TABLE_ACCESS);
        changes(w, i);
        helper(w, JWH_TAB_FILL, R_NONE, 4, c32(w, i), a, b, c);
        break;
    default:
        bad(w, "unknown opcode");
        break;
    }
}

#if QJS_WASM_SIMD
#include "quickjs-wasm-vec.inc"
#endif

#if QJS_WASM_GC
#include "quickjs-wasm-gc.inc"
#endif

/* ---- exceptions ---- */

static const JWType *tag_type(W *w, uint32_t i)
{
    if (!stopped(w) && i >= w->m->ntags)
        bad(w, "unknown tag");
    return stopped(w) ? NULL : &w->m->types[w->m->tags[i]];
}

static void throw_op(W *w)
{
    uint32_t tag = jw_u32(&w->r), p, i, *v;
    const JWType *t = tag_type(w, tag);

    if (t == NULL || (v = mem(w, (t->np + 1) * sizeof(*v))) == NULL)
        return;
    for (i = t->np; i-- > 0;)
        v[i] = pop(w, t->v[i]);
    if (LIVE(w)) {
        if (t->np != 0) {
            p = fixed(w, offsetof(JWInstance, results), JWM_64, R_PTR);
            for (i = 0; i < t->np; i++)
                emit(w, J_WST, R_NONE, p, v[i], JN_NONE, 16 * i, kind_of(t->v[i]));
        }
        helper(w, JWH_THROW, R_NONE, 1, c32(w, tag), 0, 0, 0);
        no_return(w);
    }
    dead(w);
}

/* A block starts that catches. A function with one is never part of another function. */
static void open_try(W *w, int op)
{
    uint32_t no, pad, from;
    Ctl *c;

    open_block(w, op);
    if (stopped(w))
        return;
    c = top(w);
    c->unit = 2 * w->units++;
    if (!LIVE(w))
        return;
    if (!w->catches) {
        w->m->declared[w->func] |= JWD_TRY;
        give_up(w, JWB_SAME);
        return;
    }
    need_unit(w, c->unit);
    no = call_node(w, JWC_TRY, 0, 0, R_I32, 0, NULL);
    pad = w->g->wcalls.n;
    from = w->cur;
    if (split(w, compare(w, J_ICMP, JCC_EQ, no, c32(w, 0)), &no) == JN_NONE)
        return;
    at(w, w->g->b.v[from].last)->aux = pad;
    c->other = no;
    c->pad = pad;
}

static void try_table(W *w)
{
    uint32_t n, i, k;

    open_try(w, CT_TABLE);
    if (stopped(w))
        return;
    top(w)->clauses = w->r;
    n = jw_u32(&w->r);
    while (n-- > 0 && !stopped(w)) {
        uint32_t kind = jw_u8(&w->r), d;
        const JWType *t = NULL;
        const JWVal *to;
        Ctl *c;

        if (!stopped(w) && kind > 3)
            bad(w, "malformed catch clause");
        if (kind < 2 && (t = tag_type(w, jw_u32(&w->r))) == NULL)
            return;
        /* the labels are the ones around the block */
        d = jw_u32(&w->r);
        c = label(w, d == UINT32_MAX ? d : d + 1);
        if (c == NULL)
            return;
        k = t != NULL ? t->np : 0;
        i = kind & 1;
        to = c->op == CT_LOOP ? c->tp : c->tr;
        if ((c->op == CT_LOOP ? c->np : c->nr) != k + i || (k != 0 && !jw_subs(w->m, k, t->v, to)) || (i && !jw_sub(w->m, JWT_EXNREF | JWR_NONNULL, to[k])))
            bad(w, "type mismatch: a catch clause and its label");
    }
}

/* `catch` and `catch_all`: what is behind them runs only when the body has thrown. */
static void catch_op(W *w, int op)
{
    const JWType *t = NULL;
    Ctl *c;
    uint32_t i, tag = 0, v;

    if (op == CT_CATCH && (t = tag_type(w, tag = jw_u32(&w->r))) == NULL)
        return;
    c = top(w);
    if (c->op != CT_TRY && c->op != CT_CATCH) {
        bad(w, "catch must follow a try");
        return;
    }
    check_results(w, c);
    if (stopped(w))
        return;
    edge_to(w, c);
    w->st.n = w->sv.n = c->height;
    c->op = (uint8_t)op;
    c->unreach = 0;
    c->pad = 0;
    w->nenv = c->nenv;
    w->live = 0;
    if (c->other != JN_NONE && GEN(w)) {
        w->live = 1;
        enter_block(w, c->other);
        v = caught(w, t, tag, 1, &c->other);
        frame_set(w, UNIT(c->unit) + U_EXN, JWT_EXNREF, v);
        return;
    }
    for (i = 0; t != NULL && i < t->np; i++)
        put(w, t->v[i], JN_NONE);
}

static void delegate(W *w)
{
    uint32_t d = jw_u32(&w->r);

    if (stopped(w))
        return;
    if (top(w)->op != CT_TRY)
        bad(w, "delegate must follow a try");
    else if (label(w, d == UINT32_MAX ? d : d + 1) != NULL && (check_results(w, top(w)), !stopped(w)))
        end_try(w, w->ctl.n - 1 - d);
}

static void rethrow(W *w)
{
    Ctl *c = label(w, jw_u32(&w->r));

    if (c != NULL && c->op != CT_CATCH && c->op != CT_CATCH_ALL)
        bad(w, "rethrow needs the label of a catch");
    if (stopped(w))
        return;
    if (LIVE(w)) {
        helper(w, JWH_THROW_REF, R_NONE, 1, frame_get(w, UNIT(c->unit) + U_EXN, JWT_EXNREF), 0, 0, 0);
        no_return(w);
    }
    dead(w);
}

/* The instructions of a function up to the `end` that closes it. */
static void body(W *w)
{
    static const struct { uint8_t t, kind, log; } acc[] = {
        { JWT_I32, JWM_32, 2 }, { JWT_I64, JWM_64, 3 }, { JWT_F32, JWM_F32, 2 }, { JWT_F64, JWM_F64, 3 },
        { JWT_I32, JWM_8S, 0 }, { JWT_I32, JWM_8U, 0 }, { JWT_I32, JWM_16S, 1 }, { JWT_I32, JWM_16U, 1 },
        { JWT_I64, JWM_8L, 0 }, { JWT_I64, JWM_8U, 0 }, { JWT_I64, JWM_16L, 1 }, { JWT_I64, JWM_16U, 1 }, { JWT_I64, JWM_32L, 2 }, { JWT_I64, JWM_32, 2 },
        { JWT_I32, JWM_32, 2 }, { JWT_I64, JWM_64, 3 }, { JWT_F32, JWM_F32, 2 }, { JWT_F64, JWM_F64, 3 },
        { JWT_I32, JWM_8U, 0 }, { JWT_I32, JWM_16U, 1 }, { JWT_I64, JWM_8U, 0 }, { JWT_I64, JWM_16U, 1 }, { JWT_I64, JWM_32, 2 },
    };

    while (!stopped(w)) {
        const uint8_t *p = w->r.p;
        uint32_t op = jw_u8(&w->r), i, a, b, c;
        uint64_t v64;
        JWVal t, t2;
        Ctl *k;

        if (stopped(w))
            return;
        w->place = 0;
        w->placeat = (uint32_t)(p - w->r.start);
        if ((op == 0x12 || op == 0x13 || op == 0x15) && w->ctl0 != 0)
            w->place = w->placeup;      /* the call that returns for the function takes its place */
        if (op >= 0x28 && op <= 0x35) {
            load(w, acc[op - 0x28].t, acc[op - 0x28].kind, acc[op - 0x28].log);
            continue;
        }
        if (op >= 0x36 && op <= 0x3e) {
            store(w, acc[op - 0x28].t, acc[op - 0x28].kind, acc[op - 0x28].log);
            continue;
        }
        if (op >= 0x45 && op <= 0xc4) {
            numeric(w, op);
            continue;
        }
        switch (op) {
        case 0x00:
            w->barrier++;
            emit(w, J_WTRAP, R_NONE, JN_NONE, JN_NONE, JN_NONE, JWTR_UNREACHABLE, 0);
            dead(w);
            break;
        case 0x01: break;
        case 0x02: open_block(w, CT_BLOCK); break;
        case 0x03:
            open_loop(w);
            break;
        case 0x04:
            if_op(w);
            break;
        case 0x05:
            else_op(w);
            break;
        case 0x06: open_try(w, CT_TRY); break;
        case 0x07: catch_op(w, CT_CATCH); break;
        case 0x08: throw_op(w); break;
        case 0x09: rethrow(w); break;
        case 0x0a:
            a = pop(w, JWT_EXNREF);
            if (LIVE(w)) {
                helper(w, JWH_THROW_REF, R_NONE, 1, a, 0, 0, 0);
                no_return(w);
            }
            dead(w);
            break;
        case 0x18: delegate(w); break;
        case 0x19: catch_op(w, CT_CATCH_ALL); break;
        case 0x1f: try_table(w); break;
        case 0x0b:
            if (w->ctl.n - 1 != w->ctl0) {
                end_op(w);
                break;
            }
            /* the end of the function */
            check_results(w, top(w));
            if (stopped(w))
                return;
            if (w->r.p != w->r.end) {
                bad(w, "operators remaining after the end of the function");
                return;
            }
            if (w->ctl0 != 0) {
                end_op(w);
            } else {
                return_op(w);
                w->ctl.n--;
            }
            return;
        case 0x0c:
            k = label(w, jw_u32(&w->r));
            if (k == NULL)
                return;
            check_label(w, k);
            if (stopped(w))
                return;
            jump(w, k);
            dead(w);
            break;
        case 0x0d: br_if(w); break;
        case 0x0e: br_table(w); break;
        case 0x0f:
            k = &w->ctl.v[w->ctl0];
            check_label(w, k);
            if (stopped(w))
                return;
            return_op(w);
            dead(w);
            break;
        case 0x10: case 0x12: call(w, jw_u32(&w->r), op == 0x12); break;
        case 0x11: case 0x13: call_indirect(w, op == 0x13); break;
        case 0x1a: take(w, JWT_ANY, NULL); break;
        case 0x1b:
            c = pop(w, JWT_I32);
            b = take(w, JWT_ANY, &t);
            a = take(w, JWT_ANY, &t2);
            if (stopped(w))
                return;
            if (t == JWT_ANY)
                t = t2;
            if ((t2 != JWT_ANY && t != t2) || jw_is_ref(t)) {
                bad(w, "type mismatch in a select");
                return;
            }
            put(w, t, t == JWT_ANY ? JN_NONE : select_op(w, t, c, a, b));
            break;
        case 0x1c:
            i = jw_u32(&w->r);
            t = jw_valtype(w->m, &w->r);
            if (stopped(w))
                return;
            if (i != 1) {
                bad(w, "invalid result arity");
                return;
            }
            c = pop(w, JWT_I32), b = pop(w, t), a = pop(w, t);
            put(w, t, select_op(w, t, c, a, b));
            break;
        case 0x20: case 0x21: case 0x22:
            i = jw_u32(&w->r);
            if (stopped(w))
                return;
            if (i >= w->nloc) {
                bad(w, "unknown local");
                return;
            }
            if (op == 0x20) {
                if (w->unset != NULL && w->unset[i])
                    bad(w, "a local is read before it is set");
                put(w, w->ltype[i], get_local(w, i));
                break;
            }
            if (w->unset != NULL && w->unset[i]) {
                w->unset[i] = 0;
                push(w, &w->set, i);
            }
            a = pop(w, w->ltype[i]);
            if (stopped(w))
                return;
            set_local(w, i, a);
            if (op == 0x22)
                put(w, w->ltype[i], a);
            break;
        case 0x23: global_op(w, 0); break;
        case 0x24: global_op(w, 1); break;
        case 0x25:                              /* table.get */
            i = jw_u32(&w->r);
            if (!table_arg(w, i))
                return;
            a = pop_index(w, &w->m->tables[i].lim, JWTR_TABLE);
            put(w, w->m->tables[i].type, entry(w, i, a, JWTR_TABLE));
            break;
        case 0x26:
            i = jw_u32(&w->r);
            if (!table_arg(w, i))
                return;
            b = pop(w, w->m->tables[i].type), a = pop_index(w, &w->m->tables[i].lim, JWTR_TABLE);
            changes(w, i);
            helper(w, JWH_TAB_SET, R_NONE, 3, c32(w, i), a, b, 0);
            break;
        case 0x3f:
            if (!memory_arg(w))
                return;
            if (w->m->mems[w->mem].threads)     /* another thread may have made it larger since it was read last, also in a loop without calls */
                w->barrier++, emit(w, J_WAT, R_NONE, JN_NONE, JN_NONE, JN_NONE, 0, JWAT_FENCE);
            put_size(w, &w->m->mems[w->mem], bin64(w, JA_SHR, field(w, jw_off_mem(w->m, w->mem) + offsetof(JWMemRef, size), JWM_64, R_PTR), c64(w, 16)), 0);
            break;
        case 0x40:
            if (!memory_arg(w))
                return;
            a = pop_index(w, &w->m->mems[w->mem], -1);
            put_size(w, &w->m->mems[w->mem], helper(w, JWH_MEM_GROW, R_I32, 2, a, c32(w, w->mem), 0, 0), 1);
            break;
        case 0x41: put(w, JWT_I32, c32(w, (uint32_t)jw_s32(&w->r))); break;
        case 0x42: put(w, JWT_I64, c64(w, (uint64_t)jw_s64(&w->r))); break;
        case 0x43: case 0x44: {
            const uint8_t *q = jw_take(&w->r, op == 0x43 ? 4 : 8);

            v64 = 0;
            if (q == NULL)
                return;
            memcpy(&v64, q, op == 0x43 ? 4 : 8);
            put(w, op == 0x43 ? JWT_F32 : JWT_F64, cwide(w, J_CONST_F64, op == 0x43 ? R_F32 : R_F64, v64));
            break;
        }
        case 0xd0:                              /* ref.null */
            t = jw_heaptype(w->m, &w->r);
            put(w, t, zero_of(w, t));
            break;
        case 0xd1:
            a = pop_ref(w, &t);
            put(w, JWT_I32, is_null(w, t, a, JCC_EQ));
            break;
        case 0xd4:                              /* ref.as_non_null */
            a = pop_ref(w, &t);
            if (LIVE(w) && !(t & JWR_NONNULL))
                trap_if(w, JCC_EQ, 1, a, zero_of(w, t), JWTR_NULL);
            put(w, t | JWR_NONNULL * (t != JWT_REF), a);
            break;
        case 0xd5: br_on_null(w); break;
        case 0xd6: br_on_non_null(w); break;
        case 0x14: case 0x15: call_ref_op(w, op == 0x15); break;
        case 0xd2:                              /* ref.func */
            i = jw_u32(&w->r);
            if (stopped(w))
                return;
            if (i >= w->m->nfuncs) {
                bad(w, "unknown function");
                return;
            }
            if (!(w->m->declared[i] & JWD_REF)) {
                bad(w, "undeclared function reference");
                return;
            }
            put(w, jw_ref_to(w->m, w->m->ftype[i]), i < w->m->nimpf ? helper(w, JWH_REF_FUNC, R_PTR, 1, c32(w, i), 0, 0, 0) :
                                                  pure(w, J_WADDR, R_PTR, JN_NONE, JN_NONE, JN_NONE, jw_off_func(i), 0));
            break;
        case 0xfc: prefixed(w); break;
        case 0xfe: atomic(w); break;
#if QJS_WASM_GC
        case 0xfb: gc_op(w); break;
        case 0xd3:                              /* ref.eq */
            b = pop(w, JWT_EQREF), a = pop(w, JWT_EQREF);
            put(w, JWT_I32, LIVE(w) ? compare(w, J_LCMP, JCC_EQ, a, b) : JN_NONE);
            break;
#endif
#if QJS_WASM_SIMD
        case 0xfd: simd(w); break;
#endif
        default:
            w->r.p = p;
            bad(w, op == 0xfd ? "SIMD is not supported" :
                   op == 0xfb || op == 0xd3 ?
                   "GC types are not supported" : "unknown opcode");
            return;
        }
    }
}

int jw_build(JWComp *c, uint32_t f, int plain, int direct, JGraph *g, JWRd *r)
{
    W *w = jj_alloc(&c->a, sizeof(*w));
    const JWModule *m = c->m;
    const JWBody *b = &m->body[f];
    const JWType *t = &m->types[m->ftype[m->nimpf + f]];
    uint32_t *args = NULL, i, ng = 0, nf = 0, ns = 0;

    memset(r, 0, sizeof(*r));
    if (w == NULL)
        return JWB_MEMORY;
#if QJS_WASM_INTERPRET
    g = NULL;
#endif
    w->c = c;
    w->m = m;
    w->g = g;
    w->a = &c->a;
    w->gen = w->live = g != NULL;
    w->plain = plain;
    w->direct = direct;
    w->tries = UINT32_MAX;
    w->catches = plain && g != NULL && (m->declared[m->nimpf + f] & JWD_TRY);
    w->func = w->in[0] = m->nimpf + f;
    w->base = JN_NONE;
    w->r.start = m->bytes;
    w->r.p = m->bytes + b->off;
    w->r.end = w->r.p + b->len;
    if (g != NULL) {
        for (i = 0; i < t->np; i++)
            if (jw_is_fp(t->v[i]) ? nf++ >= 8 : ng++ >= JJ_NARG_REGS)
                g->wargs += t->v[i] == JWT_V128 ? 2 : 1;
        g->wargs = (g->wargs + 1) & ~1u;
        ng = nf = 0;
        w->tab = jj_alloc(w->a, HASH * sizeof(uint32_t));
        args = jj_alloc(w->a, (t->np + 1) * sizeof(uint32_t));
        if (w->tab == NULL || args == NULL)
            return JWB_MEMORY;
        memset(w->tab, 0xff, HASH * sizeof(uint32_t));
        enter_block(w, new_block(w, JN_NONE));
        for (i = 0; i < t->np; i++) {
            int fp = jw_is_fp(t->v[i]);

            /* the ones in registers first: they have to follow each other */
            args[i] = JN_NONE;
            if (fp ? nf < 8 : ng < JJ_NARG_REGS)
                args[i] = emit(w, J_LPARAM, rep_of(t->v[i]), JN_NONE, JN_NONE, JN_NONE, fp ? nf++ : ng++, 0);
        }
        w->entry = emit(w, J_NOP, R_NONE, JN_NONE, JN_NONE, JN_NONE, 0, 0);
        for (i = 0; i < t->np; i++)
            if (args[i] == JN_NONE) {
                args[i] = emit(w, J_WPARG, rep_of(t->v[i]), JN_NONE, JN_NONE, JN_NONE, ns, kind_of(t->v[i]));
                ns += t->v[i] == JWT_V128 ? 2 : 1;
            }
    }
    open_function(w, t);
    if (!stopped(w))
        locals(w, w->func, t, args);
    if (!stopped(w) && LIVE(w) && plain) {
        for (i = 0; i < w->nloc; i++)
            w->pairs |= w->ltype[i] == JWT_V128;
        w->extra = w->nloc << w->pairs;
        for (i = 0; i < w->nloc; i++)
            set_local(w, i, i < t->np ? args[i] : zero_of(w, w->ltype[i]));
    }
    if (!stopped(w))
        body(w);
    *r = w->r;
    if (w->r.err != NULL)
        return JWB_INVALID;
    if (w->err != JWB_OK)
        return w->err;
    if (g != NULL && w->calls) {
        /* so that a function that only calls itself can be stopped */
        uint32_t n;

        w->cur = 0;
        w->gen = 1;
        n = make(w, J_WPOLL, R_NONE, JN_NONE, JN_NONE, JN_NONE, 0, 0);
        if (n == JN_NONE)
            return w->err;
        at(w, n)->next = at(w, w->entry)->next;
        at(w, w->entry)->next = n;
        if (g->b.v[0].last == w->entry)
            g->b.v[0].last = n;
    }
    if (g != NULL) {
        if (plain)
            g->wlocals = w->extra + UNIT(w->unit);
        g->wcatches = w->catches;
        g->wleaves = w->leaves;
        g->wcallsany = w->calls;
    }
    return JWB_OK;
}

#if QJS_WASM_SIMD && !QJS_WASM_INTERPRET
#include "quickjs-wasm-loop.inc"
#endif
#endif /* QJS_WASM */
