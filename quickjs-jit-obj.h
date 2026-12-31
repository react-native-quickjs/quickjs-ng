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
static inline void ob_shape(L *l, int d, int o)
{
    OB(l);

    ja_ld(A, OB_SHAPE_SIZE, d, o, lay->off_shape);
    if (lay->one_head)
        ja_opi(A, JA_AND, 0, d, d, (int32_t)lay->shape_mask);
}
/* Of an object without any of the flags. Takes the first scratch register. */
static void ob_set_shape(L *l, int o, uint64_t sh)
{
    OB(l);

    if (lay->one_head) {
        ja_ld(A, JSZ_32, JR_S0, o, lay->off_shape);
        ja_opi(A, JA_AND, 0, JR_S0, JR_S0, (int32_t)0xc0000000u);       /* what it is, and whether it was noted */
        ja_opi(A, JA_OR, 0, JR_S0, JR_S0, (int32_t)(uint32_t)sh);
    } else {
        load_const(l, JR_S0, sh, 1);
    }
    ja_st(A, OB_SHAPE_SIZE, JR_S0, o, lay->off_shape);
}
/* A field of a shape */
static inline void sh_ld(L *l, int size, int d, int s, int32_t off) { ja_ld(&l->A, size, d, s, off); }

/* Whether the object has shape `sh`: the condition EQ. */
static void ob_shape_is(L *l, int o, const void *sh)
{
    OB(l);
    if (lay->one_head) {
        /* most objects have no flags: the whole word is compared first */
        uint32_t ok = ja_label(A);
        int d = o == JR_S0 ? JR_S1 : JR_S0;

#if JJ_X64
        if (!l->g->in->link) {
            ja_cmpmi32(A, o, lay->off_shape, (int32_t)((uint32_t)(uintptr_t)sh | 0x80000000u));
            ja_jcc(A, JCC_EQ, ok);
            ob_shape(l, d, o);
            ja_cmpi(A, 0, d, (int32_t)(uint32_t)(uintptr_t)sh);
            ja_bind(A, ok);
            return;
        }
#endif
        ob_shape(l, JR_S0, o);
        cmp_const(l, JR_S0, (uint64_t)(uintptr_t)sh);
        ja_bind(A, ok);
        return;
    }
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

static inline void ob_class(L *l, int d, int o)
{
    OB(l);

    if (lay->small_head) {
        ob_shape(l, d, o);
        o = d;
    }
    ja_ld(A, JSZ_16, d, o, lay->off_class);
}
static inline void ob_flags(L *l, int d, int o) { OB(l); ja_ld(A, JSZ_16, d, o, lay->off_flags); }
static inline void ob_kind(L *l, int d, int o)
{
    OB(l);

    if (lay->small_head)
        ja_movi(A, d, 0);
    else
        ja_ld(A, JSZ_8, d, o, lay->off_arr_kind);
}
static inline void rc_ld(L *l, int d, int o) { OB(l); ja_ld(A, JSZ_32, d, o, lay->off_rc); }
#define OB_IS_ARRAY 0x2000      /* JSObject.is_array */
/* NE: the object has one of these flags */
static inline void ob_test(L *l, int o, uint32_t flags) { OB(l); ja_testi(A, JSZ_16, o, lay->off_flags, flags); }
/* NE: it calls itself undefined. Takes the first scratch register. */
static inline void ob_test_dda(L *l, int o)
{
    OB(l);

    if (!lay->one_head) {
        ob_test(l, o, lay->flag_dda);
        return;
    }
    ob_shape(l, JR_S0, o);
    ja_testi(A, JSZ_8, JR_S0, lay->off_shape_dda, 0xff);
}
/* With QJS_ONE_HEAD, B: the block of the plain object has no room for `n` fields. Takes both scratch registers. */
static void ob_room(L *l, int o, uint32_t n)
{
    OB(l);
    uint32_t old = ja_label(A), known = ja_label(A);

    /* by the address, not the count: an object that was made old where it was is still in its chunk */
    ja_opi(A, JA_SHR, 1, JR_S1, o, 30);
    ja_cmpi(A, 0, JR_S1, (int32_t)lay->y_region);
    ja_jcc(A, JCC_NE, old);
    ja_opi(A, JA_AND, 1, JR_S1, o, -65536);
    ja_ld(A, JSZ_32, JR_S1, JR_S1, lay->off_chunk_stride);
    ja_jmp(A, known);
    ja_bind(A, old);
    ja_opi(A, JA_SUB, 1, JR_S1, o, OB_BLOCK);
    ja_opi(A, JA_AND, 1, JR_S1, JR_S1, -4096);
    ja_ld(A, JSZ_16, JR_S1, JR_S1, lay->off_page_block);
    ja_bind(A, known);
    ja_cmpi(A, 0, JR_S1, (int32_t)(OB_BLOCK + 8 * n));
}
static inline void ob_test_fast(L *l, int o) { OB(l); ja_testi(A, JSZ_8, o, lay->off_fast_byte, lay->fast_mask); }

/* Whether it is an array with its length inside: the condition B. The flags, with the room above them, and the class are one word. */
static void ob_has_length(L *l, int o)
{
    OB(l);

    if (lay->one_head) {
        /* the class is that of an array, and the lowest bit of the place of the properties is not set */
        ob_shape(l, JR_S0, o);
        ja_ld(A, JSZ_16, JR_S1, JR_S0, lay->off_class);
        ja_ld(A, JSZ_16, JR_S0, JR_S0, lay->off_shape_at);
        ja_opi(A, JA_XOR, 0, JR_S1, JR_S1, lay->cls_array);
        ja_opi(A, JA_AND, 0, JR_S0, JR_S0, 1);
        ja_op(A, JA_OR, 0, JR_S0, JR_S0, JR_S1);
        ja_cmpi(A, 0, JR_S0, 1);
        return;
    }
    if (lay->small_head) {
        /* the lowest bit of the place of the properties says that they are not inside */
        ja_ld(A, JSZ_16, JR_S1, o, lay->off_flags);
        ja_ld(A, JSZ_32, JR_S0, o, lay->off_shape);
        ja_ld(A, JSZ_16, JR_S0, JR_S0, lay->off_shape_at);
        ja_opi(A, JA_AND, 0, JR_S1, JR_S1, OB_IS_ARRAY);
        ja_opi(A, JA_AND, 0, JR_S0, JR_S0, 1);
        ja_opi(A, JA_SHL, 0, JR_S0, JR_S0, __builtin_ctz(OB_IS_ARRAY));
        ja_cmp(A, 0, JR_S0, JR_S1);
        return;
    }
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

    if (lay->one_head) {
        uint32_t ok = ja_label(A);

#if JJ_X64
        if (!l->g->in->link) {
            ja_cmpmi32(A, o, lay->off_shape, (int32_t)lay->arr_head);
            ja_jcc(A, JCC_EQ, ok);
        }
#endif
        ja_ld(A, JSZ_32, JR_S0, o, lay->off_shape);
        ja_opi(A, JA_AND, 0, JR_S1, JR_S0, (int32_t)lay->shape_mask);
        ja_opi(A, JA_AND, 0, JR_S0, JR_S0, lay->fast_mask);
        ja_ld(A, JSZ_16, JR_S1, JR_S1, lay->off_class);
        ja_opi(A, JA_SHL, 0, JR_S1, JR_S1, 8);
        ja_op(A, JA_OR, 0, JR_S0, JR_S0, JR_S1);
        ja_cmpi(A, 0, JR_S0, (int32_t)((uint32_t)lay->cls_array << 8 | lay->fast_mask));
        ja_bind(A, ok);
        return;
    }
    if (lay->small_head) {
        ja_ld(A, JSZ_16, JR_S0, o, lay->off_flags);
        ja_opi(A, JA_AND, 0, JR_S0, JR_S0, (int32_t)(OB_IS_ARRAY | lay->fast_mask));
        ja_cmpi(A, 0, JR_S0, (int32_t)(OB_IS_ARRAY | lay->fast_mask));
        return;
    }
    ja_ld(A, JSZ_64, JR_S0, o, lay->off_flags);
    ja_movi(A, JR_S1, (uint64_t)0xffff << up | (uint64_t)0x3f << (8 * (lay->off_arr_kind - lay->off_flags)) | lay->fast_mask);
    ja_op(A, JA_AND, 1, JR_S0, JR_S0, JR_S1);
    cmp_const(l, JR_S0, (uint64_t)lay->cls_array << up | lay->fast_mask);
}

/* ---- the count: of anything with a header, not only of objects ---- */

static inline void rc_st(L *l, int o, int v) { OB(l); ja_st(A, JSZ_32, v, o, lay->off_rc); }
static inline void rc_cmp(L *l, int o, int32_t k) { OB(l); ja_cmpmi32(A, o, lay->off_rc, k); }
static inline void rc_add(L *l, int o, int32_t k) { OB(l); ja_addm32(A, o, lay->off_rc, k); }
/* One more, or one less with `down`; the flags are those of the result */
#if JJ_X64
static inline void rc_step(L *l, int o, int down) { OB(l); ja_stepm32(A, o, lay->off_rc, down); }
#endif
/* The byte of the header with the mark of an object that waits for the collector */
static inline void ob_parked(L *l, int d, int o)
{
    OB(l);

    ja_ld(A, JSZ_8, d, o, lay->off_parked);
}
static inline void ob_test_parked(L *l, int o)
{
    OB(l);

    ja_testi(A, JSZ_8, o, lay->off_parked, lay->parked_bit);
}

/* ---- a new object ---- */

/* What is in front of the shape of an object in a new cell `c`, or the like of a variable: `word` and the nursery's epoch, which is at `ep` from the register
   `from` in the upper 16 bits of a word. Takes the register t, which may be `from`. */
static void cell_word(L *l, int c, int t, int from, int32_t ep, uint64_t word, int var)
{
    OB(l);
    if (lay->one_head && !var)
        return;                         /* cell_shape writes it all */
    int size = lay->small_head && !var ? JSZ_32 : JSZ_64;

    if (lay->small_head)
        ja_ld(A, JSZ_32, t, from, ep + 4);      /* 16 bits up */
    else
        ja_ld(A, JSZ_64, t, from, ep);
    ja_movi(A, JR_S1, word);
    ja_op(A, JA_OR, 1, JR_S1, JR_S1, t);
    ja_st(A, size, JR_S1, c, OB_BLOCK + lay->off_flagword);
}
/* The word of an ordinary object with room for `cap` fields */
static inline uint64_t plain_word(const JJLayout *lay, uint32_t cap) { return lay->y_word + (lay->y_room_shift < 0 ? 0 : (uint64_t)cap << lay->y_room_shift); }
/* `cls` and `word` are the size class and what cell_word got; `s` is lost, and the other scratch register */
static inline void cell_shape(L *l, int c, int s, uint32_t cls, uint64_t word)
{
    OB(l);
    int t = s == JR_S0 ? JR_S1 : JR_S0;

    if (lay->one_head) {
        ja_movi(A, t, lay->y_head[cls] | word);
        ja_op(A, JA_OR, 1, t, t, s);
        ja_st(A, JSZ_64, t, c, 0);
        return;
    }
    ja_st(A, OB_SHAPE_SIZE, s, c, OB_BLOCK + lay->off_shape);
}
/* The header of the block, of any but an object with QJS_ONE_HEAD */
static inline int cell_has_head(const JJLayout *lay) { return !lay->one_head; }
#undef OB
