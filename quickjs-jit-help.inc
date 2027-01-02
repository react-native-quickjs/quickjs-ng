/*
 * What compiled code calls (JH_* in quickjs-jit-ir.h).
 *
 * Operands and results are borrowed. A result that was made here is adopted: its count is given up, and it is parked until the next
 * reconcile finds out whether something names it. Compiled code names in its maps only what it still needs after the call, so an operand
 * whose last use the call is has to be held here for as long as JavaScript or the collector may run.
 */

/* The place of property `i` of objects with the shape, as compiled code names it (JJ_AWAY). JJ_NOWHERE: it has no name for that. */
static uint32_t jit_slot_off(const JSShape *sh, uint32_t i)
{
    const uint32_t at = JS_BODY_OF(sh), narrow = JS_NARROW(sh) ? JJ_NARROW : 0;

    if (i > 0xffffff)
        return JJ_NOWHERE;
    if (!JS_SHAPE_OUTGROWN(sh))
        return (at + i * (uint32_t)sizeof(JSProperty)) | narrow;
    return at == offsetof(JSObject, u) ? (i << 3 | JJ_AWAY | narrow) : at == sizeof(JSObject) ? (i << 3 | JJ_AWAY | JJ_AWAY_FN) : JJ_NOWHERE;
}
/* The other way round */
static inline JSPlace jit_slot_at(JSObject *p, uint64_t off)
{
#if QJS_FIELD4
    if (off & JJ_NARROW) {
        off &= ~(uint64_t)JJ_NARROW;
        if (likely(!(off & JJ_AWAY)))
            return (JSPlace)((uintptr_t)((uint32_t *)(void *)&p->u + ((off & ~(uint64_t)7) - offsetof(JSObject, u)) / sizeof(JSProperty)) | 1);
        return (JSPlace)((uintptr_t)(*(uint32_t **)(void *)&p->u + (off >> 3)) | 1);
    }
#endif
    if (likely(!(off & JJ_AWAY)))
        return (JSPlace)(void *)((uint8_t *)p + (off & ~(uint64_t)7));
    return (JSPlace)(*(JSProperty **)(void *)((uint8_t *)p + (off & JJ_AWAY_FN ? sizeof(JSObject) : offsetof(JSObject, u))) + (off >> 3));
}
/* A new object that compiled code puts into another one without a look at its address: with QJS_FIELD4 that has to fit in 32 bits. */
static JSValue jit_low(JSContext *ctx, JSValue v)
{
#if QJS_FIELD4
    /* a host that gives the memory itself gives it anywhere, and then no object has narrow fields */
    if (unlikely(JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && (uintptr_t)JS_VALUE_GET_PTR(v) > UINT32_MAX && ctx->rt->arena_state.regions_on)) {
        JS_FreeValue(ctx, v);
        return JS_ThrowOutOfMemory(ctx);
    }
#endif
    (void)ctx;
    return v;
}

#define JIT_ENTER(ctx, n, ...) \
    JSValue hv_[] = { __VA_ARGS__ }; \
    JSJitVals h_ = { (ctx)->rt->jit->vals, hv_, (n) }; \
    (ctx)->rt->jit->vals = &h_
#define JIT_ENTER_W(ctx, w, nw, n, ...) \
    JSValue hv_[] = { __VA_ARGS__ }; \
    JSJitVals h_ = { (ctx)->rt->jit->vals, hv_, (n) }, hw_ = { &h_, (w), (uint32_t)(nw) }; \
    (ctx)->rt->jit->vals = &hw_
#define JIT_LEAVE(ctx) ((ctx)->rt->jit->vals = h_.prev)

static inline __attribute__((always_inline)) JSValue jit_out(JSContext *ctx, JSValue v)
{
    REG_ADOPT(ctx->rt, v);
    return v;
}

/* The address is held as it is from here to where it is used next, and is not worked out again from a tagged value. So a collection during an
   allocation in between finds it on the native stack (ss_scan) and leaves the block alone. */
#define JIT_HOLD(p) __asm__ volatile ("" : "+r"(p))

/* A text that was just made and that nothing names yet: it goes on the list of the values that only registers may name, without being counted up and
   down before. It is short, so nothing has to be done for its size. */
static inline __attribute__((always_inline)) JSValue jit_out_text(JSContext *ctx, JSString *q)
{
    JSValue v = JS_MKPTR(JS_TAG_STRING, q);
#if QJS_DRC
    JSRuntime *rt = ctx->rt;

    if (likely(!rt->drc_in_reconcile && rt->zct_len < rt->zct_cap)) {
        JS_REF_COUNT(q) = 0;
        JS_SET_GC_IN_ZCT(q, 1);
        rt->zct[rt->zct_len++] = v;
        return v;
    }
#endif
    return jit_out(ctx, v);
}

/* The same for the result of a join, which can also be one of the two texts or be kept by a table. */
static inline __attribute__((always_inline)) JSValue jit_out_joined(JSContext *ctx, JSValue v)
{
    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING) {
        JSString *q = JS_VALUE_GET_STRING(v);

        if (likely(JS_REF_COUNT(q) == 1 && !JS_GC_IN_ZCT(q) && q->len < 4096))
            return jit_out_text(ctx, q);
    }
    return jit_out(ctx, v);
}

/* ---- calls ---- */

/*
 * Run a function of light frames in the interpreter, entered from C. `argv` stays where it is and is held by the caller. The result is
 * owned; JS_UNINITIALIZED: it cannot run this way.
 */
static JSValue jit_call_light(JSContext *ctx, JSObject *co, JSValue this_obj, JSValue *argv, int argc, int ctor)
{
    JSRuntime *rt = ctx->rt;
    JSFunctionBytecode *b = co->u.func.function_bytecode;
    JSRegRun *prev = rt->regvm_cur, *up, *nf;
    JSValue *regs, ret, pad[JJ_MAX_CALL_ARGS];

    if (!b->regvm_light || b->is_lazy || b->func_kind != JS_FUNC_NORMAL || b->arg_count > JJ_MAX_CALL_ARGS)
        return JS_UNINITIALIZED;
    if (unlikely(js_check_stack_overflow(rt, 1024)))
        return JS_ThrowStackOverflow(ctx);
    if (unlikely(b->regvm_pic == NULL && b->regvm_pic_count != 0) && regvm_pic_ensure(rt, b) == NULL)
        return JS_ThrowOutOfMemory(ctx);
    if (argc < b->arg_count) {
        int i;

        for (i = 0; i < argc; i++)
            pad[i] = argv[i];
        for (; i < b->arg_count; i++)
            pad[i] = JS_UNDEFINED;
        argv = pad;
    }
    regvm_light_seal(rt, prev);
    if (unlikely(!regvm_light_room(rt, b->regvm_light_need + 64)))
        return JS_ThrowStackOverflow(ctx);
    nf = regvm_light_alloc(rt, &rt->jit->none, b, 0, 0, false);
    if (unlikely(nf == NULL))
        return JS_ThrowStackOverflow(ctx);
    up = regvm_light_head(prev);
    regvm_light_fill(b->realm, nf, co, b, up ? up : &rt->jit->none, 0, NULL, argv, argc, this_obj, &regs);
    nf->flags |= REGVM_FLAG_C_ENTRY;
    if (ctor) {
        nf->flags = (nf->flags & ~REGVM_FLAG_TRIVIAL_RET) | REGVM_FLAG_LIGHT_CTOR;
        nf->this_obj = js_dup(this_obj);
    }
    rt->regvm_cur = nf;
    REGVM_ENTER(b->regvm_code, regs, nf, b->realm);
    ret = nf->ret;
    regvm_light_drop(rt, nf, prev);
    return ret;
}

/* Any call. The operands are held by the caller; the result is owned. */
/* A getter or setter that is a C function, which regvm_call_native leaves to the general call. */
static __attribute__((noinline)) JSValue jit_call_accessor(JSContext *ctx, JSObject *p, JSValue this_obj, JSValue *argv, int argc)
{
    JSRuntime *rt = ctx->rt;
    JSStackFrame sf_s, *sf = &sf_s;
    JSValue r, v = argc > 0 ? argv[0] : JS_UNDEFINED;

    if (js_poll_interrupts(ctx))
        return JS_EXCEPTION;
    if (js_check_stack_overflow(rt, sizeof(JSValue)))
        return JS_ThrowStackOverflow(ctx);
    sf->prev_frame = rt->current_stack_frame;
    regvm_light_seal(rt, rt->regvm_cur);
    sf->rv_light = rt->regvm_cur;
    sf->rv_rec = NULL;
    rt->regvm_cur = NULL;
    REGVM_SET_ROOT(sf, NULL, 0);
    rt->current_stack_frame = sf;
    sf->is_strict_mode = sf->is_constructor = false;
    sf->var_ref_count = 0;
    sf->cur_func = JIT_OBJVAL(p);
    sf->arg_count = max_int(argc, p->u.cfunc.length);
    sf->arg_buf = &v;
    switch (p->u.cfunc.cproto) {
    case JS_CFUNC_getter: r = p->u.cfunc.c_function.getter(ctx, this_obj); break;
    case JS_CFUNC_getter_magic: r = p->u.cfunc.c_function.getter_magic(ctx, this_obj, p->u.cfunc.magic); break;
    case JS_CFUNC_setter: r = p->u.cfunc.c_function.setter(ctx, this_obj, v); break;
    default: r = p->u.cfunc.c_function.setter_magic(ctx, this_obj, v, p->u.cfunc.magic); break;
    }
    rt->regvm_cur = sf->rv_light;
    rt->current_stack_frame = sf->prev_frame;
    return r;
}

static JSValue jit_call(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *argv, int argc)
{
    JSValue rv;
    JSObject *p;

    if (unlikely(JS_VALUE_GET_TAG(callee) != JS_TAG_OBJECT))
        goto general;
    p = JS_VALUE_GET_OBJ(callee);
    if (JS_CLASS(p) == JS_CLASS_BYTECODE_FUNCTION) {
        JSFunctionBytecode *b = p->u.func.function_bytecode;

        if (unlikely(b->jit_first))
            js_jit_first(ctx, b);
        if (b->jit_opt == NULL && !b->is_lazy) {
            if (unlikely(--ctx->interrupt_counter <= 0)) {
                if (unlikely(__js_poll_interrupts(ctx)))
                    return JS_EXCEPTION;
                js_jit_credit(ctx, b);
            }
        }
        if (b->jit_opt != NULL) {
            rv = js_jit_call_entry(ctx, p, this_obj, argv, argc, 1);
            if (!JS_IsUninitialized(rv))
                return js_dup(rv);
            goto interpret;
        } else {
        interpret:
            if (likely(b->regvm_call_ready) && !b->is_lazy && !JS_QUIET(ctx->rt)) {
                int k = regvm_call_from_c(ctx, p, b, this_obj, argc, vc(argv), &rv);

                if (likely(k != 0))
                    return k < 0 ? JS_EXCEPTION : rv;
            }
        }
    } else if (JS_CLASS(p) == JS_CLASS_ASYNC_FUNCTION && p->u.func.function_bytecode->realm == ctx) {
        return js_async_function_call(ctx, callee, this_obj, argc, vc(argv), 0);
    } else if (JS_CLASS(p) == JS_CLASS_C_FUNCTION && p->u.cfunc.realm == ctx) {
        uint8_t k = p->u.cfunc.lean_i;

        if (p->u.cfunc.cproto == JS_CFUNC_field)
            return js_field_get(p, this_obj);
        if (p->u.cfunc.cproto >= JS_CFUNC_getter && p->u.cfunc.cproto <= JS_CFUNC_setter_magic && argc <= 1)
            return jit_call_accessor(ctx, p, this_obj, argv, argc);
        if (unlikely(k == 0))
            k = js_lean_kind_interp(p);
        if (k != JS_LEAN_NONE && !JS_LEAN_CALLS(k) && js_lean_call(ctx, p, k, this_obj, argc, vc(argv), &rv))
            return rv;
        if (k == JS_LEAN_FCALL && JS_VALUE_GET_TAG(this_obj) == JS_TAG_OBJECT &&
            (JS_CLASS(JS_VALUE_GET_OBJ(this_obj)) == JS_CLASS_BYTECODE_FUNCTION ||
             JS_CLASS(JS_VALUE_GET_OBJ(this_obj)) == JS_CLASS_C_FUNCTION) && !js_check_stack_overflow(ctx->rt, 1024))
            return jit_call(ctx, this_obj, argc > 0 ? argv[0] : JS_UNDEFINED, argv + (argc > 0), argc - (argc > 0));
        if (regvm_call_native(ctx, callee, this_obj, argc, vc(argv), &rv) ||
            js_call_c_function_fast(ctx, callee, this_obj, argc, vc(argv), 0, &rv))
            return rv;
    } else if (JS_CLASS(p) == JS_CLASS_BOUND_FUNCTION) {
        const JSBoundFunction *bf = p->u.bound_function;

        if (bf->argc == 0 && !js_check_stack_overflow(ctx->rt, 1024)) {
            /* the arguments stay where they are; the bound function holds all that it leads to */
            JSValue func = bf->func_obj, self = bf->this_val;
            JIT_ENTER(ctx, 1, callee);

            js_bound_target(ctx, &func, &self, &argc, (JSValueConst **)&argv);
            rv = jit_call(ctx, func, self, argv, argc);
            JIT_LEAVE(ctx);
            return rv;
        }
        if (bf->argc + argc <= JJ_MAX_CALL_ARGS && !js_check_stack_overflow(ctx->rt, 1024)) {
            JSValue buf[JJ_MAX_CALL_ARGS + 1];
            int i, n = bf->argc + argc;
            JIT_ENTER_W(ctx, buf, n, 1, callee);

            for (i = 0; i < bf->argc; i++)
                buf[i] = bf->argv[i];
            for (i = 0; i < argc; i++)
                buf[bf->argc + i] = argv[i];
            rv = jit_call(ctx, bf->func_obj, bf->this_val, buf, n);
            JIT_LEAVE(ctx);
            return rv;
        }
    }
general:
    return JS_CallInternal(ctx, callee, this_obj, JS_UNDEFINED, argc, vc(argv), 0);
}

static JSValue JJ_CC jh_construct(JSContext *ctx, JSValue callee, JSValue nt, JSValue *w, uint64_t n);

#define JIT_APPLY_FEW 32
#define JIT_APPLY_MANY 512

/* f(...p), or new f(...p) with new.target in the place of `this`. The list may change in the call, so the arguments are a copy. Owned. */
static inline __attribute__((always_inline)) JSValue jit_apply_list(JSContext *ctx, JSValue f, JSValue this_obj, JSObject *p, JSValue *buf, int make)
{
    uint32_t n = p->u.array.count;
    JSValue r;
    JIT_ENTER_W(ctx, buf, n, 3, f, this_obj, JIT_OBJVAL(p));

    if (n != 0)
        memcpy(buf, JS_ARR_VALS_RD(p), n * sizeof(buf[0]));
    r = make ? js_dup(jh_construct(ctx, f, this_obj, buf, n)) : jit_call(ctx, f, this_obj, buf, (int)n);
    JIT_LEAVE(ctx);
    return r;
}

static __attribute__((noinline)) JSValue jit_apply_many(JSContext *ctx, JSValue f, JSValue this_obj, JSObject *p, int make)
{
    JSValue buf[JIT_APPLY_MANY];

    if (js_check_stack_overflow(ctx->rt, sizeof(buf)))
        return JS_ThrowStackOverflow(ctx);
    return jit_apply_list(ctx, f, this_obj, p, buf, make);
}

/* A call with the elements of `arr` as arguments. The result is owned. */
static JSValue jit_apply(JSContext *ctx, JSValue f, JSValue this_obj, JSValue arr, int magic)
{
    JSValue av[2];

    if (JS_VALUE_GET_TAG(arr) == JS_TAG_OBJECT && magic <= 2 && JS_VALUE_GET_TAG(f) == JS_TAG_OBJECT &&
        (JS_CLASS(JS_VALUE_GET_OBJ(f)) == JS_CLASS_BYTECODE_FUNCTION || JS_CLASS(JS_VALUE_GET_OBJ(f)) == JS_CLASS_C_FUNCTION)) {
        JSObject *p = JS_VALUE_GET_OBJ(arr);

        if (js_is_plain_list(ctx, p) && p->u.array.count <= JIT_APPLY_MANY) {
            JSValue buf[JIT_APPLY_FEW + 1];

            return p->u.array.count > JIT_APPLY_FEW ? jit_apply_many(ctx, f, this_obj, p, magic & 1)
                                                    : jit_apply_list(ctx, f, this_obj, p, buf, magic & 1);
        }
    }
    if (magic == 2) {
        JSValue rv[3] = { f, this_obj, arr };

        return js_reflect_apply(ctx, JS_UNDEFINED, 3, vc(rv));
    }
    av[0] = this_obj;
    av[1] = arr;
    return js_function_apply(ctx, f, 2, vc(av), magic);
}

/* Does an array binding pattern, or `...`, over an array nobody touched run nothing but the engine's own iterator? */
static JSValue JJ_CC jh_iter_plain(JSContext *ctx, JSValue none)
{
    (void)none;
    return js_bool(js_array_iter_protos_pristine(ctx) && !js_array_iter_return_possible(ctx));
}

static JSValue JJ_CC jh_apply(JSContext *ctx, JSValue f, JSValue this_obj, JSValue arr, uint64_t magic)
{
    JSValue r;

    if (magic == FUNC_APPLY_DESTRUCTURE && JS_VALUE_GET_TAG(f) == JS_TAG_OBJECT) {
        /* the pattern only reads the result: an intact array that has the elements will do */
        JSObject *p = JS_VALUE_GET_OBJ(f);

        if (JS_CLASS(p) == JS_CLASS_ARRAY && JO_W(p)->fast_array && p->u.array.count >= (uint32_t)JS_VALUE_GET_INT(arr) &&
            js_array_iteration_pristine(ctx, p) && !js_array_iter_return_possible(ctx))
            return f;
    }
    JIT_ENTER(ctx, 3, f, this_obj, arr);

    r = jit_apply(ctx, f, this_obj, arr, (int)magic);
    JIT_LEAVE(ctx);
    return jit_out(ctx, r);
}

/* `...it` in a list: `arr` has `pos` elements so far. The new number of them. */
static JSValue JJ_CC jh_append(JSContext *ctx, JSValue arr, JSValue pos, JSValue it)
{
    JSValue sp[3] = { arr, pos, it };
    int r;
    JSObject *p = JS_VALUE_GET_TAG(arr) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(arr) : NULL, *q;

    if (likely(p != NULL && JS_SHAPE(p) == ctx->array_shape && JS_VALUE_GET_TAG(pos) == JS_TAG_INT && Y_IS(p) && JS_CLASS(p) == JS_CLASS_ARRAY &&
               JO_W(p)->fast_array && JS_VALUE_GET_TAG(it) == JS_TAG_OBJECT && JS_CLASS(q = JS_VALUE_GET_OBJ(it)) == JS_CLASS_ARRAY && JO_W(q)->fast_array &&
               JS_ARR_PLAIN(q) && q != p && js_array_iteration_pristine(ctx, q))) {
        uint32_t n = p->u.array.count, m = q->u.array.count;

        /* a nursery array counts none of its elements */
        if (likely(n == (uint32_t)JS_VALUE_GET_INT(pos) && m <= p->u.array.u1.size - n && JS_VALUE_GET_TAG(JS_PROPS(p)[0].u.value) == JS_TAG_INT &&
                   (uint32_t)JS_VALUE_GET_INT(JS_PROPS(p)[0].u.value) == n)) {
            if (m != 0)
                memcpy(p->u.array.u.values + n, JS_ARR_VALS_RD(q), m * sizeof(JSValue));
            p->u.array.count = n + m;
            JS_PROPS(p)[0].u.value = js_int32((int32_t)(n + m));
            return JS_PROPS(p)[0].u.value;
        }
    }
    JIT_ENTER_W(ctx, sp, 3, 0, JS_UNDEFINED);

    r = js_append_enumerate(ctx, sp + 3);
    JIT_LEAVE(ctx);
    return unlikely(r) ? JS_EXCEPTION : sp[1];
}

/* One more element at the end of a list in brackets. */
static JSValue JJ_CC jh_list_add(JSContext *ctx, JSValue arr, JSValue pos, JSValue v)
{
    int r;
    JSObject *p = JS_VALUE_GET_TAG(arr) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(arr) : NULL;

    if (likely(p != NULL && JS_SHAPE(p) == ctx->array_shape && JS_VALUE_GET_TAG(pos) == JS_TAG_INT && Y_IS(p) && JS_CLASS(p) == JS_CLASS_ARRAY && JO_W(p)->fast_array)) {
        uint32_t n = p->u.array.count;

        /* a nursery array counts none of its elements */
        if (likely(n == (uint32_t)JS_VALUE_GET_INT(pos) && n < p->u.array.u1.size && JS_VALUE_GET_TAG(JS_PROPS(p)[0].u.value) == JS_TAG_INT &&
                   (uint32_t)JS_VALUE_GET_INT(JS_PROPS(p)[0].u.value) == n)) {
            p->u.array.u.values[n] = v;
            p->u.array.count = n + 1;
            JS_PROPS(p)[0].u.value = js_int32((int32_t)(n + 1));
            return JS_UNDEFINED;
        }
    }
    JIT_ENTER(ctx, 3, arr, pos, v);

    r = JS_DefinePropertyValueValue(ctx, arr, js_dup(pos), js_dup(v), JS_PROP_C_W_E | JS_PROP_THROW);
    JIT_LEAVE(ctx);
    return unlikely(r < 0) ? JS_EXCEPTION : JS_UNDEFINED;
}

#define JIT_SPREAD_MAP 32            /* the most elements of a map or set that an array is made of at once */
/* `[...it`: the array the list starts with. `more`: how many single elements the list goes on with. */
static JSValue JJ_CC jh_spread(JSContext *ctx, JSValue it, uint64_t more)
{
    JSObject *p;
    JSValue sp[3];
    int r;

    if (JS_VALUE_GET_TAG(it) == JS_TAG_OBJECT && JS_CLASS(p = JS_VALUE_GET_OBJ(it)) == JS_CLASS_ARRAY && JO_W(p)->fast_array && !JS_HOLEY(p) &&
        JS_ARR_GENERIC(p) && p->u.array.count - 1 < JS_YARR_LONG && js_array_iteration_pristine(ctx, p)) {
        if (more != 0 && p->u.array.count + more <= JS_YARR_LONG && JS_RELAXED_LOAD(y_interp_on) && y_mine(ctx)) {
            JSValue r = js_new_young_array_room(ctx, JS_ARR_VALS_RD(p), (int)p->u.array.count, (int)(p->u.array.count + more));

            if (likely(JS_VALUE_GET_TAG(r) != JS_TAG_UNINITIALIZED))
                return jit_out(ctx, r);
        }
        return jit_out(ctx, regvm_array_from_regs(ctx, JS_ARR_VALS_RD(p), (int)p->u.array.count));
    }
#if QJS_PACKED_ARRAYS
    if (JS_VALUE_GET_TAG(it) == JS_TAG_OBJECT && JS_CLASS(p = JS_VALUE_GET_OBJ(it)) == JS_CLASS_ARRAY && JO_W(p)->fast_array && !JS_ARR_GENERIC(p) &&
        js_array_iteration_pristine(ctx, p)) {
        JSValue arr;

        JIT_ENTER(ctx, 1, it);
        arr = js_array_from_pristine(ctx, it);
        JIT_LEAVE(ctx);
        return jit_out(ctx, arr);
    }
#endif
    if (JS_VALUE_GET_TAG(it) == JS_TAG_OBJECT) {
        JSValue buf[JIT_SPREAD_MAP], arr;

        r = js_map_take(ctx, it, buf, countof(buf));
        if (r >= 0) {
            JIT_ENTER(ctx, 1, it);
            arr = regvm_array_from_regs(ctx, buf, r);
            if (likely(!JS_IsException(arr)))
                js_map_taken(ctx, it);
            JIT_LEAVE(ctx);
            return jit_out(ctx, arr);
        }
    }
    sp[0] = JS_NewArray(ctx);
    if (JS_IsException(sp[0]))
        return JS_EXCEPTION;
    sp[1] = js_int32(0);
    sp[2] = it;
    {
        JIT_ENTER_W(ctx, sp, 3, 0, JS_UNDEFINED);
        r = js_append_enumerate(ctx, sp + 3);
        JIT_LEAVE(ctx);
    }
    if (unlikely(r)) {
        JS_FreeValue(ctx, sp[0]);
        return JS_EXCEPTION;
    }
    return jit_out(ctx, sp[0]);
}

/* A bound function, also one of Function.prototype.call (`call.bind(f)`, which is f with `this` as its first argument), whose target has compiled
   code or is a C function. JS_UNINITIALIZED: it is called the general way. */
static __attribute__((noinline)) JSValue jit_call_bound(JSContext *ctx, JSValue callee, JSValue *w, int n)
{
    const JSBoundFunction *bf = JS_VALUE_GET_OBJ(callee)->u.bound_function;
    JSValue func = bf->func_obj, self = bf->this_val, r;
    int k = bf->argc;
    JSFunctionBytecode *b;
    JSObject *p;

    if (k == 0 && n > 0 && js_is_function_call(ctx, func)) {
        func = self;
        self = *w++;
        n--;
    }
    if (JS_VALUE_GET_TAG(func) != JS_TAG_OBJECT || js_jit_deep(ctx->rt) || JS_QUIET(ctx->rt))
        return JS_UNINITIALIZED;
    p = JS_VALUE_GET_OBJ(func);
    if (JS_CLASS(p) == JS_CLASS_BYTECODE_FUNCTION) {
        JSValue buf[JJ_MAX_CALL_ARGS];
        int i;

        b = p->u.func.function_bytecode;
        if (b->jit_opt == NULL || b->jit_first || b->jit->ctor || k + n > JJ_MAX_CALL_ARGS || ctx->interrupt_counter <= 1)
            return JS_UNINITIALIZED;
        ctx->interrupt_counter--;
        if (k != 0 || n < b->arg_count) {
            for (i = 0; i < k; i++)
                buf[i] = bf->argv[i];
            for (i = 0; i < n; i++)
                buf[k + i] = w[i];
            for (i = k + n; i < b->arg_count; i++)
                buf[i] = JS_UNDEFINED;
            w = buf;
            n += k;
        }
        {
            JIT_ENTER_W(ctx, w, n, 2, callee, self);

            r = jit_call_full(ctx, p, self, w, w, n, 1);
            JIT_LEAVE(ctx);
        }
        return r;
    }
    if (JS_CLASS(p) == JS_CLASS_C_FUNCTION && k == 0 && p->u.cfunc.realm == ctx) {
        uint8_t kind = p->u.cfunc.lean_i;
        int done;
        JIT_ENTER_W(ctx, w, n, 2, callee, self);

        if (unlikely(kind == 0))
            kind = js_lean_kind_interp(p);
        done = (kind != JS_LEAN_NONE && !JS_LEAN_CALLS(kind) && js_lean_call(ctx, p, kind, self, n, vc(w), &r)) ||
               regvm_call_native(ctx, func, self, n, vc(w), &r);
        JIT_LEAVE(ctx);
        if (done)
            return jit_out(ctx, r);
    }
    return JS_UNINITIALIZED;
}

static JSValue JJ_CC jh_call(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t n)
{
    JSRuntime *rt = ctx->rt;
    JSFunctionBytecode *b;
    JSValue r;

    if (JS_VALUE_GET_TAG(callee) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(callee)) == JS_CLASS_BOUND_FUNCTION) {
        r = jit_call_bound(ctx, callee, w, (int)n);
        if (likely(!JS_IsUninitialized(r)))
            return r;
    }
    JIT_ENTER_W(ctx, w, n, 2, callee, this_obj);

    /* a function with code that compiled code does not enter itself, as it counts its arguments (jit_any) */
    if (JS_VALUE_GET_TAG(callee) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(callee)) == JS_CLASS_BYTECODE_FUNCTION &&
        (b = JS_VALUE_GET_OBJ(callee)->u.func.function_bytecode)->jit_opt != NULL && !b->jit->ctor && n >= b->arg_count &&
        likely(ctx->interrupt_counter > 1) && !js_jit_deep(rt)) {
        JSJitAct a;

        ctx->interrupt_counter--;
        a.argc = (int)n;
        a.argv = w;
        regvm_light_seal(rt, rt->regvm_cur);
        r = jit_enter(b->realm, b->jit_opt, JS_VALUE_GET_OBJ(callee), this_obj, w, NULL, &a, 1);
        JIT_LEAVE(ctx);
        return r;
    }
    r = jit_call(ctx, callee, this_obj, w, (int)n);
    JIT_LEAVE(ctx);
    return jit_out(ctx, r);
}

/* The same where an `await` gets the result (see JSAwaitedCall). */
static JSValue JJ_CC jh_call_awaited(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t n)
{
    if (JS_VALUE_GET_TAG(callee) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(callee)) != JS_CLASS_BYTECODE_FUNCTION) {
        JSValue r;
        bool done;
        JIT_ENTER_W(ctx, w, n, 2, callee, this_obj);

        done = js_call_awaited(ctx, callee, this_obj, (int)n, vc(w), &r);
        JIT_LEAVE(ctx);
        if (done)
            return jit_out(ctx, r);
    }
    return jh_call(ctx, callee, this_obj, w, n);
}

/* Something that is no object when somebody is told of every promise: then each has to be made. */
static JSValue JJ_CC jh_promise_bare(JSContext *ctx, JSValue unused)
{
    (void)unused;
    return JS_PROMISES_WATCHED(ctx->rt) ? JS_NULL : ctx->promise_ctor;
}

/* The body of an async function that an `await` called returned the object `v`: that, or the promise when it says more. */
static JSValue JJ_CC jh_async_result(JSContext *ctx, JSValue v)
{
    JSValue r;
    JIT_ENTER_W(ctx, &v, 1, 1, v);

    r = js_settles_at_once(ctx, v) ? js_dup(v) : js_settled_promise(ctx, v, false, false);
    JIT_LEAVE(ctx);
    return jit_out(ctx, r);
}

/* The promise of `new Promise`, and the function that resolves the promise `p`. Null: the builtin has to do it, because somebody is told of every
   promise or there is no memory. */
static JSValue JJ_CC jh_promise_new(JSContext *ctx, JSValue unused)
{
    JSValue r;

    (void)unused;
    if (JS_PROMISES_WATCHED(ctx->rt))
        return JS_NULL;
    {
        JIT_ENTER_W(ctx, &unused, 0, 1, JS_UNDEFINED);
        r = js_promise_new1(ctx, JS_UNDEFINED, NULL, false);
        JIT_LEAVE(ctx);
    }
    if (unlikely(JS_IsException(r))) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return JS_NULL;
    }
    return jit_out(ctx, r);
}

static JSValue JJ_CC jh_promise_settler(JSContext *ctx, JSValue p)
{
    JSValue r;
    JIT_ENTER_W(ctx, &p, 1, 1, p);

    r = js_settle_function(ctx, p, NULL);
    JIT_LEAVE(ctx);
    if (unlikely(JS_IsException(r))) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return JS_NULL;
    }
    return jit_out(ctx, r);
}

/* The function that rejects the promise that `f`, made by jh_promise_settler, resolves. Null: no memory. */
static JSValue JJ_CC jh_promise_rejecter(JSContext *ctx, JSValue f)
{
    JSValue r;
    JIT_ENTER_W(ctx, &f, 1, 1, f);

    r = js_settle_function(ctx, JS_UNDEFINED, JS_VALUE_GET_OBJ(f));
    JIT_LEAVE(ctx);
    if (unlikely(JS_IsException(r))) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return JS_NULL;
    }
    return jit_out(ctx, r);
}

/* The call of the function `f` that one of the two made, with `v`. */
static JSValue JJ_CC jh_promise_settle(JSContext *ctx, JSValue f, JSValue v)
{
    JSValue w[2] = { f, v };
    JIT_ENTER_W(ctx, w, 2, 1, f);

    js_promise_resolve_function_call(ctx, f, JS_UNDEFINED, 1, vc(&w[1]), 0);
    JIT_LEAVE(ctx);
    return JS_UNDEFINED;
}

/* The body of an async function whose promise is `p` returned `v`. */
static JSValue JJ_CC jh_promise_done(JSContext *ctx, JSValue p, JSValue v)
{
    JSValue w[2] = { p, v };
    JIT_ENTER_W(ctx, w, 2, 1, p);

    js_promise_settle(ctx, p, v, false);
    JIT_LEAVE(ctx);
    return JS_UNDEFINED;
}

/* The elements of a plain array in one of their own, for a sort with a comparator; null when the engine has to do it. */
static JSValue JJ_CC jh_sort_take(JSContext *ctx, JSValue arr)
{
    uint32_t n, i;
    JSValue *v = js_array_sort_elements(ctx, arr, &n), buf[JS_SORT_SMALL], r;
    JSObject *p;

    if (v == NULL || n > JS_SORT_SMALL)
        return JS_NULL;
    p = JS_VALUE_GET_OBJ(arr);
    if (!JS_EXTENSIBLE(p) || JS_VALUE_GET_TAG(JS_PROPS(p)[0].u.value) != JS_TAG_INT || (uint32_t)JS_VALUE_GET_INT(JS_PROPS(p)[0].u.value) != n)
        return JS_NULL;
    for (i = 0; i < n; i++) {
        if (JS_IsUndefined(v[i]))
            return JS_NULL;             /* these go to the end without a comparison */
        buf[i] = v[i];
    }
    {
        JIT_ENTER_W(ctx, buf, n, 1, arr);

        r = regvm_array_from_regs(ctx, buf, (int)n);
        JIT_LEAVE(ctx);
    }
    return jit_out(ctx, r);
}

/* The operand of a `yield*` whose first `next` is at the place in w[0]; the arguments follow it. When the call makes a generator without a yield,
   its body runs here and the result object of that `next` is given back, or for ~w[0] the value in it, else JS_UNINITIALIZED, and nothing
   was done. Only for a function whose parameters run no code: that would run in the call, at another place than the body. */
static JSValue JJ_CC jh_delegate(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t n)
{
#ifdef REGVM_DELEGATE_CALL
    JSRegRun *f = ctx->rt->jit_act->f;
    int32_t at = JS_VALUE_GET_INT(w[0]);
    JSValue r = JS_UNINITIALIZED;
    int done;

    if (JS_VALUE_GET_TAG(callee) != JS_TAG_OBJECT || JS_CLASS(JS_VALUE_GET_OBJ(callee)) != JS_CLASS_GENERATOR_FUNCTION ||
        regvm_gen_kind(JS_VALUE_GET_OBJ(callee)->u.func.function_bytecode) != 3)
        return JS_UNINITIALIZED;
    {
        JIT_ENTER_W(ctx, w, n, 2, callee, this_obj);

        done = regvm_delegate_call(ctx, f, NULL, 0, f->b->regvm_code + (at < 0 ? ~at : at), callee, this_obj, (int)n - 1, vc(w + 1), at < 0, &r);
        JIT_LEAVE(ctx);
    }
    ctx->delegate_result = NULL;
    return done == 0 ? JS_UNINITIALIZED : jit_out(ctx, done < 0 ? JS_EXCEPTION : r);
#else
    return JS_UNINITIALIZED;
#endif
}

static JSValue JJ_CC jh_call_native(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t n);
static JSValue JJ_CC jh_re_match(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t n);
static JSValue JJ_CC jh_re_run(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t n);

static JSValue jit_re_direct(JSContext *ctx, JSValue callee, JSValue rv, JSValue text, int test);

/* `match`, `test`, `exec` or `replace` with the object of a literal nobody else has: w[0] is its pattern, w[1] its bytecode, w[2] the text or the
   replacement; without a `this_obj` the regexp is the receiver. While RegExp.prototype is as it was made and the other operands are strings, no
   code of the program can get hold of the object, and one serves every time. */
