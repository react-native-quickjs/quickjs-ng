/*
 * WebAssembly: the way of one function from its bytes to machine code, and of a whole module.
 */
#include "quickjs-wasm-int.h"

#if QJS_WASM
#include <stdio.h>
#include <stdlib.h>

#define ARENA_BASE  ((size_t)32 << 20)
#define ARENA_BYTE  400                     /* for each byte of the body; only what is touched takes memory */
#define ARENA_MAX   ((size_t)768 << 20)

void jw_comp_guard(JWComp *c, int on) { c->guard = on; }

JWComp *jw_comp_new(const JWModule *m)
{
    JWComp *c = jw_calloc(1, sizeof(*c));

    if (c == NULL)
        return NULL;
    c->m = m;
    c->in = jw_calloc(1, sizeof(*c->in));
    if (c->in == NULL) {
        jw_free(c);
        return NULL;
    }
    c->guard = QJS_WASM_GUARD;
    c->lay.has_sse41 = 1;
    c->in->lay = &c->lay;
    return c;
}

void jw_comp_free(JWComp *c)
{
    if (c == NULL)
        return;
    jj_arena_free(&c->a);
    jw_free(c->calls);
    jw_free(c->known);
    jw_free(c->in);
    jw_free(c);
}

/* Empty memory for a body of `len` bytes. */
static int fresh(JWComp *c, uint32_t len)
{
    size_t need = ARENA_BASE + (size_t)len * ARENA_BYTE;

    if (need > ARENA_MAX)
        need = ARENA_MAX;
    /* what a large function took is given back after it */
    if (c->a.base != NULL && c->cap >= need && (c->cap <= 4 * ARENA_BASE || need > ARENA_BASE * 2)) {
        jj_arena_reset(&c->a);
        return 1;
    }
    jj_arena_free(&c->a);
    c->cap = 0;
    if (jj_arena_init_cap(&c->a, need, jw_memory_host()) != 0) {
        memset(&c->a, 0, sizeof(c->a));
        return 0;
    }
    c->cap = need;
    return 1;
}

int jw_validate(JWComp *c, uint32_t i, char *err, size_t nerr)
{
    JWRd r;
    int k;

    if (!fresh(c, 0) || (k = jw_build(c, i, 0, 0, NULL, &r)) == JWB_MEMORY) {
        snprintf(err, nerr, "out of memory");
        return 0;
    }
    if (k == JWB_OK)
        return 1;
    snprintf(err, nerr, "in function #%u: %s at byte %u", c->m->nimpf + i, r.err != NULL ? r.err : "too large", r.at);
    return 0;
}

#if !QJS_WASM_INTERPRET
/* The build gives a checksum of the sources (jit/jit.cmake). Without one, the time this file was compiled has to do. */
#ifndef QJS_WASM_BUILD_ID
#define QJS_WASM_BUILD_ID __DATE__ " " __TIME__
#endif
const char jw_build_id[] = QJS_WASM_BUILD_ID;

static JGraph *new_graph(JWComp *c)
{
    JGraph *g = jj_alloc(&c->a, sizeof(*g));
    JNode none;

    if (g == NULL)
        return NULL;
    g->in = c->in;
    g->a = &c->a;
    g->lay = &c->lay;
    g->cabi = g->wasm = 1;
    g->max_nodes = JW_MAX_NODES;
    /* number 0 is no value: the register allocation takes it for "none" */
    memset(&none, 0, sizeof(none));
    none.op = J_NOP;
    none.in[0] = none.in[1] = none.in[2] = none.next = none.snap = JN_NONE;
    return jj_push(&c->a, &g->n, none) ? g : NULL;
}

int jw_compile(JWComp *c, uint32_t i, int direct, JWCode *out, char *err, size_t nerr)
{
    uint32_t len = c->m->body[i].len, k;
    int plain;

    for (plain = len > JW_PLAIN_BODY || (c->m->declared[c->m->nimpf + i] & JWD_TRY); plain < 2; plain++) {
        JGraph *g;
        JAlloc *al;
        JJOutput *o;
        JWRd r;
        int b;

        if (!fresh(c, len))
            break;
        g = new_graph(c);
        al = jj_alloc(&c->a, sizeof(*al));
        o = jj_alloc(&c->a, sizeof(*o));
        if (g == NULL || al == NULL || o == NULL)
            break;
        g->notes = c->notes;
        b = jw_build(c, i, plain, direct, g, &r);
        if (b == JWB_INVALID) {
            snprintf(err, nerr, "in function #%u: %s at byte %u", c->m->nimpf + i, r.err, r.at);
            return 0;
        }
        if (b == JWB_SAME) {
            plain = (c->m->declared[c->m->nimpf + i] & JWD_TRY ? 1 : plain) - 1;
            continue;
        }
        if (b != JWB_OK || !jw_optimize(c, g) || !jj_regalloc(g, al) || !jj_lower(g, al, o)) {
#if defined(JW_TEST_ENV) && JW_TEST_ENV
            /* the result would still be right, only slow: no other test finds this */
            if (b == JWB_OK && len < 40000 && !c->a.oom) {
                fprintf(stderr, "wasm: function #%u of %u bytes gets no optimized code\n", c->m->nimpf + i, len);
                abort();
            }
#endif
            continue;               /* once more, in the way that takes less of everything */
        }
        if (o->nrelocs > c->callcap) {
            JWCall *v = jw_realloc(c->calls, o->nrelocs * sizeof(*v));

            if (v == NULL)
                break;
            c->calls = v;
            c->callcap = o->nrelocs;
        }
        for (k = 0; k < o->nrelocs; k++) {
            c->calls[k].at = o->relocs[k].pos;
            c->calls[k].func = o->relocs[k].helper - JRL_SYMBOL;
        }
        c->g = g;
        c->o = o;
        out->code = o->code;
        out->len = o->code_len;
        out->calls = c->calls;
        out->ncalls = o->nrelocs;
        return 1;
    }
    snprintf(err, nerr, "function #%u is too large to be compiled", c->m->nimpf + i);
    return 0;
}

