/*
 * What one run learned about its hot functions, for the next one.
 *
 * A profile holds, for each function that got hot, the feedback the optimizer worked from: which kinds of values its instructions met, which
 * branches were taken, and which assumptions failed. It names no address, shape or atom, so it fits every machine and may ship with the
 * program. A function is found again by its place in the source and the instructions of its code; one that changed is not found and warms up
 * as usual.
 *
 * A function the profile knows does not have to get hot again. Its first call is watched, which fills in what the file cannot say (shapes, and
 * the functions it calls), and then it is compiled. The feedback is a guess like any other: every assumption keeps its check, so a wrong
 * profile costs time and nothing else.
 *
 * The file: a head (magic, number of functions), then for each function its key, the hash of its code, the length of its code, how hot it was
 * the size of what follows, and flags (1: a loop of it was entered on its own; 2: an
 * instruction met several shapes or functions; from bit 8 on, how many shapes and functions its instructions met in all); then the feedback bytes that are not zero, as pairs of a distance and a value.
 */
#define JIT_SPEED_MAGIC "QJSJITP1"
#define JIT_SPEED_HEAD  12
#define JIT_SPEED_FN    24
#define JIT_SPEED_FNS   (1u << 20)

/* A function of the profile, found by `key`; p: its bytes. */
typedef struct JSJitSpeedFn { uint32_t key, code, len, heat, size, flags; const uint8_t *p; } JSJitSpeedFn;
typedef struct JSJitSpeed {
    uint8_t *file;
    uint32_t mask, n;
    JSJitSpeedFn *tab;              /* open addressing; p is NULL where there is nothing */
} JSJitSpeed;

static inline uint32_t sp_mix(uint32_t h, uint32_t v)
{
    h = (h ^ v) * 0x9e3779b1u;
    return h ^ h >> 15;
}
static inline uint32_t sp_u32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void sp_put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static uint32_t sp_key(const JSFunctionBytecode *b)
{
    return sp_mix(sp_mix(sp_mix((uint32_t)b->regvm_len, (uint32_t)b->line_num), (uint32_t)b->col_num), (uint32_t)b->arg_count << 16 | b->var_count);
}

/* The instructions without their operands: atoms and constants have other numbers in another run. */
static uint32_t sp_code(const JSJit *J, const JSFunctionBytecode *b)
{
    uint32_t pc = 0, len = (uint32_t)b->regvm_len, h = len;

    while (pc < len && J->lay.opsize[b->regvm_code[pc]] != 0) {
        h = (h ^ b->regvm_code[pc]) * 16777619u;
        pc += J->lay.opsize[b->regvm_code[pc]];
    }
    return h;
}

static const JSJitSpeedFn *sp_find(const JSJit *J, const JSFunctionBytecode *b)
{
    const JSJitSpeed *S = J->speed;
    uint32_t key, i, code = 0;
    int hashed = 0;

    if (S == NULL || b->regvm_code == NULL)
        return NULL;
    key = sp_key(b);
    for (i = key & S->mask; S->tab[i].p != NULL; i = (i + 1) & S->mask) {
        if (S->tab[i].key != key || S->tab[i].len != (uint32_t)b->regvm_len)
            continue;
        if (!hashed) {
            code = sp_code(J, b);
            hashed = 1;
        }
        if (S->tab[i].code == code)
            return &S->tab[i];
    }
    return NULL;
}

/* Does the feedback at such an instruction only mean something together with a shape or a function, which the watching has to find? */
static int sp_needs_more(int op)
{
    switch (op) {
    case ROP_get_field: case ROP_get_field_own: case ROP_get_field2: case ROP_get_field2_own: case ROP_get_this_field: case ROP_get_this_field2:
    case ROP_get_local_field: case ROP_get_local_field_0: case ROP_get_local_field_1: case ROP_get_local_field_2: case ROP_get_local_field_3:
    case ROP_get_arg_field: case ROP_get_field_chain: case ROP_get_field_chain_own:
    case ROP_put_field: case ROP_put_field_xfer: case ROP_put_field_cn: case ROP_put_field2: case ROP_put_field3: case ROP_get_global:
    case ROP_call: case ROP_call_method: case ROP_construct: case ROP_init_ctor: case ROP_tail_call: case ROP_tail_call_method: case ROP_apply:
    case ROP_apply_arguments: case ROP_init_fields: case ROP_get_private: case ROP_put_private: case ROP_define_private: case ROP_define_field:
    case ROP_check_brand: case ROP_add_brand:
        return 1;
    }
    return 0;
}

