/*
 * WebAssembly: the reader of modules.
 *
 * It takes a module apart into tables and checks everything but the function bodies, which are the builder's. The bytes come from anywhere:
 * each count is compared with a limit and with the bytes that are left before memory is taken for it, and each index with its table.
 */
#include "quickjs-wasm.h"

#if QJS_WASM
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- bytes and numbers ---- */

void jw_fail(JWRd *r, const char *err)
{
    if (r->err == NULL) {
        r->err = err;
        r->at = (uint32_t)(r->p - r->start);
    }
    r->p = r->end;
}

uint32_t jw_u8(JWRd *r)
{
    if (r->p >= r->end) {
        jw_fail(r, "unexpected end");
        return 0;
    }
    return *r->p++;
}

const uint8_t *jw_take(JWRd *r, uint32_t n)
{
    const uint8_t *p = r->p;

    if ((size_t)(r->end - r->p) < n) {
        jw_fail(r, "unexpected end");
        return NULL;
    }
    r->p += n;
    return p;
}

uint32_t jw_u32(JWRd *r)
{
    uint32_t v = 0, b;
    int s;

    for (s = 0; s < 35; s += 7) {
        b = jw_u8(r);
        if (r->err != NULL)
            return 0;
        if (s == 28 && (b & 0xf0) != 0) {
            jw_fail(r, b & 0x80 ? "integer representation too long" : "integer too large");
            return 0;
        }
        v |= (b & 0x7f) << s;
        if (!(b & 0x80))
            break;
    }
    return v;
}

uint64_t jw_u64(JWRd *r)
{
    uint64_t v = 0;
    uint32_t b;
    int s;

    for (s = 0; s < 70; s += 7) {
        b = jw_u8(r);
        if (r->err != NULL)
            return 0;
        if (s == 63 && b > 1) {
            jw_fail(r, b & 0x80 ? "integer representation too long" : "integer too large");
            return 0;
        }
        v |= (uint64_t)(b & 0x7f) << s;
        if (!(b & 0x80))
            break;
    }
    return v;
}

/* A signed number of `bits` bits. */
static int64_t signed_leb(JWRd *r, int bits)
{
    uint64_t v = 0;
    uint32_t b;
    int s;

    for (s = 0;; s += 7) {
        b = jw_u8(r);
        if (r->err != NULL)
            return 0;
        v |= (uint64_t)(b & 0x7f) << s;
        if (s + 7 >= bits) {
            /* the last byte there may be: the bits that do not fit repeat the sign */
            int have = bits - s;
            uint32_t top = (b & 0x7f) >> (have - 1);

            if (b & 0x80) {
                jw_fail(r, "integer representation too long");
                return 0;
            }
            if (top != 0 && top != 0x7fu >> (have - 1)) {
                jw_fail(r, "integer too large");
                return 0;
            }
            if (s + 7 < 64 && (b & 0x40))
                v |= ~(uint64_t)0 << (s + 7);
            return (int64_t)v;
        }
        if (!(b & 0x80)) {
            if (b & 0x40)
                v |= ~(uint64_t)0 << (s + 7);
            return (int64_t)v;
        }
    }
}

int32_t jw_s32(JWRd *r) { return (int32_t)signed_leb(r, 32); }
int64_t jw_s33(JWRd *r) { return signed_leb(r, 33); }
int64_t jw_s64(JWRd *r) { return signed_leb(r, 64); }

static int abstract(uint32_t t)
{
    if (QJS_WASM_GC && (t == JWT_NONE || (t >= JWT_ARRAY && t <= JWT_ANYREF)))
        return 1;
    return t == JWT_FUNCREF || t == JWT_EXTERNREF || t == JWT_EXNREF || t == JWT_NOFUNC || t == JWT_NOEXTERN || t == JWT_NOEXN;
}

JWVal jw_heaptype(const JWModule *m, JWRd *r)
{
    const uint8_t *p = r->p;
    int64_t i = jw_s33(r);

    if (r->err != NULL)
        return JWT_FUNCREF;
    if (i >= 0 && i < m->ntypes)
        return m->types[i].kind | (m->types[i].canon + 1) << JWR_SHIFT;
    if (i < 0 && i >= -64 && abstract((uint32_t)i & 0x7f))
        return (uint32_t)i & 0x7f;
    r->p = p;
    jw_fail(r, i >= 0 ? "unknown type" : i >= -64 && i <= -14 ? "GC types are not supported" : "malformed heap type");
    return JWT_FUNCREF;
}

/* A type that starts with byte `t`: 0 if it is none of a reference. */
static JWVal reference(const JWModule *m, JWRd *r, uint32_t t)
{
    if (abstract(t))
        return t;
    if (t == 0x63 || t == 0x64)
        return jw_heaptype(m, r) | (t == 0x64 ? JWR_NONNULL : 0);
    return 0;
}

JWVal jw_valtype(const JWModule *m, JWRd *r)
{
    uint32_t t = jw_u8(r), v;

    if (r->err != NULL || t == JWT_I32 || t == JWT_I64 || t == JWT_F32 || t == JWT_F64 || (QJS_WASM_SIMD && t == JWT_V128))
        return r->err != NULL ? JWT_I32 : t;
    v = reference(m, r, t);
    if (v == 0) {
        r->p--;
        jw_fail(r, t == JWT_V128 ? "SIMD is not supported" : t >= 0x6a && t <= 0x71 ? "GC types are not supported" : "malformed value type");
        return JWT_I32;
    }
    return v;
}

static JWVal reftype(const JWModule *m, JWRd *r)
{
    uint32_t t = jw_u8(r), v = r->err == NULL ? reference(m, r, t) : JWT_FUNCREF;

    if (v == 0) {
        r->p--;
        jw_fail(r, "malformed reference type");
        return JWT_FUNCREF;
    }
    return v;
}

/* ---- types ---- */

