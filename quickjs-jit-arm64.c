/*
 * JIT for the register VM: the assembler for arm64 (base instruction set).
 */
#include "quickjs-jit.h"

#if QJS_JIT && JJ_ARM64
#include "quickjs-jit-asm.h"

#define ZR 31
enum { FIX_B26, FIX_B19, FIX_PAD /* 18 bits, forwards: the operand of a movz */ };

static void w4(JAsm *A, uint32_t w) { ja_bytes(A, &w, 4); }

void ja_nops(JAsm *A, uint32_t bytes)
{
    for (; bytes != 0 && !A->failed; bytes -= bytes < 4 ? bytes : 4)
        w4(A, 0xd503201fu);
}
void ja_align(JAsm *A, uint32_t to)
{
    while (A->len % to != 0 && !A->failed)
        ja_nops(A, 4);
}

int ja_fixup(JAsm *A)
{
    uint32_t i;

    for (i = 0; i < A->fix.n; i++) {
        JAFix *f = &A->fix.v[i];
        uint32_t t = A->pos.v[f->label], w;
        int32_t d;

        if (t == JN_NONE)
            return 0;
        d = (int32_t)(t - f->at) / 4;
        memcpy(&w, A->buf + f->at, 4);
        if (f->kind == FIX_PAD) {
            if (d < 0 || d >= 1 << 18)
                return 0;
            w |= ((uint32_t)d & 0xffff) << 5 | (uint32_t)d >> 16 << 21;
        } else if (f->kind == FIX_B26) {
            w |= (uint32_t)d & 0x3ffffffu;
        } else {
            if (d < -(1 << 18) || d >= 1 << 18)
                return 0;
            w |= ((uint32_t)d & 0x7ffffu) << 5;
        }
        memcpy(A->buf + f->at, &w, 4);
    }
    return 1;
}

/* Register 31 is the stack pointer in additions with an immediate and the zero register elsewhere. */
void ja_mov(JAsm *A, int d, int s)
{
    if (d == s)
        return;
    if (d == JR_SP || s == JR_SP)
        w4(A, 0x91000000u | (uint32_t)s << 5 | (uint32_t)d);
    else
        w4(A, 0xaa0003e0u | (uint32_t)s << 16 | (uint32_t)d);
}

void ja_mov32(JAsm *A, int d, int s) { w4(A, 0x2a0003e0u | (uint32_t)s << 16 | (uint32_t)d); }

void ja_movi(JAsm *A, int d, uint64_t v)
{
    int i, first = 1, ones = 0, zeros = 0;

    for (i = 0; i < 4; i++) {
        ones += (v >> 16 * i & 0xffff) == 0xffff;
        zeros += (v >> 16 * i & 0xffff) == 0;
    }
    for (i = 0; i < 4; i++) {
        uint32_t h = (uint32_t)(v >> 16 * i & 0xffff);

        if (h == (ones > zeros ? 0xffffu : 0u))
            continue;
        if (first)
            w4(A, (ones > zeros ? 0x92800000u | (~h & 0xffff) << 5 : 0xd2800000u | h << 5) | (uint32_t)i << 21 | (uint32_t)d);
        else
            w4(A, 0xf2800000u | h << 5 | (uint32_t)i << 21 | (uint32_t)d);
        first = 0;
    }
    if (first)
        w4(A, (ones > zeros ? 0x92800000u : 0xd2800000u) | (uint32_t)d);
}

/* adrp d, entry; ldr d, [d, entry's page offset]; both are relocations */
void ja_ldlink(JAsm *A, int d, uint32_t slot)
{
    JReloc r;

    r.pos = A->len;
    r.helper = slot;
    if (!jj_push(A->a, &A->lrel, r))
        A->failed = 1;
    w4(A, 0x90000000u | (uint32_t)d);
    w4(A, 0xf9400000u | (uint32_t)d << 5 | (uint32_t)d);
}

uint32_t ja_movi_patch(JAsm *A, int d)
{
    uint64_t v = 0;
    uint32_t at;

    w4(A, 0x58000040u | (uint32_t)d);       /* ldr d, [pc + 8] */
    w4(A, 0x14000003u);                     /* b over the constant */
    at = A->len;
    ja_bytes(A, &v, 8);
    return at;
}

/* size field, opc field of the load, log2 of the size */
static const struct { uint8_t size, opc, log; } sz_enc[] = {
    [JSZ_8] = { 0, 1, 0 }, [JSZ_8S] = { 0, 3, 0 }, [JSZ_16] = { 1, 1, 1 }, [JSZ_16S] = { 1, 3, 1 }, [JSZ_32] = { 2, 1, 2 }, [JSZ_64] = { 3, 1, 3 },
};

