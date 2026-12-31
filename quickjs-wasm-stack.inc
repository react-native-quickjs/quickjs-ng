/*
 * Where WebAssembly is: its frames in backtraces. Included by quickjs-wasm-rt.inc.
 *
 * Compiled functions have no records of their own, but each keeps the frame pointer of its caller, and the return address says which function that
 * is. Where a run left its code is in the JWOuts. The code has no table of positions either: a function is compiled once more when a backtrace asks
 * where in it an address is, which makes the same code and says what each piece of it is for.
 */

#define JW_FOUND 1024               /* a power of 2 */
/* What is known about an address: the function whose code it is in. `m` NULL: it is in none. */
struct JWFound { const void *at; const JWModule *m; uint32_t i, off, len; };

/* The function whose code `at` is behind an instruction of, by its number without the imported ones; where in the code that is, and the length: of
   code in one block the room it has. */
static const JWModule *jw_code_at(JSRuntime *rt, const void *at, uint32_t *pi, uint32_t *poff, uint32_t *plen)
{
    JWStore *st = rt->wasm;
    const uintptr_t a = (uintptr_t)at - 1;
    struct JWFound *k, here = { 0 };
    struct list_head *el;

    if (st->found == NULL) {
        jw_memory_of(rt);
        st->found = jw_calloc(JW_FOUND, sizeof(*st->found));
    }
    k = st->found != NULL ? &st->found[(a ^ a >> 10) & (JW_FOUND - 1)] : &here;
    if (k->at == at)
        goto found;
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

            uint32_t best = 0, q;

            /* a function without code is where the one before it is */
            while (hi - lo > 1) {
                const uint32_t mid = (lo + hi) / 2;

                for (q = mid; q > lo && c->offs[q] == JW_NO_CODE; q--)
                    ;
                if (c->offs[q] != JW_NO_CODE && c->offs[q] > off) {
                    hi = q;
                } else {
                    lo = mid;
                    best = c->offs[q] != JW_NO_CODE ? q : best;
                }
            }
            for (q = best + 1; q < n && c->offs[q] == JW_NO_CODE; q++)
                ;
            k->m = m;
            k->i = best;
            k->off = off - c->offs[best];
            k->len = (q < n ? c->offs[q] : c->size) - c->offs[best];
            break;
        }
#if JW_COMPILER
        for (lo = 0; c->fn != NULL && lo < n; lo++)
            if (c->fn[lo] != NULL && a - (uintptr_t)c->fn[lo] < c->fnlen[lo])
                break;
        if (c->fn != NULL && lo < n) {
            k->m = m;
            k->i = lo;
            k->off = (uint32_t)(a - (uintptr_t)c->fn[lo]);
            k->len = c->fnlen[lo];
            break;
        }
#endif
    }
found:
    *pi = k->i;
    if (poff != NULL) {
        *poff = k->off;
        *plen = k->len;
    }
    return k->m;
}


/* ---- names ---- */

static uint64_t jw_hash_word(const uint8_t *p) { return get_u64(p); }
static void jw_hash_mul(uint64_t *a, uint64_t *b)
{
    const unsigned __int128 r = (unsigned __int128)*a * *b;

    *a = (uint64_t)r;
    *b = (uint64_t)(r >> 64);
}
static uint64_t jw_hash_mix(uint64_t a, uint64_t b)
{
    jw_hash_mul(&a, &b);
    return a ^ b;
}

/* The number V8 has in the address of a module: rapidhash, of which 30 bits stay, and the mark of a hash behind them. */
static uint32_t jw_hash(const uint8_t *p, size_t len)
{
    static const uint64_t K[3] = { 0x2d358dccaa6c78a5, 0x8bb84b93962eacc9, 0x4b33a62ed433d4a3 };
    uint64_t seed = jw_hash_mix(K[0], K[1]) ^ len, a = 0, b = 0;
    size_t n = len;

    if (len > 16) {
        if (n > 48) {
            uint64_t second = seed, third = seed;

            for (; n >= 48; p += 48, n -= 48) {
                seed = jw_hash_mix(jw_hash_word(p) ^ K[0], jw_hash_word(p + 8) ^ seed);
                second = jw_hash_mix(jw_hash_word(p + 16) ^ K[1], jw_hash_word(p + 24) ^ second);
                third = jw_hash_mix(jw_hash_word(p + 32) ^ K[2], jw_hash_word(p + 40) ^ third);
            }
            seed ^= second ^ third;
        }
        if (n > 16) {
            seed = jw_hash_mix(jw_hash_word(p) ^ K[2], jw_hash_word(p + 8) ^ seed ^ K[1]);
            if (n > 32)
                seed = jw_hash_mix(jw_hash_word(p + 16) ^ K[2], jw_hash_word(p + 24) ^ seed);
        }
        a = jw_hash_word(p + n - 16);
        b = jw_hash_word(p + n - 8);
    } else {                        /* no module is shorter than 8 bytes */
        a = jw_hash_word(p);
        b = jw_hash_word(p + len - 8);
    }
    a ^= K[1];
    b ^= seed;
    jw_hash_mul(&a, &b);
    return (uint32_t)jw_hash_mix(a ^ K[0] ^ len, b ^ K[1]) << 2 | 2;
}