int jw_subtype(JWVal a, JWVal b, JWSuper *super, const void *of)
{
    uint32_t i, k;

    if (a == b || a == JWT_ANY)
        return 1;
    if (!jw_is_ref(a) || !jw_is_ref(b) || ((b & JWR_NONNULL) && !(a & JWR_NONNULL) && a != JWT_REF))
        return 0;
    if (a == JWT_REF)
        return 1;
    k = b >> JWR_SHIFT;
    i = a >> JWR_SHIFT;
    if (jw_kind(a) != jw_kind(b)) {
        if (jw_top(a) != jw_top(b))
            return 0;
        if (jw_kind(a) >= JWT_NONE)
            return 1;                                       /* what has only null */
        return k == 0 && (jw_kind(b) == JWT_ANYREF || (jw_kind(b) == JWT_EQREF && jw_kind(a) != JWT_ANYREF));
    }
    if (k == 0)
        return 1;
    while (i != 0 && i != k)
        i = super(of, i - 1);
    return i != 0;
}
static uint32_t super_in(const void *m, uint32_t i) { return ((const JWModule *)m)->types[i].super; }
int jw_sub(const JWModule *m, JWVal a, JWVal b) { return a == b || jw_subtype(a, b, super_in, m); }
int jw_subs(const JWModule *m, uint32_t n, const JWVal *a, const JWVal *b)
{
    while (n-- > 0)
        if (!jw_sub(m, a[n], b[n]))
            return 0;
    return 1;
}

#define IN_GROUP 0x80000000u
int64_t jw_group(JWGroups *gs, const JWModule *m, uint32_t g, const uint32_t *map, uint32_t first)
{
    uint32_t n = m->types[g].ngroup, i, k, need = 0, *q, h = 0, at;

    for (i = g; i < g + n; i++)
        need += 4 + m->types[i].np + m->types[i].nr;
    if (gs->nkeys + need > gs->capkeys) {
        uint32_t cap = 2 * gs->capkeys + need + 64;

        q = jw_realloc(gs->keys, cap * sizeof(*q));
        if (q == NULL)
            return -1;
        gs->keys = q;
        gs->capkeys = cap;
    }
    if (4 * (gs->used + 1) > 3 * gs->cap) {
        uint32_t cap = gs->cap * 2 + (gs->cap == 0) * 64;
        void *old = gs->tab;

        gs->tab = jw_calloc(cap, sizeof(*gs->tab));
        if (gs->tab == NULL) {
            gs->tab = old;
            return -1;
        }
        for (i = 0; i < gs->cap; i++) {
            __typeof__(gs->tab) e = (__typeof__(gs->tab))old + i;

            for (at = e->hash & (cap - 1); e->len != 0 && gs->tab[at].len != 0; at = (at + 1) & (cap - 1))
                ;
            if (e->len != 0)
                gs->tab[at] = *e;
        }
        jw_free(old);
        gs->cap = cap;
    }
    /* behind the others, where it stays if it is new */
    q = gs->keys + gs->nkeys;
#define NAME(i) ((i) - g < n ? IN_GROUP | ((i) - g + 1) : (map != NULL ? map[i] : (i)) + 1)
    for (i = g; i < g + n; i++) {
        const JWType *t = &m->types[i];

        *q++ = n << 9 | (uint32_t)t->kind << 1 | t->open;
        *q++ = t->super != 0 ? NAME(t->super - 1) : 0;
        *q++ = t->np;
        *q++ = t->nr;
        for (k = 0; k < t->np + t->nr; k++) {
            uint32_t to = t->v[k] >> JWR_SHIFT;

            if (to != 0) {
                to = NAME(to - 1);
                to = (to & IN_GROUP) | (to & ~IN_GROUP) << JWR_SHIFT;
            }
            *q++ = to | (t->v[k] & ((1u << JWR_SHIFT) - 1));
        }
    }
#undef NAME
    q = gs->keys + gs->nkeys;
    for (i = 0; i < need; i++)
        h = (h ^ q[i]) * 0x9e3779b1u, h ^= h >> 15;
    for (at = h & (gs->cap - 1); gs->tab[at].len != 0; at = (at + 1) & (gs->cap - 1))
        if (gs->tab[at].hash == h && gs->tab[at].len == need && memcmp(gs->keys + gs->tab[at].at, q, need * sizeof(*q)) == 0)
            return gs->tab[at].first;
    gs->tab[at].hash = h;
    gs->tab[at].len = need;
    gs->tab[at].at = gs->nkeys;
    gs->tab[at].first = first;
    gs->nkeys += need;
    gs->used++;
    return first;
}
void jw_groups_free(JWGroups *gs)
{
    jw_free(gs->tab);
    jw_free(gs->keys);
}

/* A number of things, each of at least one byte. */
static uint32_t count(JWRd *r, uint32_t max)
{
    uint32_t n = jw_u32(r);

    if (r->err != NULL)
        return 0;
    if (n > max) {
        jw_fail(r, "too many entries");
        return 0;
    }
    if (n > (size_t)(r->end - r->p)) {
        jw_fail(r, "unexpected end");
        return 0;
    }
    return n;
}

int jw_utf8(const uint8_t *p, const uint8_t *end)
{
    while (p < end) {
        uint32_t c = *p++, min;
        int k;

        if (c < 0x80)
            continue;
        if (c >= 0xc2 && c < 0xe0) {
            k = 1, c &= 0x1f, min = 0x80;
        } else if (c >= 0xe0 && c < 0xf0) {
            k = 2, c &= 0x0f, min = 0x800;
        } else if (c >= 0xf0 && c < 0xf5) {
            k = 3, c &= 0x07, min = 0x10000;
        } else {
            return 0;
        }
        for (; k > 0; k--) {
            if (p >= end || (*p & 0xc0) != 0x80)
                return 0;
            c = c << 6 | (*p++ & 0x3f);
        }
        if (c < min || c > 0x10ffff || (c >= 0xd800 && c < 0xe000))
            return 0;
    }
    return 1;
}

static JWName name(JWRd *r)
{
    JWName n = { 0, 0 };
    uint32_t len = jw_u32(r);
    const uint8_t *p = jw_take(r, len);

    if (p == NULL || r->err != NULL)
        return n;
    if (!jw_utf8(p, p + len)) {
        r->p = p;
        jw_fail(r, "malformed UTF-8 encoding");
        return n;
    }
    n.off = (uint32_t)(p - r->start);
    n.len = len;
    return n;
}

/* `n` zeroed things; an error when there is no memory. */
static void *room(JWRd *r, uint32_t n, size_t size)
{
    void *p = jw_calloc((size_t)n + 1, size);

    if (p == NULL)
        jw_fail(r, "out of memory");
    return p;
}

