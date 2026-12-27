/*
 * WebAssembly: the instructions of arm64 only it needs. Included by quickjs-jit-arm64.c. All of them are in the base instruction set.
 */

void ja_wmem(JAsm *A, int st, int kind, int r, int base, int idx, int32_t off)
{
    /* size field, opc field of a load, log2 of the size, register class */
    static const struct { uint8_t size, opc, log, v; } enc[] = {
        [JWM_8U] = { 0, 1, 0, 0 }, [JWM_8S] = { 0, 3, 0, 0 }, [JWM_8L] = { 0, 2, 0, 0 },
        [JWM_16U] = { 1, 1, 1, 0 }, [JWM_16S] = { 1, 3, 1, 0 }, [JWM_16L] = { 1, 2, 1, 0 },
        [JWM_32] = { 2, 1, 2, 0 }, [JWM_32L] = { 2, 2, 2, 0 }, [JWM_64] = { 3, 1, 3, 0 },
        [JWM_F32] = { 2, 1, 2, 1 }, [JWM_F64] = { 3, 1, 3, 1 }, [JWM_V128] = { 0, 3, 4, 1 },
    };
    uint32_t opc = !st ? enc[kind].opc : kind == JWM_V128 ? 2 : 0;

    if (st && A->cross) {
        /*
         * A store across the end of the memory writes the bytes that are inside, and then faults. WebAssembly wants none of them written: the last
         * byte is read first.
         */
        int32_t last = off + (1 << enc[kind].log) - 1;

        if (idx >= 0) {
            w4(A, 0x8b000000u | (uint32_t)idx << 16 | (uint32_t)A->scale << 10 | (uint32_t)base << 5 | JR_S3);
            ldst(A, 0, 1, 0, 0, ZR, JR_S3, last);
            if (last > 4095)            /* the register was needed for the offset */
                w4(A, 0x8b000000u | (uint32_t)idx << 16 | (uint32_t)A->scale << 10 | (uint32_t)base << 5 | JR_S3);
            base = JR_S3;
            idx = -1;
        } else {
            ldst(A, 0, 1, 0, 0, ZR, base, last);
        }
    }
    if (idx >= 0 && off == 0 && (A->scale == 0 || A->scale == enc[kind].log)) {
        /* [base, idx], or with the index shifted by the size of the value */
        w4(A, (uint32_t)enc[kind].size << 30 | 0x38206800u | (A->scale != 0 ? 1u << 12 : 0) | (uint32_t)enc[kind].v << 26 | opc << 22 | (uint32_t)idx << 16 | (uint32_t)base << 5 |
              (uint32_t)r);
        return;
    }
    if (idx >= 0) {
        w4(A, 0x8b000000u | (uint32_t)idx << 16 | (uint32_t)A->scale << 10 | (uint32_t)base << 5 | JR_S3);
        base = JR_S3;
    }
    ldst(A, enc[kind].size, opc, enc[kind].log, enc[kind].v, r, base, off);
}

