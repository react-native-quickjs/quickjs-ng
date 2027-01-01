/*
 * WebAssembly: structs, arrays and small integers as references, checked and compiled. Part of quickjs-wasm-build.c.
 *
 * Numbers in objects are read and written in place, references are written by a helper, which counts them, but for the first ones of a new object. The address of a field is made only by the
 * instruction that uses it: what keeps an object is that its own address is in a register or on the stack.
 */

/* Type `i` of the module, if it is a struct (`kind` JWT_STRUCT) or an array. */
static const JWType *object_type(W *w, uint32_t i, int kind)
{
    if (stopped(w))
        return NULL;
    if (i >= w->m->ntypes)
        bad(w, "unknown type");
    else if (w->m->types[i].kind != kind)
        bad(w, kind == JWT_STRUCT ? "type mismatch: not a struct type" : "type mismatch: not an array type");
    return stopped(w) ? NULL : &w->m->types[i];
}

/* A reference to an object of type `i`, which is not null. */
static uint32_t pop_object(W *w, uint32_t i)
{
    JWVal have;
    uint32_t a = take(w, jw_ref_to(w->m, i) & ~JWR_NONNULL, &have);

    if (LIVE(w) && !(have & JWR_NONNULL))
        trap_if(w, JCC_EQ, 1, a, c64(w, 0), JWTR_NULL);
    return a;
}

/* How memory has a field of type `t`. */
static int field_kind(JWVal t, int sign)
{
    switch (jw_kind(t)) {
    case JWT_I8: return sign ? JWM_8S : JWM_8U;
    case JWT_I16: return sign ? JWM_16S : JWM_16U;
    default: return kind_of((int)jw_kind(t));
    }
}

/* Write `v` to a field of type `t` at `off`, and `at` more if that is not JN_NONE. */
static void set_field(W *w, JWVal t, uint32_t obj, uint32_t off, uint32_t at, uint32_t v)
{
    if (!LIVE(w))
        return;
    w->barrier++;
    if (jw_is_ref(t))
        helper(w, JWH_REF_SET, R_NONE, 4, obj, at == JN_NONE ? c64(w, off) : bin64(w, JA_ADD, at, c64(w, off)), v, c32(w, (uint32_t)jw_top(t)));
    else
        emit(w, J_WST, R_NONE, obj, v, at, off, field_kind(t, 0));
}

/* An index as the distance of the element. */
static uint32_t scaled(W *w, uint32_t i, JWVal t)
{
    uint32_t c;

    if (!LIVE(w))
        return JN_NONE;
    if (is32(w, i, &c))
        i = c64(w, c);
    return jw_size_of(t) == 1 ? i : bin64(w, JA_SHL, i, c64(w, (uint32_t)__builtin_ctz(jw_size_of(t))));
}

static uint32_t new_object(W *w, uint32_t type, uint32_t n) { return helper(w, JWH_OBJ_NEW, R_PTR, 2, c32(w, type), n, 0, 0); }

static void need_default(W *w, const JWType *t)
{
    if (!jw_defaults(t))
        bad(w, "type mismatch: a field has no default value");
}

static void need_mutable(W *w, JWVal t)
{
    if (!(t & JWR_MUT))
        bad(w, "a field that never changes is written");
}

/* The first write of a field: there is nothing to give up. `have`: the type `v` is known to be of */
static void init_field(W *w, JWVal t, uint32_t obj, uint32_t off, uint32_t v, JWVal have)
{
    int kind = (int)jw_kind(have), how = have & JWR_NONNULL ? JW_ISA_NONNULL : 0;

    if (have >> JWR_SHIFT != 0 || kind == JWT_STRUCT || kind == JWT_ARRAY)
        how |= JW_ISA_OBJECT;
    if (!LIVE(w) || jw_top(t) != JWT_ANYREF || !(how & JW_ISA_OBJECT || kind == JWT_EQREF || kind == JWT_I31REF)) {
        set_field(w, t, obj, off, JN_NONE, v);
        return;
    }
    w->barrier++;
    emit(w, J_WINIT, R_NONE, obj, v, JN_NONE, off, how);
}

