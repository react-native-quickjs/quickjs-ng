/*
 * WebAssembly in CPU profiles. Included by quickjs-wasm-rt.inc.
 *
 * Compiled functions have no records of their own, but each keeps the frame pointer of its caller, and the return address says which function that
 * is. Where a run left its code is in the JWOuts, which are only made while a profile is taken: code that was entered before that is not seen.
 */

#define JW_FOUND 1024               /* a power of 2 */
/* What is known about an address: the function whose code it is in. `m` NULL: it is in none. */
struct JWFound { const void *at; const JWModule *m; uint32_t i; };

/* The function whose code `at` is in, by its number without the imported ones. */
static const JWModule *jw_code_at(JWStore *st, const void *at, uint32_t *pi)
{
    const uintptr_t a = (uintptr_t)at;
    struct JWFound *k, here = { 0 };
    struct list_head *el;

    if (st->found == NULL)
        st->found = calloc(JW_FOUND, sizeof(*st->found));
    k = st->found != NULL ? &st->found[(a ^ a >> 10) & (JW_FOUND - 1)] : &here;
    if (k->at == at) {
        *pi = k->i;
        return k->m;
    }
    k->at = at;
    k->m = NULL;
    list_for_each(el, &st->owners) {
        const JWModule *m = list_entry(el, JWOwner, link)->m;
        const JWCodes *c = m->code;
        const uint32_t n = m->nfuncs - m->nimpf;
        uint32_t lo = 0, hi = n;

        if (c == NULL)
            continue;
        if (c->base != NULL && a - (uintptr_t)c->base < c->size) {
            const uint32_t off = (uint32_t)(a - (uintptr_t)c->base);

            while (hi - lo > 1) {
                const uint32_t mid = (lo + hi) / 2;

                if (c->offs[mid] <= off)
                    lo = mid;
                else
                    hi = mid;
            }
            k->m = m;
            k->i = lo;
            break;
        }
#if JW_COMPILER
        for (lo = 0; c->fn != NULL && lo < n; lo++)
            if (c->fn[lo] != NULL && a - (uintptr_t)c->fn[lo] < c->fnlen[lo])
                break;
        if (c->fn != NULL && lo < n) {
            k->m = m;
            k->i = lo;
            break;
        }
#endif
    }
    *pi = k->i;
    return k->m;
}

/* The next frame of WebAssembly, if it is further in than what the walk through the frames of the engine comes to next. */
static SS_NO_ASAN bool js_wasm_prof_step(JSRuntime *rt, JSDebugWalk *w, JSDebugFrame *out)
{
    for (; w->out != NULL; w->in_run = false, w->out = w->out->prev) {
        const JWOut *o = w->out;

        if (!w->in_run) {
            if (w->it.light != NULL || o->sf != w->it.sf)
                return false;
            w->in_run = true;
            w->wasm = o->in;
            w->wasm_fp = o->in != NULL ? (void *)o->slots : (void *)o->fp;
            w->wasm_pc = o->in != NULL ? (const void *)o->pc : o->ret;
            if (o->host || o->over != NULL) {
                memset(out, 0, sizeof(*out));
                out->pos = out->vals = UINT32_MAX;
                out->wasm = rt->wasm;
                if (o->over != NULL) {
                    out->wasm_m = jw_home(o->over)->own->m;
                    out->wasm_i = (o->over->idx & JWF_IDX) - out->wasm_m->nimpf;
                }
                return true;
            }
        }
        if (o->in != NULL && w->wasm != NULL) {
            JWInstance *in = (JWInstance *)w->wasm;
            JWSlot *fp = w->wasm_fp;
            const JWCell *pc = w->wasm_pc;
            const JWIFn *fn = jw_ifn_at(in, pc - 1);

            memset(out, 0, sizeof(*out));
            out->pos = out->vals = UINT32_MAX;
            out->wasm = in;
            out->wasm_m = in->own->m;
            out->wasm_i = fn->index;
            pc = fp[fn->hdr].p;
            w->wasm = jw_outer(&in, &fp, &pc) ? in : NULL;
            w->wasm_fp = fp;
            w->wasm_pc = pc;
            return true;
        }
        if (o->in == NULL && o->fp != NULL) {
            uint32_t i;
            const JWModule *m = jw_code_at(rt->wasm, w->wasm_pc, &i);

            if (m != NULL) {
                memset(out, 0, sizeof(*out));
                out->pos = out->vals = UINT32_MAX;
                out->wasm = rt->wasm;
                out->wasm_m = m;
                out->wasm_i = i;
                w->wasm_pc = ((void **)w->wasm_fp)[1];
                w->wasm_fp = ((void **)w->wasm_fp)[0];
                return true;
            }
        }
    }
    return false;
}

