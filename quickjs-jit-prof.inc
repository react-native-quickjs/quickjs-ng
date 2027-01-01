/*
 * The profiler: while a function is watched, every instruction of its frames comes through regvm_t_prof, which looks at the operands
 * before the instruction runs and then runs it. Neither the interpreter's handlers nor machine code record anything, so a function pays
 * for feedback only during this short time.
 *
 * The feedback is one byte per bytecode address (JF_*), a record per call, what property reads found that the inline caches do not keep
 * (getters, and names no object of the chain has), and the shapes met by accesses that have no inline cache.
 */

/* Set bits of a feedback byte; `news` counts what was not known yet. */
#define FB_OR(at, bits)  do { uint8_t *q_ = &jf->fb[at], o_ = *q_, n_ = (uint8_t)(o_ | (bits)); if (n_ != o_) { *q_ = n_; news++; } } while (0)
#define PREG(n)          (fr[(uint32_t)(n)])
#define PVAR(n)          (f->var_buf[(uint32_t)(n)])
#define PARG(n)          (f->arg_buf[(uint32_t)(n)])
#define THIS_RECV        (f->this_obj)

static inline int prof_kinds(JSValue a, JSValue b)
{
    int ta = JS_VALUE_GET_TAG(a), tb = JS_VALUE_GET_TAG(b), da = JS_TAG_IS_FLOAT64(ta), db = JS_TAG_IS_FLOAT64(tb);

    if ((ta != JS_TAG_INT && !da) || (tb != JS_TAG_INT && !db))
        return JF_NONNUM;
    return da || db ? JF_FLOAT : 0;
}

/* A number, undefined, null or a boolean? */
static inline int prof_bits(JSValue a)
{
    int t = JS_VALUE_GET_TAG(a);

    return t == JS_TAG_INT || JS_TAG_IS_FLOAT64(t) || t == JS_TAG_BOOL || t == JS_TAG_NULL || t == JS_TAG_UNDEFINED;
}

/* What the optimizer has to know about `a sub b`. */
static int prof_bin(int sub, JSValue a, JSValue b)
{
    int k = prof_kinds(a, b);
    int32_t x, y, r;
    int64_t m;

    sub &= ~REG_CMP_INVERT;
    if (k == JF_NONNUM && sub >= REG_BIN_SHL && sub <= REG_BIN_OR && !(prof_bits(a) && prof_bits(b)))
        return k | JF_TYPE;             /* bit operations are quick for all but objects, strings and bigints */
    if (k == JF_NONNUM) {
        if (prof_bits(a) && prof_bits(b))
            return k;
        k |= JF_REFS;
    }
    if ((k & JF_NONNUM) && (sub == REG_BIN_EQ || sub == REG_BIN_NEQ) && regvm_loose_eq(REG_BIN_EQ, a, b) < 0 && !(jit_is_text(a) && jit_is_text(b)))
        return k | JF_TYPE;             /* this one converts something */
    if (k != 0)
        return k;
    x = JS_VALUE_GET_INT(a);
    y = JS_VALUE_GET_INT(b);
    switch (sub) {
    case REG_BIN_ADD: return __builtin_add_overflow(x, y, &r) ? JF_OVERFLOW : 0;
    case REG_BIN_SUB: return __builtin_sub_overflow(x, y, &r) ? JF_OVERFLOW : 0;
    case REG_BIN_MUL:
        m = (int64_t)x * y;
        return m != (int32_t)m || (m == 0 && (x | y) < 0) ? JF_OVERFLOW : 0;
    case REG_BIN_DIV: return y == 0 || (x == 0 && y < 0) || (x == INT32_MIN && y == -1) || x % y != 0 ? JF_OVERFLOW : 0;
    case REG_BIN_MOD: return y <= 0 || (x < 0 && x % y == 0) ? JF_OVERFLOW : 0;
    case REG_BIN_SHR: return (int32_t)((uint32_t)x >> (y & 31)) < 0 ? JF_OVERFLOW : 0;
    case REG_BIN_POW: return JF_FLOAT;
    default: return 0;
    }
}

/* A step of a counter, `a` plus or minus a small constant. A counter that came as a whole double does not make the loop one of doubles: the
   test for an int takes it (J_UNBOX_I32). */
static int prof_step(int sub, JSValue a, int32_t by)
{
    if (JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(a))) {
        double d = JS_VALUE_GET_FLOAT64(a), r = sub == REG_BIN_ADD ? d + by : d - by;

        return d > INT32_MIN && d < INT32_MAX && d == (int32_t)d && !(d == 0 && signbit(d)) && r > INT32_MIN && r < INT32_MAX ? 0 : JF_FLOAT;
    }
    return prof_bin(sub, a, js_int32(by));
}

static int prof_un(int sub, JSValue a)
{
    int t = JS_VALUE_GET_TAG(a), v;

    if (sub == REG_UN_INC || sub == REG_UN_DEC)
        return prof_step(sub == REG_UN_INC ? REG_BIN_ADD : REG_BIN_SUB, a, 1);

    switch (sub) {
    case REG_UN_NEG: case REG_UN_INC: case REG_UN_DEC: case REG_UN_NOT: case REG_UN_PLUS: case REG_UN_TO_NUMERIC:
        if (t != JS_TAG_INT)
            return JS_TAG_IS_FLOAT64(t) ? JF_FLOAT : prof_bits(a) ? JF_NONNUM : JF_NONNUM | JF_REFS;
        v = JS_VALUE_GET_INT(a);
        if ((sub == REG_UN_NEG && (v == 0 || v == INT32_MIN)) || (sub == REG_UN_INC && v == INT32_MAX) || (sub == REG_UN_DEC && v == INT32_MIN))
            return JF_OVERFLOW;
        return 0;
    default:
        return 0;
    }
}

/* Two operations in a row: (a o1 b) o2 c, or c o2 (a o1 b). */
static int prof_pair(int o1, int o2, JSValue a, JSValue b, JSValue c, int rev)
{
    static const uint8_t op[9] = { REG_BIN_ADD, REG_BIN_SUB, REG_BIN_AND, REG_BIN_OR, REG_BIN_XOR, REG_BIN_SHL, REG_BIN_SAR, REG_BIN_SHR, REG_BIN_MUL };
    JSValue t;
    int k;

    if (o1 > 8 || o2 > 8)
        return JF_NONNUM | JF_REFS;
    k = prof_bin(op[o1], a, b);
    if ((k & JF_NONNUM) || !regvm_num_fast(op[o1], a, b, &t))
        return k | JF_NONNUM | JF_REFS;
    return k | (rev ? prof_bin(op[o2], c, t) : prof_bin(op[o2], t, c));
}

/* An element of `o` at `k` is read, or written with `v`. Returns the flags; *cls is the byte that names the kind of object. */
/* For a store, JF_OVERFLOW says that it made an array one element longer. */
static int prof_elem(JSContext *ctx, JSValue o, JSValue k, const JSValue *v, int *cls)
{
    int r = 0, ik = JS_VALUE_GET_TAG(k) == JS_TAG_INT;
    uint32_t i = ik ? (uint32_t)JS_VALUE_GET_INT(k) : 0;
    JSObject *p;

    *cls = 0;
    if (JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(k)) && JS_VALUE_GET_FLOAT64(k) >= 0 && JS_VALUE_GET_FLOAT64(k) <= INT32_MAX &&
        JS_VALUE_GET_FLOAT64(k) == (int32_t)JS_VALUE_GET_FLOAT64(k)) {
        i = (uint32_t)JS_VALUE_GET_FLOAT64(k);          /* an index all the same */
        ik = 1;
        r |= JF_FLOAT;
    }
    if (!ik)
        r |= JF_NONNUM;
    if (JS_VALUE_GET_TAG(o) == JS_TAG_STRING && v == NULL) {
        *cls = JJ_FB_STRING;
        return ik && i >= JS_VALUE_GET_STRING(o)->len ? r | JF_BOUNDS : r;
    }
    if (JS_VALUE_GET_TAG(o) == JS_TAG_STRING_ROPE && v == NULL && JS_VALUE_GET_STRING_ROPE(o)->len <= 512 && !JS_VALUE_GET_STRING_ROPE(o)->listed) {
        *cls = JJ_FB_STRING;
        return ik && i >= JS_VALUE_GET_STRING_ROPE(o)->len ? r | JF_BOUNDS : r;
    }
    if (JS_VALUE_GET_TAG(o) != JS_TAG_OBJECT)
        return r | JF_SHAPE;
    p = JS_VALUE_GET_OBJ(o);
    if (JS_CLASS(p) == JS_CLASS_ARRAY) {
        if (!JO_W(p)->fast_array)
            return r | JF_SHAPE;
#if QJS_PACKED_ARRAYS
        if (!JS_ARR_GENERIC(p)) {
            *cls = JJ_FB_PACKED + JS_ARR_KIND_OF(p);
            if (v != NULL && !JS_IsNumber(*v))
                r |= JF_SHAPE;
            return !ik || i < p->u.array.count ? r : r | (v != NULL && i == p->u.array.count ? JF_OVERFLOW : JF_BOUNDS);
        }
#endif
        if (ik && v != NULL && i == p->u.array.count && jit_array_end(ctx, p))
            r |= JF_OVERFLOW;
        else if (ik && (i >= p->u.array.count || js_array_slot_is_hole(JS_ARR_VALS_RD(p)[i])))
            r |= JF_BOUNDS;
        return r;
    }
    if (JS_CLASS(p) < JS_CLASS_UINT8C_ARRAY || JS_CLASS(p) > JS_CLASS_FLOAT64_ARRAY)
        return r | JF_SHAPE;
    *cls = JS_CLASS(p) - JS_CLASS_UINT8C_ARRAY + 1;
    if (ik && i >= p->u.array.count)
        return r | JF_BOUNDS;
    if (ik && v == NULL && JS_CLASS(p) == JS_CLASS_UINT32_ARRAY && (int32_t)p->u.array.u.uint32_ptr[i] < 0)
        r |= JF_OVERFLOW;
    if (v != NULL && JS_VALUE_GET_TAG(*v) != JS_TAG_INT && !JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(*v)))
        r |= JF_NONNUM;
    if (v != NULL && typed_array_is_immutable(p))
        r |= JF_SHAPE;
    return r;
}

/* The kind of object an element access or `.length` met. */
/* At a read of a field named `length`: 1 for strings alone, 2 for anything else, 0 while nothing is known. The class at the other sites is in the
   same byte. */
static int prof_length(JSJitFn *jf, uint32_t pc, JSValue v)
{
    uint8_t *q = &jf->fb[pc + 1], k = tag_is_string(JS_VALUE_GET_TAG(v)) ? 1 : 2;

    if (*q == k || *q == 2)
        return 0;
    *q = k;
    return 1;
}

/* A typed array with nothing of its own, whose length the engine's getter gives. */
static int jit_ta_plain(JSContext *ctx, const JSObject *p)
{
    return JS_CLASS(p) >= JS_CLASS_UINT8C_ARRAY && JS_CLASS(p) <= JS_CLASS_FLOAT64_ARRAY && JS_SHAPE(p)->is_hashed && JS_SHAPE(p)->prop_count == 0 &&
           JS_SHAPE(p)->proto == JS_VALUE_GET_PTR(ctx->class_proto[JS_CLASS(p)]) &&
           (ctx->regvm_ta_len_epoch == ctx->rt->ic_watchpoint_epoch || regvm_ta_len_validate(ctx));
}

static int prof_class(JSJitFn *jf, uint32_t pc, int cls)
{
    uint8_t *q = &jf->fb[pc];

    if (!(q[0] & JF_RAN)) {
        q[0] |= JF_RAN;
        q[1] = (uint8_t)cls;
        return 1;
    }
    if (q[1] == cls || q[1] == 255)
        return 0;
    q[1] = 255;
    return 1;
}

/* The same where `length` is read of a typed array or an object of the program: those have one kind in common. */
static int prof_length_kind(JSJitFn *jf, uint32_t pc, int kind)
{
    uint8_t *q = &jf->fb[pc];

    if ((q[0] & JF_RAN) && q[1] != kind && q[1] >= JJ_LEN_TA && q[1] != 255) {
        if (q[1] == JJ_LEN_NAME)
            return 0;
        q[1] = JJ_LEN_NAME;
        return 1;
    }
    return prof_class(jf, pc, kind);
}

/* The arrays at a place turned out to have another storage than so far: the checks before loops that failed there asked for the old one, the next ones will not. */
static void prof_new_kind(JSJit *J, JSJitFn *jf)
{
    uint32_t at;
    JIns ins;

    jf->widened = ++J->ntaught;
    for (at = 0; at < (uint32_t)jf->b->regvm_len && jj_decode(&J->lay, jf->b->regvm_code, (uint32_t)jf->b->regvm_len, at, &ins) >= 0; at = ins.next)
        jf->fb[at] &= (uint8_t)~JF_HOIST;
}

