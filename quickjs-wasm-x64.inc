/*
 * WebAssembly: the instructions of x86-64 only it needs. Included by quickjs-jit-x64.c. SSE4.2 and POPCNT are taken for granted: the run time
 * looks for them.
 */

void ja_wmem(JAsm *A, int st, int kind, int r, int base, int idx, int32_t off)
{
    int x = idx < 0 ? 0 : idx;

    switch (kind) {
    case JWM_F32: case JWM_F64: case JWM_V128:
        if (kind != JWM_V128)
            b1(A, kind == JWM_F32 ? 0xf3 : 0xf2);
        rex(A, 0, r, x, base, 0);
        b1(A, 0x0f);
        b1(A, st ? 0x11 : 0x10);
        break;
    case JWM_8U: case JWM_8S:
        if (st)
            store_op(A, JSZ_8, r, x, base);
        else
            load_op(A, kind == JWM_8U ? JSZ_8 : JSZ_8S, r, x, base);
        break;
    case JWM_16U: case JWM_16S:
        if (st)
            store_op(A, JSZ_16, r, x, base);
        else
            load_op(A, kind == JWM_16U ? JSZ_16 : JSZ_16S, r, x, base);
        break;
    case JWM_8L: case JWM_16L:
        rex(A, 1, r, x, base, 0);
        b1(A, 0x0f);
        b1(A, kind == JWM_8L ? 0xbe : 0xbf);
        break;
    case JWM_32L:
        rex(A, 1, r, x, base, 0);
        b1(A, 0x63);
        break;
    default:
        if (st)
            store_op(A, kind == JWM_32 ? JSZ_32 : JSZ_64, r, x, base);
        else
            load_op(A, kind == JWM_32 ? JSZ_32 : JSZ_64, r, x, base);
        break;
    }
    if (idx < 0)
        mem(A, r, base, off);
    else
        memxo(A, r, base, idx, A->scale, off);
}

/* [prefix] [rex] 0f op /reg rm */
void ja_wfm(JAsm *A, int op, int s, int d, int base, int idx, int32_t off)
{
    static const uint8_t code[] = { [JWB_ADD] = 0x58, [JWB_SUB] = 0x5c, [JWB_MUL] = 0x59, [JWB_DIV] = 0x5e };

    b1(A, s ? 0xf3 : 0xf2);
    rex(A, 0, d, idx < 0 ? 0 : idx, base, 0);
    b1(A, 0x0f);
    b1(A, code[op]);
    if (idx < 0)
        mem(A, d, base, off);
    else
        memxo(A, d, base, idx, A->scale, off);
}

void ja_wim(JAsm *A, int op, int w, int d, int base, int idx, int32_t off)
{
    rex(A, w, d, idx < 0 ? 0 : idx, base, 0);
    if (op == JA_MUL)
        b1(A, 0x0f);
    b1(A, op == JA_ADD ? 0x03 : op == JA_OR ? 0x0b : op == JA_AND ? 0x23 : op == JA_SUB ? 0x2b : op == JA_XOR ? 0x33 : 0xaf);
    if (idx < 0)
        mem(A, d, base, off);
    else
        memxo(A, d, base, idx, A->scale, off);
}

static void op0f(JAsm *A, int prefix, int w, int op, int reg, int rmreg, int byte);

void ja_wkeep(JAsm *A, int r, int back)
{
    rex(A, 0, 0, 0, r, 0);
    b1(A, (back ? 0x58 : 0x50) | (r & 7));
}

/* [lock] [66] [rex] [0f] op /r with the memory at S0; `op` is that for bytes */
static void atomic_op(JAsm *A, int lock, int f0, int op, int log, int r)
{
    if (lock)
        b1(A, 0xf0);
    if (log == 1)
        b1(A, 0x66);
    rex(A, log == 3, r, 0, JR_S0, log == 0 && r >= 4);
    if (f0)
        b1(A, 0x0f);
    b1(A, op | (log != 0));
    mem(A, r, JR_S0, 0);
}

