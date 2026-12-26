/*
 * WebAssembly: vectors out of loops over single numbers. Included by quickjs-wasm-build.c.
 *
 * An innermost loop of one block that walks through memory in equal steps gets a second loop in front of it, which does several turns at once with
 * vectors. Before that one starts, code works out how many turns there are, that everything it will touch is inside the memory, and that what it
 * writes is apart from all other things it touches. Where that does not hold it does nothing. The loop as it was follows in any case and has at
 * least one turn left: it ends with the same values, and all traps are its own.
 *
 * Compilers write such loops with several turns in one: m copies of the same operations, for neighbours in memory. A vector takes its N lanes from
 * the m copies of U = N / m turns; when there are more copies than lanes a turn makes several vectors.
 *
 * Only what gives the same bits is done: sums of integers may be added up in any order, those of floating-point numbers may not. A lane of an
 * integer has the low bits of the number; operations that need the others ask vl_max whether there are any.
 */

#define VL_LANES    16
#define VL_PHIS     24
#define VL_ACCS     64
#define VL_GROUPS   6
#define VL_MEMO     96

/* Why a loop stays as it is. */
#ifdef VL_TRACE
#include <stdio.h>
#define VL_NO (fprintf(stderr, "loop kept: line %d\n", __LINE__), 0)
#else
#define VL_NO 0
#endif

enum { VP_COUNT, VP_SUM, VP_LAG };

/* A 32-bit number as a sum: terms from outside the loop times constants, a constant, and what each turn adds. */
typedef struct VLin { uint32_t n, t[4], mul[4], c, stride; } VLin;
typedef struct VPhi { uint32_t node, init, next, acc; uint8_t kind; uint32_t step, op, aux, m, leaf[VL_LANES * 2], out; } VPhi;
/* Accesses with the same terms and the same step. Positions count from the terms plus `l.c`. */
typedef struct VGroup { VLin l; int64_t least, lo, hi; uint8_t writes, lags; uint32_t start, span, ptr; } VGroup;
typedef struct VAcc { uint32_t node, grp, at; int64_t pos; uint8_t kind, size, st, lag; } VAcc;
typedef struct VMemo { uint32_t m, wd, r, node; const uint32_t *v; } VMemo;

typedef struct Z {
    W *w;
    JGraph *g;
    uint32_t h, jump, pre, out;     /* the loop: its block, the one that jumps back, the one before it, the one behind it */
    uint32_t c, vp, v, vj, vx, s0, in;  /* the checks; before the new loop, that loop, its jump back, behind it; the way past it; where both meet */
    VPhi phi[VL_PHIS];
    VAcc acc[VL_ACCS];
    VGroup grp[VL_GROUPS];
    VMemo memo[VL_MEMO];
    struct { uint32_t stride, phi, next; } idx[VL_GROUPS];
    uint32_t nphi, nacc, ngrp, nmemo, nidx, base;
    uint32_t u, reps, r;            /* turns of the old loop in one vector, vectors in a turn of the new one, and the one that is made now */
    int64_t gap[VL_GROUPS];         /* no write of the group may come farther than this from where it starts */
    uint32_t total;                 /* turns the new loop does */
} Z;

static int vl_inside(Z *z, uint32_t n) { return !jj_is_const(jj_at(z->g, n)) && jj_at(z->g, n)->block == z->h; }
static VPhi *vl_phi(Z *z, uint32_t n)
{
    uint32_t i;

    for (i = 0; i < z->nphi; i++)
        if (z->phi[i].node == n)
            return &z->phi[i];
    return NULL;
}
static VAcc *vl_acc(Z *z, uint32_t n)
{
    uint32_t i;

    for (i = 0; i < z->nacc; i++)
        if (z->acc[i].node == n)
            return &z->acc[i];
    return NULL;
}

/* A PHI of a loop around this one that starts with a constant and changes by one. */
static int vl_counter(Z *z, uint32_t n, uint32_t *init, uint32_t *step)
{
    const JNode *x = jj_at(z->g, n), *y;
    uint32_t c;

    if (x->op != J_PHI || x->rep != R_I32 || x->in[1] != 2 || x->block == z->h || !is32(z->w, z->g->pool.v[x->in[0]], init))
        return 0;
    y = jj_at(z->g, z->g->pool.v[x->in[0] + 1]);
    if ((y->op != J_IADDW && y->op != J_ISUBW) || y->in[0] != n || !is32(z->w, y->in[1], &c) || c == 0)
        return 0;
    *step = y->op == J_IADDW ? c : 0 - c;
    return 1;
}

/* All counters of a loop go the same number of turns: write them with the one that has the smallest steps. */
static uint32_t vl_main_counter(Z *z, uint32_t n, uint32_t *mul, uint32_t *add)
{
    uint32_t c, i, s, init, step, best = JN_NONE, bi = 0, bs = 0;

    if (!vl_counter(z, n, &init, &step))
        return n;
    for (c = z->g->b.v[jj_at(z->g, n)->block].first; c != JN_NONE && jj_at(z->g, c)->op == J_PHI; c = jj_at(z->g, c)->next)
        if (vl_counter(z, c, &i, &s) && (int32_t)s > 0 && (best == JN_NONE || s < bs)) {
            best = c;
            bi = i;
            bs = s;
        }
    if (best == JN_NONE || best == n || (int32_t)step < 0 || step % bs != 0)
        return n;
    *add = *mul * (init - step / bs * bi);
    *mul *= step / bs;
    return best;
}

/* Add `mul` times the value of `n` to the sum. */
static int vl_lin(Z *z, uint32_t n, uint32_t mul, VLin *l, int depth)
{
    const JNode *x = jj_at(z->g, n);
    uint32_t c, i;
    VLin old;
    VPhi *p;

    if (is32(z->w, n, &c)) {
        l->c += c * mul;
        return 1;
    }
    old = *l;
    if (depth < 10) {
        switch (x->op) {
        case J_IADDW:
            if (vl_lin(z, x->in[0], mul, l, depth + 1) && vl_lin(z, x->in[1], mul, l, depth + 1))
                return 1;
            break;
        case J_ISUBW:
            if (vl_lin(z, x->in[0], mul, l, depth + 1) && vl_lin(z, x->in[1], 0 - mul, l, depth + 1))
                return 1;
            break;
        case J_ISHL:
            if (is32(z->w, x->in[1], &c) && vl_lin(z, x->in[0], mul << (c & 31), l, depth + 1))
                return 1;
            break;
        case J_IMULW:
            if (is32(z->w, x->in[1], &c) && vl_lin(z, x->in[0], mul * c, l, depth + 1))
                return 1;
            break;
        case J_PHI:
            p = x->block == z->h ? vl_phi(z, n) : NULL;
            if (p != NULL && p->kind == VP_COUNT && x->rep == R_I32 && vl_lin(z, p->init, mul, l, depth + 1)) {
                l->stride += p->step * mul;
                return 1;
            }
            break;
        default: break;
        }
    }
    *l = old;
    if (vl_inside(z, n) || (x->rep != R_I32 && x->rep != R_BOOL))
        return 0;
    if (x->op == J_PHI) {
        c = 0;
        n = vl_main_counter(z, n, &mul, &c);
        l->c += c;
    }
    for (i = 0; i < l->n && l->t[i] != n; i++)
        ;
    if (i == 4)
        return 0;
    if (i == l->n) {
        /* in the order of the numbers, so that equal sums look the same */
        for (; i > 0 && l->t[i - 1] > n; i--) {
            l->t[i] = l->t[i - 1];
            l->mul[i] = l->mul[i - 1];
        }
        l->t[i] = n;
        l->mul[i] = 0;
        l->n++;
    }
    l->mul[i] += mul;
    return 1;
}
static __attribute__((noinline)) int vl_sum(Z *z, uint32_t n, VLin *l)
{
    memset(l, 0, sizeof(*l));
    return vl_lin(z, n, 1, l, 0);
}
static int vl_same_terms(const VLin *a, const VLin *b)
{
    return a->n == b->n && memcmp(a->t, b->t, a->n * sizeof(a->t[0])) == 0 && memcmp(a->mul, b->mul, a->n * sizeof(a->mul[0])) == 0;
}