/* Pairs of an exclusive load with acquire and an exclusive store with release, which every arm64 processor has. */
void ja_wat(JAsm *A, int op, int log, int d, int v, int v2)
{
    static const uint32_t code[] = { [JWAT_ADD] = 0x8b000000u, [JWAT_SUB] = 0xcb000000u, [JWAT_AND] = 0x8a000000u, [JWAT_OR] = 0xaa000000u, [JWAT_XOR] = 0xca000000u };
    uint32_t size = (uint32_t)log << 30, at = (uint32_t)JR_S0 << 5, now = JR_S3;

    switch (op) {
    case JWAT_FENCE: w4(A, 0xd5033bbfu); return;                    /* dmb ish */
    case JWAT_LOAD: w4(A, 0x08dffc00u | size | at | (uint32_t)d); return;       /* ldar */
    case JWAT_STORE: w4(A, 0x089ffc00u | size | at | (uint32_t)v); return;      /* stlr */
    }
    /* what is expected or combined is in S1, the number from memory comes into S2, the new one is in S3, and whether it was stored in x19 */
    if (op == JWAT_CMPXCHG) {
        ja_mov(A, JR_S3, v2);
        if (log == 3)
            ja_mov(A, JR_S1, v);
        else if (log == 2)
            ja_mov32(A, JR_S1, v);
        else
            w4(A, (log == 0 ? 0x53001c00u : 0x53003c00u) | (uint32_t)v << 5 | JR_S1);       /* uxtb, uxth */
    } else if (op == JWAT_XCHG) {
        ja_mov(A, JR_S3, v);
    } else {
        ja_mov(A, JR_S1, v);
    }
    w4(A, 0xf81f0ff3u);                                             /* str x19, [sp, #-16]! */
    w4(A, 0x085ffc00u | size | at | JR_S2);                         /* ldaxr */
    if (op == JWAT_CMPXCHG) {
        w4(A, 0xeb00001fu | (uint32_t)JR_S1 << 16 | (uint32_t)JR_S2 << 5);      /* cmp */
        w4(A, 0x54000001u | 3u << 5);                               /* b.ne behind the loop */
    } else if (op != JWAT_XCHG) {
        w4(A, code[op] | (uint32_t)JR_S1 << 16 | (uint32_t)JR_S2 << 5 | JR_S3);
    }
    w4(A, 0x0800fc00u | size | 19u << 16 | at | now);               /* stlxr */
    w4(A, 0x35000000u | (uint32_t)(-(op == JWAT_CMPXCHG ? 4 : op == JWAT_XCHG ? 2 : 3) & 0x7ffff) << 5 | 19u);      /* cbnz: once more */
    w4(A, 0xf84107f3u);                                             /* ldr x19, [sp], #16 */
    ja_mov(A, d, JR_S2);
}

void ja_wbits(JAsm *A, int op, int w, int d, int a)
{
    uint32_t sf = w ? 0x80000000u : 0, rd = (uint32_t)d, rn = (uint32_t)a << 5;

    switch (op) {
    case JWU_CLZ: w4(A, 0x5ac01000u | sf | rn | rd); break;
    case JWU_CTZ:
        w4(A, 0x5ac00000u | sf | rn | JR_S0);               /* rbit */
        w4(A, 0x5ac01000u | sf | (uint32_t)JR_S0 << 5 | rd);
        break;
    case JWU_POPCNT:
        w4(A, (w ? 0x9e670000u : 0x1e270000u) | rn | JF_S0);
        w4(A, 0x0e205800u | (uint32_t)JF_S0 << 5 | JF_S0);  /* the bits of each byte, */
        w4(A, 0x0e31b800u | (uint32_t)JF_S0 << 5 | JF_S0);  /* and their sum */
        w4(A, 0x1e260000u | (uint32_t)JF_S0 << 5 | rd);
        break;
    case JWU_SX8: w4(A, (w ? 0x93401c00u : 0x13001c00u) | rn | rd); break;
    default: w4(A, (w ? 0x93403c00u : 0x13003c00u) | rn | rd); break;
    }
}

void ja_wrot(JAsm *A, int left, int w, int d, int a, int b)
{
    if (left) {
        ja_op(A, JA_SUB, w, JR_S3, ZR, b);
        b = JR_S3;
    }
    w4(A, 0x1ac02c00u | (w ? 0x80000000u : 0) | (uint32_t)b << 16 | (uint32_t)a << 5 | (uint32_t)d);
}

void ja_wdiv(JAsm *A, int op, int d, int a, int b, uint32_t keep, int maybe_m1)
{
    uint32_t sf = op & JWD_64 ? 0x80000000u : 0, code = (op & JWD_U ? 0x1ac00800u : 0x1ac00c00u) | sf | (uint32_t)b << 16 | (uint32_t)a << 5;

    (void)keep;
    (void)maybe_m1;                 /* the smallest number by -1 is itself, and the rest 0 */
    if (!(op & JWD_REM)) {
        w4(A, code | (uint32_t)d);
        return;
    }
    w4(A, code | JR_S3);
    w4(A, 0x1b008000u | sf | (uint32_t)b << 16 | (uint32_t)a << 10 | (uint32_t)JR_S3 << 5 | (uint32_t)d);   /* msub: a - quotient * b */
}

