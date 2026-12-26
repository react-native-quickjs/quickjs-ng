/*
 * JIT for the register VM: counting loops over arrays, several elements at a time.
 *
 * A loop qualifies when it is one block behind its test `i < n`, `i` goes up by one, and everything in it is a load or a store of numbers at an
 * index that goes up with `i`, arithmetic on what was loaded, or a sum of ints carried from turn to turn (the order in which doubles are
 * added can be seen in the result). A second loop that does the same with vectors is put in front of it. It stops when fewer elements are
 * left than it takes at once, and the loop as it was does those, so nothing here has to be exact about the end.
 *
 * A vector holds four ints, or two doubles when the loop computes with any; ints are then in its lower half. Smaller elements are widened
 * when they are loaded and cut when they are stored. What the loop needs to be true is tested in front of it, and when it is not, only the
 * loop as it was runs: that arrays which are written lie apart from the others, and that sums whose overflow would be seen cannot overflow.
 * A double that does not fit an int when it is cut to one ends the loop with vectors in the turn that finds it, before anything is stored.
 */
#include "quickjs-jit.h"

#if QJS_JIT
#include "quickjs-jit-asm.h"

#define VEC_UNROLL 2
#define VEC_MAX_LIVE 12             /* there is no place in memory for a vector, so all of them have to fit in registers */
#define VEC_MAX_BODY 32
#define VEC_MAX_PHIS 5
#define VEC_MAX_MEM 10
#define VEC_MAX_TESTS 14
#define VEC_NEAR (1 << 30)          /* a value from outside whose size matters is tested to be this small */

#define countof(a) (sizeof(a) / sizeof((a)[0]))

typedef struct VMem {
    uint32_t node, elems, val;      /* val: what is stored */
    uint32_t inv, phi;              /* the index is phi + inv + off, inv may be missing */
    int32_t off;                    /* in bytes, that of the instruction included */
    uint32_t base;                  /* where the element of i == 0 would be */
    uint8_t kind, sh, st, sat;
} VMem;

typedef struct Vec {
    JGraph *g;
    uint32_t h, b, out, enter;      /* the test, the body, where the test goes at the end, and the block that jumps to the test first */
    uint32_t kin, klatch;           /* which predecessor of the test is which */
    uint32_t i, n, start;           /* the counter, its limit, its first value */
    int lanes;                      /* 2: there are doubles; else 4 */
    uint32_t red[VEC_MAX_PHIS], next[VEC_MAX_PHIS];
    uint8_t rop[VEC_MAX_PHIS];
    int64_t most[VEC_MAX_PHIS];     /* of a sum whose overflow is seen: how much one turn adds at most; or 0 */
    uint32_t nred;
    uint32_t ind[VEC_MAX_PHIS];     /* what goes up by a constant, the counter among them */
    int32_t by[VEC_MAX_PHIS];
    uint32_t nind;
    uint32_t body[VEC_MAX_BODY], nbody;
    int64_t lo[VEC_MAX_BODY], hi[VEC_MAX_BODY];     /* what an int of the body can be */
    uint32_t far[VEC_MAX_BODY];     /* bits of `inv`: those which are taken to be small for that */
    uint32_t to[VEC_MAX_BODY][VEC_UNROLL];
    uint32_t inv[10], invto[10], ninv, small;       /* small: bits of `inv` that have to be tested */
    VMem mem[VEC_MAX_MEM];
    uint32_t nmem, nstore;
    uint32_t bad[4], nbad;          /* doubles that are cut to ints */
    uint32_t cur;                   /* where nodes are put */
} Vec;

static const uint8_t kind_shift[] = { 0, 0, 0, 1, 1, 2, 2, 2, 3 };     /* TA_* */

static uint32_t put_node(Vec *v, int op, int rep, uint32_t a, uint32_t b, uint32_t c, uint32_t aux)
{
    JGraph *g = v->g;
    JNode n;
    JBlock *bl = &g->b.v[v->cur];
    uint32_t id = g->n.n;

    memset(&n, 0, sizeof(n));
    n.op = (uint16_t)op;
    n.rep = (uint8_t)rep;
    n.type = rep == R_I32 ? JT_INT : 0;
    n.block = (uint16_t)v->cur;
    n.in[0] = a;
    n.in[1] = b;
    n.in[2] = c;
    n.aux = aux;
    n.next = n.snap = JN_NONE;
    if (id >= JJ_MAX_NODES || !jj_push(g->a, &g->n, n)) {
        g->failed = 1;
        return 0;
    }
    g->reason[id] = 0;
    g->blame[id] = 0;
    if (bl->last == JN_NONE)
        bl->first = id;
    else
        jj_at(g, bl->last)->next = id;
    bl->last = id;
    return id;
}

static uint32_t new_block(Vec *v, uint32_t dom)
{
    JGraph *g = v->g;
    JBlock b;

    memset(&b, 0, sizeof(b));
    b.first = b.last = b.succ[0] = b.succ[1] = JN_NONE;
    b.idom = dom;
    b.loop = g->b.v[v->enter].loop;
    b.depth = g->b.v[v->enter].depth;
    if (g->b.n >= JJ_MAX_BLOCKS || !jj_push(g->a, &g->b, b))
        g->failed = 1;
    return g->b.n - 1;
}

static void set_preds(JGraph *g, uint32_t b, const uint32_t *p, uint32_t n)
{
    uint32_t i;

    g->b.v[b].preds = g->pool.n;
    g->b.v[b].npreds = n;
    for (i = 0; i < n; i++)
        if (!jj_push(g->a, &g->pool, p[i]))
            g->failed = 1;
}

static uint32_t put_int(Vec *v, int32_t k) { return put_node(v, J_CONST_I32, R_I32, JN_NONE, JN_NONE, JN_NONE, (uint32_t)k); }
static uint32_t put_cmp(Vec *v, uint32_t a, uint32_t b, int cc) { return put_node(v, J_ICMP, R_BOOL, a, b, JN_NONE, (uint32_t)cc); }
static uint32_t put_ptr(Vec *v, int op, uint32_t a, uint32_t b) { return put_node(v, J_LBIN, R_PTR, a, b, JN_NONE, (uint32_t)op); }
static void put_jump(Vec *v, uint32_t to)
{
    put_node(v, J_JUMP, R_NONE, JN_NONE, JN_NONE, JN_NONE, 0);
    v->g->b.v[v->cur].succ[0] = to;
}