/* The value a sum has when the loop is entered, computed in the current block. */
static uint32_t vl_value(Z *z, const VLin *l, uint32_t c)
{
    uint32_t i, n = JN_NONE;

    for (i = 0; i < l->n; i++) {
        uint32_t t = bin32(z->w, J_IMULW, l->t[i], c32(z->w, l->mul[i]));

        n = n == JN_NONE ? t : bin32(z->w, J_IADDW, n, t);
    }
    return n == JN_NONE ? c32(z->w, c) : bin32(z->w, J_IADDW, n, c32(z->w, c));
}

static int vl_size(int kind)
{
    switch (kind) {
    case JWM_8U: case JWM_8S: case JWM_8L: return 1;
    case JWM_16U: case JWM_16S: case JWM_16L: return 2;
    case JWM_32: case JWM_32L: case JWM_F32: return 4;
    case JWM_64: case JWM_F64: return 8;
    default: return 0;
    }
}
static int vl_signed(int kind) { return kind == JWM_8S || kind == JWM_8L || kind == JWM_16S || kind == JWM_16L || kind == JWM_32L; }

static int vl_add_access(Z *z, uint32_t node, const VLin *l, uint32_t off, int kind, int st, uint32_t at, int lag)
{
    int size = vl_size(kind);
    VGroup *g;
    VAcc *a;
    uint32_t i;
    int64_t d;

    if (size == 0 || z->nacc == VL_ACCS || (int32_t)l->stride <= 0 || l->stride > 4096)
        return 0;
    for (i = 0; i < z->ngrp; i++)
        if (z->grp[i].l.stride == l->stride && vl_same_terms(&z->grp[i].l, l))
            break;
    g = &z->grp[i];
    if (i == z->ngrp) {
        if (i == VL_GROUPS)
            return 0;
        memset(g, 0, sizeof(*g));
        g->l = *l;
        g->lo = INT64_MAX;
        g->hi = INT64_MIN;
        z->ngrp++;
    }
    d = (int32_t)(l->c - g->l.c);
    a = &z->acc[z->nacc++];
    a->node = node;
    a->grp = i;
    a->at = at;
    a->pos = d + off;
    a->kind = (uint8_t)kind;
    a->size = (uint8_t)size;
    a->st = (uint8_t)st;
    a->lag = (uint8_t)lag;
    if (d < g->least)
        g->least = d;
    if (a->pos < g->lo)
        g->lo = a->pos;
    if (a->pos + size > g->hi)
        g->hi = a->pos + size;
    g->writes |= (uint8_t)st;
    g->lags |= (uint8_t)lag;
    return 1;
}

/*
 * A PHI that has what the turn before read from memory. If nothing writes there it has what is at that place still, one step back; and at the
 * start too if its first value was read from there right before the loop.
 */
static int vl_lagging(Z *z, uint32_t n, VLin *l, uint32_t *off, int *kind, int depth)
{
    const JNode *x = jj_at(z->g, n), *y;
    uint32_t c, seen = 0;
    VPhi *p;
    VLin s;

    if (x->op == J_WLD && x->block == z->h) {
        if (x->in[0] != z->base || x->in[1] == JN_NONE || !vl_sum(z, x->in[1], l))
            return 0;
        *off = x->aux;
        *kind = x->type & 0xff;
        return 1;
    }
    p = x->op == J_PHI && x->block == z->h ? vl_phi(z, n) : NULL;
    if (p == NULL || depth == 4 || !vl_lagging(z, p->next, l, off, kind, depth + 1))
        return 0;
    l->c -= l->stride;
    y = jj_at(z->g, p->init);
    if (y->op != J_WLD || y->block != z->pre || (y->type & 0xff) != *kind || y->in[0] != z->base || y->in[1] == JN_NONE || !vl_sum(z, y->in[1], &s))
        return 0;
    if (!vl_same_terms(&s, l) || s.stride != 0 || s.c + y->aux != l->c + *off)
        return 0;
    for (c = z->g->b.v[z->pre].first; c != JN_NONE; c = jj_at(z->g, c)->next) {
        if (c == p->init)
            seen = 1;
        else if (seen && (jj_at(z->g, c)->op == J_WST || (jj_ops[jj_at(z->g, c)->op].flags & OF_CALL)))
            return 0;
    }
    return (int)seen;
}

/* The largest a 32-bit value can be. */
static uint64_t vl_max(Z *z, uint32_t n, int depth)
{
    const uint64_t all = 0xffffffffu;
    const JNode *x = jj_at(z->g, n);
    uint64_t a, b;
    uint32_t c;
    VAcc *q;

    if (is32(z->w, n, &c))
        return c;
    if (x->rep == R_BOOL)
        return 1;
    if (x->rep != R_I32 || depth > 12)
        return all;
    switch (x->op) {
    case J_WLD:
        return (x->type & 0xff) == JWM_8U ? 0xff : (x->type & 0xff) == JWM_16U ? 0xffff : all;
    case J_PHI:
        q = vl_acc(z, n);
        return q == NULL ? all : q->kind == JWM_8U ? 0xff : q->kind == JWM_16U ? 0xffff : all;
    case J_IAND:
        a = vl_max(z, x->in[0], depth + 1), b = vl_max(z, x->in[1], depth + 1);
        return a < b ? a : b;
    case J_IADDW:
        a = vl_max(z, x->in[0], depth + 1) + vl_max(z, x->in[1], depth + 1);
        return a > all ? all : a;
    case J_IMULW:
        a = vl_max(z, x->in[0], depth + 1), b = vl_max(z, x->in[1], depth + 1);
        return b != 0 && a > all / b ? all : a * b;
    case J_ISHL:
        a = is32(z->w, x->in[1], &c) ? vl_max(z, x->in[0], depth + 1) << (c & 31) : all;
        return a > all ? all : a;
    case J_ISHR:
        return is32(z->w, x->in[1], &c) ? vl_max(z, x->in[0], depth + 1) >> (c & 31) : all;
    case J_IOR: case J_IXOR:
        a = vl_max(z, x->in[0], depth + 1) | vl_max(z, x->in[1], depth + 1);
        for (b = 1; b < a; b = b * 2 + 1)
            ;
        return b;
    default: return all;
    }
}

/* A PHI at the start of the new loop, whose value for the next turn is filled in later. */
static uint32_t vl_new_phi(Z *z, int rep, uint32_t init)
{
    uint32_t first = z->g->pool.n, n;
    JBlock *b;

    if (init == JN_NONE || !push(z->w, &z->g->pool, init) || !push(z->w, &z->g->pool, JN_NONE))
        return JN_NONE;
    z->w->cur = z->v;
    n = make(z->w, J_PHI, rep, first, 2, JN_NONE, 0, 0);
    if (n == JN_NONE)
        return n;
    b = &z->g->b.v[z->v];
    jj_at(z->g, n)->next = b->first;
    b->first = n;
    if (b->last == JN_NONE)
        b->last = n;
    return n;
}
static void vl_next(Z *z, uint32_t phi, uint32_t next) { z->g->pool.v[jj_at(z->g, phi)->in[0] + 1] = next; }

/* How far the new loop is, in bytes, for accesses with this step. */
static uint32_t vl_index(Z *z, uint32_t stride)
{
    uint32_t i;

    for (i = 0; i < z->nidx; i++)
        if (z->idx[i].stride == stride)
            return z->idx[i].phi;
    z->nidx++;
    z->idx[i].stride = stride;
    z->idx[i].phi = vl_new_phi(z, R_PTR, c64(z->w, 0));
    z->w->cur = z->v;
    return z->idx[i].phi;
}
/* A 32-bit number as one of 64 bits: only constants differ. */
static uint32_t vl_wide(W *w, uint32_t n)
{
    uint32_t c;

    return is32(w, n, &c) ? c64(w, c) : n;
}

/* What the addresses of a group start from: a node of the block with the checks. */
static uint32_t vl_pointer(Z *z, VGroup *g)
{
    if (g->ptr == JN_NONE) {
        z->w->cur = z->c;
        g->start = vl_value(z, &g->l, g->l.c + (uint32_t)(int32_t)g->least);
        g->ptr = bin64(z->w, JA_ADD, z->base, vl_wide(z->w, g->start));
        z->w->cur = z->v;
    }
    return g->ptr;
}

static int vl_log(uint32_t v) { return v == 1 ? 0 : v == 2 ? 1 : v == 4 ? 2 : 3; }