/* The receiver's kind at an element access. One place for plain arrays and one kind of typed array is common: a buffer from either. */
static int prof_kind(JSJit *J, JSJitFn *jf, uint32_t pc, int cls)
{
    uint8_t *q = &jf->fb[pc];

#if QJS_PACKED_ARRAYS
    if ((q[0] & JF_RAN) && cls < JJ_FB_BOTH) {
        int typed = JJ_IS_MIXED(q[1]) ? q[1] & (JJ_MIXED_F64 - 1) : q[1] < 2 * JJ_FB_BOTH ? q[1] & (JJ_FB_BOTH - 1) : 0, now = cls > JJ_FB_PACKED ? cls - JJ_FB_PACKED : 0;
        int kind = JJ_IS_MIXED(q[1]) ? (q[1] & JJ_MIXED_F64 ? JJ_PACKED_F64 : JJ_PACKED_I32) : typed > JJ_FB_PACKED ? typed - JJ_FB_PACKED : 0;

        if (typed > JJ_FB_PACKED)
            typed = 0;
        if (typed == 0 && now == 0)
            typed = cls;
        if (kind < now)
            kind = now;
        /* a typed array and an array of numbers: with the plain arrays that is every kind such a place comes to have */
        if (typed != 0 && kind != 0 && (cls == 0 || cls == typed || now != 0)) {
            int all = JJ_FB_MIXED | typed | (kind == JJ_PACKED_F64 ? JJ_MIXED_F64 : 0);

            if (q[1] == all)
                return 0;
            q[1] = (uint8_t)all;
            prof_new_kind(J, jf);
            return 1;
        }
    }
#endif
    if ((q[0] & JF_RAN) && q[1] != cls && cls < JJ_FB_BOTH && q[1] < 2 * JJ_FB_BOTH) {
        int one = q[1] & (JJ_FB_BOTH - 1);

        /* the first fraction stored in an array of ints makes it one of doubles: the site has one kind all the same */
        if (one == JJ_FB_PACKED + JJ_PACKED_I32 && cls == JJ_FB_PACKED + JJ_PACKED_F64) {
            q[1] += JJ_PACKED_F64 - JJ_PACKED_I32;
            prof_new_kind(J, jf);
            return 1;
        }

        if (q[1] >= JJ_FB_BOTH ? cls == 0 || cls == one : cls == 0 || one == 0) {
            if (q[1] >= JJ_FB_BOTH)
                return 0;
            q[1] = (uint8_t)(JJ_FB_BOTH | cls | one);
            if (J->lay.off_arr_store != 0)
                prof_new_kind(J, jf);
            return 1;
        }
    }
    return prof_class(jf, pc, cls);
}

static inline void jit_bits(uint64_t *to, JSValue v) { memcpy(to, &v, sizeof(*to)); }
/* A property that is a plain value, or undefined: nothing is run to find out. */
static JSValue prof_plain(JSValue o, JSAtom atom)
{
    JSObject *p = JS_VALUE_GET_OBJ(o);
    int n;

    for (n = 0; p != NULL && n < 16 && !JO_W(p)->is_exotic; n++, p = JS_SHAPE(p)->proto) {
        JSPlace pr;
        JSShapeProperty *prs = find_own_property(&pr, p, atom);

        if (prs != NULL)
            return prs->flags & JS_PROP_TMASK ? JS_UNDEFINED : js_place_get(pr);
    }
    return JS_UNDEFINED;
}

static void prof_trivial(JSContext *ctx, JSObject *getter, JSValue recv);
static int jit_is_global(JSContext *ctx, const JSShape *sh);
static JSJitFn *jit_fn(JSRuntime *rt, JSFunctionBytecode *b);
static JSFunctionBytecode *jit_bc_of(JSValue v);

/* The first read here found a function of the engine in the object itself: that object is Math, JSON or another there is one of. It says more than its
   shape, which is long, and which another process may not be able to tell. */
static int prof_get_of(JSContext *ctx, JSJitFn *jf, JSValue recv, JSAtom atom, int site)
{
    JSObject *p;
    JSPlace pr;
    JSShapeProperty *prs;
    JSJitGet *g;
    uint32_t i;

    if (site == (int)REG_IC_NONE || JS_VALUE_GET_TAG(recv) != JS_TAG_OBJECT || JO_W((p = JS_VALUE_GET_OBJ(recv)))->is_exotic || jit_is_global(ctx, JS_SHAPE(p)) ||
        (prs = find_own_property(&pr, p, atom)) == NULL || (prs->flags & (JS_PROP_TMASK | JS_PROP_LENGTH)) ||
        JS_VALUE_GET_TAG(js_place_get(pr)) != JS_TAG_OBJECT || JS_CLASS(JS_VALUE_GET_OBJ(js_place_get(pr))) != JS_CLASS_C_FUNCTION)
        return 0;
    for (i = 0; i < jf->ngets; i++)
        if (jf->gets[i].site == (uint32_t)site)
            return 0;
    if (!jit_room(ctx->rt, &jf->gets, sizeof(jf->gets[0]), &jf->cgets, jf->ngets + 1))
        return 0;
    js_fnbc_gc_force_trace(ctx->rt, jf->b);
    g = &jf->gets[jf->ngets++];
    memset(g, 0, sizeof(*g));
    g->site = (uint32_t)site;
    g->value = 3;
    g->atom = atom;
    g->holder = JS_VALUE_GET_OBJ(jit_keep(ctx->rt, recv));
    return 1;
}

#if QJS_FIELD4
/* New objects of some kinds get wide properties from now on, and the older ones are changed where they are met: what was noted about the shapes they had is
   dropped, so that they do not count as shapes more, and what gave up for that reason starts again. */
static no_inline void prof_drop_retired(JSRuntime *rt, JSJitFn *jf)
{
    JSFunctionBytecode *b = jf->b;
    uint32_t i, k, n = b->regvm_pic != NULL ? (uint32_t)REGVM_PIC_WAYS * b->regvm_pic_count : 0;
    bool any = false;

    jf->wide_at = rt->wide_epoch;
    for (i = 0; i < n; i++) {
        const JSRegPIC *e = &b->regvm_pic[i];
        JSShape **to = REGVM_PIC_HOLDERS(b);

        if (e->kind == REG_PIC_EMPTY || e->kind == REG_PIC_GLOBAL || e->shape == NULL || (!js_shape_retired(e->shape) && (to[i] == NULL || !js_shape_retired(to[i]))))
            continue;
        regvm_pic_drop(rt, b, i);
        any = true;
    }
    for (i = 0; i < jf->ngets;) {
        JSJitGet g = jf->gets[i];

        if (g.shape == NULL || !js_shape_retired(g.shape)) {
            i++;
            continue;
        }
        jf->gets[i] = jf->gets[--jf->ngets];
        for (k = 0; k < jf->ngets; k++)
            if (jf->gets[k].site == g.site)
                jf->gets[k].many = 0;
        js_free_shape(rt, g.shape);
        if (g.holder != NULL)
            JS_FreeValueRT(rt, JIT_OBJVAL(g.holder));
        if (g.getter != NULL)
            JS_FreeValueRT(rt, JIT_OBJVAL(g.getter));
        any = true;
    }
    for (i = 0; i < jf->naccs; i++) {
        JSJitAcc *a = &jf->accs[i];
        const uint32_t had = a->n;

        for (k = 0; k < a->n;) {
            JSShape *sh = a->w[k].sh, *to = a->w[k].to;

            if (!js_shape_retired(sh) && (to == NULL || !js_shape_retired(to))) {
                k++;
                continue;
            }
            a->w[k] = a->w[--a->n];
            js_free_shape(rt, sh);
            if (to != NULL)
                js_free_shape(rt, to);
            any = true;
        }
        /* a record says something about at least one shape; that of a copy about those of all it was between */
        if (a->n != 0 && a->n != had && (a->kind == ACC_COPY || a->kind == ACC_ASSIGN))
            for (; a->n != 0; a->n--) {
                js_free_shape(rt, a->w[a->n - 1].sh);
                if (a->w[a->n - 1].to != NULL)
                    js_free_shape(rt, a->w[a->n - 1].to);
            }
        if (a->n == 0 && !a->many) {
            JSValue key = a->key;

            jf->accs[i--] = jf->accs[--jf->naccs];
            JS_FreeValueRT(rt, key);
        }
    }
    for (i = 0; any && i < n; i++)
        if (b->regvm_pic[i].kind == REG_PIC_EMPTY)
            b->regvm_pic[i].misses = 0;
}
static inline void prof_settle(JSRuntime *rt, JSJitFn *jf, JSValue o)
{
    if (unlikely(jf->wide_at != rt->wide_epoch))
        prof_drop_retired(rt, jf);
    if (JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT && unlikely(js_shape_retired(JS_SHAPE(JS_VALUE_GET_OBJ(o)))))
        (void)js_obj_widen_rt(rt, JS_VALUE_GET_OBJ(o));
}
#else
#define prof_settle(rt, jf, o) ((void)0)
#endif

/* The accessor noted at `g` is one of its receiver itself, and here is another object of that shape: does it have a closure of the same code?
   Then the object says which one, and only the code is known. */
static int prof_accessor(JSContext *ctx, JSJitFn *jf, JSJitGet *g, JSObject *p, int put)
{
    JSPlace pr;
    JSShapeProperty *prs;
    JSObject *f;
    JSFunctionBytecode *b = NULL;
    uint32_t i, site = g->site;

    if (g->many || !g->own || g->value != 0 || g->holder == p || g->put != put || JO_W(p)->is_exotic)
        return 0;
    prs = find_own_property(&pr, p, g->atom);
    if (prs == NULL || (prs->flags & JS_PROP_TMASK) != JS_PROP_GETSET)
        return 0;
    f = put ? JS_PR_GS(js_place_wide(pr)).setter : JS_PR_GS(js_place_wide(pr)).getter;
    if (f != NULL)
        b = jit_bc_of(JIT_OBJVAL(f));
    if (b != NULL && b == jit_bc_of(JIT_OBJVAL(g->getter))) {
        if (g->own == 2)
            return 0;
        g->own = 2;
        if (!put)
            prof_trivial(ctx, f, JIT_OBJVAL(p));
        return 1;
    }
    for (i = 0; i < jf->ngets; i++)
        if (jf->gets[i].site == site)
            jf->gets[i].many = 1;
    return 1;
}

/* What a read of a name found when the inline cache cannot say it: the getter on the way, or nothing at all. `own`: an own value is noted, too,
   whatever the cache holds. */