static int in_loop(const Vec *v, uint32_t n)
{
    uint32_t b = jj_at(v->g, n)->block;

    return !jj_is_const(jj_at(v->g, n)) && (b == v->h || b == v->b);
}

static int body_at(const Vec *v, uint32_t n)
{
    uint32_t k;

    for (k = 0; k < v->nbody; k++)
        if (v->body[k] == n)
            return (int)k;
    return -1;
}

static int is_int(JGraph *g, uint32_t n, int32_t *k)
{
    if (jj_at(g, n)->op != J_CONST_I32)
        return 0;
    *k = (int32_t)jj_at(g, n)->aux;
    return 1;
}

/* May `n` be an operand of a vector operation: something computed in the loop, or any value from outside, which every lane gets. */
static int operand(Vec *v, uint32_t n, int rep)
{
    uint32_t k;

    if (jj_at(v->g, n)->rep != rep)
        return 0;
    if (in_loop(v, n))
        return body_at(v, n) >= 0;
    for (k = 0; k < v->ninv; k++)
        if (v->inv[k] == n)
            return 1;
    if (v->ninv == countof(v->inv))
        return 0;
    v->inv[v->ninv++] = n;
    return 1;
}

static int vec_op(const JNode *x)
{
    switch (x->op) {
    case J_IADD: case J_IADDW: return VO_ADD;
    case J_ISUB: case J_ISUBW: return VO_SUB;
    case J_IAND: return VO_AND;
    case J_IOR: return VO_OR;
    case J_IXOR: return VO_XOR;
    case J_IMUL: case J_IMULW: return VO_MUL;
    case J_FADD: return VO_FADD;
    case J_FSUB: return VO_FSUB;
    case J_FMUL: return VO_FMUL;
    case J_FDIV: return VO_FDIV;
    default: return -1;
    }
}

/* The same for an operation on one double. */
static int one_op(const JNode *x)
{
    switch (x->op) {
    case J_FSQRT: return VO_FSQRT;
    case J_FNEG: return VO_FNEG;
    case J_FABS: return VO_FABS;
    case J_FROUND: return VO_FNEAR + (int)x->aux;
    default: return -1;
    }
}

/* The smaller or larger of the two values a select compares, or -1. */
static int pick_op(JGraph *g, const JNode *x)
{
    const JNode *c = jj_at(g, x->in[0]);
    int less;

    if (x->op != J_LSEL || x->rep != R_I32 || x->aux != JJ_SEL_FUSED || c->op != J_ICMP)
        return -1;
    if (c->aux != JCC_LT && c->aux != JCC_LE && c->aux != JCC_GT && c->aux != JCC_GE)
        return -1;
    less = c->aux == JCC_LT || c->aux == JCC_LE;
    if (c->in[0] == x->in[1] && c->in[1] == x->in[2])
        return less ? VO_MIN : VO_MAX;
    if (c->in[0] == x->in[2] && c->in[1] == x->in[1])
        return less ? VO_MAX : VO_MIN;
    return -1;
}

static int ind_at(const Vec *v, uint32_t n)
{
    uint32_t k;

    for (k = 0; k < v->nind; k++)
        if (v->ind[k] == n)
            return (int)k;
    return -1;
}

/* Is `n` something that goes up by one, plus a value from outside and a constant? The constant is counted in elements. */
static int index_of(const Vec *v, uint32_t n, uint32_t *phi, uint32_t *inv, int32_t *off)
{
    int turn, k;
    int32_t c;

    *inv = JN_NONE;
    *off = 0;
    for (turn = 0; turn < 5; turn++) {
        const JNode *x = jj_at(v->g, n);

        if ((k = ind_at(v, n)) >= 0) {
            *phi = n;
            return v->by[k] == 1;
        }
        if ((x->op != J_IADDW && x->op != J_ISUBW) || !in_loop(v, n))
            return 0;
        if (is_int(v->g, x->in[1], &c) && c > -4096 && c < 4096 && *off > -4096 && *off < 4096) {
            *off += x->op == J_IADDW ? c : -c;
            n = x->in[0];
        } else if (x->op == J_IADDW && *inv == JN_NONE && !in_loop(v, x->in[0])) {
            *inv = x->in[0];
            n = x->in[1];
        } else if (x->op == J_IADDW && *inv == JN_NONE && !in_loop(v, x->in[1])) {
            *inv = x->in[1];
            n = x->in[0];
        } else {
            return 0;
        }
    }
    return 0;
}

/* How often the body looks at `n`. */
static uint32_t uses_in(const Vec *v, uint32_t n)
{
    JGraph *g = v->g;
    uint32_t x, u = 0;
    int k;

    for (x = g->b.v[v->b].first; x != g->b.v[v->b].last; x = jj_at(g, x)->next)
        for (k = 0; k < jj_ninputs(jj_at(g, x)); k++)
            u += jj_inputs(g, jj_at(g, x))[k] == n;
    return u;
}

static int is_double(JGraph *g, uint32_t n, double d)
{
    double c;

    if (jj_at(g, n)->op != J_CONST_F64)
        return 0;
    memcpy(&c, &g->consts.v[jj_at(g, n)->aux], sizeof(c));
    return c == d;
}

/* x is min(max(y, 0), 255) cut to an int, and nothing else looks at the steps between: y. For that NaN counts as 0. */
static uint32_t clamp_of(const Vec *v, const JNode *x)
{
    JGraph *g = v->g;
    const JNode *lo, *hi;

    if (x->op != J_F64_WRAP)
        return JN_NONE;
    hi = jj_at(g, x->in[0]);
    if (hi->op != J_FCALL || hi->aux != JH_FMIN || !in_loop(v, x->in[0]) || !is_double(g, hi->in[1], 255) || uses_in(v, x->in[0]) != 1)
        return JN_NONE;
    lo = jj_at(g, hi->in[0]);
    if (lo->op != J_FCALL || lo->aux != JH_FMAX || !in_loop(v, hi->in[0]) || !is_double(g, lo->in[1], 0) || uses_in(v, hi->in[0]) != 1)
        return JN_NONE;
    return lo->in[0];
}

/* Is `n` one of those steps? */
static int clamped(const Vec *v, uint32_t n)
{
    JGraph *g = v->g;
    uint32_t x;

    for (x = g->b.v[v->b].first; x != g->b.v[v->b].last; x = jj_at(g, x)->next)
        if (clamp_of(v, jj_at(g, x)) != JN_NONE && (jj_at(g, x)->in[0] == n || jj_at(g, jj_at(g, x)->in[0])->in[0] == n))
            return 1;
    return 0;
}

