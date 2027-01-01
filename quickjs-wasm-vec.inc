/*
 * WebAssembly: the instructions for vectors, in the builder. Included by quickjs-wasm-build.c.
 *
 * An operation is one node when the processor's assembler knows it (ja_wvnative); all others are made out of such ones here, once for both
 * processors. The relaxed operations have one fixed result, which is the same on every machine and in the interpreter: that of the plain
 * operation, or of a multiplication and an addition that both round.
 */

const char jw_vsig[] =
    ".............." "b" "...................."        /* memory, constants, lanes; 14: swizzle */
    "bbbbbbbbbb" "bbbbbbbbbb" "bbbbbbbbbb" "bbbbbb" "bbbbbb"               /* 35: comparisons */
    "ubbbbti" ".........." "uu"                       /* 77 */
    "uuuiibbuuuusssbbbbbbuubbbbubuuuu"                 /* 96 */
    "uubiibbuuuusssbbbbbbubbbbb.bbbbb"                 /* 128 */
    "uu.ii..uuuusssb..b...bbbbbb.bbbb"                 /* 160 */
    "uu.ii..uuuusssb..b...bbbbbbbbbbb"                 /* 192 */
    "uu.ubbbbbbbbuu.ubbbbbbbbuuuuuuuu"                 /* 224 */
    "buuuuttttttttbbbbbbt";                           /* 256: relaxed */
_Static_assert(sizeof(jw_vsig) == JV_LAST + 2, "one for each operation");

#if !QJS_WASM_INTERPRET
static uint32_t vec_other(W *w, int op, uint32_t a, uint32_t b);

static int vec_rep(int op)
{
    switch (op) {
    case 21: case 22: case 24: case 25: case 27: case 83: case 99: case 100: case 131: case 132: case 163: case 164: case 195: case 196:
    case JV_SUM16: case JV_SUM32: return R_I32;
    case 29: return R_PTR;
    case 31: return R_F32;
    case 33: return R_F64;
    default: return R_VEC;
    }
}

static uint32_t vlane(W *w, int op, int lane, uint32_t a, uint32_t b)
{
    return pure(w, J_WVOP, vec_rep(op), a, b, JN_NONE, (uint32_t)(op | lane << 16), 0);
}
static uint32_t v2(W *w, int op, uint32_t a, uint32_t b)
{
    if (!LIVE(w))
        return JN_NONE;
    return ja_wvnative(op) ? vlane(w, op, 0, a, b) : vec_other(w, op, a, b);
}
static __attribute__((noinline)) uint32_t v1(W *w, int op, uint32_t a) { return v2(w, op, a, JN_NONE); }

/* A constant in all lanes of `bits` bits. */
static uint32_t vfill(W *w, int bits, uint64_t v)
{
    if (bits < 64)
        v &= ((uint64_t)1 << bits) - 1;
    for (; bits < 64; bits *= 2)
        v |= v << bits;
    return vconst(w, v, v);
}
static uint32_t vnot(W *w, uint32_t a) { return ja_wvnative(77) ? v1(w, 77, a) : v2(w, 81, a, vfill(w, 64, ~(uint64_t)0)); }
/* The bits of `a` where `c` has ones, else those of `b`. */
static uint32_t vpick(W *w, uint32_t a, uint32_t b, uint32_t c) { return v2(w, 80, v2(w, 78, a, c), v2(w, 79, b, c)); }

static uint32_t splat(W *w, int op, uint32_t a)
{
    static const uint8_t bits[6] = { 8, 16, 32, 64, 32, 64 };

    if (LIVE(w) && a != JN_NONE) {
        const JNode *n = at(w, a);

        if (n->op == J_CONST_I32)
            return vfill(w, bits[op - 15], n->aux);
        if (n->op == J_CONST || n->op == J_CONST_F64)
            return vfill(w, bits[op - 15], w->g->consts.v[n->aux]);
    }
    return v1(w, op, a);
}

/* Shifts of bytes, which x86-64 has not: those of the words around them, without the bits that came from the neighbour. */
static uint32_t shift8(W *w, int op, uint32_t a, uint32_t n)
{
    uint32_t s, m;

    if (op == 107)
        return v2(w, 78, v2(w, 139, a, n), splat(w, 15, bin32(w, J_ISHL, c32(w, 0xff), n)));
    s = v2(w, 78, v2(w, 141, a, n), splat(w, 15, bin32(w, J_ISHR, c32(w, 0xff), n)));
    if (op == 109)
        return s;
    m = splat(w, 15, bin32(w, J_ISHR, c32(w, 0x80), n));        /* where the sign is now: this spreads it */
    return v2(w, 113, v2(w, 81, s, m), m);
}