static JSValue JJ_CC jh_re_lit(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t n)
{
    JSJit *J = ctx->rt->jit;
    const void *fn = (const void *)JS_VALUE_GET_OBJ(callee)->u.cfunc.c_function.generic;
    int run = JS_IsUndefined(this_obj) && (fn == (const void *)js_regexp_test || fn == (const void *)js_regexp_exec), is_new = 1;
    int repl = fn == (const void *)js_string_replace;
    JSValue re, r, a[2];
    size_t k = JIT_LIT_AT(JS_VALUE_GET_PTR(w[1]));

    (void)n;
    if (!repl && J->lits[k].bc == JS_VALUE_GET_PTR(w[1]) && J->lits[k].ctx == ctx && !J->lits_busy && ctx->re_snap_n &&
        (run || !(lre_get_flags(str8(JS_VALUE_GET_STRING(w[1]))) & LRE_FLAG_GLOBAL)) && js_regexp_proto_pristine(ctx)) {
        JS_PROPS(JS_VALUE_GET_OBJ(J->lits[k].re))[0].u.value = js_int32(0);
        r = jit_re_direct(ctx, callee, J->lits[k].re, run ? w[2] : this_obj, fn == (const void *)js_regexp_test);
        if (likely(JS_VALUE_GET_TAG(r) != JS_TAG_UNINITIALIZED))
            return r;
    }
    if (!J->lits_busy && ctx->re_snap_n && JS_IsString(run ? w[2] : this_obj) && (!repl || JS_IsString(w[2])) && js_regexp_proto_pristine(ctx)) {
        if (J->lits[k].bc != JS_VALUE_GET_PTR(w[1]) || J->lits[k].ctx != ctx || js_regexp_lastindex_slot(ctx, J->lits[k].re) == NULL) {
            re = js_regexp_constructor_internal(ctx, JS_UNDEFINED, js_dup(w[0]), js_dup(w[1]));
            if (JS_IsException(re))
                return jit_out(ctx, re);
            r = J->lits[k].re;
            J->lits[k].bc = JS_VALUE_GET_PTR(w[1]);
            J->lits[k].ctx = ctx;
            J->lits[k].re = jit_keep(ctx->rt, re);
            JS_FreeValue(ctx, re);
            JS_FreeValue(ctx, r);
        }
        re = J->lits[k].re;
        *js_regexp_lastindex_slot(ctx, re) = js_int32(0);
        J->lits_busy = 1;
        is_new = 0;
    } else {
        re = js_regexp_constructor_internal(ctx, JS_UNDEFINED, js_dup(w[0]), js_dup(w[1]));
        if (JS_IsException(re))
            return jit_out(ctx, re);
    }
    a[0] = run ? w[2] : re;
    a[1] = w[2];
    r = run ? jh_re_run(ctx, callee, re, a, 1) : repl ? jh_call_native(ctx, callee, this_obj, a, 2) : jh_re_match(ctx, callee, this_obj, a, 1);
    if (!is_new)
        J->lits_busy = 0;
    else
        JS_FreeValue(ctx, re);
    return r;
}

/* The flat string of a rope, which holds it from now on; 0: there is none. */
static uint64_t JJ_CC jh_flat(JSContext *ctx, JSValue v, uint64_t cheap)
{
    JSStringRope *r = JS_VALUE_GET_STRING_ROPE(v);
    JSValue s;
    uint64_t u;

    /* an element read does not flatten a rope in the interpreter: a loop that appends and looks at the end must not copy it every time */
    if ((cheap && r->len > 512 && r->depth != 0) || r->listed)
        return 0;                               /* the characters of one that is on the list of large ones can go while the code runs */
    s = js_linearize_string_rope(ctx, v);
    if (JS_IsException(s)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return 0;
    }
    if (JS_VALUE_GET_TAG(s) != JS_TAG_STRING) {
        JS_FreeValue(ctx, s);
        return 0;
    }
    s = jit_out(ctx, s);
    memcpy(&u, &s, sizeof(u));
    return u;
}

/* The callee is known to be a native function of the realm. */
#if QJS_JIT_DEBUG && defined(__x86_64__)
/* QJS_JIT_STATS=3: which builtins compiled code calls, and the time they take. */
static struct JitNat { const void *f; int magic; uint64_t n, t; char name[32]; } jit_nats[512];

static struct JitNat *jit_nat_of(JSContext *ctx, JSObject *p)
{
    const void *f = (const void *)p->u.cfunc.c_function.generic;
    uint32_t i = (uint32_t)(((uintptr_t)f >> 4) + p->u.cfunc.magic) & 511, k;

    for (k = 0; k < 512 && jit_nats[i].f != NULL && (jit_nats[i].f != f || jit_nats[i].magic != p->u.cfunc.magic); k++)
        i = (i + 1) & 511;
    if (jit_nats[i].f == NULL) {
        JSValue v = JS_GetProperty(ctx, JIT_OBJVAL(p), JS_ATOM_name);
        const char *s = JS_ToCString(ctx, v);

        jit_nats[i].f = f;
        jit_nats[i].magic = p->u.cfunc.magic;
        snprintf(jit_nats[i].name, sizeof(jit_nats[i].name), "%s", s ? s : "?");
        JS_FreeCString(ctx, s);
        JS_FreeValue(ctx, v);
    }
    return &jit_nats[i];
}
#endif

/* The result of a C function called from compiled code, whose count reached zero. */
static JSValue JJ_CC jh_adopt(JSContext *ctx, JSValue v)
{
    js_drc_zero(ctx->rt, v);
    return v;
}

static JSValue JJ_CC jh_same_value(JSContext *ctx, JSValue a, JSValue b) { return js_bool(js_same_value(ctx, a, b)); }

static JSValue JJ_CC jh_call_native(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t n)
{
    JSObject *p = JS_VALUE_GET_OBJ(callee);
#if QJS_JIT_DEBUG && defined(__x86_64__)
    if (unlikely(ctx->rt->jit->stats == 3) && JS_CLASS(p) == JS_CLASS_C_FUNCTION && !ctx->rt->jit->in_nat) {
        struct JitNat *q = jit_nat_of(ctx, p);
        uint64_t t = __builtin_ia32_rdtsc();
        JSValue v;

        ctx->rt->jit->in_nat = 1;
        v = jh_call_native(ctx, callee, this_obj, w, n);
        ctx->rt->jit->in_nat = 0;
        q->n++;
        q->t += __builtin_ia32_rdtsc() - t;
        return v;
    }
#endif
    JSValue r;
    uint8_t k;

    if (unlikely(JS_CLASS(p) != JS_CLASS_C_FUNCTION || p->u.cfunc.realm != ctx || (k = p->u.cfunc.lean_i) == 0 || JS_LEAN_CALLS(k)))
        return jh_call(ctx, callee, this_obj, w, n);
    {
        JIT_ENTER_W(ctx, w, n, 2, callee, this_obj);

        if ((k == JS_LEAN_NONE || !js_lean_call(ctx, p, k, this_obj, (int)n, vc(w), &r)) &&
            !regvm_call_native(ctx, callee, this_obj, (int)n, vc(w), &r) &&
            !js_call_c_function_fast(ctx, callee, this_obj, (int)n, vc(w), 0, &r))
            r = JS_CallInternal(ctx, callee, this_obj, JS_UNDEFINED, (int)n, vc(w), 0);
        JIT_LEAVE(ctx);
    }
    return jit_out(ctx, r);
}

/* A pattern that starts with ^ matches nothing when the first character of the text cannot start a match, and nothing is changed by that.
   A lexer tries its patterns in turn, so most of its matches end like this. 0 says nothing. */
static int jit_re_miss(JSContext *ctx, JSValue re, JSValue text)
{
    JSString *bc, *str;
    JSReReq *e;

    if (JS_VALUE_GET_TAG(text) != JS_TAG_STRING || js_regexp_lastindex_slot(ctx, re) == NULL || ctx->re_req == NULL)
        return 0;
    bc = JS_VALUE_GET_OBJ(re)->u.regexp.bytecode;
    e = js_regexp_req_set(ctx, bc);
    if (e->bc != bc && (++e)->bc != bc)
        return 0;
    str = JS_VALUE_GET_STRING(text);
    if (!e->r.anchored || str->is_wide_char || bc->is_wide_char)
        return 0;
    if (unlikely(!e->sets_done)) {
        if (lre_get_flags(str8(bc)) & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY))
            return 0;
        (void)js_regexp_unit_sets(ctx, e, str8(bc), e->r.entry);
    }
    if (e->unit_sets == NULL || e->nsets == 0 || (str->len != 0 && (e->unit_sets[str8(str)[0]] & 1)) ||
        (lre_get_flags(str8(bc)) & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY)))
        return 0;
    return js_regexp_proto_pristine(ctx);
}

static JSValue jit_re_direct(JSContext *ctx, JSValue callee, JSValue rv, JSValue text, int test);

/* Without the flag g it is `exec` with the operands the other way round. */
static JSValue JJ_CC jh_re_match(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t n)
{
    if (JS_VALUE_GET_TAG(w[0]) == JS_TAG_OBJECT && ctx->re_snap_n && js_regexp_fast(ctx, w[0]) &&
        !(lre_get_flags(str8(JS_VALUE_GET_OBJ(w[0])->u.regexp.bytecode)) & LRE_FLAG_GLOBAL)) {
        JSValue r = jit_re_direct(ctx, callee, w[0], this_obj, 0);

        if (likely(JS_VALUE_GET_TAG(r) != JS_TAG_UNINITIALIZED))
            return r;
    }
    return ctx->re_snap_n && jit_re_miss(ctx, w[0], this_obj) ? JS_NULL : jh_call_native(ctx, callee, this_obj, w, n);
}

/* What a match needs to know of its pattern, once. */
static __attribute__((noinline)) void jit_re_know(JSReReq *e, JSRegExp *re)
{
    JSRegExpExecData d;
    int n;

    if (e->bc->is_wide_char || lre_get_alloc_count(str8(e->bc)) > JS_REGEXP_CAPTURE_STACK_SIZE) {
        e->known = 2;
        return;
    }
    n = lre_get_capture_count(str8(e->bc));
    js_regexp_exec_data_init(&d, re, n);
    e->flags = d.re_flags;
    e->code = d.bytecode;
    e->meta = d.metadata;
    e->strategy = (uint8_t)d.strategy;
    e->ncap = n > 254 ? 255 : (uint8_t)n;
    e->known = 1;
}

/* `exec` and `test` of a pattern that has code, for strings of that width, or that is a plain text: the matcher is entered from here, without the call of a builtin
   around it. Uninitialized says that the ordinary call has to do it; nothing has changed then. */
static JSValue jit_re_direct(JSContext *ctx, JSValue callee, JSValue rv, JSValue text, int test)
{
    const JSValue no = JS_MKVAL(JS_TAG_UNINITIALIZED, 0);
    uint8_t *capture[JS_REGEXP_CAPTURE_STACK_SIZE], *s;
    JSRegExpExecData d;
    JSValue *li, vals[JS_ARRAY_INLINE_MAX], r;
    JSRegExp *re;
    JSString *bc, *str;
    JSReReq *e;
    int rc, flags, n, i, wide;
    uint32_t at = 0;

    if (JS_VALUE_GET_TAG(text) != JS_TAG_STRING || (li = js_regexp_lastindex_slot(ctx, rv)) == NULL || ctx->re_req == NULL || unlikely(re_st_on))
        return no;
    re = &JS_VALUE_GET_OBJ(rv)->u.regexp;
    bc = re->bytecode;
    str = JS_VALUE_GET_STRING(text);
    e = js_regexp_req_set(ctx, bc);
    if (e->bc != bc && (++e)->bc != bc) {
        /* a plain text is searched for without any of this: it is noted here the first time */
        if (bc->is_wide_char || re->meta_off == 0 || str8(bc)[re->meta_off + LRE_META_KIND_OFFSET] != LRE_META_LITERAL ||
            (e = js_regexp_req(ctx, re, str, 0)) == NULL)
            return no;
    }
    if (unlikely(e->known != 1)) {
        if (e->known == 2)
            return no;
        jit_re_know(e, re);
        if (e->known != 1)
            return no;
    }
    flags = e->flags;
    wide = str->is_wide_char;
    if (e->r.anchored && !wide) {
        /* a pattern that starts with ^ matches nothing when the first character of the text cannot start a match; a lexer tries its patterns in
           turn, so most of its matches end like this */
        if (!(flags & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY))) {
            if (unlikely(!e->sets_done))
                (void)js_regexp_unit_sets(ctx, e, e->code, e->r.entry);
            if (e->unit_sets != NULL && e->nsets != 0)
                e->quick = RE_QUICK_START;
            if (e->unit_sets != NULL && e->nsets != 0 && (str->len == 0 || !(e->unit_sets[str8(str)[0]] & 1)) &&
                JS_VALUE_GET_OBJ(callee)->u.cfunc.realm == ctx && (!test || (ctx->re_snap_n && js_regexp_proto_pristine(ctx))))
                return test ? JS_FALSE : JS_NULL;
        }
    }
    if (e->strategy == JS_REGEXP_MATCH_FIRST_SET && !e->r.anchored && !(flags & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY)))
        e->quick = RE_QUICK_SCAN;
    if (e->strategy != JS_REGEXP_MATCH_ATOM && (e->aot == NULL || (wide ? e->aot->fn16 == NULL : e->aot->fn8 == NULL)))
        return no;
    if (JS_VALUE_GET_OBJ(callee)->u.cfunc.realm != ctx || (test && (!ctx->re_snap_n || !js_regexp_proto_pristine(ctx))))
        return no;
    s = str8(str);
    if (flags & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY)) {
        at = JS_VALUE_GET_INT(*li);
        if (at > str->len)
            return no;
        if (e->sticky_sets && !wide && (at == str->len || !(e->unit_sets[s[at]] & 1))) {
            *li = js_int32(0);
            return test ? JS_FALSE : JS_NULL;
        }
    }
    n = e->ncap;
    if (!test && (n > JS_ARRAY_INLINE_MAX || (flags & (LRE_FLAG_INDICES | LRE_FLAG_NAMED_GROUPS)) || !JS_RELAXED_LOAD(y_interp_on) || !y_mine(ctx) ||
                  ctx->regexp_result_shape->prop_size > 4))
        return no;
    d.bytecode = e->code;
    d.metadata = e->meta;
    d.re_flags = flags;
    d.strategy = (JSRegExpMatchStrategy)e->strategy;
    if ((flags & LRE_FLAG_STICKY) && !e->r.anchored && e->r.len == 0 && d.strategy == JS_REGEXP_MATCH_GENERIC)
        rc = lre_exec_ex(e->aot, capture, d.bytecode, s, (int)at, str->len, wide, ctx);
    else
        rc = js_regexp_match_raw(ctx, capture, &d, re, str, (int)at);
    if (rc == 0) {
        if (flags & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY))
            *li = js_int32(0);
        return test ? JS_FALSE : JS_NULL;
    }
    if (unlikely(rc != 1))
    {
        if (rc != LRE_RET_TIMEOUT)
            return no;
        JS_ThrowInterrupted(ctx);
        return JS_EXCEPTION;
    }
    js_regexp_legacy_update(ctx, capture, &d, re, str);
    if (flags & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY))
        *li = js_int32((int)((capture[1] - s) >> wide));
    if (test)
        return JS_TRUE;
    for (i = 0; i < n; i++) {
        vals[i] = JS_UNDEFINED;
        if (capture[2 * i] && capture[2 * i + 1]) {
            vals[i] = js_sub_string(ctx, str, (int)((capture[2 * i] - s) >> wide), (int)((capture[2 * i + 1] - s) >> wide));
            if (unlikely(JS_IsException(vals[i])))
                goto fail;
        }
    }
    r = js_new_young_match(ctx, vals, n, (int)((capture[0] - s) >> wide), js_dup(text));
    if (likely(JS_VALUE_GET_TAG(r) != JS_TAG_UNINITIALIZED))
        return jit_out(ctx, r);
    /* no room for a young array: a match is found again by the ordinary call */
    JS_FreeValue(ctx, text);
    if (flags & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY))
        *li = js_int32((int)at);
    r = no;
    goto give_back;
fail:
    r = JS_EXCEPTION;
give_back:
    while (i-- > 0)
        JS_FreeValue(ctx, vals[i]);
    return r;
}

static __attribute__((noinline)) JSValue jit_re_run(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t n)
{
    JSValue r = jit_re_direct(ctx, callee, this_obj, w[0], (const void *)JS_VALUE_GET_OBJ(callee)->u.cfunc.c_function.generic == (const void *)js_regexp_test);

    if (likely(JS_VALUE_GET_TAG(r) != JS_TAG_UNINITIALIZED))
        return r;
    if (ctx->re_snap_n && jit_re_miss(ctx, this_obj, w[0]))
        return (const void *)JS_VALUE_GET_OBJ(callee)->u.cfunc.c_function.generic == (const void *)js_regexp_test ? JS_FALSE : JS_NULL;
    return jh_call_native(ctx, callee, this_obj, w, n);
}

/* A tokenizer tries its patterns in turn at one position, and most of the calls end at the first character, which cannot start a match. That is
   found out here with nothing saved on the stack; every other call goes on in jit_re_run. */
static JSValue JJ_CC jh_re_run(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t n)
{
    JSValue *li;

    if (likely(JS_VALUE_GET_TAG(w[0]) == JS_TAG_STRING && ctx->re_req != NULL && (li = js_regexp_lastindex_slot(ctx, this_obj)) != NULL &&
               JS_VALUE_GET_OBJ(callee)->u.cfunc.realm == ctx && !re_st_on)) {
        const JSString *bc = JS_VALUE_GET_OBJ(this_obj)->u.regexp.bytecode, *str = JS_VALUE_GET_STRING(w[0]);
        const JSReReq *e = js_regexp_req_set(ctx, bc);

        if ((e->bc == bc || (++e)->bc == bc) && e->quick != 0 && !str->is_wide_char) {
            uint32_t at = e->quick == RE_QUICK_STICKY ? (uint32_t)JS_VALUE_GET_INT(*li) : 0;
            int test = (const void *)JS_VALUE_GET_OBJ(callee)->u.cfunc.c_function.generic == (const void *)js_regexp_test;

            /* a negative index is read as 0 by the general way. `test` calls the `exec` a program may have replaced */
            if (e->quick == RE_QUICK_SCAN) {
                if (str->len <= 4096 && js_regexp_none_of(e->meta + LRE_META_HEADER_LEN + 1, str8((JSString *)str), str->len) &&
                    (!test || (ctx->re_snap_n && JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_REGEXP]) == ctx->rt->re_same)))
                    return test ? JS_FALSE : JS_NULL;
            } else if (at <= (uint32_t)INT32_MAX && (at >= str->len || !(e->unit_sets[str8((JSString *)str)[at]] & 1)) &&
                (!test || (ctx->re_snap_n && JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_REGEXP]) == ctx->rt->re_same))) {
                if (e->quick == RE_QUICK_STICKY)
                    *li = js_int32(0);
                return test ? JS_FALSE : JS_NULL;
            }
        }
    }
    return jit_re_run(ctx, callee, this_obj, w, n);
}

/* An `arguments` object whose elements are its own: of a strict function, or with a `callee`, of a sloppy one that names no parameter. */
static JSValue jit_arguments(JSContext *ctx, int argc, JSValue *argv, JSValue callee)
{
    return JS_VALUE_GET_PTR(callee) == NULL ? js_build_arguments(ctx, argc, vc(argv)) : js_build_own_arguments(ctx, argc, vc(argv), callee);
}

static JSValue JJ_CC jh_args_from(JSContext *ctx, JSValue callee, uint64_t u1, JSValue *w, uint64_t n)
{
    JSValue r;
    JSJitVals h = { ctx->rt->jit->vals, w, (uint32_t)n };

    (void)u1;
    ctx->rt->jit->vals = &h;
    r = jit_arguments(ctx, (int)n, w, callee);
    ctx->rt->jit->vals = h.prev;
    return jit_out(ctx, r);
}

/* The array of a rest parameter; a `first` past all arguments: the `arguments` object. */
static JSValue JJ_CC jh_rest_param(JSContext *ctx, uint64_t first, JSValue callee)
{
    const JSJitAct *a = ctx->rt->jit_act;
    int n = a->argc - (int)first;
    JSValue r;
    JIT_ENTER(ctx, 0);              /* the frame of the function holds `callee` */

    if (first == UINT32_MAX)
        r = jit_arguments(ctx, a->argc, a->argv, callee);
    else
        r = regvm_array_from_regs(ctx, n > 0 ? a->argv + first : NULL, n > 0 ? n : 0);
    JIT_LEAVE(ctx);
    return jit_out(ctx, r);
}

/* What a function was called with is its caller's own array, and stays that when the function passes it on. Can `callee` write into it? The caller
   would then give back values that it never had: such a callee gets a copy. */
static inline bool jit_writes_argv(JSValue callee)
{
    const JSObject *co;

    if (JS_VALUE_GET_TAG(callee) != JS_TAG_OBJECT)
        return false;
    co = JS_VALUE_GET_OBJ(callee);
    if (JS_CLASS(co) == JS_CLASS_BYTECODE_FUNCTION)
        return !JS_ARGV_SAFE(co->u.func.function_bytecode);
    /* Function.prototype.call hands the rest of them on; 0: not known yet */
    return JS_CLASS(co) != JS_CLASS_C_FUNCTION || co->u.cfunc.lean_i == 0 || JS_LEAN_CALLS(co->u.cfunc.lean_i);
}

/* What `constructor(...args) { super(...args) }` does, the constructor of a class that has none written. */
static JSValue JJ_CC jh_construct_passed(JSContext *ctx, JSValue callee, JSValue nt)
{
    const JSJitAct *a = ctx->rt->jit_act;

    if (unlikely(jit_writes_argv(callee))) {
        JSValue r;
        JIT_ENTER_W(ctx, a->argv, a->argc, 2, callee, nt);

        r = JS_CallConstructorInternal(ctx, callee, nt, a->argc, vc(a->argv), JS_CALL_FLAG_COPY_ARGV);
        JIT_LEAVE(ctx);
        return jit_out(ctx, r);
    }
    return jh_construct(ctx, callee, nt, a->argv, (uint64_t)a->argc);
}

/* `callee` called with what the function compiled was passed. */
static JSValue JJ_CC jh_call_passed(JSContext *ctx, JSValue callee, JSValue this_obj)
{
    const JSJitAct *a = ctx->rt->jit_act;

    if (unlikely(jit_writes_argv(callee))) {
        JSValue r;
        JIT_ENTER_W(ctx, a->argv, a->argc, 2, callee, this_obj);

        r = JS_CallInternal(ctx, callee, this_obj, JS_UNDEFINED, a->argc, vc(a->argv), JS_CALL_FLAG_COPY_ARGV);
        JIT_LEAVE(ctx);
        return jit_out(ctx, r);
    }
    return jh_call(ctx, callee, this_obj, a->argv, (uint64_t)a->argc);
}

/* The entry every function has that is called directly and has no code: exactly the declared arguments. */
static JSValue JJ_CC jh_call_stub(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *argv)
{
    return jh_call(ctx, callee, this_obj, argv, JS_VALUE_GET_OBJ(callee)->u.func.function_bytecode->arg_count);
}

/* The same of a class constructor, which only `new` gets to: `this_obj` is the instance. */
static JSValue JJ_CC jh_ctor_stub(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *argv)
{
    JSObject *co = JS_VALUE_GET_OBJ(callee);
    JSFunctionBytecode *b = co->u.func.function_bytecode;
    int n = b->arg_count;
    JSValue r = JS_UNINITIALIZED;
    JIT_ENTER_W(ctx, argv, n, 2, callee, this_obj);

    if (unlikely(--ctx->interrupt_counter <= 0)) {
        if (unlikely(__js_poll_interrupts(ctx))) {
            JIT_LEAVE(ctx);
            return JS_EXCEPTION;
        }
        js_jit_credit(ctx, b);
    }
    if (unlikely(b->jit_first))
        js_jit_first(ctx, b);
    if (b->jit_opt != NULL && !js_jit_deep(ctx->rt))
        r = js_dup(js_jit_call(ctx, co, this_obj, argv, n, 1));
    else if (b->regvm_code != NULL && !b->is_lazy)
        r = jit_call_light(ctx, co, this_obj, argv, n, 1);
    if (JS_IsUninitialized(r))
        r = JS_CallInternal(ctx, callee, this_obj, callee, n, vc(argv), JS_CALL_FLAG_CONSTRUCTOR);
    JIT_LEAVE(ctx);
    return jit_out(ctx, r);
}

static int32_t JJ_CC jh_f64_wrap(double d);

/* An index argument of `slice`, of an array of `n` elements. 0: it is no small number. */
static int jit_rel_index(JSValue v, uint32_t n, uint32_t *k)
{
    int64_t i;

    if (JS_VALUE_GET_TAG(v) == JS_TAG_INT) {
        i = JS_VALUE_GET_INT(v);
    } else {
        double d;

        if (!JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(v)))
            return 0;
        d = JS_VALUE_GET_FLOAT64(v);
        if (!(d > -2147483648.0 && d < 2147483648.0))
            return 0;
        i = (int64_t)d;
    }
    i = i < 0 ? i + n : i;
    *k = i < 0 ? 0 : i > n ? n : (uint32_t)i;
    return 1;
}

static JSValue JJ_CC jh_slice(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t argc)
{
    JSObject *p = jit_plain_array(ctx, this_obj);
    uint32_t n, a = 0, e;

    if (p == NULL)
        return jh_call_native(ctx, callee, this_obj, w, argc);
    e = n = p->u.array.count;
    if ((argc > 0 && !JS_IsUndefined(w[0]) && !jit_rel_index(w[0], n, &a)) || (argc > 1 && !JS_IsUndefined(w[1]) && !jit_rel_index(w[1], n, &e)))
        return jh_call_native(ctx, callee, this_obj, w, argc);
    if (e <= a)
        return jit_out(ctx, regvm_array_from_regs(ctx, NULL, 0));
    return jit_out(ctx, regvm_array_from_regs(ctx, JS_ARR_VALS_RD(p) + a, (int)(e - a)));
}

/* indexOf(x) and includes(x) of an array: nearly all strings of another length or another first character are not looked at further. */
static JSValue JJ_CC jh_index_of(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t argc)
{
    JSObject *p = JS_VALUE_GET_TAG(this_obj) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(this_obj) : NULL;
    const JSValue *v;
    JSString *k;
    uint32_t i, n;

    int t = JS_VALUE_GET_TAG(w[0]), has = (const void *)JS_VALUE_GET_OBJ(callee)->u.cfunc.c_function.generic == (const void *)js_array_includes;

    if (p == NULL || JS_CLASS(p) != JS_CLASS_ARRAY || !JO_W(p)->fast_array || JS_HOLEY(p) || !JS_ARR_GENERIC(p) ||
        !(t == JS_TAG_STRING || t == JS_TAG_OBJECT || t == JS_TAG_SYMBOL || t == JS_TAG_INT || t == JS_TAG_BOOL || t == JS_TAG_NULL) ||
        JS_VALUE_GET_TAG(JS_PROPS(p)[0].u.value) != JS_TAG_INT || (uint32_t)JS_VALUE_GET_INT(JS_PROPS(p)[0].u.value) != p->u.array.count)
        return jh_call_native(ctx, callee, this_obj, w, argc);
    v = JS_ARR_VALS_RD(p);
    n = p->u.array.count;
    if (t != JS_TAG_STRING) {
        i = (uint32_t)js_fast_values_find(ctx, v, 0, n, w[0], JS_EQ_STRICT);
        return has ? js_bool(i < n) : js_int32(i < n ? (int32_t)i : -1);
    }
    k = JS_VALUE_GET_STRING(w[0]);
    if (k->len != 0 && !k->is_wide_char) {
        uint8_t c = str8(k)[0];

        for (i = 0; i < n; i++) {
            if (likely(JS_VALUE_GET_TAG(v[i]) == JS_TAG_STRING)) {
                JSString *q = JS_VALUE_GET_STRING(v[i]);

                if (q->len == k->len && (q->is_wide_char || str8(q)[0] == c) && js_string_eq(q, k))
                    return has ? JS_TRUE : js_int32((int32_t)i);
            } else if (JS_VALUE_GET_TAG(v[i]) == JS_TAG_STRING_ROPE && js_strict_eq2(ctx, w[0], v[i], JS_EQ_STRICT)) {
                return has ? JS_TRUE : js_int32((int32_t)i);
            }
        }
        return has ? JS_FALSE : js_int32(-1);
    }
    return jh_call_native(ctx, callee, this_obj, w, argc);
}

/* A text of several pieces that was made into one holds that one: it is as good as a string, for as long as `v` is held. */
static inline JSValue jit_one_piece(JSValue v)
{
    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING_ROPE && JS_VALUE_GET_STRING_ROPE(v)->depth == 0)
        return JS_VALUE_GET_STRING_ROPE(v)->left;
    return v;
}

/* The characters slice, substring or substr take from a string, with the numbers most calls have: from *pa to before *pb. 0: another kind of call. */
static int jit_cut(JSValue callee, JSValue this_obj, JSValue *w, uint64_t argc, int *pa, int *pb)
{
    const void *f = (const void *)JS_VALUE_GET_OBJ(callee)->u.cfunc.c_function.generic;
    JSString *p;
    int n, a, b;

    if (JS_VALUE_GET_TAG(this_obj) != JS_TAG_STRING || JS_VALUE_GET_TAG(w[0]) != JS_TAG_INT ||
        (argc > 1 && JS_VALUE_GET_TAG(w[1]) != JS_TAG_INT && !JS_IsUndefined(w[1])))
        return 0;
    p = JS_VALUE_GET_STRING(this_obj);
    n = (int)p->len;
    a = JS_VALUE_GET_INT(w[0]);
    if (a < 0)
        a = f == (const void *)js_string_substring || a <= -n ? 0 : a + n;
    a = min_int(a, n);
    b = n;
    if (argc > 1 && !JS_IsUndefined(w[1])) {
        b = JS_VALUE_GET_INT(w[1]);
        if (f == (const void *)js_string_substr) {
            b = b <= 0 ? a : b < n - a ? a + b : n;
        } else {
            if (b < 0)
                b = f == (const void *)js_string_substring || b <= -n ? 0 : b + n;
            b = min_int(b, n);
            if (b < a) {
                int t = a;

                if (f == (const void *)js_string_substring) {
                    a = b;
                    b = t;
                } else {
                    b = a;
                }
            }
        }
    }
    *pa = a;
    *pb = b;
    return 1;
}

static JSValue JJ_CC jh_substr(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t argc)
{
    JSString *p, *q;
    int a, b, n;

    this_obj = jit_one_piece(this_obj);
    if (unlikely(!jit_cut(callee, this_obj, w, argc, &a, &b)))
        return jh_call_native(ctx, callee, this_obj, w, argc);
    p = JS_VALUE_GET_STRING(this_obj);
    n = b - a;
    if (likely(!p->is_wide_char && n > 2 && n != (int)p->len && n <= JS_STRING_SLICE_LEN_MAX)) {
        JIT_HOLD(p);
        q = js_text_room(ctx, (uint32_t)n);
        if (unlikely(q == NULL))
            return JS_EXCEPTION;
        js_copy_back((uint8_t *)&q[1] + n, str8(p) + b, n);
        js_text_seal(q, (uint32_t)n);
        return jit_out_text(ctx, q);
    }
    return jit_out(ctx, js_large_text(ctx, js_sub_string(ctx, p, a, b)));
}

/* The same for a result that is only appended to a string, by the very next thing that runs (short_cuts): no string is made. The slice that stands for
   it belongs to the runtime and does not count the string it lies in. */
static JSValue JJ_CC jh_substr_here(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t argc)
{
    JSJit *J = ctx->rt->jit;
    JSString *p, *q = J->cut;
    JSStringSlice *sl;
    int a, b;

    this_obj = jit_one_piece(this_obj);
    if (unlikely(!jit_cut(callee, this_obj, w, argc, &a, &b)))
        return jh_call_native(ctx, callee, this_obj, w, argc);
    p = JS_VALUE_GET_STRING(this_obj);
    if (a == b || b - a == (int)p->len || p->kind == JS_STRING_KIND_INDIRECT)
        return jit_out(ctx, js_sub_string(ctx, p, a, b));
    if (unlikely(q == NULL)) {
        q = js_alloc_string(ctx, sizeof(*sl) / 2, 1);
        if (q == NULL)
            return JS_EXCEPTION;
        q->kind = JS_STRING_KIND_SLICE;
        J->cut = q;
    }
    sl = (JSStringSlice *)&q[1];
    if (p->kind == JS_STRING_KIND_SLICE) {
        const JSStringSlice *of = (const JSStringSlice *)&p[1];

        sl->parent = of->parent;
        sl->start = of->start;
    } else {
        sl->parent = p;
        sl->start = 0;
    }
    q->is_wide_char = p->is_wide_char;
    sl->start += (uint32_t)a << p->is_wide_char;
    q->len = (uint32_t)(b - a);
    return JS_MKPTR(JS_TAG_STRING, q);
}

/* includes, startsWith, endsWith and the two searches for a place: one string in another, both of one block */
static JSValue JJ_CC jh_str_has(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t argc)
{
    const JSObject *c = JS_VALUE_GET_OBJ(callee);
    JSString *p, *q;
    uint32_t n;
    int at;

    if (JS_VALUE_GET_TAG(this_obj) != JS_TAG_STRING || JS_VALUE_GET_TAG(w[0]) != JS_TAG_STRING)
        return jh_call_native(ctx, callee, this_obj, w, argc);
    p = JS_VALUE_GET_STRING(this_obj);
    q = JS_VALUE_GET_STRING(w[0]);
    n = q->len;
    if ((const void *)c->u.cfunc.c_function.generic == (const void *)js_string_indexOf) {
        if (c->u.cfunc.magic != 0)
            return jh_call_native(ctx, callee, this_obj, w, argc);
        at = n > p->len ? -1 : string_indexof(ctx, p, q, 0);
        js_worked_pass(ctx, (at < 0 ? p->len : at) >> 3);
        return at < -1 ? JS_EXCEPTION : js_int32(at);
    }
    if (n > p->len)
        return JS_FALSE;
    if (c->u.cfunc.magic == 0) {
        at = string_indexof(ctx, p, q, 0);
        js_worked_pass(ctx, (at < 0 ? p->len : at) >> 3);
        return at < -1 ? JS_EXCEPTION : js_bool(at >= 0);
    }
    at = c->u.cfunc.magic == 2 ? (int)(p->len - n) : 0;
    if (p->is_wide_char || q->is_wide_char)
        return js_bool(string_cmp(p, q, at, 0, (int)n) == 0);
    {
        const uint8_t *s = str8(p) + at, *t = str8(q);
        uint64_t a = 0, b = 0;

        if (n > 16 || n == 0)
            return js_bool(memcmp(s, t, n) == 0);
        if (s[0] != t[0])
            return JS_FALSE;
        if (n >= 8) {
            memcpy(&a, s, 8), memcpy(&b, t, 8);
            if (a != b)
                return JS_FALSE;
            memcpy(&a, s + n - 8, 8), memcpy(&b, t + n - 8, 8);
            return js_bool(a == b);
        }
        if (n >= 4) {
            memcpy(&a, s, 4), memcpy(&b, t, 4);
            if (a != b)
                return JS_FALSE;
            memcpy(&a, s + n - 4, 4), memcpy(&b, t + n - 4, 4);
            return js_bool(a == b);
        }
        return js_bool(s[n >> 1] == t[n >> 1] && s[n - 1] == t[n - 1]);
    }
}

/* May a for-of over this string count through it? */
static JSValue JJ_CC jh_str_cursor(JSContext *ctx, JSValue none)
{
    (void)none;
    return js_bool(js_string_iteration_pristine(ctx));
}

static JSValue JJ_CC jh_shift(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t argc)
{
    JSObject *p = JS_VALUE_GET_TAG(this_obj) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(this_obj) : NULL;

    /* the case js_array_pop starts with, which calls nothing */
    if (p != NULL && JS_CLASS(p) == JS_CLASS_ARRAY && JO_W(p)->fast_array && JS_ARR_PLAIN(p) && p->u.array.count > 0 &&
        JS_VALUE_GET_TAG(JS_PROPS(p)[0].u.value) == JS_TAG_INT && (uint32_t)JS_VALUE_GET_INT(JS_PROPS(p)[0].u.value) == p->u.array.count &&
        (get_shape_prop(JS_SHAPE(p))->flags & JS_PROP_WRITABLE))
        return jit_out(ctx, js_array_pop(ctx, this_obj, 0, NULL, 1));
    return jh_call_native(ctx, callee, this_obj, w, argc);
}

/* parseInt(x): the text of a double between 1e-6 and 1e21 has no exponent, so what is parsed is its whole part, with the sign. */
static JSValue JJ_CC jh_parse_int(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t argc)
{
    if (JS_VALUE_GET_TAG(w[0]) == JS_TAG_INT)
        return w[0];
    if (JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(w[0]))) {
        double d = JS_VALUE_GET_FLOAT64(w[0]), a = fabs(d);

        if (a >= 1e-6 && a < 1e21)
            return js_number(trunc(d));
        if (a == 0)
            return js_int32(0);
    }
    return jh_call_native(ctx, callee, this_obj, w, argc);
}