/* Make room for `more` things behind the `n` there are, and clear it. */
static int extend(JWRd *r, void *pv, uint32_t n, uint32_t more, size_t size)
{
    void *old, *p;

    memcpy(&old, pv, sizeof(old));
    p = jw_realloc(old, ((size_t)n + more + 1) * size);
    if (p == NULL) {
        jw_fail(r, "out of memory");
        return 0;
    }
    memset((uint8_t *)p + (size_t)n * size, 0, ((size_t)more + 1) * size);
    memcpy(pv, &p, sizeof(p));
    return 1;
}

/* ---- constant expressions ---- */

/* Check one that gives a value of type `type`. It may read the first `nglobals` globals, as far as they never change. */
static JWExpr expr_in(JWModule *m, JWRd *r, JWVal type, uint32_t nglobals, JWVal **more)
{
    JWExpr e = { 0, 0 };
    JWVal some[JW_MAX_EXPR], *st = some;
    uint32_t n = 0, cap = JW_MAX_EXPR;

    e.off = (uint32_t)(r->p - r->start);
    while (r->err == NULL) {
        uint32_t op = jw_u8(r), i;
        JWVal t = 0;

        if (r->err != NULL)
            break;
        switch (op) {
        case JWO_END:
            if (n != 1 || !jw_sub(m, st[0], type)) {
                jw_fail(r, "type mismatch in a constant expression");
                return e;
            }
            e.end = (uint32_t)(r->p - r->start);
            return e;
        case JWO_I32_CONST: jw_s32(r); t = JWT_I32; break;
        case JWO_I64_CONST: jw_s64(r); t = JWT_I64; break;
        case JWO_F32_CONST: jw_take(r, 4); t = JWT_F32; break;
        case JWO_F64_CONST: jw_take(r, 8); t = JWT_F64; break;
#if QJS_WASM_SIMD
        case JWO_SIMD:
            if (jw_u32(r) != JWO_V128_CONST)
                jw_fail(r, "constant expression required");
            jw_take(r, 16);
            t = JWT_V128;
            break;
#endif
        case JWO_GLOBAL_GET:
            i = jw_u32(r);
            if (r->err != NULL)
                return e;
            if (i >= nglobals) {
                jw_fail(r, "unknown global");
                return e;
            }
            if (m->globals[i].mut) {
                jw_fail(r, "constant expression required");
                return e;
            }
            t = m->globals[i].type;
            break;
        case JWO_REF_NULL: t = jw_heaptype(m, r); break;
        case JWO_REF_FUNC:
            i = jw_u32(r);
            if (r->err != NULL)
                return e;
            if (i >= m->nfuncs) {
                jw_fail(r, "unknown function");
                return e;
            }
            m->declared[i] |= JWD_REF;
            t = jw_ref_to(m, m->ftype[i]);
            break;
        case JWO_I32_ADD: case JWO_I32_SUB: case JWO_I32_MUL: case JWO_I64_ADD: case JWO_I64_SUB: case JWO_I64_MUL:
            t = op >= JWO_I64_ADD ? JWT_I64 : JWT_I32;
            if (n < 2 || st[n - 1] != t || st[n - 2] != t) {
                jw_fail(r, "type mismatch in a constant expression");
                return e;
            }
            n -= 2;
            break;
#if QJS_WASM_GC
        case JWO_GC: {
            const JWType *ty = NULL;
            uint32_t sub = jw_u32(r), k = 0, c;

            i = 0;
            if (sub <= JWG_ARRAY_FIXED) {
                i = jw_u32(r);
                if (r->err == NULL && (i >= m->ntypes || m->types[i].kind != (sub <= JWG_STRUCT_DEFAULT ? JWT_STRUCT : JWT_ARRAY)))
                    jw_fail(r, "unknown type");
                if (r->err != NULL)
                    return e;
                ty = &m->types[i];
                t = jw_ref_to(m, i);
            }
            switch (sub) {
            case JWG_STRUCT_NEW: k = ty->np; break;
            case JWG_ARRAY_FIXED: k = jw_u32(r); break;
            case JWG_ARRAY_NEW: k = 1;          /* fall through */
            case JWG_STRUCT_DEFAULT: case JWG_ARRAY_DEFAULT:
                if (sub != JWG_ARRAY_NEW && !jw_defaults(ty)) {
                    jw_fail(r, "type mismatch: a field has no default value");
                    return e;
                }
                if (sub != JWG_STRUCT_DEFAULT && (n == 0 || st[--n] != JWT_I32))
                    k = UINT32_MAX;
                break;
            case JWG_TO_ANY: case JWG_TO_EXTERN: case JWG_I31:
                if (n == 0 || !jw_sub(m, st[n - 1], sub == JWG_TO_ANY ? JWT_EXTERNREF : sub == JWG_I31 ? JWT_I32 : JWT_ANYREF)) {
                    k = UINT32_MAX;
                    break;
                }
                n--;
                t = sub == JWG_I31 ? JWT_I31REF | JWR_NONNULL : (sub == JWG_TO_ANY ? JWT_ANYREF : JWT_EXTERNREF) | (st[n] & JWR_NONNULL);
                break;
            default:
                jw_fail(r, "constant expression required");
                return e;
            }
            for (c = 0; k <= n && c < k; c++)
                if (!jw_sub(m, st[n - k + c], jw_field_type(ty->v[sub == JWG_STRUCT_NEW ? c : 0])))
                    k = UINT32_MAX;
            if (k > n) {
                jw_fail(r, "type mismatch in a constant expression");
                return e;
            }
            n -= k;
            break;
        }
#endif
        default:
            r->p--;
            jw_fail(r, "constant expression required");
            return e;
        }
        if (n == cap) {
            JWVal *p = jw_realloc(*more, 2 * cap * sizeof(*p));

            if (p == NULL) {
                jw_fail(r, "out of memory");
                return e;
            }
            if (*more == NULL)
                memcpy(p, some, sizeof(some));
            st = *more = p;
            cap *= 2;
        }
        st[n++] = t;
    }
    return e;
}

static JWExpr expr(JWModule *m, JWRd *r, JWVal type, uint32_t nglobals)
{
    JWVal *more = NULL;
    JWExpr e = expr_in(m, r, type, nglobals, &more);

    jw_free(more);
    return e;
}
int jw_defaults(const JWType *t)
{
    uint32_t i;

    for (i = 0; i < t->np; i++)
        if (jw_is_ref(t->v[i]) && (t->v[i] & JWR_NONNULL))
            return 0;
    return 1;
}