static uint32_t vshift(W *w, int op, uint32_t a, uint32_t n)
{
    int bits = 8 << ((op - 107) / 32);
    uint32_t m, k;

    if (!LIVE(w))
        return JN_NONE;
    n = bin32(w, J_IAND, n, c32(w, (uint32_t)bits - 1));
    if (is32(w, n, &k) && k == 0)
        return a;
    if (ja_wvnative(op))
        return v2(w, op, a, n);
    if (bits == 8)
        return shift8(w, op, a, n);
    m = v2(w, 205, vfill(w, 64, (uint64_t)1 << 63), n);         /* to the right with the sign, 64 bits */
    return v2(w, 209, v2(w, 81, v2(w, 205, a, n), m), m);
}

/* Operations the assembler does not have. Those with a comment about it are only missing on x86-64. */
static uint32_t vec_other(W *w, int op, uint32_t a, uint32_t b)
{
    const uint64_t sign32 = 0x80000000u, sign64 = (uint64_t)1 << 63;
    uint32_t s, t, u;
    int k;

    switch (op) {
    case 14:                                    /* swizzle: indices above 15 get their highest bit */
        return v2(w, JV_SWIZZLE, a, v2(w, 112, b, vfill(w, 8, 0x70)));
    case 21: return un(w, JWU_SX8, R_I32, a);           /* of the lane without a sign, see simd */
    case 24: return un(w, JWU_SX16, R_I32, a);
    case 36: case 46: case 56: case 66: case 72: case 215: return vnot(w, v2(w, op - 1, a, b));             /* ne */
    case 38: case 48: case 58: return vnot(w, v2(w, op + 6, a, b));                                         /* lt_u */
    case 40: case 50: case 60: return vnot(w, v2(w, op + 2, a, b));                                         /* gt_u */
    case 41: case 51: case 61: return vnot(w, v2(w, op - 2, a, b));                                         /* le_s */
    case 43: case 53: case 63: return vnot(w, v2(w, op - 6, a, b));                                         /* ge_s */
    case 42: case 52: case 62: case 44: case 54: case 64: {                                                 /* le_u, ge_u: a is the smaller, larger one */
        k = (op - 35) / 10;
        return v2(w, 35 + 10 * k, v2(w, (op % 10 == 2 ? 119 : 121) + 32 * k, a, b), a);
    }
    case 218: return vnot(w, v2(w, 217, a, b));
    case 219: return vnot(w, v2(w, 216, a, b));
    case 77: return vnot(w, a);
    case 97: case 129: case 161: case 193: return v2(w, op + 16, vconst(w, 0, 0), a);                       /* neg */
    case 98:                                    /* popcnt: a table for four bits */
        t = vconst(w, 0x0302020102010100ull, 0x0403030203020201ull);
        s = vfill(w, 8, 15);
        u = v2(w, JV_SWIZZLE, t, v2(w, 78, a, s));
        return v2(w, 110, u, v2(w, JV_SWIZZLE, t, v2(w, 78, v2(w, 141, a, c32(w, 4)), s)));
    case 99: case 131: case 163: case 195:      /* all_true: no lane is 0 */
        t = v2(w, op == 195 ? 214 : 35 + 10 * ((op - 99) / 32), a, vconst(w, 0, 0));
        return eqz32(w, v1(w, 83, t));
    case 100:                                   /* the masks: on arm64 each sign is moved to its own bit, and then all are added */
        t = v2(w, 78, v2(w, 108, a, c32(w, 7)), vfill(w, 64, 0x8040201008040201ull));
        return v1(w, JV_SUM16, v2(w, JV_SWIZZLE, t, vconst(w, 0x0b030a0209010800ull, 0x0f070e060d050c04ull)));
    case 132:
        if (ja_wvnative(100))
            return v1(w, 100, v2(w, 101, a, vconst(w, 0, 0)));
        return v1(w, JV_SUM16, v2(w, 78, v2(w, 140, a, c32(w, 15)), vconst(w, 0x0008000400020001ull, 0x0080004000200010ull)));
    case 164: return v1(w, JV_SUM32, v2(w, 78, v2(w, 172, a, c32(w, 31)), vconst(w, 0x0000000200000001ull, 0x0000000800000004ull)));
    case 196: return v1(w, JV_SUM32, v2(w, 78, v2(w, 204, a, c32(w, 63)), vconst(w, 1, 2)));
    case 124: return v2(w, JV_MADDUBS, vfill(w, 8, 1), a);                                                  /* extadd_pairwise */
    case 125: return v2(w, JV_MADDUBS, a, vfill(w, 8, 1));
    case 126: return v2(w, 186, a, vfill(w, 16, 1));
    case 127: return v2(w, 174, v2(w, 78, a, vfill(w, 32, 0xffff)), v2(w, 173, a, c32(w, 16)));
    case 130:                                   /* q15mulr_sat_s: only -1 * -1 is wrong, and comes out as 0x8000 */
        t = v2(w, JV_MULHRS, a, b);
        return v2(w, 81, t, v2(w, 45, t, vfill(w, 16, 0x8000)));
    case 136: case 138: case 168: case 170: case 200: case 202: return v1(w, op - 1, v1(w, JV_HIGH, a));    /* extend_high */
    case 156: case 157: case 158: case 159:     /* extmul */
        return v2(w, 149, v1(w, op - 156 + 135, a), v1(w, op - 156 + 135, b));
    case 188: case 189: case 190: case 191: return v2(w, 181, v1(w, op - 188 + 167, a), v1(w, op - 188 + 167, b));
    case 220: case 221: case 222: case 223:
        return v2(w, op < 222 ? JV_MULS32 : JV_MULU32, v1(w, op - 220 + 199, a), v1(w, op - 220 + 199, b));
    case 186: return v2(w, JV_HADD32, v2(w, 188, a, b), v2(w, 189, a, b));      /* dot; only missing on arm64 */
    case 192:
        t = v2(w, 217, vconst(w, 0, 0), a);
        return v2(w, 209, v2(w, 81, a, t), t);
    case 213:                                   /* i64x2.mul */
        t = v2(w, 206, v2(w, JV_MULU32, v2(w, 205, a, c32(w, 32)), b), v2(w, JV_MULU32, a, v2(w, 205, b, c32(w, 32))));
        return v2(w, 206, v2(w, JV_MULU32, a, b), v2(w, 203, t, c32(w, 32)));
    case 224: return v2(w, 78, a, vfill(w, 32, ~sign32));
    case 225: return v2(w, 81, a, vfill(w, 32, sign32));
    case 236: return v2(w, 78, a, vfill(w, 64, ~sign64));
    case 237: return v2(w, 81, a, vfill(w, 64, sign64));
    case 232: case 233: case 244: case 245:
        /* pmin and pmax differ from what is wanted for zeros, where they give one operand: both ways, joined; and for NaNs, where the sum is right */
        t = v2(w, op + 2, a, b);
        u = v2(w, op + 2, b, a);
        t = v2(w, op & 1 ? 78 : 80, t, u);
        return vpick(w, v2(w, op < 236 ? 228 : 240, a, b), t, v2(w, op < 236 ? JV_UNORD32 : JV_UNORD64, a, b));
    case 234: case 246: return vpick(w, b, a, v2(w, op == 234 ? 67 : 73, b, a));                            /* pmin; only missing on arm64 */
    case 235: case 247: return vpick(w, b, a, v2(w, op == 235 ? 67 : 73, a, b));
    case 248:                                   /* i32x4.trunc_sat_f32x4_s: a NaN becomes 0 first; 1 << 31 is turned round for large numbers */
        t = v2(w, 78, a, v2(w, 65, a, a));
        return v2(w, 81, v1(w, JV_CVT32, t), v2(w, 70, t, vfill(w, 32, 0x4f000000u)));
    case 249:                                   /* the same without a sign: in two halves */
        t = v2(w, 235, vconst(w, 0, 0), a);             /* a NaN and what is below 0 become 0 */
        s = v2(w, 70, t, vfill(w, 32, 0x4f000000u));
        u = v1(w, JV_CVT32, v2(w, 229, t, v2(w, 78, s, vfill(w, 32, 0x4f000000u))));
        u = v2(w, 81, u, v2(w, 78, s, vfill(w, 32, sign32)));
        return v2(w, 80, u, v2(w, 70, t, vfill(w, 32, 0x4f800000u)));
    case 251:                                   /* f32x4.convert_i32x4_u: both halves are exact, and the sum rounds once */
        t = v2(w, 230, v1(w, 250, v2(w, 173, a, c32(w, 16))), vfill(w, 32, 0x47800000u));
        return v2(w, 228, t, v1(w, 250, v2(w, 78, a, vfill(w, 32, 0xffff))));
    case 252:                                   /* i32x4.trunc_sat_f64x2_s_zero */
        t = v2(w, 78, a, v2(w, 71, a, a));
        return v1(w, JV_CVT64, v2(w, 246, t, vfill(w, 64, 0x41dfffffffc00000ull)));
    case 253:                                   /* without a sign: 2^52 more, and the number is in the lowest bits */
        t = v2(w, 246, v2(w, 247, vconst(w, 0, 0), a), vfill(w, 64, 0x41efffffffe00000ull));
        t = v2(w, 240, v1(w, 122, t), vfill(w, 64, 0x4330000000000000ull));
        return v2(w, JV_SWIZZLE, t, vconst(w, 0x0b0a090803020100ull, 0x8080808080808080ull));
    case 255:                                   /* f64x2.convert_low_i32x4_u: the same the other way */
        t = vfill(w, 64, 0x4330000000000000ull);
        return v2(w, 241, v2(w, 80, v1(w, 201, a), t), t);
    default:
        give_up(w, JWB_LARGE);                  /* not reached */
        return JN_NONE;
    }
}

