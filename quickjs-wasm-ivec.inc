/*
 * WebAssembly: the operations on vectors in the interpreter. Included by quickjs-wasm-interp.inc.
 *
 * Every instruction has its operation built in, so the choice between them is made by the C compiler. Most operations are one or a few operators on
 * whole vectors; the others are loops over lanes. Only what every processor of the kind has may be used. The results are those of
 * quickjs-wasm-vec.inc, also where a relaxed operation could give another one.
 */

#define SAT(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))
/* all lanes at once, or one after the other */
#define ALL(F, e) { r.F = (__typeof__(r.F))(e); break; }
#define EACH(F, n, e) { for (i = 0; i < (n); i++) r.F[i] = (__typeof__(r.F[0]))(e); break; }
/* x where the mask is set, else y; all three have integer lanes of one size */
#define PICK(m, x, y) (((x) & (m)) | ((y) & ~(m)))

static inline JWQ jw_vget(const JWSlot *p)
{
    JWQ q;

    memcpy(&q, p, 16);
    return q;
}
static inline JWX jw_vto(JWQ q) { return q.q; }
static inline JWQ jw_vof(JWX v) { return (JWQ){ .q = v }; }

/* the lanes of `a` and `b` that memory has at `lanes`; 0 for one that is too large */
static __attribute__((noinline)) JWQ jw_vshuffle(JWQ a, JWQ b, const uint8_t *lanes)
{
    uint8_t all[256], to[16];
    JWQ r;
    int i;

    memcpy(all, &a, 16);
    memcpy(all + 16, &b, 16);
    for (i = 0; i < 16; i++)
        to[i] = lanes[i] < 32 ? all[lanes[i]] : 0;
    memcpy(&r, to, 16);
    return r;
}

/* Two vectors with lanes of 16 or 32 bits become one with half as wide ones; a number that does not fit becomes the nearest that does. */
static inline __attribute__((always_inline)) JWQ jw_vnarrow(JWQ a, JWQ b, int wide, int sign)
{
    JWQ r;

#ifdef __SSE2__
    if (!wide) {
        r.q = sign ? (JWX)_mm_packs_epi16((__m128i)a.q, (__m128i)b.q) : (JWX)_mm_packus_epi16((__m128i)a.q, (__m128i)b.q);
        return r;
    }
    if (!sign) {
        /* there is only the packing with a sign: move the range there and back */
        a.sw = PICK(a.sw > 0, a.sw, 0) - 32768;
        b.sw = PICK(b.sw > 0, b.sw, 0) - 32768;
    }
    r.q = (JWX)_mm_packs_epi32((__m128i)a.q, (__m128i)b.q);
    if (!sign)
        r.h ^= 0x8000;
    return r;
#else
    if (wide)
        r.q = sign ? (JWX)vcombine_s16(vqmovn_s32((int32x4_t)a.q), vqmovn_s32((int32x4_t)b.q)) :
                     (JWX)vcombine_u16(vqmovun_s32((int32x4_t)a.q), vqmovun_s32((int32x4_t)b.q));
    else
        r.q = sign ? (JWX)vcombine_s8(vqmovn_s16((int16x8_t)a.q), vqmovn_s16((int16x8_t)b.q)) :
                     (JWX)vcombine_u8(vqmovun_s16((int16x8_t)a.q), vqmovun_s16((int16x8_t)b.q));
    return r;
#endif
}

/* the lower or the upper half with lanes twice as wide: each one next to itself, then moved down */
#ifdef __SSE2__
#define TWICE(x, W, hi) ((hi) ? (JWX)_mm_unpackhi_epi##W((__m128i)(x), (__m128i)(x)) : (JWX)_mm_unpacklo_epi##W((__m128i)(x), (__m128i)(x)))
#else
#define TW_8 uint8x16_t
#define TW_16 uint16x8_t
#define TW_32 uint32x4_t
#define TWICE(x, W, hi) ((hi) ? (JWX)vzip2q_u##W((TW_##W)(x), (TW_##W)(x)) : (JWX)vzip1q_u##W((TW_##W)(x), (TW_##W)(x)))
#endif
#define WIDER(x, W, TO, hi) ((__typeof__(r.TO))TWICE((x).q, W, hi) >> W)