/* The names the module gives its functions: where each one is in its bytes, and its length. */
static const uint32_t *jw_names(const JWModule *m)
{
    JWCodes *c = m->code;
    JWRd r = { .start = m->bytes, .p = m->bytes + 8, .end = m->bytes + m->len };

    if (c->names != NULL || (c->names = calloc(m->nfuncs + 1, 2 * sizeof(*c->names))) == NULL)
        return c->names;
    while (r.p < r.end && r.err == NULL) {
        const uint32_t id = jw_u8(&r), len = jw_u32(&r);
        const uint8_t *p = jw_take(&r, len);
        JWRd s = { .start = m->bytes, .p = p, .end = p + len };
        uint32_t n;

        if (r.err != NULL || id != 0)
            continue;
        n = jw_u32(&s);
        p = jw_take(&s, n);
        if (s.err != NULL || n != 4 || memcmp(p, "name", 4) != 0)
            continue;
        while (s.p < s.end && s.err == NULL) {
            const uint32_t part = jw_u8(&s), size = jw_u32(&s);
            JWRd f = { .start = m->bytes };

            f.p = jw_take(&s, size);
            f.end = f.p + size;
            if (s.err != NULL || part != 1)
                continue;
            for (n = jw_u32(&f); n != 0 && f.err == NULL; n--) {
                const uint32_t i = jw_u32(&f), l = jw_u32(&f);

                p = jw_take(&f, l);
                if (f.err == NULL && i < m->nfuncs && jw_utf8(p, p + l)) {
                    c->names[2 * i] = (uint32_t)(p - m->bytes);
                    c->names[2 * i + 1] = l;
                }
            }
        }
        break;
    }
    return c->names;
}

/* What a profile says of a frame of WebAssembly. False: it is not a function, but the way from one to JavaScript. */
static bool js_wasm_prof_info(const JSDebugFrame *f, char *name, size_t size, uint32_t *script, int *col)
{
    const JWModule *m = f->wasm_m;
    const uint32_t *names;
    uint32_t i, n;

    if (m == NULL)
        return false;
    i = m->nimpf + f->wasm_i;
    names = jw_names(m);
    n = names != NULL ? names[2 * i + 1] : 0;
    if (n >= size)
        for (n = (uint32_t)size - 1; n != 0 && (m->bytes[names[2 * i] + n] & 0xc0) == 0x80; n--)
            ;
    if (n != 0)
        memcpy(name, m->bytes + names[2 * i], n);
    name[n] = '\0';
    if (n == 0)
        snprintf(name, size, "wasm-function[%u]", i);
    *script = m->script;
    *col = (int)m->body[f->wasm_i].off + 1;
    return true;
}

static bool js_wasm_is_func(JSRuntime *rt, const JSObject *p) { return rt->wasm != NULL && p->class_id == rt->wasm->cls[JO_FUNC]; }

/* JavaScript has called `f`, which is over. */
static __attribute__((noinline)) void jw_prof_over(JSContext *ctx, JWFunc *f)
{
    JWStore *st = ctx->rt->wasm;
    JWOut o = { 0 };

    f = jw_origin(f);
    if (!(f->idx & JWF_HOST))
        o.over = f;
    jw_out(ctx->rt, &o, __builtin_frame_address(0));
    js_prof_edge(ctx, NULL, false);
    st->out = o.prev;
}

/* jw_host_call from the place that `o` says. */
static uint64_t jw_prof_host(JWFunc *f, JWRegs *r, const uint64_t *stk, JWOut *o)
{
    JWOwner *own = jw_home(f)->own;
    JSContext *ctx = own->ctx;
    JSValueConst callee = own->imps[f->idx & JWF_IDX];
    uint64_t n;

    jw_out(ctx->rt, o, __builtin_frame_address(0));
    js_prof_edge(ctx, NULL, false);
    o->host = true;
    n = jw_host_call(f, r, stk);
    js_prof_edge(ctx, JS_VALUE_GET_TAG(callee) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(callee) : NULL, false);
    ctx->rt->wasm->out = o->prev;
    return n;
}
static __attribute__((noinline)) uint64_t jw_prof_host_out(JWFunc *f, JWRegs *r, const uint64_t *stk)
{
    void **stub = (void **)(uintptr_t)stk - 2;
    JWOut o = { .fp = stub[0], .ret = stub[1] };

    return jw_prof_host(f, r, stk, &o);
}