/* splice(start, count): the elements taken out, as an array. */
static JSValue JJ_CC jh_splice(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t argc)
{
    JSObject *p = jit_plain_array(ctx, this_obj);
    uint32_t n, a, d, k;
    JSValue r, *v;

    if (p == NULL || !JS_EXTENSIBLE(p) || JO_W(p)->gv_watched || JO_W(p)->is_prototype || JS_VALUE_GET_TAG(w[1]) != JS_TAG_INT || !jit_rel_index(w[0], p->u.array.count, &a))
        return jh_call_native(ctx, callee, this_obj, w, argc);
    n = p->u.array.count;
    d = JS_VALUE_GET_INT(w[1]) < 0 ? 0 : (uint32_t)JS_VALUE_GET_INT(w[1]);
    if (d > n - a)
        d = n - a;
    if (d == 0)
        return jit_out(ctx, regvm_array_from_regs(ctx, NULL, 0));
    v = JS_ARR_VALS(p);
    r = regvm_array_from_regs(ctx, v + a, (int)d);
    if (JS_IsException(r))
        return jit_out(ctx, r);
    gcp_reorder(ctx->rt, p);
    for (k = a; k < a + d; k++)
        JS_FreeValue(ctx, v[k]);
    memmove(v + a, v + a + d, (n - a - d) * sizeof(*v));
    p->u.array.count = n - d;
    JS_PROPS(p)[0].u.value = js_int32((int32_t)(n - d));
    return jit_out(ctx, r);
}

static JSValue JJ_CC jh_concat(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *w, uint64_t argc)
{
    JSObject *p = jit_plain_array(ctx, this_obj);
    uint64_t n, k, m;
    JSValue r, u[64], *v = u;

    if (p == NULL)
        return jh_call_native(ctx, callee, this_obj, w, argc);
    for (n = p->u.array.count, k = 0; k < argc; k++) {
        if (JS_VALUE_GET_TAG(w[k]) == JS_TAG_OBJECT) {
            if (jit_plain_array(ctx, w[k]) == NULL)
                return jh_call_native(ctx, callee, this_obj, w, argc);
            n += JS_VALUE_GET_OBJ(w[k])->u.array.count;
        } else {
            n++;
        }
    }
    if (n > 1u << 24)
        return jh_call_native(ctx, callee, this_obj, w, argc);
    if (n > countof(u) && (v = js_malloc(ctx, n * sizeof(*v))) == NULL)
        return JS_EXCEPTION;
    m = p->u.array.count;
    if (m != 0)
        memcpy(v, JS_ARR_VALS_RD(p), m * sizeof(*v));
    for (k = 0; k < argc; k++) {
        if (JS_VALUE_GET_TAG(w[k]) == JS_TAG_OBJECT) {
            JSObject *q = JS_VALUE_GET_OBJ(w[k]);

            if (q->u.array.count != 0)
                memcpy(v + m, JS_ARR_VALS_RD(q), q->u.array.count * sizeof(*v));
            m += q->u.array.count;
        } else {
            v[m++] = w[k];
        }
    }
    r = regvm_array_from_regs(ctx, v, (int)n);
    if (v != u)
        js_free(ctx, v);
    return jit_out(ctx, r);
}

/* A typed array of the numbers in a plain array, whose iterator is the engine's own: JS_UNINITIALIZED if it is something else. */
static JSValue jit_typed_from(JSContext *ctx, JSValue callee, JSValue arg)
{
    JSObject *c = JS_VALUE_GET_OBJ(callee), *p, *q;
    JSValue len, r, *v;
    uint32_t i, n;
    int cls;

    if (JS_CLASS(c) != JS_CLASS_C_FUNCTION || c->u.cfunc.c_function.constructor_magic != js_typed_array_constructor || c->u.cfunc.realm != ctx ||
        (p = jit_plain_array(ctx, arg)) == NULL || !jit_iter_plain(ctx))
        return JS_UNINITIALIZED;
    cls = c->u.cfunc.magic;
    if (cls == JS_CLASS_BIG_INT64_ARRAY || cls == JS_CLASS_BIG_UINT64_ARRAY)
        return JS_UNINITIALIZED;
    n = p->u.array.count;
    v = JS_ARR_VALS_RD(p);
    for (i = 0; i < n; i++)
        if (JS_VALUE_GET_TAG(v[i]) != JS_TAG_INT && !JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(v[i])))
            return JS_UNINITIALIZED;
    len = js_int32((int32_t)n);
    r = JS_CallConstructorInternal(ctx, callee, callee, 1, vc(&len), 0);
    if (JS_IsException(r))
        return r;
    q = JS_VALUE_GET_OBJ(r);
    if (JS_CLASS(q) != cls || q->u.array.count != n) {
        JS_FreeValue(ctx, r);
        return JS_UNINITIALIZED;
    }
    v = JS_ARR_VALS_RD(p);
    for (i = 0; i < n; i++) {
        int is_int = JS_VALUE_GET_TAG(v[i]) == JS_TAG_INT;
        int32_t k = is_int ? JS_VALUE_GET_INT(v[i]) : cls >= JS_CLASS_INT8_ARRAY && cls <= JS_CLASS_UINT32_ARRAY ? jh_f64_wrap(JS_VALUE_GET_FLOAT64(v[i])) : 0;

        switch (cls) {
        case JS_CLASS_INT8_ARRAY: case JS_CLASS_UINT8_ARRAY: q->u.array.u.uint8_ptr[i] = (uint8_t)k; break;
        case JS_CLASS_INT16_ARRAY: case JS_CLASS_UINT16_ARRAY: q->u.array.u.uint16_ptr[i] = (uint16_t)k; break;
        case JS_CLASS_INT32_ARRAY: case JS_CLASS_UINT32_ARRAY: q->u.array.u.uint32_ptr[i] = (uint32_t)k; break;
        case JS_CLASS_FLOAT32_ARRAY: q->u.array.u.float_ptr[i] = (float)(is_int ? k : js_stored_nan(JS_VALUE_GET_FLOAT64(v[i]))); break;
        case JS_CLASS_FLOAT64_ARRAY: q->u.array.u.double_ptr[i] = is_int ? k : js_stored_nan(JS_VALUE_GET_FLOAT64(v[i])); break;
        default:
            if (JS_SetPropertyUint32(ctx, r, i, js_dup(v[i])) < 0) {
                JS_FreeValue(ctx, r);
                return JS_EXCEPTION;
            }
            break;
        }
    }
    return r;
}

static JSValue JJ_CC jh_construct(JSContext *ctx, JSValue callee, JSValue nt, JSValue *w, uint64_t n)
{
    JSRuntime *rt = ctx->rt;
    JSValue r = JS_UNINITIALIZED;
    JIT_ENTER_W(ctx, w, n, 3, callee, nt, JS_UNDEFINED);

    if (likely(JS_VALUE_GET_TAG(callee) == JS_TAG_OBJECT && (callee == nt || jit_bc_of(nt) != NULL) &&
               JS_CLASS(JS_VALUE_GET_OBJ(callee)) == JS_CLASS_BYTECODE_FUNCTION && JS_IS_CTOR(JS_VALUE_GET_OBJ(callee)))) {
        JSObject *co = JS_VALUE_GET_OBJ(callee);
        JSFunctionBytecode *b = co->u.func.function_bytecode;

        if ((b->is_derived_class_constructor || js_jit_new_enters(b)) && b->realm == ctx) {
            if (unlikely(--ctx->interrupt_counter <= 0)) {
                if (unlikely(__js_poll_interrupts(ctx))) {
                    JIT_LEAVE(ctx);
                    return JS_EXCEPTION;
                }
                js_jit_credit(ctx, b);
            }
            if (unlikely(b->jit_first))
                js_jit_first(ctx, b);
            if (b->jit_opt != NULL && !js_jit_deep(rt)) {
                if (b->is_derived_class_constructor)
                    r = js_dup(js_jit_construct_derived(ctx, co, nt, w, (int)n));
                else
                    r = js_jit_construct(ctx, co, nt, w, (int)n);
            } else if (b->is_derived_class_constructor) {
                /* the general way */
            } else if (b->regvm_code != NULL && !b->is_lazy && b->regvm_light) {
                JSFunctionBytecode *nb = jit_bc_of(nt);
                JSValue obj = js_create_from_ctor_cap_y(ctx, nt, JS_CLASS_OBJECT, JS_INST_ROOM(nb), 1);

                r = obj;
                if (likely(!JS_IsException(obj))) {
                    hv_[2] = obj;
                    r = jit_call_light(ctx, co, obj, w, (int)n, 1);
                    if (!JS_IsException(r) && JS_VALUE_GET_TAG(r) != JS_TAG_OBJECT && !JS_IsUninitialized(r)) {
                        JS_FreeValueRT(rt, r);
                        r = js_dup(obj);
                    }
                    if (JS_VALUE_GET_TAG(r) == JS_TAG_OBJECT && nb == b)
                        js_learn_instance_cap(nb, r);
                    REG_ADOPT(rt, obj);
                }
            }
        }
    }
    else if (n == 1 && callee == nt && JS_VALUE_GET_TAG(callee) == JS_TAG_OBJECT && JS_VALUE_GET_TAG(w[0]) == JS_TAG_OBJECT)
        r = jit_typed_from(ctx, callee, w[0]);
    else if (n == 3 && JS_VALUE_GET_TAG(callee) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(callee)) == JS_CLASS_C_FUNCTION &&
             JS_VALUE_GET_OBJ(callee)->u.cfunc.c_function.constructor_magic == js_typed_array_constructor && JS_VALUE_GET_OBJ(callee)->u.cfunc.realm == ctx)
        r = js_typed_view_new(ctx, nt, vc(w), JS_VALUE_GET_OBJ(callee)->u.cfunc.magic);
    if (JS_IsUninitialized(r))
        r = JS_CallConstructorInternal(ctx, callee, nt, (int)n, vc(w), 0);
    JIT_LEAVE(ctx);
    return jit_out(ctx, r);
}

/* `callee`, the engine's Array of this realm, called with one value that may be a length. */
static JSValue JJ_CC jh_new_array(JSContext *ctx, JSValue callee, JSValue v)
{
    JSValueConst a = v;
    JSValue r;
    JIT_ENTER(ctx, 2, callee, v);

    if (likely(JS_VALUE_GET_TAG(v) == JS_TAG_INT && JS_VALUE_GET_INT(v) >= 0)) {
        uint32_t n = (uint32_t)JS_VALUE_GET_INT(v), room = n + (n == 0);
        JSObject *p = room > JS_YARR_LONG || !JS_RELAXED_LOAD(y_interp_on) || y_formless || !y_mine(ctx) ? NULL :
                      room > JS_YARR_MAX ? js_young_long_array(ctx, 0, (int)room) :
                      js_young_array_cell(ctx, 4 + room, &js_young_arr_bsi[room], ctx->array_shape, 1, (int)room, 0);

        r = p != NULL ? js_young_result(JIT_OBJVAL(p)) : js_new_array_room(ctx, n);
        if (likely(!JS_IsException(r)))
            JS_PROPS(JS_VALUE_GET_OBJ(r))[0].u.value = v;       /* its length is its first property */
#if QJS_PACKED_ARRAYS
        if (p == NULL && n >= JS_PACK_MIN && likely(!JS_IsException(r)))
            JS_SET_PACKED(JS_VALUE_GET_OBJ(r), JS_ARR_KIND_INT32);
#endif
    } else
        r = JS_CallConstructorInternal(ctx, callee, callee, 1, &a, 0);
    JIT_LEAVE(ctx);
    return jit_out(ctx, r);
}

/* Map.prototype.get and has, and has of a Set and the weak ones. Anything but such an object is left to the builtin, which complains. */
/* The record of a key that is no rope. */
static inline __attribute__((always_inline)) JSMapRecord *jit_map_find(JSContext *ctx, JSMapState *s, JSValue key)
{
    if (JS_VALUE_GET_TAG(key) == JS_TAG_OBJECT)
        return map_find_object(ctx, s, key);
    if (JS_VALUE_GET_TAG(key) == JS_TAG_STRING)
        return map_find_string(ctx, s, key);
    if (likely(JS_VALUE_GET_TAG(key) == JS_TAG_INT))
        return map_find_int(ctx, s, key);
    return map_find_record(ctx, s, map_normalize_key_const(ctx, key));
}

static JSValue JJ_CC jh_map_get(JSContext *ctx, JSValue m, JSValue key, JSValue callee)
{
    int magic = JS_VALUE_GET_OBJ(callee)->u.cfunc.magic;
    JSValueConst a = key;
    JSValue r;

    if (likely(JS_VALUE_GET_TAG(m) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(m)) == JS_CLASS_MAP + magic && JS_VALUE_GET_TAG(key) != JS_TAG_STRING_ROPE)) {
        /* nothing is allocated and nothing called; the map keeps what is returned */
        JSMapState *s = JS_VALUE_GET_OBJ(m)->u.map_state;
        JSMapRecord *mr = jit_map_find(ctx, s, key);

        return mr != NULL ? mr->value : JS_UNDEFINED;
    }
    JIT_ENTER(ctx, 3, m, key, callee);

    if (likely(JS_VALUE_GET_TAG(m) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(m)) == JS_CLASS_MAP + magic))
        r = js_map_get(ctx, m, 1, &a, magic);
    else
        r = JS_Call(ctx, callee, m, 1, &a);
    JIT_LEAVE(ctx);
    return jit_out(ctx, r);
}

static bool jit_is_has_own(JSValue f)
{
    const JSObject *p = JS_VALUE_GET_TAG(f) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(f) : NULL;

    return p != NULL && JS_CLASS(p) == JS_CLASS_C_FUNCTION && p->u.cfunc.cproto == JS_CFUNC_generic && p->u.cfunc.c_function.generic == js_object_hasOwnProperty;
}

/* o.hasOwnProperty(key), which is `f` as far as anybody has seen */
static JSValue JJ_CC jh_has_own(JSContext *ctx, JSValue o, JSValue key, JSValue f)
{
    JSValue r;

    if (likely(jit_is_has_own(f))) {
        int k;

        /* the name a for-in over an object of this shape is at */
        if (JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT && JS_VALUE_GET_TAG(key) == JS_TAG_STRING && JS_SHAPE(JS_VALUE_GET_OBJ(o)) == ctx->rt->forin_shape &&
            JS_VALUE_GET_STRING(key) == (JSString *)ctx->rt->forin_key)
            return JS_TRUE;
        k = js_has_own_atom_key(ctx, o, key);

        if (likely(k >= 0))
            return js_bool(k);
    }
    JIT_ENTER(ctx, 3, o, key, f);

    r = jit_call(ctx, f, o, &key, 1);
    JIT_LEAVE(ctx);
    return jit_out(ctx, r);
}

/* Object.hasOwn(o, key), which is `f` */
static JSValue JJ_CC jh_has_own_of(JSContext *ctx, JSValue o, JSValue key, JSValue f)
{
    int k = js_has_own_atom_key(ctx, o, key);
    JSValue r, a[2] = { o, key };

    if (likely(k >= 0))
        return js_bool(k);
    JIT_ENTER(ctx, 3, o, key, f);

    r = jit_call(ctx, f, JS_UNDEFINED, a, 2);
    JIT_LEAVE(ctx);
    return jit_out(ctx, r);
}

static JSValue JJ_CC jh_map_has(JSContext *ctx, JSValue m, JSValue key, JSValue callee)
{
    int magic = JS_VALUE_GET_OBJ(callee)->u.cfunc.magic;
    JSValueConst a = key;
    JSValue r;

    if (likely(JS_VALUE_GET_TAG(m) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(m)) == JS_CLASS_MAP + magic && JS_VALUE_GET_TAG(key) != JS_TAG_STRING_ROPE)) {
        /* nothing is allocated and nothing called; the map keeps what is returned */
        JSMapState *s = JS_VALUE_GET_OBJ(m)->u.map_state;
        JSMapRecord *mr = jit_map_find(ctx, s, key);

        return js_bool(mr != NULL);
    }
    JIT_ENTER(ctx, 3, m, key, callee);

    if (likely(JS_VALUE_GET_TAG(m) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(m)) == JS_CLASS_MAP + magic))
        r = js_map_has(ctx, m, 1, &a, magic);
    else
        r = JS_Call(ctx, callee, m, 1, &a);
    JIT_LEAVE(ctx);
    return jit_out(ctx, r);
}

/* The character at `i`, which is inside `s`, together with the other half of a pair. */
/* Number.isInteger and the like of a value that is no int: `what` is the builtin's JI_ number. Runs nothing. */
static JSValue JJ_CC jh_is_array(JSContext *ctx, JSValue v)
{
    int r;

    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
        return JS_FALSE;
    if (likely(JS_CLASS(JS_VALUE_GET_OBJ(v)) != JS_CLASS_PROXY))
        return js_bool(JS_CLASS(JS_VALUE_GET_OBJ(v)) == JS_CLASS_ARRAY);
    {
        JIT_ENTER(ctx, 1, v);

        r = js_is_array(ctx, v);
        JIT_LEAVE(ctx);
    }
    return r < 0 ? JS_EXCEPTION : js_bool(r);
}

static JSValue JJ_CC jh_num_is(JSContext *ctx, JSValue v, JSValue which)
{
    int what = JS_VALUE_GET_INT(which);
    double d;

    (void)ctx;
    if (JS_VALUE_GET_TAG(v) == JS_TAG_INT)
        return js_bool(what != JI_ISNAN && what != JI_GISNAN);
    if (!JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(v)))
        return JS_FALSE;
    d = JS_VALUE_GET_FLOAT64(v);
    switch (what) {
    case JI_ISNAN: case JI_GISNAN: return js_bool(isnan(d));
    case JI_ISINT: return js_bool(isfinite(d) && trunc(d) == d);
    case JI_ISSAFE: return js_bool(isfinite(d) && trunc(d) == d && fabs(d) <= 9007199254740991.0);
    default: return js_bool(isfinite(d));
    }
}

static JSValue JJ_CC jh_code_point(JSContext *ctx, JSValue s, JSValue i)
{
    JSString *p = JS_VALUE_GET_STRING(s);
    int k = JS_VALUE_GET_INT(i), c = string_get(p, k), d;

    (void)ctx;
    if (c >= 0xd800 && c < 0xdc00 && k + 1 < (int)p->len && (d = string_get(p, k + 1)) >= 0xdc00 && d < 0xe000)
        c = 0x10000 + ((c - 0xd800) << 10) + (d - 0xdc00);
    return js_int32(c);
}

/* The next character of a for-of over a string, which can be two units: its length is how far the index goes. */
static JSValue JJ_CC jh_str_step(JSContext *ctx, JSValue s, JSValue i)
{
    JSString *p = JS_VALUE_GET_STRING(s);
    int k = JS_VALUE_GET_INT(i), at = k;
    uint32_t c = (uint32_t)string_getc(p, &at);

    return jit_out(ctx, at - k == 1 ? js_new_string_char(ctx, (uint16_t)c) : js_new_string16_len(ctx, str16(p) + k, 2));
}

/* BigInt.asUintN or, from bit 8 of `how`, asIntN, with `how & 255` bits, of a value that may be anything. */
static JSValue JJ_CC jh_big_as(JSContext *ctx, JSValue v, uint64_t how)
{
    JSValue r, a[2] = { js_int32((int32_t)(how & 255)), v };

    if (likely(JS_VALUE_GET_TAG(v) == JS_TAG_SHORT_BIG_INT || JS_VALUE_GET_TAG(v) == JS_TAG_BIG_INT))
        return jit_out(ctx, js_bigint_asUintN(ctx, JS_UNDEFINED, 2, a, (int)(how >> 8)));
    {
    JIT_ENTER(ctx, 1, v);

    r = js_bigint_asUintN(ctx, JS_UNDEFINED, 2, a, (int)(how >> 8));
    JIT_LEAVE(ctx);
    }
    return jit_out(ctx, r);
}

#if QJS_EMBED
/* What an entry with C types returned, as a value: a pointer, or a 64-bit integer that is a BigInt. */
static JSValue JJ_CC jh_fast_box(JSContext *ctx, uint64_t v, uint64_t type)
{
    return jit_out(ctx, type == JFT_PTR ? JS_NewHostData(ctx, (void *)(uintptr_t)v, JS_NULL) : type == JFT_I64 ? JS_NewBigInt64(ctx, (int64_t)v) : JS_NewBigUint64(ctx, v));
}
#endif

static JSValue JJ_CC jh_empty_str(JSContext *ctx, JSValue s) { (void)s; return jit_out(ctx, js_empty_string(ctx->rt)); }

static JSValue JJ_CC jh_create_this(JSContext *ctx, JSValue ctor)
{
    JSValue r;
    JIT_ENTER(ctx, 1, ctor);

    /* new.target can be any constructor */
    r = js_create_from_ctor_cap_y(ctx, ctor, JS_CLASS_OBJECT, jit_bc_of(ctor) != NULL ? JS_INST_ROOM(jit_bc_of(ctor)) : 0, 1);
    JIT_LEAVE(ctx);
    return jit_out(ctx, r);
}

static JSValue JJ_CC jh_ctor_done(JSContext *ctx, JSValue obj, JSValue ret)
{
    (void)ctx;
    return JS_VALUE_GET_TAG(ret) == JS_TAG_OBJECT ? ret : obj;
}

/* ---- operators ---- */

#define JIT_GROW_MIN  64            /* characters from which a string is appended to in place */
#define JIT_GROW_MARK 2             /* JSString.hash of a buffer to grow in; hash_next is the characters it has room for, len those in use */

/*
 * `a` with `n` characters behind it, for a string that is built up piece by piece. The characters are in a buffer with room to grow and the
 * string is a slice of it, so what is appended next only has to be written behind the others. A slice keeps its characters: one that does not
 * end where the buffer does, because something was appended to it before, is copied to a buffer of its own. UNINIT: nothing was done.
 */
static __attribute__((noinline)) JSValue jit_str_append(JSContext *ctx, JSString *a, JSValue b)
{
    uint8_t tmp[32];
    const uint8_t *s8 = NULL;
    const uint16_t *s16 = NULL;
    JSString *buf = NULL, *q;
    JSStringSlice *sl;
    uint32_t len = a->len, wide = a->is_wide_char, i;
    size_t n = 0;

    if (JS_VALUE_GET_TAG(b) == JS_TAG_STRING) {
        JSString *t = JS_VALUE_GET_STRING(b);

        n = t->len;
        if (t->is_wide_char)
            s16 = str16(t), wide = 1;
        else
            s8 = str8(t);
    } else if (!js_prim_short_text(b, tmp, &s8, &n)) {
        return JS_UNINITIALIZED;
    }
    if (n == 0 || n > len || len + n > JS_STRING_LEN_MAX / 2 || js_large_is(ctx->rt, (len + n) << wide))
        return JS_UNINITIALIZED;
    if (a->kind == JS_STRING_KIND_SLICE && a->is_wide_char == wide) {
        sl = (JSStringSlice *)&a[1];
        buf = sl->parent;
        if (buf->hash != JIT_GROW_MARK || buf->atom_type != 0 || sl->start != 0 || buf->len != len || len + n > buf->hash_next)
            buf = NULL;
    }
    q = js_alloc_string(ctx, sizeof(*sl) / 2, 1);
    if (unlikely(q == NULL))
        return JS_EXCEPTION;
    if (buf != NULL) {
        js_rc_up(buf);
    } else {
        uint32_t cap = max_uint32(len < 1u << 20 ? 2 * (len + (uint32_t)n) : len + (uint32_t)n + len / 2, 256);

        buf = js_alloc_string(ctx, (int)cap, (int)wide);
        if (unlikely(buf == NULL)) {
            js_free_rt(ctx->rt, q);
            return JS_EXCEPTION;
        }
        buf->hash = JIT_GROW_MARK;
        buf->hash_next = cap;
        if (wide)
            copy_str16((uint16_t *)&buf[1], a, 0, len);
        else
            memcpy(&buf[1], str8(a), len);
    }
    if (!wide) {
        uint8_t *d = (uint8_t *)&buf[1] + len;

        if (n == 1)
            *d = *s8;
        else
            memcpy(d, s8, n);
    } else if (s16 != NULL) {
        memcpy((uint16_t *)&buf[1] + len, s16, n * 2);
    } else {
        js_widen((uint16_t *)&buf[1] + len, s8, n);
    }
    buf->len = len + (uint32_t)n;
    q->is_wide_char = wide;
    q->kind = JS_STRING_KIND_SLICE;
    q->len = len + (uint32_t)n;
    sl = (JSStringSlice *)&q[1];
    sl->parent = buf;
    sl->start = 0;
    return JS_MKPTR(JS_TAG_STRING, q);
}

static int jit_instance_of(JSContext *ctx, JSValue a, JSValue b);
static int jit_has_name(JSContext *ctx, JSValue k, JSValue o);

/* How two numbers of which one is a bigint compare: -1, 0, 1; 2: not said. A bigint in memory is one whose value does not hold it, so its sign
   says how it compares with all others. */
static inline int jit_big_order(JSValue a, JSValue b)
{
    int ta = JS_VALUE_GET_TAG(a), tb = JS_VALUE_GET_TAG(b);

    if ((ta == JS_TAG_SHORT_BIG_INT || ta == JS_TAG_INT) && (tb == JS_TAG_SHORT_BIG_INT || tb == JS_TAG_INT) && (ta != JS_TAG_INT || tb != JS_TAG_INT)) {
        int64_t x = ta == JS_TAG_INT ? JS_VALUE_GET_INT(a) : (int64_t)JS_VALUE_GET_SHORT_BIG_INT(a);
        int64_t y = tb == JS_TAG_INT ? JS_VALUE_GET_INT(b) : (int64_t)JS_VALUE_GET_SHORT_BIG_INT(b);

        return (x > y) - (x < y);
    }
    if (ta == JS_TAG_BIG_INT && (tb == JS_TAG_SHORT_BIG_INT || tb == JS_TAG_INT))
        return js_bigint_sign(JS_VALUE_GET_PTR(a)) ? -1 : 1;
    if (tb == JS_TAG_BIG_INT && (ta == JS_TAG_SHORT_BIG_INT || ta == JS_TAG_INT))
        return js_bigint_sign(JS_VALUE_GET_PTR(b)) ? 1 : -1;
    return 2;
}

/* a op b of bigints when neither has to be made in memory and no limb count matters; JS_UNINITIALIZED: not such a case. */
static JSValue jit_big_binary(JSContext *ctx, JSValue a, JSValue b, uint64_t sub)
{
    int64_t y;

    if (JS_VALUE_GET_TAG(b) != JS_TAG_SHORT_BIG_INT)
        return JS_UNINITIALIZED;
    y = JS_VALUE_GET_SHORT_BIG_INT(b);
    if (JS_VALUE_GET_TAG(a) == JS_TAG_SHORT_BIG_INT) {
        int64_t x = JS_VALUE_GET_SHORT_BIG_INT(a), r;

        switch (sub) {
        case REG_BIN_ADD: if (__builtin_add_overflow(x, y, &r)) return JS_UNINITIALIZED; break;
        case REG_BIN_SUB: if (__builtin_sub_overflow(x, y, &r)) return JS_UNINITIALIZED; break;
        case REG_BIN_MUL: if (__builtin_mul_overflow(x, y, &r)) return JS_UNINITIALIZED; break;
        case REG_BIN_DIV: if (y == 0 || y == -1) return JS_UNINITIALIZED; r = x / y; break;
        case REG_BIN_MOD: if (y == 0 || y == -1) return JS_UNINITIALIZED; r = x % y; break;
        default: return JS_UNINITIALIZED;
        }
        return r >= JS_SHORT_BIG_INT_MIN && r <= JS_SHORT_BIG_INT_MAX ? __JS_NewShortBigInt(ctx, r) : JS_UNINITIALIZED;
    }
#if JS_LIMB_BITS == 64 && defined(__x86_64__)
    if (sub == REG_BIN_MOD && y > 0 && !js_bigint_sign(JS_VALUE_GET_PTR(a))) {
        const JSBigInt *p = JS_VALUE_GET_PTR(a);
        uint64_t r = 0, q;
        uint32_t i;

        for (i = p->len; i-- > 0;)
            __asm__("divq %4" : "=a"(q), "=d"(r) : "0"(p->tab[i]), "1"(r), "r"((uint64_t)y) : "cc");
        return __JS_NewShortBigInt(ctx, (int64_t)r);
    }
#endif
    return JS_UNINITIALIZED;
}

/* A value whose number is known without running anything: numbers, booleans, null and undefined. */
static inline int jit_prim_num(JSValue v, double *d)
{
    int t = JS_VALUE_GET_TAG(v);

    if (JS_TAG_IS_FLOAT64(t))
        *d = JS_VALUE_GET_FLOAT64(v);
    else if (t == JS_TAG_INT || t == JS_TAG_BOOL)
        *d = JS_VALUE_GET_INT(v);
    else if (t == JS_TAG_NULL)
        *d = 0;
    else if (t == JS_TAG_UNDEFINED)
        *d = NAN;
    else
        return 0;
    return 1;
}

static JSAtom jit_find_atom(JSRuntime *rt, JSString *s);

static void jit_pair_drop(JSRuntime *rt, JSJitPair *e)
{
    JSString *a = e->a, *b = e->b, *r = e->r;

    e->a = e->b = e->r = NULL;
    if (r != NULL) {
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_STRING, a));
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_STRING, b));
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_STRING, r));
    }
}

/* Two names joined, which most often names a property: a name that is made again is there already, as the atom's string when there is such an atom, and
   the lookup that comes next need not hash it. Uninitialized: they are joined in the ordinary way, and *pe is where jit_pair_note is told, or NULL. */
static inline JSValue jit_pair_find(JSRuntime *rt, JSString *a, JSString *b, JSJitPair **pe)
{
    JSJitPair *e = &rt->jit->pair[(((uintptr_t)a >> 4) * 5 ^ (uintptr_t)b >> 4) & (JIT_PAIRS - 1)];

    *pe = NULL;
    if (e->a == a && e->b == b) {
        if (likely(e->r != NULL)) {
            if (unlikely((++e->hits & 63) == 0) && e->r->atom_type == 0) {
                JSAtom atom = jit_find_atom(rt, e->r);      /* there may be a property of that name by now */

                if (atom != JS_ATOM_NULL) {
                    JSString *old = e->r;

                    e->r = rt->atom_array[atom];
                    js_rc_up(e->r);
                    JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_STRING, old));
                }
            }
            return JS_MKPTR(JS_TAG_STRING, e->r);
        }
        *pe = e;
        return JS_UNINITIALIZED;
    }
    jit_pair_drop(rt, e);
    e->a = a;
    e->b = b;
    e->hits = 0;
    return JS_UNINITIALIZED;
}

/* `r`, owned, is what the pair makes. Gives back what is used of the two strings of that text. */
static JSValue jit_pair_note(JSRuntime *rt, JSJitPair *e, JSString *a, JSString *b, JSValue r)
{
    JSString *s = JS_VALUE_GET_STRING(r);
    JSAtom atom;

    if (s->len > 64 || s->len < 2 || e->a != a || e->b != b)
        return r;
    atom = jit_find_atom(rt, s);
    if (atom != JS_ATOM_NULL) {
        s = rt->atom_array[atom];
        js_rc_up(s);
        JS_FreeValueRT(rt, r);
        r = JS_MKPTR(JS_TAG_STRING, s);
    }
    js_rc_up(a);
    js_rc_up(b);
    js_rc_up(s);
    e->r = s;
    return r;
}

static __attribute__((noinline)) JSValue jit_binary(JSContext *ctx, JSValue a, JSValue b, uint64_t sub)
{
    JSValue r;
    double x, y;
    int e;
    JSJitPair *pair = NULL;

    if (sub == REG_BIN_ADD && JS_VALUE_GET_TAG(a) == JS_TAG_STRING && JS_VALUE_GET_TAG(b) == JS_TAG_STRING &&
        JS_VALUE_GET_STRING(a)->atom_type == JS_ATOM_TYPE_STRING && JS_VALUE_GET_STRING(b)->atom_type == JS_ATOM_TYPE_STRING) {
        r = jit_pair_find(ctx->rt, JS_VALUE_GET_STRING(a), JS_VALUE_GET_STRING(b), &pair);
        if (likely(!JS_IsUninitialized(r)))
            return r;
    }
    if ((sub == REG_BIN_ADD || sub == REG_BIN_SUB || sub == REG_BIN_MUL || sub == REG_BIN_DIV) && jit_prim_num(a, &x) && jit_prim_num(b, &y))
        return js_number(sub == REG_BIN_ADD ? x + y : sub == REG_BIN_SUB ? x - y : sub == REG_BIN_MUL ? x * y : x / y);

    if (JS_VALUE_GET_TAG(a) == JS_TAG_SHORT_BIG_INT || JS_VALUE_GET_TAG(a) == JS_TAG_BIG_INT) {
        r = jit_big_binary(ctx, a, b, sub);
        if (!JS_IsUninitialized(r))
            return r;
    }

    if (sub == REG_BIN_ADD && JS_VALUE_GET_TAG(a) == JS_TAG_STRING && JS_VALUE_GET_TAG(b) == JS_TAG_STRING) {
        if (JS_VALUE_GET_STRING(a)->len == 0)
            return b;
        if (JS_VALUE_GET_STRING(b)->len == 0)
            return a;
    }
    if (sub == REG_BIN_ADD && JS_VALUE_GET_TAG(a) == JS_TAG_STRING && JS_VALUE_GET_STRING(a)->len >= JIT_GROW_MIN) {
        r = jit_str_append(ctx, JS_VALUE_GET_STRING(a), b);
        if (!JS_IsUninitialized(r))
            return jit_out(ctx, r);
    }
    if (sub == REG_BIN_INSTANCEOF || sub == REG_BIN_IN) {
        e = sub == REG_BIN_IN ? jit_has_name(ctx, a, b) : jit_instance_of(ctx, a, b);
        if (e >= 0)
            return js_bool(e);
    }
    JIT_ENTER(ctx, 2, a, b);

    if (sub == REG_BIN_ADD && (e = js_concat_short_cap(ctx, a, b, &r, 0)) != 0) {
        if (pair != NULL && e > 0)
            r = jit_pair_note(ctx->rt, pair, JS_VALUE_GET_STRING(a), JS_VALUE_GET_STRING(b), r);
        JIT_LEAVE(ctx);
        return unlikely(e < 0) ? JS_EXCEPTION : jit_out_joined(ctx, r);
    }
    e = js_regvm_binary(ctx, (int)sub, a, b, &r);
    JIT_LEAVE(ctx);
    return unlikely(e) ? JS_EXCEPTION : jit_out(ctx, r);
}

/* The digits of an integer, right-aligned before `end`. */
static inline void jit_digits(uint8_t *end, int32_t v)
{
    uint32_t u = v < 0 ? 0u - (uint32_t)v : (uint32_t)v;

    do {
        *--end = (uint8_t)('0' + u % 10);
        u /= 10;
    } while (u != 0);
    if (v < 0)
        *--end = '-';
}

static inline uint32_t jit_digit_count(int32_t v)
{
    return js_digit_count(v < 0 ? 0u - (uint32_t)v : (uint32_t)v) + (v < 0);
}

/* A short text and an integer, in this order or with `turned` in the other. */
static JSValue jit_join_int(JSContext *ctx, JSString *p, int32_t v, bool turned)
{
    uint32_t n = p->len, m = jit_digit_count(v);
    const uint8_t *c = str8(p) + n;
    JSString *r;
    uint8_t *d;

    JIT_HOLD(c);
    r = js_text_room(ctx, n + m);
    if (unlikely(r == NULL))
        return JS_EXCEPTION;
    d = (uint8_t *)&r[1] + n + m;
    if (turned) {
        js_copy_back(d, c, n);
        jit_digits(d - n, v);
    } else {
        jit_digits(d, v);
        js_copy_back(d - m, c, n);
    }
    js_text_seal(r, n + m);
    return jit_out_text(ctx, r);
}