void ja_wat(JAsm *A, int op, int log, int d, int v, int v2)
{
    static const uint8_t kinds[] = { JWM_8U, JWM_16U, JWM_32, JWM_64 };
    uint32_t again;

    switch (op) {
    case JWAT_FENCE:
        b1(A, 0x0f);
        b1(A, 0xae);
        b1(A, 0xf0);
        return;
    case JWAT_LOAD:
        A->scale = 0;
        ja_wmem(A, 0, kinds[log], d, JR_S0, -1, 0);
        return;
    case JWAT_STORE: case JWAT_XCHG:
        ja_mov(A, JR_S1, v);
        atomic_op(A, 0, 0, 0x86, log, JR_S1);
        if (op == JWAT_STORE)
            return;
        break;
    case JWAT_ADD: case JWAT_SUB:
        ja_mov(A, JR_S1, v);
        if (op == JWAT_SUB) {
            rex(A, 1, 0, 0, JR_S1, 0);
            b1(A, 0xf7);
            modrm(A, 3, 3, JR_S1);
        }
        atomic_op(A, 1, 1, 0xc0, log, JR_S1);
        break;
    case JWAT_CMPXCHG:
        ja_mov(A, JR_S1, v2);
        atomic_op(A, 1, 1, 0xb0, log, JR_S1);
        ja_mov(A, JR_S1, 0);
        break;
    default:
        ja_mov(A, JR_S1, v);
        ja_wkeep(A, 0, 0);
        ja_wkeep(A, 1, 0);
        A->scale = 0;
        ja_wmem(A, 0, kinds[log], 0, JR_S0, -1, 0);
        again = ja_label(A);
        ja_bind(A, again);
        ja_mov(A, 1, 0);
        ja_op(A, op == JWAT_AND ? JA_AND : op == JWAT_OR ? JA_OR : JA_XOR, 1, 1, 1, JR_S1);
        atomic_op(A, 1, 1, 0xb0, log, 1);
        ja_jcc(A, JCC_NE, again);
        ja_mov(A, JR_S1, 0);
        ja_wkeep(A, 1, 1);
        ja_wkeep(A, 0, 1);
        break;
    }
    if (log == 3)
        ja_mov(A, d, JR_S1);
    else if (log == 2)
        ja_mov32(A, d, JR_S1);
    else
        op0f(A, 0, 0, log == 0 ? 0xb6 : 0xb7, d, JR_S1, log == 0);
}

static void op0f(JAsm *A, int prefix, int w, int op, int reg, int rmreg, int byte)
{
    if (prefix)
        b1(A, prefix);
    rex(A, w, reg, 0, rmreg, byte && rmreg >= 4);
    b1(A, 0x0f);
    b1(A, op);
    modrm(A, 3, reg, rmreg);
}

void ja_wbits(JAsm *A, int op, int w, int d, int a)
{
    switch (op) {
    case JWU_CLZ:
        /* the number of the highest bit; for 0 the result is not defined, and a number is put there that comes out as the width */
        ja_movi(A, JR_S1, w ? 127 : 63);
        op0f(A, 0, w, 0xbd, JR_S0, a, 0);
        ja_cmov(A, JCC_EQ, JR_S0, JR_S1);
        ja_opi(A, JA_XOR, 0, JR_S0, JR_S0, w ? 63 : 31);
        ja_mov(A, d, JR_S0);
        break;
    case JWU_CTZ:
        ja_movi(A, JR_S1, w ? 64 : 32);
        op0f(A, 0, w, 0xbc, JR_S0, a, 0);
        ja_cmov(A, JCC_EQ, JR_S0, JR_S1);
        ja_mov(A, d, JR_S0);
        break;
    case JWU_POPCNT: op0f(A, 0xf3, w, 0xb8, d, a, 0); break;
    case JWU_SX8: op0f(A, 0, w, 0xbe, d, a, 1); break;
    default: op0f(A, 0, w, 0xbf, d, a, 0); break;
    }
}

void ja_wrot(JAsm *A, int left, int w, int d, int a, int b)
{
    /* as for shifts in ja_op */
    ja_mov(A, JR_S0, a);
    if (b != 1)
        rr(A, 1, 0x87, 1, b);
    rex(A, w, 0, 0, JR_S0, 0);
    b1(A, 0xd3);
    modrm(A, 3, left ? 0 : 1, JR_S0);
    if (b != 1)
        rr(A, 1, 0x87, 1, b);
    if (w)
        ja_mov(A, d, JR_S0);
    else
        ja_mov32(A, d, JR_S0);
}