JWPlaces *jw_places_of(JWComp *c, uint32_t i, int direct, uint32_t len)
{
    JWPlaces *p = NULL;
    JWCode o;
    char err[160];
    uint32_t k, n;

    c->notes = 1;
    if (jw_compile(c, i, direct, &o, err, sizeof(err)) && (o.len == len || ((o.len + 15) & ~15u) == len)) {
        const JGraph *g = c->g;

        n = c->o->nmarks;
        p = jw_malloc(sizeof(*p) + n * sizeof(*p->v) + g->places.n * sizeof(*p->places));
        if (p != NULL) {
            p->bare = c->o->bare;
            p->n = n;
            p->places = (JWPlace *)(void *)&p->v[n];
            for (k = 0; k < n; k++) {
                const uint32_t node = c->o->marks[k].helper;

                p->v[k].pos = c->o->marks[k].pos;
                p->v[k].place = node < g->placeof.n ? g->placeof.v[node] : 0;
            }
            if (g->places.n != 0)
                memcpy(p->places, g->places.v, g->places.n * sizeof(*p->places));
        }
    }
    c->notes = 0;
    return p;
}

/* Write the distance to its target into a call. */
static int link_call(uint8_t *code, uint32_t at, uint32_t to)
{
#if JJ_X64
    uint32_t d = to - (at + 4);

    memcpy(code + at, &d, 4);
#else
    int64_t d = (int64_t)to - at;
    uint32_t w;

    if (d >= (1 << 27) || d < -(1 << 27))
        return 0;
    memcpy(&w, code + at, 4);                   /* a call, or a jump */
    w = (w & 0xfc000000u) | ((uint32_t)(d >> 2) & 0x3ffffffu);
    memcpy(code + at, &w, 4);
#endif
    return 1;
}

uint8_t *jw_compile_all(JWComp *c, uint32_t *offs, uint32_t *size, char *err, size_t nerr)
{
    uint32_t n = c->m->nfuncs - c->m->nimpf, i, k, ncalls = 0, capcalls = 0;
    size_t len = 0, cap = 0;
    uint8_t *buf = NULL;
    JWCall *calls = NULL;

    /* which tables change is known when all functions have been read */
    if (c->m->nelems != 0 && !c->m->seen) {
        for (i = 0; i < n; i++)
            if (!jw_validate(c, i, err, nerr))
                goto fail;
        ((JWModule *)c->m)->seen = 1;
    }
    for (i = 0; i < n; i++) {
        JWCode o;
        size_t at = (len + 15) & ~(size_t)15;

        if (!jw_compile(c, i, 1, &o, err, nerr))
            goto fail;
        if (at + o.len > cap) {
            uint8_t *p;

            cap = (at + o.len) * 2;
            p = jw_realloc(buf, cap);
            if (p == NULL)
                goto oom;
            buf = p;
        }
        if (at + o.len > INT32_MAX) {
            snprintf(err, nerr, "the code of the module is too large");
            goto fail;
        }
        if (o.ncalls > capcalls - ncalls) {
            JWCall *p;

            capcalls = (ncalls + o.ncalls) * 2;
            p = jw_realloc(calls, capcalls * sizeof(*p));
            if (p == NULL)
                goto oom;
            calls = p;
        }
        memset(buf + len, JJ_X64 ? 0xcc : 0, at - len);     /* not run: an instruction that stops */
        memcpy(buf + at, o.code, o.len);
        for (k = 0; k < o.ncalls; k++) {
            calls[ncalls].at = o.calls[k].at + (uint32_t)at;
            calls[ncalls++].func = o.calls[k].func;
        }
        offs[i] = (uint32_t)at;
        len = at + o.len;
    }
    for (k = 0; k < ncalls; k++)
        if (!link_call(buf, calls[k].at, offs[calls[k].func - c->m->nimpf])) {
            snprintf(err, nerr, "the code of the module is too large");
            goto fail;
        }
    jw_free(calls);
    *size = (uint32_t)len;
    return buf != NULL ? buf : jw_malloc(1);
oom:
    snprintf(err, nerr, "out of memory");
fail:
    jw_free(calls);
    jw_free(buf);
    return NULL;
}
#endif /* !QJS_WASM_INTERPRET */
#endif /* QJS_WASM */