static int prof_get2(JSContext *ctx, JSJitFn *jf, JSValue recv, JSAtom atom, int site, int own)
{
    JSRuntime *rt = ctx->rt;
    JSFunctionBytecode *b = jf->b;
    JSObject *p, *q, *getter = NULL;
    JSJitGet *g;
    uint32_t i, k = 0, first = 0;
    int value = 0, full;

    if (site == (int)REG_IC_NONE)
        return 0;
    prof_settle(rt, jf, recv);
    if (tag_is_string(JS_VALUE_GET_TAG(recv)) ? atom != JS_ATOM_length : JS_VALUE_GET_TAG(recv) == JS_TAG_INT || JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(recv))) {
        JSValue home = ctx->class_proto[tag_is_string(JS_VALUE_GET_TAG(recv)) ? JS_CLASS_STRING : JS_CLASS_NUMBER];

        if (JS_VALUE_GET_TAG(home) != JS_TAG_OBJECT)
            return 0;
        /* a method of strings or numbers: an entry without a shape */
        for (i = 0; i < jf->ngets; i++)
            if (jf->gets[i].site == (uint32_t)site) {
                if ((jf->gets[i].shape == NULL && jf->gets[i].holder == JS_VALUE_GET_OBJ(home)) || jf->gets[i].many)
                    return 0;
                jf->gets[i].many = 1;
                return 1;
            }
        if (!jit_room(rt, &jf->gets, sizeof(jf->gets[0]), &jf->cgets, jf->ngets + 1))
            return 0;
        js_fnbc_gc_force_trace(rt, b);
        g = &jf->gets[jf->ngets++];
        memset(g, 0, sizeof(*g));
        g->site = (uint32_t)site;
        g->atom = atom;
        g->holder = JS_VALUE_GET_OBJ(js_dup(home));
        return 1;
    }
    if (JS_VALUE_GET_TAG(recv) != JS_TAG_OBJECT)
        return 0;
    p = JS_VALUE_GET_OBJ(recv);
    for (i = 0; i < jf->ngets; i++)
        if (jf->gets[i].site == (uint32_t)site && jf->gets[i].value >= 3 && !jf->gets[i].many) {
            if (jf->gets[i].holder == p)
                return 0;
            if (jf->gets[i].value == 4) {
                jf->gets[i].many = 1;
                return 1;
            }
            /* not always that object: as if it had not been noted */
            JS_FreeValueRT(rt, JIT_OBJVAL(jf->gets[i].holder));
            jf->gets[i] = jf->gets[--jf->ngets];
            return 1;
        }
    if (!JS_SHAPE(p)->is_hashed) {
        /* its own, and changed in place: only a getter is noted, together with the object */
        JSPlace pr;
        JSShapeProperty *prs = own || JO_W(p)->is_exotic || jit_is_global(ctx, JS_SHAPE(p)) ? NULL : find_own_property(&pr, p, atom);

        if (prs == NULL || (prs->flags & JS_PROP_TMASK) != JS_PROP_GETSET || JS_PR_GS(js_place_wide(pr)).getter == NULL)
            return 0;
        for (i = 0; i < jf->ngets; i++)
            if (jf->gets[i].site == (uint32_t)site) {
                if (jf->gets[i].many)
                    return 0;
                jf->gets[i].many = 1;
                return 1;
            }
        if (!jit_room(rt, &jf->gets, sizeof(jf->gets[0]), &jf->cgets, jf->ngets + 1))
            return 0;
        js_fnbc_gc_force_trace(rt, b);
        getter = JS_PR_GS(js_place_wide(pr)).getter;
        g = &jf->gets[jf->ngets++];
        memset(g, 0, sizeof(*g));
        g->site = (uint32_t)site;
        g->value = 4;
        g->own = 1;
        g->atom = atom;
        g->holder = JS_VALUE_GET_OBJ(jit_keep(rt, recv));
        g->getter = JS_VALUE_GET_OBJ(jit_keep(rt, JIT_OBJVAL(getter)));
        prof_trivial(ctx, getter, recv);
        return 1;
    }
    /* the interpreter keeps nothing for a key */
    full = (uint32_t)site >= JIT_KEY_AT(0) || regvm_pic_site_full(b, b->regvm_pic, site);
    if (b->regvm_pic != NULL && (uint32_t)site < JIT_KEY_AT(0))
        for (i = 0; i < REGVM_PIC_WAYS; i++) {
            const JSRegPIC *e = &b->regvm_pic[i * (uint32_t)b->regvm_pic_count + (uint32_t)site];

            if (e->kind != REG_PIC_EMPTY && e->shape == JS_SHAPE(p))
                return 0;
        }
    for (i = 0; i < jf->ngets; i++)
        if (jf->gets[i].site == (uint32_t)site) {
            if (jf->gets[i].shape == JS_SHAPE(p) || jf->gets[i].many)
                return own ? 0 : prof_accessor(ctx, jf, &jf->gets[i], p, 0);
            if (jf->gets[i].shape == NULL || ++k == JIT_GETTER_WAYS) {
            many:
                for (i = 0; i < jf->ngets; i++)
                    if (jf->gets[i].site == (uint32_t)site)
                        jf->gets[i].many = 1;
                return 1;
            }
            first = i;
        }
    for (q = p, i = 0;; i++) {
        JSPlace pr;
        JSShapeProperty *prs;

        /* a typed array answers for names that can be numbers, and an ordinary object can have its shape */
        if ((JO_W(q)->is_exotic && !(q == p && is_typed_array(JS_CLASS(q)))) || i > JIT_CHAIN || (i != 0 && js_atom_like_number(rt, atom)))
            return 0;
        prs = find_own_property(&pr, q, atom);
        if (prs != NULL) {
            /* the cache of the interpreter has room for few shapes; when that is used up the others are kept here */
            if (!(prs->flags & JS_PROP_TMASK) && i == 0 && (own || full)) {
                value = 2;
                break;
            }
            if (!(prs->flags & JS_PROP_TMASK) && (i > 2 || (i > 0 && full)) && JS_VALUE_GET_TAG(js_place_get(pr)) == JS_TAG_OBJECT &&
                (JS_CLASS(JS_VALUE_GET_OBJ(js_place_get(pr))) == JS_CLASS_BYTECODE_FUNCTION || JS_CLASS(JS_VALUE_GET_OBJ(js_place_get(pr))) == JS_CLASS_C_FUNCTION)) {
                getter = JS_VALUE_GET_OBJ(js_place_get(pr));
                value = 1;
                break;
            }
            if ((prs->flags & JS_PROP_TMASK) != JS_PROP_GETSET)
                return 0;
            getter = JS_PR_GS(js_place_wide(pr)).getter;
            if (getter == NULL || own)
                return 0;
            prof_trivial(ctx, getter, recv);
            break;
        }
        q = JS_SHAPE(q)->proto;
        if (q == NULL)
            break;
    }
    if (k >= JIT_GET_WAYS && (getter == NULL || value || q == p || jf->gets[first].getter != getter || jf->gets[first].value))
        goto many;
    if (!jit_room(rt, &jf->gets, sizeof(jf->gets[0]), &jf->cgets, jf->ngets + 1))
        return 0;
    js_fnbc_gc_force_trace(rt, b);
    g = &jf->gets[jf->ngets++];
    g->site = (uint32_t)site;
    g->many = g->put = 0;
    g->own = q == p;
    if (value == 2)
        q = NULL;                       /* the shape says where it is */
    g->value = (uint8_t)value;
    g->atom = atom;                 /* the site's name: the bytecode, which names it too, outlives this */
    g->shape = js_dup_shape(JS_SHAPE(p));
    g->holder = q != NULL ? JS_VALUE_GET_OBJ(jit_keep(rt, JIT_OBJVAL(q))) : NULL;
    g->getter = getter != NULL ? JS_VALUE_GET_OBJ(jit_keep(rt, JIT_OBJVAL(getter))) : NULL;
    return 1;
}

/* `super.name`: the object that is asked is that of the method, nearly always one and the same. */
static int prof_super(JSContext *ctx, JSJitFn *jf, uint32_t pc, JSValue o, JSValue key)
{
    JSRuntime *rt = ctx->rt;
    JSPlace pr;
    JSShapeProperty *prs;
    JSJitGet *g;
    JSObject *p;
    JSAtom atom;
    uint32_t i;

    if (JS_VALUE_GET_TAG(o) != JS_TAG_OBJECT || JS_VALUE_GET_TAG(key) != JS_TAG_STRING || JS_VALUE_GET_STRING(key)->atom_type != JS_ATOM_TYPE_STRING)
        return 0;
    for (i = 0; i < jf->ngets; i++)
        if (jf->gets[i].site == JIT_SUPER_AT(pc)) {
            if (jf->gets[i].many || jf->gets[i].holder == JS_VALUE_GET_OBJ(o))
                return 0;
            jf->gets[i].many = 1;
            return 1;
        }
    atom = js_get_atom_index(rt, JS_VALUE_GET_STRING(key));
    for (p = JS_VALUE_GET_OBJ(o), prs = NULL; p != NULL && !JO_W(p)->is_exotic && (prs = find_own_property(&pr, p, atom)) == NULL; p = JS_SHAPE(p)->proto)
        ;
    if (prs == NULL || ((prs->flags & JS_PROP_TMASK) != JS_PROP_NORMAL && ((prs->flags & JS_PROP_TMASK) != JS_PROP_GETSET || JS_PR_GS(js_place_wide(pr)).getter == NULL)) ||
        !jit_room(rt, &jf->gets, sizeof(jf->gets[0]), &jf->cgets, jf->ngets + 1))
        return 0;
    js_fnbc_gc_force_trace(rt, jf->b);
    g = &jf->gets[jf->ngets++];
    memset(g, 0, sizeof(*g));
    g->site = JIT_SUPER_AT(pc);
    g->value = 3;
    g->atom = atom;
    g->holder = JS_VALUE_GET_OBJ(jit_keep(rt, o));
    return 1;
}

static int prof_get(JSContext *ctx, JSJitFn *jf, JSValue recv, JSAtom atom, int site) { return prof_get2(ctx, jf, recv, atom, site, 0); }

/* A private name: a symbol that is told from the others by its hash. An object without it is not asked for anything else, a read or a store throws. */
static int jit_is_private(JSValue key)
{
    return JS_VALUE_GET_TAG(key) == JS_TAG_SYMBOL && JS_VALUE_GET_STRING(key)->hash == JS_ATOM_HASH_PRIVATE;
}

/*
 * An access that has no inline cache. The shape has to be a shared one, which never changes. A definition is learned the second time a shape
 * meets it, when the interpreter has noted where it leads.
 */
static int prof_acc(JSContext *ctx, JSJitFn *jf, uint32_t pc, int kind, JSValue o, JSValue key, JSAtom atom)
{
    JSRuntime *rt = ctx->rt;
    JSShape *sh, *to = NULL;
    JSJitAcc *a;
    JSObject *p;
    uint32_t i, off = 0;
    int elsewhere = 0, first = 0, private = jit_is_private(key), view, symbol;

    prof_settle(rt, jf, o);
    if (JS_VALUE_GET_TAG(o) != JS_TAG_OBJECT || !JS_SHAPE(JS_VALUE_GET_OBJ(o))->is_hashed)
        return 0;
    p = JS_VALUE_GET_OBJ(o);
    sh = JS_SHAPE(p);
    /* a typed array answers for names that can be numbers, and has any other like an ordinary object */
    view = kind == ACC_GET && is_typed_array(JS_CLASS(p)) && JS_VALUE_GET_TAG(key) == JS_TAG_STRING &&
           JS_VALUE_GET_STRING(key)->atom_type == JS_ATOM_TYPE_STRING && !js_atom_like_number(rt, js_get_atom_index(rt, JS_VALUE_GET_STRING(key)));
    symbol = JS_VALUE_GET_TAG(key) == JS_TAG_SYMBOL && jit_symbols_plain(p);
    if (kind == ACC_BRAND) {
        if (JS_VALUE_GET_TAG(key) != JS_TAG_OBJECT)
            return 0;
    } else if (kind == ACC_MARK) {
        JSPlace q;

        /* the first instance makes the brand */
        if (JS_VALUE_GET_TAG(key) != JS_TAG_OBJECT || find_own_property(&q, JS_VALUE_GET_OBJ(key), JS_ATOM_Private_brand) == NULL)
            return 0;
        atom = js_symbol_to_atom(ctx, js_place_get(q));
    } else if (kind != ACC_DEFINE || !JS_IsUndefined(key)) {
        /* some exotic objects answer for a symbol themselves, none for a private name */
        if (JS_VALUE_GET_TAG(key) == JS_TAG_SYMBOL &&
            ((kind != ACC_GET && kind != ACC_PUT) || symbol || private))
            atom = js_symbol_to_atom(ctx, key);
        else if (JS_VALUE_GET_TAG(key) == JS_TAG_STRING && (kind == ACC_DEFINE || !JO_W(p)->is_exotic || view) && JS_VALUE_GET_STRING(key)->atom_type == JS_ATOM_TYPE_STRING)
            atom = js_get_atom_index(rt, JS_VALUE_GET_STRING(key));
        else
            return 0;
    }
    for (i = 0; i < jf->naccs && jf->accs[i].pc != pc; i++)
        ;
    a = i < jf->naccs ? &jf->accs[i] : NULL;
    if (a != NULL) {
        if (a->many)
            return 0;
        for (i = 0; i < a->n; i++)
            if (a->w[i].sh == sh && js_same_value_bits(a->key, key))
                return 0;
    }
    if (kind == ACC_BRAND) {
        if (JS_CheckBrand(ctx, o, key) <= 0) {
            if (rt->current_exception != JS_UNINITIALIZED)
                JS_FreeValue(ctx, JS_GetException(ctx));
            return 0;
        }
    } else if (kind == ACC_MARK) {
        /* where the shape led when the interpreter did it last time */
        to = find_hashed_shape_prop(rt, sh, atom, JS_PROP_C_W_E, JS_ROOM(p));
        if (to == NULL || JO_W(p)->is_exotic || !JS_EXTENSIBLE(p))
            return 0;
        off = (uint32_t)sh->prop_count;
    } else if (kind == ACC_DEFINE) {
        JSPutAddEntry *e = js_putadd_probe_def(rt, sh, atom);

        if (JO_W(p)->is_exotic || !JS_EXTENSIBLE(p))
            return 0;
        if (e != NULL) {
            to = e->to_shape;
            off = e->off;
        } else {
            JSPlace q;
            JSShapeProperty *prs = find_own_property(&q, p, atom);

            /* what is there already is written over; else where the shape led last time */
            if (prs != NULL ? prs->flags != JS_PROP_C_W_E : (to = find_hashed_shape_prop(rt, sh, atom, JS_PROP_C_W_E, JS_ROOM(p))) == NULL)
                return 0;
            off = prs != NULL ? js_place_no(p, q) : (uint32_t)sh->prop_count;
        }
    } else {
        JSPlace q;
        JSShapeProperty *prs = find_own_property(&q, p, atom);

        if (prs == NULL && kind == ACC_PUT && JS_EXTENSIBLE(p) &&
            !private) {
            /* a new property: where the shape led last time, when nothing it inherits from was in the way */
            JSPutAddEntry *e = js_putadd_probe(rt, sh, atom);

            if (e != NULL && JS_LEADS(p, e->to_shape)) {
                to = e->to_shape;
                off = e->off;
            } else {
                if (JO_W(p)->is_exotic || rt->ic_put_epoch >= JS_IC_EPOCH_MAX || !ic_store_is_plain_add(sh, atom) ||
                    (to = find_hashed_shape_prop(rt, sh, atom, JS_PROP_C_W_E, JS_ROOM(p))) == NULL)
                    return 0;
                off = (uint32_t)sh->prop_count;
            }
        } else {
            elsewhere = kind == ACC_GET && prs == NULL && (!JO_W(p)->is_exotic || view) && !private;
            if (!elsewhere && (prs == NULL || (prs->flags & JS_PROP_TMASK) || (kind == ACC_PUT && !(prs->flags & JS_PROP_WRITABLE))))
                return 0;
            off = elsewhere ? 0 : js_place_no(p, q);
        }
    }
    js_fnbc_gc_force_trace(rt, jf->b);
    if (a == NULL) {
        if (!jit_room(rt, &jf->accs, sizeof(jf->accs[0]), &jf->caccs, jf->naccs + 1))
            return 0;
        a = &jf->accs[jf->naccs++];
        memset(a, 0, sizeof(*a));
        a->pc = pc;
        a->kind = (uint8_t)kind;
        a->key = JS_IsUndefined(key) ? key : jit_keep(rt, key);
        first = 1;
    } else if (a->n == countof(a->w) || !js_same_value_bits(a->key, key)) {
        for (i = 0; i < a->n; i++) {
            js_free_shape(rt, a->w[i].sh);
            if (a->w[i].to) js_free_shape(rt, a->w[i].to);
        }
        a->n = 0;
        a->many = 1;
        return 1;
    }
    if (elsewhere)
        return prof_get2(ctx, jf, o, atom, (int)JIT_KEY_AT(pc), 0) | first;
    a->w[a->n].sh = js_dup_shape(sh);
    a->w[a->n].to = to != NULL ? js_dup_shape(to) : NULL;
    a->w[a->n].epoch = (uint16_t)rt->ic_put_epoch;
    a->w[a->n++].off = off;
    return 1;
}