void ja_wf1(JAsm *A, int op, int s, int d, int a)
{
    static const uint32_t code[] = { [JWU_ABS] = 0x1e60c000u, [JWU_NEG] = 0x1e614000u, [JWU_NEAREST] = 0x1e644000u, [JWU_FLOOR] = 0x1e654000u,
                                     [JWU_CEIL] = 0x1e64c000u, [JWU_TRUNC] = 0x1e65c000u, [JWU_SQRT] = 0x1e61c000u };

    w4(A, (code[op] ^ (s ? 0x00400000u : 0)) | (uint32_t)a << 5 | (uint32_t)d);
}

void ja_wf2(JAsm *A, int op, int s, int d, int a, int b)
{
    static const uint32_t code[] = { [JWB_ADD] = 0x1e602800u, [JWB_SUB] = 0x1e603800u, [JWB_MUL] = 0x1e600800u, [JWB_DIV] = 0x1e601800u,
                                     [JWB_MIN] = 0x1e605800u, [JWB_MAX] = 0x1e604800u };

    w4(A, (code[op] ^ (s ? 0x00400000u : 0)) | (uint32_t)b << 16 | (uint32_t)a << 5 | (uint32_t)d);
}

void ja_wcvt(JAsm *A, int from_s, int d, int a) { w4(A, (from_s ? 0x1e22c000u : 0x1e624000u) | (uint32_t)a << 5 | (uint32_t)d); }
void ja_wbitcast32(JAsm *A, int to_f, int d, int a) { w4(A, (to_f ? 0x1e270000u : 0x1e260000u) | (uint32_t)a << 5 | (uint32_t)d); }

void ja_wi2f(JAsm *A, int k, int s, int d, int a)
{
    /* scvtf, ucvtf */
    w4(A, 0x1e220000u | (k & 2 ? 0x80000000u : 0) | (s ? 0 : 0x00400000u) | (k & 1 ? 0x00010000u : 0) | (uint32_t)a << 5 | (uint32_t)d);
}

void ja_wf2i(JAsm *A, int k, int sat, int s, int d, int a)
{
    (void)sat;                      /* fcvtzs and fcvtzu give the nearest number there is, and 0 for a NaN */
    w4(A, 0x1e380000u | (k & 2 ? 0x80000000u : 0) | (s ? 0 : 0x00400000u) | (k & 1 ? 0x00010000u : 0) | (uint32_t)a << 5 | (uint32_t)d);
}

void ja_wpop(JAsm *A) { w4(A, 0xa8c17bfdu); }   /* ldp x29, x30, [sp], #16 */
/* add with a shifted register; the result of 32 bits has a clear upper half */
void ja_wlea(JAsm *A, int w, int d, int base, int idx, int scale, int32_t off)
{
    if (base >= 0) {
        w4(A, 0x0b000000u | (w ? 0x80000000u : 0) | (uint32_t)idx << 16 | (uint32_t)scale << 10 | (uint32_t)base << 5 | (uint32_t)d);
        if (off != 0)
            ja_opi(A, JA_ADD, w, d, d, off);
    } else {
        ja_opi(A, JA_SHL, w, d, idx, scale);
        if (off != 0)
            ja_opi(A, JA_ADD, w, d, d, off);
    }
}

void ja_wtest(JAsm *A, int w, int a, int b, int32_t v)
{
    if (b < 0) {
        ja_movi(A, JR_S1, w ? (uint64_t)(int64_t)v : (uint32_t)v);
        b = JR_S1;
    }
    w4(A, (w ? 0xea00001fu : 0x6a00001fu) | (uint32_t)b << 16 | (uint32_t)a << 5);
}