/* ---- sections ---- */

static JWLimits limits(JWRd *r, uint32_t cap, const char *too_large)
{
    JWLimits l = { 0 };
    uint32_t f = jw_u8(r);
    uint64_t min, max, top = f & 4 ? 1ull << 48 : cap;

    if (r->err == NULL && (f > 7 || ((f & 2) && cap == 0) || (f & 3) == 2)) {
        r->p--;
        jw_fail(r, f > 7 ? "malformed limits flags" : cap == 0 ? "a table cannot be shared" : "shared memory must have maximum");
        return l;
    }
    l.threads = f >> 1 & 1;
    l.has_max = f & 1;
    l.wide = f >> 2 & 1;
    min = l.wide ? jw_u64(r) : jw_u32(r);
    max = !l.has_max ? 0 : l.wide ? jw_u64(r) : jw_u32(r);
    if (r->err != NULL)
        return l;
    if (cap != 0 && (min > top || max > top))
        jw_fail(r, l.wide ? "memory size must be at most 2 ** 48 pages" : too_large);
    else if (l.has_max && max < min)
        jw_fail(r, "size minimum must not be greater than maximum");
    l.min = jw_clamp(min);
    l.max = jw_clamp(max);
    return l;
}

/* `own`: not imported. It may say what it is filled with. */
static void one_table(JWModule *m, JWRd *r, int own)
{
    JWTableT t;

    memset(&t, 0, sizeof(t));
    if (own && r->p < r->end && *r->p == 0x40) {
        r->p++;
        if (jw_u8(r) != 0)
            jw_fail(r, "malformed table");
        t.filled = 1;
    }
    t.type = reftype(m, r);
    t.lim = limits(r, 0, NULL);
    if (t.filled)
        t.init = expr(m, r, t.type, m->nglobals);
    else if (own && (t.type & JWR_NONNULL))
        jw_fail(r, "a table without null needs a value to be filled with");
    if (m->ntables >= JW_MAX_TABLES)
        jw_fail(r, "too many tables");
    else if (r->err == NULL)
        m->tables[m->ntables++] = t;
}

static void one_memory(JWModule *m, JWRd *r)
{
    JWLimits l = limits(r, JW_MAX_PAGES_DECL, "memory size must be at most 65536 pages (4GiB)");

    if (r->err != NULL)
        return;
    if (m->nmems >= JW_MAX_MEMS)
        jw_fail(r, "too many memories");
    else
        m->mems[m->nmems++] = l;
}

static void one_global_type(const JWModule *m, JWRd *r, JWGlobalT *g)
{
    uint32_t mut;

    memset(g, 0, sizeof(*g));
    g->type = jw_valtype(m, r);
    mut = jw_u8(r);
    if (r->err == NULL && mut > 1) {
        r->p--;
        jw_fail(r, "malformed mutability");
    }
    g->mut = (uint8_t)(mut == 1);
}

static int foreign(JWVal t) { return t == JWT_V128 || jw_top(t) == JWT_EXNREF; }

/* The types there is room for when there are `n`. */
static uint32_t cap_types(uint32_t n)
{
    uint32_t cap = 16;

    while (cap < n)
        cap *= 2;
    return cap;
}

/* `n` types behind those type `i` has. */
static uint32_t type_list(JWModule *m, JWRd *r, uint32_t i, uint32_t max)
{
    JWType *t = &m->types[i];
    uint32_t at = t->np, n = count(r, max), k;
    JWVal *v = jw_realloc(t->v, (at + n + 1) * sizeof(*v));

    if (v == NULL) {
        jw_fail(r, "out of memory");
        return 0;
    }
    t->v = v;
    for (k = 0; k < n; k++) {
        v[at + k] = jw_valtype(m, r);
        t->vec |= foreign(v[at + k]);
    }
    return r->err == NULL ? n : 0;
}

#if QJS_WASM_GC
/* `n` fields: what they hold and whether they can be written. */
static void fields(JWModule *m, JWRd *r, JWType *t, uint32_t n)
{
    uint32_t i, at = JW_OBJ_FIELDS;

    t->v = jw_malloc((n + 1) * sizeof(*t->v));
    t->off = jw_malloc((n + 1) * sizeof(*t->off));
    if (t->v == NULL || t->off == NULL) {
        jw_fail(r, "out of memory");
        return;
    }
    for (i = 0; i < n && r->err == NULL; i++) {
        uint32_t k = r->p < r->end ? *r->p : 0, size, mut;

        if (k == JWT_I8 || k == JWT_I16)
            r->p++;
        else
            k = jw_valtype(m, r);
        mut = jw_u8(r);
        if (r->err == NULL && mut > 1) {
            r->p--;
            jw_fail(r, "malformed mutability");
        }
        size = jw_size_of(k);
        if (size == 16)
            size = 8;                   /* a vector is read from any address */
        at = (at + size - 1) & ~(size - 1);
        t->v[i] = k | mut * JWR_MUT;
        t->refs |= jw_is_ref(k);
        t->off[i] = at;
        at += jw_size_of(k);
        t->np = i + 1;
    }
    t->off[t->np] = (at + 7) & ~7u;
}
#endif

/* Can fields `a` be used as fields `b`? One that can be written has to be of the same type. */
static int same_fields(const JWModule *m, uint32_t n, const JWVal *a, const JWVal *b)
{
    for (; n > 0; n--, a++, b++)
        if (*a != *b && ((*a & JWR_MUT) || (*b & JWR_MUT) || !jw_sub(m, *a, *b)))
            return 0;
    return 1;
}

/* The part of a type that says what it is a subtype of, and the type. */
static void one_type(JWModule *m, JWRd *r, uint32_t i)
{
    JWType *t = &m->types[i];
    uint32_t form = jw_u8(r);

    if (form == 0x50 || form == 0x4f) {
        t->open = form == 0x50;
        if (count(r, 1) != 0) {
            t->super = jw_u32(r) + 1;
            if (r->err == NULL && t->super - 1 >= i)
                jw_fail(r, "unknown supertype");
        }
        form = jw_u8(r);
    }
#if QJS_WASM_GC
    if (r->err == NULL && (form == 0x5f || form == 0x5e)) {
        t->kind = form == 0x5f ? JWT_STRUCT : JWT_ARRAY;
        fields(m, r, t, form == 0x5f ? count(r, JW_MAX_FIELDS) : 1);
        return;
    }
#endif
    if (r->err == NULL && form != 0x60) {
        r->p--;
        jw_fail(r, form == 0x5f || form == 0x5e ? "GC types are not supported" : "malformed function type");
    }
    if (r->err != NULL)
        return;
    t->np = type_list(m, r, i, JW_MAX_PARAMS);
    t->nr = type_list(m, r, i, JW_MAX_RESULTS);
}