void ja_wdiv(JAsm *A, int op, int d, int a, int b, uint32_t keep, int maybe_m1)
{
    int w = (op & JWD_64) != 0, rem = (op & JWD_REM) != 0;
    uint32_t zero = ja_label(A), end = ja_label(A);

    /* the dividend is in rdx:rax, and so are the results */
    ja_mov(A, JR_S1, b);
    if (keep & 1)
        b1(A, 0x50);                            /* push rax */
    if (keep & 4)
        b1(A, 0x52);                            /* push rdx */
    ja_mov(A, 0, a);
    if (op & JWD_U) {
        rr(A, 0, 0x31, 2, 2);                   /* xor edx, edx */
        rex(A, w, 0, 0, JR_S1, 0);
        b1(A, 0xf7);
        modrm(A, 3, 6, JR_S1);                  /* div */
    } else {
        if (rem && maybe_m1) {
            /* the smallest number by -1 would trap in the processor */
            ja_cmpi(A, w, JR_S1, -1);
            ja_jcc(A, JCC_EQ, zero);
        }
        rex(A, w, 0, 0, 0, 0);
        b1(A, 0x99);                            /* cdq, cqo */
        rex(A, w, 0, 0, JR_S1, 0);
        b1(A, 0xf7);
        modrm(A, 3, 7, JR_S1);                  /* idiv */
    }
    ja_mov(A, JR_S0, rem ? 2 : 0);
    if (rem && !(op & JWD_U) && maybe_m1) {
        ja_jmp(A, end);
        ja_bind(A, zero);
        ja_movi(A, JR_S0, 0);
        ja_bind(A, end);
    }
    if (keep & 4)
        b1(A, 0x5a);
    if (keep & 1)
        b1(A, 0x58);
    ja_mov(A, d, JR_S0);
}

/* A shift of all lanes of 32 (0x72) or 64 bits (0x73) by a constant. */
static void lane_shift(JAsm *A, int op, int ext, int r, int n)
{
    b1(A, 0x66);
    rex(A, 0, 0, 0, r, 0);
    b1(A, 0x0f);
    b1(A, op);
    modrm(A, 3, ext, r);
    b1(A, n);
}

void ja_wf1(JAsm *A, int op, int s, int d, int a)
{
    switch (op) {
    case JWU_ABS: case JWU_NEG:
        if (!s) {
            sign_op(A, d, a, op == JWU_NEG);
            break;
        }
        sse(A, 0x66, 0, 0x76, JF_S0, JF_S0);    /* all ones */
        if (op == JWU_NEG)
            lane_shift(A, 0x72, 6, JF_S0, 31);
        else
            lane_shift(A, 0x72, 2, JF_S0, 1);
        ja_fmov(A, d, a);
        sse(A, 0, 0, op == JWU_NEG ? 0x57 : 0x54, d, JF_S0);
        break;
    case JWU_SQRT: sse(A, s ? 0xf3 : 0xf2, 0, 0x51, d, a); break;
    default:                                    /* the order of JWU_NEAREST to JWU_TRUNC is that of the modes */
        b1(A, 0x66);
        rex(A, 0, d, 0, a, 0);
        b1(A, 0x0f);
        b1(A, 0x3a);
        b1(A, s ? 0x0a : 0x0b);
        modrm(A, 3, d, a);
        b1(A, 8 | (op - JWU_NEAREST));
        break;
    }
}

void ja_wf2(JAsm *A, int op, int s, int d, int a, int b)
{
    static const uint8_t code[] = { [JWB_ADD] = 0x58, [JWB_SUB] = 0x5c, [JWB_MUL] = 0x59, [JWB_DIV] = 0x5e, [JWB_MIN] = 0x5d, [JWB_MAX] = 0x5f };
    int p = s ? 0xf3 : 0xf2;
    uint32_t slow, nan, end;

    if (op != JWB_MIN && op != JWB_MAX) {
        if (d == b && d != a) {
            if (op == JWB_ADD || op == JWB_MUL) {
                b = a;
            } else {
                ja_fmov(A, JF_S1, b);
                b = JF_S1;
                ja_fmov(A, d, a);
            }
        } else {
            ja_fmov(A, d, a);
        }
        sse(A, p, 0, code[op], d, b);
        return;
    }
    slow = ja_label(A);
    nan = ja_label(A);
    end = ja_label(A);
    ja_fmov(A, JF_S0, a);
    A->single = s;
    ucomisd(A, JF_S0, b);
    jcc_raw(A, 4, slow);                        /* equal, or one is a NaN */
    sse(A, p, 0, code[op], JF_S0, b);
    ja_jmp(A, end);
    ja_bind(A, slow);
    jcc_raw(A, 0xa, nan);
    sse(A, 0, 0, op == JWB_MIN ? 0x56 : 0x54, JF_S0, b);    /* equal: only zeros can differ, in their sign. orps, andps */
    ja_jmp(A, end);
    ja_bind(A, nan);
    sse(A, p, 0, 0x58, JF_S0, b);
    ja_bind(A, end);
    ja_fmov(A, d, JF_S0);
}