int ja_wsti_fits(int64_t v) { return v == 0; }
void ja_wsti(JAsm *A, int kind, int32_t v, int base, int idx, int32_t off)
{
    (void)v;
    ja_wmem(A, 1, kind, 31, base, idx, off);    /* the register that is always 0 */
}

void ja_wret_bare(JAsm *A, uint32_t bytes)
{
    if (bytes != 0)
        ja_opi(A, JA_ADD, 1, JR_SP, JR_SP, (int32_t)bytes);
    w4(A, 0xd65f03c0u);
}

void ja_wret(JAsm *A, uint32_t bytes)
{
    ja_mov(A, JR_SP, JR_FP);
    ja_wpop(A);
    if (bytes != 0)
        ja_opi(A, JA_ADD, 1, JR_SP, JR_SP, (int32_t)bytes);
    w4(A, 0xd65f03c0u);
}
void ja_wjump(JAsm *A, int helper)
{
    uint32_t at = A->len, w = 0x14000000u;

    ja_call_helper(A, helper);
    if (!A->failed)
        memcpy(A->buf + at, &w, 4);
}

void ja_wtable(JAsm *A, int idx, uint32_t *at)
{
    w4(A, 0x10000080u | JR_S0);                                                             /* adr x16, 16 bytes on */
    w4(A, 0xb8a05800u | (uint32_t)idx << 16 | (uint32_t)JR_S0 << 5 | JR_S1);                /* ldrsw x17, [x16, idx, uxtw #2] */
    ja_op(A, JA_ADD, 1, JR_S0, JR_S0, JR_S1);
    ja_jmp_reg(A, JR_S0);
    *at = A->len;
}

void ja_wtable_set(JAsm *A, uint32_t table, uint32_t i, uint32_t target)
{
    uint32_t by = target - table;

    memcpy(A->buf + table + 4 * i, &by, 4);
}

void ja_wrange(int k, int s, uint64_t *lo, uint64_t *hi)
{
    static const uint64_t lo64[4] = { 0xc1e0000000200000ull, 0xbff0000000000000ull, 0xc3e0000000000001ull, 0xbff0000000000000ull };
    static const uint64_t hi64[4] = { 0x41e0000000000000ull, 0x41f0000000000000ull, 0x43e0000000000000ull, 0x43f0000000000000ull };
    static const uint32_t lo32[4] = { 0xcf000001u, 0xbf800000u, 0xdf000001u, 0xbf800000u };
    static const uint32_t hi32[4] = { 0x4f000000u, 0x4f800000u, 0x5f000000u, 0x5f800000u };

    *lo = s ? lo32[k] : lo64[k];
    *hi = s ? hi32[k] : hi64[k];
}

#if QJS_WASM_SIMD
/*
 * Vectors. Most operations are one instruction, whose word has room for how it is used where the first register goes. What is missing the builder
 * makes out of others (vec_other in quickjs-wasm-build.c).
 */

/* V2: d = a op b, V2S: d = b op a, V1: d = op a; SHL, SHR: a shift, with the word of the one by a register; OWN: see below */
enum { VE_NONE, VE_V2, VE_V2S, VE_V1, VE_SHL, VE_SHR, VE_OWN };