/* One load or store; `v`: a floating-point register. Offsets out of reach go through S2. */
static void ldst(JAsm *A, uint32_t size, uint32_t opc, int log, int v, int t, int base, int32_t off)
{
    uint32_t top = size << 30 | 0x38000000u | (uint32_t)v << 26 | opc << 22 | (uint32_t)base << 5 | (uint32_t)t;

    if (off >= 0 && (off & ((1 << log) - 1)) == 0 && off >> log < 4096) {
        w4(A, top | 0x01000000u | (uint32_t)(off >> log) << 10);
    } else if (off >= -256 && off < 256) {
        w4(A, top | ((uint32_t)off & 0x1ff) << 12);
    } else {
        ja_movi(A, JR_S2, (uint64_t)(int64_t)off);
        w4(A, top | 0x00200800u | (uint32_t)JR_S2 << 16 | 3u << 13);
    }
}

static void ldstx(JAsm *A, uint32_t size, uint32_t opc, int v, int t, int base, int idx)
{
    /* the index is a 32-bit value: extended without a sign and scaled */
    w4(A, size << 30 | 0x38200800u | (uint32_t)v << 26 | opc << 22 | (uint32_t)idx << 16 | 2u << 13 | (size != 0 ? 1u << 12 : 0) |
          (uint32_t)base << 5 | (uint32_t)t);
}

void ja_ld(JAsm *A, int sz, int d, int base, int32_t off) { ldst(A, sz_enc[sz].size, sz_enc[sz].opc, sz_enc[sz].log, 0, d, base, off); }
void ja_st(JAsm *A, int sz, int s, int base, int32_t off) { ldst(A, sz_enc[sz].size, 0, sz_enc[sz].log, 0, s, base, off); }
void ja_ldx(JAsm *A, int sz, int d, int base, int idx) { ldstx(A, sz_enc[sz].size, sz_enc[sz].opc, 0, d, base, idx); }
void ja_stx(JAsm *A, int sz, int s, int base, int idx) { ldstx(A, sz_enc[sz].size, 0, 0, s, base, idx); }

void ja_op(JAsm *A, int op, int w, int d, int a, int b)
{
    static const uint32_t code[] = {
        [JA_ADD] = 0x0b000000u, [JA_SUB] = 0x4b000000u, [JA_AND] = 0x0a000000u, [JA_OR] = 0x2a000000u, [JA_XOR] = 0x4a000000u,
        [JA_SHL] = 0x1ac02000u, [JA_SHR] = 0x1ac02400u, [JA_SAR] = 0x1ac02800u, [JA_MUL] = 0x1b007c00u,
    };

    w4(A, code[op] | (w ? 0x80000000u : 0) | (uint32_t)b << 16 | (uint32_t)a << 5 | (uint32_t)d);
}

/* A mask as the immediate of a logical instruction: a run of ones, turned round, repeated over the register. */
static int logic_imm(uint64_t v, int w, uint32_t *enc)
{
    uint32_t size = 64, rot, ones, nimms;
    uint64_t m, f;

    if (!w)
        v = (uint32_t)v | v << 32;
    if (v == 0 || ~v == 0)
        return 0;
    do {
        size /= 2;
        m = ((uint64_t)1 << size) - 1;
        if ((v & m) != (v >> size & m)) {
            size *= 2;
            break;
        }
    } while (size > 2);
    m = ~(uint64_t)0 >> (64 - size);
    v &= m;
#define ONE_RUN(x) ((x) != 0 && ((((x) - 1) | (x)) + 1 & (((x) - 1) | (x))) == 0)
    if (ONE_RUN(v)) {
        rot = (uint32_t)__builtin_ctzll(v);
        ones = (uint32_t)__builtin_popcountll(v);
    } else {
        /* the run goes over the end */
        f = v | ~m;
        if (!ONE_RUN(~f))
            return 0;
        rot = 64 - (uint32_t)__builtin_clzll(~f);
        ones = (uint32_t)__builtin_popcountll(v);
    }
#undef ONE_RUN
    nimms = ~(size - 1) << 1 | (ones - 1);
    *enc = ((nimms >> 6 & 1) ^ 1) << 22 | ((size - rot) & (size - 1)) << 16 | (nimms & 0x3f) << 10;
    return 1;
}

/* Can `v` be the 12-bit immediate of an addition, perhaps shifted? */
static int imm12(uint32_t v, uint32_t *enc)
{
    if (v < 4096) {
        *enc = v << 10;
        return 1;
    }
    if ((v & 0xfff) == 0 && v >> 12 < 4096) {
        *enc = 1u << 22 | (v >> 12) << 10;
        return 1;
    }
    return 0;
}

static void addsub_imm(JAsm *A, int sub, int flags, int w, int d, int a, int32_t v)
{
    uint32_t enc, base;

    if (v < 0 && v != INT32_MIN) {
        sub ^= 1;
        v = -v;
    }
    base = (w ? 0x80000000u : 0) | (sub ? 0x40000000u : 0) | (flags ? 0x20000000u : 0);
    if (v >= 0 && imm12((uint32_t)v, &enc)) {
        w4(A, base | 0x11000000u | enc | (uint32_t)a << 5 | (uint32_t)d);
        return;
    }
    ja_movi(A, JR_S2, w ? (uint64_t)(int64_t)v : (uint32_t)v);
    if (a == JR_SP || (d == JR_SP && !flags))
        w4(A, base | 0x0b206000u | (uint32_t)JR_S2 << 16 | (uint32_t)a << 5 | (uint32_t)d);     /* extended form knows sp */
    else
        w4(A, base | 0x0b000000u | (uint32_t)JR_S2 << 16 | (uint32_t)a << 5 | (uint32_t)d);
}