/* How many shapes and functions its instructions are known to meet. */
static uint32_t sp_ways(const JSJitFn *jf)
{
    const JSFunctionBytecode *b = jf->b;
    uint32_t i, sum = 0, n = (uint32_t)b->regvm_pic_count;

    if (b->regvm_pic != NULL)
        for (i = 0; i < 2 * n; i++)
            sum += b->regvm_pic[i].kind != REG_PIC_EMPTY && b->regvm_pic[i].kind != REG_PIC_GLOBAL;
    for (i = 0; i < jf->naccs; i++)
        sum += jf->accs[i].n;
    for (i = 0; i < jf->ncalls; i++)
        sum += jf->calls[i].n;
    return sum;
}

/* Give a function that is about to be watched what the profile knows of it. */
static void js_jit_speed_seed(JSJit *J, JSJitFn *jf)
{
    const JSFunctionBytecode *b = jf->b;
    const JSJitSpeedFn *e = sp_find(J, b);
    uint32_t at = 0, len = (uint32_t)b->regvm_len, pc;
    const uint8_t *p, *end;

    if (e == NULL)
        return;
    for (p = e->p, end = p + e->size; p < end; at++) {
        while (*p == 0xff)
            at += 0xff, p++;
        at += *p++;
        if (at < 2 * (len + 2))
            jf->fb[at] = *p++;
        else
            jf->fb2[at - 2 * (len + 2)] = *p++;
    }
    for (pc = 0; pc < len && J->lay.opsize[b->regvm_code[pc]] != 0; pc += J->lay.opsize[b->regvm_code[pc]])
        if (sp_needs_more(b->regvm_code[pc]))
            jf->fb[pc] &= (uint8_t)~JF_RAN;
        else if (b->regvm_code[pc] == ROP_get_length && jf->fb[pc + 1] >= JJ_LEN_TA && jf->fb[pc + 1] < JJ_LEN_TA + 16)
            jf->ta_len |= (uint16_t)(1 << (jf->fb[pc + 1] - JJ_LEN_TA));
    jf->seeded = 1;
    jf->own_loop = e->flags & 1;
    jf->mixed = e->flags >> 1 & 1;
    jf->ways = e->flags >> 8;
    J->st_seed++;
}

/* The function runs for the first time, and the profile knows it: it is hot. */
static __attribute__((noinline)) uint8_t *REGVM_CC regvm_t_speed(REGVM_ARGS)
{
    JSFunctionBytecode *b = f->b;

    b->jit_tab = regvm_threaded;
    if (b->jit == NULL || b->jit->state == JIT_COLD)
        jit_heat(ctx, b, NULL);
    f->jk = regvm_k = b->jit != NULL && JIT_IS_PROF(b->jit->state) ? (const void *)regvm_prof_table : js_jit_plain_tab(b);
    __attribute__((musttail)) return REGVM_GO(ip, fr, f, ctx, regvm_k);
}
static const regvm_handler regvm_speed_table[256] = { JT64(regvm_t_speed), JT64(regvm_t_speed), JT64(regvm_t_speed), JT64(regvm_t_speed) };

/* A function got its code. */
static void js_jit_speed_fn(JSFunctionBytecode *b)
{
    const JSJit *J = b->realm != NULL ? b->realm->rt->jit : NULL;

    if (J != NULL && J->speed != NULL && J->mode == JS_JIT_FULL && sp_find(J, b) != NULL)
        b->jit_tab = regvm_speed_table;
}

static void js_jit_speed_free(JSJit *J)
{
    if (J->speed == NULL)
        return;
    js_free_rt(J->rt, J->speed->file);
    js_free_rt(J->rt, J->speed->tab);
    js_free_rt(J->rt, J->speed);
    J->speed = NULL;
}