static uint32_t vl_pack(Z *z, const uint32_t *v, uint32_t m, uint32_t wd);

/* The same operand of all copies. */
static uint32_t vl_operand(Z *z, const uint32_t *v, uint32_t m, uint32_t wd, int k)
{
    uint32_t q[VL_LANES], i;

    for (i = 0; i < m; i++)
        q[i] = jj_at(z->g, v[i])->in[k];
    return vl_pack(z, q, m, wd);
}

static uint32_t vl_load(Z *z, const uint32_t *v, uint32_t m, uint32_t wd)
{
    static const uint8_t wide_u[3] = { 137, 169, 201 }, wide_s[3] = { 135, 167, 199 };
    const VAcc *a = vl_acc(z, v[0]), *b;
    uint32_t i, e, n, ptr, idx, stride;
    int64_t off;

    if (a == NULL || a->st)
        return JN_NONE;
    e = a->size;
    for (i = 1; i < m; i++) {
        b = vl_acc(z, v[i]);
        if (b == NULL || b->st || b->kind != a->kind || b->grp != a->grp || b->pos != a->pos + (int64_t)i * e)
            return JN_NONE;
    }
    stride = z->grp[a->grp].l.stride;
    if (e > wd || e * 8 == wd || (z->u > 1 && stride != m * e) || ((a->kind == JWM_F32 || a->kind == JWM_F64) && e != wd))
        return JN_NONE;
    off = a->pos - z->grp[a->grp].least + (int64_t)z->r * z->u * stride;
    if (off < 0 || off > INT32_MAX)
        return JN_NONE;
    ptr = vl_pointer(z, &z->grp[a->grp]);
    idx = vl_index(z, stride);
    z->w->cur = z->v;
    n = emit(z->w, J_WLD, R_VEC, ptr, idx, JN_NONE, (uint32_t)off, e == wd ? JWM_V128 : e * 2 == wd ? JWM_F64 : JWM_F32);
    for (; e < wd; e *= 2)
        n = v1(z->w, vl_signed(a->kind) ? wide_s[vl_log(e)] : wide_u[vl_log(e)], n);
    return n;
}

static uint32_t vl_make(Z *z, const uint32_t *v, uint32_t m, uint32_t wd)
{
    static const uint8_t add[4] = { 110, 142, 174, 206 }, sub[4] = { 113, 145, 177, 209 }, mul[4] = { 0, 149, 181, 213 }, shl[4] = { 107, 139, 171, 203 };
    static const uint8_t spl[4] = { 15, 16, 17, 18 };
    static const uint8_t f1s[7] = { 224, 225, 106, 104, 103, 105, 227 }, f1d[7] = { 236, 237, 148, 117, 116, 122, 239 };
    JGraph *g = z->g;
    W *w = z->w;
    const JNode *x = jj_at(g, v[0]);
    uint32_t i, a, b, c, n, lanes = 16 / wd, same = 1, outside = 1, k;
    int lg = vl_log(wd), fp = JJ_IS_FP(x->rep);
    VLin l, q;

    if (x->rep == R_BOOL || x->rep == R_VEC || (x->rep == R_F32 && wd != 4) || (x->rep == R_F64 && wd != 8) || (x->rep == R_PTR && wd != 8) || (x->rep == R_I32 && wd == 8))
        return JN_NONE;
    for (i = 0; i < m; i++) {
        same &= v[i] == v[0];
        outside &= !vl_inside(z, v[i]);
        if (jj_at(g, v[i])->rep != x->rep)
            return JN_NONE;
    }
    if (outside) {
        uint8_t bytes[16];
        uint64_t p[2], bits;

        w->cur = z->vp;
        if (same) {
            n = splat(w, fp ? (wd == 4 ? 19 : 20) : spl[lg], v[0]);
            w->cur = z->v;
            return n;
        }
        for (i = 0; i < lanes; i++) {
            const JNode *y = jj_at(g, v[i % m]);

            if (!jj_is_const(y))
                break;
            bits = y->op == J_CONST_I32 ? y->aux : g->consts.v[y->aux];
            memcpy(bytes + i * wd, &bits, wd);          /* the low bytes come first on both processors */
        }
        memcpy(p, bytes, 16);
        n = i == lanes ? vconst(w, p[0], p[1]) : JN_NONE;
        w->cur = z->v;
        return n;
    }
    if (vl_acc(z, v[0]) != NULL)
        return vl_load(z, v, m, wd);
    /* something the turns count */
    if (x->rep == R_I32 && vl_sum(z, v[0], &l)) {
        uint8_t bytes[16];
        uint64_t p[2];
        uint32_t phi, off[VL_LANES];

        off[0] = 0;
        for (i = 1; i < m; i++) {
            if (!vl_sum(z, v[i], &q) || !vl_same_terms(&l, &q) || q.stride != l.stride)
                return JN_NONE;
            off[i] = q.c - l.c;
        }
        for (i = 0; i < lanes; i++) {
            uint32_t t = off[i % m] + l.stride * (i / m + z->r * z->u);

            memcpy(bytes + i * wd, &t, wd);
        }
        memcpy(p, bytes, 16);
        w->cur = z->vp;
        a = v2(w, add[lg], splat(w, spl[lg], vl_value(z, &l, l.c)), vconst(w, p[0], p[1]));
        b = vfill(w, 8 * (int)wd, l.stride * z->u * z->reps);
        phi = vl_new_phi(z, R_VEC, a);
        w->cur = z->v;
        if (phi != JN_NONE)
            vl_next(z, phi, v2(w, add[lg], phi, b));
        return phi;
    }
    for (i = 1; i < m; i++) {
        const JNode *y = jj_at(g, v[i]);

        if (y->op != x->op || y->aux != x->aux || y->type != x->type || !vl_inside(z, v[i]))
            return JN_NONE;
    }
    if (!vl_inside(z, v[0]))
        return JN_NONE;
    switch (x->op) {
    case J_IAND: case J_LBIN: case J_IADDW: case J_ISUBW: case J_IMULW: case J_IOR: case J_IXOR: {
        int op;

        if (x->op == J_IAND && is32(w, x->in[1], &c)) {
            /* a mask that takes nothing off, or only what the lane has not */
            uint32_t s[VL_LANES], lane = wd == 4 ? ~0u : (1u << 8 * wd) - 1;

            for (i = 0; i < m; i++) {
                s[i] = jj_at(g, v[i])->in[0];
                if (!is32(w, jj_at(g, v[i])->in[1], &c) || ((c & lane) != lane && ((((uint64_t)c + 1) & c) != 0 || vl_max(z, s[i], 0) > c)))
                    break;
            }
            if (i == m)
                return vl_pack(z, s, m, wd);
        }
        k = x->op == J_LBIN ? x->aux : x->op == J_IAND ? JA_AND : x->op == J_IADDW ? JA_ADD : x->op == J_ISUBW ? JA_SUB : x->op == J_IMULW ? JA_MUL :
            x->op == J_IOR ? JA_OR : JA_XOR;
        op = k == JA_ADD ? add[lg] : k == JA_SUB ? sub[lg] : k == JA_MUL ? mul[lg] : k == JA_AND ? 78 : k == JA_OR ? 80 : k == JA_XOR ? 81 : 0;
        if (op == 0 || (x->op == J_LBIN && is32(w, x->in[1], &c)))      /* there a constant is signed: seldom, and left alone */
            return JN_NONE;
        a = vl_operand(z, v, m, wd, 0);
        b = a == JN_NONE ? JN_NONE : vl_operand(z, v, m, wd, 1);
        return b == JN_NONE ? JN_NONE : v2(w, op, a, b);
    }
    case J_ISHL: case J_ISHR: case J_ISAR: {
        uint64_t top;

        for (i = 1; i < m; i++)
            if (jj_at(g, v[i])->in[1] != x->in[1])
                return JN_NONE;
        if (wd != 4 && (!is32(w, x->in[1], &c) || (c & 31) >= 8 * wd))
            return JN_NONE;
        if (vl_inside(z, x->in[1]))
            return JN_NONE;
        k = x->op == J_ISHL ? 0 : x->op == J_ISAR ? 1 : 2;
        if (wd != 4 && k != 0) {
            for (i = 0, top = 0; i < m; i++)
                top |= vl_max(z, jj_at(g, v[i])->in[0], 0);
            if (top >> (8 * wd) != 0)
                return JN_NONE;
            k = 2;                  /* the sign bit of the whole number is clear */
        }
        a = vl_operand(z, v, m, wd, 0);
        return a == JN_NONE ? JN_NONE : vshift(w, shl[lg] + (int)k, a, x->in[1]);
    }
    case J_WBI:
        if (!fp || x->aux > JWB_MAX)
            return JN_NONE;
        a = vl_operand(z, v, m, wd, 0);
        b = a == JN_NONE ? JN_NONE : vl_operand(z, v, m, wd, 1);
        return b == JN_NONE ? JN_NONE : v2(w, (wd == 4 ? 228 : 240) + (int)x->aux, a, b);
    case J_WUN: {
        int op = 0;

        if (fp && x->aux >= JWU_ABS && x->aux <= JWU_SQRT) {
            k = x->aux == JWU_ABS ? 0 : x->aux == JWU_NEG ? 1 : x->aux == JWU_NEAREST ? 2 : x->aux == JWU_FLOOR ? 3 : x->aux == JWU_CEIL ? 4 : x->aux == JWU_TRUNC ? 5 : 6;
            op = wd == 4 ? f1s[k] : f1d[k];
        } else if (x->rep == R_F32 && (x->aux == JWU_I2F || x->aux == JWU_I2F + 1)) {
            op = x->aux == JWU_I2F ? 250 : 251;
        }
        a = op == 0 ? JN_NONE : vl_operand(z, v, m, wd, 0);
        return a == JN_NONE ? JN_NONE : v1(w, op, a);
    }
    case J_LSEL: {
        const JNode *y = jj_at(g, x->in[0]);
        uint32_t cs[VL_LANES];
        int op = 0;

        for (i = 0; i < m; i++) {
            const JNode *t = jj_at(g, jj_at(g, v[i])->in[0]);

            cs[i] = jj_at(g, v[i])->in[0];
            if (t->op != y->op || t->aux != y->aux || jj_is_const(t))
                return JN_NONE;
        }
        if (y->op == J_ICMP && wd == 4) {
            switch (y->aux) {
            case JCC_EQ: op = 55; break;
            case JCC_NE: op = 56; break;
            case JCC_LT: op = 57; break;
            case JCC_B: op = 58; break;
            case JCC_GT: op = 59; break;
            case JCC_A: op = 60; break;
            case JCC_LE: op = 61; break;
            case JCC_BE: op = 62; break;
            case JCC_GE: op = 63; break;
            case JCC_AE: op = 64; break;
            default: break;
            }
        } else if (y->op == J_FCMP && ((jj_at(g, y->in[0])->rep == R_F32 && wd == 4) || (jj_at(g, y->in[0])->rep == R_F64 && wd == 8))) {
            op = y->aux == JCC_EQ ? 65 : y->aux == JCC_NE ? 66 : y->aux == JCC_LT ? 67 : y->aux == JCC_GT ? 68 : y->aux == JCC_LE ? 69 : y->aux == JCC_GE ? 70 : 0;
            if (op != 0 && wd == 8)
                op += 6;
        }
        if (op == 0)
            return JN_NONE;
        a = vl_operand(z, cs, m, wd, 0);
        b = a == JN_NONE ? JN_NONE : vl_operand(z, cs, m, wd, 1);
        c = b == JN_NONE ? JN_NONE : v2(w, op, a, b);
        a = c == JN_NONE ? JN_NONE : vl_operand(z, v, m, wd, 1);
        b = a == JN_NONE ? JN_NONE : vl_operand(z, v, m, wd, 2);
        return b == JN_NONE ? JN_NONE : vpick(w, a, b, c);
    }
    default: return JN_NONE;
    }
}