void ja_wcvt(JAsm *A, int from_s, int d, int a) { sse(A, from_s ? 0xf3 : 0xf2, 0, 0x5a, d, a); }

void ja_wbitcast32(JAsm *A, int to_f, int d, int a)
{
    if (to_f)
        sse(A, 0x66, 0, 0x6e, d, a);
    else
        sse(A, 0x66, 0, 0x7e, a, d);
}

void ja_wi2f(JAsm *A, int k, int s, int d, int a)
{
    int p = s ? 0xf3 : 0xf2;
    uint32_t big, end;

    if (k != 3) {
        sse(A, 0, 0, 0x57, d, d);               /* no wait for the old value */
        sse(A, p, k != 0, 0x2a, d, a);          /* an unsigned 32-bit number is a signed one of 64 bits */
        return;
    }
    big = ja_label(A);
    end = ja_label(A);
    ja_mov(A, JR_S0, a);
    sse(A, 0, 0, 0x57, d, d);
    rr(A, 1, 0x85, JR_S0, JR_S0);
    jcc_raw(A, 8, big);                         /* js */
    sse(A, p, 1, 0x2a, d, JR_S0);
    ja_jmp(A, end);
    ja_bind(A, big);
    /* half of it, with the lost bit kept so that the rounding is the same, and then twice that */
    ja_mov(A, JR_S1, JR_S0);
    ja_opi(A, JA_SHR, 1, JR_S0, JR_S0, 1);
    ja_opi(A, JA_AND, 0, JR_S1, JR_S1, 1);
    ja_op(A, JA_OR, 1, JR_S0, JR_S0, JR_S1);
    sse(A, p, 1, 0x2a, d, JR_S0);
    sse(A, p, 0, 0x58, d, d);
    ja_bind(A, end);
}

/* S1 = the value of `a`, which fits; an unsigned 64-bit one takes two ways. */
static void f2i_fits(JAsm *A, int k, int s, int a)
{
    int p = s ? 0xf3 : 0xf2;
    uint32_t big, end;

    if (k != 3) {
        sse(A, p, k != 0, 0x2c, JR_S1, a);
        return;
    }
    big = ja_label(A);
    end = ja_label(A);
    ja_movi(A, JR_S0, s ? 0x5f000000u : 0x43e0000000000000ull);     /* 2^63 */
    ja_g2f(A, JF_S1, JR_S0);
    A->single = s;
    ucomisd(A, a, JF_S1);
    jcc_raw(A, 3, big);
    sse(A, p, 1, 0x2c, JR_S1, a);
    ja_jmp(A, end);
    ja_bind(A, big);
    ja_fmov(A, JF_S0, a);
    sse(A, p, 0, 0x5c, JF_S0, JF_S1);
    sse(A, p, 1, 0x2c, JR_S1, JF_S0);
    ja_movi(A, JR_S0, (uint64_t)1 << 63);
    ja_op(A, JA_XOR, 1, JR_S1, JR_S1, JR_S0);
    ja_bind(A, end);
}

void ja_wf2i(JAsm *A, int k, int sat, int s, int d, int a)
{
    static const uint64_t least[4] = { 0x80000000u, 0, (uint64_t)1 << 63, 0 }, most[4] = { 0x7fffffff, 0xffffffffu, INT64_MAX, ~(uint64_t)0 };
    uint32_t low, high, end;
    uint64_t lo, hi;

    if (!sat) {
        f2i_fits(A, k, s, a);
        ja_mov(A, d, JR_S1);
        return;
    }
    low = ja_label(A);
    high = ja_label(A);
    end = ja_label(A);
    ja_wrange(k, s, &lo, &hi);
    A->single = s;
    ja_movi(A, JR_S0, lo);
    ja_g2f(A, JF_S1, JR_S0);
    ja_fjcc(A, JCC_NGT, a, JF_S1, low);
    ja_movi(A, JR_S0, hi);
    ja_g2f(A, JF_S1, JR_S0);
    ja_fjcc(A, JCC_NLT, a, JF_S1, high);
    f2i_fits(A, k, s, a);
    ja_jmp(A, end);
    ja_bind(A, high);
    ja_movi(A, JR_S1, most[k]);
    ja_jmp(A, end);
    ja_bind(A, low);
    ja_movi(A, JR_S1, 0);
    if (least[k] != 0) {
        ja_fjcc(A, JCC_NE, a, a, end);          /* a NaN gives 0 */
        ja_movi(A, JR_S1, least[k]);
    }
    ja_bind(A, end);
    ja_mov(A, d, JR_S1);
}