/* All of the profile's functions are looked at before one is used, so that nothing has to be tested later. */
static int sp_read(JSJitSpeed *S, const uint8_t *p, size_t size)
{
    const uint8_t *end = p + size;
    uint32_t n, i;

    if (size < JIT_SPEED_HEAD || memcmp(p, JIT_SPEED_MAGIC, 8) != 0)
        return -1;
    n = sp_u32(p + 8);
    p += JIT_SPEED_HEAD;
    for (i = 0; i < n; i++) {
        JSJitSpeedFn e;
        const uint8_t *q;
        uint64_t at = 0;
        uint32_t k;

        if ((size_t)(end - p) < JIT_SPEED_FN)
            return -1;
        e.key = sp_u32(p);
        e.code = sp_u32(p + 4);
        e.len = sp_u32(p + 8);
        e.heat = sp_u32(p + 12);
        e.size = sp_u32(p + 16);
        e.flags = sp_u32(p + 20);
        p += JIT_SPEED_FN;
        if (e.size > (size_t)(end - p) || e.len > JJ_OPT_MAX_LEN)
            return -1;
        e.p = p;
        p += e.size;
        for (q = e.p; q < p; at++) {
            while (q < p && *q == 0xff)
                at += 0xff, q++;
            if (p - q < 2)
                return -1;
            at += *q;
            q += 2;
            if (at >= 3 * ((uint64_t)e.len + 2))
                return -1;
        }
        for (k = e.key & S->mask; S->tab[k].p != NULL; k = (k + 1) & S->mask)
            ;
        S->tab[k] = e;
    }
    return p == end ? 0 : -1;
}

int JS_SetJITProfile(JSRuntime *rt, const uint8_t *buf, size_t size)
{
    JSJit *J = rt->jit;
    JSJitSpeed *S;
    uint32_t n;

    if (J == NULL)
        return -1;
    js_jit_speed_free(J);
    if (buf == NULL)
        return 0;
    n = size >= JIT_SPEED_HEAD ? sp_u32(buf + 8) : 0;
    if (n > JIT_SPEED_FNS || n > size / JIT_SPEED_FN || (S = js_mallocz_rt(rt, sizeof(*S))) == NULL)
        return -1;
    for (S->mask = 15; S->mask < 2 * n; S->mask = 2 * S->mask + 1)
        ;
    S->n = n;
    S->file = js_malloc_rt(rt, size + 1);
    S->tab = js_mallocz_rt(rt, (S->mask + 1) * sizeof(S->tab[0]));
    J->speed = S;
    if (S->file == NULL || S->tab == NULL || (memcpy(S->file, buf, size), sp_read(S, S->file, size)) != 0) {
        js_jit_speed_free(J);
        return -1;
    }
    /* many functions are compiled in a short time */
    for (; J->njobs < JIT_JOBS; J->njobs++) {
        J->jobs[J->njobs].next = J->free;
        J->free = &J->jobs[J->njobs];
    }
    return 0;
}

/* Did an instruction meet more than one shape or function? Then one pass does not show enough. */
static int sp_mixed(const JSJitFn *jf)
{
    const JSFunctionBytecode *b = jf->b;
    uint32_t i, n = (uint32_t)b->regvm_pic_count;

    if (b->regvm_pic != NULL)
        for (i = 0; i < n; i++)
            if (b->regvm_pic[i].kind != REG_PIC_EMPTY && b->regvm_pic[i].kind != REG_PIC_GLOBAL && b->regvm_pic[n + i].kind != REG_PIC_EMPTY)
                return 1;
    for (i = 0; i < jf->naccs; i++)
        if (jf->accs[i].n > 1 || jf->accs[i].many)
            return 1;
    for (i = 0; i < jf->ncalls; i++)
        if (jf->calls[i].n > 1)
            return 1;
    return 0;
}