static void sec_types(JWModule *m, JWRd *r)
{
    uint32_t n = count(r, JW_MAX_TYPES), i, k, g;
    JWGroups gs = { 0 };

    for (; n > 0 && r->err == NULL; n--) {
        uint32_t some = 1;
        int64_t same;

        if (r->p < r->end && *r->p == 0x4e) {
            r->p++;
            some = count(r, JW_MAX_TYPES - m->ntypes);
            if (some == 0)
                continue;
        }
        g = m->ntypes;
        if (g == JW_MAX_TYPES) {
            jw_fail(r, "too many entries");
            break;
        }
        if (g + some > cap_types(g) || m->types == NULL)
            if (!extend(r, &m->types, g, cap_types(g + some) - g, sizeof(JWType)))
                break;
        /* they may name each other */
        for (i = g; i < g + some; i++) {
            m->types[i].canon = i;
            m->types[i].group = g;
            m->types[i].ngroup = some;
            m->types[i].kind = JWT_FUNCREF;
        }
        m->ntypes = g + some;
        for (i = g; i < g + some && r->err == NULL; i++)
            one_type(m, r, i);
        /* what a type of the group is was not known when one in front of it named it */
        for (i = g; i < g + some && r->err == NULL; i++)
            for (k = 0; k < m->types[i].np + m->types[i].nr; k++) {
                JWVal *v = &m->types[i].v[k];

                if (*v >> JWR_SHIFT != 0)
                    *v = (*v & ~0xffu) | m->types[(*v >> JWR_SHIFT) - 1].kind;
            }
        for (i = g; i < g + some && r->err == NULL; i++)
            if (m->types[i].super != 0)
                m->types[i].super = m->types[m->types[i].super - 1].canon + 1;
        for (i = g; i < g + some && r->err == NULL; i++) {
            JWType *t = &m->types[i];
            const JWType *s;

            if (t->super == 0)
                continue;
            s = &m->types[t->super - 1];
            if (!s->open || s->kind != t->kind || (t->kind != JWT_FUNCREF ? s->np > t->np || !same_fields(m, s->np, t->v, s->v) :
                s->np != t->np || s->nr != t->nr || !jw_subs(m, t->np, s->v, t->v) || !jw_subs(m, t->nr, t->v + t->np, s->v + s->np)))
                jw_fail(r, "a type does not match its supertype");
            t->depth = s->depth + 1;
            if (t->depth > JW_MAX_DEPTH)
                jw_fail(r, "a type has too many supertypes");
        }
        if (r->err != NULL)
            break;
        same = jw_group(&gs, m, g, NULL, g);
        if (same < 0) {
            jw_fail(r, "out of memory");
        } else if (same != g) {
            for (i = g; i < g + some; i++) {
                JWType *t = &m->types[i];

                t->canon = (uint32_t)same + i - g;
                t->super = m->types[t->canon].super;
                for (k = 0; k < t->np + t->nr; k++)
                    t->v[k] = m->types[t->canon].v[k];
            }
        }
    }
    jw_groups_free(&gs);
}

static void one_tag(JWModule *m, JWRd *r)
{
    uint32_t form = jw_u8(r), t = jw_u32(r);

    if (r->err != NULL)
        return;
    if (form != 0)
        jw_fail(r, "malformed tag attribute");
    else if (!jw_is_ftype(m, t))
        jw_fail(r, "unknown type");
    else if (m->types[t].nr != 0)
        jw_fail(r, "the type of a tag must have no results");
    else
        m->tags[m->ntags++] = t;
}

static void sec_imports(JWModule *m, JWRd *r)
{
    uint32_t n = count(r, JW_MAX_IMPORTS), i;

    m->imports = room(r, n, sizeof(JWImport));
    /* as if all were of each kind: what follows is added behind them */
    if (r->err != NULL || !extend(r, &m->ftype, 0, n, sizeof(uint32_t)) || !extend(r, &m->globals, 0, n, sizeof(JWGlobalT)) ||
        !extend(r, &m->tags, 0, n, sizeof(uint32_t)))
        return;
    for (i = 0; i < n && r->err == NULL; i++) {
        JWImport *im = &m->imports[i];
        uint32_t t;

        im->mod = name(r);
        im->name = name(r);
        im->kind = (uint8_t)jw_u8(r);
        if (r->err != NULL)
            return;
        switch (im->kind) {
        case JWK_FUNC:
            t = jw_u32(r);
            if (r->err != NULL)
                return;
            if (!jw_is_ftype(m, t)) {
                jw_fail(r, "unknown type");
                return;
            }
            im->idx = m->nfuncs;
            m->ftype[m->nfuncs++] = t;
            break;
        case JWK_TABLE:
            im->idx = m->ntables;
            one_table(m, r, 0);
            break;
        case JWK_MEMORY:
            im->idx = m->nmems;
            one_memory(m, r);
            break;
        case JWK_GLOBAL:
            im->idx = m->nglobals;
            one_global_type(m, r, &m->globals[m->nglobals]);
            m->globals[m->nglobals].shared = m->globals[m->nglobals].mut;
            m->nglobals++;
            break;
        case JWK_TAG:
            im->idx = m->ntags;
            one_tag(m, r);
            break;
        default:
            jw_fail(r, "malformed import kind");
            return;
        }
        m->nimports = i + 1;
    }
    m->nimpf = m->nfuncs;
    m->nimpt = m->ntables;
    m->nimpmem = m->nmems;
    m->nimpg = m->nglobals;
    m->nimptags = m->ntags;
}

static void sec_tags(JWModule *m, JWRd *r)
{
    uint32_t n = count(r, JW_MAX_TAGS);

    if (r->err != NULL || !extend(r, &m->tags, m->ntags, n, sizeof(uint32_t)))
        return;
    while (n-- > 0 && r->err == NULL)
        one_tag(m, r);
}

