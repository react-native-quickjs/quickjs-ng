/*
 * Baseline code: a function's handlers one after the other, with their operands filled in.
 *
 * The templates are the machine code of the interpreter's own handlers (jit/tplgen.c), so there is no second implementation of any
 * instruction. What goes away is reading opcode and operands, the indirect jump, and its mispredictions. The frame is the
 * interpreter's and so is every register the handlers pass on, `ip` included: any handler can go on in this code, and this code in any
 * handler, at every instruction.
 *
 * A build without the generated header has no baseline; the interpreter takes its place.
 */
#include "jit/tpl.h"
static uint8_t *REGVM_CC regvm_t_image(REGVM_ARGS);     /* it may be among the templates */
#if !QJS_JIT_TPL && !QJS_JIT_AHEAD && defined(__has_include)
#if __has_include("quickjs-jit-tpl.h")
#include "quickjs-jit-tpl.h"
#endif
#endif
#if QJS_JIT_AHEAD
#undef QJS_JIT_HAVE_TPL
#endif
#ifndef QJS_JIT_HAVE_TPL
#define QJS_JIT_HAVE_TPL 0
#endif

#define JIT_BASE_MAX_LEN  65536             /* bytes of bytecode */
#define JIT_BASE_NONE     0xffffffffu

struct JSJitBase {
    int32_t left;                   /* bytes of instructions its calls may still begin before it counts as hot: see regvm_t_to_base */
    uint8_t *code;
    uint32_t len;
    uint8_t *ops;           /* the opcode each template was made for: handlers replace opcodes in place */
    uint32_t map[];         /* by bytecode address */
};

struct JSJitTpls {
    const uint8_t *consts;          /* near the code */
    const JitTpl **hash;            /* by handler */
    uint32_t mask;
};

/* Polls count calls and turns of loops, not work: one may never fall on a long function without loops, however much of the time it takes. */
static __attribute__((noinline, cold)) void jit_base_hot(JSContext *ctx, JSFunctionBytecode *b)
{
    b->jit->base->left = JIT_BASE_WORK;
    if (b->jit_opt == NULL && b->aot_fn == NULL)
        js_jit_credit(ctx, b);
}

static uint8_t *REGVM_CC regvm_t_to_base(REGVM_ARGS)
{
    struct JSJitBase *base = f->b->jit->base;
    size_t pc = (size_t)(ip - f->b->regvm_code);

    if (pc == 0 && unlikely((base->left -= f->b->regvm_len) < 0)) {
        jit_base_hot(ctx, f->b);
        base = f->b->jit->base;
        if (base == NULL)
            __attribute__((musttail)) return regvm_threaded[*ip](REGVM_PASS);
    }

    /* another handler was put here since: it runs, and the code goes on behind it. A frame that only has to return is at an instruction
       outside its function (jit_return_code). */
    if (unlikely(pc >= (size_t)f->b->regvm_len || base->ops[pc] != *ip || base->map[pc] == JIT_BASE_NONE))
        __attribute__((musttail)) return regvm_threaded[*ip](REGVM_PASS);
    __attribute__((musttail)) return ((regvm_handler)(void *)(base->code + base->map[pc]))(REGVM_PASS);
}

#if QJS_JIT_HAVE_TPL

static uint32_t tpl_slot(const struct JSJitTpls *t, const void *h)
{
    uint32_t i = (uint32_t)(((uintptr_t)h >> 4) * 0x9e3779b1u) & t->mask;

    while (t->hash[i] != NULL && t->hash[i]->handler != h)
        i = (i + 1) & t->mask;
    return i;
}

static void js_jit_tpls_init(JSJit *J)
{
    struct JSJitTpls *t;
    uint32_t i, n = (uint32_t)countof(jit_tpls), size = 64;
    uint8_t *c;

    while (size < n * 2)
        size *= 2;
    t = js_mallocz_rt(J->rt, sizeof(*t));
    if (t == NULL)
        return;
    t->mask = size - 1;
    t->hash = js_mallocz_rt(J->rt, size * sizeof(t->hash[0]));
    c = js_jit_mem_alloc(J->mem, JIT_TPL_NCONSTS + 32, 0);
    if (t->hash == NULL || c == NULL || js_jit_mem_begin(J->mem, c, JIT_TPL_NCONSTS + 32) != 0) {
        js_free_rt(J->rt, t->hash);
        js_free_rt(J->rt, t);
        return;
    }
    memcpy((void *)(((uintptr_t)c + 15) & ~(uintptr_t)15), jit_tpl_consts, JIT_TPL_NCONSTS);
    js_jit_mem_end(J->mem);
    t->consts = (const uint8_t *)(((uintptr_t)c + 15) & ~(uintptr_t)15);
    for (i = 0; i < n; i++)
        t->hash[tpl_slot(t, jit_tpls[i].handler)] = &jit_tpls[i];
    J->tpls = t;
}