/* Mostly it joins two short texts, which needs nothing of the above. Two names are left to it: their join may be known already. */
static JSValue JJ_CC jh_binary(JSContext *ctx, JSValue a, JSValue b, uint64_t sub)
{
    if (likely(sub == REG_BIN_ADD && JS_VALUE_GET_TAG(a) == JS_TAG_STRING && JS_VALUE_GET_TAG(b) == JS_TAG_STRING)) {
        JSString *p = JS_VALUE_GET_STRING(a), *q = JS_VALUE_GET_STRING(b), *r;
        uint32_t n = p->len, m = q->len;

        if (likely(!p->is_wide_char && !q->is_wide_char && n - 1 < JIT_GROW_MIN - 1 && m - 1 < 255 &&
                   (p->atom_type != JS_ATOM_TYPE_STRING || q->atom_type != JS_ATOM_TYPE_STRING))) {
            const uint8_t *c = str8(p), *d = str8(q);

            JIT_HOLD(c);
            JIT_HOLD(d);
            r = js_text_room(ctx, n + m);
            if (unlikely(r == NULL))
                return JS_EXCEPTION;
            js_copy_back((uint8_t *)&r[1] + n + m, d + m, m);
            js_copy_back((uint8_t *)&r[1] + n, c + n, n);
            js_text_seal(r, n + m);
            return jit_out_text(ctx, r);
        }
    }
    if (sub == REG_BIN_ADD && JS_VALUE_GET_TAG(a) == JS_TAG_STRING && JS_VALUE_GET_TAG(b) == JS_TAG_INT && !JS_VALUE_GET_STRING(a)->is_wide_char &&
        JS_VALUE_GET_STRING(a)->len < JIT_GROW_MIN)
        return jit_join_int(ctx, JS_VALUE_GET_STRING(a), JS_VALUE_GET_INT(b), false);
    if (sub == REG_BIN_ADD && JS_VALUE_GET_TAG(a) == JS_TAG_INT && JS_VALUE_GET_TAG(b) == JS_TAG_STRING && !JS_VALUE_GET_STRING(b)->is_wide_char &&
        JS_VALUE_GET_STRING(b)->len < 255)
        return jit_join_int(ctx, JS_VALUE_GET_STRING(b), JS_VALUE_GET_INT(a), true);
    return jit_binary(ctx, a, b, sub);
}

static inline JSAtom jit_key_atom(JSContext *ctx, JSValue k);
static inline bool jit_is_proxy(JSValue o);
static JSValue jit_proxy_has(JSContext *ctx, JSValue o, JSAtom atom);
static JSValue JJ_CC jh_in(JSContext *ctx, JSValue a, JSValue b, uint64_t sub)
{
    int e;

    if (likely(JS_VALUE_GET_TAG(a) == JS_TAG_INT && JS_VALUE_GET_INT(a) >= 0 && JS_VALUE_GET_TAG(b) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(b);
        uint32_t i = (uint32_t)JS_VALUE_GET_INT(a);

        if (is_typed_array(JS_CLASS(p)))
            return js_bool(i < p->u.array.count);       /* no prototype is asked for an index */
        if (js_array_lacks(ctx, p, i))
            return JS_FALSE;
        e = js_index_present(ctx, p, i);
        if (likely(e >= 0))
            return js_bool(e);
    }
    if (jit_is_proxy(b)) {
        JSAtom atom = jit_key_atom(ctx, a);

        if (atom != JS_ATOM_NULL)
            return jit_proxy_has(ctx, b, atom);
    }
    return jh_binary(ctx, a, b, sub);
}

#define JIT_OWN_MARK 4              /* JSString.hash of a slice only the loop that builds it up can name */
#define JIT_OWN_FLAT 8              /* the same of a string with its characters behind it; hash_next is the number it has room for */

/*
 * a + b in a loop where nothing else can name the string `a` (grow_strings). The string made in the last turn is made longer when there is room behind
 * its characters and no object holds it: a short one has them in itself, a longer one is a slice that ends where its buffer does. `sub` is REG_BIN_ADD.
 */
static JSValue JJ_CC jh_str_add(JSContext *ctx, JSValue a, JSValue b, uint64_t sub)
{
    JSString *cut = ctx->rt->jit->cut;
    JSValue r;

    if (likely(JS_VALUE_GET_TAG(a) == JS_TAG_STRING)) {
        JSString *s = JS_VALUE_GET_STRING(a), *q;
        uint32_t len = s->len, i;
        const uint8_t *c = NULL;
        uint8_t tmp[64];            /* the text is in the middle: whole blocks are copied */
        size_t n = 0;

        if (likely(JS_VALUE_GET_TAG(b) == JS_TAG_STRING)) {
            JSString *t = JS_VALUE_GET_STRING(b);

            if (!t->is_wide_char) {
                c = str8(t);
                n = t->len;
            }
        } else if (!js_prim_short_text(b, tmp + 16, &c, &n)) {
            c = NULL;
        }
        if (c != NULL && s->hash == JIT_OWN_FLAT && s->atom_type == 0 && s->kind == JS_STRING_KIND_NORMAL && JS_REF_COUNT(s) == 0 &&
            n <= s->hash_next - len) {
            uint8_t *d = (uint8_t *)&s[1] + len;

            if (JS_COPY_WHOLE && likely(n <= 16 && s->hash_next - len >= 16 && ((uintptr_t)c & 4095) <= 4080)) {
                struct { uint64_t v[2]; } x;

                memcpy(&x, c, 16);
                memcpy(d, &x, 16);
            } else {
                memcpy(d, c, n);
            }
            d[n] = 0;
            s->len = len + (uint32_t)n;
            return a;
        }
        if (c != NULL && s->hash == JIT_OWN_MARK && s->kind == JS_STRING_KIND_SLICE && s->atom_type == 0 && JS_REF_COUNT(s) == 0) {
            JSString *buf = ((JSStringSlice *)&s[1])->parent;

            if (buf->hash == JIT_GROW_MARK && buf->atom_type == 0 && buf->len == len && n <= buf->hash_next - len && len + n <= JS_STRING_LEN_MAX / 2) {
                if (s->is_wide_char) {
                    for (i = 0; i < n; i++)
                        ((uint16_t *)&buf[1])[len + i] = c[i];
                } else if (n == 1) {
                    ((uint8_t *)&buf[1])[len] = *c;
                } else {
                    memcpy((uint8_t *)&buf[1] + len, c, n);
                }
                buf->len = s->len = len + (uint32_t)n;
                return a;
            }
        }
        if (c != NULL && !s->is_wide_char && n != 0 && len + n < JIT_GROW_MIN) {
            /* a string of its own, with room for as many again */
            uint32_t to = len + (uint32_t)n, cap = (uint32_t)(((sizeof(*q) + 2 * to + 1 + 15) & ~(size_t)15) - sizeof(*q) - 1);
            uint8_t *d;

            q = js_text_room(ctx, cap);
            if (unlikely(q == NULL))
                return JS_EXCEPTION;
            d = (uint8_t *)&q[1];
            js_copy_back(d + to, c + n, n);
            js_copy_back(d + len, str8(s) + len, len);
            js_text_seal(q, to);
            q->hash = JIT_OWN_FLAT;
            q->hash_next = cap;
            return jit_out(ctx, JS_MKPTR(JS_TAG_STRING, q));
        }
    }
    if (JS_VALUE_GET_TAG(a) == JS_TAG_STRING && JS_VALUE_GET_STRING(a)->len >= JIT_GROW_MIN) {
        r = jit_str_append(ctx, JS_VALUE_GET_STRING(a), b);
        if (!JS_IsUninitialized(r)) {
            r = jit_out(ctx, r);
            goto made;
        }
    }
    if (JS_VALUE_GET_TAG(b) == JS_TAG_STRING && JS_VALUE_GET_STRING(b) == cut && cut != NULL) {
        const JSStringSlice *sl = (const JSStringSlice *)&cut[1];
        int from = (int)(sl->start >> cut->is_wide_char);

        /* what is done now may keep it */
        b = js_sub_string(ctx, sl->parent, from, from + (int)cut->len);
        if (JS_IsException(b))
            return b;
        b = jit_out(ctx, b);
    }
    r = jh_binary(ctx, a, b, sub);
 made:
    if (JS_VALUE_GET_TAG(r) == JS_TAG_STRING && JS_VALUE_GET_PTR(r) != JS_VALUE_GET_PTR(a) &&
        (JS_VALUE_GET_TAG(b) != JS_TAG_STRING || JS_VALUE_GET_PTR(r) != JS_VALUE_GET_PTR(b))) {
        JSString *q = JS_VALUE_GET_STRING(r);

        /* a slice with a buffer of this kind was made just now */
        if (q->kind == JS_STRING_KIND_SLICE && q->atom_type == 0 && ((JSStringSlice *)&q[1])->parent->hash == JIT_GROW_MARK &&
            ((JSStringSlice *)&q[1])->parent->atom_type == 0 && JS_REF_COUNT(q) == 0)
            q->hash = JIT_OWN_MARK;
    }
    return r;
}

/* The value such a loop begins with: something else may name it, so it stays as it is. */
static JSValue JJ_CC jh_str_keep(JSContext *ctx, JSValue v)
{
    (void)ctx;
    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING) {
        JSString *s = JS_VALUE_GET_STRING(v);

        if (s->atom_type == 0 && s->hash == (s->kind == JS_STRING_KIND_SLICE ? JIT_OWN_MARK : JIT_OWN_FLAT))
            s->hash = 0;
    }
    return v;
}

/* a instanceof b for a function that was given nothing of its own to say about it: 0 or 1; -1: not such a case. Nothing is run. */
static int jit_instance_of(JSContext *ctx, JSValue a, JSValue b)
{
    JSObject *f, *p, *o;
    JSPlace pr;
    JSShapeProperty *prs;

    if (JS_VALUE_GET_TAG(b) != JS_TAG_OBJECT)
        return -1;
    f = JS_VALUE_GET_OBJ(b);
    if ((JS_CLASS(f) != JS_CLASS_BYTECODE_FUNCTION && JS_CLASS(f) != JS_CLASS_C_FUNCTION) || JS_SHAPE(f)->proto != JS_VALUE_GET_OBJ(ctx->function_proto) ||
        find_own_property1(f, JS_ATOM_Symbol_hasInstance))
        return -1;
    if (JS_VALUE_GET_TAG(a) != JS_TAG_OBJECT)
        return 0;
    prs = find_own_property(&pr, f, JS_ATOM_prototype);
    if (prs == NULL || (prs->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || JS_VALUE_GET_TAG(js_place_get(pr)) != JS_TAG_OBJECT)
        return -1;
    p = JS_VALUE_GET_OBJ(js_place_get(pr));
    for (o = JS_VALUE_GET_OBJ(a);; ) {
        if (JS_CLASS(o) == JS_CLASS_PROXY)
            return -1;
        o = JS_SHAPE(o)->proto;
        if (o == NULL)
            return 0;
        if (o == p)
            return 1;
    }
}

/* k in o for a name and objects without anything special: 0 or 1; -1: not such a case. */
static int jit_has_name(JSContext *ctx, JSValue k, JSValue o)
{
    JSObject *p;
    JSPlace pr;
    JSAtom atom;

    if (JS_VALUE_GET_TAG(o) != JS_TAG_OBJECT || !js_key_atom_known(ctx->rt, k, &atom))
        return -1;
    p = JS_VALUE_GET_OBJ(o);
    if (__JS_AtomIsTaggedInt(atom))
        return js_index_present(ctx, p, __JS_AtomToUInt32(atom));
    for (; p != NULL; p = JS_SHAPE(p)->proto) {
        if (JO_W(p)->is_exotic && !(JS_CLASS(p) == JS_CLASS_ARRAY && JO_W(p)->fast_array))
            return -1;
        if (atom != JS_ATOM_NULL && find_own_property(&pr, p, atom) != NULL)
            return 1;
    }
    return 0;
}

/* Several values with a string among the first or last two, joined in this order. All are primitives, none is a symbol. */

static JSValue jit_join(JSContext *ctx, const JSValue *v, int n)
{
    uint8_t tmp[JJ_JOIN_MAX][64], *d;
    const uint8_t *s[JJ_JOIN_MAX];      /* NULL for an integer */
    size_t len[JJ_JOIN_MAX], total = 0;
    JSString *q;
    JSValue r;
    int i;

    for (i = 0; i < n; i++) {
        if (likely(JS_VALUE_GET_TAG(v[i]) == JS_TAG_STRING)) {
            JSString *p = JS_VALUE_GET_STRING(v[i]);

            if (p->is_wide_char)
                goto one_by_one;
            s[i] = str8(p);
            len[i] = p->len;
        } else if (JS_VALUE_GET_TAG(v[i]) == JS_TAG_INT) {
            s[i] = NULL;
            len[i] = jit_digit_count(JS_VALUE_GET_INT(v[i]));
        } else if (!js_prim_short_text(v[i], tmp[i] + 16, &s[i], &len[i])) {
            goto one_by_one;
        }
        if ((total += len[i]) > 512)
            goto one_by_one;
    }
    q = js_text_room(ctx, (uint32_t)total);
    if (unlikely(q == NULL))
        return JS_EXCEPTION;
    for (d = (uint8_t *)&q[1] + total, i = n - 1; i >= 0; d -= len[i--])
        if (likely(s[i] != NULL))
            js_copy_back(d, s[i] + len[i], len[i]);
        else
            jit_digits(d, JS_VALUE_GET_INT(v[i]));
    js_text_seal(q, (uint32_t)total);
    return jit_out_text(ctx, q);
one_by_one:
    {
        JSJitVals hv = { ctx->rt->jit->vals, (JSValue *)v, (uint32_t)n };

        ctx->rt->jit->vals = &hv;
        r = JS_IsString(v[0]) || JS_IsString(v[1]) ? v[0] : jh_binary(ctx, JS_AtomToString(ctx, JS_ATOM_empty_string), v[0], REG_BIN_ADD);
        for (i = 1; i < n && !JS_IsException(r); i++)
            r = jh_binary(ctx, r, v[i], REG_BIN_ADD);
        ctx->rt->jit->vals = hv.prev;
        return r;
    }
}
static JSValue JJ_CC jh_join3(JSContext *ctx, JSValue a, JSValue b, JSValue c) { JSValue v[] = { a, b, c }; return jit_join(ctx, v, 3); }
static JSValue JJ_CC jh_join4(JSContext *ctx, JSValue a, JSValue b, JSValue c, JSValue d) { JSValue v[] = { a, b, c, d }; return jit_join(ctx, v, 4); }
static JSValue JJ_CC jh_joinn(JSContext *ctx, uint64_t u0, uint64_t u1, JSValue *w, uint64_t n)
{
    (void)u0;
    (void)u1;
    return jit_join(ctx, w, (int)n);
}
static JSValue JJ_CC jh_join5(JSContext *ctx, JSValue a, JSValue b, JSValue c, JSValue d, JSValue e)
{
    JSValue v[] = { a, b, c, d, e };

    return jit_join(ctx, v, 5);
}

static JSValue JJ_CC jh_unary(JSContext *ctx, JSValue a, uint64_t sub)
{
    JSValue r;
    int e;
    JIT_ENTER(ctx, 1, a);

    e = js_regvm_unary(ctx, (int)sub, a, &r);
    JIT_LEAVE(ctx);
    return unlikely(e) ? JS_EXCEPTION : jit_out(ctx, r);
}

/* The order of two strings, -1, 0 or 1: the first characters nearly always decide. */
static int jit_str_order(JSString *a, JSString *b)
{
    if (likely(!a->is_wide_char && !b->is_wide_char && a->len != 0 && b->len != 0)) {
        int d = (int)str8(a)[0] - (int)str8(b)[0];

        if (d != 0)
            return d < 0 ? -1 : 1;
    }
    {
        int d = js_string_compare(a, b);

        return (d > 0) - (d < 0);
    }
}

static int JJ_CC jh_leq(JSContext *ctx, JSValue a, JSValue b, uint64_t inv);

static JSValue JJ_CC jh_compare(JSContext *ctx, JSValue a, JSValue b, uint64_t sub)
{
    int r, op = (int)(sub & ~(uint64_t)REG_CMP_INVERT);

    if (likely(JS_VALUE_GET_TAG(a) == JS_TAG_STRING && JS_VALUE_GET_TAG(b) == JS_TAG_STRING && op >= REG_BIN_LT && op <= REG_BIN_GTE)) {
        /* for each operator the answers to less, the same and more */
        static const uint8_t yes[] = { [REG_BIN_LT - REG_BIN_LT] = 1, [REG_BIN_LTE - REG_BIN_LT] = 3, [REG_BIN_GT - REG_BIN_LT] = 4, [REG_BIN_GTE - REG_BIN_LT] = 6 };

        r = js_string_compare(JS_VALUE_GET_STRING(a), JS_VALUE_GET_STRING(b));
        return js_bool((yes[op - REG_BIN_LT] >> (r > 0 ? 2 : r == 0) & 1) ^ ((sub & REG_CMP_INVERT) != 0));
    }
    if (op == REG_BIN_EQ || op == REG_BIN_NEQ) {
        r = jh_leq(ctx, a, b, (op == REG_BIN_NEQ) ^ ((sub & REG_CMP_INVERT) != 0));
        if (r != 2)
            return js_bool(r);
    }
    r = JS_VALUE_GET_TAG(a) == JS_TAG_STRING && JS_VALUE_GET_TAG(b) == JS_TAG_STRING ? jit_str_order(JS_VALUE_GET_STRING(a), JS_VALUE_GET_STRING(b)) :
        jit_big_order(a, b);
    if (r != 2) {
        int inv = (sub & REG_CMP_INVERT) != 0;

        switch (op) {
        case REG_BIN_LT: return js_bool((r < 0) ^ inv);
        case REG_BIN_LTE: return js_bool((r <= 0) ^ inv);
        case REG_BIN_GT: return js_bool((r > 0) ^ inv);
        case REG_BIN_GTE: return js_bool((r >= 0) ^ inv);
        default: break;
        }
    }
    JIT_ENTER(ctx, 2, a, b);

    r = regvm_cmp_take(ctx, (int)sub, a, b);
    JIT_LEAVE(ctx);
    return unlikely(r < 0) ? JS_EXCEPTION : js_bool(r);
}

#if QJS_FIELD4
/* Compiled code may pass the word of a property for its value. As a value a word has the tag of an object, and only an object's is one. */
static inline JSValue jit_of_word(JSValue v) { return unlikely(v >> 48 == 0 && (v & 7) != 0) ? js_word_value((uint32_t)v) : v; }
static inline void jit_of_words(JSValue *w, uint64_t n)
{
    uint64_t k;

    JS_FEW_TIMES
    for (k = 0; k < n; k++)
        w[k] = jit_of_word(w[k]);
}
#else
#define jit_of_word(v) (v)
#define jit_of_words(w, n) ((void)0)
#endif

static int JJ_CC jh_truthy(JSContext *ctx, JSValue v) { return JS_ToBool(ctx, jit_of_word(v)); }
static int JJ_CC jh_seq(JSContext *ctx, JSValue a, JSValue b, uint64_t inv)
{
    a = jit_of_word(a);
    b = jit_of_word(b);
    if (JS_VALUE_GET_TAG(a) == JS_TAG_STRING && JS_VALUE_GET_TAG(b) == JS_TAG_STRING)
        return js_string_eq(JS_VALUE_GET_STRING(a), JS_VALUE_GET_STRING(b)) != (inv != 0);
    return js_strict_eq(ctx, a, b) != (inv != 0);
}

static inline int jit_is_text(JSValue v) { return JS_VALUE_GET_TAG(v) == JS_TAG_STRING || JS_VALUE_GET_TAG(v) == JS_TAG_STRING_ROPE; }

/* a == b for the pairs whose comparison neither runs code nor converts anything; 2 for the others. */
static int JJ_CC jh_leq(JSContext *ctx, JSValue a, JSValue b, uint64_t inv)
{
    int e, t = JS_VALUE_GET_TAG(a);

    if (t == JS_VALUE_GET_TAG(b) && (t == JS_TAG_OBJECT || t == JS_TAG_SYMBOL))
        return (JS_VALUE_GET_PTR(a) == JS_VALUE_GET_PTR(b)) != (inv != 0);
    e = regvm_loose_eq(REG_BIN_EQ, a, b);
    if (e < 0) {
        if (!jit_is_text(a) || !jit_is_text(b))
            return 2;
        return jh_seq(ctx, a, b, inv);
    }
    return e != (inv != 0);
}

static int JJ_CC jh_typeof_is(JSContext *ctx, JSValue v, uint64_t kind)
{
    static const JSAtom at[TO_COUNT] = { JS_ATOM_number, JS_ATOM_string, JS_ATOM_undefined, JS_ATOM_object, JS_ATOM_function,
                                         JS_ATOM_boolean, JS_ATOM_symbol, JS_ATOM_bigint };
    return (js_operator_typeof(ctx, v) == (int)at[kind & 0xff]) != (int)(kind >> 8);
}

static JSValue JJ_CC jh_typeof(JSContext *ctx, JSValue v) { return jit_out(ctx, JS_AtomToString(ctx, js_operator_typeof(ctx, v))); }

/* ---- properties ---- */

/* The cache of the instruction at `site >> 32` was filled, which may have changed the kind of its first entry. The interpreter's instruction
   for an own property does not look at the kind, so it has to be the general one again. */
static void jit_unquicken(JSFunctionBytecode *b, uint64_t site)
{
    uint8_t *ip = b->regvm_code + (site >> 32);

    if (*ip != regvm_rop_canonical(*ip) && (b->regvm_pic == NULL || REG_PIC_KIND(&b->regvm_pic[(uint32_t)site]) != REG_PIC_OWN))
        *ip = (uint8_t)regvm_rop_canonical(*ip);
}

/* The name `k` is, when it is known without asking an object for its text; not counted. */
static inline JSAtom jit_key_atom(JSContext *ctx, JSValue k)
{
    int t = JS_VALUE_GET_TAG(k);

    if (t == JS_TAG_INT)
        return JS_VALUE_GET_INT(k) >= 0 ? __JS_AtomFromUInt32((uint32_t)JS_VALUE_GET_INT(k)) : JS_ATOM_NULL;
    if (t == JS_TAG_SYMBOL || (t == JS_TAG_STRING && JS_VALUE_GET_STRING(k)->atom_type == JS_ATOM_TYPE_STRING))
        return js_get_atom_index(ctx->rt, JS_VALUE_GET_PTR(k));
    return JS_ATOM_NULL;
}

static inline bool jit_is_proxy(JSValue o)
{
    return JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(o)) == JS_CLASS_PROXY;
}

/* The trap `name` of the proxy `o`, called like any other function a helper calls: with the target, the property's name, and then `more` values (`x`,
   the proxy). JS_UNINITIALIZED: nothing was done, the engine has to do all of it; `target` is an
   object then only when the handler has no such trap. The answer is not checked. */
static JSValue jit_trap(JSContext *ctx, JSValue o, JSAtom name, JSAtom atom, JSValue x, int more, JSValue *target)
{
    JSProxyData *s = JS_GetOpaque(o, JS_CLASS_PROXY);
    JSValue w[4], trap, r;
    JSLookEntry *e;
    JSObject *h;
    int n = 2;

    *target = JS_UNDEFINED;
    if (s->is_revoked || js_check_stack_overflow(ctx->rt, 1024))
        return JS_UNINITIALIZED;
    h = JS_VALUE_GET_OBJ(s->handler);
    if (JO_W(h)->is_exotic || (e = js_look(ctx->rt, h, name)) == NULL || e->kind != JS_LOOK_DATA) {
        if (!JO_W(h)->is_exotic && e != NULL && e->kind == JS_LOOK_ABSENT)
            *target = s->target;
        return JS_UNINITIALIZED;
    }
    trap = js_place_get(js_look_prop(e, h));
    if (JS_VALUE_GET_TAG(trap) != JS_TAG_OBJECT)
        return JS_UNINITIALIZED;
    w[0] = *target = s->target;
    if (__JS_AtomIsTaggedInt(atom)) {
        w[1] = JS_AtomToValue(ctx, atom);
        if (JS_IsException(w[1]))
            return JS_EXCEPTION;
    } else {
        JSAtomStruct *a = ctx->rt->atom_array[atom];

        w[1] = JS_MKPTR(a->atom_type == JS_ATOM_TYPE_STRING ? JS_TAG_STRING : JS_TAG_SYMBOL, a);
    }
    if (more == 2)
        w[n++] = x;
    if (more != 0)
        w[n++] = o;
    {
    JSValue key = w[1];
    JIT_ENTER_W(ctx, w, n, 5, o, trap, s->handler, x, key);

    r = jit_call(ctx, trap, s->handler, w, n);
    JIT_LEAVE(ctx);
    if (__JS_AtomIsTaggedInt(atom))
        JS_FreeValue(ctx, key);
    }
    return r;
}

/* o[atom] for a proxy. */
static JSValue jit_proxy_get(JSContext *ctx, JSValue o, JSAtom atom)
{
    JSValue target, r = jit_trap(ctx, o, JS_ATOM_get, atom, JS_UNDEFINED, 1, &target);

    if (likely(!JS_IsUninitialized(r))) {
        if (likely(!JS_IsException(r)) && unlikely(!js_proxy_target_open(target, atom))) {
            JIT_ENTER(ctx, 1, o);

            r = js_proxy_get_answer(ctx, target, atom, r);
            JIT_LEAVE(ctx);
        }
    } else {
        JIT_ENTER(ctx, 1, o);

        if (JS_VALUE_GET_TAG(target) == JS_TAG_OBJECT && !JO_W(JS_VALUE_GET_OBJ(target))->is_exotic) {
            JSLookEntry *e = js_look(ctx->rt, JS_VALUE_GET_OBJ(target), atom);

            if (likely(e != NULL && e->kind != JS_LOOK_GETTER)) {
                JIT_LEAVE(ctx);
                return e->kind == JS_LOOK_DATA ? js_place_get(js_look_prop(e, JS_VALUE_GET_OBJ(target))) : JS_UNDEFINED;
            }
        }

        r = js_proxy_get(ctx, o, atom, o);
        JIT_LEAVE(ctx);
    }
    return jit_out(ctx, r);
}

/* o[atom] = v for a proxy, in strict code or not as JS_PROP_THROW_STRICT finds out. */
static JSValue jit_proxy_set(JSContext *ctx, JSValue o, JSAtom atom, JSValue v)
{
    JSValue target, r = jit_trap(ctx, o, JS_ATOM_set, atom, v, 2, &target);
    int k;
    JIT_ENTER(ctx, 2, o, v);

    if (likely(!JS_IsUninitialized(r)))
        k = JS_IsException(r) ? -1 : js_proxy_set_answer(ctx, target, atom, v, r, JS_PROP_THROW_STRICT);
    else
        k = js_proxy_set(ctx, o, atom, v, o, JS_PROP_THROW_STRICT);
    JIT_LEAVE(ctx);
    return unlikely(k < 0) ? JS_EXCEPTION : JS_UNDEFINED;
}

/* atom in o for a proxy. */
static JSValue jit_proxy_has(JSContext *ctx, JSValue o, JSAtom atom)
{
    JSValue target, r = jit_trap(ctx, o, JS_ATOM_has, atom, JS_UNDEFINED, 0, &target);
    int k;
    JIT_ENTER(ctx, 1, o);

    if (likely(!JS_IsUninitialized(r)))
        k = JS_IsException(r) ? -1 : js_proxy_has_answer(ctx, target, atom, r);
    else
        k = js_proxy_has(ctx, o, atom);
    JIT_LEAVE(ctx);
    return unlikely(k < 0) ? JS_EXCEPTION : js_bool(k);
}

static JSValue JJ_CC jh_get_field(JSContext *ctx, JSValue o, uint64_t atom, JSFunctionBytecode *b, uint64_t site)
{
    JSRegPIC *pic = b->regvm_pic;
    JSValue r;

    /* a site that meets more shapes than it can name: the table all sites share is asked first */
    if (likely(JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(o);
        JSLookEntry *e;

        if (atom == JS_ATOM_length && JS_CLASS(p) == JS_CLASS_ARRAY && JS_VALUE_GET_TAG(JS_PROPS(p)[0].u.value) == JS_TAG_INT)
            return JS_PROPS(p)[0].u.value;
        if (JS_CLASS(p) == JS_CLASS_PROXY)
            return jit_proxy_get(ctx, o, (JSAtom)atom);
        e = js_look(ctx->rt, p, (JSAtom)atom);
        if (likely(e != NULL)) {
            if (likely(e->kind == JS_LOOK_DATA))
                return js_place_get(js_look_prop(e, p));
            if (e->kind == JS_LOOK_ABSENT || JS_PR_GS(js_place_wide(js_look_prop(e, p))).getter == NULL)
                return JS_UNDEFINED;        /* so does a property that can only be set */
            {
            JSValue g = JS_MKPTR(JS_TAG_OBJECT, JS_PR_GS(js_place_wide(js_look_prop(e, p))).getter);
            JIT_ENTER(ctx, 2, o, g);

            r = jit_call(ctx, g, o, NULL, 0);
            JIT_LEAVE(ctx);
            }
            return jit_out(ctx, r);
        }
    } else if (JS_VALUE_GET_TAG(o) == JS_TAG_STRING || JS_VALUE_GET_TAG(o) == JS_TAG_STRING_ROPE) {
        if (atom == JS_ATOM_length)
            return js_int32(JS_VALUE_GET_TAG(o) == JS_TAG_STRING ? JS_VALUE_GET_STRING(o)->len : JS_VALUE_GET_STRING_ROPE(o)->len);
        if (regvm_string_proto_get(ctx, o, (JSAtom)atom, &r))
            return jit_out(ctx, r);
    }
    {
    JIT_ENTER(ctx, 1, o);

    if (likely(pic != NULL || (pic = regvm_pic_ensure(ctx->rt, b)) != NULL))
        r = regvm_get_field_ic(ctx, b, &pic, o, (JSAtom)atom, (int)(uint32_t)site);
    else
        r = JS_GetProperty(ctx, o, (JSAtom)atom);
    if ((uint32_t)site != REG_IC_NONE)
        jit_unquicken(b, site);
    JIT_LEAVE(ctx);
    }
    return jit_out(ctx, r);
}

/* A nursery object counts no reference to its shape until the nursery is collected. When the shape is only a cache's, which may drop it any
   time, one reference is kept for all of them till then. False: there is no place. */
static inline bool jit_hold_shape(JSRuntime *rt, JSShape *sh)
{
    JSJit *J = rt->jit;
    JSShape **e;
    uint32_t i;

    if (unlikely(J->held_at != J->ncollect)) {
        J->held_at = J->ncollect;
        jit_drop_held(rt);
    }
    i = (uint32_t)((uintptr_t)sh >> 6) * 2654435761u >> 26;
    e = &J->held[i];
    if (*e == sh)
        return true;
    if (*e != NULL) {
        e = &J->held[i ^ 1];
        if (*e == sh)
            return true;
        if (*e != NULL)
            return false;
    }
    *e = js_dup_shape(sh);
    return true;
}

/* The function that a store to `atom` of `p` calls, when that is one of the program's own; else NULL. */
static JSObject *jit_setter(JSObject *p, JSAtom atom)
{
    int n;

    for (n = 0; p != NULL && n < 16 && !JO_W(p)->is_exotic; n++, p = JS_SHAPE(p)->proto) {
        JSPlace pr;
        JSShapeProperty *prs = find_own_property(&pr, p, atom);

        if (prs != NULL) {
            JSObject *f = (prs->flags & JS_PROP_TMASK) == JS_PROP_GETSET ? JS_PR_GS(js_place_wide(pr)).setter : NULL;

            return f != NULL && JS_CLASS(f) == JS_CLASS_BYTECODE_FUNCTION ? f : NULL;
        }
    }
    return NULL;
}

/* A store by name that needs nothing but tables: a plain field the object has, or one that another object of its shape gained before. 1: done,
   -1: an exception, 0: not such a case. */
/* An array or a typed array answers itself for numbers alone: a property that a symbol names is found like that of an ordinary object. */
static inline int jit_symbols_plain(const JSObject *p) { return !JO_W(p)->is_exotic || JS_CLASS(p) == JS_CLASS_ARRAY || is_typed_array(JS_CLASS(p)); }

/* Stores into a property that `p`, which is `o`, has itself. 0: it has none of that name that takes a value. */
static inline __attribute__((always_inline)) int jit_put_own(JSContext *ctx, JSValue o, JSObject *p, JSValue v, JSAtom atom)
{
    JSRuntime *rt = ctx->rt;

    JSPlace pr;
    JSShapeProperty *prs = find_own_property(&pr, p, (JSAtom)atom);

    if (prs == NULL || (prs->flags & (JS_PROP_TMASK | JS_PROP_WRITABLE | JS_PROP_LENGTH)) != JS_PROP_WRITABLE)
        return 0;
    if (unlikely(!js_place_fits(pr, v))) {
        int r;
        JIT_ENTER(ctx, 2, o, v);

        r = js_place_for(ctx, p, &pr, v);
        JIT_LEAVE(ctx);
        if (r)
            return -1;
    }
#if QJS_DRC
    if (Y_YOUNG(p)) {
        js_place_put(pr, v);
        return 1;
    }
#endif
    if (JS_VALUE_HAS_REF_COUNT(js_place_get(pr))) {
        JIT_ENTER(ctx, 2, o, v);
        js_aot_content_store(rt, p, js_place_no(p, pr), v);
        js_place_set(ctx, pr, js_dup(v));
        JIT_LEAVE(ctx);
    } else {
        js_aot_content_store(rt, p, js_place_no(p, pr), v);
        js_place_put(pr, js_dup(v));
    }
    return 1;
}

static inline __attribute__((always_inline)) int jit_put_name(JSContext *ctx, JSValue o, JSValue v, JSAtom atom)
{
    JSRuntime *rt = ctx->rt;
    int r;

    /* the constructor of many classes, or a function that fills objects of any kind: the tables all sites share know most of the shapes */
    if (likely(JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(o);
        JSShape *sh = JS_SHAPE(p);

        if (likely(!JO_W(p)->is_exotic && !JO_W(p)->is_prototype && !JO_W(p)->gv_watched && sh->is_hashed)) {
            JSPutAddEntry *pe = JS_EXTENSIBLE(p) ? js_putadd_probe(rt, sh, (JSAtom)atom) : NULL;

            if (pe != NULL && unlikely(!JS_LEADS(p, pe->to_shape) || !JS_SHAPE_TAKES(pe->to_shape, v)))
                return 0;

            if (pe != NULL) {
                JSShape *nsh = pe->to_shape;

#if QJS_DRC
                if (Y_YOUNG(p) && JS_FITS(p, nsh) &&
                    jit_hold_shape(rt, nsh)) {
                    JS_SET_SHAPE(p, nsh);
                    js_place_put(js_place(p, pe->off), v);
                    return 1;
                }
#endif
                {
                JIT_ENTER(ctx, 2, o, v);
                r = regvm_put_add_apply_i(ctx, NULL, p, v, 0, 1, nsh, pe->off);
                JIT_LEAVE(ctx);
                }
                return unlikely(r < 0) ? -1 : 1;
            }
            return jit_put_own(ctx, o, p, v, atom);
        }
    }
    return 0;
}

static JSValue JJ_CC jh_put_field(JSContext *ctx, JSValue o, JSValue v, uint64_t atom, JSFunctionBytecode *b, uint64_t site)
{
    JSRegPIC *pic = b != NULL ? b->regvm_pic : NULL;
    JSRuntime *rt = ctx->rt;
    int r;

    r = jit_put_name(ctx, o, v, (JSAtom)atom);
    if (likely(r != 0))
        return unlikely(r < 0) ? JS_EXCEPTION : JS_UNDEFINED;
    if (jit_is_proxy(o))
        return jit_proxy_set(ctx, o, (JSAtom)atom, v);
    if (atom == JS_ATOM_length && JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(o)) == JS_CLASS_ARRAY &&
        JO_W(JS_VALUE_GET_OBJ(o))->fast_array && JS_VALUE_GET_TAG(v) == JS_TAG_INT && JS_VALUE_GET_INT(v) >= 0) {
        JIT_ENTER(ctx, 2, o, v);

        r = set_array_length(ctx, JS_VALUE_GET_OBJ(o), v, JS_PROP_THROW_STRICT);
        JIT_LEAVE(ctx);
        return unlikely(r < 0) ? JS_EXCEPTION : JS_UNDEFINED;
    }
    if (JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT) {
        JSObject *f = jit_setter(JS_VALUE_GET_OBJ(o), (JSAtom)atom);

        if (f != NULL) {
            JSValue w[1] = { v };

            return JS_IsException(jh_call(ctx, JS_MKPTR(JS_TAG_OBJECT, f), o, w, 1)) ? JS_EXCEPTION : JS_UNDEFINED;
        }
    }
    {
    JSShape *pre = NULL;
    JIT_ENTER(ctx, 2, o, v);

    /* The engine enters an addition into the shared table only while the site's own entry holds another shape, and never at a site that met
       too many of them. The helper asks the table alone, so it enters what the engine left out. */
    if (JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT) {
        JSObject *p = JS_VALUE_GET_OBJ(o);
        JSPlace pr;

        if (JS_EXTENSIBLE(p) && !JO_W(p)->is_exotic && !JO_W(p)->is_prototype && !JO_W(p)->gv_watched && JS_SHAPE(p)->is_hashed &&
            JS_SHAPE(p)->prop_count <= JS_PUTADD_MAX_PROPS && find_own_property(&pr, p, (JSAtom)atom) == NULL)
            pre = js_dup_shape(JS_SHAPE(p));
    }
    if (likely((uint32_t)site != REG_IC_NONE && (pic != NULL || (pic = regvm_pic_ensure(ctx->rt, b)) != NULL)))
        r = regvm_put_field_ic(ctx, b, &pic, o, (JSAtom)atom, v, (int)(uint32_t)site);
    else
        r = JS_SetPropertyInternal(ctx, o, (JSAtom)atom, js_dup(v), JS_PROP_THROW_STRICT);
    if ((uint32_t)site != REG_IC_NONE)
        jit_unquicken(b, site);
    if (pre != NULL) {
        JSObject *p = JS_VALUE_GET_OBJ(o);
        JSShape *nsh = JS_SHAPE(p);
        JSPlace pr;
        JSShapeProperty *prs;

        if (r >= 0 && nsh != pre && nsh->is_hashed && nsh->proto == pre->proto && nsh->prop_count == pre->prop_count + 1 && JS_SAME_FIELDS(pre, nsh) &&
            (prs = find_own_property(&pr, p, (JSAtom)atom)) != NULL && (prs->flags & (JS_PROP_TMASK | JS_PROP_C_W_E)) == JS_PROP_C_W_E &&
            ic_store_is_plain_add(pre, (JSAtom)atom))
            js_putadd_fill(rt, pre, (JSAtom)atom, nsh, js_place_no(p, pr));
        js_free_shape(rt, pre);
    }
    JIT_LEAVE(ctx);
    }
    return unlikely(r < 0) ? JS_EXCEPTION : JS_UNDEFINED;
}

/* The receiver has the shape before the addition: give it the next shape and the new property's value. */
static JSValue JJ_CC jh_add_slot(JSContext *ctx, JSValue o, JSValue v, JSShape *nsh, uint64_t off)
{
    JSObject *p = JS_VALUE_GET_OBJ(o);
    int r;

    v = jit_of_word(v);

#if QJS_DRC
    /* A nursery object stays one: it owns neither its shape, which the code holds, nor what its fields name. */
    if (likely(Y_YOUNG(p) && JS_FITS(p, nsh) && !JO_W(p)->gv_watched)) {
        JS_SET_SHAPE(p, nsh);
        js_place_put(jit_slot_at(p, off), v);
        return JS_UNDEFINED;
    }
#endif
    {
    JIT_ENTER(ctx, 2, o, v);

    (void)off;
    r = regvm_put_add_apply_i(ctx, NULL, p, v, 0, 1, nsh, (uint32_t)nsh->prop_count - 1);
    JIT_LEAVE(ctx);
    }
    return unlikely(r < 0) ? JS_EXCEPTION : JS_UNDEFINED;
}

/* The same for `n` fields at once: `nsh` is the shape after the last. */
static JSValue JJ_CC jh_add_run(JSContext *ctx, JSValue o, JSShape *nsh, JSValue *w, uint64_t n)
{
    JSObject *p = JS_VALUE_GET_OBJ(o);
    JSShape *osh = JS_SHAPE(p);
    uint32_t off = (uint32_t)(nsh->prop_count - n), k;
    int r = 0;

    jit_of_words(w, n);
    if (likely(!JO_W(p)->gv_watched)) {
#if QJS_DRC
        if (likely(Y_YOUNG(p) && JS_FITS(p, nsh))) {
            JS_SET_SHAPE(p, nsh);
            if (JS_NARROW(nsh))
                for (k = 0; k < n; k++)
                    js_place_put(js_place(p, off + k), w[k]);
            else
                memcpy(JS_PROPS(p) + off, w, n * sizeof(JSValue));
            return JS_UNDEFINED;
        }
#endif
        {
        JIT_ENTER_W(ctx, w, n, 1, o);

        if (JS_SHAPE_OUTGROWN(nsh))
            js_room_learn(p, (uint32_t)nsh->prop_size);
        if (Y_IS(p))
            y_promote_now(p);
        r = js_obj_refit(ctx, p, nsh);
        if (likely(r == 0)) {
            JS_SET_SHAPE(p, js_dup_shape(nsh));
            js_free_shape(ctx->rt, osh);
            for (k = 0; k < n; k++)
                js_place_put(js_place(p, off + k), js_dup(w[k]));
        }
        JIT_LEAVE(ctx);
        }
        return unlikely(r < 0) ? JS_EXCEPTION : JS_UNDEFINED;
    }
    {
        /* somebody wants to know of each one: it was made sure that no setter and no read-only field is in the way */
        JIT_ENTER_W(ctx, w, n, 1, o);

        nsh = js_dup_shape(nsh);
        for (k = 0; k < n && r >= 0; k++)
            r = JS_DefinePropertyValue(ctx, o, get_shape_prop(nsh)[off + k].atom, js_dup(w[k]), JS_PROP_C_W_E | JS_PROP_THROW);
        /* the code goes on with this very shape, and there may be one that differs in where the properties are */
        osh = JS_SHAPE(p);
        if (r >= 0 && osh != nsh && osh->prop_count == nsh->prop_count && JS_SAME_FIELDS(osh, nsh) && (r = js_obj_refit(ctx, p, nsh)) == 0) {
            JS_SET_SHAPE(p, js_dup_shape(nsh));
            js_free_shape(ctx->rt, osh);
        }
        js_free_shape(ctx->rt, nsh);
        JIT_LEAVE(ctx);
    }
    return unlikely(r < 0) ? JS_EXCEPTION : JS_UNDEFINED;
}

/* An index that was computed as a double is an int to the engine, too. */
static inline JSValue elem_key(JSValue k)
{
    if (JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(k))) {
        double d = JS_VALUE_GET_FLOAT64(k);

        if (d >= 0 && d <= INT32_MAX && d == (int32_t)d)
            return js_int32((int32_t)d);
    }
    return k;
}