/* The interpreter reads `return this.x` and `return this.#x` without running the getter (regvm_trivial_getter), so nothing would be known about that read
   when the getter is built into its caller. It is noted here, for the receiver the getter was found for. */
static void prof_trivial(JSContext *ctx, JSObject *getter, JSValue recv)
{
    JSFunctionBytecode *cb = jit_bc_of(JIT_OBJVAL(getter));
    const uint8_t *c;
    JSJitFn *cf;
    JSAtom atom;

    if (cb == NULL || !regvm_trivial_getter(ctx->rt, cb) || (cf = jit_fn(ctx->rt, cb)) == NULL)
        return;
    c = cb->regvm_code;
    if (cb->acc_state == 3) {
        prof_acc(ctx, cf, cb->regvm_len == 21 ? 11 : 8, ACC_GET, recv, *getter->u.func.var_refs[cb->acc_atom]->pvalue, JS_ATOM_NULL);
        return;
    }
    atom = cb->acc_atom;
    prof_get2(ctx, cf, recv, atom, get_u16(c + (cb->regvm_len == 14 ? 9 : cb->regvm_len == 17 ? 12 : 13)), 1);
}

/* A store by name is about to happen to `p`, which then has the shape *psh. *psh becomes the shape it has after it, NULL if that is not known.
   Shapes that the instruction's inline cache holds are not noted. */
static int prof_store(JSContext *ctx, JSJitFn *jf, JSObject *p, JSShape **psh, JSAtom atom, int site)
{
    JSRuntime *rt = ctx->rt;
    JSFunctionBytecode *b = jf->b;
    JSShape *sh = *psh, *to = NULL;
    uint32_t i, off, n = (uint32_t)b->regvm_pic_count;
    JSPutAddEntry *e;
    JSJitAcc *a = NULL;
    JSPlace q;
    JSShapeProperty *prs = sh == JS_SHAPE(p) ? find_own_property(&q, p, atom) : NULL;

    *psh = NULL;
    if (site == (int)REG_IC_NONE || (uint32_t)site >= n)
        return 0;
    if (prs != NULL) {
        if ((prs->flags & (JS_PROP_TMASK | JS_PROP_LENGTH | JS_PROP_WRITABLE)) != JS_PROP_WRITABLE)
            return 0;
        off = js_place_no(p, q);
        *psh = sh;
        if (b->regvm_pic != NULL && REG_PIC_KIND(&b->regvm_pic[site]) == REG_PIC_OWN_W && b->regvm_pic[site].shape == sh)
            return 0;
    } else {
        if (!JS_EXTENSIBLE(p))
            return 0;
        if (b->regvm_pic != NULL && b->regvm_pic[n + site].kind == REG_PIC_ADD_W && b->regvm_pic[n + site].shape == sh &&
            b->regvm_pic[n + site].misses == (uint16_t)rt->ic_put_epoch && JS_LEADS(p, REGVM_PIC_HOLDERS(b)[n + site])) {
            *psh = REGVM_PIC_HOLDERS(b)[n + site];
            return 0;
        }
        e = js_putadd_probe(rt, sh, atom);
        if (e == NULL || !JS_LEADS(p, e->to_shape))
            return 0;
        to = e->to_shape;
        off = e->off;
        *psh = to;
    }
    for (i = 0; i < jf->naccs && jf->accs[i].pc != JIT_STORE_AT(site); i++)
        ;
    if (i < jf->naccs) {
        a = &jf->accs[i];
        if (a->many)
            return 0;
        for (i = 0; i < a->n; i++)
            if (a->w[i].sh == sh) {
                if (a->w[i].to == to && a->w[i].epoch == (uint16_t)rt->ic_put_epoch)
                    return 0;
                a->w[i].epoch = (uint16_t)rt->ic_put_epoch;     /* noted when the prototypes were others */
                if (a->w[i].to == to)
                    return to != NULL;
                if (to != NULL)
                    js_dup_shape(to);
                if (a->w[i].to != NULL)
                    js_free_shape(rt, a->w[i].to);
                a->w[i].to = to;
                a->w[i].off = off;
                return 1;
            }
    }
    js_fnbc_gc_force_trace(rt, b);
    if (a == NULL) {
        if (!jit_room(rt, &jf->accs, sizeof(jf->accs[0]), &jf->caccs, jf->naccs + 1))
            return 0;
        a = &jf->accs[jf->naccs++];
        memset(a, 0, sizeof(*a));
        a->pc = JIT_STORE_AT(site);
        a->kind = ACC_STORE;
        a->key = JS_UNDEFINED;
    } else if (a->n == countof(a->w)) {
        for (i = 0; i < a->n; i++) {
            js_free_shape(rt, a->w[i].sh);
            if (a->w[i].to) js_free_shape(rt, a->w[i].to);
        }
        a->n = 0;
        a->many = 1;
        return 1;
    }
    if (b->regvm_pic != NULL && a->n + 2 <= (int)countof(a->w)) {
        /* what the cache holds now it will not hold when the code is made: this shape takes its place */
        const JSRegPIC *c = &b->regvm_pic[to != NULL ? n + site : site];
        int kind = to != NULL ? REG_PIC_ADD_W : REG_PIC_OWN_W;

        for (i = 0; i < a->n && a->w[i].sh != c->shape; i++)
            ;
        if (REG_PIC_KIND(c) == kind && c->shape != NULL && c->shape != sh && i == a->n && (to == NULL || c->misses == (uint16_t)rt->ic_put_epoch)) {
            a->w[a->n].sh = js_dup_shape(c->shape);
            a->w[a->n].to = to != NULL ? js_dup_shape(REGVM_PIC_HOLDERS(b)[n + site]) : NULL;
            a->w[a->n].epoch = (uint16_t)rt->ic_put_epoch;
            a->w[a->n++].off = kind == REG_PIC_OWN_W ? JS_SLOT_NO(c->shape, c->slot_off) : c->slot_off / (uint32_t)sizeof(JSProperty);
        }
    }
    a->w[a->n].sh = js_dup_shape(sh);
    a->w[a->n].to = to != NULL ? js_dup_shape(to) : NULL;
    a->w[a->n].epoch = (uint16_t)rt->ic_put_epoch;
    a->w[a->n++].off = off;
    return 1;
}

/* The right side of `instanceof`: a function that says itself what its instances are has to be asked; for all others the shapes of the
   function and of those it inherits from show that it does not, and where its `prototype` is. */
static int prof_instof(JSContext *ctx, JSJitFn *jf, uint32_t pc, JSValue f)
{
    JSRuntime *rt = ctx->rt;
    JSShape *sh[countof(((JSJitAcc *)0)->w)];
    JSJitAcc *a = NULL;
    JSObject *p, *q;
    JSPlace pr;
    JSShapeProperty *prs;
    uint32_t i, n = 0;

    if (JS_VALUE_GET_TAG(f) != JS_TAG_OBJECT)
        return 0;
    p = JS_VALUE_GET_OBJ(f);
    for (q = p;; q = JS_SHAPE(q)->proto) {
        if (q == NULL || n == countof(sh) || (JS_CLASS(q) != JS_CLASS_BYTECODE_FUNCTION && JS_CLASS(q) != JS_CLASS_C_FUNCTION) || JO_W(q)->is_exotic ||
            !JS_SHAPE(q)->is_hashed || find_own_property1(q, JS_ATOM_Symbol_hasInstance))
            return 0;
        sh[n++] = JS_SHAPE(q);
        if (JS_SHAPE(q)->proto == JS_VALUE_GET_OBJ(ctx->function_proto))
            break;
    }
    prs = find_own_property(&pr, p, JS_ATOM_prototype);
    if (prs == NULL || (prs->flags & JS_PROP_TMASK) || JS_VALUE_GET_TAG(js_place_get(pr)) != JS_TAG_OBJECT)
        return 0;
    for (i = 0; i < jf->naccs; i++)
        if (jf->accs[i].pc == pc)
            a = &jf->accs[i];
    js_fnbc_gc_force_trace(rt, jf->b);
    if (a != NULL) {
        if (a->many)
            return 0;
        if (js_same_value_bits(a->key, f) && a->n == n) {
            for (i = 0; i < n && a->w[i].sh == sh[i]; i++)
                ;
            if (i == n)
                return 0;
        }
        for (i = 0; i < a->n; i++)
            js_free_shape(rt, a->w[i].sh);
        a->n = 0;
        if (!js_same_value_bits(a->key, f)) {
            a->many = 1;
            return 1;
        }
    } else {
        if (!jit_room(rt, &jf->accs, sizeof(jf->accs[0]), &jf->caccs, jf->naccs + 1))
            return 0;
        a = &jf->accs[jf->naccs++];
        memset(a, 0, sizeof(*a));
        a->pc = pc;
        a->kind = ACC_INSTOF;
        a->key = jit_keep(rt, f);
    }
    for (i = 0; i < n; i++) {
        memset(&a->w[i], 0, sizeof(a->w[i]));
        a->w[i].sh = js_dup_shape(sh[i]);
    }
    a->w[0].off = js_place_no(p, pr);
    a->n = (uint8_t)n;
    return 1;
}

/* An object of which a spread can be told by the shape alone. */
static JSShape *prof_spreads(JSValue v)
{
    JSObject *p;

    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
        return NULL;
    p = JS_VALUE_GET_OBJ(v);
    return JS_CLASS(p) != JS_CLASS_OBJECT || JO_W(p)->is_exotic || JO_W(p)->fast_array || !JS_SHAPE(p)->is_hashed || JS_SHAPE(p)->deleted_prop_count != 0 ? NULL : JS_SHAPE(p);
}

static int shape_index(const JSShape *sh, JSAtom atom)
{
    int i;

    for (i = 0; i < sh->prop_count; i++)
        if (get_shape_prop(sh)[i].atom == atom)
            return i;
    return -1;
}

/* `sh` with the properties that a copy from an object of shape `xs` adds, those of `es` left out; NULL when it was not made yet. */
static JSShape *prof_filled(JSRuntime *rt, JSShape *sh, JSShape *xs, const JSShape *es)
{
    const JSShapeProperty *prs = get_shape_prop(xs);
    int i, same = es == NULL && sh->prop_count == 0 && xs->prop_count > 0 && sh->proto == xs->proto;

    for (i = 0; i < xs->prop_count; i++)
        same &= prs[i].flags == JS_PROP_C_W_E;
    if (same)
        return xs;
    for (i = 0; i < xs->prop_count && sh != NULL; i++)
        if ((prs[i].flags & JS_PROP_ENUMERABLE) && (es == NULL || shape_index(es, prs[i].atom) < 0) && shape_index(sh, prs[i].atom) < 0)
            sh = find_hashed_shape_prop(rt, sh, prs[i].atom, JS_PROP_C_W_E, js_shape_room(sh));
    return sh;
}