/* What the operand `n` can be, and which values from outside that takes to be small. */
static void range_in(const Vec *v, uint32_t n, int64_t *lo, int64_t *hi, uint32_t *far)
{
    int k = body_at(v, n);
    int32_t c;
    uint32_t i;

    if (k >= 0) {
        *lo = v->lo[k];
        *hi = v->hi[k];
        *far |= v->far[k];
        return;
    }
    if (is_int(v->g, n, &c)) {
        *lo = *hi = c;
        return;
    }
    *lo = -VEC_NEAR;
    *hi = VEC_NEAR - 1;
    for (i = 0; i < v->ninv; i++)
        if (v->inv[i] == n)
            *far |= 1u << i;
}

/* Note what the int that is about to become the next of the body can be. 0: it has an exit that may be taken. */
static int range_of(Vec *v, const JNode *x)
{
    uint32_t k = v->nbody, far = 0;
    int64_t a = INT32_MIN, b = INT32_MAX, c = 0, d = 0, lo = INT32_MIN, hi = INT32_MAX, t[4];
    int32_t s = 0;
    int j, exits = x->op == J_IADD || x->op == J_ISUB || x->op == J_IMUL;

    v->far[k] = 0;
    switch (x->op) {
    case J_LOAD_TA:
        switch (x->aux) {
        case TA_U8C: case TA_U8: lo = 0, hi = 255; break;
        case TA_I8: lo = -128, hi = 127; break;
        case TA_I16: lo = -32768, hi = 32767; break;
        case TA_U16: lo = 0, hi = 65535; break;
        default: break;
        }
        break;
    case J_ICLAMP8:
        lo = 0, hi = 255;
        break;
    case J_F64_WRAP:
        if (clamp_of(v, x) != JN_NONE)
            lo = 0, hi = 255;
        break;
    case J_IADD: case J_IADDW: case J_ISUB: case J_ISUBW: case J_IMUL: case J_IMULW: case J_IAND: case J_IOR: case J_IXOR:
        range_in(v, x->in[0], &a, &b, &far);
        range_in(v, x->in[1], &c, &d, &far);
        if (vec_op(x) == VO_ADD) {
            lo = a + c, hi = b + d;
        } else if (vec_op(x) == VO_SUB) {
            lo = a - d, hi = b - c;
        } else if (vec_op(x) == VO_MUL) {
            if (x->op == J_IMUL && x->aux != 1 && (a < 0 || c < 0))
                return 0;               /* -0 is no int */
            t[0] = a * c, t[1] = a * d, t[2] = b * c, t[3] = b * d;
            for (lo = hi = t[0], j = 1; j < 4; j++) {
                lo = t[j] < lo ? t[j] : lo;
                hi = t[j] > hi ? t[j] : hi;
            }
        } else if (x->op == J_IAND && (a >= 0 || c >= 0)) {
            lo = 0;
            hi = a < 0 ? d : c < 0 ? b : b < d ? b : d;
        } else if (x->op != J_IAND && a >= 0 && c >= 0) {
            for (lo = 0, hi = 1; hi <= b || hi <= d; hi *= 2)
                ;
            hi--;
        }
        break;
    case J_ISAR: case J_ISHR: case J_ISHL:
        range_in(v, x->in[0], &a, &b, &far);
        is_int(v->g, x->in[1], &s);
        s &= 31;
        if (x->op == J_ISHL)
            lo = a * ((int64_t)1 << s), hi = b * ((int64_t)1 << s);
        else if (x->op == J_ISAR || a >= 0)
            lo = a >> s, hi = b >> s;
        else if (s != 0)
            lo = 0, hi = (int64_t)(0xffffffffu >> s);
        break;
    default:
        break;
    }
    if (lo < INT32_MIN || hi > INT32_MAX) {
        if (exits)
            return 0;
        lo = INT32_MIN;
        hi = INT32_MAX;
        far = 0;
    }
    if (exits)
        v->small |= far;
    v->lo[k] = lo;
    v->hi[k] = hi;
    v->far[k] = far;
    return 1;
}

/* A load or a store, noted; 0 when it is none that can be done with vectors. */
static int look_mem(Vec *v, uint32_t x)
{
    JGraph *g = v->g;
    const JNode *n = jj_at(g, x);
    int st = n->op == J_LST || n->op == J_STORE_TA, js = n->op == J_LOAD_TA || n->op == J_STORE_TA;
    uint32_t idx = js || !st ? n->in[1] : n->in[2];
    VMem *m = &v->mem[v->nmem];

    if (v->nmem == VEC_MAX_MEM)
        return 0;
    memset(m, 0, sizeof(*m));
    m->node = x;
    m->elems = n->in[0];
    m->st = (uint8_t)st;
    m->val = !st ? JN_NONE : js ? n->in[2] : n->in[1];
    if (js) {
        m->kind = (uint8_t)n->aux;
    } else {
        if ((n->aux >> 24 & 31) != JSZ_32 && (n->aux >> 24 & 31) != JM_F64)
            return 0;
        m->kind = (n->aux >> 24 & 31) == JSZ_32 ? TA_I32 : TA_F64;
        if (n->aux >> 29 != kind_shift[m->kind])
            return 0;
    }
    m->sh = kind_shift[m->kind];
    if (idx == JN_NONE || in_loop(v, m->elems) || !index_of(v, idx, &m->phi, &m->inv, &m->off))
        return 0;
    m->off = m->off * (1 << m->sh) + (js ? 0 : (int32_t)(n->aux << 8) >> 8);
    if (m->off < -(1 << 22) || m->off > 1 << 22)
        return 0;
    if (st) {
        const JNode *y = jj_at(g, m->val);

        if (!operand(v, m->val, m->kind >= TA_F32 ? R_F64 : R_I32))
            return 0;
        if (y->op == J_ICLAMP8 && in_loop(v, m->val)) {
            if (m->kind > TA_U8)
                return 0;
            m->sat = 1;
        }
        v->nstore++;
    } else if (v->nstore != 0 && v->nbad != 0) {
        return 0;
    }
    v->nmem++;
    return 1;
}