static const uint32_t vec_enc[JV_COUNT] = {
#define V2(n, w) [n] = (w) | VE_V2
#define V2S(n, w) [n] = (w) | VE_V2S
#define V1(n, w) [n] = (w) | VE_V1
#define OWN(n) [n] = VE_OWN
#define SH3(n, z) [n] = 0x4e204400u | (z) << 22 | VE_SHL, [n + 1] = 0x4e204400u | (z) << 22 | VE_SHR, [n + 2] = 0x6e204400u | (z) << 22 | VE_SHR
    /* the ten comparisons of integers with lanes of size `z`, and six of floating-point numbers */
#define CMPI(n, z) V2(n, 0x6e208c00u | (z) << 22), V2S(n + 2, 0x4e203400u | (z) << 22), V2S(n + 3, 0x6e203400u | (z) << 22), \
                   V2(n + 4, 0x4e203400u | (z) << 22), V2(n + 5, 0x6e203400u | (z) << 22), V2S(n + 6, 0x4e203c00u | (z) << 22), \
                   V2S(n + 7, 0x6e203c00u | (z) << 22), V2(n + 8, 0x4e203c00u | (z) << 22), V2(n + 9, 0x6e203c00u | (z) << 22)
#define CMPF(n, z) V2(n, 0x4e20e400u | (z) << 22), V2S(n + 2, 0x6ea0e400u | (z) << 22), V2(n + 3, 0x6ea0e400u | (z) << 22), \
                   V2S(n + 4, 0x6e20e400u | (z) << 22), V2(n + 5, 0x6e20e400u | (z) << 22)
    /* signed low, signed high, unsigned low, unsigned high */
#define FOUR(m, n, w) m(n, 0x0e000000u | (w)), m(n + 1, 0x4e000000u | (w)), m(n + 2, 0x2e000000u | (w)), m(n + 3, 0x6e000000u | (w))
#define EXT(n, w) V1(n, 0x0f00a400u | (w)), V1(n + 1, 0x4f00a400u | (w)), V1(n + 2, 0x2f00a400u | (w)), V1(n + 3, 0x6f00a400u | (w))
    /* the same for floats and for doubles, whose number is 12 more */
#define FF(m, n, w) m(n, w), m(n + 12, (w) | 0x00400000u)
    V2(14, 0x4e000000u), V1(15, 0x4e010c00u), V1(16, 0x4e020c00u), V1(17, 0x4e040c00u), V1(18, 0x4e080c00u), V1(19, 0x4e040400u), V1(20, 0x4e080400u),
    OWN(22), OWN(23), OWN(25), OWN(26), OWN(27), OWN(28), OWN(29), OWN(30), OWN(31), OWN(32), OWN(33), OWN(34),
    CMPI(35, 0u), CMPI(45, 1u), CMPI(55, 2u), CMPF(65, 0u), CMPF(71, 1u),
    V1(77, 0x6e205800u), V2(78, 0x4e201c00u), V2(79, 0x4e601c00u), V2(80, 0x4ea01c00u), V2(81, 0x6e201c00u), OWN(83),
    V1(94, 0x0e616800u), V1(95, 0x0e617800u),
    V1(96, 0x4e20b800u), V1(97, 0x6e20b800u), V1(98, 0x4e205800u), OWN(101), OWN(102),
    V1(103, 0x4ea18800u), V1(104, 0x4e219800u), V1(105, 0x4ea19800u), V1(106, 0x4e218800u),
    SH3(107, 0u), V2(110, 0x4e208400u), V2(111, 0x4e200c00u), V2(112, 0x6e200c00u), V2(113, 0x6e208400u), V2(114, 0x4e202c00u), V2(115, 0x6e202c00u),
    V1(116, 0x4ee18800u), V1(117, 0x4e619800u), V1(122, 0x4ee19800u), V1(148, 0x4e618800u),
    V2(118, 0x4e206c00u), V2(119, 0x6e206c00u), V2(120, 0x4e206400u), V2(121, 0x6e206400u), V2(123, 0x6e201400u),
    V1(124, 0x4e202800u), V1(125, 0x6e202800u), V1(126, 0x4e602800u), V1(127, 0x6e602800u),
    V1(128, 0x4e60b800u), V1(129, 0x6e60b800u), V2(130, 0x6e60b400u), OWN(133), OWN(134), EXT(135, 0x00080000u),
    SH3(139, 1u), V2(142, 0x4e608400u), V2(143, 0x4e600c00u), V2(144, 0x6e600c00u), V2(145, 0x6e608400u), V2(146, 0x4e602c00u), V2(147, 0x6e602c00u),
    V2(149, 0x4e609c00u), V2(150, 0x4e606c00u), V2(151, 0x6e606c00u), V2(152, 0x4e606400u), V2(153, 0x6e606400u), V2(155, 0x6e601400u),
    FOUR(V2, 156, 0x0020c000u),
    V1(160, 0x4ea0b800u), V1(161, 0x6ea0b800u), EXT(167, 0x00100000u), SH3(171, 2u), V2(174, 0x4ea08400u), V2(177, 0x6ea08400u), V2(181, 0x4ea09c00u),
    V2(182, 0x4ea06c00u), V2(183, 0x6ea06c00u), V2(184, 0x4ea06400u), V2(185, 0x6ea06400u), FOUR(V2, 188, 0x0060c000u),
    V1(192, 0x4ee0b800u), V1(193, 0x6ee0b800u), EXT(199, 0x00200000u), SH3(203, 3u), V2(206, 0x4ee08400u), V2(209, 0x6ee08400u),
    V2(214, 0x6ee08c00u), V2S(216, 0x4ee03400u), V2(217, 0x4ee03400u), V2S(218, 0x4ee03c00u), V2(219, 0x4ee03c00u), FOUR(V2, 220, 0x00a0c000u),
    FF(V1, 224, 0x4ea0f800u), FF(V1, 225, 0x6ea0f800u), FF(V1, 227, 0x6ea1f800u), FF(V2, 228, 0x4e20d400u), FF(V2, 229, 0x4ea0d400u),
    FF(V2, 230, 0x6e20dc00u), FF(V2, 231, 0x6e20fc00u), FF(V2, 232, 0x4ea0f400u), FF(V2, 233, 0x4e20f400u),
    V1(248, 0x4ea1b800u), V1(249, 0x6ea1b800u), V1(250, 0x4e21d800u), V1(251, 0x6e21d800u), OWN(252), OWN(253), OWN(254), OWN(255),
    V2(JV_SWIZZLE, 0x4e000000u), OWN(JV_MULU32), V2(JV_HADD16, 0x4e60bc00u), V2(JV_HADD32, 0x4ea0bc00u), OWN(JV_SUM16), OWN(JV_SUM32),
#undef V2
#undef V2S
#undef V1
#undef OWN
#undef SH3
#undef CMPI
#undef CMPF
#undef FOUR
#undef EXT
#undef FF
};