void ja_opi(JAsm *A, int op, int w, int d, int a, int32_t v)
{
    uint32_t sf = w ? 0x80400000u : 0;      /* with the N bit of the bit field instructions */
    uint32_t n = w ? 64 : 32, s = (uint32_t)v & (n - 1);

    switch (op) {
    case JA_ADD: addsub_imm(A, 0, 0, w, d, a, v); break;
    case JA_SUB: addsub_imm(A, 1, 0, w, d, a, v); break;
    case JA_SHL:
        w4(A, 0x53000000u | sf | ((n - s) & (n - 1)) << 16 | (n - 1 - s) << 10 | (uint32_t)a << 5 | (uint32_t)d);
        break;
    case JA_SHR: w4(A, 0x53000000u | sf | s << 16 | (n - 1) << 10 | (uint32_t)a << 5 | (uint32_t)d); break;
    case JA_ROR: w4(A, 0x13800000u | (w ? 0x80400000u : 0) | (uint32_t)a << 16 | s << 10 | (uint32_t)a << 5 | (uint32_t)d); break;    /* extr */
    case JA_SAR: w4(A, 0x13000000u | sf | s << 16 | (n - 1) << 10 | (uint32_t)a << 5 | (uint32_t)d); break;
    case JA_AND: case JA_OR: case JA_XOR: {
        uint32_t enc;

        if (logic_imm(w ? (uint64_t)(int64_t)v : (uint32_t)v, w, &enc)) {
            w4(A, (op == JA_AND ? 0x12000000u : op == JA_OR ? 0x32000000u : 0x52000000u) | (w ? 0x80000000u : 0) | enc | (uint32_t)a << 5 |
                  (uint32_t)d);
            break;
        }
        if (op == JA_XOR && v == -1) {
            w4(A, (w ? 0xaa2003e0u : 0x2a2003e0u) | (uint32_t)a << 16 | (uint32_t)d);      /* mvn */
            break;
        }
    }
        /* fall through */
    default:
        ja_movi(A, JR_S2, w ? (uint64_t)(int64_t)v : (uint32_t)v);
        ja_op(A, op, w, d, a, JR_S2);
        break;
    }
}

void ja_neg(JAsm *A, int d, int a) { ja_op(A, JA_SUB, 0, d, ZR, a); }

void ja_ovf(JAsm *A, int op, int d, int a, int b, uint32_t label)
{
    if (op == JA_MUL) {
        /* the 64-bit product must equal its low half, sign-extended */
        w4(A, 0x9b207c00u | (uint32_t)b << 16 | (uint32_t)a << 5 | (uint32_t)JR_S2);        /* smull */
        w4(A, 0xeb20c000u | (uint32_t)JR_S2 << 16 | (uint32_t)JR_S2 << 5 | ZR);             /* cmp x15, w15, sxtw */
        ja_mov32(A, d, JR_S2);
        ja_jcc(A, JCC_NE, label);
        return;
    }
    w4(A, (op == JA_SUB ? 0x6b000000u : 0x2b000000u) | (uint32_t)b << 16 | (uint32_t)a << 5 | (uint32_t)d);
    ja_jcc(A, JCC_O, label);
}

void ja_ovfi(JAsm *A, int op, int d, int a, int32_t v, uint32_t label)
{
    if (op == JA_MUL || v == INT32_MIN) {
        ja_movi(A, JR_S2, (uint32_t)v);
        ja_ovf(A, op, d, a, JR_S2, label);
        return;
    }
    addsub_imm(A, op == JA_SUB, 1, 0, d, a, v);
    ja_jcc(A, JCC_O, label);
}

void ja_cmp(JAsm *A, int w, int a, int b)
{
    if (a == JR_SP)
        w4(A, 0xeb20601fu | (uint32_t)b << 16 | (uint32_t)a << 5);      /* cmp sp, x, uxtx */
    else
        w4(A, (w ? 0xeb000000u : 0x6b000000u) | (uint32_t)b << 16 | (uint32_t)a << 5 | ZR);
}

void ja_cmpi(JAsm *A, int w, int a, int32_t v)
{
    uint32_t enc;

    if (v >= 0 && imm12((uint32_t)v, &enc)) {
        w4(A, (w ? 0xf1000000u : 0x71000000u) | enc | (uint32_t)a << 5 | ZR);
    } else if (v < 0 && v != INT32_MIN && imm12((uint32_t)-v, &enc)) {
        w4(A, (w ? 0xb1000000u : 0x31000000u) | enc | (uint32_t)a << 5 | ZR);
    } else {
        ja_movi(A, JR_S2, w ? (uint64_t)(int64_t)v : (uint32_t)v);
        ja_cmp(A, w, a, JR_S2);
    }
}