/* `n` values become the fields of a struct, or the elements of an array: all of type t->v[0] then. */
static void new_with(W *w, uint32_t type, const JWType *t, uint32_t n)
{
    int arr = t->kind == JWT_ARRAY;
    uint32_t *v = mem(w, (n + 1) * sizeof(*v)), i, o;
    JWVal *have = mem(w, (n + 1) * sizeof(*have));

    if (stopped(w))
        return;
    for (i = n; i-- > 0;)
        v[i] = take(w, jw_field_type(t->v[arr ? 0 : i]), &have[i]);
    if (stopped(w))
        return;
    o = new_object(w, type, c32(w, arr ? n : 0));
    for (i = 0; i < n; i++) {
        JWVal f = t->v[arr ? 0 : i];
        uint64_t c;
        uint32_t c4;

        /* a new object is all zeros, which null is too but for one kind of reference */
        if (LIVE(w) && jw_top(f) != JWT_EXTERNREF && !jw_is_fp((int)jw_kind(f)) && ((is64(w, v[i], &c) && c == 0) || (is32(w, v[i], &c4) && c4 == 0)))
            continue;
        init_field(w, f, o, arr ? JW_OBJ_ELEMS + i * jw_size_of(f) : t->off[i], v[i], have[i]);
    }
    put(w, jw_ref_to(w->m, type), o);
}

/* Read a field; `how`: 0 as it is, 1 with the sign, 2 without. */
static int field_op(W *w, JWVal t, int how)
{
    if ((jw_field_type(t) != (t & ~JWR_MUT)) != (how != 0))
        bad(w, how != 0 ? "type mismatch: the field is not packed" : "type mismatch: the field is packed");
    return !stopped(w);
}

/* A value for a helper: numbers with a fraction and vectors go through the place for results. */
static uint32_t as_bits(W *w, JWVal t, uint32_t v)
{
    if (!LIVE(w) || !jw_is_fp((int)jw_kind(t)))
        return v;
    emit(w, J_WST, R_NONE, fixed(w, offsetof(JWInstance, results), JWM_64, R_PTR), v, JN_NONE, 0, kind_of((int)jw_kind(t)));
    return c64(w, 0);
}

/* 1 if reference `a`, which is of type `have`, is of type `t`; with `trap` it traps if it is not. */
static uint32_t is_of(W *w, uint32_t a, JWVal have, JWVal t, int trap)
{
    uint32_t i = t >> JWR_SHIFT, n = JN_NONE, how, is, kind = jw_kind(t);

    if (!LIVE(w))
        return JN_NONE;
    if (jw_top(t) != JWT_ANYREF || (i != 0 ? w->m->types[i - 1].depth >= JW_SUPERS : kind != JWT_STRUCT && kind != JWT_ARRAY && kind != JWT_I31REF)) {
        is = helper(w, JWH_REF_TEST, R_I32, 2, a, c32(w, t), 0, 0);
        if (trap)
            trap_if(w, JCC_EQ, 0, is, c32(w, 0), JWTR_CAST);
        return is;
    }
    how = (t & JWR_NONNULL ? 0 : JW_ISA_NULL) | (have & JWR_NONNULL ? JW_ISA_NONNULL : 0);
    if (have >> JWR_SHIFT != 0 || jw_kind(have) == JWT_STRUCT || jw_kind(have) == JWT_ARRAY)
        how |= JW_ISA_OBJECT;
    if (i != 0) {
        n = fixed(w, jw_off_sig(w->m, i - 1), JWM_32, R_I32);
        kind = w->m->types[i - 1].depth;
    } else {
        how |= JW_ISA_KIND;
    }
    if (!trap)
        return pure(w, J_WISA, R_I32, a, n, JN_NONE, how, kind);
    emit(w, J_WCAST, R_NONE, a, n, JN_NONE, how, kind);
    return JN_NONE;
}

/* The type instructions that ask for a type have. */
static JWVal cast_type(W *w, int null) { return jw_heaptype(w->m, &w->r) | (null ? 0 : JWR_NONNULL); }

static void br_on_cast(W *w, int fail)
{
    uint32_t flags = jw_u8(&w->r), a, is;
    Ctl *c = label(w, jw_u32(&w->r));
    JWVal from = cast_type(w, flags & 1), to = cast_type(w, flags & 2), rest, have;

    if (stopped(w))
        return;
    if (flags > 3)
        bad(w, "malformed flags of a cast");
    else if (!jw_sub(w->m, to, from))
        bad(w, "type mismatch: the types of a cast");
    a = take(w, from, &have);
    if (stopped(w))
        return;
    if ((c->op == CT_LOOP ? c->np : c->nr) == 0) {
        bad(w, "type mismatch: the label takes no reference");
        return;
    }
    rest = to & JWR_NONNULL ? from : from | JWR_NONNULL;
    is = is_of(w, a, have, to, 0);
    put(w, fail ? rest : to, a);
    branch_if(w, c, fail && LIVE(w) ? eqz32(w, is) : is);
    take(w, JWT_ANY, NULL);
    put(w, fail ? to : rest, a);
}

