/*
 * WebAssembly in CPU profiles. Included by quickjs-wasm-rt.inc.
 *
 * The frames are found as for a backtrace (quickjs-wasm-stack.inc), one at a time.
 */

/* The next frame of WebAssembly, if it is further in than what the walk through the frames of the engine comes to next. */
static SS_NO_ASAN bool js_wasm_prof_step(JSRuntime *rt, JSDebugWalk *w, JSDebugFrame *out)
{
    for (; w->out != NULL; w->in_run = false, w->out = w->out->prev) {
        const JWOut whole = jw_out_of(w->out), *o = &whole;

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
            const JWModule *m = jw_code_at(rt->wasm, w->wasm_pc, &i, NULL, NULL);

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

/* jw_host_call with both ends noted. `o`, which says where it is called, is the innermost record; it says that it is in JavaScript only behind it,
   as the call has a record of its own. */
static __attribute__((noinline)) uint64_t jw_prof_host(JWFunc *f, JWRegs *r, const uint64_t *stk, JWOut *o)
{
    JWOwner *own = jw_home(f)->own;
    JSContext *ctx = own->ctx;
    JSValueConst callee = own->imps[f->idx & JWF_IDX];
    const bool compiled = o->in == NULL;
    uint64_t n;

    js_prof_edge(ctx, NULL, false);
    if (compiled)
        ctx->rt->wasm->out = o->prev;       /* the call's own record has the place too */
    n = jw_host_call(f, r, stk);
    ctx->rt->wasm->out = o;
    o->host = true;
    js_prof_edge(ctx, JS_VALUE_GET_TAG(callee) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(callee) : NULL, false);
    o->host = false;
    return n;
}