void ja_ldt(JAsm *A, int d, int base, int idx, int32_t off, int tag, uint32_t bad)
{
    if (idx < 0)
        ja_ld(A, JSZ_64, JR_S1, base, off);
    else
        ja_ldx(A, JSZ_64, JR_S1, base, idx);
    ja_opi(A, JA_SHR, 1, JR_S0, JR_S1, 48);
    ja_cmpi(A, 0, JR_S0, tag);
    ja_jcc(A, JCC_NE, bad);
    if (tag == 0)
        ja_mov(A, d, JR_S1);
    else
        ja_mov32(A, d, JR_S1);
}

void ja_fldt(JAsm *A, int d, int base, int idx, int32_t off, uint32_t bad, uint32_t odd)
{
    if (idx < 0)
        ja_ld(A, JSZ_64, JR_S1, base, off);
    else
        ja_ldx(A, JSZ_64, JR_S1, base, idx);
    ja_opi(A, JA_SHR, 1, JR_S0, JR_S1, 48);
    ja_cmpi(A, 0, JR_S0, 0xf);
    ja_jcc(A, JCC_B, bad);
    ja_g2f(A, d, JR_S1);
    ja_fjcc(A, JCC_NE, d, d, odd);
}

void ja_cmpm32(JAsm *A, int a, int base, int32_t off)
{
    ja_ld(A, JSZ_32, JR_S3, base, off);
    ja_cmp(A, 0, a, JR_S3);
}

void ja_cmpm64(JAsm *A, int a, int base, int32_t off)
{
    ja_ld(A, JSZ_64, JR_S3, base, off);
    ja_cmp(A, 1, a, JR_S3);
}

void ja_cmpmi16(JAsm *A, int base, int32_t off, int32_t v)
{
    ja_ld(A, JSZ_16, JR_S3, base, off);
    w4(A, 0x13003c00u | (uint32_t)JR_S3 << 5 | (uint32_t)JR_S3);        /* sxth */
    ja_cmpi(A, 0, JR_S3, v);
}

void ja_cmpmi32(JAsm *A, int base, int32_t off, int32_t v)
{
    ja_ld(A, JSZ_32, JR_S3, base, off);
    ja_cmpi(A, 0, JR_S3, v);
}

void ja_tsti(JAsm *A, int a, uint32_t mask)
{
    uint32_t enc;

    if (logic_imm(mask, 0, &enc)) {
        w4(A, 0x72000000u | enc | (uint32_t)a << 5 | ZR);
        return;
    }
    ja_movi(A, JR_S2, mask);
    w4(A, 0x6a000000u | (uint32_t)JR_S2 << 16 | (uint32_t)a << 5 | ZR);         /* tst */
}

void ja_testi(JAsm *A, int sz, int base, int32_t off, uint32_t mask)
{
    uint32_t enc;

    ja_ld(A, sz, JR_S3, base, off);
    if (logic_imm(mask, 0, &enc)) {
        w4(A, 0x72000000u | enc | (uint32_t)JR_S3 << 5 | ZR);
        return;
    }
    ja_movi(A, JR_S2, mask);
    w4(A, 0x6a000000u | (uint32_t)JR_S2 << 16 | (uint32_t)JR_S3 << 5 | ZR);     /* tst */
}

static const uint8_t arm_cc[] = { [JCC_EQ] = 0, [JCC_NE] = 1, [JCC_LT] = 11, [JCC_LE] = 13, [JCC_GT] = 12, [JCC_GE] = 10, [JCC_B] = 3,
                                  [JCC_BE] = 9, [JCC_A] = 8, [JCC_AE] = 2, [JCC_O] = 6, [JCC_NO] = 7, [JCC_S] = 4 };
/* after a compare of doubles: "less" is false for NaN, the negated ones are true */
static const uint8_t arm_fcc[] = { [JCC_EQ] = 0, [JCC_NE] = 1, [JCC_LT] = 4, [JCC_LE] = 9, [JCC_GT] = 12, [JCC_GE] = 10,
                                   [JCC_NLT] = 5, [JCC_NLE] = 8, [JCC_NGT] = 13, [JCC_NGE] = 11 };

static void bcc(JAsm *A, int cond, uint32_t label)
{
#if QJS_WASM
    if (A->wide) {
        w4(A, 0x54000040u | (uint32_t)(cond ^ 1));      /* over the jump */
        ja_jmp(A, label);
        return;
    }
#endif
    ja_need_fix(A, A->len, label, FIX_B19);
    w4(A, 0x54000000u | (uint32_t)cond);
}

static void cset(JAsm *A, int cond, int d) { w4(A, 0x1a9f07e0u | (uint32_t)(cond ^ 1) << 12 | (uint32_t)d); }

void ja_jcc(JAsm *A, int cc, uint32_t label) { bcc(A, arm_cc[cc], label); }
void ja_setcc(JAsm *A, int cc, int d) { cset(A, arm_cc[cc], d); }

void ja_sxt(JAsm *A, int d, int a) { w4(A, 0x93407c00u | (uint32_t)a << 5 | (uint32_t)d); }
void ja_cmov(JAsm *A, int cc, int d, int s) { w4(A, 0x9a800000u | (uint32_t)d << 16 | arm_cc[cc] << 12 | (uint32_t)s << 5 | (uint32_t)d); }

