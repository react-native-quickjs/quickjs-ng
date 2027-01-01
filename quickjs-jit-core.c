/*
 * The compiler's back end by itself: see quickjs-jit-core.h.
 */
#include "quickjs-jit.h"

#if QJS_JIT
#include <stdio.h>
#include <stdlib.h>
#include "quickjs-jit-core.h"
#include "quickjs-jit-asm.h"

typedef struct QCSym { char *name; uint32_t def; uint64_t off; uint8_t sect; } QCSym;       /* def: defined here; sect 1 code, 2 data */
typedef struct QCRel { uint32_t at, sym; uint8_t kind; } QCRel;
enum { QR_CALL, QR_LINK };          /* a call; a load from a table, in x64 one place, in arm64 two instructions */

struct QCModule {
    JJArena arena;                  /* of the function being compiled */
    uint8_t *text, *data;
    size_t ntext, ctext, ndata, cdata;
    QCSym *sym;     uint32_t nsym, csym;
    QCRel *rel;     uint32_t nrel, crel;
    int oom;
};

struct QCFunc {
    QCModule *m;
    JGraph g;
    JJInput in;
    JJLayout lay;
    char *name;
    uint32_t cur, nparams;
    uint32_t *bp;                   /* per block: its first parameter's node */
    JJ_VEC(uint32_t) edges;         /* from, to, first argument, count */
};

static int room(QCModule *m, void *vec, size_t elem, uint32_t *cap, uint32_t need)
{
    void **v = vec, *p;
    uint32_t c = *cap ? *cap : 64;

    if (need <= *cap)
        return 1;
    while (c < need)
        c *= 2;
    p = realloc(*v, c * elem);
    if (p == NULL) {
        m->oom = 1;
        return 0;
    }
    *v = p;
    *cap = c;
    return 1;
}

static size_t put_bytes(QCModule *m, uint8_t **v, size_t *n, size_t *cap, const void *p, size_t len, size_t align)
{
    size_t at = (*n + align - 1) & ~(align - 1);

    if (at + len > *cap) {
        size_t c = (at + len) * 2 + 4096;
        uint8_t *q = realloc(*v, c);

        if (q == NULL) {
            m->oom = 1;
            return 0;
        }
        *v = q;
        *cap = c;
    }
    memset(*v + *n, 0, at - *n);
    if (p != NULL)
        memcpy(*v + at, p, len);
    else
        memset(*v + at, 0, len);
    *n = at + len;
    return at;
}

QCModule *qc_module_new(void)
{
    QCModule *m = calloc(1, sizeof(*m));

    if (m != NULL && jj_arena_init(&m->arena, NULL) < 0) {
        free(m);
        return NULL;
    }
    return m;
}

void qc_module_free(QCModule *m)
{
    uint32_t i;

    for (i = 0; i < m->nsym; i++)
        free(m->sym[i].name);
    free(m->sym);
    free(m->rel);
    free(m->text);
    free(m->data);
    jj_arena_free(&m->arena);
    free(m);
}

uint32_t qc_symbol(QCModule *m, const char *name)
{
    uint32_t i;

    for (i = 0; i < m->nsym; i++)
        if (!strcmp(m->sym[i].name, name))
            return i;
    if (!room(m, &m->sym, sizeof(QCSym), &m->csym, m->nsym + 1))
        return 0;
    memset(&m->sym[m->nsym], 0, sizeof(QCSym));
    m->sym[m->nsym].name = strdup(name);
    if (m->sym[m->nsym].name == NULL) {
        m->oom = 1;
        return 0;
    }
    return m->nsym++;
}

/* ---- building ---- */

static int rep_of(int type)
{
    static const uint8_t r[] = { R_NONE, R_I32, R_PTR, R_F64, R_BOOL };
    return r[type];
}