static void sec_funcs(JWModule *m, JWRd *r)
{
    uint32_t n = count(r, JW_MAX_FUNCS), i;

    if (r->err != NULL || !extend(r, &m->ftype, m->nfuncs, n, sizeof(uint32_t)))
        return;
    m->body = room(r, n, sizeof(JWBody));
    for (i = 0; i < n && r->err == NULL; i++) {
        uint32_t t = jw_u32(r);

        if (r->err == NULL && !jw_is_ftype(m, t))
            jw_fail(r, "unknown type");
        else if (r->err == NULL)
            m->ftype[m->nfuncs++] = t;
    }
}

static void sec_tables(JWModule *m, JWRd *r)
{
    uint32_t n = count(r, JW_MAX_TABLES);

    while (n-- > 0 && r->err == NULL)
        one_table(m, r, 1);
}

static void sec_memory(JWModule *m, JWRd *r)
{
    uint32_t n = count(r, JW_MAX_IMPORTS);

    while (n-- > 0 && r->err == NULL)
        one_memory(m, r);
}

static void sec_globals(JWModule *m, JWRd *r)
{
    uint32_t n = count(r, JW_MAX_GLOBALS), i;

    if (r->err != NULL || !extend(r, &m->globals, m->nglobals, n, sizeof(JWGlobalT)))
        return;
    for (i = 0; i < n && r->err == NULL; i++) {
        JWGlobalT g;

        one_global_type(m, r, &g);
        if (r->err != NULL)
            return;
        g.init = expr(m, r, g.type, m->nglobals);
        if (r->err == NULL)
            m->globals[m->nglobals++] = g;
    }
}

typedef struct Named { const uint8_t *p; uint32_t len, i; } Named;
static int by_name(const void *a, const void *b)
{
    const Named *x = a, *y = b;
    uint32_t n = x->len < y->len ? x->len : y->len;
    int c = n == 0 ? 0 : memcmp(x->p, y->p, n);

    return c != 0 ? c : x->len < y->len ? -1 : x->len > y->len;
}

static void sec_exports(JWModule *m, JWRd *r)
{
    uint32_t n = count(r, JW_MAX_EXPORTS), i;
    Named *v;

    m->exports = room(r, n, sizeof(JWExport));
    for (i = 0; i < n && r->err == NULL; i++) {
        JWExport *e = &m->exports[i];
        uint32_t has;

        e->name = name(r);
        e->kind = (uint8_t)jw_u8(r);
        e->idx = jw_u32(r);
        if (r->err != NULL)
            return;
        switch (e->kind) {
        case JWK_FUNC: has = m->nfuncs; break;
        case JWK_TABLE: has = m->ntables; break;
        case JWK_MEMORY: has = m->nmems; break;
        case JWK_GLOBAL: has = m->nglobals; break;
        case JWK_TAG: has = m->ntags; break;
        default: jw_fail(r, "malformed export kind"); return;
        }
        if (e->idx >= has) {
            jw_fail(r, e->kind == JWK_FUNC ? "unknown function" : e->kind == JWK_TABLE ? "unknown table" :
                       e->kind == JWK_MEMORY ? "unknown memory" : e->kind == JWK_TAG ? "unknown tag" : "unknown global");
            return;
        }
        if (e->kind == JWK_FUNC)
            m->declared[e->idx] |= JWD_REF;
        if (e->kind == JWK_TABLE)
            m->tables[e->idx].shared = 1;
        if (e->kind == JWK_GLOBAL && m->globals[e->idx].mut)
            m->globals[e->idx].shared = 1;
        m->nexports = i + 1;
    }
    if (r->err != NULL || n < 2)
        return;
    /* no two may have one name */
    v = jw_malloc(n * sizeof(*v));
    if (v == NULL) {
        jw_fail(r, "out of memory");
        return;
    }
    for (i = 0; i < n; i++) {
        v[i].p = r->start + m->exports[i].name.off;
        v[i].len = m->exports[i].name.len;
        v[i].i = i;
    }
    qsort(v, n, sizeof(*v), by_name);
    for (i = 1; i < n; i++)
        if (by_name(&v[i - 1], &v[i]) == 0) {
            jw_fail(r, "duplicate export name");
            break;
        }
    jw_free(v);
}

static void sec_start(JWModule *m, JWRd *r)
{
    uint32_t f = jw_u32(r);
    const JWType *t;

    if (r->err != NULL)
        return;
    if (f >= m->nfuncs) {
        jw_fail(r, "unknown function");
        return;
    }
    t = &m->types[m->ftype[f]];
    if (t->np != 0 || t->nr != 0) {
        jw_fail(r, "start function must take and give nothing");
        return;
    }
    m->has_start = 1;
    m->start = f;
}