/* The vector with lanes of `wd` bytes that has the values of `v`, one of each copy, for turns that follow each other; or JN_NONE. */
static uint32_t vl_pack(Z *z, const uint32_t *v, uint32_t m, uint32_t wd)
{
    uint32_t i, n, *keep;

    if (stopped(z->w))
        return JN_NONE;
    for (i = 0; i < z->nmemo; i++) {
        const VMemo *q = &z->memo[i];

        if (q->m == m && q->wd == wd && q->r == z->r && memcmp(q->v, v, m * sizeof(*v)) == 0)
            return q->node;
    }
    keep = mem(z->w, m * sizeof(*v));
    if (keep == NULL)
        return JN_NONE;
    memcpy(keep, v, m * sizeof(*v));
    z->w->cur = z->v;
    n = vl_make(z, v, m, wd);
#ifdef VL_TRACE
    if (n == JN_NONE)
        fprintf(stderr, "no vector of %u x %u bytes: node %u, %s\n", m, wd, v[0], jj_ops[jj_at(z->g, v[0])->op].name);
#endif
    z->w->cur = z->v;
    if (stopped(z->w) || z->nmemo == VL_MEMO)
        return JN_NONE;                     /* too much for one loop */
    z->memo[z->nmemo++] = (VMemo){ m, wd, z->r, n, keep };
    return n;
}

/* How often a value is used in the loop. */
static uint32_t vl_uses(Z *z, uint32_t v)
{
    uint32_t c, n = 0;
    int k;

    for (c = z->g->b.v[z->h].first; c != JN_NONE; c = jj_at(z->g, c)->next) {
        JNode *x = jj_at(z->g, c);

        if (x->op == J_PHI)
            continue;
        for (k = 0; k < jj_ninputs(x); k++)
            n += jj_inputs(z->g, x)[k] == v;
    }
    return n;
}

/* What a PHI is: a number that changes by a constant each turn, or a sum over all turns. What is left over may be a value of the turn before. */
static int vl_know_phi(Z *z, VPhi *p)
{
    JGraph *g = z->g;
    const JNode *x = jj_at(g, p->node);
    uint32_t n = p->next, c, step = 0, i, other;
    int k;

    for (k = 0; k < 64 && n != p->node; k++) {
        const JNode *y = jj_at(g, n);

        if (jj_is_const(y) || (y->op != J_IADDW && y->op != J_ISUBW) || !is32(z->w, y->in[1], &c))
            break;
        step += y->op == J_IADDW ? c : 0 - c;
        n = y->in[0];
    }
    if (n == p->node && x->rep == R_I32) {
        p->kind = VP_COUNT;
        p->step = step;
        return 1;
    }
    p->kind = VP_LAG;
    if (x->rep != R_I32 && x->rep != R_PTR)
        return 1;
    n = p->next;
    if (!vl_inside(z, n))
        return 0;
    p->op = jj_at(g, n)->op;
    p->aux = jj_at(g, n)->aux;
    if (p->op != J_IADDW && p->op != J_IAND && p->op != J_IOR && p->op != J_IXOR &&
        !(p->op == J_LBIN && (p->aux == JA_ADD || p->aux == JA_AND || p->aux == JA_OR || p->aux == JA_XOR)))
        return 1;
    if (vl_uses(z, p->node) != 1)
        return 1;
    for (p->m = 0; n != p->node; n = other) {
        const JNode *y = jj_at(g, n);

        if (!vl_inside(z, n) || y->op != p->op || y->aux != p->aux || p->m == VL_LANES * 2 || vl_uses(z, n) > (n == p->next ? 0u : 1u))
            return 1;
        /* the operand that goes on to the PHI: the one that is an operation of this kind, or the PHI itself */
        for (k = 0; k < 2 && y->in[k] != p->node; k++)
            ;
        if (k == 2) {
            const JNode *a = jj_at(g, y->in[0]);

            k = !(vl_inside(z, y->in[0]) && a->op == p->op && a->aux == p->aux);
        }
        other = y->in[k];
        p->leaf[p->m++] = y->in[1 - k];
    }
    if (p->m == 0)
        return 1;
    /* in the order of the copies */
    for (i = 0; i < p->m / 2; i++) {
        other = p->leaf[i];
        p->leaf[i] = p->leaf[p->m - 1 - i];
        p->leaf[p->m - 1 - i] = other;
    }
    p->kind = VP_SUM;
    return 1;
}

