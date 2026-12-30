/*
 * WebAssembly: the instructions of the interpreter. Included by quickjs-wasm-interp.inc several times, with OP(name, code) meaning each time what
 * is wanted from the list: the numbers, the functions or cases, the table.
 *
 * pc[0] is the instruction, its operands are in the cells behind it. A letter in a name says where an operand is: S in a slot of the frame, R in the
 * register for its class, I in the instruction. D at the end: the result goes to a slot as well as to its register. Whoever changes the order inside
 * a family has to change the translator too, which counts in it.
 *
 * SAME(N, M): a member of a family that programs hardly ever need. M is used for it, which stores its result or reads its operand from a slot.
 */

/* the classes: w and u are integers of 32 and 64 bits, f and d floating-point numbers */
#define T_w             uint32_t
#define T_u             uint64_t
#define T_f             float
#define T_d             double
#define SL(F, i)        fp[pc[1].i].F
#define ACC_w           ((uint32_t)r)
#define ACC_u           r
#define ACC_f           f
#define ACC_d           d
#define IM_w            pc[1].k
#define IM_u            pc[2].u
#define IM_f            pc[1].g
#define IM_d            pc[2].fd
#define LEN_w           2
#define LEN_u           3
#define LEN_f           2
#define LEN_d           3
#define SET_w(e)        r = (uint32_t)(e)
#define SET_u(e)        r = (uint64_t)(e)
#define SET_f(e)        f = (float)(e)
#define SET_d(e)        d = (double)(e)
#define PUT_w(i)        fp[pc[1].i].u = r
#define PUT_u(i)        fp[pc[1].i].u = r
#define PUT_f(i)        fp[pc[1].i].f = f
#define PUT_d(i)        fp[pc[1].i].d = d