/* An object takes the properties of others: `v` are the object, and the ones it takes from; of `{...x}` (`rest`) x, and that whose names are left out. */
static int prof_copy(JSContext *ctx, JSJitFn *jf, uint32_t pc, const JSValue *v, int n, int rest)
{
    JSRuntime *rt = ctx->rt;
    JSShape *sh[countof(jf->accs->w)], *to;
    const JSShapeProperty *prs;
    const JSObject *q;
    JSJitAcc *a = NULL;
    int i, k, known = 0;

    if (n > (int)countof(sh))
        return 0;
    for (i = 0; i < (int)jf->naccs; i++)
        if (jf->accs[i].pc == pc)
            a = &jf->accs[i];
    if (a != NULL && a->many)
        return 0;
    for (k = 0; k < n; k++)
        if ((sh[k] = prof_spreads(v[k])) == NULL)
            return 0;
    if (!JS_EXTENSIBLE(JS_VALUE_GET_OBJ(v[0])))
        return 0;
    if (a != NULL && a->n == n) {
        for (k = 0; k < n && a->w[k].sh == sh[k]; k++)
            ;
        known = k == n;
        if (known && (rest || a->w[0].epoch == (uint16_t)rt->ic_put_epoch))
            return 0;
    }
    for (k = 0; k < n; k++)
        for (i = 0, prs = get_shape_prop(sh[k]); i < sh[k]->prop_count; i++, prs++) {
            if (prs->atom == JS_ATOM_NULL || (prs->flags & JS_PROP_TMASK) || (k == 0 && prs->flags != JS_PROP_C_W_E))
                return 0;
            if (rest || k == 0)
                continue;
            /* these are stores: nothing on the way up may have the name */
            if (__JS_AtomIsTaggedInt(prs->atom) || JS_AtomGetKind(ctx, prs->atom) == JS_ATOM_KIND_PRIVATE)
                return 0;
            for (q = sh[0]->proto; q != NULL; q = JS_SHAPE(q)->proto)
                if (JS_CLASS(q) != JS_CLASS_OBJECT || JO_W(q)->is_exotic || JO_W(q)->fast_array || shape_index(JS_SHAPE(q), prs->atom) >= 0)
                    return 0;
        }
    to = sh[0];
    if (rest)
        to = prof_filled(rt, to, sh[1], n == 3 ? sh[2] : NULL);
    else
        for (k = 1; k < n && to != NULL; k++)
            to = prof_filled(rt, to, sh[k], NULL);
    if (to == NULL)
        return 0;
    if (known) {        /* something changed what stores do, but not these */
        a->w[0].epoch = (uint16_t)rt->ic_put_epoch;
        return 1;
    }
    js_fnbc_gc_force_trace(rt, jf->b);
    if (a == NULL) {
        if (!jit_room(rt, &jf->accs, sizeof(jf->accs[0]), &jf->caccs, jf->naccs + 1))
            return 0;
        a = &jf->accs[jf->naccs++];
        memset(a, 0, sizeof(*a));
        a->pc = pc;
        a->kind = rest ? ACC_COPY : ACC_ASSIGN;
        a->key = JS_UNDEFINED;
    } else {
        for (i = 0; i < a->n; i++) {
            js_free_shape(rt, a->w[i].sh);
            if (a->w[i].to)
                js_free_shape(rt, a->w[i].to);
        }
        a->n = 0;
        a->many = 1;
        return 1;
    }
    memset(a->w, 0, sizeof(a->w));
    for (k = 0; k < n; k++)
        a->w[k].sh = js_dup_shape(sh[k]);
    a->w[0].to = js_dup_shape(to);
    a->w[0].epoch = (uint16_t)rt->ic_put_epoch;
    a->n = (uint8_t)n;
    return 1;
}

static int prof_assign(JSContext *ctx, JSJitFn *jf, uint32_t pc, JSValue callee, const JSValue *argv, int argc)
{
    const JSObject *p = JS_VALUE_GET_TAG(callee) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(callee) : NULL;

    return p != NULL && argc >= 2 && JS_CLASS(p) == JS_CLASS_C_FUNCTION && p->u.cfunc.c_function.generic == js_object_assign ?
           prof_copy(ctx, jf, pc, argv, argc, 0) : 0;
}

/* The setter that a store of `atom` to `p` calls; no inline cache holds it. */
static int prof_setter(JSContext *ctx, JSJitFn *jf, JSObject *p, JSAtom atom, int site)
{
    JSRuntime *rt = ctx->rt;
    JSObject *q, *f = NULL;
    JSJitGet *g;
    uint32_t i, k = 0;

    if (site == (int)REG_IC_NONE || JO_W(p)->is_exotic || !JS_SHAPE(p)->is_hashed)
        return 0;
    for (i = 0; i < jf->ngets; i++)
        if (jf->gets[i].site == (uint32_t)site && (jf->gets[i].many || jf->gets[i].shape == JS_SHAPE(p)))
            return prof_accessor(ctx, jf, &jf->gets[i], p, 1);
    for (q = p, i = 0; q != NULL; q = JS_SHAPE(q)->proto) {
        JSPlace pr;
        JSShapeProperty *prs;

        if (JO_W(q)->is_exotic || i++ > JIT_CHAIN)
            return 0;
        prs = find_own_property(&pr, q, atom);
        if (prs != NULL) {
            if ((prs->flags & JS_PROP_TMASK) == JS_PROP_GETSET)
                f = JS_PR_GS(js_place_wide(pr)).setter;
            break;
        }
    }
    if (f == NULL)
        return 0;
    for (i = 0; i < jf->ngets; i++)
        if (jf->gets[i].site == (uint32_t)site && (++k >= JIT_GETTER_WAYS || (k >= JIT_GET_WAYS && (jf->gets[i].getter != f || q == p))))
            break;
    if (i < jf->ngets) {
        for (i = 0; i < jf->ngets; i++)
            if (jf->gets[i].site == (uint32_t)site)
                jf->gets[i].many = 1;
        return 1;
    }
    if (!jit_room(rt, &jf->gets, sizeof(jf->gets[0]), &jf->cgets, jf->ngets + 1))
        return 0;
    js_fnbc_gc_force_trace(rt, jf->b);
    g = &jf->gets[jf->ngets++];
    memset(g, 0, sizeof(*g));
    g->site = (uint32_t)site;
    g->put = 1;
    g->own = q == p;
    g->atom = atom;
    g->shape = js_dup_shape(JS_SHAPE(p));
    g->holder = JS_VALUE_GET_OBJ(jit_keep(rt, JIT_OBJVAL(q)));
    g->getter = JS_VALUE_GET_OBJ(jit_keep(rt, JIT_OBJVAL(f)));
    return 1;
}

static int prof_stores(JSContext *ctx, JSJitFn *jf, JSValue o, const int32_t *w, int step, int n)
{
    JSObject *p;
    JSShape *sh;
    int k, news = 0;

    if (JS_VALUE_GET_TAG(o) != JS_TAG_OBJECT)
        return 0;
    prof_settle(ctx->rt, jf, o);
    p = JS_VALUE_GET_OBJ(o);
    sh = JS_SHAPE(p);
    if (JO_W(p)->is_exotic || JO_W(p)->is_prototype || !sh->is_hashed)
        return 0;
    for (k = 0; k < n && sh != NULL; k++, w += step)
        news += prof_store(ctx, jf, p, &sh, (JSAtom)w[0], w[1]);
    if (n == 1 && sh == NULL && news == 0)
        news += prof_setter(ctx, jf, p, (JSAtom)w[-step], w[1 - step]);
    return news;
}

/* A function the watched one calls is watched at the same time, so that it can be compiled into its caller. */
static void prof_watch(JSContext *ctx, JSFunctionBytecode *b)
{
    JSJitFn *jf;

    if (b->jit != NULL && b->jit->state != JIT_COLD)
        return;
    if (!jit_eligible(b) || b->regvm_len > 2048)
        return;
    jf = jit_fn(ctx->rt, b);
    if (jf == NULL)
        return;
    if (jf->sup == 3)
        jit_ask(ctx->rt, jf);
    if (jf->sup != 0)
        js_jit_prof_start(ctx->rt, b, 0);
}

static JSJitCall *jit_find_call(const JSJitFn *jf, uint32_t pc)
{
    uint32_t i;

    for (i = 0; i < jf->ncalls; i++)
        if (jf->calls[i].pc == pc)
            return &jf->calls[i];
    return NULL;
}

static void jit_target_free(JSRuntime *rt, JSJitTarget *t)
{
    if (t->bc) JS_FreeValueRT(rt, JIT_BCVAL(t->bc));
    if (t->extra) JS_FreeValueRT(rt, JIT_BCVAL(t->extra));
    if (t->fobj) JS_FreeValueRT(rt, JIT_OBJVAL(t->fobj));
    memset(t, 0, sizeof(*t));
}

/* A bound function seen through to the end; see JJBound. */
typedef struct JSJitBound { JSObject *to; JSValue thisv, v[JJ_BOUND_ARGS]; int first, drop, n, spread; } JSJitBound;

/* Whether a call of an object of this class can be noted: the engine's functions, and those a host makes, of its own classes or with data of their own. */
static int jit_calls_class(JSRuntime *rt, const JSObject *p, int ctor)
{
    return JS_CLASS(p) == JS_CLASS_BYTECODE_FUNCTION || JS_CLASS(p) == JS_CLASS_C_FUNCTION ||
           (JS_CLASS(p) == JS_CLASS_ASYNC_FUNCTION && !ctor && jit_gen_plain(p->u.func.function_bytecode)) ||
#if QJS_EMBED
           (JS_CLASS(p) == JS_CLASS_HOST_FUNCTION && !ctor) ||
#endif
           (rt->class_array[JS_CLASS(p)].call != NULL && !ctor &&
            (JS_CLASS(p) == JS_CLASS_C_FUNCTION_DATA || JS_CLASS(p) == JS_CLASS_C_CLOSURE || JS_CLASS(p) >= JS_CLASS_INIT_COUNT));
}

/* What a call of the bound function `p` comes to. 0: nothing that could be made code of. Nothing in a bound function ever changes. */
static int jit_bound_of(JSRuntime *rt, JSObject *p, JSJitBound *r)
{
    int depth, i;

    memset(r, 0, sizeof(*r));
    r->thisv = JS_UNDEFINED;
    for (depth = 0; depth < 8; depth++) {
        if (JS_CLASS(p) == JS_CLASS_BOUND_FUNCTION) {
            const JSBoundFunction *bf = p->u.bound_function;

            if (r->n + bf->argc > JJ_BOUND_ARGS || JS_VALUE_GET_TAG(bf->func_obj) != JS_TAG_OBJECT)
                return 0;
            for (i = r->n; i-- > 0;)
                r->v[i + bf->argc] = r->v[i];
            for (i = 0; i < bf->argc; i++)
                r->v[i] = bf->argv[i];
            r->n += bf->argc;
            r->thisv = bf->this_val;
            r->first = 0;
            p = JS_VALUE_GET_OBJ(bf->func_obj);
        } else if (JS_CLASS(p) == JS_CLASS_C_FUNCTION && r->first == 0 && !r->spread && JS_VALUE_GET_TAG(r->thisv) == JS_TAG_OBJECT &&
                   (jit_calls_class(rt, JS_VALUE_GET_OBJ(r->thisv), 0) || JS_CLASS(JS_VALUE_GET_OBJ(r->thisv)) == JS_CLASS_BOUND_FUNCTION)) {
            /* `call` or `apply` of a function that is known */
            JSObject *f = JS_VALUE_GET_OBJ(r->thisv);

            if (p->u.cfunc.c_function.generic == js_function_call) {
                if (r->n != 0) {
                    r->thisv = r->v[0];
                    r->n--;
                    for (i = 0; i < r->n; i++)
                        r->v[i] = r->v[i + 1];
                } else {
                    r->first = ++r->drop;
                }
            } else if (p->u.cfunc.cproto == JS_CFUNC_generic_magic && p->u.cfunc.c_function.generic_magic == js_function_apply && p->u.cfunc.magic == 0 && r->n == 0) {
                r->first = ++r->drop;
                r->spread = ++r->drop;
            } else {
                break;
            }
            p = f;
        } else {
            break;
        }
    }
    r->to = p;
    return jit_calls_class(rt, p, 0);
}

