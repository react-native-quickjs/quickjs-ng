/*
 * JIT for the register VM: what machine code does with an object, a function, an array or a shape.
 *
 * The lowering has no other knowledge of where an object keeps its shape, flags, class, count and properties, or of how they are stored: that is
 * here, with the offsets of JJLayout. `o` is a register with the address of an object, `s` one with what ob_shape gave, `c` one with the block of an
 * object that is being made.
 */
#define OB(l) JAsm *A = &(l)->A; const JJLayout *lay = (l)->lay

/* The block of an object starts this much before it */
#define OB_BLOCK 8

/* ---- shapes ---- */

#define OB_SHAPE_SIZE (lay->shape32 ? JSZ_32 : JSZ_64)
static inline void ob_shape(L *l, int d, int o) { OB(l); ja_ld(A, OB_SHAPE_SIZE, d, o, lay->off_shape); }
static inline void ob_set_shape(L *l, int o, int s) { OB(l); ja_st(A, OB_SHAPE_SIZE, s, o, lay->off_shape); }
/* A field of a shape */
static inline void sh_ld(L *l, int size, int d, int s, int32_t off) { ja_ld(&l->A, size, d, s, off); }

/* Whether the object has shape `sh`: the condition EQ. */
static void ob_shape_is(L *l, int o, const void *sh)
{
    OB(l);
#if JJ_X64
    if (lay->shape32 && !l->g->in->link) {
        ja_cmpmi32(A, o, lay->off_shape, (int32_t)(uint32_t)(uintptr_t)sh);
        return;
    }
    load_const(l, JR_S1, (uint64_t)(uintptr_t)sh, 0);
    if (lay->shape32)
        ja_cmpm32(A, JR_S1, o, lay->off_shape);
    else
        ja_cmpm64(A, JR_S1, o, lay->off_shape);
#else
    ja_ld(A, OB_SHAPE_SIZE, JR_S0, o, lay->off_shape);
    cmp_const(l, JR_S0, (uint64_t)(uintptr_t)sh);
#endif
}

/* ---- properties and elements ---- */

/* The address of an array's first element */
static inline void ob_elems(L *l, int d, int o) { OB(l); ja_ld(A, JSZ_64, d, o, lay->off_arr_values); }
/* What JJ_OFF of the property's place `off` counts from: the object or the address in it */
static inline void ob_props(L *l, int d, int o, uint32_t off)
{
    OB(l);

    if (off & JJ_AWAY)
        ja_ld(A, JSZ_64, d, o, off & JJ_AWAY_FN ? lay->off_func_props : lay->off_fields);
    else if (d != o)
        ja_mov(A, d, o);
}

/* ---- the class, the flags and the kind of array ---- */

static inline void ob_class(L *l, int d, int o) { OB(l); ja_ld(A, JSZ_16, d, o, lay->off_class); }
static inline void ob_flags(L *l, int d, int o) { OB(l); ja_ld(A, JSZ_16, d, o, lay->off_flags); }
static inline void ob_kind(L *l, int d, int o) { OB(l); ja_ld(A, JSZ_8, d, o, lay->off_arr_kind); }
/* NE: the object has one of these flags */
static inline void ob_test(L *l, int o, uint32_t flags) { OB(l); ja_testi(A, JSZ_16, o, lay->off_flags, flags); }
static inline void ob_test_fast(L *l, int o) { OB(l); ja_testi(A, JSZ_8, o, lay->off_fast_byte, lay->fast_mask); }

/* Whether it is an array with its length inside: the condition B. The flags, with the room above them, and the class are one word. */
static void ob_has_length(L *l, int o)
{
    OB(l);

    ja_ld(A, JSZ_32, JR_S0, o, lay->off_flags);
    ja_opi(A, JA_SUB, 0, JR_S0, JR_S0, (int32_t)((uint32_t)lay->cls_array << 16 | lay->flags_watched * 2));
    ja_cmpi(A, 0, JR_S0, (int32_t)(0x10000 - lay->flags_watched * 2));
}

/* Whether the object is an array with elements of the usual kind: the condition EQ. The class, the array's kind (without the top two bits, which mark an
   object of the nursery and one that outlived it) and the fast bit are in one word. */
static void ob_is_array(L *l, int o)
{
    OB(l);
    int up = 8 * (lay->off_class - lay->off_flags);

    ja_ld(A, JSZ_64, JR_S0, o, lay->off_flags);
    ja_movi(A, JR_S1, (uint64_t)0xffff << up | (uint64_t)0x3f << (8 * (lay->off_arr_kind - lay->off_flags)) | lay->fast_mask);
    ja_op(A, JA_AND, 1, JR_S0, JR_S0, JR_S1);
    cmp_const(l, JR_S0, (uint64_t)lay->cls_array << up | lay->fast_mask);
}

/* ---- the count: of anything with a header, not only of objects ---- */

static inline void rc_ld(L *l, int d, int o) { OB(l); ja_ld(A, JSZ_32, d, o, lay->off_rc); }
static inline void rc_st(L *l, int o, int v) { OB(l); ja_st(A, JSZ_32, v, o, lay->off_rc); }
static inline void rc_cmp(L *l, int o, int32_t k) { OB(l); ja_cmpmi32(A, o, lay->off_rc, k); }
static inline void rc_add(L *l, int o, int32_t k) { OB(l); ja_addm32(A, o, lay->off_rc, k); }
/* One more, or one less with `down`; the flags are those of the result */
#if JJ_X64
static inline void rc_step(L *l, int o, int down) { OB(l); ja_stepm32(A, o, lay->off_rc, down); }
#endif
/* The byte of the header with the mark of an object that waits for the collector */
static inline void ob_parked(L *l, int d, int o) { OB(l); ja_ld(A, JSZ_8, d, o, lay->off_parked); }
static inline void ob_test_parked(L *l, int o) { OB(l); ja_testi(A, JSZ_8, o, lay->off_parked, lay->parked_bit); }

/* ---- a new object ---- */

static inline void cell_word(L *l, int c, int v) { OB(l); ja_st(A, JSZ_64, v, c, OB_BLOCK + lay->off_flagword); }
static inline void cell_shape(L *l, int c, int s) { OB(l); ja_st(A, OB_SHAPE_SIZE, s, c, OB_BLOCK + lay->off_shape); }
#undef OB