/* Can the turns of one vector be done at the same time, first all that reads and then all that writes? */
static int vl_order_holds(Z *z)
{
    uint32_t i, k;
    int32_t d, u = (int32_t)z->u;

    for (i = 0; i < z->nacc; i++) {
        const VAcc *s = &z->acc[i];
        int64_t stride = z->grp[s->grp].l.stride;

        if (!s->st)
            continue;
        for (k = 0; k < z->nacc; k++) {
            const VAcc *a = &z->acc[k];

            if (k == i || a->grp != s->grp)
                continue;
            if (a->lag) {
                /* what was read a turn earlier is read later now: no write may get there at all, which vl_loop checks */
                int64_t gap = (a->pos < s->pos ? s->pos - a->pos : a->pos - s->pos) - 16;

                if (gap < 0)
                    return 0;
                if (gap < z->gap[s->grp])
                    z->gap[s->grp] = gap;
                continue;
            }
            for (d = 1 - u; d < u; d++) {
                int64_t at = a->pos + stride * d;

                if (at + a->size <= s->pos || s->pos + s->size <= at)
                    continue;
                if (a->st || d > 0 || (d == 0 && a->at > s->at))
                    return 0;
            }
        }
    }
    return 1;
}

/* The turns after which the condition for going on fails for the first time, or a smaller number; in the block with the checks. */
static uint32_t vl_turns(Z *z)
{
    W *w = z->w;
    JGraph *g = z->g;
    const JNode *b = jj_at(g, g->b.v[z->h].last), *x = jj_at(g, b->in[0]);
    uint32_t lhs = b->in[0], rhs = c32(w, 0), t, d, ok = JN_NONE, step;
    int cc = JCC_NE, down, k;
    VLin l;

    if (x->op == J_ICMP) {
        lhs = x->in[0];
        rhs = x->in[1];
        cc = (int)x->aux;
    } else if (is_compare(x) || (x->rep != R_I32 && x->rep != R_BOOL)) {
        return JN_NONE;
    }
    if (g->b.v[z->h].succ[0] != z->jump)
        cc = not_cc(J_ICMP, cc);
    if (!vl_inside(z, lhs)) {
        t = lhs;
        lhs = rhs;
        rhs = t;
        cc = swap_cc(cc);
    }
    if (vl_inside(z, rhs) || !vl_sum(z, lhs, &l) || l.stride == 0)
        return JN_NONE;
    down = (int32_t)l.stride < 0;
    step = down ? 0 - l.stride : l.stride;
    t = vl_value(z, &l, l.c);
    if (cc == JCC_NE) {
        d = down ? bin32(w, J_ISUBW, t, rhs) : bin32(w, J_ISUBW, rhs, t);
    } else {
        uint32_t p[2];

        if (down ? cc != JCC_GT && cc != JCC_GE && cc != JCC_A && cc != JCC_AE : cc != JCC_LT && cc != JCC_LE && cc != JCC_B && cc != JCC_BE)
            return JN_NONE;
        p[down] = t;
        p[!down] = rhs;             /* from the first to the second */
        for (k = 0; k < 2; k++) {
            uint32_t c;

            if (cc == JCC_LT || cc == JCC_LE || cc == JCC_GT || cc == JCC_GE)
                p[k] = is32(w, p[k], &c) ? c64(w, (uint64_t)(int64_t)(int32_t)c) : pure(w, J_LEXT, R_PTR, p[k], JN_NONE, JN_NONE, 1, 0);
            else if (is32(w, p[k], &c))
                p[k] = c64(w, c);
        }
        t = bin64(w, JA_SUB, p[1], p[0]);
        {
            uint64_t c;

            if (is64(w, t, &c)) {
                d = c32(w, (int64_t)c > 0 ? (uint32_t)c : 0);
            } else {
                d = pure(w, J_LEXT, R_I32, t, JN_NONE, JN_NONE, 0, 0);
                ok = compare(w, J_LCMP, JCC_GT, t, c64(w, 0));
            }
        }
    }
    if ((step & (step - 1)) == 0) {
        for (k = 0; step >> k != 1; k++)
            ;
        d = bin32(w, J_ISHR, d, c32(w, (uint32_t)k));
    } else {
        d = divide(w, JWD_U, d, c32(w, step));
    }
    return ok == JN_NONE ? d : select_op(w, JWT_I32, ok, d, c32(w, 0));
}

/* Make the vectors for one width of integers. 0: it cannot be done with this one. */
static int vl_body(Z *z, uint32_t width)
{
    static const uint8_t fold[4] = { 110, 142, 174, 206 };
    W *w = z->w;
    uint32_t i, k, r, nrun = 0, u = 0;
    struct { uint32_t v[VL_LANES], m, wd, e; int64_t pos; uint32_t grp; } run[24];

    /* stores next to each other, in vectors */
    for (i = 0; i < z->nacc; i++) {
        const VAcc *s = &z->acc[i];
        uint32_t len = 1, wd, m, lanes, stride = z->grp[s->grp].l.stride, at;
        uint32_t v[VL_LANES * 4];

        if (!s->st)
            continue;
        for (k = 0; k < z->nacc; k++)
            if (z->acc[k].st && z->acc[k].grp == s->grp && z->acc[k].pos == s->pos - s->size && z->acc[k].kind == s->kind)
                break;
        if (k != z->nacc)
            continue;               /* not the first one */
        v[0] = jj_at(z->g, s->node)->in[1];
        for (;;) {
            for (k = 0; k < z->nacc; k++)
                if (z->acc[k].st && z->acc[k].grp == s->grp && z->acc[k].pos == s->pos + (int64_t)len * s->size && z->acc[k].kind == s->kind)
                    break;
            if (k == z->nacc)
                break;
            if (len == VL_LANES * 4)
                return VL_NO;
            v[len++] = jj_at(z->g, z->acc[k].node)->in[1];
        }
        wd = s->size;
        if (jj_at(z->g, v[0])->rep == R_I32 && wd < width)
            wd = width;
        lanes = 16 / wd;
        m = len < lanes ? len : lanes;
        if (lanes % m != 0 || len % m != 0 || (len < lanes && len * s->size != stride) || (u != 0 && u != lanes / m))
            return VL_NO;
        u = lanes / m;
        for (at = 0; at < len; at += m) {
            if (nrun == 24)
                return VL_NO;
            memcpy(run[nrun].v, v + at, m * sizeof(*v));
            run[nrun].m = m;
            run[nrun].wd = wd;
            run[nrun].e = s->size;
            run[nrun].grp = s->grp;
            run[nrun++].pos = s->pos + (int64_t)at * s->size;
        }
    }
    for (i = 0; i < z->nphi; i++) {
        VPhi *p = &z->phi[i];
        uint32_t lanes = jj_at(z->g, p->node)->rep == R_PTR ? 2 : 4, m = p->m < lanes ? p->m : lanes;

        if (p->kind != VP_SUM)
            continue;
        if (lanes % m != 0 || p->m % m != 0 || (u != 0 && u != lanes / m))
            return VL_NO;
        u = lanes / m;
    }
    if (u == 0)
        return VL_NO;
    z->u = u;
    z->nmemo = z->nidx = 0;
    for (i = 0; i < z->ngrp; i++) {
        z->grp[i].ptr = JN_NONE;
        z->gap[i] = INT64_MAX;
    }
#ifdef VL_TRACE
    for (i = 0; i < z->nacc; i++)
        fprintf(stderr, "access node %u group %u at %lld size %u write %d lag %d; group: %u terms, first %u x %u, step %u\n", z->acc[i].node, z->acc[i].grp,
                (long long)z->acc[i].pos, z->acc[i].size, z->acc[i].st, z->acc[i].lag, z->grp[z->acc[i].grp].l.n, z->grp[z->acc[i].grp].l.t[0],
                z->grp[z->acc[i].grp].l.mul[0], z->grp[z->acc[i].grp].l.stride);
#endif
    if (!vl_order_holds(z))
        return VL_NO;
    w->cur = z->v;
    emit(w, J_WPOLL, R_NONE, JN_NONE, JN_NONE, JN_NONE, 1, 0);
    for (i = 0; i < z->nphi; i++) {
        VPhi *p = &z->phi[i];

        if (p->kind == VP_SUM) {
            uint64_t none = p->op == J_IAND || (p->op == J_LBIN && p->aux == JA_AND) ? ~(uint64_t)0 : 0;

            w->cur = z->vp;
            p->out = vl_new_phi(z, R_VEC, vconst(w, none, none));
            p->acc = p->out;
        }
    }
    for (r = 0; r < z->reps; r++) {
        uint32_t made[24];

        z->r = r;
        for (i = 0; i < nrun; i++) {
            made[i] = vl_pack(z, run[i].v, run[i].m, run[i].wd);
            if (made[i] == JN_NONE)
                return VL_NO;
        }
        for (i = 0; i < z->nphi; i++) {
            VPhi *p = &z->phi[i];
            uint32_t wd = jj_at(z->g, p->node)->rep == R_PTR ? 8 : 4, m = p->m < 16 / wd ? p->m : 16 / wd, n;
            int op = p->op == J_IAND ? 78 : p->op == J_IOR ? 80 : p->op == J_IXOR ? 81 : p->op == J_IADDW ? fold[2] :
                     p->aux == JA_ADD ? fold[3] : p->aux == JA_AND ? 78 : p->aux == JA_OR ? 80 : 81;

            if (p->kind != VP_SUM)
                continue;
            for (k = 0; k < p->m; k += m) {
                n = vl_pack(z, p->leaf + k, m, wd);
                if (n == JN_NONE)
                    return VL_NO;
                p->acc = v2(w, op, p->acc, n);
            }
        }
        for (i = 0; i < nrun; i++) {
            VGroup *g = &z->grp[run[i].grp];
            uint32_t n = made[i], wd = run[i].wd, ptr, idx;
            int64_t off = run[i].pos - g->least + (int64_t)r * u * g->l.stride;
            uint64_t top = 0;

            if (off < 0 || off > INT32_MAX)
                return VL_NO;
            ptr = vl_pointer(z, g);
            idx = vl_index(z, g->l.stride);
            w->cur = z->v;
            if (run[i].e < wd) {
                for (k = 0; k < run[i].m; k++)
                    top |= vl_max(z, run[i].v[k], 0);
                if (top >> (8 * run[i].e) != 0) {
                    /* the operation that makes the lanes narrow gives the largest number for what does not fit */
                    w->cur = z->vp;
                    k = vfill(w, 8 * (int)wd, ((uint64_t)1 << 8 * run[i].e) - 1);
                    w->cur = z->v;
                    n = v2(w, 78, n, k);
                }
                for (; wd > run[i].e; wd /= 2)
                    n = v2(w, wd == 4 ? 134 : 102, n, n);
            }
            emit(w, J_WST, R_NONE, ptr, n, idx, (uint32_t)off, run[i].e == run[i].wd ? JWM_V128 : run[i].e * 2 == run[i].wd ? JWM_F64 : JWM_F32);
        }
    }
    for (i = 0; i < z->nphi; i++)
        if (z->phi[i].kind == VP_SUM)
            vl_next(z, z->phi[i].out, z->phi[i].acc);
    return z->nidx != 0 && !stopped(w);
}