/* Everything the loop does, or 0 when it does something else as well. */
static int look(Vec *v)
{
    JGraph *g = v->g;
    JBlock *h = &g->b.v[v->h], *b = &g->b.v[v->b];
    JNode *t = jj_at(g, h->last), *c;
    uint32_t x, k, j, cmp, tests, doubles = 0, body, phi, inv;
    int o, cc, not = 0, js = !g->cabi;
    int32_t s, off;

    if (t->op != J_BRANCH || b->npreds != 1 || h->npreds != 2 || jj_at(g, b->last)->op != J_JUMP)
        return 0;
    for (cmp = t->in[0]; jj_at(g, cmp)->op == J_BNOT; cmp = jj_at(g, cmp)->in[0])
        not ^= 1;
    c = jj_at(g, cmp);
    if (c->op != J_ICMP || c->block != v->h || (!js && g->uses[cmp] != 1))
        return 0;
    if (h->succ[1] == v->b)
        not ^= 1;
    else if (h->succ[0] != v->b)
        return 0;
    v->out = h->succ[h->succ[0] == v->b];
    cc = (int)c->aux;
    if (not)
        cc = cc == JCC_LT ? JCC_GE : cc == JCC_GE ? JCC_LT : cc == JCC_GT ? JCC_LE : cc == JCC_LE ? JCC_GT : -1;
    if (cc != JCC_LT && cc != JCC_GT)
        return 0;
    v->i = c->in[cc == JCC_GT];
    v->n = c->in[cc == JCC_LT];
    v->klatch = g->pool.v[h->preds] == v->b ? 0 : 1;
    v->kin = 1 - v->klatch;
    v->enter = g->pool.v[h->preds + v->kin];
    if (jj_at(g, g->b.v[v->enter].last)->op != J_JUMP || in_loop(v, v->n) || jj_at(g, v->n)->rep != R_I32)
        return 0;
    for (x = h->first; x != JN_NONE; x = jj_at(g, x)->next) {
        JNode *n = jj_at(g, x);
        uint32_t step;

        if (n->op != J_PHI) {
            if (x != cmp && x != h->last && !jj_is_const(n) && n->op != J_BNOT)
                return 0;
            continue;
        }
        step = g->pool.v[n->in[0] + v->klatch];
        c = jj_at(g, step);
        if (n->rep != R_I32)
            return 0;
        if ((c->op == J_IADDW || c->op == J_ISUBW) && c->in[0] == x && c->block == v->b && is_int(g, c->in[1], &s) && s != INT32_MIN) {
            if (v->nind == VEC_MAX_PHIS)
                return 0;
            v->by[v->nind] = c->op == J_IADDW ? s : -s;
            v->ind[v->nind++] = x;
        } else {
            if (v->nred == VEC_MAX_PHIS)
                return 0;
            v->red[v->nred] = x;
            v->next[v->nred++] = step;
        }
    }
    if ((o = ind_at(v, v->i)) < 0 || v->by[o] != 1)
        return 0;
    v->start = g->pool.v[jj_at(g, v->i)->in[0] + v->kin];
    if (is_int(g, v->start, &s) && (s < 0 || s > 1 << 20))
        return 0;
    for (x = b->first; x != b->last; x = jj_at(g, x)->next) {
        JNode *n = jj_at(g, x);

        if (jj_is_const(n) || n->op == J_NOP)
            continue;
        for (k = 0; k < v->nind && g->pool.v[jj_at(g, v->ind[k])->in[0] + v->klatch] != x; k++)
            ;
        if (k < v->nind)
            continue;                   /* a step; as an index it is read apart */
        if (js && (n->op == J_POLL || (n->op == J_CHECK_OBJ && (n->flags & NF_KNOWN))))
            continue;                   /* the loop as it was looks after a while whether anybody waits; an array is short enough to be done */
        if (n->op == J_ICMP && jj_at(g, n->next)->op == J_LSEL && (jj_at(g, n->next)->aux == JJ_SEL_FUSED) && jj_at(g, n->next)->in[0] == x)
            continue;                   /* looked at with the select */
        if (n->op == J_LOAD_TA || n->op == J_STORE_TA || n->op == J_LLD || n->op == J_LST) {
            if (!look_mem(v, x))
                return 0;
            doubles |= v->mem[v->nmem - 1].kind >= TA_F32;
            if (v->mem[v->nmem - 1].st)
                continue;
        } else {
            for (k = 0; k < v->nred && v->next[k] != x; k++)
                ;
            o = n->op == J_LSEL ? pick_op(g, n) : vec_op(n);
            if (o == VO_MUL && !g->lay->has_sse41)
                return 0;
            if (k < v->nred) {
                /* the sum, which nothing else may look at */
                uint32_t r = v->red[k];
                int pick = n->op == J_LSEL, at = pick ? n->in[1] == r ? 1 : 2 : n->in[0] == r ? 0 : 1;
                int64_t lo, hi;

                if (n->rep != R_I32 || o < 0 || o == VO_SUB || o == VO_MUL || n->in[at] != r || uses_in(v, x) != 0 ||
                    uses_in(v, r) != (pick ? 2u : 1u) || !operand(v, n->in[pick ? 3 - at : 1 - at], R_I32))
                    return 0;
                if (n->op == J_IADD) {
                    uint32_t far = 0;

                    range_in(v, n->in[1 - at], &lo, &hi, &far);
                    v->most[k] = -lo > hi ? -lo : hi;
                    if (v->most[k] > 1 << 16 || far != 0)
                        return 0;
                    v->most[k] += v->most[k] == 0;
                }
                v->rop[k] = (uint8_t)o;
                v->lo[v->nbody] = INT32_MIN;
                v->hi[v->nbody] = INT32_MAX;
                v->far[v->nbody] = 0;
                goto add;
            }
            if ((n->op == J_IADDW || n->op == J_ISUBW) && index_of(v, x, &phi, &inv, &off))
                continue;               /* an index; anything else that uses it finds it missing */
            if (n->op == J_FCALL) {
                if (!clamped(v, x))
                    return 0;
                doubles = 1;
                continue;
            }
            if (n->op == J_F64_WRAP) {
                uint32_t y = clamp_of(v, n);

                if (!g->lay->has_sse41 || !operand(v, y != JN_NONE ? y : n->in[0], R_F64))
                    return 0;
                if (y != JN_NONE) {
                    if (!operand(v, jj_at(g, n->in[0])->in[1], R_F64) || !operand(v, jj_at(g, jj_at(g, n->in[0])->in[0])->in[1], R_F64))
                        return 0;
                } else {
                    if (v->nbad == countof(v->bad) || v->nstore != 0)
                        return 0;       /* the test has to be made before anything is stored */
                    v->bad[v->nbad++] = n->in[0];
                }
                doubles = 1;
            } else if (n->op == J_I32_TO_F64) {
                if (!operand(v, n->in[0], R_I32))
                    return 0;
                doubles = 1;
            } else if (n->op == J_ICLAMP8) {
                /* a part of the stores that follow */
                if (!operand(v, n->in[0], R_I32))
                    return 0;
                for (j = 0, k = x; k != b->last; k = jj_at(g, k)->next)
                    j += jj_at(g, k)->op == J_STORE_TA && jj_at(g, k)->in[2] == x;
                if (j != uses_in(v, x))
                    return 0;
            } else if (one_op(n) >= 0) {
                if ((n->op == J_FROUND && !g->lay->has_sse41) || !operand(v, n->in[0], R_F64))
                    return 0;
                doubles = 1;
            } else if (n->op == J_ISHL || n->op == J_ISHR || n->op == J_ISAR) {
                if (!is_int(g, n->in[1], &s) || !operand(v, n->in[0], R_I32))
                    return 0;
            } else {
                if ((n->rep != R_I32 && n->rep != R_F64) || o < 0 || !operand(v, n->in[n->op == J_LSEL ? 1 : 0], n->rep) ||
                    !operand(v, n->in[n->op == J_LSEL ? 2 : 1], n->rep))
                    return 0;
                doubles |= n->rep == R_F64;
            }
        }
        if (jj_at(g, x)->rep == R_I32 && !range_of(v, n))
            return 0;
    add:
        if (v->nbody == VEC_MAX_BODY - 1)
            return 0;
        v->body[v->nbody++] = x;
    }
    v->lanes = doubles ? 2 : 4;
    for (k = 0; k < v->nred; k++)
        if (v->lanes == 2 || body_at(v, v->next[k]) < 0)
            return 0;
    if (v->nred != 0 && v->nbad != 0)
        return 0;
    tests = 3 + v->nred * 2;
    for (k = 0; k < v->ninv; k++)
        tests += v->small >> k & 1;
    for (k = 0; k < v->nmem; k++) {
        const VMem *p = &v->mem[k];

        if (!g->lay->has_sse41 && p->kind != TA_F64 && !(p->kind >= TA_I32 && p->kind <= TA_U32 && v->lanes == 4))
            return 0;
        for (j = 0; p->st && j < v->nmem; j++) {
            const VMem *q = &v->mem[j];

            if (j == k || (q->st && j < k))
                continue;
            if (p->elems != q->elems || p->phi != q->phi || p->inv != q->inv) {
                tests++;
            } else {
                /* two places of one array: the same element, or so far apart that no turn reaches both */
                off = p->off - q->off;
                if (p->sh != q->sh || (off != 0 && off < v->lanes * VEC_UNROLL << p->sh && -off < v->lanes * VEC_UNROLL << p->sh))
                    return 0;
            }
        }
    }
    for (body = 0, k = 0; k < v->nbody; k++)
        body += jj_at(g, v->body[k])->op != J_LOAD_TA && jj_at(g, v->body[k])->op != J_LLD;
    return tests <= VEC_MAX_TESTS && v->nmem != 0 && (v->nstore != 0 || v->nred != 0) && (body != 0 || v->nstore != 0);
}