void ja_lea(JAsm *A, int d, int base, int idx, int sh, int32_t off)
{
    w4(A, 0x8b000000u | (uint32_t)idx << 16 | (uint32_t)sh << 10 | (uint32_t)base << 5 | (uint32_t)d);
    if (off != 0)
        ja_opi(A, JA_ADD, 1, d, d, off);
}

void ja_addx(JAsm *A, int d, int base, int idx, int32_t off)
{
    ja_lea(A, idx, base, idx, 3, off);
    ja_ld(A, JSZ_64, idx, idx, 0);
    ja_op(A, JA_ADD, 1, d, d, idx);
}

void ja_twice1(JAsm *A, int d, int a)
{
    ja_op(A, JA_ADD, 0, d, a, a);
    ja_opi(A, JA_ADD, 0, d, d, 1);
}

int ja_mema(JAsm *A, int st, int sz, int r, int base, int idx, int sh, int32_t off)
{
    int f = sz == JM_F64, log = f ? 3 : sz_enc[sz].log;

    if (off != 0 || (sh != 0 && sh != log))
        return 0;
    w4(A, (f ? 3u : sz_enc[sz].size) << 30 | 0x38200800u | (uint32_t)f << 26 | (st ? 0u : f ? 1u : sz_enc[sz].opc) << 22 | (uint32_t)idx << 16 |
          3u << 13 | (sh != 0 ? 1u << 12 : 0) | (uint32_t)base << 5 | (uint32_t)r);
    return 1;
}

void ja_jmp(JAsm *A, uint32_t label)
{
    ja_need_fix(A, A->len, label, FIX_B26);
    w4(A, 0x14000000u);
}

/* bl, inside a function */
void ja_call_label(JAsm *A, uint32_t label)
{
    ja_need_fix(A, A->len, label, FIX_B26);
    w4(A, 0x94000000u);
}
void ja_jmp_mem(JAsm *A, int base, int32_t off) { ja_ld(A, JSZ_64, JR_S3, base, off); w4(A, 0xd61f0000u | (uint32_t)JR_S3 << 5); }
void ja_ret_link(JAsm *A) { w4(A, 0xd65f03c0u); }
void ja_call_shared(JAsm *A, uint32_t key)
{
    JReloc r;

    r.pos = A->len;
    r.helper = key;
    if (!jj_push(A->a, &A->shared, r))
        A->failed = 1;
    w4(A, 0x94000000u);
}
/* cmp a, b, lsl #shift: 64 bits */
void ja_cmp_shl(JAsm *A, int a, int b, int shift) { w4(A, 0xeb00001fu | (uint32_t)b << 16 | (uint32_t)shift << 10 | (uint32_t)a << 5); }

void ja_addm32(JAsm *A, int base, int32_t off, int32_t v)
{
    ja_ld(A, JSZ_32, JR_S3, base, off);
    addsub_imm(A, 0, 1, 0, JR_S3, JR_S3, v);
    ja_st(A, JSZ_32, JR_S3, base, off);
}

void ja_addm16(JAsm *A, int base, int32_t off, int32_t v)
{
    ja_ld(A, JSZ_16, JR_S3, base, off);
    addsub_imm(A, 0, 1, 0, JR_S3, JR_S3, v);
    ja_st(A, JSZ_16, JR_S3, base, off);
}

/* ---- doubles ---- */

/* the whole register: it may hold a vector */
void ja_fmov(JAsm *A, int d, int s) { if (d != s) w4(A, 0x4ea01c00u | (uint32_t)s << 16 | (uint32_t)s << 5 | (uint32_t)d); }

void ja_vop(JAsm *A, int op, int d, int a, int b)
{
    static const uint32_t code[] = { [VO_ADD] = 0x4ea08400u, [VO_SUB] = 0x6ea08400u, [VO_AND] = 0x4e201c00u, [VO_OR] = 0x4ea01c00u,
                                     [VO_XOR] = 0x6e201c00u, [VO_MUL] = 0x4ea09c00u, [VO_MIN] = 0x4ea06c00u, [VO_MAX] = 0x4ea06400u,
                                     [VO_FADD] = 0x4e60d400u, [VO_FSUB] = 0x4ee0d400u, [VO_FMUL] = 0x6e60dc00u, [VO_FDIV] = 0x6e60fc00u,
                                     [VO_FMIN] = 0x4ee0c400u, [VO_FMAX] = 0x4e60c400u, [VO_FSQRT] = 0x6ee1f800u, [VO_FNEG] = 0x6ee0f800u,
                                     [VO_FABS] = 0x4ee0f800u, [VO_FNEAR] = 0x4e618800u, [VO_FFLOOR] = 0x4e619800u, [VO_FCEIL] = 0x4ee18800u,
                                     [VO_FTRUNC] = 0x4ee19800u };

    if (op >= VO_FSQRT)
        w4(A, code[op] | (uint32_t)a << 5 | (uint32_t)d);
    else
        w4(A, code[op] | (uint32_t)b << 16 | (uint32_t)a << 5 | (uint32_t)d);
}