static uint32_t vl_block(Z *z, uint32_t idom, uint32_t loop, uint32_t depth)
{
    z->w->loop = loop;
    z->w->depth = depth;
    return new_block(z->w, idom);
}
static void vl_jump(Z *z, uint32_t from, uint32_t to)
{
    z->w->cur = from;
    emit(z->w, J_JUMP, R_NONE, JN_NONE, JN_NONE, JN_NONE, 0, 0);
    z->g->b.v[from].succ[0] = to;
}
static int vl_split(Z *z, uint32_t cond, uint32_t yes, uint32_t no)
{
    if (cond == JN_NONE)
        return 0;
    emit(z->w, J_BRANCH, R_NONE, cond, JN_NONE, JN_NONE, 0, 0);
    z->g->b.v[z->w->cur].succ[0] = yes;
    z->g->b.v[z->w->cur].succ[1] = no;
    return 1;
}

/* What the PHI of the old loop starts with after the new one. */
static uint32_t vl_after(Z *z, VPhi *p)
{
    W *w = z->w;
    uint32_t n, i;
    int wide = jj_at(z->g, p->node)->rep == R_PTR;

    if (p->kind == VP_COUNT)
        return bin32(w, J_IADDW, p->init, bin32(w, J_IMULW, z->total, c32(w, p->step)));
    if (p->kind == VP_SUM) {
        n = p->init;
        for (i = 0; i < (wide ? 2u : 4u); i++) {
            uint32_t x = vlane(w, wide ? 29 : 27, (int)i, p->acc, JN_NONE);

            n = wide ? bin64(w, (int)p->aux, n, x) : bin32(w, (int)p->op, n, x);
        }
        return n;
    }
    {
        const VAcc *a = vl_acc(z, p->node);
        const VGroup *g = &z->grp[a->grp];
        uint32_t at = bin64(w, JA_MUL, vl_wide(w, z->total), c64(w, g->l.stride));

        return emit(w, J_WLD, jj_at(z->g, p->node)->rep, g->ptr, at, JN_NONE, (uint32_t)(a->pos - g->least), a->kind);
    }
}

/* One block, and one that only jumps back. */
static int vl_shape(Z *z, const JLoop *lp)
{
    JGraph *g = z->g;
    const JBlock *h = &g->b.v[lp->header];

    z->h = lp->header;
    z->jump = lp->latch;
    if (z->jump == JN_NONE || z->jump == z->h || h->npreds != 2 || h->last == JN_NONE || jj_at(g, h->last)->op != J_BRANCH)
        return VL_NO;
    if (g->b.v[z->jump].first != g->b.v[z->jump].last || jj_at(g, g->b.v[z->jump].last)->op != J_JUMP || g->pool.v[h->preds + 1] != z->jump)
        return VL_NO;
    if (h->succ[0] != z->jump && h->succ[1] != z->jump)
        return VL_NO;
    z->pre = g->pool.v[h->preds];
    if (jj_at(g, g->b.v[z->pre].last)->op != J_JUMP || g->b.v[z->pre].succ[0] != z->h)
        return VL_NO;
    return 1;
}

/* Put the blocks into the function. */
static int vl_wire(Z *z, uint32_t loop, uint32_t up, uint32_t old_order)
{
    W *w = z->w;
    JGraph *g = z->g;
    JLoop l;
    uint32_t i, first;

    for (i = 0; i < 7; i++)
        if (!push(w, &g->order, 0))
            return -1;
    for (i = 0; i < old_order && g->order.v[i] != z->h; i++)
        ;
    memmove(&g->order.v[i + 7], &g->order.v[i], (old_order - i) * sizeof(uint32_t));
    g->order.v[i] = z->c;
    g->order.v[i + 1] = z->vp;
    g->order.v[i + 2] = z->v;
    g->order.v[i + 3] = z->vj;
    g->order.v[i + 4] = z->vx;
    g->order.v[i + 5] = z->s0;
    g->order.v[i + 6] = z->in;
    g->b.v[z->pre].succ[0] = z->c;
    g->b.v[z->v].preds = g->pool.n;
    g->b.v[z->v].npreds = 2;
    if (!push(w, &g->pool, z->vp) || !push(w, &g->pool, z->vj))
        return -1;
    g->b.v[z->in].preds = g->pool.n;
    g->b.v[z->in].npreds = 2;
    if (!push(w, &g->pool, z->s0) || !push(w, &g->pool, z->vx))
        return -1;
    g->pool.v[g->b.v[z->h].preds] = z->in;
    g->b.v[z->h].idom = z->in;
    for (i = z->nphi; i-- > 0;) {
        VPhi *p = &z->phi[i];
        uint32_t n;

        first = g->pool.n;
        if (!push(w, &g->pool, p->init) || !push(w, &g->pool, p->out))
            return -1;
        w->cur = z->in;
        n = make(w, J_PHI, jj_at(g, p->node)->rep, first, 2, JN_NONE, 0, 0);
        if (n == JN_NONE)
            return -1;
        jj_at(g, n)->next = g->b.v[z->in].first;
        g->b.v[z->in].first = n;
        g->pool.v[jj_at(g, p->node)->in[0]] = n;
    }
    memset(&l, 0, sizeof(l));
    l.header = z->v;
    l.preheader = z->vp;
    l.latch = z->vj;
    l.parent = up;
    l.snap = JN_NONE;
    l.nohoist = 1;
    g->loops.v[loop].preheader = z->in;
    return push(w, &g->loops, l) ? 1 : -1;
}