/* i8x16.shuffle: each operand gives its bytes and zeros for the others. */
static uint32_t shuffle(W *w, uint32_t a, uint32_t b, const uint8_t *q)
{
    uint8_t m[2][16];
    uint32_t v[2], n = 0;
    uint64_t x[2];
    int i, k, used;

    for (k = 0; k < 2; k++) {
        for (i = 0, used = 0; i < 16; i++) {
            int here = q[i] >> 4 == k || (q[i] >> 4 == 1 - k && a == b && k == 0);

            if (a == b && k == 1)
                here = 0;
            m[k][i] = here ? q[i] & 15 : 0x80;
            used |= here;
        }
        if (!used)
            continue;
        memcpy(x, m[k], 16);
        v[n++] = v2(w, JV_SWIZZLE, k == 0 ? a : b, vconst(w, x[0], x[1]));
    }
    return n == 1 ? v[0] : v2(w, 80, v[0], v[1]);
}
#else
static uint32_t vlane(W *w, int op, int lane, uint32_t a, uint32_t b) { (void)w; (void)op; (void)lane; (void)a; (void)b; return JN_NONE; }
static uint32_t v2(W *w, int op, uint32_t a, uint32_t b) { return vlane(w, op, 0, a, b); }
static uint32_t v1(W *w, int op, uint32_t a) { return vlane(w, op, 0, a, JN_NONE); }
static uint32_t splat(W *w, int op, uint32_t a) { return vlane(w, op, 0, a, JN_NONE); }
static uint32_t vshift(W *w, int op, uint32_t a, uint32_t n) { return vlane(w, op, 0, a, n); }
static uint32_t vpick(W *w, uint32_t a, uint32_t b, uint32_t c) { (void)c; return vlane(w, 0, 0, a, b); }
static uint32_t shuffle(W *w, uint32_t a, uint32_t b, const uint8_t *q) { (void)q; return vlane(w, 0, 0, a, b); }
#endif