static inline JWQ jw_vmul16(JWQ a, JWQ b, int hi)
{
    JWQ r;

    r.sw = WIDER(a, 16, sw, hi) * WIDER(b, 16, sw, hi);
    return r;
}

/* The operations with one and two vectors, and shifts, whose distance is `n`. */
static inline __attribute__((always_inline)) JWQ jw_vop(uint32_t op, JWQ a, JWQ b, uint32_t n)
{
    JWQ r = { { 0 } }, m;
    int i;

#define CMP(op, S, U) \
    case op: ALL(U, a.U == b.U) \
    case op + 1: ALL(U, a.U != b.U) \
    case op + 2: ALL(U, a.S < b.S) \
    case op + 3: ALL(U, a.U < b.U) \
    case op + 4: ALL(U, a.S > b.S) \
    case op + 5: ALL(U, a.U > b.U) \
    case op + 6: ALL(U, a.S <= b.S) \
    case op + 7: ALL(U, a.U <= b.U) \
    case op + 8: ALL(U, a.S >= b.S) \
    case op + 9: ALL(U, a.U >= b.U)
#define FCMP(op, F, U) \
    case op: ALL(U, a.F == b.F) \
    case op + 1: ALL(U, a.F != b.F) \
    case op + 2: ALL(U, a.F < b.F) \
    case op + 3: ALL(U, a.F > b.F) \
    case op + 4: ALL(U, a.F <= b.F) \
    case op + 5: ALL(U, a.F >= b.F)
/* abs and neg; shifts; what bytes and 16-bit lanes have */
#define INT(op, S, U, W) \
    case op: m.S = (__typeof__(m.S))(a.S < 0); ALL(S, (a.S ^ m.S) - m.S) \
    case op + 1: ALL(U, 0 - a.U) \
    case op + 11: ALL(U, a.U << (__typeof__(a.U[0]))(n & (W - 1))) \
    case op + 12: ALL(S, a.S >> (__typeof__(a.S[0]))(n & (W - 1))) \
    case op + 13: ALL(U, a.U >> (__typeof__(a.U[0]))(n & (W - 1))) \
    case op + 14: ALL(U, a.U + b.U) \
    case op + 17: ALL(U, a.U - b.U)
#define MINMAX(op, S, U) \
    case op: m.U = (__typeof__(m.U))(a.S < b.S); ALL(U, PICK(m.U, a.U, b.U)) \
    case op + 1: m.U = (__typeof__(m.U))(a.U < b.U); ALL(U, PICK(m.U, a.U, b.U)) \
    case op + 2: m.U = (__typeof__(m.U))(a.S > b.S); ALL(U, PICK(m.U, a.U, b.U)) \
    case op + 3: m.U = (__typeof__(m.U))(a.U > b.U); ALL(U, PICK(m.U, a.U, b.U))
/* a sum that went over the end has another sign than both numbers, and is replaced by the end on their side */
#define SATS(op, S, U, W, MOST) \
    case op: r.U = a.U + b.U; m.S = (a.S ^ r.S) & (b.S ^ r.S); m.S = (__typeof__(m.S))(m.S < 0); ALL(S, PICK(m.S, (a.S >> (W - 1)) ^ MOST, r.S)) \
    case op + 1: r.U = a.U + b.U; m.U = (__typeof__(m.U))(r.U < a.U); ALL(U, r.U | m.U) \
    case op + 3: r.U = a.U - b.U; m.S = (a.S ^ b.S) & (a.S ^ r.S); m.S = (__typeof__(m.S))(m.S < 0); ALL(S, PICK(m.S, (a.S >> (W - 1)) ^ MOST, r.S)) \
    case op + 4: r.U = a.U - b.U; m.U = (__typeof__(m.U))(a.U >= b.U); ALL(U, r.U & m.U)
#define WIDEN(op, W, TO, TOU) \
    case op: ALL(TO, WIDER(a, W, TO, 0)) \
    case op + 1: ALL(TO, WIDER(a, W, TO, 1)) \
    case op + 2: ALL(TOU, WIDER(a, W, TOU, 0)) \
    case op + 3: ALL(TOU, WIDER(a, W, TOU, 1))
#define EXTMUL(op, W, TO, TOU) \
    case op: ALL(TO, WIDER(a, W, TO, 0) * WIDER(b, W, TO, 0)) \
    case op + 1: ALL(TO, WIDER(a, W, TO, 1) * WIDER(b, W, TO, 1)) \
    case op + 2: ALL(TOU, WIDER(a, W, TOU, 0) * WIDER(b, W, TOU, 0)) \
    case op + 3: ALL(TOU, WIDER(a, W, TOU, 1) * WIDER(b, W, TOU, 1))
/* The smaller of two equal numbers is the one with a sign, and a NaN on either side gives one. */
#define FMINMAX(F, U, C, J) \
    m.U = (__typeof__(m.U))(a.F C b.F); \
    r.U = PICK(m.U, a.U, b.U); \
    m.U = (__typeof__(m.U))(a.F == b.F); \
    r.U = PICK(m.U, a.U J b.U, r.U); \
    m.F = a.F + b.F; \
    b.U = (__typeof__(m.U))(m.F != m.F) & ((__typeof__(m.U))(a.F != a.F) | (__typeof__(m.U))(b.F != b.F)); \
    ALL(U, PICK(b.U, m.U, r.U))
#define FLOATV(op, F, U, SIGN, N, X) \
    case op: ALL(U, a.U & ~(SIGN)) \
    case op + 1: ALL(U, a.U ^ (SIGN)) \
    case op + 3: EACH(F, N, jw_sqrt##X(a.F[i])) \
    case op + 4: ALL(F, a.F + b.F) \
    case op + 5: ALL(F, a.F - b.F) \
    case op + 6: ALL(F, a.F * b.F) \
    case op + 7: ALL(F, a.F / b.F) \
    case op + 8: FMINMAX(F, U, <, |) \
    case op + 9: FMINMAX(F, U, >, &) \
    case op + 10: m.U = (__typeof__(m.U))(b.F < a.F); ALL(U, PICK(m.U, b.U, a.U)) \
    case op + 11: m.U = (__typeof__(m.U))(a.F < b.F); ALL(U, PICK(m.U, b.U, a.U))

    switch (op) {
    case 14: {
        uint8_t lanes[16];

        m.b = b.b | (JWVu8)(b.b > 15);              /* a lane there is none of */
        memcpy(lanes, &m, 16);
        return jw_vshuffle(a, r, lanes);
    }
    CMP(35, sb, b)
    CMP(45, sh, h)
    CMP(55, sw, w)
    FCMP(65, f, w)
    FCMP(71, d, q)
    case 77: ALL(q, ~a.q)
    case 78: ALL(q, a.q & b.q)
    case 79: ALL(q, a.q & ~b.q)
    case 80: ALL(q, a.q | b.q)
    case 81: ALL(q, a.q ^ b.q)
    case 94: EACH(f, 2, a.d[i])
    case 95: EACH(d, 2, a.f[i])
    INT(96, sb, b, 8)
    INT(128, sh, h, 16)
    INT(160, sw, w, 32)
    INT(192, sq, q, 64)
    SATS(111, sb, b, 8, 127)
    SATS(143, sh, h, 16, 32767)
    MINMAX(118, sb, b)
    MINMAX(150, sh, h)
    MINMAX(182, sw, w)
    case 101: return jw_vnarrow(a, b, 0, 1);
    case 102: return jw_vnarrow(a, b, 0, 0);
    case 133: return jw_vnarrow(a, b, 1, 1);
    case 134: return jw_vnarrow(a, b, 1, 0);
    WIDEN(135, 8, sh, h)
    WIDEN(167, 16, sw, w)
    WIDEN(199, 32, sq, q)
    EXTMUL(156, 8, sh, h)
    EXTMUL(188, 16, sw, w)
    EXTMUL(220, 32, sq, q)
    FLOATV(224, f, w, 0x80000000u, 4, f)
    FLOATV(236, d, q, (uint64_t)1 << 63, 2, )
    case 98:
        a.b = a.b - (a.b >> 1 & 0x55);
        a.b = (a.b & 0x33) + (a.b >> 2 & 0x33);
        ALL(b, (a.b + (a.b >> 4)) & 0x0f)
    case 103: EACH(f, 4, jw_ceil(a.f[i]))
    case 104: EACH(f, 4, jw_floor(a.f[i]))
    case 105: EACH(f, 4, jw_ftrunc(a.f[i]))
    case 106: EACH(f, 4, jw_near(a.f[i]))
    case 116: EACH(d, 2, jw_ceil(a.d[i]))
    case 117: EACH(d, 2, jw_floor(a.d[i]))
    case 122: EACH(d, 2, jw_ftrunc(a.d[i]))
    case 148: EACH(d, 2, jw_near(a.d[i]))
    /* the middle of two numbers, without the bit that would not fit */
    case 123: ALL(b, (a.b | b.b) - ((a.b ^ b.b) >> 1))
    case 155: ALL(h, (a.h | b.h) - ((a.h ^ b.h) >> 1))
    case 124: ALL(sh, ((__typeof__(r.sh))(a.h << 8) >> 8) + (a.sh >> 8))
    case 125: ALL(h, (a.h & 0xff) + (a.h >> 8))
    case 126: ALL(sw, ((__typeof__(r.sw))(a.w << 16) >> 16) + (a.sw >> 16))
    case 127: ALL(w, (a.w & 0xffff) + (a.w >> 16))
    case 130: {
        JWQ lo = jw_vmul16(a, b, 0), hi = jw_vmul16(a, b, 1);

        lo.sw = (lo.sw + 0x4000) >> 15;
        hi.sw = (hi.sw + 0x4000) >> 15;
        return jw_vnarrow(lo, hi, 1, 1);
    }
    case 149: ALL(h, a.h * b.h)
    case 181: ALL(w, a.w * b.w)
    case 213: ALL(q, a.q * b.q)
#ifdef __SSE2__
    case 186: ALL(q, _mm_madd_epi16((__m128i)a.q, (__m128i)b.q))
#else
    case 186:
        ALL(w, (a.w >> 16 | -(a.w >> 31) << 16) * (b.w >> 16 | -(b.w >> 31) << 16) +
               (__typeof__(r.w))((__typeof__(r.sw))(a.w << 16) >> 16) * (__typeof__(r.w))((__typeof__(r.sw))(b.w << 16) >> 16))
#endif
    case 214: ALL(q, a.q == b.q)
    case 215: ALL(q, a.q != b.q)
    case 216: ALL(q, a.sq < b.sq)
    case 217: ALL(q, a.sq > b.sq)
    case 218: ALL(q, a.sq <= b.sq)
    case 219: ALL(q, a.sq >= b.sq)
#ifdef __SSE2__
    /* the processor gives 0x80000000 for what does not fit: the bits are turned around above the range, and cleared for a NaN */
    case 248: ALL(w, ((__typeof__(r.w))_mm_cvttps_epi32((__m128)a.f) ^ (__typeof__(r.w))(a.f >= 2147483648.0f)) & (__typeof__(r.w))(a.f == a.f))
#else
    case 248: EACH(w, 4, jw_sat(a.f[i], 0))
#endif
    case 249: EACH(w, 4, jw_sat(a.f[i], 1))
#ifdef __SSE2__
    case 250: ALL(f, _mm_cvtepi32_ps((__m128i)a.q))
#else
    case 250: EACH(f, 4, a.sw[i])
#endif
    case 251: EACH(f, 4, a.w[i])
    case 252: EACH(w, 2, jw_sat(a.d[i], 0))
    case 253: EACH(w, 2, jw_sat(a.d[i], 1))
    case 254: EACH(d, 2, a.sw[i])
    default: EACH(d, 2, a.w[i])
    }
#undef CMP
#undef FCMP
#undef INT
#undef MINMAX
#undef SATS
#undef TWICE
#undef TW_8
#undef TW_16
#undef TW_32
#undef WIDER
#undef WIDEN
#undef EXTMUL
#undef FMINMAX
#undef FLOATV
    return r;
}

/* any_true, all_true and bitmask: the numbers of the last two repeat every 32 */
static inline __attribute__((always_inline)) uint32_t jw_vtest(uint32_t op, const JWQ *a)
{
    JWQ m;
    uint32_t r = 0;
    int i;

    switch (op) {
    case 83: return (a->q[0] | a->q[1]) != 0;
    case 99: m.b = (JWVu8)(a->b == 0); break;
    case 131: m.h = (JWVu16)(a->h == 0); break;
    case 163: m.w = (JWVu32)(a->w == 0); break;
    case 195: m.q = (JWX)(a->q == 0); break;
#ifdef __SSE2__
    case 100: return (uint32_t)_mm_movemask_epi8((__m128i)a->q);
    case 132: return (uint32_t)_mm_movemask_epi8(_mm_packs_epi16((__m128i)a->q, _mm_setzero_si128()));
    case 164: return (uint32_t)_mm_movemask_ps((__m128)a->f);
    default: return (uint32_t)_mm_movemask_pd((__m128d)a->d);
#else
    default: {
        uint32_t size = 1u << ((op - 100) / 32);

        for (i = 0; i < (int)(16 / size); i++)
            r |= (uint32_t)(a->b[(uint32_t)i * size + size - 1] >> 7) << i;
        return r;
    }
#endif
    }
    (void)r;
    (void)i;
    return (m.q[0] | m.q[1]) == 0;
}

/* every lane of `n` bytes as the first one */
static inline __attribute__((always_inline)) JWQ jw_vfill(JWQ x, int n)
{
    switch (n) {
    case 1: x.b = (JWVu8){ 0 } + x.b[0]; break;
    case 2: x.h = (JWVu16){ 0 } + x.h[0]; break;
    case 4: x.w = (JWVu32){ 0 } + x.w[0]; break;
    default: x.q = (JWX){ 0 } + x.q[0]; break;
    }
    return x;
}
static inline JWQ jw_vbitsel(JWQ a, JWQ b, JWQ m)
{
    m.q = PICK(m.q, a.q, b.q);
    return m;
}
/* products of bytes, two neighbours added up */
static inline JWQ jw_vdot(JWQ a, JWQ b)
{
    JWQ r;

    r.h = (JWVu16)((a.sh >> 8) * (b.sh >> 8)) + (JWVu16)(((JWVs16)(a.h << 8) >> 8) * ((JWVs16)(b.h << 8) >> 8));
    return r;
}
#undef SAT
#undef ALL
#undef EACH
#undef PICK

/* The numbers of the operations, by what they take. */
/* two vectors, either of which may be in the register */
#define JW_VHOT(X) \
    X(78) X(80) X(81) X(110) X(113) X(142) X(145) X(149) X(174) X(177) X(181) X(206) X(209) X(228) X(229) X(230) X(231) X(240) X(241) X(242) \
    X(243)
/* two vectors */
#define JW_VCOLD(X) \
    X(14) X(35) X(36) X(37) X(38) X(39) X(40) X(41) X(42) X(43) X(44) X(45) X(46) X(47) X(48) X(49) X(50) X(51) X(52) X(53) \
    X(54) X(55) X(56) X(57) X(58) X(59) X(60) X(61) X(62) X(63) X(64) X(65) X(66) X(67) X(68) X(69) X(70) X(71) X(72) X(73) \
    X(74) X(75) X(76) X(79) X(111) X(112) X(114) X(115) X(118) X(119) X(120) X(121) X(123) X(130) X(143) X(144) \
    X(146) X(147) X(150) X(151) X(152) X(153) X(155) X(156) X(157) X(158) X(159) X(182) X(183) X(184) X(185) X(186) X(188) X(189) X(190) X(191) \
    X(213) X(214) X(215) X(216) X(217) X(218) X(219) X(220) X(221) X(222) X(223) X(232) X(233) X(234) X(235) X(244) X(245) X(246) X(247)
/* two vectors made one with lanes of half the size, which mostly comes just after a shift */
#define JW_VNARROW(X) X(101) X(102) X(133) X(134)
/* one vector */
#define JW_VUN(X) \
    X(77) X(94) X(95) X(96) X(97) X(98) X(103) X(104) X(105) X(106) X(116) X(117) X(122) X(124) X(125) X(126) X(127) X(128) X(129) X(135) \
    X(136) X(137) X(138) X(148) X(160) X(161) X(167) X(168) X(169) X(170) X(192) X(193) X(199) X(200) X(201) X(202) X(224) X(225) X(227) X(236) \
    X(237) X(239) X(248) X(249) X(250) X(251) X(252) X(253) X(254) X(255)
/* a vector and a distance */
#define JW_VSHIFT(X) \
    X(107) X(108) X(109) X(139) X(140) X(141) X(171) X(172) X(173) X(203) X(204) X(205)
/* a vector; the result is an integer */
#define JW_VTEST(X) \
    X(83) X(99) X(100) X(131) X(132) X(163) X(164) X(195) X(196)