static int vl_loop(Z *z, uint32_t loop)
{
    W *w = z->w;
    JGraph *g = z->g;
    JLoop *lp = &g->loops.v[loop];
    JBlock *h = &g->b.v[lp->header];
    uint32_t c, i, k, at = 0, up = lp->parent, depth = h->depth, nodes = 0, wd, span, size, all, pairs = 0, cnt, zero, old_order = g->order.n;

    if (!vl_shape(z, lp))
        return VL_NO;
    z->nphi = z->nacc = z->ngrp = 0;
    z->base = JN_NONE;
    for (c = h->first; c != JN_NONE; c = jj_at(g, c)->next) {
        const JNode *n = jj_at(g, c);

        nodes++;
        if (n->op == J_PHI) {
            VPhi *p = &z->phi[z->nphi];

            if (z->nphi == VL_PHIS)
                return VL_NO;
            memset(p, 0, sizeof(*p));
            p->node = c;
            p->init = g->pool.v[n->in[0]];
            p->next = g->pool.v[n->in[0] + 1];
            z->nphi++;
        } else if (n->op == J_WLD || n->op == J_WST) {
            const JNode *b = jj_at(g, n->in[0]);

            if (b->op != J_WIL || b->aux != offsetof(JWInstance, mem_base) || jj_is_const(b))
                return VL_NO;
            z->base = n->in[0];
        } else if (!(jj_ops[n->op].flags & (OF_PURE | OF_TERM)) && n->op != J_WPOLL && n->op != J_WBOUND) {
            return VL_NO;
        }
    }
    if (z->base == JN_NONE || nodes > 400)
        return VL_NO;
    for (i = 0; i < z->nphi; i++)
        if (!vl_know_phi(z, &z->phi[i]))
            return VL_NO;
    for (c = h->first; c != JN_NONE; c = jj_at(g, c)->next, at++) {
        const JNode *n = jj_at(g, c);
        int st = n->op == J_WST;
        VLin s;

        if (n->op != J_WLD && !st)
            continue;
        if (n->in[1 + st] == JN_NONE || !vl_sum(z, n->in[1 + st], &s) || !vl_add_access(z, c, &s, n->aux, n->type & 0xff, st, at, 0))
            return VL_NO;
    }
    for (i = 0; i < z->nphi; i++) {
        uint32_t off = 0;
        int kind = 0;
        VLin s;

        if (z->phi[i].kind != VP_LAG)
            continue;
        if (!vl_lagging(z, z->phi[i].node, &s, &off, &kind, 0) || !vl_add_access(z, z->phi[i].node, &s, off, kind, 0, 0, 1))
            return VL_NO;
    }
    /* checks of single accesses are covered if they ask for no more than those do */
    for (c = h->first; c != JN_NONE; c = jj_at(g, c)->next) {
        const JNode *n = jj_at(g, c);

        if (n->op != J_WBOUND)
            continue;
        for (i = 0; i < z->nacc; i++) {
            const JNode *a = jj_at(g, z->acc[i].node);

            if (a->op != J_PHI && a->in[1 + z->acc[i].st] == n->in[0] && (uint64_t)a->aux + z->acc[i].size >= n->aux)
                break;
        }
        if (i == z->nacc)
            return VL_NO;
    }
    for (i = 0; i < z->ngrp; i++)
        for (k = i + 1; k < z->ngrp; k++)
            pairs += z->grp[i].writes || z->grp[k].writes;
    if (pairs > 8)
        return VL_NO;

    z->reps = nodes <= 20 ? 2 : 1;
    for (wd = 1; ; wd *= 2) {
        uint32_t nb = g->b.n;

        if (wd == 8)
            return VL_NO;
        z->c = vl_block(z, z->pre, up, depth - 1);
        z->vp = vl_block(z, z->c, up, depth - 1);
        z->v = vl_block(z, z->vp, g->loops.n + 1, depth);
        z->vj = vl_block(z, z->v, g->loops.n + 1, depth);
        z->vx = vl_block(z, z->v, up, depth - 1);
        z->s0 = vl_block(z, z->c, up, depth - 1);
        z->in = vl_block(z, z->c, up, depth - 1);
        if (stopped(w))
            return VL_NO;
        memset(w->tab, 0xff, HASH * sizeof(uint32_t));
        if (vl_body(z, wd))
            break;
        g->b.n = nb;
        if (stopped(w))
            return VL_NO;
    }
    /* how many turns, and whether everything they touch is where it may be */
    w->cur = z->c;
    zero = c32(w, 0);
    cnt = vl_turns(z);
    if (cnt == JN_NONE) {
        g->b.n = z->c;
        return VL_NO;
    }
    k = z->u * z->reps;
    for (i = 0; k >> i != 1; i++)
        ;
    cnt = bin32(w, J_ISHR, cnt, c32(w, i));
    if (is32(w, cnt, &c) && c < 2) {
        g->b.n = z->c;
        return VL_NO;
    }
    for (i = 0; i < z->ngrp; i++) {
        VGroup *q = &z->grp[i];

        vl_pointer(z, q);
        w->cur = z->c;
        q->span = bin64(w, JA_MUL, vl_wide(w, cnt), c64(w, (uint64_t)q->l.stride * k));
        q->span = bin64(w, JA_ADD, bin64(w, JA_ADD, vl_wide(w, q->start), q->span), c64(w, (uint64_t)(q->hi - q->least - (int64_t)q->l.stride)));
    }
    all = cnt;
    size = field(w, offsetof(JWInstance, mem_size), JWM_64, R_PTR);
    for (i = 0; i < z->ngrp; i++)
        cnt = select_op(w, JWT_I32, compare(w, J_LCMP, JCC_LE, z->grp[i].span, size), cnt, zero);
    for (i = 0; i < z->ngrp; i++)
        if (z->gap[i] != INT64_MAX)
            cnt = select_op(w, JWT_I32, compare(w, J_LCMP, JCC_LE, bin64(w, JA_MUL, vl_wide(w, all), c64(w, (uint64_t)z->grp[i].l.stride * z->u * z->reps)), c64(w, (uint64_t)z->gap[i])), cnt, zero);
    for (i = 0; i < z->ngrp; i++)
        for (k = i + 1; k < z->ngrp; k++) {
            VGroup *p = &z->grp[i], *q = &z->grp[k];
            uint32_t ps, qs, t;

            if (!p->writes && !q->writes)
                continue;
            ps = bin64(w, JA_ADD, vl_wide(w, p->start), c64(w, (uint64_t)(p->lo - p->least)));
            qs = bin64(w, JA_ADD, vl_wide(w, q->start), c64(w, (uint64_t)(q->lo - q->least)));
            t = select_op(w, JWT_I32, compare(w, J_LCMP, JCC_LE, p->span, qs), cnt, zero);
            cnt = select_op(w, JWT_I32, compare(w, J_LCMP, JCC_LE, q->span, ps), cnt, t);
        }
    if (is32(w, cnt, &c) || stopped(w)) {
        g->b.n = z->c;
        return VL_NO;
    }
    w->cur = z->c;
    vl_split(z, emit(w, J_ICMP, R_BOOL, cnt, c32(w, 1), JN_NONE, JCC_A, 0), z->vp, z->s0);
    w->cur = z->vp;
    z->total = bin32(w, J_IMULW, cnt, c32(w, z->u * z->reps));
    span = bin64(w, JA_MUL, vl_wide(w, cnt), c64(w, (uint64_t)z->idx[0].stride * z->u * z->reps));
    vl_jump(z, z->vp, z->v);
    w->cur = z->v;
    for (i = 0; i < z->nidx; i++) {
        z->idx[i].next = bin64(w, JA_ADD, z->idx[i].phi, c64(w, (uint64_t)z->idx[i].stride * z->u * z->reps));
        vl_next(z, z->idx[i].phi, z->idx[i].next);
    }
    vl_split(z, emit(w, J_LCMP, R_BOOL, z->idx[0].next, span, JN_NONE, JCC_NE, 0), z->vj, z->vx);
    vl_jump(z, z->vj, z->v);
    vl_jump(z, z->s0, z->in);
    w->cur = z->vx;
    for (i = 0; i < z->nphi; i++)
        z->phi[i].out = vl_after(z, &z->phi[i]);
    vl_jump(z, z->vx, z->in);
    vl_jump(z, z->in, z->h);
    if (stopped(w)) {
        g->b.n = z->c;
        return VL_NO;
    }
    return vl_wire(z, loop, up, old_order);
}