static uint32_t sp_write_fn(const JSJit *J, const JSJitFn *jf, uint8_t *out)
{
    uint32_t len = (uint32_t)jf->b->regvm_len, m = 2 * (len + 2), i, last = 0, n = JIT_SPEED_FN, flags = 0;
    const JSJitCode *co;

    for (co = jf->code; co != NULL; co = co->next)
        flags |= co->pc != 0;
    if (sp_mixed(jf))
        flags |= 2;
    flags |= (sp_ways(jf) < 0xffffff ? sp_ways(jf) : 0xffffff) << 8;

    for (i = 0; i < 3 * (len + 2); i++) {
        uint8_t v = i < m ? jf->fb[i] : jf->fb2[i - m];
        uint32_t d = i - last;

        if (v == 0)
            continue;
        for (; d >= 0xff; d -= 0xff, n++)
            if (out) out[n] = 0xff;
        if (out) {
            out[n] = (uint8_t)d;
            out[n + 1] = v;
        }
        n += 2;
        last = i + 1;
    }
    if (out) {
        sp_put32(out, sp_key(jf->b));
        sp_put32(out + 4, sp_code(J, jf->b));
        sp_put32(out + 8, len);
        sp_put32(out + 12, jf->ticks);
        sp_put32(out + 16, n - JIT_SPEED_FN);
        sp_put32(out + 20, flags);
    }
    return n;
}

static int sp_worth(const JSJitFn *jf) { return jf->watched && jf->fb != NULL && jf->fb2 != NULL && jf->state != JIT_REFUSED; }

static void js_jit_speed_keep(JSRuntime *rt, const JSJitFn *jf)
{
    JSJit *J = rt->jit;
    uint32_t n;

    if (!sp_worth(jf) || jf->b->regvm_code == NULL)
        return;
    n = sp_write_fn(J, jf, NULL);
    if (J->ngone > (1u << 28) || !jit_room(rt, &J->gone, 1, &J->cgone, J->ngone + n))
        return;
    sp_write_fn(J, jf, J->gone + J->ngone);
    J->ngone += n;
    J->ngonefn++;
}

uint8_t *JS_WriteJITProfile(JSRuntime *rt, size_t *psize)
{
    JSJit *J = rt->jit;
    struct list_head *el;
    uint32_t n = 0, pass;
    size_t size = JIT_SPEED_HEAD;
    uint8_t *out = NULL;

    *psize = 0;
    if (J == NULL)
        return NULL;
    for (pass = 0; pass < 2; pass++) {
        size = JIT_SPEED_HEAD;
        list_for_each(el, &J->fns) {
            const JSJitFn *jf = list_entry(el, JSJitFn, link);

            if (!sp_worth(jf))
                continue;
            size += sp_write_fn(J, jf, pass ? out + size : NULL);
            n += pass == 0;
        }
        size += J->ngone;
        if (pass == 0 && (out = js_malloc_rt(rt, size)) == NULL)
            return NULL;
    }
    memcpy(out, JIT_SPEED_MAGIC, 8);
    sp_put32(out + 8, n + J->ngonefn);
    if (J->ngone != 0)
        memcpy(out + size - J->ngone, J->gone, J->ngone);
    *psize = size;
    return out;
}

/* For tools: the files the environment names. */
static void js_jit_speed_open(JSRuntime *rt)
{
    const char *name = getenv("QJS_JIT_PROFILE");
    uint8_t *buf;
    long size;
    FILE *f;

    rt->jit->record = getenv("QJS_JIT_RECORD");
    if (name == NULL || (f = fopen(name, "rb")) == NULL)
        return;
    if (fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0 && (buf = malloc((size_t)size)) != NULL) {
        if (fread(buf, 1, (size_t)size, f) != (size_t)size || JS_SetJITProfile(rt, buf, (size_t)size) != 0)
            fprintf(stderr, "jit: %s is no profile\n", name);
        free(buf);
    }
    fclose(f);
}

static void js_jit_speed_close(JSRuntime *rt)
{
    size_t size;
    uint8_t *buf;
    FILE *f;

    if (rt->jit->record == NULL)
        return;
    buf = JS_WriteJITProfile(rt, &size);
    if (buf != NULL && (f = fopen(rt->jit->record, "wb")) != NULL) {
        if (fwrite(buf, 1, size, f) != size)
            fprintf(stderr, "jit: cannot write %s\n", rt->jit->record);
        fclose(f);
    }
    js_free_rt(rt, buf);
    js_free_rt(rt, rt->jit->gone);
    rt->jit->gone = NULL;
    rt->jit->ngone = rt->jit->cgone = rt->jit->ngonefn = 0;
    rt->jit->record = NULL;
}