static uint32_t vec_of(Vec *v, uint32_t n, int u)
{
    int k = in_loop(v, n) ? body_at(v, n) : -1;
    uint32_t i;

    if (k >= 0)
        return v->to[k][u];
    for (i = 0; i < v->ninv && v->inv[i] != n; i++)
        ;
    return v->invto[i];
}

/* How a vector of the elements gets into a register and out of it. */
static uint32_t mem_way(const Vec *v, const VMem *m)
{
    int two = v->lanes == 2;

    switch (m->kind) {
    case TA_U8: case TA_U8C:
        if (m->st && (m->sat || m->kind == TA_U8C))
            return two ? VK_SATX2 : VK_SATX4;
        return two ? VK_U8X2 : VK_U8X4;
    case TA_I8: return two ? VK_S8X2 : VK_S8X4;
    case TA_I16: return two ? VK_S16X2 : VK_S16X4;
    case TA_U16: return two ? VK_U16X2 : VK_U16X4;
    case TA_I32: case TA_U32: return two ? VK_I32X2 : VK_FULL;
    case TA_F32: return VK_F32X2;
    default: return VK_FULL;
    }
}

/* The body once more with vectors. `what`: 1 for what computes, 2 for what stores. */
static void put_body(Vec *v, int u, int what, uint32_t vi, uint32_t acc[][VEC_UNROLL])
{
    JGraph *g = v->g;
    uint32_t x, k, r, i;

    for (x = g->b.v[v->b].first; x != g->b.v[v->b].last && !g->failed; x = jj_at(g, x)->next) {
        JNode n = *jj_at(g, x);
        int at = body_at(v, x), pick = n.op == J_LSEL;

        for (k = 0; k < v->nmem && v->mem[k].node != x; k++)
            ;
        if (k < v->nmem) {
            const VMem *m = &v->mem[k];
            uint32_t aux = (uint32_t)m->sh << 29 | mem_way(v, m) << 24 | ((uint32_t)(m->off + (u * v->lanes << m->sh)) & 0xffffff);

            if (!(what & (m->st ? 2 : 1)))
                continue;
            if (m->st)
                put_node(v, J_VST, R_NONE, m->base, vec_of(v, m->val, u), vi, aux);
            else
                v->to[at][u] = put_node(v, J_VLD, R_VEC, m->base, vi, JN_NONE, aux);
            continue;
        }
        if (at < 0 || !(what & 1))
            continue;
        for (r = 0; r < v->nred && v->next[r] != x; r++)
            ;
        if (r < v->nred) {
            uint32_t other = pick ? n.in[1] == v->red[r] ? n.in[2] : n.in[1] : n.in[0] == v->red[r] ? n.in[1] : n.in[0];

            v->to[at][u] = put_node(v, J_VBIN, R_VEC, acc[r][u], vec_of(v, other, u), JN_NONE, v->rop[r]);
        } else if (n.op == J_ISHL || n.op == J_ISHR || n.op == J_ISAR) {
            v->to[at][u] = put_node(v, J_VSHIFT, R_VEC, vec_of(v, n.in[0], u), JN_NONE, JN_NONE,
                                    (uint32_t)(n.op == J_ISHL ? JA_SHL : n.op == J_ISHR ? JA_SHR : JA_SAR) << 8 | (jj_at(g, n.in[1])->aux & 31));
        } else if (n.op == J_ICLAMP8) {
            v->to[at][u] = vec_of(v, n.in[0], u);
        } else if (n.op == J_I32_TO_F64) {
            v->to[at][u] = put_node(v, J_VCVT, R_VEC, vec_of(v, n.in[0], u), JN_NONE, JN_NONE, 0);
        } else if (n.op == J_F64_WRAP) {
            i = clamp_of(v, &n);
            if (i != JN_NONE) {
                i = put_node(v, J_VBIN, R_VEC, vec_of(v, i, u), vec_of(v, jj_at(g, jj_at(g, n.in[0])->in[0])->in[1], u), JN_NONE, VO_FMAX);
                i = put_node(v, J_VBIN, R_VEC, i, vec_of(v, jj_at(g, n.in[0])->in[1], u), JN_NONE, VO_FMIN);
            } else {
                i = vec_of(v, n.in[0], u);
            }
            v->to[at][u] = put_node(v, J_VCVT, R_VEC, i, JN_NONE, JN_NONE, 1);
        } else if (one_op(&n) >= 0) {
            i = vec_of(v, n.in[0], u);
            v->to[at][u] = put_node(v, J_VBIN, R_VEC, i, i, JN_NONE, (uint32_t)one_op(&n));
        } else {
            v->to[at][u] = put_node(v, J_VBIN, R_VEC, vec_of(v, n.in[pick], u), vec_of(v, n.in[1 + pick], u), JN_NONE,
                                    (uint32_t)(pick ? pick_op(g, &n) : vec_op(&n)));
        }
    }
}