/* regvm_array_absent for the usual array: nobody gave the builtin prototypes an element. std_array_prototype alone says only that a store
   into a hole is plain: Array.prototype is an array too, and can get elements of its own without losing it. */
static inline int jit_array_absent(JSContext *ctx, JSObject *p, uint32_t i)
{
    JSObject *ap = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY]);

    if (unlikely((int32_t)i < 0))
        return 0;                       /* the name of an ordinary property */
    if (likely(JO_W(p)->fast_array && JS_SHAPE(p)->proto == ap && ctx->std_array_prototype && JO_W(ap)->fast_array && ap->u.array.count == 0))
        return 1;
    return regvm_array_absent(p, i);
}

/* The atom with the text of `s`, which is no atom itself; no count is taken. JS_ATOM_NULL: there is none, so no property has that name. */
static JSAtom jit_find_atom(JSRuntime *rt, JSString *s)
{
    uint32_t h = hash_string(s, JS_ATOM_TYPE_STRING) & JS_ATOM_HASH_MASK, i = rt->atom_hash[h & (rt->atom_hash_size - 1)];

    while (i != 0) {
        JSAtomStruct *p = rt->atom_array[i];

        if (p->hash == h && p->atom_type == JS_ATOM_TYPE_STRING && p->len == s->len && js_string_memcmp(p, s, (int)s->len) == 0)
            return i;
        i = p->hash_next;
    }
    return JS_ATOM_NULL;
}

/* Does nothing on the prototype chain answer for names it does not have as properties? */
static int jit_plain_chain(const JSObject *p)
{
    int n;

    for (n = 0; p != NULL && n < 16; n++, p = JS_SHAPE(p)->proto)
        if (JO_W(p)->is_exotic)
            return 0;
    return p == NULL;
}

static JSValue JJ_CC jh_get_elem(JSContext *ctx, JSValue o, JSValue k)
{
    JSValue r;

    k = elem_key(k);

    if (likely(JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(o);
        int tk = JS_VALUE_GET_TAG(k);

        if (tk == JS_TAG_INT) {
            uint32_t i = (uint32_t)JS_VALUE_GET_INT(k);

            if (JS_CLASS(p) == JS_CLASS_ARRAY) {
                if (i < p->u.array.count && JS_ARR_GENERIC(p) && !js_array_slot_is_hole(JS_ARR_VALS_RD(p)[i]))
                    return JS_ARR_VALS_RD(p)[i];
#if QJS_PACKED_ARRAYS
                if (i < p->u.array.count && !JS_ARR_GENERIC(p))
                    return js_arr_packed_get(p, i);
#endif
                if (js_array_is_frozen(p) && i < js_array_held(p))
                    return JS_ARR_VALS_RD(p)[i];
                if ((JS_ARR_GENERIC(p) || i >= p->u.array.count) && jit_array_absent(ctx, p, i))
                    return JS_UNDEFINED;
            } else if (regvm_get_elem_typed(p, i, &r)) {
                return r;
            } else if (js_is_bigint_array(p) && i < p->u.array.count) {
                r = js_bigint_array_get(ctx, p, i);
                return JS_VALUE_GET_TAG(r) == JS_TAG_SHORT_BIG_INT ? r : jit_out(ctx, r);
            }
        } else if (tk == JS_TAG_STRING || tk == JS_TAG_SYMBOL) {
            JSString *ks = JS_VALUE_GET_PTR(k);

            if (tk == JS_TAG_STRING && js_forinreg_lookup(ctx->rt, p, k, &r))
                return jit_out(ctx, r);
            if (tk == JS_TAG_SYMBOL || ks->atom_type == JS_ATOM_TYPE_STRING || (ks->len != 0 && !is_digit(string_get(ks, 0)))) {
                JSAtom atom = tk == JS_TAG_SYMBOL ? js_symbol_to_atom(ctx, k) : ks->atom_type == JS_ATOM_TYPE_STRING ?
                              js_get_atom_index(ctx->rt, ks) : jit_find_atom(ctx->rt, ks);
                JSPlace pr;
                JSShapeProperty *prs;
                JSLookEntry *e;

                if (atom == JS_ATOM_NULL) {
                    if (jit_plain_chain(p))
                        return JS_UNDEFINED;
                    goto general;
                }
                prs = find_own_property(&pr, p, atom);
                if (prs != NULL && !(prs->flags & JS_PROP_TMASK) && (!JO_W(p)->is_exotic || (tk == JS_TAG_SYMBOL && jit_symbols_plain(p))))
                    return js_place_get(pr);
                e = js_look(ctx->rt, p, atom);
                if (e != NULL && e->kind == JS_LOOK_DATA)
                    return js_place_get(js_look_prop(e, p));
                if (e != NULL && e->kind == JS_LOOK_ABSENT)
                    return JS_UNDEFINED;
                if (e != NULL && e->kind == JS_LOOK_GETTER && JS_PR_GS(js_place_wide(js_look_prop(e, p))).getter != NULL) {
                    JSValue g = JS_MKPTR(JS_TAG_OBJECT, JS_PR_GS(js_place_wide(js_look_prop(e, p))).getter);
                    JIT_ENTER(ctx, 2, o, g);

                    r = jit_call(ctx, g, o, NULL, 0);
                    JIT_LEAVE(ctx);
                    return jit_out(ctx, r);
                }
            }
        }
    }
general:
    if (jit_is_proxy(o)) {
        JSAtom atom = jit_key_atom(ctx, k);

        if (atom != JS_ATOM_NULL)
            return jit_proxy_get(ctx, o, atom);
    }
    {
        JIT_ENTER(ctx, 2, o, k);

        r = JS_GetPropertyValueConst(ctx, o, k);
        JIT_LEAVE(ctx);
    }
    return jit_out(ctx, r);
}

/* Can the element behind the last one be added in place? The length may be larger already, as that of `new Array(n)` is. */
static inline int jit_array_end(JSContext *ctx, JSObject *p)
{
    return JS_CLASS(p) == JS_CLASS_ARRAY && JO_W(p)->fast_array && JS_EXTENSIBLE(p) && JS_ARR_GENERIC(p) &&
           (JS_SHAPE(p)->proto == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY]) ? ctx->std_array_prototype :
            js_array_append_is_plain(ctx, p, p->u.array.count)) &&
           JS_VALUE_GET_TAG(JS_PROPS(p)[0].u.value) == JS_TAG_INT && (get_shape_prop(JS_SHAPE(p))->flags & JS_PROP_WRITABLE) &&
           (uint32_t)JS_VALUE_GET_INT(JS_PROPS(p)[0].u.value) >= p->u.array.count && p->u.array.count < INT32_MAX;
}

static JSValue JJ_CC jh_put_elem(JSContext *ctx, JSValue o, JSValue k, JSValue v)
{
    int r;

    k = elem_key(k);
    if (likely(regvm_put_elem_fast(ctx, o, k, v)))
        return JS_UNDEFINED;
    if (JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT && JS_VALUE_GET_TAG(k) == JS_TAG_INT) {
        /* an array with holes, which the function above leaves alone */
        JSObject *p = JS_VALUE_GET_OBJ(o);
        uint32_t i = (uint32_t)JS_VALUE_GET_INT(k);

        if (js_bigint_array_put(p, i, v))
            return JS_UNDEFINED;
#if QJS_PACKED_ARRAYS
        if (JS_CLASS(p) == JS_CLASS_ARRAY && !JS_ARR_GENERIC(p) && js_arr_packed_put_quick(ctx, p, i, v))
            return JS_UNDEFINED;
#endif
        if (JS_CLASS(p) == JS_CLASS_ARRAY && i == p->u.array.count && jit_array_end(ctx, p)) {
            JIT_ENTER(ctx, 3, o, k, v);

            r = add_fast_array_element(ctx, p, js_dup(v), JS_PROP_THROW_STRICT);
            JIT_LEAVE(ctx);
            return unlikely(r < 0) ? JS_EXCEPTION : JS_UNDEFINED;
        }
        if (JS_CLASS(p) == JS_CLASS_ARRAY && JO_W(p)->fast_array && JS_HOLEY(p) && i < p->u.array.count && JS_ARR_GENERIC(p) &&
            (!js_array_slot_is_hole(JS_ARR_VALS_RD(p)[i]) || js_array_can_fill_hole_fast(ctx, p))) {
            JSValue old;

            int young = Y_YOUNG(p) && JS_RELAXED_LOAD(y_interp_on);        /* it counts none of its elements */

            old = JS_ARR_VALS_RD(p)[i];
            if (js_array_slot_is_hole(old)) {
                js_array_fill_hole(p, i, young ? v : js_dup(v));
            } else if (young) {
                JS_ARR_VALS_RD(p)[i] = v;
            } else {
                JS_ARR_VALS(p)[i] = js_dup(v);
                JS_FreeValue(ctx, old);
            }
            return JS_UNDEFINED;
        }
    }
    if (JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT && JS_VALUE_GET_TAG(k) == JS_TAG_SYMBOL) {
        JSObject *p = JS_VALUE_GET_OBJ(o);

        if (jit_symbols_plain(p) && !JO_W(p)->is_prototype && !JO_W(p)->gv_watched && jit_put_own(ctx, o, p, v, js_symbol_to_atom(ctx, k)))
            return JS_UNDEFINED;
    }
    if (jit_is_proxy(o)) {
        JSAtom atom = jit_key_atom(ctx, k);

        if (atom != JS_ATOM_NULL)
            return jit_proxy_set(ctx, o, atom, v);
    }
    {
        JIT_ENTER(ctx, 3, o, k, v);

        r = JS_SetPropertyValue(ctx, o, js_dup(k), js_dup(v), JS_PROP_THROW_STRICT);
        JIT_LEAVE(ctx);
    }
    return unlikely(r < 0) ? JS_EXCEPTION : JS_UNDEFINED;
}

/* `o[k]` where `k` was a name before. */
static JSValue JJ_CC jh_get_named(JSContext *ctx, JSValue o, JSValue k)
{
    JSRuntime *rt = ctx->rt;

    if (likely(JS_VALUE_GET_TAG(k) == JS_TAG_STRING && JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(o);
        JSString *ks = JS_VALUE_GET_STRING(k);

        if (likely(ks->atom_type == JS_ATOM_TYPE_STRING && !JO_W(p)->is_exotic)) {
            JSPlace pr;
            JSShapeProperty *prs;

            if (JS_SHAPE(p) == rt->forin_shape && ks == (JSString *)rt->forin_key)
                return js_field(p, rt->forin_idx);
            prs = find_own_property(&pr, p, js_get_atom_index(rt, ks));
            if (likely(prs != NULL && !(prs->flags & JS_PROP_TMASK)))
                return js_place_get(pr);
        }
    }
    return jh_get_elem(ctx, o, k);
}

static JSValue JJ_CC jh_put_named(JSContext *ctx, JSValue o, JSValue k, JSValue v)
{
    if (likely(JS_VALUE_GET_TAG(k) == JS_TAG_STRING && JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT)) {
        JSString *ks = JS_VALUE_GET_STRING(k);

        if (likely(ks->atom_type == JS_ATOM_TYPE_STRING)) {
            JSAtom atom = js_get_atom_index(ctx->rt, ks);
            int r = jit_put_name(ctx, o, v, atom);

            if (likely(r != 0))
                return unlikely(r < 0) ? JS_EXCEPTION : JS_UNDEFINED;
            if (!JO_W(JS_VALUE_GET_OBJ(o))->is_exotic)
                return jh_put_field(ctx, o, v, atom, NULL, (uint32_t)REG_IC_NONE);  /* which also enters the new shape into the tables */
        }
    }
    return jh_put_elem(ctx, o, k, v);
}

static JSValue JJ_CC jh_get_length(JSContext *ctx, JSValue o)
{
    JSValue r;

    if (JS_VALUE_GET_TAG(o) == JS_TAG_STRING)
        return js_int32(JS_VALUE_GET_STRING(o)->len);
    if (JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT) {
        JSObject *p = JS_VALUE_GET_OBJ(o);

        if (JS_CLASS(p) == JS_CLASS_ARRAY)
            return JS_PROPS(p)[0].u.value;
        if (JS_CLASS(p) >= JS_CLASS_UINT8C_ARRAY && JS_CLASS(p) <= JS_CLASS_FLOAT64_ARRAY && JS_SHAPE(p)->prop_count == 0 &&
            JS_SHAPE(p)->proto == JS_VALUE_GET_PTR(ctx->class_proto[JS_CLASS(p)]) &&
            (ctx->regvm_ta_len_epoch == ctx->rt->ic_watchpoint_epoch || regvm_ta_len_validate(ctx)))
            return js_int32(p->u.array.count);
    }
    {
        JIT_ENTER(ctx, 1, o);

        r = JS_GetProperty(ctx, o, JS_ATOM_length);
        JIT_LEAVE(ctx);
    }
    return jit_out(ctx, r);
}

static JSValue JJ_CC jh_get_global(JSContext *ctx, uint64_t atom, uint64_t throwing)
{
    JSValue r;

    if (qjs_aot_get_global(ctx, (int)(uint32_t)atom, (int)throwing, &r) < 0)
        return JS_EXCEPTION;
    return jit_out(ctx, r);
}

static JSValue JJ_CC jh_put_global(JSContext *ctx, JSValue v, uint64_t a, uint64_t init, JSFunctionBytecode *b)
{
    JSAtom atom = (JSAtom)a;
    int r;

    if (likely(init == 0)) {
        JSGVCell *c = ctx->gv_cells[atom & (JS_GV_CELL_SETS - 1)];
        uint32_t gen = ctx->rt->gv_cell_gen;
        JSProperty *slot = NULL;

        if (likely(c[0].atom == atom && c[0].gen == gen))
            slot = c[0].slot;
        else if (c[1].atom == atom && c[1].gen == gen)
            slot = c[1].slot;
        if (likely(slot != NULL)) {
            JSObject *p = JS_VALUE_GET_OBJ(ctx->global_obj);

            if (!(slot >= JS_PROPS(p) && slot < JS_PROPS(p) + JS_SHAPE(p)->prop_size)) {
                p = JS_VALUE_GET_OBJ(ctx->global_var_obj);
                if (!(slot >= JS_PROPS(p) && slot < JS_PROPS(p) + JS_SHAPE(p)->prop_size))
                    p = NULL;
            }
            if (likely(p != NULL) &&
                (get_shape_prop(JS_SHAPE(p))[slot - JS_PROPS(p)].flags & (JS_PROP_TMASK | JS_PROP_WRITABLE | JS_PROP_LENGTH)) == JS_PROP_WRITABLE &&
                likely(!JS_IsUninitialized(slot->u.value))) {
                js_aot_gwrite(ctx->rt, atom);
                set_value(ctx, &slot->u.value, js_dup(v));
                return JS_UNDEFINED;
            }
        }
    }
    {
        JIT_ENTER(ctx, 1, v);

        r = JS_SetGlobalVarS(ctx, atom, js_dup(v), (int)init, b->is_strict_mode);
        JIT_LEAVE(ctx);
    }
    return unlikely(r < 0) ? JS_EXCEPTION : JS_UNDEFINED;
}

static JSValue JJ_CC jh_define_field(JSContext *ctx, JSValue o, JSValue v, uint64_t atom)
{
    int r;
    JIT_ENTER(ctx, 2, o, v);

    r = regvm_define_value(ctx, NULL, o, (JSAtom)atom, v);
    JIT_LEAVE(ctx);
    return unlikely(r < 0) ? JS_EXCEPTION : JS_UNDEFINED;
}

static JSValue JJ_CC jh_define_private(JSContext *ctx, JSValue o, JSValue v, JSValue k)
{
    int r;
    JIT_ENTER(ctx, 3, o, v, k);

    r = regvm_define_private_value(ctx, NULL, o, k, v);
    JIT_LEAVE(ctx);
    return unlikely(r < 0) ? JS_EXCEPTION : JS_UNDEFINED;
}

/* The class fields of a new instance: at once when its initializer only defines constants and the shape was met before. */
static JSValue JJ_CC jh_init_fields(JSContext *ctx, JSValue func, JSValue o)
{
    JSFunctionBytecode *b = jit_bc_of(func);
    JSObject *p = JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(o) : NULL;
    JSFieldTpl *t = b != NULL ? js_field_tpl(b) : NULL;
    JSValue r;
    int i, k = 0;
    JIT_ENTER(ctx, 2, func, o);

    if (t != NULL && p != NULL && JS_EXTENSIBLE(p) && !JO_W(p)->is_exotic && !JO_W(p)->is_prototype && JS_SHAPE(p)->is_hashed)
        for (i = 0; i < t->nc && k == 0; i++)
            if (JS_SHAPE(p) == t->from[i])
                k = regvm_field_tpl_apply_shape(ctx, p, t, t->to[i]);
    if (k == 0) {
        r = jit_call(ctx, func, o, NULL, 0);
        k = JS_IsException(r) ? -1 : 1;
        if (k > 0)
            JS_FreeValue(ctx, r);
    }
    JIT_LEAVE(ctx);
    return unlikely(k < 0) ? JS_EXCEPTION : JS_UNDEFINED;
}

static JSValue JJ_CC jh_delete(JSContext *ctx, JSValue o, JSValue k)
{
    int r = -1;
    JSAtom atom;
    JIT_ENTER(ctx, 2, o, k);

    atom = JS_ValueToAtom(ctx, k);
    if (likely(atom != JS_ATOM_NULL)) {
        r = JS_DeleteProperty(ctx, o, atom, JS_PROP_THROW_STRICT);
        JS_FreeAtom(ctx, atom);
    }
    JIT_LEAVE(ctx);
    return unlikely(r < 0) ? JS_EXCEPTION : js_bool(r);
}

static JSValue JJ_CC jh_to_object(JSContext *ctx, JSValue v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT ? v : jit_out(ctx, js_pattern_object(ctx, v));
}

static JSValue JJ_CC jh_to_propkey(JSContext *ctx, JSValue v)
{
    int tag = JS_VALUE_GET_TAG(v);
    JSValue r;

    if (tag == JS_TAG_INT || tag == JS_TAG_STRING || tag == JS_TAG_STRING_ROPE || tag == JS_TAG_SYMBOL)
        return v;
    {
        JIT_ENTER(ctx, 1, v);

        r = JS_ToPropertyKey(ctx, v);
        JIT_LEAVE(ctx);
    }
    return jit_out(ctx, r);
}

/* `this` of a function that is not strict. */
static JSValue JJ_CC jh_this(JSContext *ctx, JSValue v)
{
    int tag = JS_VALUE_GET_TAG(v);

    if (tag == JS_TAG_NULL || tag == JS_TAG_UNDEFINED)
        return ctx->global_obj;
    return jh_to_object(ctx, v);
}

static JSValue JJ_CC jh_throw(JSContext *ctx, JSValue v) { return JS_Throw(ctx, js_dup(v)); }

/* ---- private names ---- */

static JSValue JJ_CC jh_get_private(JSContext *ctx, JSValue o, JSValue k)
{
    if (likely(JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT && JS_VALUE_GET_TAG(k) == JS_TAG_SYMBOL)) {
        JSPlace pr = js_priv_probe(ctx->rt, JS_VALUE_GET_OBJ(o), js_symbol_to_atom(ctx, k));

        if (likely(pr != NULL))
            return js_place_get(pr);
    }
    return jit_out(ctx, JS_GetPrivateField(ctx, o, k));
}

static JSValue JJ_CC jh_put_private(JSContext *ctx, JSValue o, JSValue v, JSValue k)
{
    return unlikely(JS_SetPrivateField(ctx, o, k, js_dup(v)) < 0) ? JS_EXCEPTION : JS_UNDEFINED;
}

static JSValue JJ_CC jh_check_brand(JSContext *ctx, JSValue o, JSValue func)
{
    int r = JS_CheckBrand(ctx, o, func);

    if (unlikely(r <= 0)) {
        if (r == 0)
            JS_ThrowTypeError(ctx, "invalid brand on object");
        return JS_EXCEPTION;
    }
    return JS_UNDEFINED;
}

/* ---- making things ---- */

/* An empty object. Each place that makes one has a nursery record of its own, which also says how much room those before it needed. */
static JSValue JJ_CC jh_new_object(JSContext *ctx, uint64_t place)
{
    uint16_t *slot = &ctx->rt->jit->objsite[place % countof(ctx->rt->jit->objsite)];
    YNursery *yn = ctx->rt->nursery;
    JSShape *sh = place & JJ_NEW_NULL ? ctx->null_shape : ctx->object_shape;
    YSite *ys;
    JSValue r;
    int young = 1;

    if (unlikely(yn == NULL))
        return jit_out(ctx, js_new_plain_object_ex(ctx, js_dup_shape(sh), 0, 0));
    if (unlikely(*slot == 0) && yn->site_n < countof(yn->site))
        *slot = (uint16_t)yn->site_n++;
    ys = &yn->site[*slot];
    if (unlikely(ys->pre) && *slot != 0 && (++ys->tick & 63))
        young = 0;
    r = js_new_plain_object_ex(ctx, js_dup_shape(sh), *slot != 0 ? ys->pad : 0, young);
    if (likely(JS_VALUE_GET_TAG(r) == JS_TAG_OBJECT) && Y_YOUNG(JS_VALUE_GET_OBJ(r)) && *slot != 0) {
        JSObject *p = JS_VALUE_GET_OBJ(r);

        yn->site[Y_SITE_OF(p) & (Y_SITE_MAX - 1)].made--;
        ys->made++;
        Y_SITE_SET(p, *slot);
    }
    return jit_out(ctx, r);
}


static inline void jit_undef(JSValue *v, uint32_t n)
{
    while (n != 0)
        v[--n] = JS_UNDEFINED;
}

/* An object of a known shape from the values of its fields. */
/* `cap`: the fields to make room for in the object itself */
static_assert(sizeof(JSProperty) == sizeof(JSValue), "the fields of an object are copied as an array of values");
/* A new object that only registers name waits in the table of those with a count of zero. Most are put into the next new object at once: the last one in the table
   leaves it again then, and the reconcile does not come to it. */
static inline JSValue jit_out_new(JSContext *ctx, JSObject *p)
{
    JSRuntime *rt = ctx->rt;

    if (unlikely(!js_drc_zarray || rt->zpark_len >= rt->zpark_cap || rt->drc_in_reconcile))
        return jit_out(ctx, JS_MKPTR(JS_TAG_OBJECT, p));
    JS_RC16(p) = 0;
    JS_SET_GC_IN_ZCT(p, 1);
    rt->zpark[rt->zpark_len++] = GC_HDR(p);
    rt->zct_nobj++;
    return JS_MKPTR(JS_TAG_OBJECT, p);
}
static inline void jit_unpark_last(JSRuntime *rt, void *p)
{
    if (rt->zpark_len != 0 && rt->zpark[rt->zpark_len - 1] == p && JS_RC(p) == 1) {
        JS_SET_GC_IN_ZCT(p, 0);
        rt->zpark_len--;
        rt->zct_nobj--;
    }
}
static inline void jit_fill_new(JSRuntime *rt, JSValue *restrict dst, const JSValue *restrict w, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        JSValue v = dst[i] = js_dup(w[i]);

        if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT)
            jit_unpark_last(rt, JS_VALUE_GET_PTR(v));
    }
}
#if QJS_FIELD4
/* One of the values is an object above 4 GB: the new object is let go without them. */
static no_inline JSValue jit_fill_failed(JSContext *ctx, JSObject *p, const JSValue *w, uint32_t k, uint32_t m, bool counts)
{
    uint32_t i;

    for (i = 0; i < k; i++)
        if (counts)
            JS_FreeValue(ctx, w[i]);
    for (i = 0; i < m; i++)
        js_words(p)[i] = js_word_of(JS_UNDEFINED);
    JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, p));
    return JS_ThrowOutOfMemory(ctx);
}
#endif
/* The fields of a new object that has words for them; what follows the `k` values at `w`, some of which may be words already, is undefined. Compiled code has looked at the values, except at
   the address of an object that it made itself: false when one is above 4 GB. */
static inline __attribute__((always_inline)) bool jit_fill_narrow(JSRuntime *rt, JSObject *p, const JSValue *w, uint32_t k, uint32_t m, const bool counts)
{
    uint64_t all = 0;
#if QJS_FIELD4
    uint32_t *to = js_words(p), none = js_word_of(JS_UNDEFINED), i;

    JS_FEW_TIMES
    for (i = 0; i < k; i++) {
        const JSValue v = w[i];
        const uint32_t word = js_word_for(v);           /* a word stays what it is */

        all |= v;
        to[i] = word;
        if (!counts || (word & 1))
            continue;
        if (likely((word & 7) == 0)) {                  /* what it is decides once, and an object is the usual one */
            void *c = (void *)(uintptr_t)word;

            (void)js_dup(JS_MKPTR(JS_TAG_OBJECT, c));
            jit_unpark_last(rt, c);
        } else if (word >= 64) {
            (void)js_dup(js_word_ref(word));
        }
    }
    JS_FEW_TIMES
    for (; i < m; i++)
        to[i] = none;
#endif
    return likely((all & 0xffff00000000ull) == 0);
}
static JSValue JJ_CC jh_new_filled(JSContext *ctx, JSShape *sh, uint64_t cap, JSValue *w, uint64_t n)
{
    JSRuntime *rt = ctx->rt;
    JSValue r;
    JSObject *p;
    uint32_t m = (uint32_t)sh->prop_count, k = n < m ? (uint32_t)n : m, room = JS_SHAPE_OUTGROWN(sh) ? 0 : (uint32_t)sh->prop_size;
    JSJitVals h = { rt->jit->vals, w, (uint32_t)n };

    if (cap < JS_WANT(sh))
        cap = JS_WANT(sh);
    /* What this place makes lives long, and there is a free block: nothing can go wrong and nothing is collected. */
    if (cap > room && room != 0)
        room = cap > JS_OBJ_LEARNED_INLINE_MAX ? JS_OBJ_LEARNED_INLINE_MAX : (uint32_t)cap;
    if (room != 0 && sh->y_site != 0 && JS_RELAXED_LOAD(y_interp_on) && y_mine(ctx)) {
        YNursery *yn = rt->nursery;
        YSite *ys = &yn->site[sh->y_site];

        room = y_plain_cap(JS_CAP_OF(sh, room));
        if (ys->pre && (ys->tick + 1) & 63 && (p = js_plain_block_ready(rt, room)) != NULL) {
            ys->tick++;
            js_plain_init(p, sh, room);
            JS_REF_COUNT(sh)++;
            gc_note(rt, p);
            if (JS_NARROW(sh)) {
#if QJS_FIELD4
                if (unlikely(!jit_fill_narrow(rt, p, w, k, m, true))) {
                    jit_of_words(w, n);
                    return jit_fill_failed(ctx, p, w, k, m, true);
                }
#endif
            } else {
                jit_fill_new(rt, &JS_PROPS(p)[0].u.value, w, k);
                jit_undef(&JS_PROPS(p)[k].u.value, m - k);
            }
            return jit_out_new(ctx, p);
        }
    }
    jit_of_words(w, n);                 /* a collection may look at them */
    ctx->rt->jit->vals = &h;
    r = js_new_plain_object_ex(ctx, js_dup_shape(sh), (int)cap, 1);
    ctx->rt->jit->vals = h.prev;
    if (unlikely(JS_IsException(r)))
        return r;
    p = JS_VALUE_GET_OBJ(r);
    assert(cap == 0 || JS_SHAPE_OUTGROWN(sh) || JS_ROOM(p) >= cap);     /* compiled code counts on it (is_fresh) */
    if (JS_NARROW(sh)) {
#if QJS_FIELD4
        const bool counts = !Y_YOUNG(p);

        if (unlikely(!(counts ? jit_fill_narrow(rt, p, w, k, m, true) : jit_fill_narrow(rt, p, w, k, m, false))))
            return jit_fill_failed(ctx, p, w, k, m, counts);
#endif
    } else if (Y_YOUNG(p)) {
        memcpy(JS_PROPS(p), w, k * sizeof(JSValue));
        jit_undef(&JS_PROPS(p)[k].u.value, m - k);
    } else {
        js_dup_values(&JS_PROPS(p)[0].u.value, w, k);
        jit_undef(&JS_PROPS(p)[k].u.value, m - k);
    }
    return jit_out(ctx, jit_low(ctx, r));
}

/* An array of the values at `w`, with room for `more`. */
static JSValue JJ_CC jh_array_from(JSContext *ctx, uint64_t u0, uint64_t more, JSValue *w, uint64_t n)
{
    JSValue r = JS_UNINITIALIZED;
    JSJitVals h = { ctx->rt->jit->vals, w, (uint32_t)n };

    (void)u0;
    (void)more;
    ctx->rt->jit->vals = &h;
    if (more != 0 && n + more <= JS_YARR_LONG && JS_RELAXED_LOAD(y_interp_on) && y_mine(ctx))
        r = js_new_young_array_room(ctx, w, (int)n, (int)(n + more));
    if (JS_IsUninitialized(r))
        r = regvm_array_from_regs(ctx, w, (int)n);
    ctx->rt->jit->vals = h.prev;
    return jit_out(ctx, jit_low(ctx, r));
}

static JSValue JJ_CC jh_template(JSContext *ctx, JSFunctionBytecode *b, uint64_t index)
{
    JSValue r;

    if (unlikely(qjs_aot_object_template_b(ctx, b, (int)index, &r) < 0))
        return JS_EXCEPTION;
    return jit_out(ctx, r);
}

static JSValue JJ_CC jh_object_fill(JSContext *ctx, JSValue o, uint64_t raw, JSValue *w, uint64_t n)
{
    JSFunctionBytecode *b = (JSFunctionBytecode *)(uintptr_t)(raw & 0xffffffffffff);
    int r;
    JIT_ENTER_W(ctx, w, n, 1, o);

    r = qjs_aot_object_fill_b(ctx, b, o, w, (int)n, (int)(raw >> 48));
    JIT_LEAVE(ctx);
    return unlikely(r < 0) ? JS_EXCEPTION : JS_UNDEFINED;
}

/* A constant that is an atom: its string. */
static JSValue JJ_CC jh_atom_const(JSContext *ctx, uint64_t atom, JSFunctionBytecode *b)
{
    (void)b;
    if (likely(!__JS_AtomIsTaggedInt((JSAtom)atom))) {
        JSAtomStruct *ap = ctx->rt->atom_array[(JSAtom)atom];

        if (likely(ap->atom_type == JS_ATOM_TYPE_STRING))
            return JS_MKPTR(JS_TAG_STRING, ap);
    }
    return jit_out(ctx, JS_AtomToValue(ctx, (JSAtom)atom));
}