/* The handler an instruction ends up in: some only choose another one by an operand. A handler for fields the object itself has relies on the
   opcode being written back when its cache comes to hold anything else, which code that was made from it would not see: the general one is used. */
static regvm_handler tpl_handler(const uint8_t *ip)
{
    regvm_handler h = regvm_threaded[regvm_rop_canonical(*ip)], s = NULL;

    if (h == regvm_t_binary_imm)
        s = regvm_binary_imm_sub[ip[3]];
    else if (h == regvm_t_binary_imm_s)
        s = regvm_binary_imm_s_sub[ip[2]];
    else if (h == regvm_t_imm_imm)
        s = regvm_imm_imm_sub[ip[5]];
    else if (h == regvm_t_reg_imm)
        s = regvm_reg_imm_sub[ip[7]];
    else if (h == regvm_t_shift_bit)
        s = regvm_shift_bit_sub[ip[5]];
    else if (h == regvm_t_branch_cmp_reg_reg)
        s = regvm_cmp_reg_reg_sub[ip[1]];
    else if (h == regvm_t_branch_cmp_reg_reg_s)
        s = regvm_cmp_reg_reg_s_sub[ip[1]];
    else if (h == regvm_t_branch_cmp_imm)
        s = regvm_cmp_imm_sub[ip[1]];
    else if (h == regvm_t_branch_cmp_imm_s)
        s = regvm_cmp_imm_s_sub[ip[1]];
    return s ? s : h;
}

/* Fill in one place. `to` is an address, or an operand's value. 0: out of reach. */
static int tpl_fill(JSJit *J, uint8_t *p, int how, uint64_t to)
{
#if defined(__x86_64__)
    int64_t d = (int64_t)(to - (uint64_t)(uintptr_t)(p + 4));
    uint32_t w = (uint32_t)to;

    if (how == TR_JUMP32)
        return js_jit_link_call(J->mem, p, (const void *)(uintptr_t)to) == 0;
    if (how == TR_REL32) {
        if (d != (int32_t)d)
            return 0;
        w = (uint32_t)d;
    }
    memcpy(p, &w, 4);
    return 1;
#else
    uint32_t w, lo = (uint32_t)to & 0xfff;
    int64_t pg = (int64_t)((to >> 12) - ((uint64_t)(uintptr_t)p >> 12));

    memcpy(&w, p, 4);
    switch (how) {
    case TR_JUMP26: return js_jit_link_jump(J->mem, p, (const void *)(uintptr_t)to) == 0;
    case TR_CALL26: return js_jit_link_call(J->mem, p, (const void *)(uintptr_t)to) == 0;
    case TR_PAGE21:
        if (pg < -(1 << 20) || pg >= (1 << 20))
            return 0;
        w = (w & 0x9f00001fu) | ((uint32_t)pg & 3) << 29 | ((uint32_t)(pg >> 2) & 0x7ffff) << 5;
        break;
    case TR_LO12: w = (w & ~(0xfffu << 10)) | lo << 10; break;
    case TR_LO12_2: w = (w & ~(0xfffu << 10)) | (lo >> 1) << 10; break;
    case TR_LO12_4: w = (w & ~(0xfffu << 10)) | (lo >> 2) << 10; break;
    case TR_LO12_8: w = (w & ~(0xfffu << 10)) | (lo >> 3) << 10; break;
    case TR_LO12_16: w = (w & ~(0xfffu << 10)) | (lo >> 4) << 10; break;
    case TR_GOT12: w = 0x91000000u | lo << 10 | (w & 0x3ff); break;
    case TR_G0: w = (w & ~(0xffffu << 5)) | ((uint32_t)to & 0xffff) << 5; break;
    case TR_G1: w = (w & ~(0xffffu << 5)) | ((uint32_t)to >> 16 & 0xffff) << 5; break;
    default: return 0;
    }
    memcpy(p, &w, 4);
    return 1;
#endif
}

#if defined(__x86_64__)
#define TPL_JUMP_LEN 5
#else
#define TPL_JUMP_LEN 4
#endif

static int tpl_jump(JSJit *J, uint8_t *p, const void *to)
{
#if defined(__x86_64__)
    *p++ = 0xe9;
#endif
    return js_jit_link_jump(J->mem, p, to) == 0;
}