void ja_add3(JAsm *A, int d, int a, int b)
{
    rex(A, 0, d, b, a, 0);
    b1(A, 0x8d);
    memx(A, d, a, b, 0);
}

void ja_wlea(JAsm *A, int w, int d, int base, int idx, int scale, int32_t off)
{
    rex(A, w, d, idx, base < 0 ? 0 : base, 0);
    b1(A, 0x8d);
    if (base >= 0) {
        memxo(A, d, base, idx, scale, off);
    } else {
        modrm(A, 0, d, 4);
        b1(A, scale << 6 | (idx & 7) << 3 | 5);
        b4(A, (uint32_t)off);
    }
}

void ja_wrm(JAsm *A, int op, int w, int base, int idx, int32_t off, int r, int32_t v)
{
    int n = op == JA_ADD ? 0 : op == JA_OR ? 1 : op == JA_AND ? 4 : op == JA_SUB ? 5 : 6, small = v == (int8_t)v, reg = r < 0 ? n : r;

    rex(A, w, r < 0 ? 0 : r, idx < 0 ? 0 : idx, base, 0);
    b1(A, r >= 0 ? n << 3 | 1 : small ? 0x83 : 0x81);
    if (idx < 0)
        mem(A, reg, base, off);
    else
        memxo(A, reg, base, idx, A->scale, off);
    if (r < 0 && small)
        b1(A, v & 255);
    else if (r < 0)
        b4(A, (uint32_t)v);
}

void ja_wtest(JAsm *A, int w, int a, int b, int32_t v)
{
    if (b >= 0) {
        rr(A, w, 0x85, b, a);
        return;
    }
    if (v > 0 && v < 128) {
        /* the lowest byte is enough: its top bit is not among them, so the sign is 0 either way */
        rex(A, 0, 0, 0, a, a >= 4);
        b1(A, 0xf6);
        modrm(A, 3, 0, a);
        b1(A, v);
        return;
    }
    rex(A, w && v < 0, 0, 0, a, 0);
    b1(A, 0xf7);
    modrm(A, 3, 0, a);
    b4(A, (uint32_t)v);
}

int ja_wsti_fits(int64_t v) { return v == (int32_t)v; }
void ja_wsti(JAsm *A, int kind, int32_t v, int base, int idx, int32_t off)
{
    int n = kind == JWM_8U ? 1 : kind == JWM_16U ? 2 : 4;

    if (n == 2)
        b1(A, 0x66);
    rex(A, kind == JWM_64, 0, idx < 0 ? 0 : idx, base, 0);
    b1(A, n == 1 ? 0xc6 : 0xc7);
    if (idx < 0)
        mem(A, 0, base, off);
    else
        memxo(A, 0, base, idx, A->scale, off);
    for (; n > 0; n--, v >>= 8)
        b1(A, v & 255);
}

void ja_wret_bare(JAsm *A, uint32_t bytes)
{
    b1(A, bytes != 0 ? 0xc2 : 0xc3);
    if (bytes != 0) {
        b1(A, (int)(bytes & 255));
        b1(A, (int)(bytes >> 8));
    }
}

void ja_wret(JAsm *A, uint32_t bytes)
{
    b1(A, 0xc9);                                /* leave */
    b1(A, bytes != 0 ? 0xc2 : 0xc3);
    if (bytes != 0) {
        b1(A, (int)(bytes & 255));
        b1(A, (int)(bytes >> 8));
    }
}
void ja_wpop(JAsm *A) { b1(A, 0x5d); }          /* the return address is where it has to be */
void ja_wjump(JAsm *A, int helper)
{
    uint32_t at = A->len;

    ja_call_helper(A, helper);
    if (!A->failed)
        A->buf[at] = 0xe9;
}