static JSValue JJ_CC jh_const_array(JSContext *ctx, JSValue v) { return jit_out(ctx, regvm_array_from_const(ctx, v)); }

static JSValue JJ_CC jh_regexp(JSContext *ctx, JSValue pattern, JSValue bc)
{
    return jit_out(ctx, jit_low(ctx, js_regexp_constructor_internal(ctx, JS_UNDEFINED, js_dup(pattern), js_dup(bc))));
}

/* ---- arrays and strings ---- */

static JSValue JJ_CC jh_push(JSContext *ctx, JSValue arr, JSValue v)
{
    JSValueConst a = v;
    JSValue r;

    if (likely(js_lean_call(ctx, NULL, JS_LEAN_PUSH, arr, 1, &a, &r)))
        return r;
    {
        JIT_ENTER(ctx, 2, arr, v);

        r = js_array_push(ctx, arr, 1, &a, 0);
        JIT_LEAVE(ctx);
    }
    return jit_out(ctx, r);
}

static JSValue JJ_CC jh_pop(JSContext *ctx, JSValue arr)
{
    JSValue r;

    if (!js_lean_call(ctx, NULL, JS_LEAN_POP, arr, 0, NULL, &r)) {
        JIT_ENTER(ctx, 1, arr);

        r = js_array_pop(ctx, arr, 0, NULL, 0);
        JIT_LEAVE(ctx);
    }
    return jit_out(ctx, r);
}

static JSValue JJ_CC jh_char_at(JSContext *ctx, JSValue s, JSValue i)
{
    return jit_out(ctx, js_new_string_char(ctx, (uint16_t)string_get(JS_VALUE_GET_STRING(s), JS_VALUE_GET_INT(i))));
}

/* Compiled code looks in rt->onechar itself (emit_char). */
static JSValue JJ_CC jh_from_char(JSContext *ctx, JSValue c) { return jit_out(ctx, js_new_string_char(ctx, (uint16_t)JS_VALUE_GET_INT(c))); }

/* The array a copying method of `arr` fills when nobody can tell it from the one the method would make itself; else null. `kind`: its storage. */
static JSValue jit_array_to_fill(JSContext *ctx, JSValue arr, int kind)
{
    JSObject *p;
    JSValue r;
    uint32_t i, n;

    if (JS_VALUE_GET_TAG(arr) != JS_TAG_OBJECT || !js_array_species_is_default(ctx, arr))
        return JS_NULL;
    p = JS_VALUE_GET_OBJ(arr);
    n = p->u.array.count;
    if (!JO_W(p)->fast_array || JS_HOLEY(p) || JS_VALUE_GET_TAG(JS_PROPS(p)[0].u.value) != JS_TAG_INT ||
        (uint32_t)JS_VALUE_GET_INT(JS_PROPS(p)[0].u.value) != n || n > 1u << 20)
        return JS_NULL;
#if QJS_PACKED_ARRAYS
    if (kind != JS_ARR_KIND_GENERIC) {
        JSObject *q;

        r = JS_NewArray(ctx);
        if (JS_IsException(r))
            return r;
        q = JS_VALUE_GET_OBJ(r);
        (void)JS_ARR_VALS(q);           /* one of the nursery leaves it */
        JS_SET_PACKED(q, kind);
        if (n != 0) {
            if (q->u.array.u1.size < n && js_arr_packed_reserve(ctx, q, n) < 0) {
                JS_FreeValue(ctx, r);
                return JS_EXCEPTION;
            }
            memset(q->u.array.u.values_raw, 0, (size_t)n * js_arr_elem_size(q));
            q->u.array.count = n;
            JS_PROPS(q)[0].u.value = js_int32((int32_t)n);
        }
        return jit_out(ctx, r);
    }
#endif
    (void)kind;
    if (n <= 256) {
        JSValue u[256];

        for (i = 0; i < n; i++)
            u[i] = JS_UNDEFINED;
        r = regvm_array_from_regs(ctx, u, (int)n);
    } else {
        JSValue *u = js_malloc(ctx, n * sizeof(JSValue));

        if (u == NULL)
            return JS_EXCEPTION;
        for (i = 0; i < n; i++)
            u[i] = JS_UNDEFINED;
        r = regvm_array_from_regs(ctx, u, (int)n);
        js_free(ctx, u);
    }
    return jit_out(ctx, r);
}

static JSValue JJ_CC jh_arr_pristine(JSContext *ctx, JSValue arr) { return jit_array_to_fill(ctx, arr, JS_ARR_KIND_GENERIC); }
static JSValue JJ_CC jh_arr_ints(JSContext *ctx, JSValue arr) { return jit_array_to_fill(ctx, arr, JS_ARR_KIND_INT32); }
static JSValue JJ_CC jh_arr_doubles(JSContext *ctx, JSValue arr) { return jit_array_to_fill(ctx, arr, JS_ARR_KIND_FLOAT64); }
static JSValue JJ_CC jh_arr_like(JSContext *ctx, JSValue arr)
{
    return jit_array_to_fill(ctx, arr, JS_VALUE_GET_TAG(arr) == JS_TAG_OBJECT ? JS_ARR_KIND_OF(JS_VALUE_GET_OBJ(arr)) : JS_ARR_KIND_GENERIC);
}

/* ---- instructions the interpreter runs on the shared frame ---- */

/* A new function gets the name of what it is assigned to. 0: it has one, or something about it is unusual. */
static int jit_name_fn(JSContext *ctx, JSValue v, JSAtom name)
{
    JSObject *p;
    JSPlace pr;
    JSShapeProperty *prs;
    JSValue s;

    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT || name == JS_ATOM_NULL || JS_CLASS(JS_VALUE_GET_OBJ(v)) != JS_CLASS_BYTECODE_FUNCTION)
        return 0;
    p = JS_VALUE_GET_OBJ(v);
    prs = find_own_property(&pr, p, JS_ATOM_name);
    if (prs == NULL || (prs->flags & (JS_PROP_TMASK | JS_PROP_C_W_E)) != (JS_PROP_NORMAL | JS_PROP_CONFIGURABLE) ||
        JS_VALUE_GET_TAG(js_place_get(pr)) != JS_TAG_STRING || JS_VALUE_GET_STRING(js_place_get(pr))->len != 0)
        return 0;
    s = JS_AtomToString(ctx, name);
    if (JS_VALUE_GET_TAG(s) != JS_TAG_STRING) {
        JS_FreeValue(ctx, s);
        return 0;
    }
    qjs_aot_own_slot_store(ctx, p, pr, s);
    JS_FreeValue(ctx, s);
    return 1;
}

/* The instruction that is about to run may write to any register of the frame, which can be that of a generator. */
static inline void jit_co_wrote(JSContext *ctx, JSRegRun *f)
{
    JSJitAct *a = ctx->rt->jit_act;

    if (a->gen == 3 && a->f == f)
        ((JSJitCo *)f)->held = ((uint64_t)1 << regvm_frame_regs(f->b)) - 1;
}

/* The function `c` captures no variable of the function that makes it, only those that one captured itself. */
static bool jit_no_own(const JSFunctionBytecode *c)
{
    int i;

    for (i = 0; i < c->closure_var_count; i++)
        if (c->closure_var[i].closure_type == JS_CLOSURE_LOCAL || c->closure_var[i].closure_type == JS_CLOSURE_ARG)
            return false;
    return true;
}

static JSValue JJ_CC jh_step(JSContext *ctx, JSRegRun *f, uint64_t pc)
{
    const uint8_t *ip = f->b->regvm_code + pc;

    jit_co_wrote(ctx, f);
    if (*ip == ROP_make_closure) {
        JSFunctionBytecode *c = JS_VALUE_GET_PTR(f->b->cpool[regvm_ld_u32(ip + 3)]);
        JSObject *p = jit_quick_closure(ctx, f->func, c, NULL, 0);

        if (likely(p != NULL)) {
            f->fr[regvm_ld_u16(ip + 1) / (int)sizeof(JSValue)] = JS_MKPTR(JS_TAG_OBJECT, p);
            return JS_UNDEFINED;
        }
        if (c->y_site != 0 && ctx->rt->nursery != NULL && ctx->rt->nursery->site[c->y_site].pre && c->func_kind == JS_FUNC_NORMAL && jit_no_own(c)) {
            JSValue v = jit_make_closure(ctx, JIT_OBJVAL(f->func), c, NULL);

            if (JS_IsException(v))
                return v;
            f->fr[regvm_ld_u16(ip + 1) / (int)sizeof(JSValue)] = v;
            REG_ADOPT(ctx->rt, v);
            return JS_UNDEFINED;
        }
        p = js_young_closure(ctx, c, f->var_refs, f->sf);
        if (likely(p != NULL)) {
            const JSValue v = JS_MKPTR(JS_TAG_OBJECT, p);

            f->fr[regvm_ld_u16(ip + 1) / (int)sizeof(JSValue)] = v;
            REG_ADOPT(ctx->rt, v);
            return JS_UNDEFINED;
        }
    }
    if (*ip == ROP_catch_enter && f->nctl < f->b->regvm_ctl_count) {
        JSRegCtl *c = &f->ctl[f->nctl++];

        c->kind = REG_CTL_CATCH;
        c->reg = (int)regvm_ld_u16(ip + 1) / (int)sizeof(JSValue);
        c->pc = (uint32_t)(pc + 7 + (int32_t)regvm_ld_u32(ip + 3));
        return JS_UNDEFINED;
    }
    if (*ip == ROP_sentinel_drop && f->nctl > 0 && f->ctl[f->nctl - 1].kind != REG_CTL_ITER) {
        f->nctl--;
        return JS_UNDEFINED;
    }
    if (*ip == ROP_set_name && jit_name_fn(ctx, f->fr[regvm_ld_u16(ip + 1) / (int)sizeof(JSValue)], regvm_ld_u32(ip + 3)))
        return JS_UNDEFINED;
    return unlikely(qjs_aot_step(f->b->regvm_code + pc, f->fr, f, ctx) == NULL) ? JS_EXCEPTION : JS_UNDEFINED;
}

/* The next value of the loop whose iterator is in registers w, w+1; JS_UNINITIALIZED at its end. */
/* A for-of step over a generator that stands at a `yield` and goes on in compiled code. `next` is its iterator's method. 0: not such a one, and
   nothing was done; 1: *pv is the next value; 2: it has ended; -1: an exception. */
static inline __attribute__((always_inline)) int jit_gen_next(JSContext *ctx, JSValue it, JSValue next, JSValue *pv, int want)
{
    JSGeneratorData *s;
    JSObject *p;
    JSValue v, d;
    int k;

    if (JS_VALUE_GET_TAG(next) != JS_TAG_OBJECT || JS_VALUE_GET_TAG(it) != JS_TAG_OBJECT)
        return 0;
    p = JS_VALUE_GET_OBJ(next);
    if (JS_CLASS(p) != JS_CLASS_C_FUNCTION || p->u.cfunc.cproto != JS_CFUNC_iterator_next || p->u.cfunc.c_function.iterator_next != js_generator_next ||
        p->u.cfunc.magic != GEN_MAGIC_NEXT || JS_CLASS(JS_VALUE_GET_OBJ(it)) != JS_CLASS_GENERATOR)
        return 0;
    s = JS_VALUE_GET_OBJ(it)->u.generator_data;
    if (s == NULL || (s->state != JS_GENERATOR_STATE_SUSPENDED_YIELD && s->state != JS_GENERATOR_STATE_SUSPENDED_START))
        return 0;
    k = js_jit_gen_step(ctx, s, JS_UNDEFINED, pv);
    if (likely(k <= 1))
        return k;
    if (JS_IsException(*pv))
        return -1;
    if (k == 2)
        return 2;
    /* it stands at a `yield*` now, and what came is a result object */
    v = js_dup(*pv);
    d = JS_GetProperty(ctx, v, JS_ATOM_done);
    k = JS_IsException(d) ? -1 : JS_ToBoolFree(ctx, d) ? 2 : 1;
    if (k == 1 && !want) {
        *pv = JS_UNDEFINED;
    } else if (k == 1) {
        *pv = JS_GetProperty(ctx, v, JS_ATOM_value);
        if (JS_IsException(*pv))
            k = -1;
        else
            REG_ADOPT(ctx->rt, *pv);
    }
    JS_FreeValue(ctx, v);
    return k;
}

/* Whether a generator function can hand on the results of another iterator, which are objects of their own. */
static int jit_gen_stars(JSRuntime *rt, JSFunctionBytecode *b)
{
    JSJitFn *jf = b->jit;
    JIns ins;
    uint32_t pc;

    if (likely(jf != NULL && jf->stars != 0))
        return jf->stars == 2;
    jf = jit_fn(rt, b);
    if (jf == NULL || b->regvm_code == NULL || b->is_lazy)
        return 1;
    if (jf->stars == 0) {
        jf->stars = 1;
        for (pc = 0; pc < (uint32_t)b->regvm_len; pc = ins.next)
            if (jj_decode(&rt->jit->lay, b->regvm_code, (uint32_t)b->regvm_len, pc, &ins) < 0 || ins.op == ROP_yield_star) {
                jf->stars = 2;
                break;
            }
    }
    return jf->stars == 2;
}

/* The same for the iterators of Map (`set` 0) and Set (1). */
static JSValue JJ_CC jh_mapit_next(JSContext *ctx, JSValue it, uint64_t set)
{
    JSJit *J = ctx->rt->jit;
    JSValue v;
    int done;

    J->step_out[0] = JS_UNINITIALIZED;
    if (JS_VALUE_GET_TAG(it) != JS_TAG_OBJECT || JS_CLASS(JS_VALUE_GET_OBJ(it)) != JS_CLASS_MAP_ITERATOR + (int)set)
        return JS_UNDEFINED;
    v = js_map_iterator_next(ctx, it, 0, NULL, &done, (int)set);
    J->step_out[0] = js_bool(done);
    return jit_out(ctx, v);
}

/* The iterator `it` of a for-of has come to its end; one that the program never saw is kept for the next loop. */
static inline void jit_mapit_keep(JSRuntime *rt, JSObject *it)
{
    JSValue *spare = &rt->jit->mapit_spare[JS_CLASS(it) - JS_CLASS_MAP_ITERATOR];

    if (it->u.map_iterator_data->unseen && JS_VALUE_GET_TAG(*spare) == JS_TAG_UNDEFINED)
        *spare = js_dup(JS_MKPTR(JS_TAG_OBJECT, it));
}

/* A kept iterator nobody else refers to, or undefined. */
static JSValue js_jit_map_iterator(JSContext *ctx, int set)
{
    JSValue r, *spare;

    if (ctx->rt->jit == NULL)
        return JS_UNDEFINED;
    spare = &ctx->rt->jit->mapit_spare[set];
    r = *spare;
    if (JS_VALUE_GET_TAG(r) != JS_TAG_OBJECT || JS_RC(JS_VALUE_GET_OBJ(r)) != 1 || JS_GC_ENROLLED(JS_VALUE_GET_OBJ(r)) ||
        JS_SHAPE(JS_VALUE_GET_OBJ(r))->proto != JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_MAP_ITERATOR + set]) || JS_SHAPE(JS_VALUE_GET_OBJ(r))->prop_count != 0)
        return JS_UNDEFINED;
    *spare = JS_UNDEFINED;
    return r;
}

/* The next element of an iterator over an array or a typed array, when nothing of the program's has to run for it: 1 with its index and, for an
   iterator that gives values, the value, which is borrowed. 0: that was the end. -1: the engine's `next` has to be asked, and nothing was done. */
static int jit_array_step(JSContext *ctx, JSObject *t, uint32_t *pi, JSValue *pv)
{
    JSArrayIteratorData *d = &t->u.array_iterator_data;
    uint32_t i = d->idx, n;
    JSObject *p;

    if (JS_VALUE_GET_TAG(d->obj) != JS_TAG_OBJECT)
        return JS_IsUndefined(d->obj) ? 0 : -1;
    p = JS_VALUE_GET_OBJ(d->obj);
    if (JS_CLASS(p) == JS_CLASS_ARRAY) {
        n = js_array_held(p);
        if (likely(i < n)) {
            if (!JS_ARR_GENERIC(p))
                return -1;
            *pv = JS_ARR_VALS_RD(p)[i];
            if (JO_W(p)->fast_array && unlikely(JS_HOLEY(p)) && js_array_slot_is_hole(*pv)) {
                if (!js_array_lacks(ctx, p, i))
                    return -1;
                *pv = JS_UNDEFINED;
            }
        } else if (JS_VALUE_GET_TAG(JS_PROPS(p)[0].u.value) == JS_TAG_INT && i >= (uint32_t)JS_VALUE_GET_INT(JS_PROPS(p)[0].u.value)) {
            goto end;
        } else {
            return -1;
        }
    } else if (d->kind == JS_ITERATOR_KIND_VALUE && is_typed_array(JS_CLASS(p))) {
        if (!regvm_get_elem_typed(p, i, pv))
            return -1;
    } else {
        return -1;
    }
    *pi = i;
    d->idx = i + 1;
    return 1;
end:
    d->obj = JS_UNDEFINED;
    JS_FreeValue(ctx, JIT_OBJVAL(p));
    return 0;
}

/* The next key and value of a for-of over a Map's or Set's pairs, whose array is not made. The value is the second result, and the third says
   that something was done. The key is uninitialized at the end. Nothing of the program runs. */
static JSValue JJ_CC jh_map_pair(JSContext *ctx, JSValue it, JSValue next)
{
    JSJit *J = ctx->rt->jit;
    JSObject *t, *f;
    JSMapRecord *mr;

    J->step_out[1] = JS_UNINITIALIZED;
    if (JS_VALUE_GET_TAG(it) != JS_TAG_OBJECT || JS_VALUE_GET_TAG(next) != JS_TAG_OBJECT)
        return JS_UNDEFINED;
    t = JS_VALUE_GET_OBJ(it);
    f = JS_VALUE_GET_OBJ(next);
    if (jit_array_steps(t, f) == 2) {
        uint32_t i;
        JSValue v;
        int r = jit_array_step(ctx, t, &i, &v);

        if (unlikely(r < 0))
            return JS_UNDEFINED;
        J->step_out[1] = JS_TRUE;
        if (r == 0)
            return JS_UNINITIALIZED;
        J->step_out[0] = v;
        return js_uint32(i);
    }
    if (!jit_map_pairs(t, f))
        return JS_UNDEFINED;
    mr = js_map_iterator_move(ctx, t->u.map_iterator_data, f->u.cfunc.magic);
    J->step_out[1] = JS_TRUE;
    if (mr == NULL) {
        jit_mapit_keep(ctx->rt, t);
        return JS_UNINITIALIZED;
    }
    J->step_out[0] = f->u.cfunc.magic ? mr->key : mr->value;
    return mr->key;
}

/* `next` of a generator. The result is the value; whether that was the end is the second result. That one is uninitialized when nothing was done,
   for what comes could be more than a value. */
static JSValue JJ_CC jh_gen_next(JSContext *ctx, JSValue it, JSValue sent)
{
    JSJit *J = ctx->rt->jit;
    JSGeneratorData *s;
    JSValue v;
    int k, done;

    J->step_out[0] = JS_UNINITIALIZED;
    if (JS_VALUE_GET_TAG(it) != JS_TAG_OBJECT || JS_CLASS(JS_VALUE_GET_OBJ(it)) != JS_CLASS_GENERATOR ||
        (s = JS_VALUE_GET_OBJ(it)->u.generator_data) == NULL)
        return JS_UNDEFINED;
    if (likely(s->state == JS_GENERATOR_STATE_SUSPENDED_YIELD || s->state == JS_GENERATOR_STATE_SUSPENDED_START)) {
        JSValue fn = s->func_state.frame.cur_func;

        if (JS_VALUE_GET_TAG(fn) != JS_TAG_OBJECT || jit_gen_stars(ctx->rt, JS_VALUE_GET_OBJ(fn)->u.func.function_bytecode))
            return JS_UNDEFINED;
        if ((k = js_jit_gen_step(ctx, s, sent, &v)) != 0) {
            J->step_out[0] = js_bool(k - 1);
            return v;
        }
    } else if (s->state == JS_GENERATOR_STATE_SUSPENDED_YIELD_STAR) {
        return JS_UNDEFINED;
    }
    v = js_generator_next(ctx, it, 1, vc(&sent), &done, GEN_MAGIC_NEXT);
    J->step_out[0] = js_bool(done);
    REG_ADOPT(ctx->rt, v);
    return v;
}

static JSValue JJ_CC jh_iter_next(JSContext *ctx, JSRegRun *f, uint64_t w)
{
    JSValue *r = &f->fr[w], v;
    int k;

    jit_co_wrote(ctx, f);
    k = jit_gen_next(ctx, r[0], r[1], &v, 1);

    if (likely(k == 1)) {
        r[2] = JS_UNDEFINED;
        r[3] = JS_FALSE;
        return v;
    }
    if (unlikely(k < 0)) {
        r[0] = JS_UNDEFINED;
        goto threw;
    }
    if (k == 2) {
        r[0] = r[2] = JS_UNDEFINED;
        r[3] = JS_TRUE;
        regvm_ctl_iter_forget(ctx, f->ctl, f->nctl);
        return JS_UNINITIALIZED;
    }
    if (unlikely(regvm_for_of_next(ctx, &r[2], -2, f->ctl, f->nctl))) {
    threw:
        /* an iterator whose own step throws is not closed, so the frame may not know it any more */
        regvm_ctl_iter_forget(ctx, f->ctl, f->nctl);
        return JS_EXCEPTION;
    }
    if (JS_VALUE_GET_TAG(r[3]) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(r[3])) {
        r[0] = JS_UNDEFINED;
        r[2] = JS_UNDEFINED;
        regvm_ctl_iter_forget(ctx, f->ctl, f->nctl);
        return JS_UNINITIALIZED;
    }
    v = r[2];
    r[2] = JS_UNDEFINED;
    return v;                   /* the engine's step gave its count up already */
}

/* ---- functions without a frame ---- */

/* A home for a variable that a closure captures. Compiled code handles it like a value. */
static JSValue JJ_CC jh_new_cell(JSContext *ctx, JSValue v)
{
    JSVarRef *c;
    JIT_ENTER(ctx, 1, v);

    c = jit_cell_new(ctx, v);
    JIT_LEAVE(ctx);
    return c != NULL ? JS_MKPTR(JS_TAG_OBJECT, c) : JS_EXCEPTION;
}

static __attribute__((noinline)) JSValue jit_closure_slow(JSContext *ctx, JSValue maker, JSFunctionBytecode *c, JSValue *w, uint64_t n)
{
    JSValue r;
    JIT_ENTER_W(ctx, w, n, 1, maker);

    r = jit_make_closure(ctx, maker, c, w);
    JIT_LEAVE(ctx);
    return jit_out(ctx, jit_low(ctx, r));
}

static JSValue JJ_CC jh_closure(JSContext *ctx, JSValue maker, JSFunctionBytecode *c, JSValue *w, uint64_t n)
{
    JSObject *p = jit_quick_closure(ctx, JS_VALUE_GET_OBJ(maker), c, w, (uint32_t)n);

    return likely(p != NULL) ? jit_low(ctx, JIT_OBJVAL(p)) : jit_closure_slow(ctx, maker, c, w, n);
}

/* The loop of the iterator `ev` is over and nothing asks it again: it is kept for the next one. What it holds goes when that begins, or with the next
   reconcile. */
static inline void jit_forin_keep(JSRuntime *rt, JSValue ev)
{
    JSJit *J = rt->jit;
    int i;

    for (i = 0; i < JIT_FORIN_SPARES; i++)
        if (JS_VALUE_GET_TAG(J->forin_spare[i]) == JS_TAG_UNDEFINED) {
            J->forin_spare[i] = js_dup(ev);
            return;
        }
}

static void jit_forin_let_go(JSRuntime *rt, JSForInIterator *it)
{
    JSValue v = it->obj;

    if (it->pin_shape != NULL)
        js_free_shape(rt, it->pin_shape);
    it->pin_shape = NULL;
    it->obj = JS_UNDEFINED;
    JS_FreeValueRT(rt, v);
}

/* What the kept iterators still hold is given back. */
static void js_jit_forin_rest(JSRuntime *rt)
{
    int i;

    for (i = 0; rt->jit != NULL && i < JIT_FORIN_SPARES; i++)
        if (JS_VALUE_GET_TAG(rt->jit->forin_spare[i]) == JS_TAG_OBJECT)
            jit_forin_let_go(rt, JS_VALUE_GET_OBJ(rt->jit->forin_spare[i])->u.for_in_iterator);
    /* an iterator's prototype would keep its realm */
    for (i = 0; rt->jit != NULL && i < 2; i++) {
        JSValue v = rt->jit->mapit_spare[i];

        rt->jit->mapit_spare[i] = JS_UNDEFINED;
        JS_FreeValueRT(rt, v);
    }
}

/* The next name of a for-in over an object that still has the shape the walk began with, as the instruction itself does it. 0: not such a case. */
static int jit_for_in_next(JSContext *ctx, JSValue ev, JSValue *name, JSValue *done)
{
    JSRuntime *rt = ctx->rt;
    JSForInIterator *it;
    JSShapeProperty *prs;
    JSShape *pin;
    uint32_t i, n;
    JSAtom a;

    if (JS_VALUE_GET_TAG(ev) != JS_TAG_OBJECT || JS_CLASS(JS_VALUE_GET_OBJ(ev)) != JS_CLASS_FOR_IN_ITERATOR)
        return 0;
    it = JS_VALUE_GET_OBJ(ev)->u.for_in_iterator;
    pin = it->pin_shape;
    if (it->is_array && JS_VALUE_GET_TAG(it->obj) == JS_TAG_OBJECT) {
        /* the elements of an array: the present ones need no look-up */
        JSObject *p = JS_VALUE_GET_OBJ(it->obj);
        JSValue v;

        i = it->idx;
        if (i >= it->array_length) {
            jit_forin_keep(rt, ev);
            *name = JS_UNDEFINED;
            *done = JS_TRUE;
            return 1;
        }
        if (JS_CLASS(p) != JS_CLASS_ARRAY || !JO_W(p)->fast_array || i >= p->u.array.count || !JS_ARR_GENERIC(p) || js_array_slot_is_hole(JS_ARR_VALS_RD(p)[i]))
            return 0;
        v = js_index_to_string(ctx, i);
        if (JS_IsException(v)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            return 0;
        }
        it->idx = i + 1;
        *name = jit_out(ctx, v);
        *done = JS_FALSE;
        return 1;
    }
    if (pin == NULL || JS_SHAPE(JS_VALUE_GET_OBJ(it->obj)) != pin)
        return 0;
    prs = get_shape_prop(pin);
    n = (uint32_t)pin->prop_count;
    for (i = it->idx; i < n && (prs[i].atom == JS_ATOM_NULL || !(prs[i].flags & JS_PROP_ENUMERABLE)); i++)
        ;
    if (i >= n) {
        if (it->idx < i)
            it->idx = i;
        jit_forin_keep(rt, ev);
        *name = JS_UNDEFINED;
        *done = JS_TRUE;
        return 1;
    }
    a = prs[i].atom;
    if (__JS_AtomIsTaggedInt(a) || rt->atom_array[a]->atom_type != JS_ATOM_TYPE_STRING)
        return 0;
    it->idx = i + 1;
    if (rt->forin_shape != pin) {
        if (rt->forin_shape)
            js_free_shape(rt, rt->forin_shape);
        rt->forin_shape = js_dup_shape(pin);
    }
    rt->forin_atom = a;
    rt->forin_idx = i;
    rt->forin_key = (prs[i].flags & JS_PROP_TMASK) == 0 ? rt->atom_array[a] : NULL;
    *name = JS_MKPTR(JS_TAG_STRING, rt->atom_array[a]);
    *done = JS_FALSE;
    return 1;
}

static JSValue JJ_CC jh_loose(JSContext *ctx, JSFunctionBytecode *b, uint64_t pc, JSValue *w, uint64_t n);

/* The iterator of an earlier loop again, for an object whose names are those of its shape: what build_for_in_iterator finds out has been found
   out before, for the shape and for each prototype. */
static bool jit_for_in_again(JSContext *ctx, JSValue o, JSValue s)
{
    JSRuntime *rt = ctx->rt;
    JSObject *p, *t;
    JSForInIterator *it;
    JSShape *sh;
    JSValue old;
    int slot;

    if (JS_VALUE_GET_TAG(s) != JS_TAG_OBJECT || JS_VALUE_GET_TAG(o) != JS_TAG_OBJECT || JS_RC(JS_VALUE_GET_OBJ(s)) != 1 ||
        JS_GC_ENROLLED(JS_VALUE_GET_OBJ(s)))       /* the count is in the table of a search */
        return false;
    p = JS_VALUE_GET_OBJ(o);
    sh = JS_SHAPE(p);
    it = JS_VALUE_GET_OBJ(s)->u.for_in_iterator;
    if (JS_CLASS(p) == JS_CLASS_ARRAY) {
        /* with nothing but its length beside the elements, and no names in its prototypes */
        if (!JO_W(p)->fast_array || sh->prop_count != 1)
            return false;
        for (t = sh->proto; t != NULL; t = JS_SHAPE(t)->proto)
            if (JS_CLASS(t) == JS_CLASS_PROXY || js_proto_has_enum_string_prop(ctx, t) != 0)
                return false;
        jit_forin_let_go(rt, it);
        it->obj = js_dup(o);
        it->idx = 0;
        it->is_array = true;
        it->array_length = p->u.array.count;
        return true;
    }
    slot = (int)JS_PIN_MEMO_SLOT(sh);
    if (JS_CLASS(p) != JS_CLASS_OBJECT || JO_W(p)->fast_array || JO_W(p)->is_exotic || !sh->is_hashed || rt->pin_memo_shape[slot] != sh || !rt->pin_memo_ok[slot])
        return false;
    for (t = sh->proto; t != NULL; t = JS_SHAPE(t)->proto)
        if (JO_W(t)->is_exotic || !js_shape_no_names(rt, JS_SHAPE(t)))
            return false;
    old = it->obj;
    it->obj = js_dup(o);
    JS_FreeValueRT(rt, old);
    if (it->pin_shape != sh) {
        if (it->pin_shape != NULL)
            js_free_shape(rt, it->pin_shape);
        it->pin_shape = js_dup_shape(sh);
    }
    it->idx = 0;
    it->is_array = false;
    if (rt->forin_shape != sh) {
        /* the first step finds the shape noted, and no name with it */
        if (rt->forin_shape)
            js_free_shape(rt, rt->forin_shape);
        rt->forin_shape = js_dup_shape(sh);
        rt->forin_atom = JS_ATOM_NULL;
        rt->forin_key = NULL;
    }
    return true;
}

/* The variable `atom` of an object that holds what direct evals declared, or JS_UNINITIALIZED. It has no prototype. */
static JSValue JJ_CC jh_eval_name(JSContext *ctx, JSValue o, uint64_t atom)
{
    JSObject *p = JS_VALUE_GET_OBJ(o);
    JSPlace pr;
    JSShapeProperty *prs;

    if (JS_SHAPE(p)->prop_count == 0)
        return JS_UNINITIALIZED;
    prs = find_own_property(&pr, p, (JSAtom)atom);
    if (prs == NULL)
        return JS_UNINITIALIZED;
    if (likely((prs->flags & JS_PROP_TMASK) == JS_PROP_NORMAL && !JS_IsUninitialized(js_place_get(pr))))
        return js_place_get(pr);
    return jit_out(ctx, JS_GetProperty(ctx, o, (JSAtom)atom));
}

static JSValue JJ_CC jh_for_in_start(JSContext *ctx, JSValue o)
{
    JSValue *spare = ctx->rt->jit->forin_spare, r;
    int i;

    for (i = 0; i < JIT_FORIN_SPARES - 1 && JS_VALUE_GET_TAG(spare[i]) == JS_TAG_UNDEFINED; i++)
        ;
    r = spare[i];
    if (likely(jit_for_in_again(ctx, o, r))) {
        spare[i] = JS_UNDEFINED;
        return jit_out(ctx, r);
    }
    {
    JIT_ENTER(ctx, 1, o);

    r = build_for_in_iterator(ctx, js_dup(o));
    JIT_LEAVE(ctx);
    }
    return jit_out(ctx, r);
}

/* The next name; whether there was none is the second result. */
static JSValue JJ_CC jh_for_in_next(JSContext *ctx, JSValue ev, JSFunctionBytecode *b, uint64_t pc)
{
    JSJit *J = ctx->rt->jit;
    JSValue name;

    if (unlikely(!jit_for_in_next(ctx, ev, &name, &J->step_out[0]))) {
        name = jh_loose(ctx, b, pc, &ev, 1);
        if (JS_IsException(name))
            return name;
        name = J->step_out[0];
        J->step_out[0] = J->step_out[1];
    }
    return name;
}

/* The object whose methods `super` names, or the parent class. */
static JSValue JJ_CC jh_get_super(JSContext *ctx, JSValue o)
{
    JSValue r;

    if (likely(JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(o)) != JS_CLASS_PROXY)) {
        JSObject *p = JS_SHAPE(JS_VALUE_GET_OBJ(o))->proto;

        return p != NULL ? JIT_OBJVAL(p) : JS_NULL;
    }
    JIT_ENTER(ctx, 1, o);
    r = JS_GetPrototype(ctx, o);
    JIT_LEAVE(ctx);
    return jit_out(ctx, r);
}

/* A property of `o`, the parent's prototype, read for `this_obj`. */
static JSValue JJ_CC jh_super_get(JSContext *ctx, JSValue o, JSValue k, JSValue this_obj)
{
    JSAtom atom;
    JSValue r;

    if (likely(JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT && JS_VALUE_GET_TAG(k) == JS_TAG_STRING && JS_VALUE_GET_STRING(k)->atom_type == JS_ATOM_TYPE_STRING)) {
        JSObject *p = JS_VALUE_GET_OBJ(o);
        JSLookEntry *e = js_look(ctx->rt, p, js_get_atom_index(ctx->rt, JS_VALUE_GET_STRING(k)));

        if (likely(e != NULL && e->kind == JS_LOOK_DATA))
            return js_place_get(js_look_prop(e, p));
    }
    {
        JIT_ENTER(ctx, 3, o, k, this_obj);

        r = JS_EXCEPTION;
        atom = JS_ValueToAtom(ctx, k);
        if (atom != JS_ATOM_NULL) {
            r = JS_GetPropertyInternal(ctx, o, atom, this_obj, false);
            JS_FreeAtom(ctx, atom);
        }
        JIT_LEAVE(ctx);
    }
    return jit_out(ctx, r);
}

/* A function of its own: Clang 19 on arm64 keeps the address of a frame with alloca() in a register that a handler may change. */
static __attribute__((noinline)) uint8_t *jit_step(uint8_t *ip, JSValue *fr, JSRegRun *f, JSContext *ctx)
{
    ip = qjs_aot_step(ip, fr, f, ctx);
    __asm__ volatile("" : : "r"(ip));       /* no jump instead of a call: it would be the same frame again */
    return ip;
}

/*
 * Run one instruction that only works on registers, with the values of those it reads in `w`. The value of the first register it writes is
 * the result, those of the others go to step_out.
 */