int ja_wvnative(int op) { return op < JV_COUNT && vec_enc[op] != 0; }

static void v3(JAsm *A, uint32_t w, int d, int a, int b) { w4(A, w | (uint32_t)b << 16 | (uint32_t)a << 5 | (uint32_t)d); }

void ja_wvec(JAsm *A, int op, int lane, int d, int a, int b)
{
    uint32_t e = vec_enc[op], w = e & ~31u;
    int how = (int)(e & 31), z = (int)(w >> 22 & 3), l = lane;

    switch (how) {
    case VE_V2: v3(A, w, d, a, b); return;
    case VE_V2S: v3(A, w, d, b, a); return;
    case VE_V1: v3(A, w, d, a, 0); return;
    case VE_SHL: case VE_SHR:
        if (b < 0) {
            uint32_t bits = 8u << z, n = (uint32_t)~b;

            if (n == 0)
                ja_fmov(A, d, a);
            else if (how == VE_SHL)
                v3(A, 0x4f005400u | (bits + n) << 16, d, a, 0);
            else
                v3(A, 0x4f000400u | (w & 0x20000000u) | (2 * bits - n) << 16, d, a, 0);
            return;
        }
        v3(A, 0x4e000c00u | 0x10000u << z, JF_S1, b, 0);        /* the distance in every lane; to the right it is negative */
        if (how == VE_SHR)
            v3(A, 0x6e20b800u | (uint32_t)z << 22, JF_S1, JF_S1, 0);
        v3(A, w, d, a, JF_S1);
        return;
    default: break;
    }
    switch (op) {
    case 22: v3(A, 0x0e003c00u | (uint32_t)(l << 1 | 1) << 16, d, a, 0); break;         /* umov */
    case 25: v3(A, 0x0e003c00u | (uint32_t)(l << 2 | 2) << 16, d, a, 0); break;
    case 27: v3(A, 0x0e003c00u | (uint32_t)(l << 3 | 4) << 16, d, a, 0); break;
    case 29: v3(A, 0x4e003c00u | (uint32_t)(l << 4 | 8) << 16, d, a, 0); break;
    case 31: v3(A, 0x4e000400u | (uint32_t)(l << 3 | 4) << 16, d, a, 0); break;         /* dup */
    case 33: v3(A, 0x4e000400u | (uint32_t)(l << 4 | 8) << 16, d, a, 0); break;
    case 23: case 26: case 28: case 30:
        /* the operand may be where the result goes only if it is the vector */
        z = op == 23 ? 0 : op == 26 ? 1 : op == 28 ? 2 : 3;
        ja_fmov(A, d, a);
        v3(A, 0x4e001c00u | (uint32_t)(l << (z + 1) | 1 << z) << 16, d, b, 0);          /* ins */
        break;
    case 32: case 34:
        z = op == 32 ? 2 : 3;
        ja_fmov(A, JF_S0, a);
        v3(A, 0x6e000400u | (uint32_t)(l << (z + 1) | 1 << z) << 16, JF_S0, b, 0);
        ja_fmov(A, d, JF_S0);
        break;
    case 83:
        v3(A, 0x6e30a800u, JF_S1, a, 0);                        /* the largest byte */
        ja_wbitcast32(A, 0, d, JF_S1);
        ja_cmpi(A, 0, d, 0);
        ja_setcc(A, JCC_NE, d);
        break;
    case 101: case 102: case 133: case 134: {                   /* sqxtn or sqxtun, and the one for the upper half */
        uint32_t n = (op & 1 ? 0x0e214800u : 0x2e212800u) | (op >= 133 ? 0x00400000u : 0);

        v3(A, n, JF_S0, a, 0);
        v3(A, n | 0x40000000u, JF_S0, b, 0);
        ja_fmov(A, d, JF_S0);
        break;
    }
    case 252: case 253:
        v3(A, op == 252 ? 0x4ee1b800u : 0x6ee1b800u, d, a, 0);
        v3(A, op == 252 ? 0x0ea14800u : 0x2ea14800u, d, d, 0);
        break;
    case 254: case 255:
        v3(A, op == 254 ? 0x0f20a400u : 0x2f20a400u, d, a, 0);
        v3(A, op == 254 ? 0x4e61d800u : 0x6e61d800u, d, d, 0);
        break;
    case JV_MULU32:
        v3(A, 0x0ea12800u, JF_S0, a, 0);                        /* the lower halves of the lanes */
        v3(A, 0x0ea12800u, JF_S1, b, 0);
        v3(A, 0x2ea0c000u, d, JF_S0, JF_S1);
        break;
    default:                                                    /* the sum of all lanes */
        v3(A, op == JV_SUM16 ? 0x4e71b800u : 0x4eb1b800u, JF_S0, a, 0);
        ja_wbitcast32(A, 0, d, JF_S0);
        break;
    }
}

void ja_wvconst(JAsm *A, int d, uint64_t lo, uint64_t hi)
{
    if (lo == hi && (lo == 0 || lo == ~(uint64_t)0)) {
        w4(A, (lo == 0 ? 0x6f00e400u : 0x6f07e7e0u) | (uint32_t)d);
        return;
    }
    ja_movi(A, JR_S0, lo);
    if (lo == hi) {
        v3(A, 0x4e080c00u, d, JR_S0, 0);
        return;
    }
    ja_g2f(A, d, JR_S0);
    if (hi != 0) {
        ja_movi(A, JR_S0, hi);
        v3(A, 0x4e181c00u, d, JR_S0, 0);
    }
}
#endif