/* What PHI `x`, which goes up by a constant, is when the counter is `now`. */
static uint32_t ind_value(Vec *v, uint32_t x, uint32_t now)
{
    JGraph *g = v->g;
    uint32_t from = g->pool.v[jj_at(g, x)->in[0] + v->kin], d;
    int32_t by = v->by[ind_at(v, x)], s;

    if (x == v->i)
        return now;
    d = is_int(g, v->start, &s) && s == 0 ? now : put_node(v, J_ISUBW, R_I32, now, v->start, JN_NONE, 0);
    if (by != 1)
        d = put_node(v, J_IMULW, R_I32, d, put_int(v, by), JN_NONE, 0);
    return is_int(g, from, &s) && s == 0 ? d : put_node(v, J_IADDW, R_I32, from, d, JN_NONE, 0);
}

/* The address the first index of an array stands for when the counter is 0. */
static uint32_t base_of(Vec *v, const VMem *m)
{
    JGraph *g = v->g;
    uint32_t d = JN_NONE, e, k;
    int32_t s;

    for (k = 0; &v->mem[k] != m; k++)
        if (v->mem[k].elems == m->elems && v->mem[k].inv == m->inv && v->mem[k].phi == m->phi && v->mem[k].sh == m->sh)
            return v->mem[k].base;
    if (m->inv != JN_NONE)
        d = put_node(v, J_LEXT, R_PTR, m->inv, JN_NONE, JN_NONE, 1);
    if (m->phi != v->i) {
        e = put_node(v, J_LEXT, R_PTR, g->pool.v[jj_at(g, m->phi)->in[0] + v->kin], JN_NONE, JN_NONE, 1);
        d = d == JN_NONE ? e : put_ptr(v, JA_ADD, d, e);
        if (!is_int(g, v->start, &s) || s != 0)
            d = put_ptr(v, JA_SUB, d, put_node(v, J_LEXT, R_PTR, v->start, JN_NONE, JN_NONE, 1));
    }
    if (d == JN_NONE)
        return m->elems;
    if (m->sh != 0)
        d = put_ptr(v, JA_SHL, d, put_int(v, m->sh));
    return put_ptr(v, JA_ADD, m->elems, d);
}

typedef struct Chain { uint32_t b[VEC_MAX_TESTS + 1], n; } Chain;

/* The tests so far go on when `cond` is true; what follows is put in a new block. */
static void go_on(Vec *v, Chain *c, uint32_t cond)
{
    put_node(v, J_BRANCH, R_NONE, cond, JN_NONE, JN_NONE, 0);
    if (c->n == countof(c->b)) {
        v->g->failed = 1;
        return;
    }
    c->b[c->n] = v->cur = new_block(v, v->cur);
    c->n++;
}

static uint32_t ptr_const(Vec *v, uint64_t k)
{
    if (!jj_push(v->g->a, &v->g->consts, k))
        v->g->failed = 1;
    return put_node(v, J_CONST, R_PTR, JN_NONE, JN_NONE, JN_NONE, v->g->consts.n - 1);
}