/* Loads and stores: whole, widened, one value in all lanes, one lane, the first lane with zeros behind it. */
static void simd_mem(W *w, int op)
{
    static const uint8_t kind[4] = { JWM_8U, JWM_16U, JWM_32, JWM_64 };
    static const uint8_t get[4] = { 22, 25, 27, 29 }, set[4] = { 23, 26, 28, 30 };
    static const uint8_t wider[6] = { 135, 137, 167, 169, 199, 201 };
    int log = op == 0 || op == 11 ? 4 : op <= 6 ? 3 : op <= 10 ? op - 7 : op >= 92 ? op - 90 : (op - 84) & 3, lane = 0;
    uint32_t off = memarg(w, (uint32_t)log, 0), a, v = JN_NONE;

    if (op >= 84 && op <= 91) {
        lane = (int)jw_u8(&w->r);
        if (!stopped(w) && lane >= 16 >> log)
            bad(w, "invalid lane index");
    }
    if (op == 11 || (op >= 84 && op <= 91))
        v = pop(w, JWT_V128);
    if (stopped(w))
        return;
    a = pop_index(w, &w->m->mems[w->mem], JWTR_MEMORY);
    if (stopped(w))
        return;
    if (op == 11) {
        store_at(w, a, off, v, JWM_V128, 4);
        return;
    }
    if (op >= 88 && op <= 91) {
        store_at(w, a, off, vlane(w, get[log], lane, v, JN_NONE), kind[log], log);
        return;
    }
    if (op == 0)
        v = load_at(w, a, off, R_VEC, JWM_V128, 4);
    else if (op <= 6)
        v = v1(w, wider[op - 1], load_at(w, a, off, R_VEC, JWM_F64, 3));
    else if (op <= 8)
        v = splat(w, op + 8, load_at(w, a, off, R_I32, kind[log], log));
    else if (op <= 10)
        v = splat(w, op + 10, load_at(w, a, off, op == 9 ? R_F32 : R_F64, op == 9 ? JWM_F32 : JWM_F64, log));
    else if (op <= 87)
        v = vlane(w, set[log], lane, v, load_at(w, a, off, log == 3 ? R_PTR : R_I32, kind[log], log));
    else
        v = load_at(w, a, off, R_VEC, op == 92 ? JWM_F32 : JWM_F64, log);
    put(w, JWT_V128, v);
}