/* A call is about to be made. */
static int prof_target(JSContext *ctx, JSJitFn *jf, uint32_t pc, JSValue callee, JSValue this_obj, const JSValue *argv, int argc, int ctor)
{
    JSRuntime *rt = ctx->rt;
    JSJitCall *c = jit_find_call(jf, pc);
    JSFunctionBytecode *bc = jit_bc_of(callee), *extra = NULL;
    JSObject *p = JS_VALUE_GET_TAG(callee) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(callee) : NULL;
    int k, news = 0, own = 0, bound = p != NULL && !ctor && JS_CLASS(p) == JS_CLASS_BOUND_FUNCTION;
    JSJitBound to;

    if (c == NULL) {
        if (!jit_room(rt, &jf->calls, sizeof(jf->calls[0]), &jf->ccalls, jf->ncalls + 1))
            return 0;
        c = &jf->calls[jf->ncalls++];
        memset(c, 0, sizeof(*c));
        c->pc = pc;
    }
    if (c->n == JC_MANY)
        return 0;
    if (p == NULL || (bound ? !jit_bound_of(rt, p, &to) : bc == NULL && !jit_calls_class(rt, p, ctor)))
        goto many;
    if (bound) {
        extra = jit_bc_of(JIT_OBJVAL(to.to));
        if (extra == NULL && JS_CLASS(to.to) == JS_CLASS_C_FUNCTION) {
            JSCFunctionType f = to.to->u.cfunc.c_function;

            if (f.generic == js_function_call || f.generic_magic == js_function_apply)
                extra = to.first == 0 ? jit_bc_of(to.thisv) : to.first <= argc ? jit_bc_of(argv[to.first - 1]) : NULL;
            else if (to.n != 0)
                extra = jit_bc_of(to.v[0]);
            else if (!to.spread && to.drop < argc)
                extra = jit_bc_of(argv[to.drop]);
        }
    } else if (bc == NULL && JS_CLASS(p) == JS_CLASS_C_FUNCTION) {
        if (p->u.cfunc.c_function.generic == js_function_call || p->u.cfunc.c_function.generic_magic == js_function_apply) {
            extra = jit_bc_of(this_obj);
            own = jit_is_has_own(this_obj);
        } else if (argc > 0)
            extra = jit_bc_of(argv[0]);
    } else if (bc != NULL) {
        /* a function it is given may be built into it where it calls that */
        for (k = 0; k < argc && k < 4 && extra == NULL; k++)
            extra = jit_bc_of(argv[k]);
    }
    for (k = 0; k < c->n; k++) {
        JSJitTarget *t = &c->t[k];

        if (bc != NULL ? t->bc == bc : t->bc == NULL && t->fobj == p) {
            if (ctor && bc != NULL && t->fobj != NULL && t->fobj != p) {
                JS_FreeValueRT(rt, JIT_OBJVAL(t->fobj));
                t->fobj = NULL;
                news = 1;
            }
            if (t->extra != NULL && t->extra != extra) {
                JS_FreeValueRT(rt, JIT_BCVAL(t->extra));
                t->extra = NULL;
                news = 1;
            }
            return news;
        }
    }
    if (c->n == JC_WAYS)
        goto many;
    js_fnbc_gc_force_trace(rt, jf->b);
    c->t[c->n].bc = bc ? (js_dup(JIT_BCVAL(bc)), bc) : NULL;
    c->t[c->n].fobj = bc == NULL || ctor ? JS_VALUE_GET_OBJ(jit_keep(rt, callee)) : NULL;
    c->t[c->n].extra = extra ? (js_dup(JIT_BCVAL(extra)), extra) : NULL;
    c->t[c->n].own = (uint8_t)own;
    c->n++;
    if (bc != NULL && js_field_tpl(bc) == NULL)
        prof_watch(ctx, bc);            /* one with a template of its constants does not run */
    if (extra != NULL)
        prof_watch(ctx, extra);
    if (bc == NULL && JS_CLASS(p) == JS_CLASS_ASYNC_FUNCTION)
        prof_watch(ctx, p->u.func.function_bytecode);
    return 1;
many:
    for (k = 0; k < JC_WAYS; k++)
        jit_target_free(rt, &c->t[k]);
    c->n = JC_MANY;
    return 1;
}

/* The same, and what is called through `call`, `apply` or Reflect.apply. */
static int prof_call(JSContext *ctx, JSJitFn *jf, uint32_t pc, JSValue callee, JSValue this_obj, const JSValue *argv, int argc, int ctor)
{
    JSObject *p = JS_VALUE_GET_TAG(callee) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(callee) : NULL, *q;
    JSValue f = this_obj;
    const JSValue *all = argv;
    int news = 0, n = 0, listed, nall = argc;
    JSJitCall *c;

    if (p != NULL && JS_CLASS(p) == JS_CLASS_C_FUNCTION && !ctor) {
        listed = p->u.cfunc.c_function.generic_magic == js_function_apply && p->u.cfunc.magic == 0;
        if (p->u.cfunc.c_function.generic == js_reflect_apply && argc > 0) {
            f = *argv++;
            argc--;
            listed = 1;
        }
        if ((listed || p->u.cfunc.c_function.generic == js_function_call) && JS_VALUE_GET_TAG(f) == JS_TAG_OBJECT) {
            const JSValue *v = argc > 1 ? argv + 1 : NULL;

            n = v != NULL ? argc - 1 : 0;
            q = listed && n > 0 ? jit_plain_array(ctx, v[0]) : NULL;
            if (listed) {
                n = q != NULL ? (int)min_uint32(q->u.array.count, 253) : 0;
                v = q != NULL ? JS_ARR_VALS_RD(q) : NULL;
            }
            news = prof_target(ctx, jf, JIT_GIVEN_AT(pc), f, argc > 0 ? argv[0] : JS_UNDEFINED, v, n, 0);
            if (listed && (c = jit_find_call(jf, JIT_GIVEN_AT(pc))) != NULL) {
                int list = argc > 1 && q == NULL ? 255 : argc > 1 ? n + 1 : 0;

                if (list != 0 && c->list != list && c->list != 255) {
                    c->list = (uint8_t)(c->list == 0 ? list : 255);
                    news = 1;
                }
            }
        }
    }
    return prof_target(ctx, jf, pc, callee, this_obj, all, nall, ctor) | news;
}

/* `v` comes to a place that has seen arrays of doubles. When it is an array of ints it becomes one of doubles, too, which it stays: so the place has one
   kind, and not two that compiled code would have to ask for. */
static inline void prof_doubles(JSContext *ctx, JSValue v, int seen)
{
#if QJS_PACKED_ARRAYS
    if (seen && JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(v)) == JS_CLASS_ARRAY && JO_W(JS_VALUE_GET_OBJ(v))->fast_array &&
        JS_ARR_KIND_OF(JS_VALUE_GET_OBJ(v)) == JS_ARR_KIND_INT32 && js_arr_packed_widen(ctx, JS_VALUE_GET_OBJ(v)) < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));        /* it stays as it is */
#endif
    (void)ctx; (void)v; (void)seen;
}

/* Has the element access at `pc` seen doubles? */
static inline int prof_saw_doubles(const JSJitFn *jf, uint32_t pc)
{
    const int cls = jf->fb[pc + 1];

    return (jf->fb[pc] & JF_RAN) && (JJ_IS_MIXED(cls) ? (cls & JJ_MIXED_F64) != 0 : cls < 2 * JJ_FB_BOTH && (cls & (JJ_FB_BOTH - 1)) == JJ_FB_PACKED + JJ_PACKED_F64);
}

/* The storage of an array that a method is called on, or that a loop goes over. */
static int prof_storage(JSContext *ctx, JSJitFn *jf, uint32_t pc, JSValue v)
{
    prof_doubles(ctx, v, jf->fb[pc + 1] & JJ_STORE_SAW(JJ_PACKED_F64));
#if QJS_PACKED_ARRAYS
    if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(v)) == JS_CLASS_ARRAY) {
        uint8_t now = jf->fb[pc + 1] | JJ_STORE_SAW(JS_ARR_KIND_OF(JS_VALUE_GET_OBJ(v)));

        if (now != jf->fb[pc + 1]) {
            jf->fb[pc + 1] = now;
            return 1;
        }
    }
#endif
    (void)jf; (void)pc; (void)v;
    return 0;
}

/* Record what the instruction at `ip` is about to do. Returns whether it taught anything. */
static int js_jit_prof_op(JSContext *ctx, JSRegRun *f, JSValue *fr, const uint8_t *ip, JIns *s)
{
    JSFunctionBytecode *b = f->b;
    JSJitFn *jf = b->jit;
    uint32_t pc = (uint32_t)(ip - b->regvm_code);
    const int32_t *v = s->v;
    int news = 0, k, cls;

    if (jj_decode(&ctx->rt->jit->lay, b->regvm_code, (uint32_t)b->regvm_len, pc, s) < 0)
        return 0;
#define BIN(sub, a, b)  do { FB_OR(pc, prof_bin(sub, a, b)); \
                             if (((sub) & ~REG_CMP_INVERT) == REG_BIN_INSTANCEOF) news += prof_instof(ctx, jf, pc, b); } while (0)
#define UN(sub, a)      FB_OR(pc, prof_un(sub, a))
#define GET(o, atom, site) do { if (!(jf->fb[pc] & JF_RAN)) news += prof_get_of(ctx, jf, o, (JSAtom)(atom), site); \
                                FB_OR(pc, JF_RAN); news += prof_get(ctx, jf, o, (JSAtom)(atom), site); \
                                if ((atom) == JS_ATOM_length) news += prof_length(jf, pc, o); } while (0)