/* The names the module gives its functions, and behind them its own: where each one is in its bytes, and its length. */
static const uint32_t *jw_names(const JWModule *m)
{
    JWCodes *c = m->code;
    JWRd r = { .start = m->bytes, .p = m->bytes + 8, .end = m->bytes + m->len };

    jw_memory_as(m);
    if (c->names != NULL || (c->names = jw_calloc(m->nfuncs + 1, 2 * sizeof(*c->names))) == NULL)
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
            if (s.err != NULL || part > 1)
                continue;
            if (part == 0) {
                const uint32_t l = jw_u32(&f);

                p = jw_take(&f, l);
                if (f.err == NULL && jw_utf8(p, p + l)) {
                    c->names[2 * m->nfuncs] = (uint32_t)(p - m->bytes);
                    c->names[2 * m->nfuncs + 1] = l;
                }
                continue;
            }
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

/* The address backtraces have for the module, or NULL: made of its name, if it has one, and its bytes. */
static const char *jw_url(const JWModule *m)
{
    JWCodes *c = m->code;
    const uint32_t *names;
    uint32_t n;

    if (c == NULL || c->url != NULL || (names = jw_names(m)) == NULL)
        return c != NULL ? c->url : NULL;
    n = names[2 * m->nfuncs + 1];
    jw_memory_as(m);
    c->url = jw_malloc((size_t)n + 32);
    if (c->url != NULL) {
        char *p = c->url;

        memcpy(p, "wasm://wasm/", 12);
        p += 12;
        memcpy(p, m->bytes + names[2 * m->nfuncs], n);
        p += n;
        if (n != 0)
            *p++ = '-';
        snprintf(p, 9, "%08x", (unsigned)jw_hash(m->bytes, m->len));
    }
    return c->url;
}

/* ---- places ---- */

#if JW_COMPILER
/* Of compiled code: see JWPlaces. NULL: nothing is known. */
static const JWPlaces *jw_places(JSRuntime *rt, const JWModule *m, uint32_t i, uint32_t len)
{
    JWCodes *c = m->code;
    JWPlaces *p = NULL;

    if (c->places == NULL && (c->places = jw_calloc(m->nfuncs - m->nimpf + 1, sizeof(*c->places))) == NULL)
        return NULL;
    if (c->places[i] == NULL) {
        if (js_check_stack_overflow(rt, JW_STACK_MARGIN + 32768))
            return NULL;            /* another time */
        if (c->comp == NULL)
            c->comp = jw_comp_new(m);
        if (c->comp != NULL)        /* functions that are compiled together call each other directly */
            p = jw_places_of(c->comp, i, c->base != NULL && c->offs[i] != JW_NO_CODE, len);
        c->places[i] = p != NULL ? p : &jw_no_places;
    }
    return c->places[i] != &jw_no_places ? c->places[i] : NULL;
}
#endif

/* Has the function no frame whose code `at` is behind an instruction of? -1: not known. */
static int jw_is_bare(JSRuntime *rt, const void *at)
{
#if JW_COMPILER
    uint32_t i, off, len;
    const JWModule *m = jw_code_at(rt, at, &i, &off, &len);
    const JWPlaces *p = m != NULL ? jw_places(rt, m, i, len) : NULL;

    if (p != NULL)
        return p->bare;
#else
    (void)rt;
    (void)at;
#endif
    return -1;
}

static int jw_bt_put(JSRegBtFrame *bt, int nb, int max, const JWModule *m, uint32_t i, uint32_t at)
{
    if (nb < max) {
        memset(&bt[nb], 0, sizeof(bt[nb]));
        bt[nb].func = JS_UNDEFINED;
        bt[nb].rpc = -1;
#if QJS_EMBED
        bt[nb].receiver = JS_UNINITIALIZED;
#endif
        bt[nb].wasm = m;
        bt[nb].wasm_i = i;
        bt[nb].wasm_at = at;
        nb++;
    }
    return nb;
}

#if JW_COMPILER
/* The function with the byte `at` of the module in its body, without the imported ones. */
static uint32_t jw_func_with(const JWModule *m, uint32_t at)
{
    uint32_t lo = 0, hi = m->nfuncs - m->nimpf;

    while (hi - lo > 1) {
        const uint32_t mid = (lo + hi) / 2;

        if (m->body[mid].off <= at)
            lo = mid;
        else
            hi = mid;
    }
    return lo;
}
#endif

/* The frame of a compiled function, and in front of it those of the functions that were put into it. */
static int jw_bt_compiled(JSRuntime *rt, JSRegBtFrame *bt, int nb, int max, const JWModule *m, uint32_t i, uint32_t off, uint32_t len)
{
#if JW_COMPILER
    const JWPlaces *p = jw_places(rt, m, i, len);

    if (p != NULL) {
        uint32_t lo = 0, hi = p->n, k;

        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2;

            if (p->v[mid].pos <= off)
                lo = mid + 1;
            else
                hi = mid;
        }
        k = lo != 0 ? p->v[lo - 1].place : 0;
        if (k != 0) {
            for (; k != 0; k = p->places[k - 1].up)
                nb = jw_bt_put(bt, nb, max, m, jw_func_with(m, p->places[k - 1].at), p->places[k - 1].at);
            return nb;
        }
    }
#else
    (void)rt;
    (void)off;
    (void)len;
#endif
    return jw_bt_put(bt, nb, max, m, i, 0);
}