static void sec_elems(JWModule *m, JWRd *r)
{
    uint32_t n = count(r, JW_MAX_SEGMENTS), i, k;

    m->elems = room(r, n, sizeof(JWElem));
    for (i = 0; i < n && r->err == NULL; i++) {
        JWElem *e = &m->elems[i];
        uint32_t f = jw_u32(r);

        if (r->err == NULL && f > 7) {
            jw_fail(r, "malformed element segment");
            return;
        }
        m->nelems = i + 1;
        e->type = JWT_FUNCREF | (f & 4 ? 0 : JWR_NONNULL);
        e->mode = (uint8_t)(!(f & 1) ? JWS_ACTIVE : f & 2 ? JWS_DECLARED : JWS_PASSIVE);
        if (e->mode == JWS_ACTIVE) {
            if (f & 2)
                e->table = jw_u32(r);
            if (r->err == NULL && e->table >= m->ntables) {
                jw_fail(r, "unknown table");
                return;
            }
            e->at = expr(m, r, m->tables[e->table].lim.wide ? JWT_I64 : JWT_I32, m->nglobals);
        }
        if (f & 3) {
            if (f & 4) {
                e->type = reftype(m, r);
            } else if (jw_u8(r) != 0 && r->err == NULL) {
                r->p--;
                jw_fail(r, "malformed element kind");
            }
        }
        if (r->err != NULL)
            return;
        if (e->mode == JWS_ACTIVE && !jw_sub(m, e->type, m->tables[e->table].type)) {
            jw_fail(r, "type mismatch between a table and its elements");
            return;
        }
        k = count(r, JW_MAX_TABLE);
        if (r->err != NULL || (e->v = room(r, k, sizeof(JWItem))) == NULL)
            return;
        e->n = k;
        for (k = 0; k < e->n && r->err == NULL; k++) {
            JWItem *it = &e->v[k];

            if (f & 4) {
                /* the value of a reference type is made by one instruction */
                JWExpr x = expr(m, r, e->type, m->nglobals);
                JWRd q = *r;

                if (r->err != NULL)
                    return;
                q.p = r->start + x.off;
#if QJS_WASM_GC
                {
                    /* more than one instruction, or one that makes something */
                    uint32_t op = jw_u8(&q);

                    if (op != JWO_GC) {
                        if (op == JWO_REF_NULL)
                            jw_s33(&q);
                        else
                            jw_u32(&q);
                    }
                    if (op == JWO_GC || jw_u8(&q) != JWO_END) {
                        if (m->nmade == m->capmade) {
                            uint32_t cap = m->capmade * 2 + 16;

                            if (!extend(r, &m->made, m->nmade, cap - m->nmade, sizeof(*m->made)))
                                return;
                            m->capmade = cap;
                        }
                        m->made[m->nmade].x = x;
                        m->made[m->nmade].type = e->type;
                        it->kind = JWI_MADE;
                        it->idx = m->nmade++;
                        continue;
                    }
                    q.p = r->start + x.off;
                }
#endif
                switch (jw_u8(&q)) {
                case JWO_REF_NULL: it->kind = JWI_NULL; break;
                case JWO_REF_FUNC: it->kind = JWI_FUNC; it->idx = jw_u32(&q); break;
                default: it->kind = JWI_GLOBAL; it->idx = jw_u32(&q); break;
                }
            } else {
                it->kind = JWI_FUNC;
                it->idx = jw_u32(r);
                if (r->err != NULL)
                    return;
                if (it->idx >= m->nfuncs) {
                    jw_fail(r, "unknown function");
                    return;
                }
                m->declared[it->idx] |= JWD_REF;
            }
        }
    }
}

static void sec_code(JWModule *m, JWRd *r)
{
    uint32_t n = count(r, JW_MAX_FUNCS), i;

    if (r->err == NULL && n != m->nfuncs - m->nimpf) {
        jw_fail(r, "function and code section have inconsistent lengths");
        return;
    }
    for (i = 0; i < n && r->err == NULL; i++) {
        uint32_t len = jw_u32(r);
        const uint8_t *p;

        if (r->err == NULL && len > JW_MAX_BODY) {
            jw_fail(r, "function body is too large");
            return;
        }
        p = jw_take(r, len);
        if (p == NULL || r->err != NULL)
            return;
        m->body[i].off = (uint32_t)(p - r->start);
        m->body[i].len = len;
    }
}

static void sec_data(JWModule *m, JWRd *r)
{
    uint32_t n = count(r, JW_MAX_SEGMENTS), i;

    m->datas = room(r, n, sizeof(JWData));
    for (i = 0; i < n && r->err == NULL; i++) {
        JWData *d = &m->datas[i];
        uint32_t f = jw_u32(r);
        const uint8_t *p;

        if (r->err == NULL && f > 2) {
            jw_fail(r, "malformed data segment");
            return;
        }
        d->mode = f == 1 ? JWS_PASSIVE : JWS_ACTIVE;
        if (f != 1) {
            uint32_t mem = f == 2 ? jw_u32(r) : 0;

            if (r->err == NULL && mem >= m->nmems) {
                jw_fail(r, "unknown memory");
                return;
            }
            d->mem = mem;
            d->at = expr(m, r, m->mems[mem].wide ? JWT_I64 : JWT_I32, m->nglobals);
        }
        d->len = jw_u32(r);
        p = jw_take(r, d->len);
        if (p == NULL || r->err != NULL)
            return;
        d->off = (uint32_t)(p - r->start);
        m->ndatas = i + 1;
    }
}

/* ---- the module ---- */

static void sections(JWModule *m, JWRd *r)
{
    /* the order of the known ones: tags stand behind the memory, and the number of data segments in front of the code */
    static const uint8_t rank[14] = { 0, 1, 2, 3, 4, 5, 7, 8, 9, 10, 12, 13, 11, 6 };
    static const uint8_t head[8] = { 0, 'a', 's', 'm', 1, 0, 0, 0 };
    uint32_t last = 0;
    int code = 0;
    const uint8_t *p;

    p = jw_take(r, 4);
    if (p == NULL || memcmp(p, head, 4) != 0) {
        r->p = r->start;
        r->err = NULL;
        jw_fail(r, "magic header not detected");
        return;
    }
    p = jw_take(r, 4);
    if (p == NULL || memcmp(p, head + 4, 4) != 0) {
        r->p = r->start + 4;
        r->err = NULL;
        jw_fail(r, "unknown binary version");
        return;
    }
    while (r->p < r->end) {
        uint32_t id = jw_u8(r), len;
        JWRd s;

        if (id > 13) {
            r->p--;
            jw_fail(r, "malformed section id");
            return;
        }
        len = jw_u32(r);
        p = jw_take(r, len);
        if (p == NULL || r->err != NULL)
            return;
        s = *r;
        s.p = p;
        s.end = p + len;
        if (id != 0) {
            if (rank[id] <= last) {
                s.err = NULL;
                jw_fail(&s, "unexpected section");
                *r = s;
                return;
            }
            last = rank[id];
        }
        /* functions, and what is said about them, are all known from here on */
        if (id != 0 && rank[id] > 3 && m->declared == NULL)
            m->declared = room(&s, m->nfuncs, 1);
        if (s.err == NULL)
            switch (id) {
            case 0: name(&s); s.p = s.end; break;
            case 1: sec_types(m, &s); break;
            case 2: sec_imports(m, &s); break;
            case 3: sec_funcs(m, &s); break;
            case 4: sec_tables(m, &s); break;
            case 5: sec_memory(m, &s); break;
            case 6: sec_globals(m, &s); break;
            case 7: sec_exports(m, &s); break;
            case 8: sec_start(m, &s); break;
            case 9: sec_elems(m, &s); break;
            case 10: sec_code(m, &s); code = 1; break;
            case 11: sec_data(m, &s); break;
            case 12: m->has_count = 1; m->count = jw_u32(&s); break;
            case 13: sec_tags(m, &s); break;
            }
        if (s.err == NULL && s.p != s.end)
            jw_fail(&s, "section size mismatch");
        if (s.err != NULL) {
            r->err = s.err;
            r->at = s.at;
            r->p = r->end;
            return;
        }
    }
    if (!code && m->nfuncs != m->nimpf) {
        jw_fail(r, "function and code section have inconsistent lengths");
        return;
    }
    if (m->has_count && m->count != m->ndatas) {
        jw_fail(r, "data count and data section have inconsistent lengths");
        return;
    }
    if (m->declared == NULL)
        m->declared = room(r, m->nfuncs, 1);
}