static void build(Vec *v, uint32_t lp)
{
    JGraph *g = v->g;
    int take = v->lanes * VEC_UNROLL, u;
    uint32_t k, x, j, plain, pre, vb, vs, vl, vout, vbail = JN_NONE, p[4], np, q, i2, lim, acc[VEC_MAX_PHIS][VEC_UNROLL], sum[VEC_MAX_PHIS], at, w, vi;
    uint32_t outs[VEC_MAX_PHIS], bails[VEC_MAX_PHIS], list[VEC_MAX_TESTS + 8], nlist = 0, bad = JN_NONE;
    int32_t s;
    Chain ch;
    JLoop nl;

    ch.n = 1;
    ch.b[0] = v->cur = new_block(v, v->enter);
    plain = new_block(v, ch.b[0]);
    /* enough elements? n is at least `take` behind the first test, so the difference exists */
    lim = put_node(v, J_ISUBW, R_I32, v->n, put_int(v, take - 1), JN_NONE, 0);
    if (is_int(g, v->start, &s)) {
        go_on(v, &ch, put_cmp(v, v->n, put_int(v, s + take), JCC_GE));
    } else {
        go_on(v, &ch, put_cmp(v, v->n, put_int(v, take), JCC_GE));
        if (!(jj_at(g, v->i)->flags & NF_NONNEG))
            go_on(v, &ch, put_cmp(v, v->start, put_int(v, 0), JCC_GE));
        go_on(v, &ch, put_cmp(v, v->start, lim, JCC_LT));
    }
    /* values from outside whose size matters */
    for (k = 0; k < v->ninv; k++)
        if (v->small >> k & 1)
            go_on(v, &ch, put_cmp(v, put_node(v, J_IADDW, R_I32, v->inv[k], put_int(v, VEC_NEAR), JN_NONE, 0), put_int(v, 0), JCC_GE));
    for (k = 0; k < v->nred; k++)
        if (v->most[k] != 0) {
            go_on(v, &ch, put_cmp(v, v->n, put_int(v, (int32_t)(VEC_NEAR / v->most[k])), JCC_LE));
            x = g->pool.v[jj_at(g, v->red[k])->in[0] + v->kin];
            go_on(v, &ch, put_cmp(v, put_node(v, J_IADDW, R_I32, x, put_int(v, VEC_NEAR), JN_NONE, 0), put_int(v, 0), JCC_GE));
        }
    for (k = 0; k < v->nmem; k++)
        v->mem[k].base = base_of(v, &v->mem[k]);
    /* arrays that do not overlap? */
    for (k = 0; k < v->nmem && !g->failed; k++)
        for (j = 0; v->mem[k].st && j < v->nmem; j++) {
            const VMem *a = &v->mem[k], *b = &v->mem[j];
            uint32_t d, na, nb;

            if (j == k || (b->st && j < k) || (a->elems == b->elems && a->phi == b->phi && a->inv == b->inv))
                continue;
            if (a->sh == b->sh) {
                /* the distance stays the same: it has to be more than what one turn moves */
                int32_t far = take << a->sh;

                d = put_ptr(v, JA_ADD, put_ptr(v, JA_SUB, a->base, b->base), put_int(v, a->off - b->off + far - 1));
                q = ptr_const(v, (uint64_t)(2 * far - 2));
                go_on(v, &ch, put_node(v, J_LCMP, R_BOOL, d, q, JN_NONE, JCC_A));
            } else {
                /* no part of one lies in the other: with d = b - a, not -size(b) < d < size(a) */
                d = put_node(v, J_LEXT, R_PTR, v->n, JN_NONE, JN_NONE, 0);
                na = a->sh ? put_ptr(v, JA_SHL, d, put_int(v, a->sh)) : d;
                nb = b->sh ? put_ptr(v, JA_SHL, d, put_int(v, b->sh)) : d;
                d = put_ptr(v, JA_ADD, put_ptr(v, JA_SUB, b->base, a->base), put_int(v, b->off - a->off - 1));
                d = put_ptr(v, JA_ADD, d, nb);
                q = put_ptr(v, JA_ADD, put_ptr(v, JA_ADD, na, nb), put_int(v, -1));
                go_on(v, &ch, put_node(v, J_LCMP, R_BOOL, d, q, JN_NONE, JCC_AE));
            }
        }
    pre = v->cur;                       /* the last block made has no test of its own */
    ch.n--;
    for (k = 0; k < v->ninv; k++)
        v->invto[k] = put_node(v, J_VSPLAT, R_VEC, v->inv[k], JN_NONE, JN_NONE, 0);
    for (k = 0; k < v->nred; k++) {
        /* where each lane starts: at nothing, or for the smallest and largest at what the loop started with */
        uint32_t from = g->pool.v[jj_at(g, v->red[k])->in[0] + v->kin];
        int o = v->rop[k];

        if (o != VO_MIN && o != VO_MAX)
            from = put_int(v, o == VO_AND ? -1 : 0);
        for (u = 0; u < VEC_UNROLL; u++)
            acc[k][u] = put_node(v, J_VSPLAT, R_VEC, from, JN_NONE, JN_NONE, 0);
    }
    vb = new_block(v, pre);
    vs = v->nbad ? new_block(v, vb) : vb;
    vl = new_block(v, vs);
    vout = new_block(v, vs);
    if (v->nbad)
        vbail = new_block(v, vb);
    if (g->failed)
        return;
    put_jump(v, vb);
    memset(&nl, 0, sizeof(nl));
    nl.header = vb;
    nl.latch = vl;
    nl.preheader = pre;
    nl.nohoist = 1;
    nl.snap = JN_NONE;
    nl.parent = g->loops.v[lp].parent;
    if (!jj_push(g->a, &g->loops, nl)) {
        g->failed = 1;
        return;
    }
    g->b.v[vb].loop = g->b.v[vs].loop = g->b.v[vl].loop = (uint16_t)g->loops.n;
    g->b.v[vb].depth = g->b.v[vs].depth = g->b.v[vl].depth = (uint16_t)(g->b.v[v->enter].depth + 1);
    /* the loop: the PHIs get their second operand at its end */
    v->cur = vb;
    at = g->pool.n;
    for (k = 0; k < 2 + 2 * v->nred * VEC_UNROLL; k++)
        if (!jj_push(g->a, &g->pool, v->start))
            g->failed = 1;
    vi = put_node(v, J_PHI, R_I32, at, 2, JN_NONE, 0);
    for (k = 0; k < v->nred; k++)
        for (u = 0; u < VEC_UNROLL; u++) {
            w = at + 2 + 2 * (k * VEC_UNROLL + (uint32_t)u);
            if (g->failed)
                return;
            g->pool.v[w] = acc[k][u];
            acc[k][u] = put_node(v, J_PHI, R_VEC, w, 2, JN_NONE, 0);
        }
    for (u = 0; u < VEC_UNROLL; u++)
        put_body(v, u, v->nbad ? 1 : 3, vi, acc);
    if (v->nbad) {
        for (u = 0; u < VEC_UNROLL; u++)
            for (k = 0; k < v->nbad; k++) {
                x = put_node(v, J_VBAD, R_I32, vec_of(v, v->bad[k], u), JN_NONE, JN_NONE, 0);
                bad = bad == JN_NONE ? x : put_node(v, J_IOR, R_I32, bad, x, JN_NONE, 0);
            }
        put_node(v, J_BRANCH, R_NONE, put_cmp(v, bad, put_int(v, 0), JCC_EQ), JN_NONE, JN_NONE, 0);
        g->b.v[vb].succ[0] = vs;
        g->b.v[vb].succ[1] = vbail;
        v->cur = vs;
        for (u = 0; u < VEC_UNROLL; u++)
            put_body(v, u, 2, vi, acc);
    }
    i2 = put_node(v, J_IADDW, R_I32, vi, put_int(v, take), JN_NONE, 0);
    put_node(v, J_BRANCH, R_NONE, put_cmp(v, i2, lim, JCC_LT), JN_NONE, JN_NONE, 0);
    if (g->failed)
        return;
    g->pool.v[at + 1] = i2;
    for (k = 0; k < v->nred; k++)
        for (u = 0; u < VEC_UNROLL; u++)
            g->pool.v[at + 3 + 2 * (k * VEC_UNROLL + (uint32_t)u)] = v->to[body_at(v, v->next[k])][u];
    g->b.v[vs].succ[0] = vl;
    g->b.v[vs].succ[1] = vout;
    v->cur = vl;
    put_jump(v, vb);
    /* behind it: the lanes together, and on to the loop for what is left */
    v->cur = vout;
    for (k = 0; k < v->nred; k++) {
        static const uint8_t scalar[] = { [VO_ADD] = J_IADDW, [VO_AND] = J_IAND, [VO_OR] = J_IOR, [VO_XOR] = J_IXOR };
        uint32_t a = v->to[body_at(v, v->next[k])][0], from = g->pool.v[jj_at(g, v->red[k])->in[0] + v->kin];

        for (u = 1; u < VEC_UNROLL; u++)
            a = put_node(v, J_VBIN, R_VEC, a, v->to[body_at(v, v->next[k])][u], JN_NONE, v->rop[k]);
        a = put_node(v, J_VRED, R_I32, a, JN_NONE, JN_NONE, v->rop[k]);
        sum[k] = v->rop[k] == VO_MIN || v->rop[k] == VO_MAX ? a : put_node(v, scalar[v->rop[k]], R_I32, from, a, JN_NONE, 0);
    }
    for (k = 0; k < v->nind; k++)
        outs[k] = ind_value(v, v->ind[k], i2);
    put_jump(v, v->h);
    if (v->nbad) {
        v->cur = vbail;
        for (k = 0; k < v->nind; k++)
            bails[k] = ind_value(v, v->ind[k], vi);
        put_jump(v, v->h);
    }
    v->cur = plain;
    put_jump(v, v->h);
    if (g->failed)
        return;
    /* edges */
    g->b.v[v->enter].succ[0] = ch.b[0];
    for (k = 0; k < ch.n; k++) {
        g->b.v[ch.b[k]].succ[0] = k + 1 < ch.n ? ch.b[k + 1] : pre;
        g->b.v[ch.b[k]].succ[1] = plain;
        set_preds(g, ch.b[k], k == 0 ? &v->enter : &ch.b[k - 1], 1);
    }
    set_preds(g, plain, ch.b, ch.n);
    set_preds(g, pre, &ch.b[ch.n - 1], 1);
    p[0] = pre;
    p[1] = vl;
    set_preds(g, vb, p, 2);
    if (vs != vb)
        set_preds(g, vs, &vb, 1);
    set_preds(g, vl, &vs, 1);
    set_preds(g, vout, &vs, 1);
    np = 0;
    p[np++] = plain;
    p[np++] = vout;
    if (v->nbad) {
        set_preds(g, vbail, &vb, 1);
        p[np++] = vbail;
    }
    p[np++] = v->b;
    set_preds(g, v->h, p, np);
    for (x = g->b.v[v->h].first; jj_at(g, x)->op == J_PHI && !g->failed; x = jj_at(g, x)->next) {
        uint32_t from = g->pool.v[jj_at(g, x)->in[0] + v->kin], next = g->pool.v[jj_at(g, x)->in[0] + v->klatch];
        int in = ind_at(v, x);

        at = g->pool.n;
        for (k = 0; k < v->nred && v->red[k] != x; k++)
            ;
        if (!jj_push(g->a, &g->pool, from) || !jj_push(g->a, &g->pool, k < v->nred ? sum[k] : outs[in]) ||
            (v->nbad && !jj_push(g->a, &g->pool, bails[in])) || !jj_push(g->a, &g->pool, next)) {
            g->failed = 1;
            return;
        }
        jj_at(g, x)->in[0] = at;
        jj_at(g, x)->in[1] = np;
    }
    /* the order of the code: in front of the loop, the block for few elements last */
    for (k = 0; k < ch.n; k++)
        list[nlist++] = ch.b[k];
    list[nlist++] = pre;
    list[nlist++] = vb;
    if (vs != vb)
        list[nlist++] = vs;
    list[nlist++] = vl;
    list[nlist++] = vout;
    if (v->nbad)
        list[nlist++] = vbail;
    list[nlist++] = plain;
    for (k = 0; k < nlist; k++)
        if (!jj_push(g->a, &g->order, 0)) {
            g->failed = 1;
            return;
        }
    for (at = 0; g->order.v[at] != v->h; at++)
        ;
    memmove(&g->order.v[at + nlist], &g->order.v[at], (g->order.n - nlist - at) * sizeof(uint32_t));
    memcpy(&g->order.v[at], list, nlist * sizeof(uint32_t));
}