static void gc_op(W *w)
{
    uint32_t op = jw_u32(&w->r), i = 0, j, a, b, c, d;
    const JWType *t = NULL, *t2;
    JWVal f, have;

    if (stopped(w))
        return;
    if (op <= 19 && op != 15) {
        i = jw_u32(&w->r);
        t = object_type(w, i, op < 6 ? JWT_STRUCT : JWT_ARRAY);
        if (t == NULL)
            return;
    }
    f = op >= 6 && t != NULL ? t->v[0] : 0;
    switch (op) {
    case 0: new_with(w, i, t, t->np); break;
    case 1:
        need_default(w, t);
        put(w, jw_ref_to(w->m, i), new_object(w, i, c32(w, 0)));
        break;
    case 2: case 3: case 4:                     /* struct.get */
        j = jw_u32(&w->r);
        if (!stopped(w) && j >= t->np)
            bad(w, "unknown field");
        if (stopped(w) || !field_op(w, t->v[j], (int)op - 2))
            return;
        a = pop_object(w, i);
        put(w, jw_field_type(t->v[j]), !LIVE(w) ? JN_NONE :
            emit(w, J_WLD, rep_of((int)jw_kind(jw_field_type(t->v[j]))), a, JN_NONE, JN_NONE, t->off[j], field_kind(t->v[j], op == 3)));
        break;
    case 5:
        j = jw_u32(&w->r);
        if (!stopped(w) && j >= t->np)
            bad(w, "unknown field");
        if (stopped(w))
            return;
        need_mutable(w, t->v[j]);
        b = pop(w, jw_field_type(t->v[j]));
        a = pop_object(w, i);
        set_field(w, t->v[j], a, t->off[j], JN_NONE, b);
        break;
    case 6:                                     /* array.new */
        c = pop(w, JWT_I32);
        b = pop(w, jw_field_type(f));
        a = new_object(w, i, c);
        helper(w, JWH_ARR_FILL, R_NONE, 4, a, c32(w, 0), as_bits(w, f, b), c);
        put(w, jw_ref_to(w->m, i), a);
        break;
    case 7:
        need_default(w, t);
        c = pop(w, JWT_I32);
        put(w, jw_ref_to(w->m, i), new_object(w, i, c));
        break;
    case 8:
        j = jw_u32(&w->r);
        if (!stopped(w) && j > JW_MAX_FIELDS)
            bad(w, "too many elements");
        new_with(w, i, t, j);
        break;
    case 9: case 10: case 18: case 19:          /* array.new_data, array.new_elem, array.init_data, array.init_elem */
        j = jw_u32(&w->r);
        if (op == 9 || op == 18) {
            if (!data_arg(w, j))
                return;
            if (jw_is_ref(f))
                bad(w, "type mismatch: bytes are no references");
        } else {
            if (!elem_arg(w, j))
                return;
            if (!jw_is_ref(f) || !jw_sub(w->m, w->m->elems[j].type, f & ~JWR_MUT))
                bad(w, "type mismatch between an array and its elements");
        }
        if (op >= 18)
            need_mutable(w, f);
        d = pop(w, JWT_I32), c = pop(w, JWT_I32);
        b = LIVE(w) ? c32(w, 0) : JN_NONE;
        if (op >= 18) {
            b = pop(w, JWT_I32);
            a = pop_object(w, i);
        } else {
            a = new_object(w, i, d);
        }
        if (LIVE(w))
            helper(w, op == 9 || op == 18 ? JWH_ARR_DATA : JWH_ARR_ELEM, R_NONE, 4, a, c32(w, j), bin64(w, JA_OR, b, bin64(w, JA_SHL, c, c64(w, 32))), d);
        if (op < 18)
            put(w, jw_ref_to(w->m, i), a);
        break;
    case 11: case 12: case 13:                  /* array.get */
        if (!field_op(w, f, (int)op - 11))
            return;
        b = pop(w, JWT_I32), a = pop_object(w, i);
        if (LIVE(w)) {
            trap_if(w, JCC_AE, 0, b, emit(w, J_WLD, R_I32, a, JN_NONE, JN_NONE, JW_OBJ_LEN, JWM_32), JWTR_ARRAY);
            a = emit(w, J_WLD, rep_of((int)jw_kind(jw_field_type(f))), a, scaled(w, b, f), JN_NONE, JW_OBJ_ELEMS, field_kind(f, op == 12));
        }
        put(w, jw_field_type(f), a);
        break;
    case 14:
        need_mutable(w, f);
        c = pop(w, jw_field_type(f)), b = pop(w, JWT_I32), a = pop_object(w, i);
        if (LIVE(w)) {
            trap_if(w, JCC_AE, 0, b, emit(w, J_WLD, R_I32, a, JN_NONE, JN_NONE, JW_OBJ_LEN, JWM_32), JWTR_ARRAY);
            set_field(w, f, a, JW_OBJ_ELEMS, scaled(w, b, f), c);
        }
        break;
    case 15:
        a = take(w, JWT_ARRAY, &have);
        if (LIVE(w)) {
            if (!(have & JWR_NONNULL))
                trap_if(w, JCC_EQ, 1, a, c64(w, 0), JWTR_NULL);
            a = emit(w, J_WLD, R_I32, a, JN_NONE, JN_NONE, JW_OBJ_LEN, JWM_32);
        }
        put(w, JWT_I32, a);
        break;
    case 16:                                    /* array.fill */
        need_mutable(w, f);
        d = pop(w, JWT_I32), c = pop(w, jw_field_type(f)), b = pop(w, JWT_I32), a = pop_object(w, i);
        helper(w, JWH_ARR_FILL, R_NONE, 4, a, b, as_bits(w, f, c), d);
        break;
    case 17:                                    /* array.copy */
        j = jw_u32(&w->r);
        t2 = object_type(w, j, JWT_ARRAY);
        if (t2 == NULL)
            return;
        need_mutable(w, f);
        if ((f & ~JWR_MUT) != (t2->v[0] & ~JWR_MUT) && !jw_sub(w->m, t2->v[0] & ~JWR_MUT, f & ~JWR_MUT))
            bad(w, "type mismatch between two arrays");
        d = pop(w, JWT_I32), c = pop(w, JWT_I32), b = pop_object(w, j);
        j = pop(w, JWT_I32), a = pop_object(w, i);
        if (LIVE(w))
            helper(w, JWH_ARR_COPY, R_NONE, 4, a, b, bin64(w, JA_OR, j, bin64(w, JA_SHL, c, c64(w, 32))), d);
        break;
    case 20: case 21: case 22: case 23:         /* ref.test, ref.cast */
        have = cast_type(w, op & 1);
        if (stopped(w))
            return;
        a = take(w, (JWVal)jw_top(have), &f);
        b = is_of(w, a, f, have, op >= 22);
        if (op < 22)
            put(w, JWT_I32, b);
        else
            put(w, have, a);
        break;
    case 24: case 25: br_on_cast(w, op == 25); break;
    case 26: case 27:                           /* any.convert_extern, extern.convert_any */
        /* a value of code that is not reached may be one that is not null */
        b = !stopped(w) && (w->st.n == top(w)->height || w->st.v[w->st.n - 1] <= JWT_REF);
        a = take(w, op == 26 ? JWT_EXTERNREF : JWT_ANYREF, &have);
        put(w, (op == 26 ? JWT_ANYREF : JWT_EXTERNREF) | (b ? JWR_NONNULL : have & JWR_NONNULL), helper(w, op == 26 ? JWH_TO_ANY : JWH_TO_EXTERN, R_PTR, 1, a, 0, 0, 0));
        break;
    case 28:                                    /* ref.i31 */
        a = pop(w, JWT_I32);
        if (LIVE(w))
            a = bin64(w, JA_OR, bin32(w, J_ISAR, bin32(w, J_ISHL, a, c32(w, 1)), c32(w, 1)), c64(w, JW_I31));
        put(w, JWT_I31REF | JWR_NONNULL, a);
        break;
    case 29: case 30:                           /* i31.get_s, i31.get_u */
        a = take(w, JWT_I31REF, &have);
        if (LIVE(w)) {
            if (!(have & JWR_NONNULL))
                trap_if(w, JCC_EQ, 1, a, c64(w, 0), JWTR_NULL);
            a = pure(w, J_LEXT, R_I32, a, JN_NONE, JN_NONE, 0, 0);
            if (op == 30)
                a = bin32(w, J_IAND, a, c32(w, 0x7fffffff));
        }
        put(w, JWT_I32, a);
        break;
    default:
        bad(w, "unknown opcode");
        break;
    }
}