/*
 * A loop that stays as it is, with checks of addresses that change by the same amount on every turn. When the last of them is inside the memory all
 * are. So these are compared once, in front of a copy of the loop without the checks, and the loop as it was does the last turn, or everything.
 */
static int vl_free(Z *z, uint32_t loop)
{
    W *w = z->w;
    JGraph *g = z->g;
    JLoop *lp = &g->loops.v[loop];
    JBlock *h = &g->b.v[lp->header];
    struct { VLin l; uint32_t end, node; } chk[8];
    uint32_t c, i, k, n, nchk = 0, nodes = 0, up = lp->parent, depth = h->depth, old_order = g->order.n, old_nodes = g->n.n, cnt, size, zero, left, *with;

    if (!vl_shape(z, lp))
        return VL_NO;
    z->nphi = 0;
    for (c = h->first; c != JN_NONE; c = jj_at(g, c)->next) {
        const JNode *x = jj_at(g, c);

        nodes++;
        if (x->op == J_PHI) {
            VPhi *p = &z->phi[z->nphi];

            if (z->nphi == VL_PHIS || x->in[1] != 2)
                return VL_NO;
            memset(p, 0, sizeof(*p));
            p->node = c;
            p->init = g->pool.v[x->in[0]];
            p->next = g->pool.v[x->in[0] + 1];
            z->nphi++;
        } else if (x->op != J_WLD && x->op != J_WST && x->op != J_WBOUND && x->op != J_WPOLL && x->op != J_WIL && c != h->last && !(jj_ops[x->op].flags & OF_PURE)) {
            return VL_NO;
        }
    }
    if (nodes > 200)
        return VL_NO;
    for (i = 0; i < z->nphi; i++)
        if (!vl_know_phi(z, &z->phi[i]))
            z->phi[i].kind = VP_LAG;
    for (c = h->first; c != JN_NONE; c = jj_at(g, c)->next) {
        const JNode *x = jj_at(g, c);
        VLin l;

        if (x->op != J_WBOUND || x->in[0] == JN_NONE || !vl_inside(z, x->in[0]) || jj_at(g, x->in[0])->rep != R_I32)
            continue;
        if (nchk == 8 || !vl_sum(z, x->in[0], &l) || (int32_t)l.stride <= 0 || l.stride > 0x100000)
            continue;
        chk[nchk].l = l;
        chk[nchk].end = x->aux;
        chk[nchk++].node = c;
    }
    if (nchk == 0)
        return VL_NO;
    z->c = vl_block(z, z->pre, up, depth - 1);
    z->vp = vl_block(z, z->c, up, depth - 1);
    z->v = vl_block(z, z->vp, g->loops.n + 1, depth);
    z->vj = vl_block(z, z->v, g->loops.n + 1, depth);
    z->vx = vl_block(z, z->v, up, depth - 1);
    z->s0 = vl_block(z, z->c, up, depth - 1);
    z->in = vl_block(z, z->c, up, depth - 1);
    with = jj_alloc_raw(g->a, old_nodes * sizeof(uint32_t));
    if (stopped(w) || with == NULL)
        return with == NULL ? -1 : VL_NO;
    memset(w->tab, 0xff, HASH * sizeof(uint32_t));
    w->cur = z->c;
    zero = c32(w, 0);
    cnt = vl_turns(z);
    if (cnt == JN_NONE || (is32(w, cnt, &c) && c < 4)) {
        g->b.n = z->c;
        return VL_NO;
    }
    n = cnt;
    size = field(w, offsetof(JWInstance, mem_size), JWM_64, R_PTR);
    for (i = 0; i < nchk; i++) {
        uint32_t last = bin64(w, JA_MUL, vl_wide(w, n), c64(w, chk[i].l.stride));

        last = bin64(w, JA_ADD, bin64(w, JA_ADD, vl_wide(w, vl_value(z, &chk[i].l, chk[i].l.c)), last), c64(w, chk[i].end));
        cnt = select_op(w, JWT_I32, compare(w, J_LCMP, JCC_LE, last, size), cnt, zero);
    }
    if (is32(w, cnt, &c) || stopped(w)) {
        g->b.n = z->c;
        return VL_NO;
    }
    w->cur = z->c;
    vl_split(z, emit(w, J_ICMP, R_BOOL, cnt, c32(w, 3), JN_NONE, JCC_A, 0), z->vp, z->s0);
    vl_jump(z, z->vp, z->v);
    for (i = 0; i < old_nodes; i++)
        with[i] = i;
    left = vl_new_phi(z, R_I32, cnt);
    for (i = z->nphi; i-- > 0;)
        with[z->phi[i].node] = vl_new_phi(z, jj_at(g, z->phi[i].node)->rep, z->phi[i].init);
    h = &g->b.v[z->h];              /* the new blocks may have moved it */
    w->cur = z->v;
    for (c = h->first; c != h->last && !stopped(w); c = jj_at(g, c)->next) {
        JNode x = *jj_at(g, c);
        uint32_t in[3];
        int nin = jj_ninputs(&x);

        if (x.op == J_PHI)
            continue;
        for (i = 0; i < nchk && chk[i].node != c; i++)
            ;
        if (i != nchk)
            continue;
        if (nin > 3)
            break;
        for (k = 0; k < 3; k++)
            in[k] = k < (uint32_t)nin && x.in[k] != JN_NONE ? with[x.in[k]] : x.in[k];
        with[c] = n = emit(w, x.op, x.rep, in[0], in[1], in[2], x.aux, x.type);
        if (n == JN_NONE)
            break;
        jj_at(g, n)->flags = x.flags;
    }
    if (c != h->last || left == JN_NONE || stopped(w)) {
        g->b.n = z->c;
        return VL_NO;
    }
    n = bin32(w, J_ISUBW, left, c32(w, 1));
    vl_next(z, left, n);
    for (i = 0; i < z->nphi; i++) {
        z->phi[i].out = with[z->phi[i].next];
        vl_next(z, with[z->phi[i].node], z->phi[i].out);
    }
    vl_split(z, emit(w, J_ICMP, R_BOOL, n, c32(w, 0), JN_NONE, JCC_NE, 0), z->vj, z->vx);
    vl_jump(z, z->vj, z->v);
    vl_jump(z, z->s0, z->in);
    vl_jump(z, z->vx, z->in);
    vl_jump(z, z->in, z->h);
    if (stopped(w)) {
        g->b.n = z->c;
        return VL_NO;
    }
    return vl_wire(z, loop, up, old_order);
}

int jw_vectorize(JWComp *c, JGraph *g)
{
    uint32_t i, n = g->loops.n, done = 0;
    uint8_t *outer = jj_alloc(g->a, n + 1);
    Z *z = NULL;
    int r;

    if (outer == NULL)
        return -1;
    g->max_nodes = g->n.n + 20000;
    for (i = 0; i < n; i++)
        if (g->loops.v[i].parent != 0)
            outer[g->loops.v[i].parent - 1] = 1;
    for (i = 0; i < n && g->b.n + 7 < JW_MAX_BLOCKS && g->loops.n + 1 < JW_MAX_LOOPS; i++) {
        if (outer[i] || g->loops.v[i].has_call || g->loops.v[i].latch == JN_NONE)
            continue;
        if (z == NULL) {
            z = jj_alloc(g->a, sizeof(*z));
            if (z == NULL || (z->w = jj_alloc(g->a, sizeof(W))) == NULL || (z->w->tab = jj_alloc(g->a, HASH * sizeof(uint32_t))) == NULL)
                return -1;
            z->w->c = c;
            z->w->m = c->m;
            z->w->a = g->a;
            z->w->g = z->g = g;
        }
        z->w->gen = z->w->live = 1;
        z->w->err = JWB_OK;
        r = vl_loop(z, i);
        if (r == 0 && !c->guard && z->w->err != JWB_MEMORY) {
            z->w->gen = z->w->live = 1;
            z->w->err = JWB_OK;
            r = vl_free(z, i);
        }
        if (r < 0 || z->w->err == JWB_MEMORY)
            return -1;
        done += (uint32_t)r;
    }
    return (int)done;
}