void ja_wtable(JAsm *A, int idx, uint32_t *at)
{
    static const uint8_t lea[] = { 0x4c, 0x8d, 0x1d };      /* lea r11, [rip + what follows] */
    uint32_t disp;

    ja_bytes(A, lea, 3);
    disp = A->len;
    b4(A, 0);
    rex(A, 1, JR_S1, idx, JR_S0, 0);
    b1(A, 0x63);                                /* movsxd r10, [r11 + 4 * idx] */
    memx(A, JR_S1, JR_S0, idx, 2);
    rr(A, 1, 0x01, JR_S1, JR_S0);
    ja_jmp_reg(A, JR_S0);
    *at = A->len;
    if (!A->failed) {
        uint32_t by = A->len - (disp + 4);

        memcpy(A->buf + disp, &by, 4);
    }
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
 * Vectors. Only operations that are one instruction, or have no better way than a few that belong together, are here; the builder makes the
 * others out of these (vec_other in quickjs-wasm-build.c). The instructions have two operands. Those of AVX, with three, would save moves
 * between registers, which cost the processor next to nothing.
 */

/* V2: d = a op b; V2C: the operands may change places; V2S: d = b op a; V1: d = op a; the ones with an I have a byte behind them. SH: `imm` is
   the number of the group << 4 | the extension of the form with a constant. TOG: to a general register, FROMG: from one, with the lane behind;
   MASK: signs to a general register. */
enum { VE_NONE, VE_V2, VE_V2C, VE_V2S, VE_V1, VE_V1I, VE_V2I, VE_V2SI, VE_SH, VE_TOG, VE_FROMG, VE_MASK, VE_OWN };
enum { P0 = 0 << 4, P66 = 1 << 4, PF3 = 2 << 4, PF2 = 3 << 4, M38 = 1 << 6, M3A = 2 << 6 };
typedef struct VE { uint8_t how, op, imm; } VE;

static const VE vec_enc[JV_COUNT] = {
#define E(n, h, o, i) [n] = { h, o, i }
#define I2(n, o) E(n, VE_V2 | P66, o, 0)
#define I2C(n, o) E(n, VE_V2C | P66, o, 0)
#define X2C(n, o) E(n, VE_V2C | P66 | M38, o, 0)
#define X1(n, o) E(n, VE_V1 | P66 | M38, o, 0)
#define F2(n, h, o) E(n, h | P0, o, 0), E(n + 12, h | P66, o, 0)
    /* equal, less than, greater than: one instruction, and its operands exchanged */
#define CMPI(n, o) I2C(n, o), E(n + 2, VE_V2S | P66, o - 0x10, 0), I2(n + 4, o - 0x10)
#define CMPF(n, p) E(n, VE_V2I | p, 0xc2, 0), E(n + 1, VE_V2I | p, 0xc2, 4), E(n + 2, VE_V2I | p, 0xc2, 1), E(n + 3, VE_V2SI | p, 0xc2, 1), \
                   E(n + 4, VE_V2I | p, 0xc2, 2), E(n + 5, VE_V2SI | p, 0xc2, 2)
#define SH(n, o, i) E(n, VE_SH | P66, o, i)
    [15] = { VE_OWN, 0, 0 }, [16] = { VE_OWN, 0, 0 }, [17] = { VE_OWN, 0, 0 }, [18] = { VE_OWN, 0, 0 },
    E(19, VE_V1I | P66, 0x70, 0), E(20, VE_V1 | PF2, 0x12, 0),
    E(22, VE_TOG | P66 | M3A, 0x14, 0), E(23, VE_FROMG | P66 | M3A, 0x20, 0), E(25, VE_OWN, 0, 0), E(26, VE_FROMG | P66, 0xc4, 0),
    E(27, VE_TOG | P66 | M3A, 0x16, 0), E(28, VE_FROMG | P66 | M3A, 0x22, 0), E(29, VE_TOG | P66 | M3A, 0x16, 0), E(30, VE_FROMG | P66 | M3A, 0x22, 0),
    E(31, VE_OWN, 0, 0), E(32, VE_OWN, 0, 0), E(33, VE_OWN, 0, 0), E(34, VE_OWN, 0, 0),
    CMPI(35, 0x74), CMPI(45, 0x75), CMPI(55, 0x76), CMPF(65, P0), CMPF(71, P66),
    I2C(78, 0xdb), E(79, VE_V2S | P66, 0xdf, 0), I2C(80, 0xeb), I2C(81, 0xef), E(83, VE_OWN, 0, 0),
    E(94, VE_V1 | P66, 0x5a, 0), E(95, VE_V1 | P0, 0x5a, 0),
    X1(96, 0x1c), E(100, VE_MASK | P66, 0xd7, 0), I2(101, 0x63), I2(102, 0x67),
    E(103, VE_V1I | P66 | M3A, 0x08, 0xa), E(104, VE_V1I | P66 | M3A, 0x08, 9), E(105, VE_V1I | P66 | M3A, 0x08, 0xb), E(106, VE_V1I | P66 | M3A, 0x08, 8),
    I2C(110, 0xfc), I2C(111, 0xec), I2C(112, 0xdc), I2(113, 0xf8), I2(114, 0xe8), I2(115, 0xd8),
    E(116, VE_V1I | P66 | M3A, 0x09, 0xa), E(117, VE_V1I | P66 | M3A, 0x09, 9), E(122, VE_V1I | P66 | M3A, 0x09, 0xb), E(148, VE_V1I | P66 | M3A, 0x09, 8),
    X2C(118, 0x38), I2C(119, 0xda), X2C(120, 0x3c), I2C(121, 0xde), I2C(123, 0xe0),
    X1(128, 0x1d), I2(133, 0x6b), E(134, VE_V2 | P66 | M38, 0x2b, 0), X1(135, 0x20), X1(137, 0x30),
    SH(139, 0xf1, 0x16), SH(140, 0xe1, 0x14), SH(141, 0xd1, 0x12),
    I2C(142, 0xfd), I2C(143, 0xed), I2C(144, 0xdd), I2(145, 0xf9), I2(146, 0xe9), I2(147, 0xd9), I2C(149, 0xd5),
    I2C(150, 0xea), X2C(151, 0x3a), I2C(152, 0xee), X2C(153, 0x3e), I2C(155, 0xe3),
    X1(160, 0x1e), E(164, VE_MASK | P0, 0x50, 0), X1(167, 0x23), X1(169, 0x33),
    SH(171, 0xf2, 0x26), SH(172, 0xe2, 0x24), SH(173, 0xd2, 0x22),
    I2C(174, 0xfe), I2(177, 0xfa), X2C(181, 0x40), X2C(182, 0x39), X2C(183, 0x3b), X2C(184, 0x3d), X2C(185, 0x3f), I2C(186, 0xf5),
    E(196, VE_MASK | P66, 0x50, 0), X1(199, 0x25), X1(201, 0x35), SH(203, 0xf3, 0x36), SH(205, 0xd3, 0x32),
    I2C(206, 0xd4), I2(209, 0xfb), X2C(214, 0x29), E(216, VE_V2S | P66 | M38, 0x37, 0), E(217, VE_V2 | P66 | M38, 0x37, 0),
    F2(227, VE_V1, 0x51), F2(228, VE_V2C, 0x58), F2(229, VE_V2, 0x5c), F2(230, VE_V2C, 0x59), F2(231, VE_V2, 0x5e),
    F2(234, VE_V2S, 0x5d), F2(235, VE_V2S, 0x5f),
    E(250, VE_V1 | P0, 0x5b, 0), E(254, VE_V1 | PF3, 0xe6, 0),
    E(JV_SWIZZLE, VE_V2 | P66 | M38, 0x00, 0), E(JV_HIGH, VE_V1I | P66, 0x70, 0xee), E(JV_MADDUBS, VE_V2 | P66 | M38, 0x04, 0),
    X2C(JV_MULHRS, 0x0b), I2C(JV_MULU32, 0xf4), X2C(JV_MULS32, 0x28), E(JV_CVT32, VE_V1 | PF3, 0x5b, 0), E(JV_CVT64, VE_V1 | P66, 0xe6, 0),
    E(JV_HADD16, VE_V2 | P66 | M38, 0x01, 0), E(JV_UNORD32, VE_V2I | P0, 0xc2, 3), E(JV_UNORD64, VE_V2I | P66, 0xc2, 3),
#undef E
#undef I2
#undef I2C
#undef X2C
#undef X1
#undef F2
#undef CMPI
#undef CMPF
#undef SH
};

int ja_wvnative(int op) { return op < JV_COUNT && vec_enc[op].how != VE_NONE; }

/* One instruction between two registers; `imm` below 0: none. */
static void vex(JAsm *A, int how, int op, int w, int reg, int rmreg, int imm)
{
    static const uint8_t prefix[4] = { 0, 0x66, 0xf3, 0xf2 };

    if (how & 0x30)
        b1(A, prefix[how >> 4 & 3]);
    rex(A, w, reg, 0, rmreg, 0);
    b1(A, 0x0f);
    if (how & 0xc0)
        b1(A, how & M38 ? 0x38 : 0x3a);
    b1(A, op);
    modrm(A, 3, reg, rmreg);
    if (imm >= 0)
        b1(A, imm);
}

/* d = a op b. `a` and `b` are different registers, or both an operand of the module. */
static void two(JAsm *A, const VE *e, int d, int a, int b, int imm, int swap)
{
    if (d == b && d != a && swap) {
        b = a;
    } else if (d == b && d != a) {
        ja_fmov(A, JF_S1, a);
        vex(A, e->how, e->op, 0, JF_S1, b, imm);
        ja_fmov(A, d, JF_S1);
        return;
    } else {
        ja_fmov(A, d, a);
    }
    vex(A, e->how, e->op, 0, d, b, imm);
}

void ja_wvec(JAsm *A, int op, int lane, int d, int a, int b)
{
    static const VE insertps = { VE_V2 | P66 | M3A, 0x21, 0 }, movsd = { VE_V2 | PF2, 0x10, 0 }, movlhps = { VE_V2 | P0, 0x16, 0 };
    const VE *e = &vec_enc[op];
    int wide = op == 29 || op == 30;

    switch (e->how & 15) {
    case VE_V2: two(A, e, d, a, b, -1, 0); break;
    case VE_V2C: two(A, e, d, a, b, -1, 1); break;
    case VE_V2I: two(A, e, d, a, b, e->imm, 0); break;
    case VE_V2S: two(A, e, d, b, a, -1, 0); break;
    case VE_V2SI: two(A, e, d, b, a, e->imm, 0); break;
    case VE_V1: vex(A, e->how, e->op, 0, d, a, -1); break;
    case VE_V1I: vex(A, e->how, e->op, 0, d, a, e->imm); break;
    case VE_SH:
        if (b < 0) {
            ja_fmov(A, d, a);
            vex(A, P66, 0x70 + (e->imm >> 4), 0, e->imm & 15, d, ~b);
        } else {
            vex(A, P66, 0x6e, 0, JF_S1, b, -1);
            ja_fmov(A, d, a);
            vex(A, P66, e->op, 0, d, JF_S1, -1);
        }
        break;
    case VE_TOG: vex(A, e->how, e->op, wide, a, d, lane); break;
    case VE_FROMG:
        ja_fmov(A, d, a);
        vex(A, e->how, e->op, wide, d, b, lane);
        break;
    case VE_MASK: vex(A, e->how, e->op, 0, d, a, -1); break;
    default:
        switch (op) {
        case 15:
            vex(A, P66, 0x6e, 0, d, a, -1);
            vex(A, P66, 0xef, 0, JF_S1, JF_S1, -1);
            vex(A, P66 | M38, 0x00, 0, d, JF_S1, -1);
            break;
        case 16:
            vex(A, P66, 0x6e, 0, d, a, -1);
            vex(A, PF2, 0x70, 0, d, d, 0);
            vex(A, P66, 0x6c, 0, d, d, -1);
            break;
        case 17:
            vex(A, P66, 0x6e, 0, d, a, -1);
            vex(A, P66, 0x70, 0, d, d, 0);
            break;
        case 18:
            vex(A, P66, 0x6e, 1, d, a, -1);
            vex(A, P66, 0x6c, 0, d, d, -1);
            break;
        case 25: vex(A, P66, 0xc5, 0, d, a, lane); break;
        case 31: vex(A, P66, 0x70, 0, d, a, lane); break;
        case 32: two(A, &insertps, d, a, b, lane << 4, 0); break;
        case 33: vex(A, P66, 0x70, 0, d, a, lane != 0 ? 0xee : 0xe4); break;
        case 34: two(A, lane != 0 ? &movlhps : &movsd, d, a, b, -1, 0); break;
        default:                                /* any_true */
            vex(A, P66 | M38, 0x17, 0, a, a, -1);
            ja_setcc(A, JCC_NE, d);
            break;
        }
        break;
    }
}

void ja_wvconst(JAsm *A, int d, uint64_t lo, uint64_t hi)
{
    if (lo == hi && (lo == 0 || lo == ~(uint64_t)0)) {
        vex(A, P66, lo == 0 ? 0xef : 0x76, 0, d, d, -1);
        return;
    }
    ja_movi(A, JR_S0, lo);
    ja_g2f(A, d, JR_S0);
    if (lo == hi) {
        vex(A, P66, 0x6c, 0, d, d, -1);
    } else if (hi != 0) {
        ja_movi(A, JR_S0, hi);
        vex(A, P66 | M3A, 0x22, 1, d, JR_S0, 1);
    }
}
#endif