/* ---- arithmetic: a, b to c; with an immediate operand: a to b ---- */
#define BIN1(N, F, X, Y, P, e, L) OP(N, T_##F x = X; T_##F y = Y; P SET_##F(e); GO(L))
#define BIN2(N, F, X, Y, P, e, L, C) BIN1(N, F, X, Y, P, e, L) OP(N##D, T_##F x = X; T_##F y = Y; P SET_##F(e); PUT_##F(C); GO(L))
#define BINP(N, F, P, e) \
    BIN2(N##_SS, F, SL(F, a), SL(F, b), P, e, 2, c) BIN2(N##_RS, F, ACC_##F, SL(F, b), P, e, 2, c) BIN2(N##_SR, F, SL(F, a), ACC_##F, P, e, 2, c) \
    BIN2(N##_SI, F, SL(F, a), IM_##F, P, e, LEN_##F, b) BIN2(N##_RI, F, ACC_##F, IM_##F, P, e, LEN_##F, b)
#define BIN(N, F, e) BINP(N, F, , e)
/* always with a store */
#define BINR1(N, F, X, Y, P, e, L, C) SAME(N, N##D) OP(N##D, T_##F x = X; T_##F y = Y; P SET_##F(e); PUT_##F(C); GO(L))
#define BINR(N, F, P, e) \
    BINR1(N##_SS, F, SL(F, a), SL(F, b), P, e, 2, c) BINR1(N##_RS, F, ACC_##F, SL(F, b), P, e, 2, c) BINR1(N##_SR, F, SL(F, a), ACC_##F, P, e, 2, c) \
    BINR1(N##_SI, F, SL(F, a), IM_##F, P, e, LEN_##F, b) BINR1(N##_RI, F, ACC_##F, IM_##F, P, e, LEN_##F, b)
/* and never from the register, for what is slow enough: the translator sees it by RSD being SSD */
#define BINS(N, F, P, e) \
    BINR1(N##_SS, F, SL(F, a), SL(F, b), P, e, 2, c) SAME(N##_RS, N##_SSD) SAME(N##_RSD, N##_SSD) SAME(N##_SR, N##_SSD) SAME(N##_SRD, N##_SSD) \
    BINR1(N##_SI, F, SL(F, a), IM_##F, P, e, LEN_##F, b) SAME(N##_RI, N##_SID) SAME(N##_RID, N##_SID)
#define ZERO_T(k) if (unlikely(y == 0)) TRAP(k);
#define INTS(N, F, S, W, DIVIDE) \
    BIN(N##_ADD, F, x + y) \
    BIN(N##_SUB, F, x - y) \
    BIN(N##_MUL, F, x * y) \
    DIVIDE(N##_DIVS, F, ZERO_T(JWTR_DIV_ZERO) if (unlikely(y == (T_##F)-1 && x == (T_##F)1 << (W - 1))) TRAP(JWTR_DIV_OVER);, (S)x / (S)y) \
    DIVIDE(N##_DIVU, F, ZERO_T(JWTR_DIV_ZERO), x / y) \
    DIVIDE(N##_REMS, F, ZERO_T(JWTR_REM_ZERO), y == (T_##F)-1 ? 0 : (T_##F)((S)x % (S)y)) \
    DIVIDE(N##_REMU, F, ZERO_T(JWTR_REM_ZERO), x % y) \
    BIN(N##_AND, F, x & y) \
    BIN(N##_OR, F, x | y) \
    BIN(N##_XOR, F, x ^ y) \
    BIN(N##_SHL, F, x << (y & (W - 1))) \
    BIN(N##_SHRS, F, (S)x >> (y & (W - 1))) \
    BIN(N##_SHRU, F, x >> (y & (W - 1))) \
    BIN(N##_ROTL, F, x << (y & (W - 1)) | x >> (-y & (W - 1))) \
    BINR(N##_ROTR, F, , x >> (y & (W - 1)) | x << (-y & (W - 1)))
INTS(W, w, int32_t, 32, BINR)
/* two at once: b, or the register, with the number d, then with a; to c */
#define TWO1(N, X, e1, e2) \
    OP(N, uint32_t x = X; uint32_t y = (uint32_t)(int32_t)(int16_t)pc[1].d; x = (e1); y = SL(w, a); r = (e2); GO(2)) \
    OP(N##D, uint32_t x = X; uint32_t y = (uint32_t)(int32_t)(int16_t)pc[1].d; x = (e1); y = SL(w, a); r = (e2); PUT_w(c); GO(2))
#define TWO(N, e1, e2) TWO1(N##_S, SL(w, b), e1, e2) TWO1(N##_R, ACC_w, e1, e2)
#define TWOS(N, e1) TWO(N##ADD, e1, x + y) TWO(N##OR, e1, x | y) TWO(N##XOR, e1, x ^ y)
TWOS(W_AND, x & y)
TWOS(W_SHL, x << (y & 31))
TWOS(W_SHRU, x >> (y & 31))
TWOS(W_ROTL, x << (y & 31) | x >> (-y & 31))
INTS(U, u, int64_t, 64, BINS)
#define FLOATS(N, F) \
    BIN(N##_ADD, F, x + y) \
    BIN(N##_SUB, F, x - y) \
    BIN(N##_MUL, F, x * y) \
    BINR(N##_DIV, F, , x / y) \
    BINR(N##_MIN, F, , jw_minmax(x, y, 0)) \
    BINR(N##_MAX, F, , jw_minmax(x, y, 1))
FLOATS(F, f)
FLOATS(D, d)
#define CPYS(N, F, I, SIGN) OP(N, uint64_t x = (SL(I, a) & ~(SIGN)) | (SL(I, b) & (SIGN)); SL(u, c) = x; F = SL(F, c); GO(2))
CPYS(F_COPYSIGN, f, w, 0x80000000u)
CPYS(D_COPYSIGN, d, u, (uint64_t)1 << 63)

/* ---- one operand: a to c ---- */
#define UN2(N, F, G, X, P, e) OP(N, T_##F x = X; P SET_##G(e); GO(2)) OP(N##D, T_##F x = X; P SET_##G(e); PUT_##G(c); GO(2))
#define UNP(N, F, G, P, e) UN2(N##_S, F, G, SL(F, a), P, e) UN2(N##_R, F, G, ACC_##F, P, e)
#define UN(N, F, G, e) UNP(N, F, G, , e)
/* always from a slot and with a store */
#define UNRP(N, F, G, P, e) SAME(N##_S, N##_SD) OP(N##_SD, T_##F x = SL(F, a); P SET_##G(e); PUT_##G(c); GO(2)) SAME(N##_R, N##_SD) SAME(N##_RD, N##_SD)
#define UNR(N, F, G, e) UNRP(N, F, G, , e)
/* always with a store */
#define UNS(N, F, G, e) SAME(N##_S, N##_SD) OP(N##_SD, T_##F x = SL(F, a); SET_##G(e); PUT_##G(c); GO(2)) SAME(N##_R, N##_RD) OP(N##_RD, T_##F x = ACC_##F; SET_##G(e); PUT_##G(c); GO(2))
UN(W_CLZ, w, w, x == 0 ? 32 : __builtin_clz(x))
UNR(W_CTZ, w, w, x == 0 ? 32 : __builtin_ctz(x))
UNR(W_POP, w, w, __builtin_popcount(x))
UNR(U_CLZ, u, u, x == 0 ? 64 : __builtin_clzll(x))
UNR(U_CTZ, u, u, x == 0 ? 64 : __builtin_ctzll(x))
UNR(U_POP, u, u, __builtin_popcountll(x))
UN(W_SX8, w, w, (int32_t)(int8_t)x)
UN(W_SX16, w, w, (int32_t)(int16_t)x)
UNR(U_SX8, u, u, (int64_t)(int8_t)x)
UNR(U_SX16, u, u, (int64_t)(int16_t)x)
UN(U_SX32, w, u, (int64_t)(int32_t)x)
/* no reference to a function has the bits of the engine's null, and no other value is 0 */
UNR(ISNULL, u, w, x == 0 || x == (uint64_t)JS_NULL)
#define ROUND(N, F) \
    UNR(N##_CEIL, F, F, jw_ceil((double)x)) \
    UNR(N##_FLOOR, F, F, jw_floor((double)x)) \
    UNR(N##_TRUNC, F, F, jw_ftrunc((double)x)) \
    UNR(N##_NEAR, F, F, jw_near((double)x))
UN(F_ABS, f, f, jw_f32(jw_w32(x) & 0x7fffffffu))
UN(F_NEG, f, f, jw_f32(jw_w32(x) ^ 0x80000000u))
ROUND(F, f)
UNS(F_SQRT, f, f, jw_sqrtf(x))
UN(D_ABS, d, d, jw_f64(jw_w64(x) & ~((uint64_t)1 << 63)))
UN(D_NEG, d, d, jw_f64(jw_w64(x) ^ (uint64_t)1 << 63))
ROUND(D, d)
UNS(D_SQRT, d, d, jw_sqrt(x))
/* to integers; both ends are outside, and a NaN is as well */
#define F2I(N, F, G, lo, hi, e) UNRP(N, F, G, if (unlikely(!(x > (lo) && x < (hi)))) TRAP(JWTR_FLOAT);, e)
#define F2IS(N, F) \
    F2I(N##_TO_I32, F, w, -2147483649.0, 2147483648.0, (int32_t)x) \
    F2I(N##_TO_U32, F, w, -1.0, 4294967296.0, (uint32_t)(int64_t)x)
F2IS(F, f)
F2IS(D, d)
#define F2IL(N, F) \
    UNRP(N##_TO_I64, F, u, if (unlikely(!(x >= -(T_##F)9223372036854775808.0 && x < (T_##F)9223372036854775808.0))) TRAP(JWTR_FLOAT);, (int64_t)x) \
    F2I(N##_TO_U64, F, u, -1.0, 18446744073709551616.0, x < 0 ? 0 : (uint64_t)x)
F2IL(F, f)
F2IL(D, d)
/* the same with the nearest number instead of a trap */
#define SAT8(N, F) \
    UNR(N##_SAT_I32, F, w, jw_sat((double)x, 0)) \
    UNR(N##_SAT_U32, F, w, jw_sat((double)x, 1)) \
    UNR(N##_SAT_I64, F, u, jw_sat((double)x, 2)) \
    UNR(N##_SAT_U64, F, u, jw_sat((double)x, 3))
SAT8(F, f)
SAT8(D, d)
#define I2F(N, G) \
    UN(N##_OF_I32, w, G, (int32_t)x) \
    UNR(N##_OF_U32, w, G, x) \
    UN(N##_OF_I64, u, G, (int64_t)x) \
    UNR(N##_OF_U64, u, G, x)
I2F(F, f)
I2F(D, d)
UN(DEMOTE, d, f, x)
UN(PROMOTE, f, d, x)

/* ---- comparisons: a value, or a jump. The next one is the opposite of each at an even place ---- */
#define CMPV(N, F, e) \
    OP(N##_SS, T_##F x = SL(F, a); T_##F y = SL(F, b); r = (e); PUT_u(c); GO(2)) \
    OP(N##_RS, T_##F x = ACC_##F; T_##F y = SL(F, b); r = (e); PUT_u(c); GO(2)) \
    OP(N##_SR, T_##F x = SL(F, a); T_##F y = ACC_##F; r = (e); PUT_u(c); GO(2)) \
    OP(N##_SI, T_##F x = SL(F, a); T_##F y = IM_##F; r = (e); PUT_u(b); GO(LEN_##F)) \
    OP(N##_RI, T_##F x = ACC_##F; T_##F y = IM_##F; r = (e); PUT_u(b); GO(LEN_##F))
/* here the distance of the jump is where an immediate operand is elsewhere: that has a cell of its own */
#define IB_w            pc[2].x
#define IB_u            pc[2].u
#define IB_f            pc[2].ff
#define IB_d            pc[2].fd
#define CMPJ(N, F, e) \
    OP(N##_JSS, T_##F x = SL(F, a); T_##F y = SL(F, b); if (e) JUMP(pc[1].k); GO(2)) \
    OP(N##_JRS, T_##F x = ACC_##F; T_##F y = SL(F, b); if (e) JUMP(pc[1].k); GO(2)) \
    OP(N##_JSR, T_##F x = SL(F, a); T_##F y = ACC_##F; if (e) JUMP(pc[1].k); GO(2)) \
    OP(N##_JSI, T_##F x = SL(F, a); T_##F y = IB_##F; if (e) JUMP(pc[1].k); GO(3)) \
    OP(N##_JRI, T_##F x = ACC_##F; T_##F y = IB_##F; if (e) JUMP(pc[1].k); GO(3))
#define CMPI(C, N, F, S) C(N##_EQ, F, x == y) C(N##_NE, F, x != y) C(N##_LTS, F, (S)x < (S)y) C(N##_GES, F, (S)x >= (S)y) C(N##_LTU, F, x < y) C(N##_GEU, F, x >= y)
#define CMPF(C, N, F) C(N##_EQ, F, x == y) C(N##_NE, F, x != y) C(N##_LT, F, x < y) C(N##_NLT, F, !(x < y)) C(N##_LE, F, x <= y) C(N##_NLE, F, !(x <= y))
CMPI(CMPV, W, w, int32_t)
CMPI(CMPV, U, u, int64_t)
CMPF(CMPV, F, f)
CMPF(CMPV, D, d)
CMPI(CMPJ, W, w, int32_t)
CMPI(CMPJ, U, u, int64_t)
CMPF(CMPJ, F, f)
CMPF(CMPJ, D, d)
/* the end of a loop: a, plus the number pc[2].x, to b, compared with the slot or the number pc[2].y */
#define STEP1(N, Y, e) OP(N, uint32_t x = SL(w, a) + pc[2].x; uint32_t y; r = x; PUT_w(b); y = Y; if (e) JUMP(pc[1].k); GO(3))
#define STEP(N, F, e) STEP1(N##_STEP, fp[pc[2].y].w, e) STEP1(N##_STEPI, pc[2].y, e)
CMPI(STEP, W, w, int32_t)
/* a or b, to c, after a comparison of the slot d or the register with a slot or a number in the next cell */
#define CSEL1(N, F, X, Y, L, e) OP(N, T_##F x = X; T_##F y = Y; uint64_t p = SL(u, a); uint64_t q = SL(u, b); r = (e) ? p : q; PUT_u(c); GO(L))
#define CSEL(N, F, e) \
    CSEL1(N##_CSS, F, SL(F, d), fp[pc[2].x].F, 3, e) CSEL1(N##_CRS, F, ACC_##F, fp[pc[2].x].F, 3, e) \
    CSEL1(N##_CSI, F, SL(F, d), IB_##F, 3, e) CSEL1(N##_CRI, F, ACC_##F, IB_##F, 3, e)
CMPI(CSEL, W, w, int32_t)
CMPI(CSEL, U, u, int64_t)

/* ---- memory: the address a, the offset k ---- */
#define ADDR(X, n) uint64_t at = (uint64_t)(X) + pc[1].k; if (unlikely(at + (n) > size)) TRAP(JWTR_MEMORY)
#define LD2(N, T, F, X, L, to) \
    OP(N, T y; ADDR(X, sizeof(T)); memcpy(&y, mem + at, sizeof(T)); SET_##F((to)y); GO(L)) \
    OP(N##D, T y; ADDR(X, sizeof(T)); memcpy(&y, mem + at, sizeof(T)); SET_##F((to)y); PUT_##F(b); GO(L))
/* the address is a sum: of a slot and a number, or of a slot and another one that is moved to the left */
#define SUM_I           (SL(w, a) + pc[2].x)
#define SUM_X           (SL(w, a) + (fp[pc[2].a].w << pc[2].b))
#define LD(N, T, F, to) \
    LD2(N##_S, T, F, SL(w, a), 2, to) LD2(N##_R, T, F, ACC_w, 2, to) LD2(N##_I, T, F, SUM_I, 3, to) LD2(N##_X, T, F, SUM_X, 3, to)
/* those that extend a sign are rare: always with a store, and without a sum of two slots */
#define LDS2(N, T, F, X, L, to) SAME(N, N##D) OP(N##D, T y; ADDR(X, sizeof(T)); memcpy(&y, mem + at, sizeof(T)); SET_##F((to)y); PUT_##F(b); GO(L))
#define LDS(N, T, F, to) \
    LDS2(N##_S, T, F, SL(w, a), 2, to) LDS2(N##_R, T, F, ACC_w, 2, to) LDS2(N##_I, T, F, SUM_I, 3, to) SAME(N##_X, N##_SD) SAME(N##_XD, N##_SD)
LD(LD32, uint32_t, w, uint32_t)
LD(LD64, uint64_t, u, uint64_t)
LD(LDF, float, f, float)
LD(LDD, double, d, double)
LDS(LD8S, int8_t, w, int32_t)
LD(LD8U, uint8_t, w, uint32_t)
LDS(LD16S, int16_t, w, int32_t)
LD(LD16U, uint16_t, w, uint32_t)
LDS(LD8L, int8_t, u, int64_t)
LDS(LD16L, int16_t, u, int64_t)
LDS(LD32L, int32_t, u, int64_t)
/* the address is a slot or the register moved to the left */
#define LDY(N, T, F) LD2(N##_S, T, F, (SL(w, a) << pc[2].x), 3, T) LD2(N##_R, T, F, (ACC_w << pc[2].x), 3, T)
LDY(LDY32, uint32_t, w)
LDY(LDY64, uint64_t, u)
LDY(LDYF, float, f)
LDY(LDYD, double, d)
LDY(LDY16U, uint16_t, w)
/* x op the number at an address, x from slot c of the last cell */
#define LDO1(N, F, X, L, x_, op) \
    OP(N, T_##F x = fp[x_].F; T_##F y; ADDR(X, sizeof(y)); memcpy(&y, mem + at, sizeof(y)); SET_##F(x op y); GO(L)) \
    OP(N##D, T_##F x = fp[x_].F; T_##F y; ADDR(X, sizeof(y)); memcpy(&y, mem + at, sizeof(y)); SET_##F(x op y); PUT_##F(b); GO(L))
#define LDO(N, F, op) LDO1(N##_S, F, SL(w, a), 3, pc[2].y, op) LDO1(N##_I, F, SUM_I, 3, pc[2].y, op)
LDO(LDF_ADD, f, +)
LDO(LDF_SUB, f, -)
LDO(LDF_MUL, f, *)
LDO(LDD_ADD, d, +)
LDO(LDD_SUB, d, -)
LDO(LDD_MUL, d, *)
#define ST1(N, T, X, Y, L) OP(N, T y = (T)(Y); ADDR(X, sizeof(T)); memcpy(mem + at, &y, sizeof(T)); GO(L))
#define SIMM            ((uint64_t)(int64_t)(int16_t)pc[1].b)
#define ST(N, T) \
    ST1(N##_SS, T, SL(w, a), SL(u, b), 2) ST1(N##_RS, T, ACC_w, SL(u, b), 2) ST1(N##_SR, T, SL(w, a), r, 2) \
    ST1(N##_SI, T, SL(w, a), SIMM, 2) ST1(N##_RI, T, ACC_w, SIMM, 2) \
    ST1(N##_IS, T, SUM_I, SL(u, b), 3) ST1(N##_IR, T, SUM_I, r, 3) ST1(N##_II, T, SUM_I, SIMM, 3)
ST(ST8, uint8_t)
ST(ST16, uint16_t)
ST(ST32, uint32_t)
ST(ST64, uint64_t)
/* the sum of slot b or the register and a number */
ST1(ST32_SA, uint32_t, SL(w, a), SL(w, b) + pc[2].x, 3)
ST1(ST32_RA, uint32_t, SL(w, a), ACC_w + pc[2].x, 3)
ST1(STF_SR, float, SL(w, a), f, 2)
ST1(STF_RR, float, ACC_w, f, 2)
ST1(STF_IR, float, SUM_I, f, 3)
ST1(STD_SR, double, SL(w, a), d, 2)
ST1(STD_RR, double, ACC_w, d, 2)
ST1(STD_IR, double, SUM_I, d, 3)

/* ---- moving values: a to b ---- */
OP(COPY, SL(u, b) = SL(u, a); GO(2))
OP(COPY2, SL(u, b) = SL(u, a); SL(u, d) = SL(u, c); GO(2))
OP(COPYV, uint64_t x = SL(u, a); uint64_t y = fp[pc[1].a + 1].u; SL(u, b) = x; fp[pc[1].b + 1].u = y; GO(2))
/* slots with large numbers: x to y */
OP(FAR1, fp[pc[1].y].u = fp[pc[1].x].u; GO(2))
OP(FAR2, uint64_t x = fp[pc[1].x].u; uint64_t y = fp[pc[1].x + 1].u; fp[pc[1].y].u = x; fp[pc[1].y + 1].u = y; GO(2))
OP(PUTR, SL(u, b) = r; GO(2))
/* the lower half of a value */
OP(PUTW, SL(u, b) = (uint32_t)r; GO(2))
OP(COPYW, SL(u, b) = SL(w, a); GO(2))
OP(PUTF, SL(f, b) = f; GO(2))
OP(PUTD, SL(d, b) = d; GO(2))
OP(CONST32, SL(u, b) = pc[1].k; GO(2))
OP(CONSTS, SL(u, b) = (uint64_t)(int64_t)(int32_t)pc[1].k; GO(2))
/* two numbers: x to slot a, y to slot b */
OP(CONST2, SL(u, a) = pc[2].x; SL(u, b) = pc[2].y; GO(3))
OP(CONST64, SL(u, b) = pc[2].u; GO(3))
OP(NULLS, uint32_t i; for (i = 0; i < pc[1].y; i++) fp[pc[1].x + i].u = (uint64_t)JS_NULL; GO(2))
/* a or b, by d, to c */
OP(SEL_S, uint64_t x = SL(u, a); uint64_t y = SL(u, b); r = SL(w, d) != 0 ? x : y; PUT_u(c); GO(2))
OP(SEL_R, uint64_t x = SL(u, a); uint64_t y = SL(u, b); r = ACC_w != 0 ? x : y; PUT_u(c); GO(2))
/* globals: in the instance, or in a cell others can reach */
#define GLOBAL_OWN      ((uint8_t *)in + pc[1].k)
#define GLOBAL_CELL     (*(uint8_t **)(void *)((uint8_t *)in + pc[1].k))
#define GLOB(N, AT) \
    OP(N##_GET32, uint32_t y; memcpy(&y, AT, 4); r = y; PUT_u(b); GO(2)) \
    OP(N##_GET64, memcpy(&r, AT, 8); PUT_u(b); GO(2)) \
    OP(N##_GETV, uint8_t *at = AT; memcpy(&fp[pc[1].b], at, 16); GO(2)) \
    OP(N##_SETS, memcpy(AT, &fp[pc[1].b], 8); GO(2)) \
    OP(N##_SETR, memcpy(AT, &r, 8); GO(2)) \
    OP(N##_SETV, uint8_t *at = AT; memcpy(at, &fp[pc[1].b], 16); GO(2))
GLOB(GL, GLOBAL_OWN)
GLOB(GC, GLOBAL_CELL)
/* a global of the instance changed by a number, also to slot b; or set to slot a and a number. Programs move their stack this way. */
OP(GL_STEP, uint32_t y; memcpy(&y, GLOBAL_OWN, 4); r = y + pc[2].x; PUT_u(b); memcpy(GLOBAL_OWN, &r, 8); GO(3))
OP(GL_SETA, uint64_t y = SL(w, a) + pc[2].x; memcpy(GLOBAL_OWN, &y, 8); GO(3))

/* ---- what is done by a function: its operands from slot x on, the numbers in the instruction in the next cell. It may move the memory ---- */
OP(OTHER, jw_other(in, fp, pc); FRESH(); GO(3))
#if QJS_WASM_GC
COLD(GCOP, jw_gc_op(in, fp, pc); FRESH(); GO(3))
#endif
OP(MEMSIZE, r = size / JW_PAGE; PUT_u(b); GO(2))
/* a 64-bit address, index or size that needs more than 32 bits traps, or becomes the largest number of 32 bits */
OP(INDEX, if (unlikely(SL(u, a) >> 32 != 0)) { if (pc[1].k != 0) TRAP(pc[1].k); SL(u, a) = UINT32_MAX; } GO(2))
/* the next instruction is for the memory whose JWMemRef is at this place in the instance; behind it stands one for the first memory, which is at 0 */
OP(MEMORY, const JWMemRef *mr = (const JWMemRef *)(const void *)((const uint8_t *)in + pc[1].k); mem = mr->base; size = JW_SIZE(mr->size); GO(2))

/* ---- jumps ---- */
OP(JMP, JUMP(pc[1].k))
/* the same after a sum: a and a number to b */
OP(ADDJMP, r = SL(w, a) + pc[2].x; PUT_u(b); JUMP(pc[1].k))
/* the index is a slot or the register, and the number b */
#define SWITCH(N, X) OP(N, uint32_t i = X + (uint32_t)(int32_t)(int16_t)pc[1].b; uint32_t n = pc[1].k; pc += 1; i = i < n ? i : n; pc += i >> 1; JUMP(pc[1].h2[i & 1]))
SWITCH(TABLE, SL(w, a))
SWITCH(TABLE_R, ACC_w)
OP(UNREACH, TRAP(JWTR_UNREACHABLE))
COLD(POLL, jw_poll_loop(in, fp, pc); poll = JW_POLL_EVERY; FRESH(); GO(0))

/* ---- calls ---- */
/* The arguments are where the callee has its first slots. The cell in front of the place to return to says how far that is from the caller's. */
OP(CALL, r = (uintptr_t)jw_func(in, pc[2].y); pc += 3; TAIL(CALLANY))
OP(CALLP, const JWCell *to = pc[1].p; fp += pc[2].x; r = (uintptr_t)(pc + 3); pc = to; GO(0))
#define INDIRECT(sub, call) \
    const JWTabRef *tr = (const JWTabRef *)(void *)((uint8_t *)in + pc[1].k); \
    uint32_t i = SL(w, a); \
    JWFunc *g; \
    if (unlikely(i >= tr->n)) \
        TRAP(JWTR_TABLE); \
    g = (JWFunc *)(uintptr_t)tr->v[i]; \
    if (unlikely(g == NULL)) \
        TRAP(JWTR_CALL); \
    r = (uintptr_t)g; \
    if (unlikely(g->sig != *(const uint32_t *)(const void *)((const uint8_t *)in + pc[2].y))) \
        TAIL(sub); \
    call
OP(CALLI, INDIRECT(CALLSUB,
    if (likely(g->code == (const void *)js_wasm_interp && g->inst == in)) {
        const JWIFn *fn = ((const JWCodes *)in->own->m->code)->ifn[g->idx - in->own->m->nimpf];
        if (likely(fn != NULL)) {
            fp += pc[2].x;
            r = (uintptr_t)(pc + 3);
            pc = fn->code;
            GO(0);
        }
    })
    r = (uintptr_t)g; pc += 3; TAIL(CALLANY))
/* r: a function with another type, which may be a subtype */
#define CHECK_SUB() JW_HERE(in, fp, pc); jwh_CHECK_SIG(in, (JWFunc *)(uintptr_t)r, (pc[2].y - in->own->m->off_sigs) / 4)
COLD(CALLSUB, CHECK_SUB(); pc += 3; TAIL(CALLANY))
COLD(TCALLSUB, CHECK_SUB(); TAIL(TCALLANY))
/* the function in slot a */
COLD(CALLR, r = SL(u, a); if (r == 0) TRAP(JWTR_NULL); pc += 3; TAIL(CALLANY))
/* r: the function; pc: the place to return to */
COLD(CALLANY,
    JWFunc *g = (JWFunc *)(uintptr_t)r;
    JWSlot *a = fp + pc[-1].x;
    const JWCell *to = jw_reach(in, g, a, pc - 3);
    if (to == NULL) {
        FRESH();
        LOAD_ACCS(a);
        GO(0);
    }
    if (to == jw_thrown)
        TAIL(RAISED);
    CLEAR();
    r = (uintptr_t)pc;
    if (jw_origin(g)->inst != in) {
        a = jw_abroad(in, g, a, a, pc);
        r = (uintptr_t)&jw_back[1];
        in = jw_origin(g)->inst;
        mem = in->mem_base;
        size = JW_SIZE(in->mem_size);
    }
    fp = a;
    pc = to;
    GO(0))
/* The start of a function; r: the place to return to. The locals x to x + y are zero, the frame has pc[2].x slots, and r goes to pc[2].y. */
OP(ENTER0,
    if (unlikely((size_t)(lim - fp) < pc[2].x))
        TAIL(FULL);
    fp[pc[2].y].u = r;
    if (unlikely(--poll == 0))
        TAIL(POLLENTER);
    GO(3))
OP(ENTER,
    JWSlot *to = fp + pc[1].x;
    const JWSlot *end = to + pc[1].y;
    if (unlikely((size_t)(lim - fp) < pc[2].x))
        TAIL(FULL);
    fp[pc[2].y].u = r;
    /* four at a time, which most functions do once: a frame has room for three too many */
    do {
        to[0].u = 0;
        to[1].u = 0;
        to[2].u = 0;
        to[3].u = 0;
        __asm__ volatile("");
        to += 4;
    } while (unlikely(to < end));
    if (unlikely(--poll == 0))
        TAIL(POLLENTER);
    GO(3))
COLD(POLLENTER, jw_poll_at(in, fp + pc[2].x, fp, pc); poll = JW_POLL_EVERY; FRESH(); GO(3))
/* Return: the place to go on at is in slot x, where a result may go to. One result is in its register too when the caller goes on. */
#define RETURNS(N, ...) OP(N, const JWCell *to = fp[pc[1].x].p; __VA_ARGS__; pc = to; fp -= pc[-1].x; GO(0))
RETURNS(RET, )
RETURNS(RETR, fp[0].u = r)
RETURNS(RETF, fp[0].f = f)
RETURNS(RETD, fp[0].d = d)
RETURNS(RETSR, r = fp[pc[1].y].u; fp[0].u = r)
RETURNS(RETSF, f = fp[pc[1].y].f; fp[0].f = f)
RETURNS(RETSD, d = fp[pc[1].y].d; fp[0].d = d)
RETURNS(RETK, r = pc[2].u; fp[0].u = r)
RETURNS(RETN, memmove(fp, fp + pc[1].y, pc[2].u * 8))
/* Calls that return for their function: as above, but the arguments, pc[3].y slots, move to the start of the frame. Its cell is pc[3].x. */
OP(TCALL, r = (uintptr_t)jw_func(in, pc[2].y); TAIL(TCALLANY))
OP(TCALLP,
    uint32_t i;
    const JWSlot *a = fp + pc[2].x;
    r = fp[pc[3].x].u;
    for (i = 0; i < pc[3].y; i++)
        fp[i] = a[i];
    pc = pc[1].p;
    GO(0))
OP(TCALLI, INDIRECT(TCALLSUB, r = (uintptr_t)g; TAIL(TCALLANY)))
COLD(TCALLR, r = SL(u, a); if (r == 0) TRAP(JWTR_NULL); TAIL(TCALLANY))
COLD(TCALLANY,
    JWFunc *g = (JWFunc *)(uintptr_t)r;
    JWSlot *a = fp + pc[2].x;
    const JWCell *ret = fp[pc[3].x].p;
    JW_LEFT(in, fp, ret);
    const JWCell *to = jw_reach(in, g, a, pc);
    if (to == NULL) {
        memmove(fp, a, jw_words(g, 1) * sizeof(JWSlot));
        FRESH();
        LOAD_ACCS(fp);
        pc = ret;
        fp -= pc[-1].x;
        GO(0);
    }
    if (to == jw_thrown) {
        /* the frame of this function was gone when it was thrown */
        pc = ret;
        fp -= pc[-1].x;
        TAIL(RAISED);
    }
    CLEAR();
    r = (uintptr_t)ret;
    if (jw_origin(g)->inst == in || ret == &jw_back[1]) {
        memmove(fp, a, pc[3].y * sizeof(JWSlot));
    } else {
        fp = jw_abroad(in, g, a, fp, ret);
        r = (uintptr_t)&jw_back[1];
    }
    in = jw_origin(g)->inst;
    mem = in->mem_base;
    size = JW_SIZE(in->mem_size);
    pc = to;
    GO(0))
/* a function of another instance has returned: see jw_abroad */
COLD(BACK,
    JWSlot *a = fp - 3;
    JW_LEFT(in, fp, &jw_back[1]);
    in = a[0].in;
    pc = a[1].p;
    memmove(a, fp, a[2].u * sizeof(JWSlot));
    FRESH();
    LOAD_ACCS(a);
    fp = a - pc[-1].x;
    GO(0))
/* ---- exceptions ---- */
/* a new one with tag y and the values from slot x on; the one in slot x */
COLD(THROW, jw_throw_new(in, pc[1].y, &fp[pc[1].x].u, 1); pc += 2; TAIL(RAISED))
COLD(THROWREF, r = JWTR_RETHROW; if (fp[pc[1].x].u == 0) TAIL(TRAPPED); jw_throw_exn(in->own->ctx, fp[pc[1].x].u); pc += 2; TAIL(RAISED))
/* one was thrown by the instruction in front of pc */
COLD(RAISED,
    const JWCell *to = jw_catch(in, fp, pc);
    const JWStore *st = in->own->ctx->rt->wasm;
    in = st->cin;
    fp = st->cfp;
    pc = to;
    FRESH();
    GO(0))
/* the call from C is over */
OP(EXIT, return)
/* no room for the frame of a function that returns to r */
COLD(FULL, jw_full(in, fp, (const JWCell *)(uintptr_t)r))
COLD(TRAPPED, jw_trap_in(in, (uint32_t)r, fp, pc))

#if QJS_WASM_SIMD
/* ---- vectors ---- */
#define SLV(i)          jw_vget(&fp[pc[1].i])
#define ACCV            jw_vof(v)
#define SETV(e)         v = jw_vto(e)
#define PUTV(i)         memcpy(&fp[pc[1].i], &v, 16)
#define VB1(N, n, X, Y) OP(N, SETV(jw_vop(n, X, Y, 0)); GO(2)) OP(N##D, SETV(jw_vop(n, X, Y, 0)); PUTV(c); GO(2))
#define VHOT(n)         VB1(VH##n##_SS, n, SLV(a), SLV(b)) VB1(VH##n##_VS, n, ACCV, SLV(b)) VB1(VH##n##_SV, n, SLV(a), ACCV)
#define VCOLD(n)        OP(VB##n, SETV(jw_vop(n, SLV(a), SLV(b), 0)); PUTV(c); GO(2))
/* the first one may be in the register */
#define VNARROW(n)      VCOLD(n) OP(VB##n##_V, SETV(jw_vop(n, ACCV, SLV(b), 0)); PUTV(c); GO(2))
#define VUN(n)          OP(VU##n, JWQ x = SLV(a); SETV(jw_vop(n, x, x, 0)); PUTV(c); GO(2))
/* the distance is the slot b or the number b */
#define VSHIFT(n) \
    OP(VS##n##_S, JWQ x = SLV(a); SETV(jw_vop(n, x, x, SL(w, b))); PUTV(c); GO(2)) \
    OP(VS##n##_SI, JWQ x = SLV(a); SETV(jw_vop(n, x, x, pc[1].b)); PUTV(c); GO(2)) \
    OP(VS##n##_VI, JWQ x = ACCV; SETV(jw_vop(n, x, x, pc[1].b)); PUTV(c); GO(2))
#define VTEST(n)        OP(VI##n, JWQ x = SLV(a); r = jw_vtest(n, &x); PUT_u(c); GO(2))
JW_VHOT(VHOT)
JW_VCOLD(VCOLD)
JW_VNARROW(VNARROW)
JW_VUN(VUN)
JW_VSHIFT(VSHIFT)
JW_VTEST(VTEST)
/* three operands, a, b and c, to d */
OP(VBITSEL, SETV(jw_vbitsel(SLV(a), SLV(b), SLV(c))); PUTV(d); GO(2))
OP(VMADD4, SETV(jw_vop(228, jw_vop(230, SLV(a), SLV(b), 0), SLV(c), 0)); PUTV(d); GO(2))
OP(VNMADD4, SETV(jw_vop(229, SLV(c), jw_vop(230, SLV(a), SLV(b), 0), 0)); PUTV(d); GO(2))
OP(VMADD2, SETV(jw_vop(240, jw_vop(242, SLV(a), SLV(b), 0), SLV(c), 0)); PUTV(d); GO(2))
OP(VNMADD2, SETV(jw_vop(241, SLV(c), jw_vop(242, SLV(a), SLV(b), 0), 0)); PUTV(d); GO(2))
OP(VDOTADD, JWQ x = jw_vdot(SLV(a), SLV(b)); SETV(jw_vop(174, jw_vop(126, x, x, 0), SLV(c), 0)); PUTV(d); GO(2))
OP(VDOT, SETV(jw_vdot(SLV(a), SLV(b))); PUTV(c); GO(2))
OP(VSELECT, uint32_t i = SL(w, d) != 0 ? pc[1].a : pc[1].b; memcpy(&v, &fp[i], 16); PUTV(c); GO(2))
OP(VSHUFFLE, SETV(jw_vshuffle(SLV(a), SLV(b), (const uint8_t *)&pc[2])); PUTV(c); GO(4))
OP(VCONST, memcpy(&v, &pc[2], 16); PUTV(b); GO(4))
OP(PUTV, PUTV(b); GO(2))
/* the lane is the number b */
OP(VGET8S, JWQ x = SLV(a); SET_w((int32_t)x.sb[pc[1].b]); PUT_u(c); GO(2))
OP(VGET8U, JWQ x = SLV(a); r = x.b[pc[1].b]; PUT_u(c); GO(2))
OP(VGET16S, JWQ x = SLV(a); SET_w((int32_t)x.sh[pc[1].b]); PUT_u(c); GO(2))
OP(VGET16U, JWQ x = SLV(a); r = x.h[pc[1].b]; PUT_u(c); GO(2))
OP(VGET32, r = SLV(a).w[pc[1].b]; PUT_u(c); GO(2))
OP(VGET64, r = SLV(a).q[pc[1].b]; PUT_u(c); GO(2))
OP(VGETF, f = SLV(a).f[pc[1].b]; PUT_f(c); GO(2))
OP(VGETD, d = SLV(a).d[pc[1].b]; PUT_d(c); GO(2))
/* a with b in the lane d */
OP(VPUT8, JWQ x = SLV(a); x.b[pc[1].d] = (uint8_t)SL(u, b); SETV(x); PUTV(c); GO(2))
OP(VPUT16, JWQ x = SLV(a); x.h[pc[1].d] = (uint16_t)SL(u, b); SETV(x); PUTV(c); GO(2))
OP(VPUT32, JWQ x = SLV(a); x.w[pc[1].d] = SL(w, b); SETV(x); PUTV(c); GO(2))
OP(VPUT64, JWQ x = SLV(a); x.q[pc[1].d] = SL(u, b); SETV(x); PUTV(c); GO(2))
#define VSPLATS(N, F, G, T) \
    OP(N##_S, JWQ x; x.F = (T){ 0 } + (__typeof__(x.F[0]))SL(G, a); SETV(x); PUTV(c); GO(2)) \
    OP(N##_R, JWQ x; x.F = (T){ 0 } + (__typeof__(x.F[0]))ACC_##G; SETV(x); PUTV(c); GO(2))
VSPLATS(VSPLAT8, b, w, JWVu8)
VSPLATS(VSPLAT16, h, w, JWVu16)
VSPLATS(VSPLAT32, w, w, JWVu32)
VSPLATS(VSPLAT64, q, u, JWX)
OP(VSPLATF_S, float y = SL(f, a); JWQ x; x.f = (JWVf32){ y, y, y, y }; SETV(x); PUTV(c); GO(2))
OP(VSPLATF_R, JWQ x; x.f = (JWVf32){ f, f, f, f }; SETV(x); PUTV(c); GO(2))
OP(VSPLATD_S, double y = SL(d, a); JWQ x; x.d = (JWVf64){ y, y }; SETV(x); PUTV(c); GO(2))
OP(VSPLATD_R, JWQ x; x.d = (JWVf64){ d, d }; SETV(x); PUTV(c); GO(2))
/* memory; the first ones have the numbers of the format */
#define VLD2(N, n, X, L, e) \
    OP(N, JWQ x = { { 0 } }; ADDR(X, n); memcpy(&x, mem + at, n); SETV(e); GO(L)) \
    OP(N##D, JWQ x = { { 0 } }; ADDR(X, n); memcpy(&x, mem + at, n); SETV(e); PUTV(b); GO(L))
#define VLD(N, n, e) VLD2(N##_S, n, SL(w, a), 2, e) VLD2(N##_R, n, ACC_w, 2, e) VLD2(N##_I, n, SUM_I, 3, e) VLD2(N##_X, n, SUM_X, 3, e)
VLD(VLD0, 16, x)
#define VLD1(N, n, e) VLD2(N##_S, n, SL(w, a), 2, e) VLD2(N##_I, n, SUM_I, 3, e)
VLD1(VLD1, 8, jw_vop(135, x, x, 0))
VLD1(VLD2, 8, jw_vop(137, x, x, 0))
VLD1(VLD3, 8, jw_vop(167, x, x, 0))
VLD1(VLD4, 8, jw_vop(169, x, x, 0))
VLD1(VLD5, 8, jw_vop(199, x, x, 0))
VLD1(VLD6, 8, jw_vop(201, x, x, 0))
VLD1(VLD7, 1, jw_vfill(x, 1))
VLD1(VLD8, 2, jw_vfill(x, 2))
VLD1(VLD9, 4, jw_vfill(x, 4))
VLD1(VLD10, 8, jw_vfill(x, 8))
VLD1(VLD11, 4, x)
VLD1(VLD12, 8, x)
#define VST1(N, X, V) OP(N, JWQ x = V; ADDR(X, 16); memcpy(mem + at, &x, 16); GO(2))
VST1(VST_SS, SL(w, a), SLV(b))
VST1(VST_RS, ACC_w, SLV(b))
VST1(VST_SV, SL(w, a), ACCV)
VST1(VST_RV, ACC_w, ACCV)
/* one lane, at pc[2].x; the vector a load changes is b, its result goes to pc[2].y */
#define VLANE(N, F) \
    OP(VLL##N, JWQ x = SLV(b); ADDR(SL(w, a), N); memcpy((uint8_t *)&x + pc[2].x * N, mem + at, N); SETV(x); memcpy(&fp[pc[2].y], &v, 16); GO(3)) \
    OP(VSL##N, JWQ x = SLV(b); __typeof__(x.F[0]) y = x.F[pc[2].x]; ADDR(SL(w, a), N); memcpy(mem + at, &y, N); GO(3))
VLANE(1, b)
VLANE(2, h)
VLANE(4, w)
VLANE(8, q)
#endif

#if JS_ENABLE_DEBUGGER
/* These are the last ones, so that the others have the same numbers without them. */
/* in front of the instruction at byte x of the module; the operands end at slot y */
OP(STOP,
    JSContext *ctx = in->own->ctx;
    JWRun *q = ctx->rt->wasm->run;
    q->in = in;
    q->fp = fp;
    q->pc = pc + 1;
    if (unlikely(js_atomic_load_relaxed(&ctx->debug_trace_armed) || JW_TEST_ENV))
        TAIL(STOPPED);
    GO(2))
COLD(STOPPED,
    if (jw_stop(in, fp, pc)) {
        pc += 2;
        TAIL(RAISED);
    }
    FRESH();
    GO(2))
#endif
#undef T_w
#undef T_u
#undef T_f
#undef T_d
#undef ACCV
#undef ACC_d
#undef ACC_f
#undef ACC_u
#undef ACC_w
#undef ADDR
#undef BIN
#undef BIN1
#undef BIN2
#undef BINP
#undef BINR
#undef BINR1
#undef CMPF
#undef CMPI
#undef CMPJ
#undef CMPV
#undef CPYS
#undef F2I
#undef F2I64LO
#undef F2IL
#undef F2IS
#undef FLOATS
#undef GLOB
#undef GLOBAL_CELL
#undef GLOBAL_OWN
#undef I2F
#undef IB_d
#undef IB_f
#undef IB_u
#undef IB_w
#undef IM_d
#undef IM_f
#undef IM_u
#undef IM_w
#undef INDIRECT
#undef INTS
#undef LD
#undef LD2
#undef LEN_d
#undef LEN_f
#undef LEN_u
#undef LEN_w
#undef PUTV
#undef RETURNS
#undef ROUND
#undef SAT8
#undef SETV
#undef SL
#undef SLV
#undef ST
#undef ST1
#undef UN
#undef UN2
#undef UNP
#undef UNR
#undef UNRP
#undef VB1
#undef VCOLD
#undef VHOT
#undef VLANE
#undef VNARROW
#undef VLD
#undef VLD1
#undef VLD2
#undef VSHIFT
#undef VSPLATS
#undef VST1
#undef VTEST
#undef VUN
#undef ZERO_T
#undef TWO1
#undef TWO
#undef TWOS
#undef STEP1
#undef STEP
#undef CSEL1
#undef CSEL
#undef SUM_I
#undef SUM_X
#undef LDO1
#undef LDY
#undef SWITCH
#undef LDO
#undef SIMM