void ja_vshift(JAsm *A, int op, int d, int a, int n)
{
    if (n == 0)
        ja_fmov(A, d, a);           /* a shift to the right by nothing cannot be written */
    else
        w4(A, (op == JA_SHL ? 0x4f005400u | (uint32_t)(32 + n) << 16 : (op == JA_SHR ? 0x6f000400u : 0x4f000400u) | (uint32_t)(64 - n) << 16) |
              (uint32_t)a << 5 | (uint32_t)d);
}

void ja_vsplat(JAsm *A, int f64, int d, int s) { w4(A, (f64 ? 0x4e080400u : 0x4e040c00u) | (uint32_t)s << 5 | (uint32_t)d); }

void ja_vmem(JAsm *A, int st, int r, int base, int idx, int sh, int32_t off)
{
    if (idx < 0) {
        if (off >= -256 && off < 256) {
            w4(A, (st ? 0x3c800000u : 0x3cc00000u) | ((uint32_t)off & 0x1ff) << 12 | (uint32_t)base << 5 | (uint32_t)r);
            return;
        }
        ja_opi(A, JA_ADD, 1, JR_S3, base, off);
    } else {
        ja_lea(A, JR_S3, base, idx, sh, off);
    }
    w4(A, (st ? 0x3d800000u : 0x3dc00000u) | (uint32_t)JR_S3 << 5 | (uint32_t)r);
}

void ja_vway(JAsm *A, int st, int way, int r, int base, int idx, int sh, int32_t off)
{
    int two = way >= VK_U8X2, sat = way == VK_SATX4 || way == VK_SATX2;
    int bytes = sat || way == VK_U8X4 || way == VK_S8X4 || way == VK_U8X2 || way == VK_S8X2;
    int neg = way == VK_S8X4 || way == VK_S8X2 || way == VK_S16X4 || way == VK_S16X2;
    uint32_t v = (uint32_t)r, size;

    if (way == VK_FULL) {
        ja_vmem(A, st, r, base, idx, sh, off);
        return;
    }
    ja_lea(A, JR_S3, base, idx, sh, off);
    /* the register's part that goes to memory: 2, 4 or 8 bytes */
    size = way >= VK_I32X2 ? 0xfd000000u : bytes ? two ? 0x7d000000u : 0xbd000000u : two ? 0xbd000000u : 0xfd000000u;
    if (!st) {
        w4(A, size | 0x00400000u | (uint32_t)JR_S3 << 5 | v);
        if (way == VK_F32X2)
            w4(A, 0x0e617800u | v << 5 | v);                                    /* fcvtl */
        else if (way != VK_I32X2) {
            if (bytes)
                w4(A, (neg ? 0x0f08a400u : 0x2f08a400u) | v << 5 | v);          /* 8 to 16 bits */
            w4(A, (neg ? 0x0f10a400u : 0x2f10a400u) | v << 5 | v);              /* 16 to 32 bits */
        }
        return;
    }
    if (way == VK_F32X2) {
        w4(A, 0x0e616800u | v << 5 | JF_S0);                                    /* fcvtn */
        v = JF_S0;
    } else if (way != VK_I32X2) {
        w4(A, (sat ? 0x0e614800u : 0x0e612800u) | v << 5 | JF_S0);              /* 32 to 16 bits */
        if (bytes)
            w4(A, (sat ? 0x2e212800u : 0x0e212800u) | (uint32_t)JF_S0 << 5 | JF_S0);
        v = JF_S0;
    }
    w4(A, size | (uint32_t)JR_S3 << 5 | v);
}

void ja_vcvt(JAsm *A, int to_int, int d, int a)
{
    if (to_int) {
        w4(A, 0x4ee1b800u | (uint32_t)a << 5 | (uint32_t)d);                    /* fcvtzs to 64 bits */
        w4(A, 0x0ea12800u | (uint32_t)d << 5 | (uint32_t)d);                    /* the lower halves */
    } else {
        w4(A, 0x0f20a400u | (uint32_t)a << 5 | (uint32_t)d);
        w4(A, 0x4e61d800u | (uint32_t)d << 5 | (uint32_t)d);
    }
}

void ja_vbad(JAsm *A, int d, int a)
{
    ja_movi(A, JR_S3, 0x41e0000000000000ull);                                   /* 2^31 */
    w4(A, 0x4e080c00u | (uint32_t)JR_S3 << 5 | JF_S1);
    w4(A, 0x4ee0f800u | (uint32_t)a << 5 | JF_S0);
    w4(A, 0x6e60e400u | (uint32_t)JF_S1 << 16 | (uint32_t)JF_S0 << 5 | JF_S0);
    w4(A, 0x6eb0a800u | (uint32_t)JF_S0 << 5 | JF_S0);
    w4(A, 0x1e260000u | (uint32_t)JF_S0 << 5 | (uint32_t)d);
}