static JSValue JJ_CC jh_loose(JSContext *ctx, JSFunctionBytecode *b, uint64_t pc, JSValue *w, uint64_t n)
{
    JSJit *J = ctx->rt->jit;
    int nr, no, k, nregs;
    uint16_t o[JJ_STEP_REGS];
    JSJitStep *q;
    uint8_t *ip = b->regvm_code + pc;
    JSValue *fr;
    JSRegRun f;
    JSJitVals h;

    if (*ip == ROP_special_object) {                    /* the function's home object: the function is what was passed */
        JSObject *home = JS_VALUE_GET_OBJ(w[0])->u.func.home_object;

        return home != NULL ? JIT_OBJVAL(home) : JS_UNDEFINED;
    }
    if (*ip == ROP_for_in_next && jit_for_in_next(ctx, w[0], &J->step_out[0], &J->step_out[1]))
        return w[0];                /* the iterator is written as well */
    if (*ip == ROP_set_name && jit_name_fn(ctx, w[0], regvm_ld_u32(ip + 3)))
        return w[0];
    q = &J->steps[((uintptr_t)ip * 0x9e3779b1u >> 12) % JIT_STEPS];
    if (unlikely(q->ip != ip || q->gen != J->step_gen)) {
        int ri[JJ_STEP_REGS], oi[JJ_STEP_REGS];

        q->ip = NULL;
        if (!jj_step_regs(&J->lay, b->regvm_code, (uint32_t)b->regvm_len, (uint32_t)pc, ri, &q->nr, oi, &q->no) || (uint64_t)q->nr != n) {
            JS_ThrowInternalError(ctx, "compiled instruction");
            return JS_EXCEPTION;
        }
        for (k = 0; k < q->nr; k++)
            q->r[k] = (uint16_t)ri[k];
        for (k = 0; k < q->no; k++)
            q->o[k] = (uint16_t)oi[k];
        q->nregs = regvm_frame_regs(b) + REGVM_HS;
        q->gen = J->step_gen;
        q->ip = ip;
    }
    memcpy(o, q->o, sizeof(o));         /* the instruction may run others, which may take this entry */
    nr = q->nr;
    no = q->no;
    nregs = q->nregs;
    fr = alloca((size_t)nregs * sizeof(JSValue));
    for (k = 0; k < nregs; k++)
        fr[k] = JS_UNDEFINED;
    for (k = 0; k < nr; k++)
        fr[q->r[k]] = w[k];
    memset(&f, 0, sizeof(f));
    f.b = b;
    f.pic = b->regvm_pic;
    f.fr = fr;
    f.this_obj = f.new_target = f.ret = f.set_v = JS_UNDEFINED;
    f.ctx = b->realm;
    f.caller_ctx = ctx;
    f.jk = regvm_threaded;
    h.prev = J->vals;
    h.v = fr;
    h.n = (uint32_t)nregs;
    J->vals = &h;
    ip = jit_step(ip, fr, &f, b->realm);
    J->vals = h.prev;
    if (unlikely(ip == NULL))
        return JS_EXCEPTION;
    for (k = 1; k < no; k++)
        J->step_out[k - 1] = fr[o[k]];
    return no != 0 ? fr[o[0]] : JS_UNDEFINED;
}

/* What a step of `for await` gave, `o`: its value, or uninitialized when it is the end. */
static JSValue JJ_CC jh_iter_result(JSContext *ctx, JSValue o)
{
    JSRegRun *f = ctx->rt->jit_act->f;
    JSValue sp[5];
    int bad;

    if (likely(JS_VALUE_GET_TAG(o) == JS_TAG_OBJECT && JS_SHAPE(JS_VALUE_GET_OBJ(o)) == ctx->iter_result_shape)) {
        const JSObject *p = JS_VALUE_GET_OBJ(o);
        JSValue done = js_field(p, 1), v = js_field(p, 0);

        if (likely(JS_VALUE_GET_TAG(done) == JS_TAG_BOOL && !JS_VALUE_GET_BOOL(done) && !JS_IsUninitialized(v)))
            return v;
    }
    sp[0] = sp[1] = sp[2] = sp[4] = JS_UNDEFINED;
    sp[3] = js_dup(o);
    {
        JIT_ENTER_W(ctx, &o, 1, 1, o);
        bad = js_iterator_get_value_done(ctx, &sp[4]);
        JIT_LEAVE(ctx);
    }
    if (bad) {
        JS_FreeValue(ctx, sp[3]);
        return JS_EXCEPTION;
    }
    if (!JS_VALUE_GET_BOOL(sp[4]))
        return jit_out(ctx, sp[3]);
    JS_FreeValue(ctx, sp[3]);
    regvm_ctl_iter_forget(ctx, f->ctl, f->nctl);
    return JS_UNINITIALIZED;
}

/* `await v`: its value when the coroutine may go on at once, else uninitialized. */
static JSValue JJ_CC jh_await(JSContext *ctx, JSValue v)
{
    JSValueConst r;
    bool now;

    if (ctx->rt->await_on == 0 || ctx->rt->job_first != NULL)
        return JS_UNINITIALIZED;
    {
        JIT_ENTER_W(ctx, &v, 1, 1, v);
        now = js_await_now(ctx, v, &r);
        JIT_LEAVE(ctx);
    }
    return now ? (JSValue)r : JS_UNINITIALIZED;
}

/* The interpreter goes on at `pc` of the frame the code runs on. */
static JSValue JJ_CC jh_leave(JSContext *ctx, uint64_t pc)
{
    JSJitAct *a = ctx->rt->jit_act;

    a->f->cap_ip = a->f->b->regvm_code + pc;
    a->how = ACT_CONT;
    a->pc = (uint32_t)pc;
    return JS_UNDEFINED;
}

/* The same at a `yield` or an `await`. When the caller resumes coroutines itself the frame is parked here: it keeps the registers in `live` and nothing else. */
static JSValue JJ_CC jh_park(JSContext *ctx, uint64_t pc, uint64_t live)
{
    JSRuntime *rt = ctx->rt;
    JSJitAct *a = rt->jit_act;
    JSRegRun *f = a->f;
    uint8_t *ip = f->b->regvm_code + pc;
    JSValue *fr = f->fr, t[8];
    uint32_t i, k, n;
    uint64_t m;

    f->cap_ip = ip;
    a->how = ACT_CONT;
    a->pc = (uint32_t)pc;
    if (!a->gen)
        return JS_UNDEFINED;
    n = (uint32_t)regvm_frame_regs(f->b) + REGVM_HS;
    a->val = *(JSValue *)((uint8_t *)fr + regvm_ld_u16(ip + 1));
    if (a->gen == 3) {
        /* the last step left the other registers undefined, and nothing wrote to them since but to the one with the value */
        for (m = (((JSJitCo *)f)->held | (uint64_t)1 << (regvm_ld_u16(ip + 1) / sizeof(JSValue))) & ~live; m != 0; m &= m - 1)
            fr[ctz64(m)] = JS_UNDEFINED;
        for (m = live; m != 0; m &= m - 1)
            js_dup(fr[ctz64(m)]);
#if QJS_JIT_DEBUG
        for (i = 0; rt->jit->verify && i < n - REGVM_HS; i++)
            if (!(live >> i & 1) && !JS_IsUndefined(fr[i])) {
                fprintf(stderr, "jit: register %u of %u was written in a step of a generator and is not in the mask %llx, pc %u, value %llx\n", i, n,
                        (unsigned long long)((JSJitCo *)f)->held, (unsigned)pc, (unsigned long long)fr[i]);
                abort();
            }
#endif
    } else if (n > 24 && __builtin_popcountll(live) <= (int)countof(t)) {
        for (k = 0, m = live; m != 0; m &= m - 1)
            t[k++] = js_dup(fr[ctz64(m)]);
        for (i = 0; i < n; i++)
            fr[i] = JS_UNDEFINED;
        for (k = 0, m = live; m != 0; m &= m - 1)
            fr[ctz64(m)] = t[k++];
    } else {
        /* what is between two that live, and behind the last */
        for (i = 0, m = live; m != 0; m &= m - 1, i++) {
            for (k = (uint32_t)ctz64(m); i < k; i++)
                fr[i] = JS_UNDEFINED;
            js_dup(fr[k]);
        }
        for (; i < n; i++)
            fr[i] = JS_UNDEFINED;
    }
    a->gen = 2;
    f->sf->rv_owns_regs = 1;
    f->sf->rv_live = live | (uint64_t)1 << 63;
    return JS_UNDEFINED;
}

static JSValue JJ_CC jh_leave_arg(JSContext *ctx, JSValue v, uint64_t i)
{
    JSRegRun *f = ctx->rt->jit_act->f;

    regvm_put_arg(ctx, f->arg_buf, f->sf != NULL && f->arg_owned, (int)i, v);
    return JS_UNDEFINED;
}

static JSValue JJ_CC jh_iter_cursor(JSContext *ctx, JSValue v) { return js_bool(jit_iter_cursor(ctx, v)); }

/* The iterator of a for-of; its `next` goes to step_out. */
static JSValue JJ_CC jh_iter_open(JSContext *ctx, JSValue v)
{
    JSJit *J = ctx->rt->jit;
    JSValue r[4] = { v, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED };
    JSJitVals h = { J->vals, r, 4 };
    int e;

    J->vals = &h;
    e = regvm_for_of_start(ctx, &r[1], false);
    J->vals = h.prev;
    if (unlikely(e))
        return JS_EXCEPTION;
    J->step_out[0] = r[1];
    return r[0];
}

/* Its next value, or JS_UNINITIALIZED; the index it goes on with and the iterator, undefined when there is no more, go to step_out. */
/* The property `name` of the object `o` that an iterator's step returned: owned, and read without a call where the object has it as plain data. */
static inline JSValue jit_step_field(JSContext *ctx, JSValue o, JSAtom name)
{
    JSObject *p = JS_VALUE_GET_OBJ(o);
    JSLookEntry *e = JO_W(p)->is_exotic ? NULL : js_look(ctx->rt, p, name);

    if (likely(e != NULL && e->kind == JS_LOOK_DATA))
        return js_dup(js_place_get(js_look_prop(e, p)));
    return JS_GetProperty(ctx, o, name);
}

/* The step of an iterator whose `next` is a function of the program: 1, or 2 at the end, with the value, or -1. The caller keeps `it` and `next`. */
static int jit_js_step(JSContext *ctx, JSValue it, JSValue next, int want, JSValue *pv)
{
    JSValue o = jit_call(ctx, next, it, NULL, 0), d;
    int done;

    *pv = JS_UNDEFINED;
    if (unlikely(JS_IsException(o)))
        return -1;
    if (unlikely(JS_VALUE_GET_TAG(o) != JS_TAG_OBJECT)) {
        JS_FreeValue(ctx, o);
        JS_ThrowTypeError(ctx, "iterator must return an object");
        return -1;
    }
    d = jit_step_field(ctx, o, JS_ATOM_done);
    done = likely(JS_VALUE_GET_TAG(d) == JS_TAG_BOOL) ? JS_VALUE_GET_BOOL(d) : JS_ToBoolFree(ctx, d);      /* -1: the read threw */
    if (done == 0 && want) {
        *pv = jit_step_field(ctx, o, JS_ATOM_value);
        if (unlikely(JS_IsException(*pv)))
            done = -1;
    }
    JS_FreeValue(ctx, o);
    return done < 0 ? -1 : done + 1;
}

static JSValue JJ_CC jh_iter_step(JSContext *ctx, JSValue it, JSValue next, JSValue index, JSValue place);

/* The same where it was a Map's or a Set's keys or values before: compiled code makes the steps in between itself, and the first and the last come here. */
static JSValue JJ_CC jh_map_step(JSContext *ctx, JSValue it, JSValue next, JSValue index, JSValue place)
{
    if (likely(JS_VALUE_GET_TAG(it) == JS_TAG_OBJECT && JS_VALUE_GET_TAG(next) == JS_TAG_OBJECT)) {
        JSObject *t = JS_VALUE_GET_OBJ(it), *f = JS_VALUE_GET_OBJ(next);
        const int set = JS_CLASS(t) - JS_CLASS_MAP_ITERATOR;
        JSMapIteratorData *d;

        if (likely((unsigned)set <= 1 && JS_CLASS(f) == JS_CLASS_C_FUNCTION && f->u.cfunc.c_function.iterator_next == js_map_iterator_next &&
                   f->u.cfunc.magic == set && (d = t->u.map_iterator_data)->kind != JS_ITERATOR_KIND_KEY_AND_VALUE)) {
            JSMapRecord *mr = js_map_iterator_move(ctx, d, set);
            JSJit *J = ctx->rt->jit;

            J->step_out[0] = index;
            if (mr == NULL) {
                J->step_out[1] = JS_UNDEFINED;
                jit_mapit_keep(ctx->rt, t);
                return JS_UNINITIALIZED;
            }
            J->step_out[1] = it;
            return d->kind == JS_ITERATOR_KIND_KEY || set ? mr->key : mr->value;
        }
    }
    return jh_iter_step(ctx, it, next, index, place);
}

static JSValue JJ_CC jh_iter_step(JSContext *ctx, JSValue it, JSValue next, JSValue index, JSValue place)
{
    JSJit *J = ctx->rt->jit;
    JSValue r[4] = { it, next, place, JS_UNDEFINED };
    JSJitVals h = { J->vals, r, 4 };
    JSRegCtl c;
    int e, done;

    if (JS_VALUE_GET_TAG(next) == JS_TAG_CATCH_OFFSET && JS_VALUE_GET_TAG(it) == JS_TAG_OBJECT && js_array_is_frozen(JS_VALUE_GET_OBJ(it))) {
        /* the loop goes by the index alone, and the compiled code reads other arrays itself */
        JSObject *p = JS_VALUE_GET_OBJ(it);
        uint32_t i = (uint32_t)JS_VALUE_GET_INT(index);

        if (i < js_array_held(p)) {
            J->step_out[0] = js_int32((int32_t)i + 1);
            J->step_out[1] = it;
            return JS_ARR_VALS_RD(p)[i];
        }
    }
    if (JS_VALUE_GET_TAG(it) == JS_TAG_OBJECT && JS_VALUE_GET_TAG(next) == JS_TAG_OBJECT) {
        JSObject *t = JS_VALUE_GET_OBJ(it), *f = JS_VALUE_GET_OBJ(next);

        if ((JS_CLASS(t) == JS_CLASS_MAP_ITERATOR || JS_CLASS(t) == JS_CLASS_SET_ITERATOR) && JS_CLASS(f) == JS_CLASS_C_FUNCTION &&
            f->u.cfunc.cproto == JS_CFUNC_iterator_next && f->u.cfunc.c_function.iterator_next == js_map_iterator_next &&
            JS_CLASS(t) == JS_CLASS_MAP_ITERATOR + f->u.cfunc.magic && t->u.map_iterator_data->kind != JS_ITERATOR_KIND_KEY_AND_VALUE) {
            /* the next key or value: nothing is made, and nothing of the program runs. The record keeps the value */
            JSMapRecord *mr = js_map_iterator_move(ctx, t->u.map_iterator_data, f->u.cfunc.magic);

            J->step_out[0] = index;
            J->step_out[1] = mr == NULL ? JS_UNDEFINED : it;
            if (mr == NULL)
                jit_mapit_keep(ctx->rt, t);
            return mr == NULL ? JS_UNINITIALIZED : t->u.map_iterator_data->kind == JS_ITERATOR_KIND_KEY || f->u.cfunc.magic ? mr->key : mr->value;
        }
        if (jit_array_steps(t, f) == 1) {
            uint32_t i;

            done = jit_array_step(ctx, t, &i, &r[3]);
            if (likely(done >= 0)) {
                J->step_out[0] = index;
                J->step_out[1] = done ? it : JS_UNDEFINED;
                return !done ? JS_UNINITIALIZED : t->u.array_iterator_data.kind == JS_ITERATOR_KIND_KEY ? js_uint32(i) : r[3];
            }
        }
    }
    c.kind = REG_CTL_ITER;
    c.reg = -1;
    c.pc = (uint32_t)JS_VALUE_GET_INT(index);
    c.iter = it;
    c.next = next;
    J->vals = &h;
    e = jit_gen_next(ctx, it, next, &r[2], JS_IsUndefined(place));
    if (e != 0) {
        J->vals = h.prev;
        if (unlikely(e < 0))
            return JS_EXCEPTION;
        J->step_out[0] = index;
        J->step_out[1] = e == 2 ? JS_UNDEFINED : it;
        return e == 2 ? JS_UNINITIALIZED : r[2];
    }
    if (JS_VALUE_GET_TAG(it) == JS_TAG_OBJECT && jit_bc_of(next) != NULL) {
        e = jit_js_step(ctx, it, next, JS_IsUndefined(place), &r[2]);
        J->vals = h.prev;
        if (unlikely(e < 0))
            return JS_EXCEPTION;
        J->step_out[0] = index;
        J->step_out[1] = e == 2 ? JS_UNDEFINED : it;
        return e == 2 ? JS_UNINITIALIZED : jit_out(ctx, r[2]);
    }
    e = regvm_for_of_next(ctx, &r[2], -2, &c, 1);
    J->vals = h.prev;
    if (unlikely(e))
        return JS_EXCEPTION;
    done = JS_VALUE_GET_TAG(r[3]) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(r[3]);
    J->step_out[0] = js_int32((int32_t)c.pc);
    J->step_out[1] = done ? JS_UNDEFINED : it;
    return done ? JS_UNINITIALIZED : r[2];
}

static JSValue JJ_CC jh_iter_close(JSContext *ctx, JSValue it, JSValue next, JSValue index)
{
    int e = 0;
    JIT_ENTER(ctx, 2, it, next);

    if (!JS_IsUndefined(it))
        e = regvm_iter_close(ctx, it, next, (uint32_t)JS_VALUE_GET_INT(index), false);
    JIT_LEAVE(ctx);
    return e ? JS_EXCEPTION : JS_UNDEFINED;
}

/* ---- cold halves of short sequences ---- */

/* Every so often in a loop. 0: go on; 1: this code was thrown away; 2: an exception. */
static int JJ_CC jh_poll(JSContext *ctx)
{
    void **fp = ctx->jit_fp;
    JSJitCode *co = (JSJitCode *)fp[-1];

    if (ctx->interrupt_counter <= 0) {
        ctx->rt->jit->own = NULL;           /* the handler may run code that reads the variable */
        if (unlikely(__js_poll_interrupts(ctx)))
            return 2;
        if (unlikely(co->early == JIT_EARLY) && ++co->polls >= JIT_EARLY_POLLS && !co->dead && co->b->jit->nearly < JIT_MAX_EARLY) {
            JSFunctionBytecode *b = co->b;

            if (co->pc == 0) {
                co->polls = 0;
                if (ctx->rt->jit->free != NULL) {
                    b->jit->nearly++;
                    co->early = JIT_AGAIN;
                    js_jit_request(b->realm, b, 0, co->framed, NULL);
                }
                goto done;
            }
            b->jit->nearly++;
#if QJS_JIT_DEBUG
            ctx->rt->jit->log_why = "early";
#endif
            jit_kill(ctx->rt, co);
#if QJS_JIT_DEBUG
            ctx->rt->jit->log_why = NULL;
#endif
            js_jit_set_tab(ctx->rt, co->b);
        }
    }
done:
    js_drc_safepoint(ctx->rt);
    if (unlikely(ctx->rt->gcp.more))
        gcp_poll(ctx->rt);
    ctx->jit_fp = fp;
    return co->dead;
}

/* A plain store into an own property: of a nursery object, of one others watch, or over a value with a count. Nothing is collected. */
static void JJ_CC jh_store_slot(JSContext *ctx, JSValue o, JSValue v, uint64_t off)
{
    JSObject *p = JS_VALUE_GET_OBJ(o);

    if (unlikely(JO_W(p)->is_prototype))
        ic_watchpoint_bump_data(ctx->rt);
    qjs_aot_own_slot_store(ctx, p, jit_slot_at(p, off), jit_of_word(v));
}

static void JJ_CC jh_store_elem(JSContext *ctx, JSValue o, uint64_t idx, JSValue v)
{
    JSObject *p = JS_VALUE_GET_OBJ(o);
    uint32_t i = (uint32_t)idx;
    JSValue old;

    if (Y_YOUNG(p) && JS_RELAXED_LOAD(y_interp_on)) {
        if (js_array_slot_is_hole(JS_ARR_VALS_RD(p)[i]))
            js_array_fill_hole(p, i, v);
        else
            JS_ARR_VALS_RD(p)[i] = v;
        return;
    }
    old = JS_ARR_VALS(p)[i];
    if (js_array_slot_is_hole(old)) {
        js_array_fill_hole(p, i, js_dup(v));
        return;
    }
    JS_ARR_VALS(p)[i] = js_dup(v);
    JS_FreeValue(ctx, old);
}

/* The element of an array, undefined when neither it nor its prototypes have one, UNINIT when that has to be looked up. */
static JSValue JJ_CC jh_elem_or(JSContext *ctx, JSValue o, uint64_t idx)
{
    JSObject *p = JS_VALUE_GET_OBJ(o);
    uint32_t i = (uint32_t)idx;

    if (i < p->u.array.count && js_arr_has(p, i))
        return JS_ARR_VALS_RD(p)[i];
#if QJS_PACKED_ARRAYS
    if (i < p->u.array.count && !JS_ARR_GENERIC(p))
        return js_arr_packed_get(p, i);
#endif
    if (jit_array_absent(ctx, p, i))
        return JS_UNDEFINED;
    return JS_UNINITIALIZED;
}

/* `idx in o` of a plain array. */
static JSValue JJ_CC jh_has_elem(JSContext *ctx, JSValue o, uint64_t idx)
{
    JSObject *p = JS_VALUE_GET_OBJ(o);
    uint32_t i = (uint32_t)idx;

    if (i < p->u.array.count && !js_array_slot_is_hole(JS_ARR_VALS_RD(p)[i]))
        return JS_TRUE;
    return jit_array_absent(ctx, p, i) ? JS_FALSE : JS_UNINITIALIZED;
}

/* A property of an object of any shape, borrowed. Unset when reading it would run code or is not simple in another way. */
static JSValue JJ_CC jh_slot_or(JSContext *ctx, JSValue o, uint64_t atom)
{
    JSObject *p = JS_VALUE_GET_OBJ(o);
    JSLookEntry *e;

    if (atom == JS_ATOM_length && JS_CLASS(p) == JS_CLASS_ARRAY && JS_VALUE_GET_TAG(JS_PROPS(p)[0].u.value) == JS_TAG_INT)
        return JS_PROPS(p)[0].u.value;
    ctx->rt->aot_gc_hold++;             /* the caller's registers are not published, and an entry that makes way may free something */
    e = js_look(ctx->rt, p, (JSAtom)atom);
    ctx->rt->aot_gc_hold--;
    if (likely(e != NULL && e->kind == JS_LOOK_DATA))
        return js_place_get(js_look_prop(e, p));
    return e != NULL && e->kind == JS_LOOK_ABSENT ? JS_UNDEFINED : JS_UNINITIALIZED;
}

/* Make room for an element behind the last one. 0 when more than that would have to happen. `last`: it has to be at the array's length, too. */
static uint64_t JJ_CC jh_grow(JSContext *ctx, JSValue o, uint64_t idx, uint64_t how)
{
    JSObject *p = JS_VALUE_GET_OBJ(o);
    int r;

#if QJS_PACKED_ARRAYS
    if (how >= 4) {
        uint32_t n = p->u.array.count, len;

        if ((uint32_t)idx < n)
            return 1;
        if ((uint32_t)idx != n || JS_ARR_GENERIC(p) || !JO_W(p)->fast_array || !JS_EXTENSIBLE(p) || n >= INT32_MAX ||
            JS_SHAPE(p)->proto != JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY]) || !ctx->std_array_prototype ||
            JS_VALUE_GET_TAG(JS_PROPS(p)[0].u.value) != JS_TAG_INT || !(get_shape_prop(JS_SHAPE(p))->flags & JS_PROP_WRITABLE) ||
            (unlikely(ctx->rt->mem.target != 0) && n >= p->u.array.u1.size && n >= JS_LARGE_REQUEST / sizeof(JSValue) / 2))
            return 0;
        len = (uint32_t)JS_VALUE_GET_INT(JS_PROPS(p)[0].u.value);
        if ((how & 3) == 1 ? len != n : len < n)
            return 0;
        ctx->rt->aot_gc_hold++;
        r = js_arr_packed_append(ctx, p, js_int32(0));
        ctx->rt->aot_gc_hold--;
        if (r < 0)
            JS_FreeValue(ctx, JS_GetException(ctx));
        else if (len == n)
            JS_PROPS(p)[0].u.value = js_int32((int32_t)n + 1);
        return r > 0;
    }
#endif
    if ((uint32_t)idx < p->u.array.count) {
        if (how == 2 && js_array_slot_is_hole(JS_ARR_VALS_RD(p)[(uint32_t)idx])) {
            if (!js_array_can_fill_hole_fast(ctx, p))
                return 0;
            js_array_fill_hole(p, (uint32_t)idx, JS_UNDEFINED);
        }
        return 1;
    }
    if (((uint32_t)idx != p->u.array.count && (how != 2 || (int32_t)idx < 0)) || p->u.array.count >= INT32_MAX ||
        !(how == 1 ? js_array_end_in_place(ctx, p) : jit_array_end(ctx, p)))
        return 0;
    /* whether a large one that grows fits under the memory target is found out by a collection if need be */
    if (unlikely(ctx->rt->mem.target != 0) && (uint32_t)idx >= p->u.array.u1.size && p->u.array.count >= JS_LARGE_REQUEST / sizeof(JSValue) / 2)
        return 0;
    ctx->rt->aot_gc_hold++;             /* the caller's registers are not published */
    if ((uint32_t)idx != p->u.array.count) {
        /* past the end: whether the array stays one with holes in it is for the engine to say. The store follows, here or in the interpreter. */
        r = JS_SetPropertyValue(ctx, o, js_int32((int32_t)idx), JS_UNDEFINED, JS_PROP_THROW_STRICT);
        if (r > 0 && !(JO_W(p)->fast_array && JS_ARR_GENERIC(p) && (uint32_t)idx < p->u.array.count))
            r = 0;
    } else
    /* an array that grows at its end goes on doing so: room for a good number of elements at once */
    if (JS_CLASS(p) == JS_CLASS_ARRAY && JS_ARR_GENERIC(p) && p->u.array.count == p->u.array.u1.size && p->u.array.count < 1u << 24 &&
        expand_fast_array(ctx, p, p->u.array.count + p->u.array.count / 2 + 16))
        r = -1;
    else
        r = add_fast_array_element(ctx, p, JS_UNDEFINED, 0);
    ctx->rt->aot_gc_hold--;
    if (r < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));        /* the interpreter runs into it again */
    return r > 0;
}

static void JJ_CC jh_set_var(JSContext *ctx, JSValue *var_buf, JSValue v, uint64_t off)
{
#if QJS_DRC && !defined(Y_OFF)
    /* a new object is what is stored most often, and y_dup_young keeps every register */
    if (JS_VALUE_HAS_REF_COUNT(v)) {
        void *p = JS_VALUE_GET_PTR(v);

        if (Y_YOUNG(p) && !y_formless) {
            if (Y_RCN(++JS_RC16(p)) <= 2)
                y_note(p);
#if QJS_HEAD8
            else if (unlikely(js_rc_is_over(JS_RC16(p))))
                js_rc_over(p);
#endif
            set_value(ctx, (JSValue *)((uint8_t *)var_buf + off), v);
            return;
        }
    }
#endif
    set_value(ctx, (JSValue *)((uint8_t *)var_buf + off), js_dup(v));
}

#if !defined(ENABLE_DUMPS)
/*
 * The usual case of the function below, without a call: `a` is what the variable holds, a slice that ends where its buffer does; there is room
 * for `b`, whose characters fit; a block for the new slice is free; and the old one only has to be parked. UNINIT: it is another case.
 */
static inline __attribute__((always_inline)) JSValue jit_add_quick(JSContext *ctx, JSString *a, JSValue b, JSValue *slot)
{
    JSRuntime *rt = ctx->rt;
    JSMallocState *ms = &rt->malloc_state;
    JSString *t, *buf, *q;
    JSStringSlice *sl;
    JSMallocBlockHeader *h;
    size_t size = sizeof(JSString) + sizeof(JSStringSlice);
    uint32_t len = a->len, wide = a->is_wide_char, n, bsi;
    JSValue r;

    if (JS_VALUE_GET_TAG(b) != JS_TAG_STRING || a->kind != JS_STRING_KIND_SLICE || JS_ARENA_LARGE_BLOCKS_ONLY || QJS_FAIL_ALLOC)
        return JS_UNINITIALIZED;
    t = JS_VALUE_GET_STRING(b);
    n = t->len;
    sl = (JSStringSlice *)&a[1];
    buf = sl->parent;
    if (n == 0 || t->is_wide_char > wide || buf->hash != JIT_GROW_MARK || buf->atom_type != 0 || sl->start != 0 || buf->len != len ||
        (uint64_t)len + n > buf->hash_next || JS_VALUE_GET_TAG(*slot) != JS_TAG_STRING || JS_VALUE_GET_STRING(*slot) != a ||
        rt->zct_len >= rt->zct_cap || rt->drc_in_reconcile || rt->gc_phase != JS_GC_PHASE_NONE)
        return JS_UNINITIALIZED;
    bsi = arena_size_index_tab[(size + JS_ARENA_ALIGN - 1) / JS_ARENA_ALIGN];
    q = (JSString *)rt->arena_state.cache[bsi];
    if (unlikely(q == NULL || ms->malloc_size + size > ms->malloc_limit - 1))
        return JS_UNINITIALIZED;
    js_blk_take(&rt->arena_state, bsi, q);
    h = container_of((void *)q, JSMallocBlockHeader, user_data);
    h->gc_notrace = 0;
    JS_BLOCK_NO_OBJECT(h);
    h->in_zct = 0;
    h->enrolled = 0;
    ms->malloc_count++;
    ms->malloc_size += arena_block_sizes[bsi] - sizeof(JSMallocBlockHeader) + MALLOC_OVERHEAD;
    js_drc_malloc_pressure(rt);

    if (likely(t->is_wide_char == wide)) {
        js_copy_short((uint8_t *)&buf[1] + ((size_t)len << wide), strv(t), (size_t)n << wide);
    } else {
        js_widen((uint16_t *)&buf[1] + len, str8(t), n);
    }
    buf->len = len + n;
    js_rc_up(buf);
    JS_REF_COUNT(q) = 1;
    q->len = len + n;
    q->is_wide_char = wide;
    q->hash = 0;
    q->kind = JS_STRING_KIND_SLICE;
    q->atom_type = 0;
    q->hash_next = 0;
    ((JSStringSlice *)&q[1])->parent = buf;
    ((JSStringSlice *)&q[1])->start = 0;
    r = JS_MKPTR(JS_TAG_STRING, q);
    y_slot_touch(slot);
    if (js_rc_drop(a) && !JS_GC_IN_ZCT(a)) {
        JS_SET_GC_IN_ZCT(a, 1);
        rt->zct[rt->zct_len++] = *slot;
    }
    *slot = r;
    return r;
}
#endif

static __attribute__((noinline)) JSValue jit_add_var_slow(JSContext *ctx, JSValue a, JSValue b, JSValue *slot);
/* `v += b`, where `a` is what the variable at `slot` held when it was read. */
static JSValue JJ_CC jh_add_var(JSContext *ctx, JSValue a, JSValue b, JSValue *slot)
{
#if !defined(ENABLE_DUMPS)
    if (likely(JS_VALUE_GET_TAG(a) == JS_TAG_STRING)) {
        JSValue r = jit_add_quick(ctx, JS_VALUE_GET_STRING(a), b, slot);

        if (likely(!JS_IsUninitialized(r)))
            return r;
    }
#endif
    return jit_add_var_slow(ctx, a, b, slot);
}

static JSValue jit_add_var_slow(JSContext *ctx, JSValue a, JSValue b, JSValue *slot)
{
    JSValue r;

    if (likely(JS_VALUE_GET_TAG(a) == JS_TAG_STRING && JS_VALUE_GET_STRING(a)->len >= JIT_GROW_MIN)) {
        r = jit_str_append(ctx, JS_VALUE_GET_STRING(a), b);
        if (likely(!JS_IsUninitialized(r))) {
            if (likely(!JS_IsException(r)))
                set_value(ctx, slot, r);
            return r;
        }
    }
    r = jh_binary(ctx, a, b, REG_BIN_ADD);
    if (likely(!JS_IsException(r)))
        jh_set_var(ctx, slot, r, 0);
    return r;
}
static JSValue JJ_CC jh_add_cell(JSContext *ctx, JSValue a, JSValue b, JSVarRef *cell) { return jh_add_var(ctx, a, b, &cell->value); }

/*
 * `v += b` in a loop where nothing but the next turn reads `v` (own_strings): when `a` is the string this made in the turn before, only the
 * variable has it, and it is made longer where it is. jh_own_none is called before the loop, which knows nothing of the string there is then.
 */
static JSValue JJ_CC jh_own_var(JSContext *ctx, JSValue a, JSValue b, JSValue *slot)
{
    JSJit *j = ctx->rt->jit;
    JSString *q, *buf;
    JSValue r;

    if (likely(JS_VALUE_GET_TAG(a) == JS_TAG_STRING && JS_VALUE_GET_STRING(a) == j->own && JS_VALUE_GET_TAG(b) == JS_TAG_STRING)) {
        const JSString *t = JS_VALUE_GET_STRING(b);
        uint32_t n = t->len, len, wide;

        q = j->own;
        buf = ((JSStringSlice *)&q[1])->parent;
        len = q->len;
        wide = q->is_wide_char;
        if (likely(t->is_wide_char <= wide && buf->len == len && n <= buf->hash_next - len)) {
            if (t->is_wide_char == wide)
                js_copy_short((uint8_t *)&buf[1] + ((size_t)len << wide), strv((JSString *)t), (size_t)n << wide);
            else
                js_widen((uint16_t *)&buf[1] + len, str8((JSString *)t), n);
            buf->len = q->len = len + n;
            return a;
        }
    }
    r = jh_add_var(ctx, a, b, slot);
    j->own = NULL;
    if (JS_VALUE_GET_TAG(r) == JS_TAG_STRING && JS_VALUE_GET_TAG(*slot) == JS_TAG_STRING && JS_VALUE_GET_PTR(*slot) == JS_VALUE_GET_PTR(r)) {
        q = JS_VALUE_GET_STRING(r);
        if (q->kind == JS_STRING_KIND_SLICE && q->atom_type == 0 && JS_REF_COUNT(q) == 1 && !JS_GC_IN_ZCT(q)) {
            const JSStringSlice *sl = (const JSStringSlice *)&q[1];

            if (sl->start == 0 && sl->parent->hash == JIT_GROW_MARK && sl->parent->atom_type == 0 && sl->parent->len == q->len && q->hash == 0)
                j->own = q;
        }
    }
    return r;
}
static JSValue JJ_CC jh_own_cell(JSContext *ctx, JSValue a, JSValue b, JSVarRef *cell) { return jh_own_var(ctx, a, b, &cell->value); }
static JSValue JJ_CC jh_own_none(JSContext *ctx) { ctx->rt->jit->own = NULL; return JS_UNDEFINED; }

static JSValue JJ_CC jh_box_f64(double d) { return js_number(d); }
static double JJ_CC jh_unbox_f64(JSValue v) { return JS_VALUE_GET_TAG(v) == JS_TAG_INT ? JS_VALUE_GET_INT(v) : JS_VALUE_GET_FLOAT64(v); }

/* The low 32 bits of a double's integer part. */
static int32_t JJ_CC jh_f64_wrap(double d)
{
    uint64_t u, m;
    int e;

    memcpy(&u, &d, 8);
    e = (int)(u >> 52 & 0x7ff) - 1023;
    if (e < 31)
        return (int32_t)d;
    if (e >= 52 + 32)
        return 0;                           /* a multiple of 2^32, an infinity or a NaN */
    m = (u & 0xfffffffffffffull) | 0x10000000000000ull;
    m = e <= 52 ? m >> (52 - e) : m << (e - 52);
    return (int32_t)(uint32_t)(u >> 63 ? 0 - m : m);
}

static double JJ_CC jh_fmod(double a, double b) { return js_fmod(a, b); }
static double JJ_CC jh_pow(double a, double b) { return js_math_pow(a, b); }
static double JJ_CC jh_floor(double a) { return floor(a); }
static double JJ_CC jh_ceil(double a) { return ceil(a); }
static double JJ_CC jh_trunc(double a) { return trunc(a); }
static double JJ_CC jh_rint(double a) { return rint(a); }
static double JJ_CC jh_round(double a) { return js_math_round(a); }
static double JJ_CC jh_fmin(double a, double b) { return isnan(a) ? a : isnan(b) ? b : js_fmin(a, b); }
static double JJ_CC jh_fmax(double a, double b) { return isnan(a) ? a : isnan(b) ? b : js_fmax(a, b); }
/* Code was entered and has no room for its frame `fp`; nothing of it ran. What this returns, the function returns. */
static JSValue JJ_CC jh_stack_overflow(JSContext *ctx, JSValue callee, JSValue this_obj, void **fp)
{
    const JSJitCode *co = (const JSJitCode *)fp[-1];
    JSFunctionBytecode *b = co->b;
    JSValue r;

    if (co->framed) {
        ctx->rt->jit_act->how = ACT_CONT;       /* everything is still in the interpreter's frame */
        ctx->rt->jit_act->pc = co->pc;
        return JS_UNDEFINED;
    }
    {
        int counts = jit_code_reads_args(co), n = counts ? ctx->rt->jit_act->argc : b->arg_count;
        JSValue *v = counts ? ctx->rt->jit_act->argv : JIT_ARGS(fp);
        JIT_ENTER_W(ctx, v, n, 2, callee, this_obj);

        r = jit_call_light(ctx, JS_VALUE_GET_OBJ(callee), this_obj, v, n, b->jit->ctor);
        if (JS_IsUninitialized(r))
            r = JS_CallInternal(ctx, callee, this_obj, b->jit->ctor ? callee : JS_UNDEFINED, n, vc(v),
                                b->jit->ctor ? JS_CALL_FLAG_CONSTRUCTOR : 0);
        JIT_LEAVE(ctx);
    }
    return jit_out(ctx, r);
}