#define PUT()           FB_OR(pc, JF_RAN)
#define ELEM(o, k_, v_) do { prof_doubles(ctx, o, prof_saw_doubles(jf, pc)); k = prof_elem(ctx, o, k_, v_, &cls); FB_OR(pc, k); \
                             if (!(k & JF_SHAPE)) news += prof_kind(ctx->rt->jit, jf, pc, cls); else FB_OR(pc, JF_RAN); } while (0)
    switch (s->op) {
    case ROP_binary: case ROP_compare:
        if (v[1] == REG_BIN_IN) goto in_op;
        BIN(v[1], PREG(v[2]), PREG(v[3]));
        if (s->op == ROP_compare)
            FB_OR(pc, JF_RAN);
        break;
    case ROP_binary_loc_reg: BIN(v[1], PVAR(v[2]), PREG(v[3])); break;
    case ROP_binary_reg_loc: BIN(v[1], PREG(v[2]), PVAR(v[3])); break;
    case ROP_binary_loc_loc: BIN(v[1], PVAR(v[2]), PVAR(v[3])); break;
    case ROP_binary_imm: case ROP_binary_imm_s: BIN(v[1], PREG(v[2]), js_int32(v[3])); break;
    case ROP_binary_cpool:
        if (v[3] == REG_CONST_CPOOL)
            BIN(v[1], PREG(v[2]), b->cpool[v[4]]);
        else
            FB_OR(pc, JF_NONNUM | JF_REFS);
        break;
    case ROP_instanceof: BIN(REG_BIN_INSTANCEOF, PREG(v[1]), PREG(v[2])); break;
    case ROP_mul: BIN(REG_BIN_MUL, PREG(v[1]), PREG(v[2])); break;
    case ROP_add: BIN(REG_BIN_ADD, PREG(v[1]), PREG(v[2])); break;
    case ROP_sub: BIN(REG_BIN_SUB, PREG(v[1]), PREG(v[2])); break;
    case ROP_div: BIN(REG_BIN_DIV, PREG(v[1]), PREG(v[2])); break;
    case ROP_mod: BIN(REG_BIN_MOD, PREG(v[1]), PREG(v[2])); break;
    case ROP_pow: BIN(REG_BIN_POW, PREG(v[1]), PREG(v[2])); break;
    case ROP_shr: BIN(REG_BIN_SHR, PREG(v[1]), PREG(v[2])); break;
    case ROP_bitand: case ROP_bitor: case ROP_bitxor: case ROP_shl: case ROP_sar: BIN(REG_BIN_AND, PREG(v[1]), PREG(v[2])); break;
    case ROP_lt: case ROP_lte: case ROP_gt: case ROP_gte:
    case ROP_eq: case ROP_neq: case ROP_strict_eq: case ROP_strict_neq:
        BIN(REG_BIN_LT, PREG(v[1]), PREG(v[2]));        /* only the kinds matter */
        FB_OR(pc, JF_RAN);
        break;
    case ROP_in:
    in_op: {
        JSValue key = s->op == ROP_in ? PREG(v[1]) : PREG(v[2]), o = s->op == ROP_in ? PREG(v[2]) : PREG(v[3]);

        k = prof_elem(ctx, o, key, NULL, &cls);
        if (cls == JJ_FB_STRING)
            k |= JF_SHAPE;
        FB_OR(pc, k);
        if (!(k & JF_SHAPE))
            news += prof_kind(ctx->rt->jit, jf, pc, cls);
        if (JS_VALUE_GET_TAG(key) == JS_TAG_STRING || JS_VALUE_GET_TAG(key) == JS_TAG_SYMBOL)
            news += prof_acc(ctx, jf, pc, ACC_GET, o, key, JS_ATOM_NULL);       /* what a read would find says whether there is something */
        break;
    }
    case ROP_add_imm_s: FB_OR(pc, prof_step(REG_BIN_ADD, PREG(v[1]), v[2])); break;
    case ROP_sub_imm_s: FB_OR(pc, prof_step(REG_BIN_SUB, PREG(v[1]), v[2])); break;
    case ROP_add_imm_self_s: case ROP_add_imm_self_branch: case ROP_add_imm_self_branch_s:
        FB_OR(pc, prof_step(REG_BIN_ADD, PREG(v[0]), v[1])); break;
    case ROP_sub_imm_self_s: BIN(REG_BIN_SUB, PREG(v[0]), js_int32(v[1])); break;
    case ROP_unary: UN(v[1], PREG(v[2])); break;
    case ROP_neg: UN(REG_UN_NEG, PREG(v[1])); break;
    case ROP_inc: case ROP_post_inc: UN(REG_UN_INC, PREG(v[1])); break;
    case ROP_dec: case ROP_post_dec: UN(REG_UN_DEC, PREG(v[1])); break;
    case ROP_not: UN(REG_UN_NOT, PREG(v[1])); break;
    case ROP_to_numeric: case ROP_to_number: UN(REG_UN_TO_NUMERIC, PREG(v[1])); break;
    case ROP_mul_add: case ROP_mul_sub: case ROP_add_mul: case ROP_sub_mul: {
        JSValue x = PREG(v[1]), y = PREG(v[2]), t, c;
        int sub = s->op == ROP_mul_add || s->op == ROP_add_mul ? REG_BIN_ADD : REG_BIN_SUB;

        k = prof_bin(REG_BIN_MUL, x, y);
        if ((k & JF_NONNUM) || !regvm_num_fast(REG_BIN_MUL, x, y, &t)) {
            FB_OR(pc, k | JF_NONNUM);
            break;
        }
        c = v[4] == v[0] ? t : PREG(v[4]);
        FB_OR(pc, k | (s->op == ROP_mul_add || s->op == ROP_mul_sub ? prof_bin(sub, t, c) : prof_bin(sub, c, t)));
        break;
    }
    case ROP_imm_imm: FB_OR(pc, prof_pair(v[2] >> 4, v[2] & 15, PREG(v[1]), js_int32(v[3]), js_int32(v[4]), 0)); break;
    case ROP_reg_imm: FB_OR(pc, prof_pair(v[3] >> 4, v[3] & 15, PREG(v[1]), PREG(v[2]), js_int32(v[4]), 0)); break;
    case ROP_shift_bit: FB_OR(pc, prof_pair((v[2] & 0x7f) >> 4, v[2] & 15, PREG(v[1]), js_int32(v[3]), PREG(v[4]), v[2] & 0x80)); break;
    case ROP_local_rmw_imm: case ROP_local_rmw_branch:
        if (v[0] & REG_RMW_UNARY)
            UN(v[0] & ~REG_RMW_UNARY, PVAR(v[1]));
        else
            BIN(v[0], PVAR(v[1]), js_int32(v[2]));
        break;
    case ROP_branch_cmp_reg_reg: case ROP_branch_cmp_reg_reg_s: BIN(v[0], PREG(v[1]), PREG(v[2])); break;
    case ROP_branch_cmp_imm: case ROP_branch_cmp_imm_s: BIN(v[0], PREG(v[1]), js_int32(v[2])); break;
    case ROP_branch_cmp_loc_loc: BIN(v[0], PVAR(v[1]), PVAR(v[2])); break;
    case ROP_branch_cmp_loc_reg: BIN(v[0], PVAR(v[1]), PREG(v[2])); break;
    case ROP_branch_cmp_reg_loc: BIN(v[0], PREG(v[1]), PVAR(v[2])); break;
    case ROP_branch_lt_s: case ROP_branch_nlt_s: case ROP_branch_lte_s: case ROP_branch_nlte_s: case ROP_branch_gt_s:
    case ROP_branch_ngt_s: case ROP_branch_gte_s: case ROP_branch_ngte_s:
        BIN(REG_BIN_LT, PREG(v[0]), PREG(v[1])); break;
    case ROP_branch_eq_s: case ROP_branch_neq_s: BIN(REG_BIN_EQ, PREG(v[0]), PREG(v[1])); break;
    case ROP_inc_branch_lt: case ROP_inc_branch_lt_s:
        FB_OR(pc, prof_un(REG_UN_INC, PREG(v[0])) | prof_kinds(PREG(v[0]), PREG(v[1]))); break;

    case ROP_get_field: case ROP_get_field_own: case ROP_get_field2: case ROP_get_field2_own:
        GET(PREG(v[1]), v[2], v[3]); break;
    case ROP_get_this_field: case ROP_get_this_field2:
        if (JS_VALUE_GET_TAG(THIS_RECV) != JS_TAG_OBJECT)
            FB_OR(pc, JF_TYPE);
        GET(THIS_RECV, v[2], v[3]); break;
    case ROP_load_this:
        if (JS_VALUE_GET_TAG(THIS_RECV) != JS_TAG_OBJECT)
            FB_OR(pc, JF_TYPE);
        break;
    case ROP_get_local_field: GET(PVAR(v[1]), v[2], v[3]); break;
    case ROP_get_local_field_0: case ROP_get_local_field_1: case ROP_get_local_field_2: case ROP_get_local_field_3:
        GET(PVAR(s->op - ROP_get_local_field_0), v[1], v[2]); break;
    case ROP_get_arg_field: GET(PARG(v[1]), v[2], v[3]); break;
    case ROP_get_field_chain: case ROP_get_field_chain_own:
        GET(PREG(v[1]), v[2], v[3]);
        if (JS_VALUE_GET_TAG(PREG(v[1])) == JS_TAG_OBJECT) {
            JSValue first = prof_plain(PREG(v[1]), (JSAtom)v[2]);

            if (v[6] == JS_ATOM_length)
                news += prof_length(jf, pc, first);
            else
                news += prof_get(ctx, jf, first, (JSAtom)v[6], v[7]);
        }
        break;
    case ROP_put_field: case ROP_put_field_xfer: case ROP_put_field_cn: case ROP_put_field2: case ROP_put_field3:
        PUT();
        news += prof_stores(ctx, jf, PREG(v[0]), &v[1], 3, s->op == ROP_put_field3 ? 3 : s->op == ROP_put_field2 ? 2 : 1);
        break;
    case ROP_get_global:
        PUT(); break;
    case ROP_get_element:
        ELEM(PREG(v[1]), PREG(v[2]), NULL);
        if (JS_VALUE_GET_TAG(PREG(v[2])) == JS_TAG_STRING || JS_VALUE_GET_TAG(PREG(v[2])) == JS_TAG_SYMBOL)
            news += prof_acc(ctx, jf, pc, ACC_GET, PREG(v[1]), PREG(v[2]), JS_ATOM_NULL);
        break;
    case ROP_put_element: case ROP_put_element_xfer: {
        JSValue val = PREG(v[2]);

        ELEM(PREG(v[0]), PREG(v[1]), &val);
        if (JS_VALUE_GET_TAG(PREG(v[1])) == JS_TAG_STRING || JS_VALUE_GET_TAG(PREG(v[1])) == JS_TAG_SYMBOL)
            news += prof_acc(ctx, jf, pc, ACC_PUT, PREG(v[0]), PREG(v[1]), JS_ATOM_NULL);
        break;
    }
    case ROP_get_length: {
        JSValue o = PREG(v[1]);

        if (tag_is_string(JS_VALUE_GET_TAG(o)))
            news += prof_class(jf, pc, 1);
        else if (JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(o)) == JS_CLASS_ARRAY)
            news += prof_class(jf, pc, 0);
        else if (JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT && jit_ta_plain(ctx, JS_VALUE_GET_OBJ(o))) {
            jf->ta_len |= (uint16_t)(1 << (JS_CLASS(JS_VALUE_GET_OBJ(o)) - JS_CLASS_UINT8C_ARRAY));
            news += prof_length_kind(jf, pc, JJ_LEN_TA + (JS_CLASS(JS_VALUE_GET_OBJ(o)) - JS_CLASS_UINT8C_ARRAY));
        } else if (JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT)
            news += prof_length_kind(jf, pc, JJ_LEN_NAME);
        else
            FB_OR(pc, JF_RAN | JF_SHAPE);
        if (jf->fb[pc + 1] == JJ_LEN_NAME && JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT)
            news += prof_acc(ctx, jf, pc, ACC_GET, o, JS_MKPTR(JS_TAG_STRING, ctx->rt->atom_array[JS_ATOM_length]), JS_ATOM_NULL);
        if (jf->fb[pc + 1] == 255)
            FB_OR(pc, JF_SHAPE);
        break;
    }
    case ROP_call:
        FB_OR(pc, JF_RAN);
        news += prof_call(ctx, jf, pc, PREG(v[1]), JS_UNDEFINED, &PREG(v[2]), v[3], 0) + prof_assign(ctx, jf, pc, PREG(v[1]), &PREG(v[2]), v[3]); break;
    case ROP_call_method:
        FB_OR(pc, JF_RAN);
        news += prof_storage(ctx, jf, pc, PREG(v[2])) + prof_call(ctx, jf, pc, PREG(v[1]), PREG(v[2]), &PREG(v[3]), v[4], 0) + prof_assign(ctx, jf, pc, PREG(v[1]), &PREG(v[3]), v[4]); break;
    case ROP_construct:
        FB_OR(pc, JF_RAN);
        news += prof_call(ctx, jf, pc, PREG(v[1]), JS_UNDEFINED, &PREG(v[3]), v[4], 1); break;
    case ROP_init_ctor:                 /* the parent's constructor gets the same arguments */
        FB_OR(pc, JF_RAN);
        if (f->func != NULL && JS_SHAPE(f->func)->proto != NULL)
            news += prof_call(ctx, jf, pc, JIT_OBJVAL(JS_SHAPE(f->func)->proto), JS_UNDEFINED, f->arg_buf, f->argc, 1);
        break;
    case ROP_tail_call:
        FB_OR(pc, JF_RAN);
        news += prof_call(ctx, jf, pc, PREG(v[0]), JS_UNDEFINED, &PREG(v[1]), v[2], 0) + prof_assign(ctx, jf, pc, PREG(v[0]), &PREG(v[1]), v[2]); break;
    case ROP_tail_call_method:
        FB_OR(pc, JF_RAN);
        news += prof_storage(ctx, jf, pc, PREG(v[1])) + prof_call(ctx, jf, pc, PREG(v[0]), PREG(v[1]), &PREG(v[2]), v[3], 0) + prof_assign(ctx, jf, pc, PREG(v[0]), &PREG(v[2]), v[3]); break;
    case ROP_apply: {
        JSObject *w = JS_VALUE_GET_TAG(PREG(v[1] + 2)) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(PREG(v[1] + 2)) : NULL;
        int n = w != NULL && JS_CLASS(w) == JS_CLASS_ARRAY && JO_W(w)->fast_array && JS_ARR_GENERIC(w) ? (int)min_uint32(w->u.array.count, 255) : 0;

        FB_OR(pc, JF_RAN);
        news += prof_call(ctx, jf, pc, PREG(v[1]), PREG(v[1] + 1), n ? JS_ARR_VALS_RD(w) : NULL, n, v[2] != 0);
        break;
    }
    case ROP_super_get:
        news += prof_super(ctx, jf, pc, PREG(v[2]), PREG(v[3])); break;
    case ROP_append: {
        JSObject *w = JS_VALUE_GET_TAG(PREG(v[0] + 2)) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(PREG(v[0] + 2)) : NULL;
        int n = w != NULL && JS_CLASS(w) == JS_CLASS_ARRAY && JO_W(w)->fast_array && JS_ARR_PLAIN(w) && w->u.array.count <= 8 ?
                (int)w->u.array.count + 1 : 255, o = jf->fb[pc + 1];

        /* always so many elements? */
        FB_OR(pc, JF_RAN);
        if (o != n && o != 255) {
            jf->fb[pc + 1] = (uint8_t)(o == 0 ? n : 255);
            news++;
        }
        break;
    }
    case ROP_init_fields:
        FB_OR(pc, JF_RAN);
        news += prof_call(ctx, jf, pc, PREG(v[1]), PREG(v[2]), NULL, 0, 0); break;
    case ROP_get_private:
        FB_OR(pc, JF_RAN);
        news += prof_acc(ctx, jf, pc, ACC_GET, PREG(v[1]), PREG(v[2]), JS_ATOM_NULL); break;
    case ROP_put_private:
        FB_OR(pc, JF_RAN);
        news += prof_acc(ctx, jf, pc, ACC_PUT, PREG(v[0]), PREG(v[2]), JS_ATOM_NULL); break;
    case ROP_define_private:
        FB_OR(pc, JF_RAN);
        news += prof_acc(ctx, jf, pc, ACC_DEFINE, PREG(v[1]), PREG(v[2]), JS_ATOM_NULL); break;
    case ROP_define_field:
        FB_OR(pc, JF_RAN);
        news += prof_acc(ctx, jf, pc, ACC_DEFINE, PREG(v[0]), JS_UNDEFINED, (JSAtom)v[1]); break;
    case ROP_copy_props:
        FB_OR(pc, JF_RAN);
        {
            JSValue c[3] = { PREG(v[0]), PREG(v[1]), PREG(v[2]) };

            news += prof_copy(ctx, jf, pc, c, JS_VALUE_GET_TAG(c[2]) == JS_TAG_OBJECT ? 3 : 2, 1);
            break;
        }
    case ROP_define_element:
        FB_OR(pc, JF_RAN);
        news += prof_acc(ctx, jf, pc, ACC_DEFINE, PREG(v[0]), PREG(v[1]), JS_ATOM_NULL); break;
    case ROP_check_brand:
        FB_OR(pc, JF_RAN);
        news += prof_acc(ctx, jf, pc, ACC_BRAND, PREG(v[0]), PREG(v[1]), JS_ATOM_NULL); break;
    case ROP_add_brand:
        FB_OR(pc, JF_RAN);
        news += prof_acc(ctx, jf, pc, ACC_MARK, PREG(v[0]), PREG(v[1]), JS_ATOM_NULL); break;
    case ROP_iter_start:
        FB_OR(pc, jit_iter_cursor(ctx, PREG(v[0])) ? JF_RAN | (JS_SHAPE(JS_VALUE_GET_OBJ(PREG(v[0]))) != ctx->array_shape ? JF_OVERFLOW : 0) :
              JS_VALUE_GET_TAG(PREG(v[0])) == JS_TAG_STRING && js_string_iteration_pristine(ctx) ? JF_RAN | JF_TYPE : JF_RAN | JF_SHAPE); break;
    case ROP_iter_next: {
        JSValue it = PREG(v[0]), nx = PREG(v[0] + 1);

        news += prof_storage(ctx, jf, pc, it);
        FB_OR(pc, JF_RAN | (JS_VALUE_GET_TAG(it) == JS_TAG_OBJECT && JS_VALUE_GET_TAG(nx) == JS_TAG_OBJECT &&
                            (jit_map_pairs(JS_VALUE_GET_OBJ(it), JS_VALUE_GET_OBJ(nx)) || jit_array_steps(JS_VALUE_GET_OBJ(it), JS_VALUE_GET_OBJ(nx)) == 2) ? JF_NONNUM : JF_FLOAT));
        /* the keys or the values of a Map or Set */
        if (JS_VALUE_GET_TAG(it) == JS_TAG_OBJECT && (JS_CLASS(JS_VALUE_GET_OBJ(it)) == JS_CLASS_MAP_ITERATOR || JS_CLASS(JS_VALUE_GET_OBJ(it)) == JS_CLASS_SET_ITERATOR) &&
            JS_VALUE_GET_OBJ(it)->u.map_iterator_data->kind != JS_ITERATOR_KIND_KEY_AND_VALUE)
            FB_OR(pc, JF_BOUNDS);
        break;
    }
    case ROP_to_propkey2: {
        int t = JS_VALUE_GET_TAG(PREG(v[1]));

        FB_OR(pc, JF_RAN | (JS_VALUE_GET_TAG(PREG(v[2])) != JS_TAG_OBJECT ? JF_TYPE : 0) |
                  (t == JS_TAG_INT ? 0 : JS_TAG_IS_FLOAT64(t) ? JF_FLOAT : t == JS_TAG_STRING || t == JS_TAG_STRING_ROPE ? JF_NONNUM :
                   t == JS_TAG_SYMBOL ? JF_SHAPE : JF_TYPE));
        break;
    }
    case ROP_check_object: FB_OR(pc, JF_RAN | (JS_VALUE_GET_TAG(PREG(v[0])) != JS_TAG_OBJECT ? JF_TYPE : 0)); break;
    case ROP_apply_arguments:
        FB_OR(pc, JF_RAN);
        if (js_args_apply_is_builtin(PREG(v[0] + 1)) == NULL)
            FB_OR(pc, JF_SHAPE);
        else
            news += prof_call(ctx, jf, pc, PREG(v[0]), PREG(v[0] + 2), f->arg_buf, f->argc, 0);
        break;
    default:
        break;
    }