void ja_vred(JAsm *A, int op, int d, int a)
{
    if (op == VO_ADD || op == VO_MIN || op == VO_MAX) {
        w4(A, (op == VO_ADD ? 0x4eb1b800u : op == VO_MIN ? 0x4eb1a800u : 0x4eb0a800u) | (uint32_t)a << 5 | JF_S0);
    } else {
        w4(A, 0x6e004000u | (uint32_t)a << 16 | (uint32_t)a << 5 | JF_S0);      /* the halves exchanged */
        ja_vop(A, op, JF_S0, JF_S0, a);
        w4(A, 0x4ea00800u | (uint32_t)JF_S0 << 5 | JF_S1);                      /* neighbours exchanged */
        ja_vop(A, op, JF_S0, JF_S0, JF_S1);
    }
    w4(A, 0x1e260000u | (uint32_t)JF_S0 << 5 | (uint32_t)d);
}
void ja_fld(JAsm *A, int d, int base, int32_t off) { ldst(A, 3, 1, 3, 1, d, base, off); }
/* the processor's own NaN has no sign */
int ja_fstored(JAsm *A, int d, int s) { (void)A; (void)d; return s; }
void ja_fst(JAsm *A, int s, int base, int32_t off) { ldst(A, 3, 0, 3, 1, s, base, off); }

void ja_fldx(JAsm *A, int single, int d, int base, int idx)
{
    ldstx(A, single ? 2 : 3, 1, 1, d, base, idx);
    if (single)
        w4(A, 0x1e22c000u | (uint32_t)d << 5 | (uint32_t)d);
}

void ja_fstx(JAsm *A, int single, int s, int base, int idx)
{
    if (single) {
        w4(A, 0x1e624000u | (uint32_t)s << 5 | JF_S0);
        s = JF_S0;
    }
    ldstx(A, single ? 2 : 3, 0, 1, s, base, idx);
}

void ja_fop(JAsm *A, int op, int d, int a, int b)
{
    static const uint32_t code[] = { [JFO_ADD] = 0x1e602800u, [JFO_SUB] = 0x1e603800u, [JFO_MUL] = 0x1e600800u, [JFO_DIV] = 0x1e601800u };
    w4(A, code[op] | (uint32_t)b << 16 | (uint32_t)a << 5 | (uint32_t)d);
}

void ja_fneg(JAsm *A, int d, int a) { w4(A, 0x1e614000u | (uint32_t)a << 5 | (uint32_t)d); }
void ja_fabs(JAsm *A, int d, int a) { w4(A, 0x1e60c000u | (uint32_t)a << 5 | (uint32_t)d); }
void ja_fsqrt(JAsm *A, int d, int a) { w4(A, 0x1e61c000u | (uint32_t)a << 5 | (uint32_t)d); }

int ja_fround(JAsm *A, int mode, int d, int a)
{
    static const uint32_t code[] = { 0x1e644000u, 0x1e654000u, 0x1e64c000u, 0x1e65c000u };  /* frintn, frintm, frintp, frintz */

    w4(A, code[mode] | (uint32_t)a << 5 | (uint32_t)d);
    return 1;
}

#if QJS_WASM
static void fcmp(JAsm *A, int a, int b) { w4(A, (A->single ? 0x1e202000u : 0x1e602000u) | (uint32_t)b << 16 | (uint32_t)a << 5); }
#else
static void fcmp(JAsm *A, int a, int b) { w4(A, 0x1e602000u | (uint32_t)b << 16 | (uint32_t)a << 5); }
#endif

void ja_fjcc(JAsm *A, int cc, int a, int b, uint32_t label)
{
    fcmp(A, a, b);
    bcc(A, arm_fcc[cc], label);
}

void ja_fpick(JAsm *A, int gt, int d, int a, int b)
{
    fcmp(A, a, b);
    w4(A, 0x1e600c00u | (uint32_t)b << 16 | arm_fcc[gt ? JCC_GT : JCC_LT] << 12 | (uint32_t)a << 5 | (uint32_t)d);
}

void ja_fminmax(JAsm *A, int max, int d, int a, int b)
{
    w4(A, (max ? 0x1e604800u : 0x1e605800u) | (uint32_t)b << 16 | (uint32_t)a << 5 | (uint32_t)d);
}

void ja_fsetcc(JAsm *A, int cc, int d, int a, int b)
{
    fcmp(A, a, b);
    cset(A, arm_fcc[cc], d);
}

void ja_i2f(JAsm *A, int w, int d, int a) { w4(A, (w ? 0x9e620000u : 0x1e620000u) | (uint32_t)a << 5 | (uint32_t)d); }
void ja_f2i(JAsm *A, int w, int d, int a) { w4(A, (w ? 0x9e780000u : 0x1e780000u) | (uint32_t)a << 5 | (uint32_t)d); }

void ja_f2wrap(JAsm *A, int d, int a, uint32_t cold)
{
    /* a value that does not fit becomes the largest or the smallest number: adding or subtracting one then overflows */
    ja_f2i(A, 1, JR_S0, a);
    ja_cmpi(A, 1, JR_S0, 1);
    ja_jcc(A, JCC_O, cold);
    ja_cmpi(A, 1, JR_S0, -1);
    ja_jcc(A, JCC_O, cold);
    ja_mov32(A, d, JR_S0);
}