/* Where compiled code goes when it cannot go on itself. These return for it, so its frame is theirs: `leave` undoes it. */
_Static_assert(offsetof(JSJitRegs, g) == 0 && offsetof(JSJitRegs, f) == 256 && sizeof(JSJitRegs) == 512, "the stubs below know the layout");
/* An exit: the return address says which, on x86-64 with the stack pointer (JJ_EXIT_GROUP). Every register is saved. */
static __attribute__((naked, noinline)) void jit_exit_stub(void)
{
#if defined(__x86_64__)
    __asm__ volatile(
        "popq %%r11\n\tmovq %%r10, -8(%%rsp)\n\tmovq %%rsp, %%r10\n\tsubq $528, %%rsp\n\tandq $-16, %%rsp\n\tmovq %%r10, 512(%%rsp)\n\tmovq -8(%%r10), %%r10\n\t"
        "movq %%rax, (%%rsp)\n\tmovq %%rcx, 8(%%rsp)\n\tmovq %%rdx, 16(%%rsp)\n\tmovq %%rbx, 24(%%rsp)\n\tmovq %%rbp, 40(%%rsp)\n\tmovq %%rsi, 48(%%rsp)\n\t"
        "movq %%rdi, 56(%%rsp)\n\tmovq %%r8, 64(%%rsp)\n\tmovq %%r9, 72(%%rsp)\n\tmovq %%r10, 80(%%rsp)\n\tmovq %%r12, 96(%%rsp)\n\tmovq %%r13, 104(%%rsp)\n\t"
        "movq %%r14, 112(%%rsp)\n\tmovq %%r15, 120(%%rsp)\n\t"
        "movsd %%xmm0, 256(%%rsp)\n\tmovsd %%xmm1, 264(%%rsp)\n\tmovsd %%xmm2, 272(%%rsp)\n\tmovsd %%xmm3, 280(%%rsp)\n\t"
        "movsd %%xmm4, 288(%%rsp)\n\tmovsd %%xmm5, 296(%%rsp)\n\tmovsd %%xmm6, 304(%%rsp)\n\tmovsd %%xmm7, 312(%%rsp)\n\t"
        "movsd %%xmm8, 320(%%rsp)\n\tmovsd %%xmm9, 328(%%rsp)\n\tmovsd %%xmm10, 336(%%rsp)\n\tmovsd %%xmm11, 344(%%rsp)\n\t"
        "movsd %%xmm12, 352(%%rsp)\n\tmovsd %%xmm13, 360(%%rsp)\n\tmovsd %%xmm14, 368(%%rsp)\n\tmovsd %%xmm15, 376(%%rsp)\n\t"
        "movq 512(%%rsp), %%r8\n\tmovq %%r11, %%rcx\n\tmovq %%rbp, %%rdx\n\tmovq %%rsp, %%rsi\n\tmovq %%r15, %%rdi\n\tcallq %P0\n\tleave\n\tretq" :: "i"(js_jit_exit));
#else
    __asm__ volatile(
        "sub sp, sp, #%c1\n\t"
        "stp x0, x1, [sp, #0]\n\tstp x2, x3, [sp, #16]\n\tstp x4, x5, [sp, #32]\n\tstp x6, x7, [sp, #48]\n\tstp x8, x9, [sp, #64]\n\t"
        "stp x10, x11, [sp, #80]\n\tstp x12, x13, [sp, #96]\n\tstp x14, x15, [sp, #112]\n\tstp x16, x17, [sp, #128]\n\tstp x18, x19, [sp, #144]\n\t"
        "stp x20, x21, [sp, #160]\n\tstp x22, x23, [sp, #176]\n\tstp x24, x25, [sp, #192]\n\tstp x26, x27, [sp, #208]\n\tstp x28, x29, [sp, #224]\n\t"
        "add x9, sp, #%c2\n\t"
        "stp d0, d1, [x9, #0]\n\tstp d2, d3, [x9, #16]\n\tstp d4, d5, [x9, #32]\n\tstp d6, d7, [x9, #48]\n\tstp d8, d9, [x9, #64]\n\t"
        "stp d10, d11, [x9, #80]\n\tstp d12, d13, [x9, #96]\n\tstp d14, d15, [x9, #112]\n\tstp d16, d17, [x9, #128]\n\tstp d18, d19, [x9, #144]\n\t"
        "stp d20, d21, [x9, #160]\n\tstp d22, d23, [x9, #176]\n\tstp d24, d25, [x9, #192]\n\tstp d26, d27, [x9, #208]\n\tstp d28, d29, [x9, #224]\n\t"
        "stp d30, d31, [x9, #240]\n\t"
        "mov x4, #0\n\tmov x3, x30\n\tmov x2, x29\n\tmov x1, sp\n\tmov x0, x23\n\tbl %0\n\tmov sp, x29\n\tldp x29, x30, [sp], #16\n\tret"
        :: "S"(js_jit_exit), "i"((sizeof(JSJitRegs) + 15) & ~(size_t)15), "i"(offsetof(JSJitRegs, f)));
#endif
}

/* A helper returned an exception. */
static __attribute__((naked, noinline)) void jit_throw_stub(void)
{
#if defined(__x86_64__)
    __asm__ volatile("movq %%rbp, %%rsi\n\tmovq %%r15, %%rdi\n\tcallq %P0\n\tleave\n\tretq" :: "i"(js_jit_throw));
#else
    __asm__ volatile("mov x1, x29\n\tmov x0, x23\n\tbl %0\n\tmov sp, x29\n\tldp x29, x30, [sp], #16\n\tret" :: "S"(js_jit_throw));
#endif
}

/* There is no room for the frame: the function and `this` are where the caller put them. */
static __attribute__((naked, noinline)) void jit_overflow_stub(void)
{
#if defined(__x86_64__)
    __asm__ volatile("movq %%rbp, %%rcx\n\tmovq %%rsi, %%rdx\n\tmovq %%rdi, %%rsi\n\tmovq %%r15, %%rdi\n\tcallq %P0\n\tleave\n\tretq" :: "i"(jh_stack_overflow));
#else
    __asm__ volatile("mov x3, x29\n\tmov x2, x1\n\tmov x1, x0\n\tmov x0, x23\n\tbl %0\n\tmov sp, x29\n\tldp x29, x30, [sp], #16\n\tret" :: "S"(jh_stack_overflow));
#endif
}

/* ---- the seldom taken parts of the code ---- */

/*
 * They call helpers in the middle of code that keeps values in any register. So that not every one of them has to save and restore what lives
 * there, these stubs save all registers in the frame's save area, where the collector and the states for the interpreter look for them too, and
 * the helper takes its operands from there. `p` is the place of the first register, the others lie below it; `w` is the word of JK_ARG.
 */
static uint64_t jk_arg(const uint64_t *p, uint32_t w, uint64_t s1, int i)
{
    uint32_t r = w >> 4 * i & 15;

    return r == JK_S1 ? s1 : p[-(ptrdiff_t)r];
}
#define JK(i)       jk_arg(p, w, s1, i)
#define JK_NUM      (w >> 12 & JK_AUX_MAX)
#define JK_HELPER(n) static __attribute__((noinline)) uint64_t JJ_CC n(JSContext *ctx, const uint64_t *p, uint32_t w, uint64_t s1, void **fp)

JK_HELPER(jk_poll)
{
    JSRuntime *rt = ctx->rt;

    (void)p;
    (void)s1;
    if (w & JK_TICK) {
        /* the counter of the interrupts is looked at every so many turns, and whether the loop's stores and calls have parked many values */
        ctx->jit_tick = JIT_POLL_EVERY;
        ctx->interrupt_counter -= JIT_POLL_EVERY;
        if (ctx->interrupt_counter > 0 && rt->zct_len + rt->zct_nobj <= rt->zct_limit)
            return 0;
    }
    fp[-2] = (void *)(uintptr_t)(w & JK_SITE_MAX);
    ctx->jit_fp = fp;
    return (uint64_t)jh_poll(ctx);
}
/* The new value is counted for its place, and the old one there has a count that is its last. An object that waits already for being looked at
   goes on waiting; otherwise the helper counts both values itself. */
static int jk_last(JSContext *ctx, JSPlace at, JSValue v)
{
    JSValue old = js_place_get(at);

#define JK_RC(v) JS_RC16((void *)(uintptr_t)((v) & 0xffffffffffffull))
    if (old >> 48 == JJ_TAG_OBJECT && JS_GC_IN_ZCT((void *)(uintptr_t)(old & 0xffffffffffffull))) {
        (void)js_rc_drop((void *)(uintptr_t)(old & 0xffffffffffffull));
        js_place_put(at, v);
        return 1;
    }
    if (v >> 48 < JJ_TAG_COUNTED_END)
        JK_RC(v)--;
#undef JK_RC
    return 0;
}
JK_HELPER(jk_store_slot)
{
    uint32_t off = (JK_NUM & ~(JK_LAST | JK_NARROW)) << 3 | (JK_NUM & JK_NARROW ? JJ_NARROW : 0);
    JSValue o = JK(0), v = jit_of_word(JK(1));

    (void)fp;
    if (!(JK_NUM & JK_LAST) || !jk_last(ctx, jit_slot_at(JS_VALUE_GET_OBJ(o), off), v))
        jh_store_slot(ctx, o, v, off);
    return 0;
}
JK_HELPER(jk_store_elem)
{
    JSValue o = JK(0), v = JK(2), *at = &JS_ARR_VALS_RD(JS_VALUE_GET_OBJ(o))[(uint32_t)JK(1)];

    (void)fp;
    if ((JK_NUM & JK_HOLE) && js_array_slot_is_hole(*at))
        return 1;
    if (!(JK_NUM & JK_LAST) || !jk_last(ctx, (JSPlace)(void *)at, v))
        jh_store_elem(ctx, o, JK(1), v);
    return 0;
}
JK_HELPER(jk_set_var) { (void)fp; jh_set_var(ctx, (JSValue *)(uintptr_t)JK(0), JK(1), JK_NUM); return 0; }
JK_HELPER(jk_seq) { (void)fp; return (uint32_t)jh_seq(ctx, JK(0), JK(1), JK_NUM); }
JK_HELPER(jk_leq) { int r = jh_leq(ctx, JK(0), JK(1), JK_NUM); (void)fp; return r == 2 ? (uint64_t)-1 : (uint64_t)r; }
JK_HELPER(jk_truthy) { (void)fp; return (uint32_t)jh_truthy(ctx, JK(0)); }
JK_HELPER(jk_typeof) { (void)fp; return jh_typeof(ctx, JK(0)); }
JK_HELPER(jk_typeof_is) { (void)fp; return (uint32_t)jh_typeof_is(ctx, JK(0), JK_NUM); }
/* The string that names of properties with the text of `v` have; anything that is no such string when there is none. */
static uint64_t JJ_CC jh_name(JSContext *ctx, JSValue v)
{
    JSAtom atom;

    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING_ROPE && (v = (JSValue)jh_flat(ctx, v, 0)) == 0)
        return 0;
    if (JS_VALUE_GET_TAG(v) != JS_TAG_STRING || !js_key_atom_known(ctx->rt, v, &atom) || atom == JS_ATOM_NULL || __JS_AtomIsTaggedInt(atom))
        return 0;
    return JS_MKPTR(JS_TAG_STRING, ctx->rt->atom_array[atom]);
}
JK_HELPER(jk_flat) { (void)fp; return JK_NUM == JK_NAME ? jh_name(ctx, JK(0)) : jh_flat(ctx, JK(0), JK_NUM); }
JK_HELPER(jk_grow) { (void)fp; return jh_grow(ctx, JK(0), JK(1), JK_NUM); }
JK_HELPER(jk_elem_or) { JSValue v = jh_elem_or(ctx, JK(0), JK(1)); (void)fp; return v == JJ_UNINIT ? 0 : v; }
JK_HELPER(jk_slot_or) { JSValue v = jh_slot_or(ctx, JK(0), JK(1)); (void)fp; return v == JJ_UNINIT ? 0 : v; }

#if defined(__x86_64__)
#define JIT_KEEP_STUB(name, helper, after) static __attribute__((naked, noinline)) void name(void) \
{ \
    __asm__ volatile( \
        "pushq %%rax\n\tsubq $16, %%rsp\n\tmovl %%r11d, (%%rsp)\n\t" \
        "movq -8(%%rbp), %%rax\n\tmovslq %c1(%%rax), %%rax\n\taddq %%rbp, %%rax\n\t" \
        "movq %%rcx, -8(%%rax)\n\tmovq 16(%%rsp), %%rcx\n\tmovq %%rcx, (%%rax)\n\tmovq %%rdx, -16(%%rax)\n\tmovq %%rbx, -24(%%rax)\n\t" \
        "movq %%rsi, -32(%%rax)\n\tmovq %%rdi, -40(%%rax)\n\tmovq %%r8, -48(%%rax)\n\tmovq %%r9, -56(%%rax)\n\t" \
        "movq %%r12, -64(%%rax)\n\tmovq %%r13, -72(%%rax)\n\tmovq %%r14, -80(%%rax)\n\t" \
        "testl %%r11d, %%r11d\n\tjns 1f\n\t" \
        "movsd %%xmm0, -88(%%rax)\n\tmovsd %%xmm1, -96(%%rax)\n\tmovsd %%xmm2, -104(%%rax)\n\tmovsd %%xmm3, -112(%%rax)\n\t" \
        "movsd %%xmm4, -120(%%rax)\n\tmovsd %%xmm5, -128(%%rax)\n\tmovsd %%xmm6, -136(%%rax)\n\tmovsd %%xmm7, -144(%%rax)\n\t" \
        "movsd %%xmm8, -152(%%rax)\n\tmovsd %%xmm9, -160(%%rax)\n\tmovsd %%xmm10, -168(%%rax)\n\tmovsd %%xmm11, -176(%%rax)\n\t" \
        "movsd %%xmm12, -184(%%rax)\n\tmovsd %%xmm13, -192(%%rax)\n1:\n\t" \
        "movq %%rax, 16(%%rsp)\n\tmovq %%rbp, %%r8\n\tmovq %%r10, %%rcx\n\tmovl %%r11d, %%edx\n\tmovq %%rax, %%rsi\n\tmovq %%r15, %%rdi\n\t" \
        "callq %P0\n\t" after \
        "movq %%rax, %%r10\n\tmovq 16(%%rsp), %%rax\n\t" \
        "cmpl $0, (%%rsp)\n\tjns 2f\n\t" \
        "movsd -88(%%rax), %%xmm0\n\tmovsd -96(%%rax), %%xmm1\n\tmovsd -104(%%rax), %%xmm2\n\tmovsd -112(%%rax), %%xmm3\n\t" \
        "movsd -120(%%rax), %%xmm4\n\tmovsd -128(%%rax), %%xmm5\n\tmovsd -136(%%rax), %%xmm6\n\tmovsd -144(%%rax), %%xmm7\n\t" \
        "movsd -152(%%rax), %%xmm8\n\tmovsd -160(%%rax), %%xmm9\n\tmovsd -168(%%rax), %%xmm10\n\tmovsd -176(%%rax), %%xmm11\n\t" \
        "movsd -184(%%rax), %%xmm12\n\tmovsd -192(%%rax), %%xmm13\n2:\n\t" \
        "movq -8(%%rax), %%rcx\n\tmovq -16(%%rax), %%rdx\n\tmovq -32(%%rax), %%rsi\n\tmovq -40(%%rax), %%rdi\n\t" \
        "movq -48(%%rax), %%r8\n\tmovq -56(%%rax), %%r9\n\tmovq (%%rax), %%rax\n\t" \
        "addq $24, %%rsp\n\ttestq %%r10, %%r10\n\tretq" :: "i"(helper), "i"(offsetof(JSJitCode, save_at)), "i"(jit_throw_stub)); \
}
#define JIT_KEEP_THROWS "cmpl $2, %%eax\n\tje %P2\n\t"
#else
#define JIT_KEEP_STUB(name, helper, after) static __attribute__((naked, noinline)) void name(void) \
{ \
    __asm__ volatile( \
        "stp x30, x0, [sp, #-32]!\n\tldur x0, [x29, #-8]\n\tldrsw x0, [x0, #%c1]\n\tadd x0, x0, x29\n\t" \
        "stp x2, x1, [x0, #-16]\n\tldr x1, [sp, #8]\n\tstr x1, [x0]\n\tstp x4, x3, [x0, #-32]\n\tstp x6, x5, [x0, #-48]\n\t" \
        "stp x8, x7, [x0, #-64]\n\tstp x10, x9, [x0, #-80]\n\tstp x12, x11, [x0, #-96]\n\tstp x19, x13, [x0, #-112]\n\t" \
        "stp x21, x20, [x0, #-128]\n\tstp x24, x22, [x0, #-144]\n\tstp x26, x25, [x0, #-160]\n\tstp x28, x27, [x0, #-176]\n\t" \
        "str x0, [sp, #16]\n\tstr w16, [sp, #24]\n\ttbz w16, #31, 1f\n\t" \
        "stp d1, d0, [x0, #-192]\n\tstp d3, d2, [x0, #-208]\n\tstp d5, d4, [x0, #-224]\n\tstp d7, d6, [x0, #-240]\n\t" \
        "stp d9, d8, [x0, #-256]\n\tstp d11, d10, [x0, #-272]\n\tstp d13, d12, [x0, #-288]\n\tstp d15, d14, [x0, #-304]\n\t" \
        "stp d17, d16, [x0, #-320]\n\tstp d19, d18, [x0, #-336]\n\tstp d21, d20, [x0, #-352]\n\tstp d23, d22, [x0, #-368]\n\t" \
        "stp d25, d24, [x0, #-384]\n\tstp d27, d26, [x0, #-400]\n\tstp d29, d28, [x0, #-416]\n1:\n\t" \
        "mov x4, x29\n\tmov x3, x17\n\tmov w2, w16\n\tmov x1, x0\n\tmov x0, x23\n\tbl %0\n\t" after \
        "mov x17, x0\n\tldr x0, [sp, #16]\n\tldr w16, [sp, #24]\n\ttbz w16, #31, 2f\n\t" \
        "ldp d1, d0, [x0, #-192]\n\tldp d3, d2, [x0, #-208]\n\tldp d5, d4, [x0, #-224]\n\tldp d7, d6, [x0, #-240]\n\t" \
        "ldp d17, d16, [x0, #-320]\n\tldp d19, d18, [x0, #-336]\n\tldp d21, d20, [x0, #-352]\n\tldp d23, d22, [x0, #-368]\n\t" \
        "ldp d25, d24, [x0, #-384]\n\tldp d27, d26, [x0, #-400]\n\tldp d29, d28, [x0, #-416]\n2:\n\t" \
        "ldp x2, x1, [x0, #-16]\n\tldp x4, x3, [x0, #-32]\n\tldp x6, x5, [x0, #-48]\n\tldp x8, x7, [x0, #-64]\n\t" \
        "ldp x10, x9, [x0, #-80]\n\tldp x12, x11, [x0, #-96]\n\tldur x13, [x0, #-104]\n\tldr x0, [x0]\n\t" \
        "cmp x17, #0\n\tldr x30, [sp], #32\n\tret" :: "S"(helper), "i"(offsetof(JSJitCode, save_at)), "S"(jit_throw_stub)); \
}
/* around a plain branch: Mach-O has no conditional one to another function */
#define JIT_KEEP_THROWS "cmp w0, #2\n\tb.ne 3f\n\tb %2\n3:\n\t"
#endif
JIT_KEEP_STUB(jit_k_poll, jk_poll, JIT_KEEP_THROWS)

/* The nursery cell in the first scratch register is about to be counted by a place outside the nursery for the first or second time: it is noted
   for the next collection. "Not equal": the helper of the store has to do it all. No register changes. */
static __attribute__((noinline, preserve_all)) void jit_note_full(void *p) { qjs_y_note_slow(p); }
#if QJS_HEAD8
static __attribute__((noinline, preserve_all)) void jit_over(void *p) { js_rc_over(p); }
#endif
static __attribute__((noinline, preserve_all)) void jit_note(void *p)
{
    YNursery *yn;

#if QJS_HEAD8
    /* it is counted, and so is every reference to a cell of the nursery that comes here, and one too many for the count of any other */
    if (unlikely(js_rc_is_over(JS_RC16(p)))) {
        jit_over(p);
        return;
    }
    if (Y_RCN(JS_RC16(p)) > 2)
        return;
#endif
    if (Y_NOTED(p))
        return;
    yn = Y_NUR_OF(p);
    if (unlikely(yn->roots_n >= yn->roots_cap)) {
        jit_note_full(p);
    } else {
        JS_SET_GC_IN_ZCT(p, 1);
        yn->roots[yn->roots_n++] = p;
    }
}
static __attribute__((naked, noinline)) void jit_k_note(void)
{
#if JJ_WIN
    /* such a function gets its argument where the system's C functions do */
    __asm__ volatile(
        "pushq %%rcx\n\tmovq %%r11, %%rcx\n\tsubq $32, %%rsp\n\tcallq %P0\n\taddq $32, %%rsp\n\tmovq %%rcx, %%r11\n\tpopq %%rcx\n\t"
        "cmpl $0, %c1(%%rip)\n\tretq" :: "i"(jit_note), "i"(&y_formless));
#elif defined(__x86_64__)
    __asm__ volatile(
        "pushq %%rdi\n\tmovq %%r11, %%rdi\n\tcallq %P0\n\tmovq %%rdi, %%r11\n\tpopq %%rdi\n\tcmpl $0, %c1(%%rip)\n\tretq" :: "i"(jit_note), "i"(&y_formless));
#else
    __asm__ volatile(
        "stp x0, x30, [sp, #-16]!\n\tmov x0, x16\n\tbl %0\n\tmov x16, x0\n\tldp x0, x30, [sp], #16\n\tcmp sp, #0\n\tret" :: "S"(jit_note));
#endif
}
JIT_KEEP_STUB(jit_k_store_slot, jk_store_slot, "")
JIT_KEEP_STUB(jit_k_store_elem, jk_store_elem, "")
JIT_KEEP_STUB(jit_k_set_var, jk_set_var, "")
JIT_KEEP_STUB(jit_k_seq, jk_seq, "")
JIT_KEEP_STUB(jit_k_leq, jk_leq, "")
JIT_KEEP_STUB(jit_k_truthy, jk_truthy, "")
JIT_KEEP_STUB(jit_k_typeof, jk_typeof, "")
JIT_KEEP_STUB(jit_k_typeof_is, jk_typeof_is, "")
JIT_KEEP_STUB(jit_k_flat, jk_flat, "")
JIT_KEEP_STUB(jit_k_grow, jk_grow, "")
JIT_KEEP_STUB(jit_k_elem_or, jk_elem_or, "")
JIT_KEEP_STUB(jit_k_slot_or, jk_slot_or, "")

/* A value whose tag, in the first scratch register, is not an int's: a double that is a whole number is as good as one. The int, and "equal";
   or "not equal". Only scratch registers are touched. */
static __attribute__((naked, noinline)) void jit_k_whole(void)
{
#if defined(__x86_64__)
    __asm__ volatile(
        "cmpl %0, %%r11d\n\tjb 9f\n\tmovq %%r10, %%xmm15\n\tcvttsd2si %%xmm15, %%r11d\n\txorps %%xmm14, %%xmm14\n\tcvtsi2sd %%r11d, %%xmm14\n\t"
        "ucomisd %%xmm15, %%xmm14\n\tjne 9f\n\tjp 9f\n\ttestl %%r11d, %%r11d\n\tjne 1f\n\ttestq %%r10, %%r10\n\tjne 9f\n"
        "1:\n\tmovl %%r11d, %%r10d\n\tcmpl %%r10d, %%r10d\n\tretq\n"
        "9:\n\ttestq %%rsp, %%rsp\n\tretq" :: "i"(JJ_TAG_DOUBLE));
#else
    __asm__ volatile(
        "cmp w16, #%c0\n\tb.lo 9f\n\tfmov d31, x17\n\tfcvtzs w16, d31\n\tscvtf d30, w16\n\tfcmp d30, d31\n\tb.ne 9f\n\t"
        "cbnz w16, 1f\n\tcbnz x17, 9f\n1:\n\tmov w17, w16\n\tcmp w17, w17\n\tret\n9:\n\tcmp sp, #0\n\tret" :: "i"(JJ_TAG_DOUBLE));
#endif
}

/* The same for a term of a sum of which only the low 32 bits are wanted: any whole number under 2^40 will do, and minus zero is zero. */
static __attribute__((naked, noinline)) void jit_k_wide(void)
{
#if defined(__x86_64__)
    __asm__ volatile(
        "cmpl %0, %%r11d\n\tjb 9f\n\tmovq %%r10, %%xmm15\n\tcvttsd2siq %%xmm15, %%r11\n\txorps %%xmm14, %%xmm14\n\tcvtsi2sdq %%r11, %%xmm14\n\t"
        "ucomisd %%xmm15, %%xmm14\n\tjne 9f\n\tjp 9f\n\tmovq %%r11, %%r10\n\tsarq $40, %%r10\n\tincq %%r10\n\tcmpq $1, %%r10\n\tja 9f\n\t"
        "movl %%r11d, %%r10d\n\tcmpl %%r10d, %%r10d\n\tretq\n"
        "9:\n\ttestq %%rsp, %%rsp\n\tretq" :: "i"(JJ_TAG_DOUBLE));
#else
    __asm__ volatile(
        "cmp w16, #%c0\n\tb.lo 9f\n\tfmov d31, x17\n\tfcvtzs x16, d31\n\tscvtf d30, x16\n\tfcmp d30, d31\n\tb.ne 9f\n\t"
        "asr x17, x16, #40\n\tadd x17, x17, #1\n\tcmp x17, #1\n\tb.hi 9f\n\tmov w17, w16\n\tcmp w17, w17\n\tret\n9:\n\tcmp sp, #0\n\tret"
        :: "i"(JJ_TAG_DOUBLE));
#endif
}

#if JJ_HOST_STUB
#if JJ_WIN
#define JIT_HOST_CALL "callq *%r10\n\t"
#else
/* The way back, for tests. What the caller may not count on is spoiled. */
static __attribute__((naked, noinline, used)) void jit_host_back(void)
{
    __asm__ volatile(
        "pushq %rbp\n\tmovq %rsp, %rbp\n\tpushq %rdi\n\tpushq %rsi\n\t"
        "movq $-1, 16(%rbp)\n\tmovq $-1, 24(%rbp)\n\tmovq $-1, 32(%rbp)\n\tmovq $-1, 40(%rbp)\n\t"
        "movq %rcx, %rdi\n\tmovq %rdx, %rsi\n\tmovq %r8, %rdx\n\tmovq %r9, %rcx\n\tmovq 48(%rbp), %r8\n\tmovq 56(%rbp), %r9\n\t"
        "callq *%r10\n\tmovq $-1, %rcx\n\tmovq %rcx, %rdx\n\tmovq %rcx, %r8\n\tmovq %rcx, %r9\n\tmovq %rcx, %r10\n\tmovq %rcx, %r11\n\t"
        "movq -8(%rbp), %rdi\n\tmovq -16(%rbp), %rsi\n\tleave\n\tretq");
}
#define JIT_HOST_CALL "callq jit_host_back\n\t"
#endif
/* A C function that is not marked with JJ_CC, whose address is in the second scratch register, is called with up to six arguments, or two doubles.
   Room for the first four belongs to it, the others are behind that. */
static __attribute__((naked, noinline)) void jit_host_stub(void)
{
    __asm__ volatile(
        "pushq %rbp\n\tmovq %rsp, %rbp\n\tsubq $48, %rsp\n\tmovq %r8, 32(%rsp)\n\tmovq %r9, 40(%rsp)\n\t"
        "movq %rcx, %r9\n\tmovq %rdx, %r8\n\tmovq %rsi, %rdx\n\tmovq %rdi, %rcx\n\t" JIT_HOST_CALL "leave\n\tretq");
}
#endif

static void js_jit_fill_helpers(JSJitHelper *h)
{
/* S: a routine with rules of its own for the registers */
#define H(n, f) h[JH_##n] = JJ_CALLED(f)
#define S(n, f) h[JH_##n] = (const void *)(f)
    H(JOIN3, jh_join3); H(JOIN4, jh_join4); H(JOIN5, jh_join5); H(JOINN, jh_joinn); H(BINARY, jh_binary); H(STR_ADD, jh_str_add); H(STR_KEEP, jh_str_keep); H(ADD_VAR, jh_add_var); H(ADD_CELL, jh_add_cell); H(OWN_VAR, jh_own_var); H(OWN_CELL, jh_own_cell); H(OWN_NONE, jh_own_none); H(UNARY, jh_unary); H(COMPARE, jh_compare); H(TRUTHY, jh_truthy);
    H(GET_FIELD, jh_get_field); H(PUT_FIELD, jh_put_field); H(GET_ELEM, jh_get_elem); H(PUT_ELEM, jh_put_elem); H(GET_NAMED, jh_get_named); H(PUT_NAMED, jh_put_named);
    H(GET_GLOBAL, jh_get_global); H(PUT_GLOBAL, jh_put_global); H(GET_LENGTH, jh_get_length);
    H(CALL, jh_call); H(CALL_NATIVE, jh_call_native); H(ADOPT, jh_adopt); H(SAME_VALUE, jh_same_value); H(SUPER_GET, jh_super_get); H(GET_SUPER, jh_get_super); H(FOR_IN_NEXT, jh_for_in_next); H(FOR_IN_START, jh_for_in_start); H(CONSTRUCT, jh_construct); H(CALL_STUB, jh_call_stub); H(CTOR_STUB, jh_ctor_stub);
    H(ARRAY_FROM, jh_array_from); H(CREATE_THIS, jh_create_this); H(CTOR_DONE, jh_ctor_done); H(ADD_SLOT, jh_add_slot); H(ADD_RUN, jh_add_run);
    H(NEW_OBJECT, jh_new_object); H(NEW_FILLED, jh_new_filled); H(TEMPLATE, jh_template); H(OBJECT_FILL, jh_object_fill);
    H(TYPEOF, jh_typeof); H(DELETE, jh_delete); H(TO_OBJECT, jh_to_object); H(TO_PROPKEY, jh_to_propkey);
    H(THIS, jh_this); H(THROW, jh_throw); H(DEFINE_FIELD, jh_define_field);
    H(ARRAY_CONST, jh_atom_const); H(CONST_ARRAY, jh_const_array); H(REGEXP, jh_regexp);
    H(POLL, jh_poll); H(STORE_SLOT, jh_store_slot); H(STORE_ELEM, jh_store_elem); H(SET_VAR, jh_set_var); H(SEQ, jh_seq);
    H(BOX_F64, jh_box_f64); H(UNBOX_F64, jh_unbox_f64); H(F64_WRAP, jh_f64_wrap);
    S(EXIT, jit_exit_stub); S(THROW_STUB, jit_throw_stub); S(STACK_OVERFLOW, jit_overflow_stub);
    H(STEP, jh_step); H(ITER_NEXT, jh_iter_next);
    S(K_POLL, jit_k_poll); S(K_STORE_SLOT, jit_k_store_slot); S(K_STORE_ELEM, jit_k_store_elem); S(K_SET_VAR, jit_k_set_var); S(K_SEQ, jit_k_seq); S(K_LEQ, jit_k_leq);
    S(K_TRUTHY, jit_k_truthy); S(K_TYPEOF, jit_k_typeof); S(K_TYPEOF_IS, jit_k_typeof_is); S(K_FLAT, jit_k_flat); S(K_GROW, jit_k_grow); S(K_ELEM_OR, jit_k_elem_or);
    S(K_SLOT_OR, jit_k_slot_or); S(K_NOTE, jit_k_note); S(K_WHOLE, jit_k_whole); S(K_WIDE, jit_k_wide);
    H(NEW_CELL, jh_new_cell); H(CLOSURE, jh_closure); H(LOOSE, jh_loose);
    H(PROMISE_NEW, jh_promise_new); H(PROMISE_SETTLER, jh_promise_settler); H(PROMISE_SETTLE, jh_promise_settle); H(PROMISE_DONE, jh_promise_done); H(PROMISE_REJECTER, jh_promise_rejecter); H(AWAIT, jh_await); H(ITER_RESULT, jh_iter_result); H(CALL_AWAITED, jh_call_awaited); H(PROMISE_BARE, jh_promise_bare); H(ASYNC_RESULT, jh_async_result); H(ITER_CURSOR, jh_iter_cursor); H(LEAVE, jh_leave); H(PARK, jh_park); H(LEAVE_ARG, jh_leave_arg); H(GROW, jh_grow); H(ELEM_OR, jh_elem_or); H(HAS_ELEM, jh_has_elem); H(SLOT_OR, jh_slot_or); H(TYPEOF_IS, jh_typeof_is); H(APPLY, jh_apply); H(APPEND, jh_append); H(SPREAD, jh_spread); H(LIST_ADD, jh_list_add); H(ITER_PLAIN, jh_iter_plain); H(RE_MATCH, jh_re_match); H(RE_LIT, jh_re_lit); H(FLAT, jh_flat); H(SLICE, jh_slice); H(SPLICE, jh_splice); H(CONCAT, jh_concat); H(INDEX_OF, jh_index_of); H(SHIFT, jh_shift); H(SUBSTR, jh_substr); H(SUBSTR_HERE, jh_substr_here); H(EVAL_NAME, jh_eval_name); H(STR_HAS, jh_str_has); H(STR_CURSOR, jh_str_cursor); H(PARSE_INT, jh_parse_int); H(REST_PARAM, jh_rest_param); H(ARGS_FROM, jh_args_from); H(DELEGATE, jh_delegate); H(SORT_TAKE, jh_sort_take); H(RE_RUN, jh_re_run); H(ITER_OPEN, jh_iter_open); H(ITER_STEP, jh_iter_step); H(ITER_CLOSE, jh_iter_close); H(CALL_PASSED, jh_call_passed); H(CONSTRUCT_PASSED, jh_construct_passed); H(STR_STEP, jh_str_step); H(BIG_AS, jh_big_as);
#if QJS_EMBED
    H(FAST_BOX, jh_fast_box);
#endif
    H(LEQ, jh_leq); H(NEW_ARRAY, jh_new_array); H(GEN_NEXT, jh_gen_next); H(MAPIT_NEXT, jh_mapit_next); H(MAP_PAIR, jh_map_pair); H(MAP_STEP, jh_map_step); H(MAP_GET, jh_map_get); H(HAS_OWN, jh_has_own); H(HAS_OWN_OF, jh_has_own_of); H(MAP_HAS, jh_map_has); H(CODE_POINT, jh_code_point); H(NUM_IS, jh_num_is); H(IS_ARRAY, jh_is_array); H(IN, jh_in);
    H(GET_PRIVATE, jh_get_private); H(PUT_PRIVATE, jh_put_private); H(CHECK_BRAND, jh_check_brand);
    H(DEFINE_PRIVATE, jh_define_private); H(INIT_FIELDS, jh_init_fields);
    H(PUSH, jh_push); H(POP, jh_pop); H(CHAR_AT, jh_char_at); H(FROM_CHAR, jh_from_char); H(EMPTY_STR, jh_empty_str); H(ARR_PRISTINE, jh_arr_pristine); H(ARR_INTS, jh_arr_ints); H(ARR_DOUBLES, jh_arr_doubles); H(ARR_LIKE, jh_arr_like);
    H(FMOD, jh_fmod); H(POW, jh_pow); H(FLOOR, jh_floor); H(CEIL, jh_ceil); H(TRUNC, jh_trunc); H(RINT, jh_rint);
    H(JSROUND, jh_round); H(FMIN, jh_fmin); H(FMAX, jh_fmax);
#if JJ_HOST_STUB
    S(HOST, jit_host_stub);
#endif
#undef H
#undef S
}