static int tpl_put(JSJit *J, struct JSJitBase *base, const JitTpl *t, const uint8_t *code, uint32_t pc, uint32_t next, int32_t target)
{
    uint8_t *p = base->code + base->map[pc];
    const uint8_t *ip = code + pc;
    uint32_t i;

    memcpy(p, jit_tpl_code + t->code, t->len);
    for (i = 0; i < t->nrel; i++) {
        const JitTplRel *r = &jit_tpl_rels[t->rel + i];
        uint64_t to;

        switch (TPL_KIND(r)) {
        case TK_NEXT:
            if (base->map[next] == JIT_BASE_NONE)
                return 0;
            to = (uintptr_t)(base->code + base->map[next]);
            break;
        case TK_TARGET:
            if (target < 0 || base->map[target] == JIT_BASE_NONE)
                return 0;
            to = (uintptr_t)(base->code + base->map[target]);
            break;
        case TK_SYM: to = (uint64_t)(uintptr_t)jit_tpl_syms[r->sym] + (uint64_t)(int64_t)r->add; break;
        case TK_CONST: to = (uintptr_t)(J->tpls->consts + r->sym); break;
        case TK_U8: to = ip[r->add]; break;
        case TK_S8: to = (uint32_t)(int32_t)(int8_t)ip[r->add]; break;
        case TK_U16: to = get_u16(ip + r->add); break;
        case TK_S32: to = get_u32(ip + r->add); break;
        default: return 0;
        }
        if (!tpl_fill(J, p + r->at, TPL_HOW(r), to))
            return 0;
    }
    return 1;
}

static void js_jit_base_make(JSJit *J, JSFunctionBytecode *b)
{
    JSRuntime *rt = J->rt;
    const JJLayout *lay = &J->lay;
    const uint8_t *code = b->regvm_code;
    struct JSJitBase *base;
    uint32_t pc, len = (uint32_t)b->regvm_len, size = 0;
    int falls = 0, ok = 1;

    if (J->tpls == NULL || code == NULL || b->aot_fn != NULL || len == 0 || len > JIT_BASE_MAX_LEN || !b->regvm_all_threaded)
        return;
    base = js_malloc_rt(rt, sizeof(*base) + ((size_t)len + 1) * sizeof(base->map[0]) + len + 1);
    if (base == NULL)
        return;
    base->ops = (uint8_t *)&base->map[len + 1];
    memcpy(base->ops, code, len);
    base->ops[len] = 0;
    memset(base->map, 0xff, ((size_t)len + 1) * sizeof(base->map[0]));
    for (pc = 0; pc < len; pc += lay->opsize[code[pc]]) {
        const JitTpl *t = J->tpls->hash[tpl_slot(J->tpls, (const void *)tpl_handler(code + pc))];

        if (lay->opsize[code[pc]] == 0) {
            js_free_rt(rt, base);
            return;
        }
        base->map[pc] = size;
        size += t != NULL ? t->len : TPL_JUMP_LEN;
        falls = t != NULL && t->falls;
    }
    base->len = size;
    base->code = pc == len && !falls ? js_jit_mem_alloc(J->mem, size, 0) : NULL;
    if (base->code == NULL || js_jit_mem_begin(J->mem, base->code, size) != 0) {
        if (base->code != NULL)
            js_jit_mem_free(J->mem, base->code, size);
        js_free_rt(rt, base);
        return;
    }
    for (pc = 0; pc < len && ok; pc += lay->opsize[code[pc]]) {
        regvm_handler h = tpl_handler(code + pc);
        const JitTpl *t = J->tpls->hash[tpl_slot(J->tpls, (const void *)h)];
        int ti = rt->regvm_rop_info[code[pc]].tidx;
        int32_t target = -1;

        if (t == NULL) {
            ok = tpl_jump(J, base->code + base->map[pc], (const void *)h);
            continue;
        }
        if (ti >= 0) {
            JIns s;

            if (jj_decode(lay, code, len, pc, &s) == 0 && ti < s.nv)
                target = s.v[ti];
        }
        ok = tpl_put(J, base, t, code, pc, pc + lay->opsize[code[pc]], (uint32_t)target < len ? target : -1);
    }
    js_jit_mem_end(J->mem);
    if (!ok) {
        js_jit_mem_free(J->mem, base->code, size);
        js_free_rt(rt, base);
        return;
    }
    base->left = JIT_BASE_WORK;
    b->jit->base = base;
    J->st_base++;
    js_jit_perf_note(J, base->code, size, "base", b, 0);
    js_jit_set_tab(rt, b);
}

static void js_jit_tpls_free(JSJit *J)
{
    if (J->tpls != NULL) {
        js_free_rt(J->rt, J->tpls->hash);
        js_free_rt(J->rt, J->tpls);
        J->tpls = NULL;
    }
}

#else /* no templates */

static void js_jit_tpls_init(JSJit *J) { (void)J; }
static void js_jit_tpls_free(JSJit *J) { (void)J; }
static void js_jit_base_make(JSJit *J, JSFunctionBytecode *b) { (void)J; (void)b; }

#endif

/* With the function: nothing runs in it any more. */
static void js_jit_base_free(JSJit *J, struct JSJitBase *base)
{
    js_jit_mem_free(J->mem, base->code, base->len);
    js_free_rt(J->rt, base);
}