static void simd(W *w)
{
    /* the plain operations the relaxed ones are; 0: more than one */
    static const uint8_t plain[] = { 14, 248, 249, 252, 253, 0, 0, 0, 0, 82, 82, 82, 82, 232, 233, 244, 245, 130, 0, 0 };
    static const uint8_t lane_t[7] = { JWT_I32, JWT_I32, JWT_I32, JWT_I64, JWT_F32, JWT_F64, 0 };
    uint32_t op = jw_u32(&w->r), a, b, c, more = 0;
    const uint8_t *q;
    uint64_t x[2];
    int i, t, lane;

    if (stopped(w))
        return;
    if (op <= 11 || (op >= 84 && op <= 93)) {
        simd_mem(w, (int)op);
        return;
    }
    if (op == JWO_V128_CONST || op == 13) {
        q = jw_take(&w->r, 16);
        if (q == NULL)
            return;
        if (op == JWO_V128_CONST) {
            memcpy(x, q, 16);
            put(w, JWT_V128, vconst(w, x[0], x[1]));
            return;
        }
        for (i = 0; i < 16; i++)
            if (q[i] >= 32) {
                bad(w, "invalid lane index");
                return;
            }
        b = pop(w, JWT_V128), a = pop(w, JWT_V128);
        put(w, JWT_V128, LIVE(w) ? shuffle(w, a, b, q) : JN_NONE);
        return;
    }
    if (op >= 15 && op <= 20) {
        a = pop(w, lane_t[op - 15]);
        put(w, JWT_V128, splat(w, (int)op, a));
        return;
    }
    if (op >= 21 && op <= 34) {
        /* bytes and 16-bit lanes are extracted with and without a sign */
        static const uint8_t of[14] = { 0, 0, 0, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5 }, count[6] = { 16, 8, 4, 2, 4, 2 };
        int k = of[op - 21], put_in = op == 23 || op == 26 || (op > 26 && !(op & 1));

        lane = (int)jw_u8(&w->r);
        t = lane_t[k];
        if (!stopped(w) && lane >= count[k])
            bad(w, "invalid lane index");
        if (put_in) {
            b = pop(w, t), a = pop(w, JWT_V128);
            put(w, JWT_V128, vlane(w, (int)op, lane, a, b));
            return;
        }
        a = pop(w, JWT_V128);
        if (op == 21 || op == 24)
            put(w, t, un(w, op == 21 ? JWU_SX8 : JWU_SX16, R_I32, vlane(w, (int)op + 1, lane, a, JN_NONE)));
        else
            put(w, t, vlane(w, (int)op, lane, a, JN_NONE));
        return;
    }
    if (op > JV_LAST || jw_vsig[op] == '.') {
        bad(w, "unknown opcode");
        return;
    }
    t = jw_vsig[op];
    if (op >= JV_SWIZZLE) {
        more = op;
        op = plain[op - JV_SWIZZLE];
    }
    c = t == 't' ? pop(w, JWT_V128) : JN_NONE;
    b = t == 's' ? pop(w, JWT_I32) : t == 'b' || t == 't' ? pop(w, JWT_V128) : JN_NONE;
    a = pop(w, JWT_V128);
    if (!LIVE(w) || stopped(w)) {
        put(w, t == 'i' ? JWT_I32 : JWT_V128, JN_NONE);
        return;
    }
    if (op != 0) {
        a = op == 82 ? vpick(w, a, b, c) : t == 's' ? vshift(w, (int)op, a, b) : v2(w, (int)op, a, b);
    } else if (more <= 0x108) {                 /* madd, nmadd: a * b + c, c - a * b */
        i = more > 0x106 ? 12 : 0;
        a = v2(w, 230 + i, a, b);
        a = more & 1 ? v2(w, 228 + i, a, c) : v2(w, 229 + i, c, a);
    } else {                                    /* the dot products of bytes with a sign, whose sums keep 16 bits */
        a = v2(w, JV_HADD16, v2(w, 156, a, b), v2(w, 157, a, b));
        if (more == JV_LAST)
            a = v2(w, 174, v1(w, 126, a), c);
    }
    put(w, t == 'i' ? JWT_I32 : JWT_V128, a);
}