static int layout(JWModule *m)
{
    uint64_t at = JW_OFF_FUNCS + 32 * (uint64_t)m->nfuncs;

    m->off_sigs = (uint32_t)at;
    at = (at + 4 * (uint64_t)m->ntypes + 15) & ~(uint64_t)15;
    m->off_globals = (uint32_t)at;
    at = (at + 16 * (uint64_t)m->nglobals + 15) & ~(uint64_t)15;
    m->off_tabs = (uint32_t)at;
    at += 16 * (uint64_t)m->ntables;
    m->off_mems = (uint32_t)at;
    at += 16 * (uint64_t)(m->nmems != 0 ? m->nmems - 1 : 0);
    m->inst_size = (uint32_t)at;
    return at < INT32_MAX;          /* the limits above keep it far below */
}

JWModule *jw_parse(uint8_t *bytes, uint32_t len)
{
    JWModule *m = jw_calloc(1, sizeof(*m));
    JWRd r;

    if (m == NULL) {
        jw_free(bytes);
        return NULL;
    }
    m->refs = 1;
    m->bytes = bytes;
    m->len = len;
    memset(&r, 0, sizeof(r));
    r.start = r.p = bytes;
    r.end = bytes + len;
    m->tables = jw_calloc(JW_MAX_TABLES + 1, sizeof(JWTableT));
    m->mems = jw_calloc(JW_MAX_MEMS + 1, sizeof(JWLimits));
    if (m->tables == NULL || m->mems == NULL)
        jw_fail(&r, "out of memory");
    else if (len > JW_MAX_MODULE)
        jw_fail(&r, "module is too large");
    else
        sections(m, &r);
    if (r.err == NULL && !layout(m))
        jw_fail(&r, "module is too large");
    if (r.err != NULL)
        snprintf(m->err, sizeof(m->err), "%s at byte %u", r.err, r.at);
    return m;
}

void jw_module_free(JWModule *m)
{
    uint32_t i;

    if (m == NULL || --m->refs != 0)
        return;
    jw_free(m->consts);
    for (i = 0; i < m->ntypes; i++) {
        jw_free(m->types[i].v);
        jw_free(m->types[i].off);
    }
    for (i = 0; i < m->nelems; i++)
        jw_free(m->elems[i].v);
    jw_free(m->types);
    jw_free(m->made);
    jw_free(m->sigs);
    jw_free(m->ftype);
    jw_free(m->body);
    jw_free(m->declared);
    jw_free(m->tables);
    jw_free(m->mems);
    jw_free(m->globals);
    jw_free(m->tags);
    jw_free(m->imports);
    jw_free(m->exports);
    jw_free(m->elems);
    jw_free(m->datas);
    jw_free(m->bytes);
    jw_free(m);
}

/* ---- BLAKE2b (RFC 7693), without a key ---- */

static const uint64_t b2_iv[8] = {
    0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull, 0xa54ff53a5f1d36f1ull,
    0x510e527fade682d1ull, 0x9b05688c2b3e6c1full, 0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull,
};
static const uint8_t b2_sigma[10][16] = {
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 },
    { 14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3 },
    { 11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4 },
    { 7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8 },
    { 9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13 },
    { 2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9 },
    { 12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11 },
    { 13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10 },
    { 6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5 },
    { 10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0 },
};

static inline uint64_t b2_ror(uint64_t x, int n) { return x >> n | x << (64 - n); }

static void b2_block(uint64_t h[8], const uint8_t *p, uint64_t t, int last)
{
    uint64_t v[16], w[16];
    int i;

    memcpy(v, h, 64);
    memcpy(v + 8, b2_iv, 64);
    v[12] ^= t;                     /* the upper half of the length is 0 */
    if (last)
        v[14] = ~v[14];
    memcpy(w, p, 128);              /* both processors store the low byte first */
#define G(a, b, c, d, x, y) \
    do { \
        v[a] += v[b] + (x); v[d] = b2_ror(v[d] ^ v[a], 32); v[c] += v[d]; v[b] = b2_ror(v[b] ^ v[c], 24); \
        v[a] += v[b] + (y); v[d] = b2_ror(v[d] ^ v[a], 16); v[c] += v[d]; v[b] = b2_ror(v[b] ^ v[c], 63); \
    } while (0)
    for (i = 0; i < 12; i++) {
        const uint8_t *s = b2_sigma[i % 10];

        G(0, 4, 8, 12, w[s[0]], w[s[1]]);
        G(1, 5, 9, 13, w[s[2]], w[s[3]]);
        G(2, 6, 10, 14, w[s[4]], w[s[5]]);
        G(3, 7, 11, 15, w[s[6]], w[s[7]]);
        G(0, 5, 10, 15, w[s[8]], w[s[9]]);
        G(1, 6, 11, 12, w[s[10]], w[s[11]]);
        G(2, 7, 8, 13, w[s[12]], w[s[13]]);
        G(3, 4, 9, 14, w[s[14]], w[s[15]]);
    }
#undef G
    for (i = 0; i < 8; i++)
        h[i] ^= v[i] ^ v[i + 8];
}

void jw_blake2b(uint8_t out[32], const uint8_t *p, size_t n)
{
    uint64_t h[8], t = 0;
    uint8_t rest[128];

    memcpy(h, b2_iv, sizeof(h));
    h[0] ^= 0x01010000 ^ 32;        /* 32 bytes, no key */
    for (; n > 128; n -= 128, p += 128) {
        t += 128;
        b2_block(h, p, t, 0);
    }
    memset(rest, 0, sizeof(rest));
    if (n != 0)
        memcpy(rest, p, n);
    b2_block(h, rest, t + n, 1);
    memcpy(out, h, 32);
}
#endif /* QJS_WASM */