/* The byte of the instruction in front of `pc`, or 0. */
static uint32_t jw_cell_at(const JWModule *m, JWIFn *f, const JWCell *pc)
{
    const uint32_t cell = (uint32_t)(pc - 1 - f->code);
    uint32_t lo = 0, hi;

    if (f->marks == NULL) {
        JWProbe probe = { .notes = 1 };
        JWIFn *g = jw_translate(m, f->index, &probe);

        if (g != NULL && g->len == f->len) {
            f->marks = g->marks;
            f->nmarks = g->nmarks;
            g->marks = NULL;
        }
        jw_ifn_free(g);
    }
    for (hi = f->marks != NULL ? f->nmarks : 0; lo < hi;) {
        const uint32_t mid = (lo + hi) / 2;

        if (f->marks[mid].cell <= cell)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo != 0 ? f->marks[lo - 1].at : 0;
}

/* The frames of the runs that are further in than the engine's frame `sf`, and further out than all that is in `bt` already. */
static SS_NO_ASAN int js_wasm_bt_frames(JSRuntime *rt, const JWOut **po, const JSStackFrame *sf, JSRegBtFrame *bt, int nb, int max)
{
    JWOut whole;
    const JWOut *o;
    const JWModule *m;
    uint32_t i, off, len;

    for (; (o = *po) != NULL && o->sf == sf && nb < max; *po = o->prev) {
        whole = jw_out_of(o);
        o = &whole;
        if (o->over != NULL)
            continue;
        if (o->in != NULL) {
            JWInstance *in = o->in;
            JWSlot *fp = o->slots;
            const JWCell *pc = o->pc;

            do {
                JWIFn *f = jw_ifn_at(in, pc - 1);

                nb = jw_bt_put(bt, nb, max, in->own->m, f->index, jw_cell_at(in->own->m, f, pc));
                pc = fp[f->hdr].p;
            } while (nb < max && jw_outer(&in, &fp, &pc));
            continue;
        }
        if (o->bare != NULL && (m = jw_code_at(rt, o->bare, &i, &off, &len)) != NULL)
            nb = jw_bt_compiled(rt, bt, nb, max, m, i, off, len);
        if (o->fp != NULL) {
            void **fp = o->fp;
            const void *ret = o->ret;

            for (; nb < max && (m = jw_code_at(rt, ret, &i, &off, &len)) != NULL; ret = fp[1], fp = fp[0])
                nb = jw_bt_compiled(rt, bt, nb, max, m, i, off, len);
        }
    }
    return nb;
}
static const JWOut *js_wasm_bt_outs(JSRuntime *rt) { return rt->wasm != NULL ? rt->wasm->out : NULL; }

/* What a backtrace says of such a frame. *name: a string, or null; *url: a string. False: no memory, and there is no exception. */
static bool js_wasm_bt_names(JSContext *ctx, const JSRegBtFrame *f, JSValue *name, JSValue *url)
{
    const JWModule *m = f->wasm;
    const uint32_t *names = jw_names(m);
    const char *u = jw_url(m);
    const uint32_t i = m->nimpf + f->wasm_i;

    *name = names != NULL && names[2 * i + 1] != 0 ? JS_NewStringLen(ctx, (const char *)m->bytes + names[2 * i], names[2 * i + 1]) : JS_NULL;
    *url = JS_NewString(ctx, u != NULL ? u : "wasm://wasm");
    if (JS_IsException(*name) || JS_IsException(*url)) {
        JS_FreeValue(ctx, *name);
        JS_FreeValue(ctx, *url);
        JS_FreeValue(ctx, JS_GetException(ctx));
        *name = JS_NULL;
        *url = JS_UNDEFINED;
        return false;
    }
    return true;
}
static uint32_t js_wasm_bt_number(const JSRegBtFrame *f) { return f->wasm->nimpf + f->wasm_i; }
static bool js_wasm_is_func(JSRuntime *rt, const JSObject *p) { return rt->wasm != NULL && p->class_id == rt->wasm->cls[JO_FUNC]; }