void ja_bits(JAsm *A, int op, int w, int d, int a)
{
    w4(A, (op == JB_CLZ ? 0x5ac01000u : w ? 0xdac00c00u : 0x5ac00800u) | (uint32_t)a << 5 | (uint32_t)d);
}

void ja_single(JAsm *A, int to, int g, int f)
{
    if (to) {
        w4(A, 0x1e624000u | (uint32_t)f << 5 | JF_S0);
        w4(A, 0x1e260000u | (uint32_t)JF_S0 << 5 | (uint32_t)g);
    } else {
        w4(A, 0x1e270000u | (uint32_t)g << 5 | (uint32_t)f);
        w4(A, 0x1e22c000u | (uint32_t)f << 5 | (uint32_t)f);
    }
}

void ja_g2f(JAsm *A, int d, int s) { w4(A, 0x9e670000u | (uint32_t)s << 5 | (uint32_t)d); }
void ja_f2g(JAsm *A, int d, int s) { w4(A, 0x9e660000u | (uint32_t)s << 5 | (uint32_t)d); }

/* ---- calls and frames ---- */

void ja_call_helper(JAsm *A, int helper)
{
    JReloc r;

    if (A->far) {
        /* a direct call may go through a jump that uses this register, too */
        ja_ldlink(A, JR_S0, ja_link_slot(A, (uint64_t)helper, JLK_HELPER));
        w4(A, 0xd63f0000u | (uint32_t)JR_S0 << 5);
        return;
    }
    r.pos = A->len;
    r.helper = (uint32_t)helper;
    if (!jj_push(A->a, &A->rel, r))
        A->failed = 1;
    w4(A, 0x94000000u);
}

void ja_call_mem(JAsm *A, int base, int32_t off)
{
    ja_ld(A, JSZ_64, JR_S3, base, off);
    w4(A, 0xd63f0000u | (uint32_t)JR_S3 << 5);
}

void ja_call_reg(JAsm *A, int r) { w4(A, 0xd63f0000u | (uint32_t)r << 5); }
void ja_jmp_reg(JAsm *A, int r) { w4(A, 0xd61f0000u | (uint32_t)r << 5); }

#if QJS_WASM
void ja_wpad(JAsm *A, uint32_t label)
{
    ja_need_fix(A, A->len, label, FIX_PAD);
    w4(A, 0xd280001fu);                         /* movz xzr, #distance: nothing else makes this */
}
#endif

void ja_prologue(JAsm *A, uint32_t size)
{
    w4(A, 0xa9bf7bfdu);                         /* stp x29, x30, [sp, #-16]! */
    w4(A, 0x910003fdu);                         /* mov x29, sp */
    ja_opi(A, JA_SUB, 1, JR_SP, JR_SP, (int32_t)size);
}

void ja_epilogue(JAsm *A)
{
    w4(A, 0x910003bfu);                         /* mov sp, x29 */
    w4(A, 0xa8c17bfdu);                         /* ldp x29, x30, [sp], #16 */
    w4(A, 0xd65f03c0u);                         /* ret */
}

void ja_exit_jump(JAsm *A, uint32_t common, int32_t at, uint32_t end)
{
    (void)end;
    ja_need_fix(A, A->len, common, FIX_B26);
    w4(A, 0x94000000u);                         /* bl */
}

void ja_testlink(JAsm *A, uint32_t slot)
{
    ja_ldlink(A, JR_S0, slot);
    ja_cmpi(A, 1, JR_S0, 0);
}

void ja_cmplink(JAsm *A, int a, uint32_t slot)
{
    ja_ldlink(A, JR_S1, slot);
    ja_cmp(A, 1, a, JR_S1);
}

void ja_call_keep(JAsm *A, int helper)
{
    if (!A->far) {
        ja_call_helper(A, helper);
        return;
    }
    ja_ldlink(A, 30, ja_link_slot(A, (uint64_t)helper, JLK_HELPER));     /* both scratch registers are taken */
    w4(A, 0xd63f0000u | 30 << 5);               /* blr x30 */
}

void ja_tail_helper(JAsm *A, int helper)
{
    JReloc r;

    if (A->far) {
        ja_ldlink(A, JR_S0, ja_link_slot(A, (uint64_t)helper, JLK_HELPER));
        w4(A, 0xd61f0000u | JR_S0 << 5);        /* br */
        return;
    }
    r.pos = A->len;
    r.helper = (uint32_t)helper | JRL_TAIL;
    if (!jj_push(A->a, &A->rel, r))
        A->failed = 1;
    w4(A, 0x14000000u);                         /* b */
}

void ja_sti32(JAsm *A, uint32_t v, int base, int32_t off)
{
    ja_movi(A, JR_S0, v);
    ja_st(A, JSZ_32, JR_S0, base, off);
}
#if QJS_WASM
#include "quickjs-wasm-arm64.inc"
#endif
#endif /* QJS_JIT && JJ_ARM64 */