static uint32_t node(QCFunc *f, int op, int rep, uint32_t a, uint32_t b, uint32_t c, uint32_t aux)
{
    JGraph *g = &f->g;
    JNode n;
    JBlock *bl = &g->b.v[f->cur];
    uint32_t id = g->n.n;

    if (g->failed)
        return 0;
    memset(&n, 0, sizeof(n));
    n.op = (uint16_t)op;
    n.rep = (uint8_t)rep;
    n.block = (uint16_t)f->cur;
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

uint32_t qc_block(QCFunc *f, int nparams, const uint8_t *types)
{
    JGraph *g = &f->g;
    JBlock b;
    uint32_t save = f->cur, id = g->b.n;
    int i;

    memset(&b, 0, sizeof(b));
    b.first = b.last = b.succ[0] = b.succ[1] = b.idom = JN_NONE;
    if (id >= JJ_MAX_BLOCKS || !jj_push(g->a, &g->b, b) || !jj_push(g->a, &g->order, id)) {
        g->failed = 1;
        return 0;
    }
    f->cur = id;
    f->bp[id] = g->n.n;
    for (i = 0; i < nparams; i++)
        node(f, J_PHI, rep_of(types[i]), 0, 0, JN_NONE, 0);
    f->cur = save;
    return id;
}

QCFunc *qc_func_begin(QCModule *m, const char *name, int nparams, const uint8_t *types)
{
    JJArena *a = &m->arena;
    QCFunc *f;
    int i;
    uint32_t ng = 0, nf = 0;

    jj_arena_reset(a);
    f = jj_alloc(a, sizeof(*f));
    if (f == NULL)
        return NULL;
    f->m = m;
    f->name = strdup(name);
    f->in.link = 1;
    f->in.lay = f->g.lay = &f->lay;
#if defined(__aarch64__)
    f->lay.has_sse41 = 1;           /* what it stands for is part of every processor */
#endif
    f->g.in = &f->in;
    f->g.a = a;
    f->g.cabi = 1;
    f->g.reason = jj_alloc_raw(a, JJ_MAX_NODES);
    f->g.blame = jj_alloc_raw(a, JJ_MAX_NODES * sizeof(uint32_t));
    f->bp = jj_alloc(a, JJ_MAX_BLOCKS * sizeof(uint32_t));
    if (a->oom || f->name == NULL)
        f->g.failed = 1;
    else
        qc_block(f, 0, NULL);
    f->nparams = (uint32_t)nparams;
    for (i = 0; i < nparams; i++) {
        int fp = types[i] == QC_F64;

        if (fp ? nf == 8 : ng == JJ_NARG_REGS)
            f->g.failed = 1;
        node(f, J_LPARAM, rep_of(types[i]), JN_NONE, JN_NONE, JN_NONE, fp ? nf++ : ng++);
    }
    return f;
}

QCVal qc_param(QCFunc *f, int i) { (void)f; return (QCVal)i; }
QCVal qc_block_param(QCFunc *f, uint32_t block, int i) { return f->bp[block] + (uint32_t)i; }
void qc_switch_to(QCFunc *f, uint32_t block) { f->cur = block; }
void qc_block_cold(QCFunc *f, uint32_t block) { f->g.b.v[block].cold = 1; }

static uint32_t konst(QCFunc *f, uint64_t v)
{
    if (!jj_push(f->g.a, &f->g.consts, v))
        f->g.failed = 1;
    return f->g.consts.n - 1;
}

QCVal qc_iconst(QCFunc *f, int type, int64_t v)
{
    if (type == QC_I32)
        return node(f, J_CONST_I32, R_I32, JN_NONE, JN_NONE, JN_NONE, (uint32_t)v);
    if (type == QC_BOOL)
        return node(f, J_CONST_BOOL, R_BOOL, JN_NONE, JN_NONE, JN_NONE, v != 0);
    /* a front end's 64-bit number is a number, never an address: small ones only, the rest is put together */
    if (v == (int64_t)(uint32_t)v)
        return node(f, J_CONST, R_PTR, JN_NONE, JN_NONE, JN_NONE, konst(f, (uint64_t)v));
    return qc_bin(f, QC_OR, qc_bin(f, QC_SHL, qc_iconst(f, QC_I64, (int64_t)((uint64_t)v >> 32)), qc_iconst(f, QC_I32, 32)),
                  qc_iconst(f, QC_I64, (int64_t)(uint32_t)v));
}

QCVal qc_fconst(QCFunc *f, double d)
{
    uint64_t v;

    memcpy(&v, &d, 8);
    return node(f, J_CONST_F64, R_F64, JN_NONE, JN_NONE, JN_NONE, konst(f, v));
}

QCVal qc_bin(QCFunc *f, int op, QCVal a, QCVal b)
{
    static const uint8_t i32[] = { J_IADDW, J_ISUBW, J_IAND, J_IOR, J_IXOR, J_ISHL, J_ISHR, J_ISAR, J_IMULW };
    static const uint8_t lop[] = { JA_ADD, JA_SUB, JA_AND, JA_OR, JA_XOR, JA_SHL, JA_SHR, JA_SAR, JA_MUL };
    int rep = f->g.failed ? R_I32 : jj_at(&f->g, a)->rep;

    if (rep == R_F64) {
        int o = op == QC_ADD ? J_FADD : op == QC_SUB ? J_FSUB : op == QC_MUL ? J_FMUL : op == QC_DIV ? J_FDIV : J_NOP;

        if (o == J_NOP)
            f->g.failed = 1;
        return node(f, o, R_F64, a, b, JN_NONE, 0);
    }
    if (op >= QC_DIV) {
        f->g.failed = 1;
        return 0;
    }
    if (rep == R_PTR)
        return node(f, J_LBIN, R_PTR, a, b, JN_NONE, lop[op]);
    return node(f, i32[op], R_I32, a, b, JN_NONE, 0);
}

QCVal qc_cmp(QCFunc *f, int cc, QCVal a, QCVal b)
{
    int rep = f->g.failed ? R_I32 : jj_at(&f->g, a)->rep;

    return node(f, rep == R_F64 ? J_FCMP : rep == R_PTR ? J_LCMP : J_ICMP, R_BOOL, a, b, JN_NONE, (uint32_t)cc);
}

QCVal qc_ext(QCFunc *f, int is_signed, QCVal a) { return node(f, J_LEXT, R_PTR, a, JN_NONE, JN_NONE, is_signed != 0); }
QCVal qc_trunc(QCFunc *f, QCVal a) { return node(f, J_LEXT, R_I32, a, JN_NONE, JN_NONE, 0); }
QCVal qc_i2f(QCFunc *f, QCVal a) { return node(f, J_I32_TO_F64, R_F64, a, JN_NONE, JN_NONE, 0); }

static uint32_t mem_aux(QCFunc *f, int mem, int32_t off)
{
    if (off < -(1 << 23) || off >= 1 << 23)
        f->g.failed = 1;
    return (uint32_t)mem << 24 | ((uint32_t)off & 0xffffff);
}

QCVal qc_load(QCFunc *f, int mem, QCVal base, int32_t off)
{
    return node(f, J_LLD, mem == QC_LDF64 ? R_F64 : mem == QC_LD64 ? R_PTR : R_I32, base, JN_NONE, JN_NONE, mem_aux(f, mem, off));
}

void qc_store(QCFunc *f, int mem, QCVal base, int32_t off, QCVal v) { node(f, J_LST, R_NONE, base, v, JN_NONE, mem_aux(f, mem, off)); }

QCVal qc_select(QCFunc *f, QCVal cond, QCVal a, QCVal b)
{
    return node(f, J_LSEL, f->g.failed ? R_I32 : jj_at(&f->g, a)->rep, cond, a, b, 0);
}

QCVal qc_call(QCFunc *f, uint32_t sym, int type, int n, const QCVal *args)
{
    uint32_t start = f->g.pool.n;
    int i;

    for (i = 0; i < n; i++)
        if (!jj_push(f->g.a, &f->g.pool, args[i]))
            f->g.failed = 1;
    return node(f, J_LCALL, rep_of(type), start, (uint32_t)n, JN_NONE, sym);
}

static void edge(QCFunc *f, uint32_t to, int n, const QCVal *args)
{
    uint32_t start = f->g.pool.n;
    int i;

    for (i = 0; i < n; i++)
        if (!jj_push(f->g.a, &f->g.pool, args[i]))
            f->g.failed = 1;
    if (!jj_push(f->g.a, &f->edges, f->cur) || !jj_push(f->g.a, &f->edges, to) || !jj_push(f->g.a, &f->edges, start) ||
        !jj_push(f->g.a, &f->edges, (uint32_t)n))
        f->g.failed = 1;
}

void qc_jump(QCFunc *f, uint32_t block, int n, const QCVal *args)
{
    if (f->g.failed)
        return;
    node(f, J_JUMP, R_NONE, JN_NONE, JN_NONE, JN_NONE, 0);
    f->g.b.v[f->cur].succ[0] = block;
    edge(f, block, n, args);
}

void qc_branch(QCFunc *f, QCVal cond, uint32_t yes, uint32_t no)
{
    if (f->g.failed)
        return;
    node(f, J_BRANCH, R_NONE, cond, JN_NONE, JN_NONE, 0);
    f->g.b.v[f->cur].succ[0] = yes;
    f->g.b.v[f->cur].succ[1] = no;
    edge(f, yes, 0, NULL);
    edge(f, no, 0, NULL);
}

void qc_ret(QCFunc *f, QCVal v) { node(f, J_LRET, R_NONE, v, JN_NONE, JN_NONE, 0); }

/* How often each value is used: a comparison used once is made by the branch behind it. */
static int count_uses(JGraph *g)
{
    uint32_t b, i;
    int o;

    g->uses = jj_alloc(g->a, (g->n.n + 1) * sizeof(uint32_t));
    if (g->uses == NULL)
        return 0;
    for (b = 0; b < g->b.n; b++)
        for (i = g->b.v[b].first; i != JN_NONE; i = jj_at(g, i)->next)
            for (o = 0; o < jj_ninputs(jj_at(g, i)); o++)
                g->uses[jj_inputs(g, jj_at(g, i))[o]]++;
    return 1;
}

static void unuse(JGraph *g, uint32_t n)
{
    JNode *x = jj_at(g, n);
    int k;

    if (--g->uses[n] != 0 || !(jj_ops[x->op].flags & OF_PURE) || (jj_ops[x->op].flags & OF_POOL))
        return;
    for (k = 0; k < jj_ninputs(x); k++)
        unuse(g, x->in[k]);
}

/* A 32-bit value that is never negative where the loop runs: it starts at a constant and goes up by one, and the loop's first test, against
   anything, keeps it below what an int can hold. Then its upper half, which is always clear, is also its sign. */
static int counts_up(JGraph *g, uint32_t v, uint32_t at)
{
    JNode *p = jj_at(g, v), *s, *t;
    uint32_t h = p->block, lp = g->b.v[h].loop, l, k, ok = 0;
    JBlock *b = &g->b.v[h];

    if (p->op != J_PHI || p->rep != R_I32 || lp == 0 || g->loops.v[lp - 1].header != h || at == h)
        return 0;
    for (l = g->b.v[at].loop; l != 0 && l != lp; l = g->loops.v[l - 1].parent)
        ;
    t = jj_at(g, b->last);
    if (l == 0 || t->op != J_BRANCH || g->b.v[b->succ[0]].depth < b->depth || g->b.v[b->succ[1]].depth >= b->depth)
        return 0;
    s = jj_at(g, t->in[0]);
    if (s->op != J_ICMP || s->aux != JCC_LT || s->in[0] != v)
        return 0;
    for (k = 0; k < p->in[1]; k++) {
        s = jj_at(g, g->pool.v[p->in[0] + k]);
        if (s->op == J_CONST_I32 && (int32_t)s->aux >= 0)
            continue;
        if (s->op != J_IADDW || s->in[0] != v || jj_at(g, s->in[1])->op != J_CONST_I32 || jj_at(g, s->in[1])->aux != 1)
            return 0;
        ok = 1;
    }
    return (int)ok;
}

/* The comparison that only the select `c` wants goes directly in front of it, behind `prev`, and is made there to set the flags. */
static void join_select(JGraph *g, uint32_t b, uint32_t prev, uint32_t c)
{
    JNode *n = jj_at(g, c), *x;
    uint32_t cmp = n->in[0], q;

    if (n->op != J_LSEL || g->uses[cmp] != 1 || (x = jj_at(g, cmp))->block != b || prev == JN_NONE)
        return;
    if (x->op != J_ICMP && x->op != J_LCMP &&
        !(x->op == J_FCMP && n->rep == R_F64 && (x->aux == JCC_LT || x->aux == JCC_GT) && x->in[0] == n->in[1] && x->in[1] == n->in[2]))
        return;
    if (prev != cmp) {
        if (g->b.v[b].first == cmp) {
            g->b.v[b].first = x->next;
        } else {
            for (q = g->b.v[b].first; jj_at(g, q)->next != cmp; q = jj_at(g, q)->next)
                ;
            jj_at(g, q)->next = x->next;
        }
        jj_at(g, prev)->next = cmp;
        x->next = c;
    }
    n->aux = JJ_SEL_FUSED;
}

void jj_join_selects(JGraph *g)
{
    uint32_t b, c, prev;

    for (b = 0; b < g->b.n; b++)
        for (prev = JN_NONE, c = g->b.v[b].first; c != JN_NONE; prev = c, c = jj_at(g, c)->next)
            join_select(g, b, prev, c);
}

/* Addresses into the loads and stores, comparisons in front of the selects that use them, and what nobody uses any more goes. */
static void tidy(JGraph *g)
{
    uint32_t b, c, prev, next;

    for (b = 0; b < g->b.n; b++)
        for (c = g->b.v[b].first; c != JN_NONE; c = jj_at(g, c)->next) {
            JNode *n = jj_at(g, c);

            while (n->op == J_LLD || n->op == J_LST) {
                JNode *a = jj_at(g, n->in[0]), *y, *s;
                uint32_t *idx = &n->in[1 + (n->op == J_LST)], old = n->in[0], from;
                int32_t off = (int32_t)(n->aux << 8) >> 8, sh = 0;

                if (a->op != J_LBIN || a->aux != JA_ADD)
                    break;
                y = jj_at(g, a->in[1]);
                if (y->op == J_CONST || y->op == J_CONST_I32) {
                    int64_t v = y->op == J_CONST ? (int64_t)g->consts.v[y->aux] : (int32_t)y->aux;

                    if (off + v < -(1 << 23) || off + v >= 1 << 23)
                        break;
                    n->aux = (n->aux & 0xff000000u) | ((uint32_t)(off + v) & 0xffffff);
                    n->in[0] = a->in[0];
                    g->uses[a->in[0]]++;
                    unuse(g, old);
                    continue;
                }
                if (*idx != JN_NONE)
                    break;
                from = a->in[1];
                s = y->op == J_LBIN && y->aux == JA_SHL ? jj_at(g, y->in[1]) : NULL;
                if (s != NULL && s->op == J_CONST_I32 && s->aux <= 3) {
                    sh = (int32_t)s->aux;
                    from = y->in[0];
                    y = jj_at(g, from);
                }
                if (y->op == J_LEXT && y->rep == R_PTR && counts_up(g, y->in[0], n->block))
                    from = y->in[0];
                *idx = from;
                g->uses[from]++;
                n->in[0] = a->in[0];
                g->uses[a->in[0]]++;
                n->aux |= (uint32_t)sh << 29;
                unuse(g, old);
            }
        }
    for (b = 0; b < g->b.n; b++)
        for (prev = JN_NONE, c = g->b.v[b].first; c != JN_NONE; c = next) {
            JNode *n = jj_at(g, c);

            next = n->next;
            if (g->uses[c] == 0 && (jj_ops[n->op].flags & OF_PURE)) {
                if (prev == JN_NONE)
                    g->b.v[b].first = next;
                else
                    jj_at(g, prev)->next = next;
                continue;
            }
            join_select(g, b, prev, c);
            prev = c;
        }
}

/* Predecessors, PHI operands and loops, from the edges. */
static int finish(QCFunc *f)
{
    JGraph *g = &f->g;
    uint32_t b, i, k;
    int o;

    for (b = 0; b < g->b.n; b++) {
        uint32_t c, np = 0, last = 0, start, no = 0;

        if (g->b.v[b].last == JN_NONE || !(jj_ops[jj_at(g, g->b.v[b].last)->op].flags & OF_TERM))
            return 0;
        start = g->pool.n;
        for (i = 0; i < f->edges.n; i += 4)
            if (f->edges.v[i + 1] == b) {
                if (!jj_push(g->a, &g->pool, f->edges.v[i]))
                    return 0;
                np++;
                if (f->edges.v[i] >= b && f->edges.v[i] + 1 > last)
                    last = f->edges.v[i] + 1;
            }
        g->b.v[b].preds = start;
        g->b.v[b].npreds = np;
        for (c = g->b.v[b].first; c != JN_NONE && jj_at(g, c)->op == J_PHI; c = jj_at(g, c)->next, no++) {
            start = g->pool.n;
            for (i = 0; i < f->edges.n; i += 4)
                if (f->edges.v[i + 1] == b) {
                    if (no >= f->edges.v[i + 3] || !jj_push(g->a, &g->pool, g->pool.v[f->edges.v[i + 2] + no]))
                        return 0;
                }
            jj_at(g, c)->in[0] = start;
            jj_at(g, c)->in[1] = np;
        }
        if (last != 0) {
            JLoop l;

            memset(&l, 0, sizeof(l));
            l.header = b;
            l.latch = last - 1;
            l.preheader = JN_NONE;
            l.nohoist = 1;
            l.has_call = 1;         /* there is no preheader to load a value in */
            l.parent = g->b.v[b].loop;
            if (!jj_push(g->a, &g->loops, l))
                return 0;
            for (k = b; k < last; k++) {
                g->b.v[k].loop = (uint16_t)g->loops.n;
                g->b.v[k].depth++;
            }
        }
    }
    if (!count_uses(g))
        return 0;
    tidy(g);
    if (jj_vectorize(g) && !g->failed && !count_uses(g))
        return 0;
    return !g->a->oom && !g->failed;
}

static void add_rel(QCModule *m, uint32_t at, uint32_t sym, int kind)
{
    if (!room(m, &m->rel, sizeof(QCRel), &m->crel, m->nrel + 1))
        return;
    m->rel[m->nrel].at = at;
    m->rel[m->nrel].sym = sym;
    m->rel[m->nrel++].kind = (uint8_t)kind;
}

static int add_code(QCModule *m, const char *name, const char *table, const JJOutput *out)
{
    uint32_t s = qc_symbol(m, name), i;
    size_t at = put_bytes(m, &m->text, &m->ntext, &m->ctext, out->code, out->code_len, 16);

    if (m->oom)
        return 0;
    m->sym[s].def = 1;
    m->sym[s].off = at;
    m->sym[s].sect = 1;
    for (i = 0; i < out->nrelocs; i++) {
        uint32_t h = out->relocs[i].helper & ~JRL_TAIL;

        if (h >= JRL_SYMBOL) {
            add_rel(m, (uint32_t)at + out->relocs[i].pos, h - JRL_SYMBOL, QR_CALL);
        } else {
            char buf[32];

            snprintf(buf, sizeof(buf), "qjs_jit_helper_%u", h);
            add_rel(m, (uint32_t)at + out->relocs[i].pos, qc_symbol(m, buf), QR_CALL);
        }
    }
    if (out->nlinks != 0) {
        size_t d = put_bytes(m, &m->data, &m->ndata, &m->cdata, NULL, out->nlinks * 8, 8);
        char buf[256];
        uint32_t t;

        if (m->oom)
            return 0;
        for (i = 0; i < out->nlinks; i++) {
            /* each entry has a symbol, which spares the relocations an addend */
            snprintf(buf, sizeof(buf), "%s_%u", table ? table : name, i);
            t = qc_symbol(m, buf);
            if (m->oom)
                return 0;
            m->sym[t].def = 1;
            m->sym[t].off = d + 8 * i;
            m->sym[t].sect = 2;
        }
        for (i = 0; i < out->nlrelocs; i++) {
            snprintf(buf, sizeof(buf), "%s_%u", table ? table : name, out->lrelocs[i].helper);
            add_rel(m, (uint32_t)at + out->lrelocs[i].pos, qc_symbol(m, buf), QR_LINK);
        }
    }
    return !m->oom;
}

int qc_add_js(QCModule *m, const char *name, const char *table, const JJOutput *out) { return add_code(m, name, table, out); }

int qc_func_end(QCFunc *f)
{
    JAlloc al;
    JJOutput out;
    int ok = 0;

    memset(&al, 0, sizeof(al));
    memset(&out, 0, sizeof(out));
    if (!f->g.failed && finish(f) && jj_regalloc(&f->g, &al) && jj_lower(&f->g, &al, &out))
        ok = add_code(f->m, f->name, NULL, &out);
    free(f->name);
    f->name = NULL;
    return ok;
}

/* ---- object files ---- */

typedef struct Buf { uint8_t *v; size_t n, cap; int oom; } Buf;

static void put(Buf *b, const void *p, size_t n)
{
    if (b->n + n > b->cap) {
        size_t c = (b->n + n) * 2 + 1024;
        uint8_t *q = realloc(b->v, c);

        if (q == NULL) {
            b->oom = 1;
            return;
        }
        b->v = q;
        b->cap = c;
    }
    if (b->oom)
        return;
    if (p != NULL)
        memcpy(b->v + b->n, p, n);
    else
        memset(b->v + b->n, 0, n);
    b->n += n;
}
static void p32(Buf *b, uint32_t v) { put(b, &v, 4); }
static void p64(Buf *b, uint64_t v) { put(b, &v, 8); }
static void p16(Buf *b, uint32_t v) { uint16_t x = (uint16_t)v; put(b, &x, 2); }
static void p8(Buf *b, uint32_t v) { uint8_t x = (uint8_t)v; put(b, &x, 1); }
static void align(Buf *b, size_t a) { put(b, NULL, (a - b->n % a) % a); }

/* Object formats want defined symbols in front of the others, or local ones in front of global ones; all of ours are global. */
static uint32_t *symbol_order(QCModule *m)
{
    uint32_t *no = malloc((2 * m->nsym + 1) * sizeof(uint32_t)), i, n = 0;
    int k;

    if (no != NULL)
        for (k = 1; k >= 0; k--)
            for (i = 0; i < m->nsym; i++)
                if ((int)(m->sym[i].def != 0) == k) {
                    no[m->nsym + n] = i;            /* and back */
                    no[i] = n++;
                }
    return no;
}

#if !defined(__APPLE__)
static void section(Buf *b, uint32_t name, uint32_t type, uint64_t flags, uint64_t off, uint64_t size, uint32_t link, uint32_t info,
                    uint64_t al, uint64_t ent)
{
    p32(b, name); p32(b, type); p64(b, flags); p64(b, 0); p64(b, off); p64(b, size); p32(b, link); p32(b, info); p64(b, al); p64(b, ent);
}

static void rela(Buf *b, uint64_t at, uint32_t sym, uint32_t type, int64_t add) { p64(b, at); p64(b, (uint64_t)sym << 32 | type); p64(b, (uint64_t)add); }

uint8_t *qc_module_object(QCModule *m, size_t *size)
{
    static const char names[] = "\0.text\0.data\0.rela.text\0.symtab\0.strtab\0.note.GNU-stack";
    /* offsets in it: text 1, data 7, rela 13, symtab 24, strtab 32, stack 40 */
    static const uint8_t ident[16] = { 0x7f, 'E', 'L', 'F', 2, 1, 1 };
    Buf b;
    uint32_t *no = symbol_order(m), i, k;
    size_t text, data, rel, sym, str, sh, strn;

    memset(&b, 0, sizeof(b));
    if (no == NULL || m->oom) {
        free(no);
        return NULL;
    }
    put(&b, ident, 16);
    p16(&b, 1);                                                         /* relocatable */
#if defined(__x86_64__)
    p16(&b, 62);
#else
    p16(&b, 183);
#endif
    p32(&b, 1); p64(&b, 0); p64(&b, 0); p64(&b, 0); p32(&b, 0);
    p16(&b, 64); p16(&b, 0); p16(&b, 0); p16(&b, 64); p16(&b, 7); p16(&b, 5);
    align(&b, 16);
    text = b.n; put(&b, m->text, m->ntext); align(&b, 16);
    data = b.n; put(&b, m->data, m->ndata); align(&b, 8);
    rel = b.n;
    for (i = 0; i < m->nrel; i++) {
        QCRel *r = &m->rel[i];
        uint32_t s = no[r->sym] + 1;

#if defined(__x86_64__)
        rela(&b, r->at, s, r->kind == QR_CALL ? 4 : 2, -4);             /* PLT32, PC32 */
#else
        if (r->kind == QR_CALL) {
            rela(&b, r->at, s, 283, 0);                                 /* CALL26 */
        } else {
            rela(&b, r->at, s, 275, 0);                                 /* ADR_PREL_PG_HI21 */
            rela(&b, r->at + 4, s, 286, 0);                             /* LDST64_ABS_LO12_NC */
        }
#endif
    }
    str = b.n - rel;                                                    /* size of the relocations, for now */
    align(&b, 8);
    sym = b.n;
    put(&b, NULL, 24);
    strn = sizeof(names);
    for (k = 0; k < m->nsym && (i = no[m->nsym + k], 1); k++) {
                QCSym *s = &m->sym[i];

                p32(&b, (uint32_t)strn);
                p8(&b, 1 << 4 | (s->def ? (s->sect == 1 ? 2 : 1) : 0));
                p8(&b, s->def ? 2 : 0);                                 /* hidden: internal to the final binary */
                p16(&b, s->def ? s->sect : 0);
                p64(&b, s->def ? s->off : 0);
                p64(&b, 0);
                strn += strlen(s->name) + 1;
            }
    {
        size_t relsize = str;

        str = b.n;
        put(&b, names, sizeof(names));
        for (k = 0; k < m->nsym && (i = no[m->nsym + k], 1); k++)
                    put(&b, m->sym[i].name, strlen(m->sym[i].name) + 1);
        strn = b.n - str;
        align(&b, 8);
        sh = b.n;
        section(&b, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        section(&b, 1, 1, 6, text, m->ntext, 0, 0, 16, 0);
        section(&b, 7, 1, 3, data, m->ndata, 0, 0, 8, 0);
        section(&b, 13, 4, 0x40, rel, relsize, 4, 1, 8, 24);
        section(&b, 24, 2, 0, sym, 24 * (uint64_t)(m->nsym + 1), 5, 1, 8, 24);
        section(&b, 32, 3, 0, str, strn, 0, 0, 1, 0);
        section(&b, 40, 1, 0, str, 0, 0, 0, 1, 0);
    }
    free(no);
    if (b.oom) {
        free(b.v);
        return NULL;
    }
    {
        uint64_t off = sh;
        memcpy(b.v + 40, &off, 8);
    }
    *size = b.n;
    return b.v;
}
#else
static void name16(Buf *b, const char *s)
{
    char v[16] = { 0 };
    memcpy(v, s, strlen(s));
    put(b, v, 16);
}

uint8_t *qc_module_object(QCModule *m, size_t *size)
{
    Buf b;
    uint32_t *no = symbol_order(m), i, k, nrel = 0, ndef = 0;
    size_t text, data, rel, sym, str, strn, head = 32 + 72 + 2 * 80 + 24 + 24 + 80, end;

    memset(&b, 0, sizeof(b));
    if (no == NULL || m->oom) {
        free(no);
        return NULL;
    }
    for (i = 0; i < m->nrel; i++)
#if defined(__x86_64__)
        nrel++;
#else
        nrel += m->rel[i].kind == QR_CALL ? 1 : 2;
#endif
    for (i = 0; i < m->nsym; i++)
        ndef += m->sym[i].def != 0;
    text = (head + 15) & ~(size_t)15;
    data = (text + m->ntext + 15) & ~(size_t)15;
    end = data + m->ndata;
    rel = (end + 7) & ~(size_t)7;
    sym = rel + 8 * (size_t)nrel;
    str = sym + 16 * (size_t)m->nsym;
    strn = 1;
    for (i = 0; i < m->nsym; i++)
        strn += strlen(m->sym[i].name) + 2;
    /* header */
    p32(&b, 0xfeedfacf);
#if defined(__x86_64__)
    p32(&b, 0x01000007); p32(&b, 3);
#else
    p32(&b, 0x0100000c); p32(&b, 0);
#endif
    p32(&b, 1); p32(&b, 4); p32(&b, (uint32_t)head - 32); p32(&b, 0x2000); p32(&b, 0);
    /* one segment with both sections */
    p32(&b, 0x19); p32(&b, 72 + 2 * 80); name16(&b, "");
    p64(&b, 0); p64(&b, end - text); p64(&b, text); p64(&b, end - text); p32(&b, 7); p32(&b, 7); p32(&b, 2); p32(&b, 0);
    name16(&b, "__text"); name16(&b, "__TEXT");
    p64(&b, 0); p64(&b, m->ntext); p32(&b, (uint32_t)text); p32(&b, 4); p32(&b, (uint32_t)rel); p32(&b, nrel);
    p32(&b, 0x80000400); p32(&b, 0); p32(&b, 0); p32(&b, 0);
    name16(&b, "__data"); name16(&b, "__DATA");
    p64(&b, data - text); p64(&b, m->ndata); p32(&b, (uint32_t)data); p32(&b, 3); p32(&b, 0); p32(&b, 0);
    p32(&b, 0); p32(&b, 0); p32(&b, 0); p32(&b, 0);
    /* build version: macOS 11 */
    p32(&b, 0x32); p32(&b, 24); p32(&b, 1); p32(&b, 11 << 16); p32(&b, 11 << 16); p32(&b, 0);
    p32(&b, 2); p32(&b, 24); p32(&b, (uint32_t)sym); p32(&b, m->nsym); p32(&b, (uint32_t)str); p32(&b, (uint32_t)strn);
    p32(&b, 0xb); p32(&b, 80);
    p32(&b, 0); p32(&b, 0); p32(&b, 0); p32(&b, ndef); p32(&b, ndef); p32(&b, m->nsym - ndef);
    for (i = 0; i < 12; i++)
        p32(&b, 0);
    align(&b, 16);
    put(&b, m->text, m->ntext); align(&b, 16);
    put(&b, m->data, m->ndata); align(&b, 8);
    for (i = 0; i < m->nrel; i++) {
        QCRel *r = &m->rel[i];
        uint32_t s = no[r->sym] | 1u << 27;                             /* external */

#if defined(__x86_64__)
        p32(&b, r->at); p32(&b, s | 1u << 24 | 2u << 25 | (r->kind == QR_CALL ? 2u : 1u) << 28);    /* BRANCH, SIGNED */
#else
        if (r->kind == QR_CALL) {
            p32(&b, r->at); p32(&b, s | 1u << 24 | 2u << 25 | 2u << 28);                            /* BRANCH26 */
        } else {
            p32(&b, r->at); p32(&b, s | 1u << 24 | 2u << 25 | 3u << 28);                            /* PAGE21 */
            p32(&b, r->at + 4); p32(&b, s | 2u << 25 | 4u << 28);                                   /* PAGEOFF12 */
        }
#endif
    }
    {
        uint32_t at = 1;

        for (k = 0; k < m->nsym && (i = no[m->nsym + k], 1); k++) {
                    QCSym *s = &m->sym[i];

                    p32(&b, at);
                    p8(&b, s->def ? 0x1f : 0x01);                       /* private to the final binary, or undefined */
                    p8(&b, s->def ? s->sect : 0);
                    p16(&b, 0);
                    p64(&b, s->def ? s->off + (s->sect == 2 ? data - text : 0) : 0);
                    at += (uint32_t)strlen(s->name) + 2;
                }
        p8(&b, 0);
        for (k = 0; k < m->nsym && (i = no[m->nsym + k], 1); k++) {
                    p8(&b, '_');
                    put(&b, m->sym[i].name, strlen(m->sym[i].name) + 1);
                }
    }
    free(no);
    if (b.oom) {
        free(b.v);
        return NULL;
    }
    *size = b.n;
    return b.v;
}
#endif
#endif /* QJS_JIT */