/* The most values of the body that are needed at one time. */
static uint32_t most_live(const Vec *v)
{
    uint32_t last[VEC_MAX_BODY], k, j, most = 0;
    int o, at;

    for (k = 0; k < v->nbody; k++)
        last[k] = k;
    for (k = 0; k < v->nbody; k++) {
        const JNode *x = jj_at(v->g, v->body[k]);

        for (o = 0; o < jj_ninputs(x); o++)
            if ((at = body_at(v, jj_inputs(v->g, x)[o])) >= 0 && last[at] < k)
                last[at] = k;
    }
    /* a store is not in the list: what it takes is needed until the end when stores wait for a test, else about until what comes next */
    for (k = 0; k < v->nmem; k++)
        if (v->mem[k].st && (at = body_at(v, v->mem[k].val)) >= 0) {
            for (j = 0; j < v->nbody && v->body[j] < v->mem[k].node; j++)
                ;
            j = v->nbad ? v->nbody - 1 : j == 0 ? 0 : j - 1;
            if (last[at] < j)
                last[at] = j;
        }
    for (k = 0; k < v->nbody; k++) {
        uint32_t n = 0;

        for (j = 0; j <= k; j++)
            n += last[j] >= k;
        most = n > most ? n : most;
    }
    return v->nbad ? most + v->nbad + v->nstore : most;
}

/* The number of loops that got one with vectors in front. `uses` has to be made again then. */
int jj_vectorize(JGraph *g)
{
    uint32_t i, n = g->loops.n;
    int made = 0;

    for (i = 0; i < n && !g->failed; i++) {
        Vec v;
        JLoop *l = &g->loops.v[i];

        if (l->latch == JN_NONE || l->latch == l->header)
            continue;
        memset(&v, 0, sizeof(v));
        v.g = g;
        v.h = l->header;
        v.b = l->latch;
        if (g->b.v[v.h].cold || g->b.v[v.b].cold || g->b.v[v.b].small > 1 || !look(&v))
            continue;
        if (v.ninv + v.nred * VEC_UNROLL + most_live(&v) > VEC_MAX_LIVE)
            continue;
        build(&v, i);
        made++;
    }
    g->nvec += (uint32_t)made;
    return made;
}
#endif /* QJS_JIT */