#undef BIN
#undef UN
#undef GET
#undef PUT
#undef ELEM
    return news != 0;
}

/* Watch the function from its next frame on. `again`: its code was thrown away; what is known already stays. Then this may run in the
   middle of a store, so nothing is allocated. */
/* Room for what is learned about a function; whether there is some. */
static int jit_fb_make(JSRuntime *rt, JSFunctionBytecode *b)
{
    JSJitFn *jf = b->jit;
    uint32_t pc = 0, len = (uint32_t)b->regvm_len;

    if (jf->fb != NULL)
        return 1;
    jf->fb = js_mallocz_rt(rt, 2 * (size_t)(len + 2));          /* and JJFn.fbx behind it */
    jf->fb2 = js_mallocz_rt(rt, len + 2);
    if (jf->fb == NULL || jf->fb2 == NULL) {
        js_free_rt(rt, jf->fb);
        js_free_rt(rt, jf->fb2);
        jf->fb = jf->fb2 = NULL;
        return 0;
    }
    while (pc < len && rt->jit->lay.opsize[b->regvm_code[pc]] != 0) {
        pc += rt->jit->lay.opsize[b->regvm_code[pc]];
        jf->nins++;
    }
    return 1;
}

static void js_jit_prof_start(JSRuntime *rt, JSFunctionBytecode *b, int again)
{
    JSJitFn *jf = b->jit;

    if (QJS_JIT_AHEAD || (rt->jit->image != NULL && again && (!jf->watched || im_only(rt->jit)))) {
        /* its code was made beforehand: it was never watched, or never is */
        if (!im_only(rt->jit))
            jf->state = JIT_COLD;
        js_jit_set_tab(rt, b);
        return;
    }
    if (!jf->watched) {
        if ((jf->fb == NULL && again) || !jit_fb_make(rt, b)) {
            jf->state = JIT_REFUSED;
            js_jit_set_tab(rt, b);
            return;
        }
        jf->watched = 1;
        if (rt->jit->speed != NULL)
            js_jit_speed_seed(rt->jit, jf);
    }
    jf->state = JIT_PROF;
    jf->seen = jf->quiet = 0;
    jf->budget = again ? 2000 + 8 * jf->nins : 20000 + 64 * jf->nins;
    js_jit_set_tab(rt, b);
}

/* Is a function this one calls still being watched, with something left to learn? */
static int prof_waits(const JSJitFn *jf)
{
    uint32_t i;

    for (i = 0; i < jf->ncalls; i++) {
        const JSJitCall *c = &jf->calls[i];
        const JSFunctionBytecode *bc = c->n == 1 ? (c->t[0].bc ? c->t[0].bc : c->t[0].extra) : NULL;

        if (bc != NULL && bc != jf->b && bc->jit != NULL && JIT_IS_PROF(bc->jit->state) && bc->jit->quiet < 2 * bc->jit->nins)
            return 1;
    }
    return 0;
}

/* What there is to watch in each instruction: most only move values, and of those it is only noted that they ran. */
enum { PROF_SILENT = 1, PROF_BRANCH = 2 };

static void prof_ops_init(JSJit *J)
{
    static const uint8_t silent[] = {
        ROP_array_const, ROP_array_from, ROP_branch, ROP_branch_s, ROP_branch_if, ROP_branch_if_not, ROP_branch_null, ROP_branch_not_null,
        ROP_branch_nullish, ROP_branch_not_nullish, ROP_catch_enter, ROP_close_local, ROP_get_arg, ROP_get_arg2, ROP_get_local, ROP_get_local_check,
        ROP_get_local_s0, ROP_get_local_s1, ROP_get_local_s2, ROP_get_local_s3, ROP_get_var_ref, ROP_get_var_ref_check, ROP_load_const,
        ROP_load_false, ROP_load_i32, ROP_load_i8, ROP_load_i8_s, ROP_load_null, ROP_load_true, ROP_load_undefined, ROP_local_check,
        ROP_local_check_init, ROP_local_uninit, ROP_make_closure, ROP_move, ROP_move2, ROP_move_s, ROP_move_xfer, ROP_new_object, ROP_put_arg,
        ROP_put_arg_xfer, ROP_put_local, ROP_put_local_check, ROP_put_local_s0, ROP_put_local_s1, ROP_put_local_s2, ROP_put_local_s3,
        ROP_put_local_xfer, ROP_put_local_xfer_s0, ROP_put_local_xfer_s1, ROP_put_local_xfer_s2, ROP_put_local_xfer_s3, ROP_put_var_ref,
        ROP_put_var_ref_check, ROP_return, ROP_return_undefined, ROP_slot_get, ROP_slot_put, ROP_typeof, ROP_var_ref_check,
        ROP_var_ref_check_init,
    };
    JIns s;
    uint32_t i;

    memset(&s, 0, sizeof(s));
    for (i = 0; i < ROP_COUNT && i < 256; i++) {
        s.op = (uint8_t)i;
        J->prof_op[i] = J->lay.opsize[i] != 0 && jj_cond_branch(&s) ? PROF_BRANCH : 0;
    }
    for (i = 0; i < countof(silent); i++)
        J->prof_op[silent[i]] |= PROF_SILENT;
}

/* Watch one instruction. Returns the table the frame goes on with. */
static __attribute__((noinline)) const void *js_jit_profile(JSContext *ctx, JSRegRun *f, JSValue *fr, const uint8_t *ip)
{
    JSJit *J = ctx->rt->jit;
    JSFunctionBytecode *b = f->b;
    JSJitFn *jf = b->jit;
    uint32_t pc = (uint32_t)(ip - b->regvm_code);
    int news = 0, teach, op;

    teach = jf != NULL && !JIT_IS_PROF(jf->state) && jf->fb != NULL && J->teach_left > 0 && --J->teach_left > 0;
    if (unlikely(jf == NULL || (!JIT_IS_PROF(jf->state) && !teach)))
        return f->jk = jit_watch_tab(J, b);         /* another frame of the function finished it, or it has taught enough after an exit */
    if (unlikely(pc >= (uint32_t)b->regvm_len))
        return regvm_prof_table;                    /* the return that is not the function's own (jit_return_code) */
    if (J->br_f != NULL) {
        if (J->br_f == f && J->br_fn == jf) {
            if (pc == J->br_next)
                news = jf->fb[J->br_pc + 1] != 1, jf->fb[J->br_pc + 1] = 1;
            else
                FB_OR(J->br_pc, JF_RAN);
        }
        J->br_f = NULL;
    }
    jf->fb[(uint32_t)b->regvm_len + 2 + pc] |= 8;
    /* a poll may be far away, and while functions are watched more of them wait for their code */
    if (unlikely(JS_RELAXED_LOAD(J->ndone) != 0))
        js_jit_install(J);
    op = J->prof_op[*ip];
    if (!(op & PROF_SILENT)) {
        JIns s;

        news += js_jit_prof_op(ctx, f, fr, ip, &s);
    }
    if (op & PROF_BRANCH) {
        J->br_f = f;
        J->br_fn = jf;
        J->br_pc = pc;
        J->br_next = pc + J->lay.opsize[*ip];
    }
    if (teach)
        return regvm_prof_table;
    jf->seen++;
    jf->quiet = news ? 0 : jf->quiet + 1;
    if (likely(jf->seen < jf->budget && jf->quiet < (jf->seeded && !jf->mixed ? 2 * jf->nins + 30 : 4 * jf->nins + 1000)))
        return regvm_prof_table;
    /* the profile knows of more than was met so far, and code that knows it all is made once */
    if (jf->seen < jf->budget && (prof_waits(jf) || (jf->ways != 0 && sp_ways(jf) + jf->ways / 16 < jf->ways))) {
        jf->quiet /= 2;
        return regvm_prof_table;
    }
    J->br_f = NULL;
    jf->state = JIT_READY;
    js_jit_set_tab(ctx->rt, b);
    if (!jf->no_entry)
        js_jit_request(ctx, b, 0, !jit_unframed(b), NULL);
    if ((jf->in_loop || jf->own_loop) && !J->hurry && ctx->interrupt_counter > 1) {
        /* this frame is in a loop: go on in compiled code at its next turn */
        J->hurry = 1;
        J->hurry_left = ctx->interrupt_counter;
        ctx->interrupt_counter = 1;
    }
    return f->jk = js_jit_plain_tab(b);
}

static __attribute__((noinline)) uint8_t *REGVM_CC regvm_t_prof(REGVM_ARGS)
{
    JSJit *J = ctx->rt->jit;
    JSFunctionBytecode *b = f->b;
    JSJitFn *jf = b->jit;
    uint32_t pc = (uint32_t)(ip - b->regvm_code);

    /* What only moves a value, with nothing else to do here, is counted and no more. The first limit is the lower of the two in js_jit_profile. */
    if (likely(J->prof_op[*ip] == PROF_SILENT && jf != NULL && JIT_IS_PROF(jf->state) && jf->quiet < 2 * jf->nins && jf->seen + 1 < jf->budget &&
               J->br_f == NULL && JS_RELAXED_LOAD(J->ndone) == 0 && pc < (uint32_t)b->regvm_len)) {
        jf->fb[(uint32_t)b->regvm_len + 2 + pc] |= 8;
        jf->seen++;
        jf->quiet++;
        regvm_k = regvm_prof_table;
    } else {
        regvm_k = js_jit_profile(ctx, f, fr, ip);
    }
    __attribute__((musttail)) return regvm_threaded[*ip](REGVM_PASS);
}
