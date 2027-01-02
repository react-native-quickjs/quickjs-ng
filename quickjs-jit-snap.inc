/*
 * Snapshots, compiling and installing.
 *
 * The optimizer works on copies: the bytecode, what the inline caches and the profiler know, and the addresses of shapes, prototypes and
 * functions. Everything an address of which goes into the code is kept alive by the code (JSJitCode.refs). What the code takes for
 * granted without a check of its own is watched through the engine's fact groups, which throw the code away the moment it changes.
 *
 * One thread compiles. The engine's thread fills a job, and puts finished code in place at one of its next polls.
 */
#if defined(__APPLE__) || defined(__linux__)
#include <unistd.h>
#endif
#if defined(__x86_64__)
#include <cpuid.h>
#endif

typedef struct JSJitJob {
    struct JSJitJob *next;
    JJInput in;
    JJLayout lay;
    JJOutput out;
    JSJitCode *co;                  /* NULL when the function was freed meanwhile */
    uint32_t epoch, gen;            /* of store transitions and of global cells, when the snapshot was taken */
    uint32_t bytes;                 /* of bytecode in it */
    uint8_t globals, arena;
    const void *fnb[JJ_MAX_FNS];    /* JJFn.b of each function, side by side */
    uint32_t shape_at[256];         /* one more than the first shape of a hash in JJInput.shapes, or 0 */
    uint64_t ns;
} JSJitJob;
static void im_made(JSRuntime *rt, JSJitFn *jf, const JSJitJob *job);

/* ---- facts about the structs ---- */

_Static_assert(JJ_TAG_OBJECT == JS_TAG_OBJECT && JJ_TAG_ROPE == JS_TAG_STRING_ROPE && JJ_TAG_STRING == JS_TAG_STRING &&
               JJ_TAG_SYMBOL == JS_TAG_SYMBOL && JJ_TAG_BIGINT == JS_TAG_BIG_INT && JJ_TAG_INT == JS_TAG_INT && JJ_TAG_BOOL == JS_TAG_BOOL &&
               JJ_TAG_NULL == JS_TAG_NULL && JJ_TAG_UNDEFINED == JS_TAG_UNDEFINED && JJ_TAG_UNINIT == JS_TAG_UNINITIALIZED &&
               JJ_TAG_EXCEPTION == JS_TAG_EXCEPTION && JJ_TAG_SHORTBIG == JS_TAG_SHORT_BIG_INT && JJ_TAG_DOUBLE == JS_TAG_FLOAT64, "value tags");
_Static_assert(JP_OWN == REG_PIC_OWN && JP_PROTO == REG_PIC_PROTO && JP_OWN_W == REG_PIC_OWN_W && JP_ADD_W == REG_PIC_ADD_W &&
               JP_PROTO2 == REG_PIC_PROTO2 && JP_GLOBAL == REG_PIC_GLOBAL && REGVM_PIC_WAYS == 4, "inline cache kinds");
_Static_assert(sizeof(JSProperty) == 8 && sizeof(JSRegCtl) == 32 && sizeof(JSValue) == 8, "sizes compiled code relies on");

/* 0: something is not where it is expected; -1: there is no memory to look. */
static int js_jit_layout(JSRuntime *rt, JJLayout *l, JJDec *dec)
{
#if !QJS_HEAD8
    JSObject o;
    uint8_t *raw = (uint8_t *)&o;
#endif
    char *any = (char *)4096;
    int op;

    memset(l, 0, sizeof(*l));
    l->fmt = regvm_rop_fmt;
    l->nfmt = countof(regvm_rop_fmt);
    l->off_arr_holes = offsetof(JSObject, u.array.hole_count);
    l->off_arr_body = sizeof(JSObject);
    l->off_fields = offsetof(JSObject, u);
    for (op = 0; op < ROP_COUNT && op < 256; op++) {
        const JSRegRopInfo *ri = &rt->regvm_rop_info[op];
        int n = ri->size[ri->narrow ? 0 : 1];

        l->opsize[op] = n == 0xff ? 0 : (uint8_t)(n + 1);
        l->narrow[op] = ri->narrow;
    }
    l->dec = dec;
    jj_decode_init(l, dec);
#if QJS_HEAD8
    l->one_head = l->shape32 = l->small_head = 1;
    l->off_shape = l->off_flags = l->off_fast_byte = -(int32_t)sizeof(JSObjHead);
    l->shape_mask = JS_HEAD_SHAPE;
    l->off_class = offsetof(JSShape, class_id);
    l->off_shape_dda = offsetof(JSShape, is_dda);
    l->off_chunk_stride = offsetof(YChunk, stride);
    for (unsigned int k = 0; k < countof(l->plain_bsi); k++)
        l->plain_bsi[k] = JS_RELAXED_LOAD(js_plain_obj_bsi[k]);
    l->off_opaque = offsetof(JSObject, u.opaque);
    {
        JSObjHead h = { .word = 0 };

        h.fast_array = 1; l->fast_mask = (uint8_t)h.word; h.word = 0;
        h.holey = 1; l->holey_mask = (uint8_t)h.word; h.word = 0;
        h.is_exotic = 1; l->flags_arr = h.word;
        if (h.word != JJ_FLAG_EXOTIC)
            return 0;
        h.is_prototype = 1; l->flags_plain = h.word; h.is_exotic = 0;
        h.gv_watched = 1; l->flags_event = h.word; h.is_prototype = 0;
        l->flags_watched = h.word;
        l->flags_ext = 0;               /* one that cannot be extended has a shape of its own */
    }
#else
    l->off_shape = offsetof(JSObject, shape_);
    l->shape32 = sizeof(((JSObject *)0)->shape_) == 4;
    l->small_head = QJS_SMALL_HEAD;
#if QJS_SMALL_HEAD
    l->off_class = offsetof(JSShape, class_id);
    l->off_bsi = (int32_t)offsetof(JSMallocBlockHeader, block_size_idx) - (int32_t)sizeof(JSMallocBlockHeader);
    static_assert(countof(l->plain_bsi) == countof(js_plain_obj_bsi), "a size class for each room");
    for (unsigned int k = 0; k < countof(l->plain_bsi); k++)
        l->plain_bsi[k] = JS_RELAXED_LOAD(js_plain_obj_bsi[k]);
#else
    l->off_class = offsetof(JSObject, class_id_);
#endif
    l->off_opaque = offsetof(JSObject, u.opaque);
    /* the flags are bit fields: find their word by setting them */
    l->off_flags = 0;
    l->off_fast_byte = 0;
    l->fast_mask = 0x10;
    l->flags_event = 0x201;
    l->flags_plain = 0x0b;
    l->flags_ext = 0x02;
    l->flags_arr = 0x0a;
    memset(&o, 0, sizeof(o));
    o.fast_array = 1;
    if (raw[l->off_fast_byte] != l->fast_mask)
        return 0;
    o.fast_array = 0;
    o.is_prototype = 1;
    o.gv_watched = 1;
    if ((raw[0] | raw[1] << 8) != 0x201)
        return 0;
    o.gv_watched = 0;
    o.is_exotic = 1;
    o.extensible = 1;
    if (raw[0] != l->flags_plain)
        return 0;
#if !QJS_SMALL_HEAD
    if (offsetof(JSObject, class_id_) != 2 || offsetof(JSObject, arr_kind) != 5)
        return 0;
#endif
    o.extensible = o.is_exotic = o.is_prototype = 0;
    JS_SET_ROOM(&o, 1);
    l->flags_watched = QJS_SMALL_HEAD || (raw[0] | raw[1] << 8) == 0x400 ? 0x200 : 0;
    assert(l->flags_watched != 0);      /* without it no field is added in place */
#endif
    l->off_rc = (int32_t)((char *)&JS_REF_COUNT((void *)any) - any);
#if QJS_HEAD8
    l->off_parked = l->off_shape + 7;       /* JSObjHead.in_zct */
    l->parked_bit = 0x40;
    l->more_bit = 0x20;                     /* JSObjHead.more */
#else
    {
        JSMallocBlockHeader h;
        int i;

        memset(&h, 0, sizeof(h));
        h.in_zct = 1;
        for (i = 0; ((uint8_t *)&h)[i] == 0; i++)
            ;
        l->off_parked = l->off_rc - (int32_t)offsetof(JSMallocBlockHeader, ref_count) + i;
        l->parked_bit = ((uint8_t *)&h)[i];
    }
#endif
    l->y_region = (uint32_t)(Y_BASE >> 30);
    l->rc_noted = y_formless || QJS_HEAD8 ? 0 : (int32_t)(Y_RCB + 2);
    l->off_arr_values = offsetof(JSObject, u.array.u.values);
    l->off_arr_count = offsetof(JSObject, u.array.count);
#if !QJS_SMALL_HEAD
    l->off_arr_kind = offsetof(JSObject, arr_kind);
#endif
    l->off_arr_size = offsetof(JSObject, u.array.u1.size);
#if QJS_PACKED_ARRAYS
    static_assert(JJ_PACKED_I32 == JS_ARR_KIND_INT32 && JJ_PACKED_F64 == JS_ARR_KIND_FLOAT64, "kinds of storage");
    l->off_arr_store = offsetof(JSObject, u.array.u1.kind);
#endif
    l->off_func_props = sizeof(JSObject);
    l->off_home = offsetof(JSObject, u.func.home_object);
    l->off_ctx_array_shape = offsetof(JSContext, array_shape);
#if !QJS_HEAD8
    l->holey_mask = 0x20;
    l->flag_dda = 0x100;
#endif
    {
        static const JSAtom at[TO_COUNT] = { JS_ATOM_number, JS_ATOM_string, JS_ATOM_undefined, JS_ATOM_object, JS_ATOM_function,
                                             JS_ATOM_boolean, JS_ATOM_symbol, JS_ATOM_bigint };
        int i;

        for (i = 0; i < TO_COUNT; i++) {
            JSValue v = JS_MKPTR(JS_TAG_STRING, rt->atom_array[at[i]]);
            memcpy(&l->typeof_str[i], &v, 8);
        }
        l->typeof_tag[JJ_TAG_ROPE] = l->typeof_tag[JJ_TAG_STRING] = l->typeof_str[TO_STRING];
        l->typeof_tag[JJ_TAG_SYMBOL] = l->typeof_str[TO_SYMBOL];
        l->typeof_tag[JJ_TAG_BIGINT] = l->typeof_tag[JJ_TAG_SHORTBIG] = l->typeof_str[TO_BIGINT];
        l->typeof_tag[JJ_TAG_INT] = l->typeof_tag[JJ_TAG_DOUBLE] = l->typeof_str[TO_NUMBER];
        l->typeof_tag[JJ_TAG_BOOL] = l->typeof_str[TO_BOOLEAN];
        l->typeof_tag[JJ_TAG_NULL] = l->typeof_str[TO_OBJECT];
        l->typeof_tag[JJ_TAG_UNDEFINED] = l->typeof_str[TO_UNDEFINED];
        l->p_typeof_tag = l->typeof_tag;
#if !QJS_HEAD8
        memset(&o, 0, sizeof(o));
        o.is_HTMLDDA = 1;
        if ((raw[0] | raw[1] << 8) != l->flag_dda)
            return 0;
        o.is_HTMLDDA = 0;
        o.holey = 1;
        if (raw[0] != l->holey_mask)
            return 0;
        o.holey = 0;
        o.is_exotic = 1;
        if (raw[0] != JJ_FLAG_EXOTIC)
            return 0;
        o.is_exotic = 0;
#endif
    }
    {
        /* a bit field as well */
        JSContext *c = js_mallocz_rt(rt, sizeof(*c));
        size_t i;

        if (c == NULL)
            return -1;
        c->std_array_prototype = 1;
        for (i = 0; i < sizeof(*c) && ((uint8_t *)c)[i] == 0; i++)
            ;
        l->off_ctx_std = (int32_t)i;
        l->std_mask = i < sizeof(*c) ? ((uint8_t *)c)[i] : 0;
        js_free_rt(rt, c);
        if (l->std_mask == 0)
            return 0;
    }
    l->off_fn_bc = offsetof(JSObject, u.func.function_bytecode);
    l->off_fn_varrefs = offsetof(JSObject, u.func.var_refs);
    l->off_varref_pvalue = offsetof(JSVarRef, pvalue);
    l->off_varref_value = offsetof(JSVarRef, value);
    l->off_ctx_counter = offsetof(JSContext, interrupt_counter);
    l->off_ctx_tick = offsetof(JSContext, jit_tick);
    l->off_ctx_keep = offsetof(JSContext, jit_keep);
    l->off_ctx_exit = offsetof(JSContext, jit_exit);
    l->off_ctx_counted = offsetof(JSContext, jit_counted);
    l->off_ctx_ptr = offsetof(JSContext, jit_ptr);
    l->off_ctx_exc = offsetof(JSContext, jit_exc);
    l->off_ctx_rt = offsetof(JSContext, rt);
    l->off_rt_look = offsetof(JSRuntime, look_cache);
    l->off_rt_chain = offsetof(JSRuntime, chain_epoch);
    l->off_shape_hash = offsetof(JSShape, hash);
    l->off_shape_at = offsetof(JSShape, props_at);
    _Static_assert(offsetof(JSLookEntry, shape) == 0 && offsetof(JSLookEntry, holder) == 8 && offsetof(JSLookEntry, atom) == 16 &&
                   offsetof(JSLookEntry, epoch) == 20 && offsetof(JSLookEntry, idx) == 24 && offsetof(JSLookEntry, kind) == 28 &&
                   offsetof(JSLookEntry, where) == 29 && offsetof(JSLookEntry, word) == 30 &&
                   sizeof(JSLookEntry) == 32 && JS_LOOK_BITS == JJ_LOOK_BITS && JS_LOOK_NAME == JJ_LOOK_NAME && JS_LOOK_DATA == 0 && JS_LOOK_GETTER == JJ_LOOK_GETTER &&
                   JS_LOOK_ABSENT == JJ_LOOK_GETTER + 1 && sizeof(JSProperty) == 8, "looked");
    l->off_rt_onechar = offsetof(JSRuntime, onechar);
    l->off_rope_left = offsetof(JSStringRope, left);
    l->off_rope_depth = offsetof(JSStringRope, depth);
    l->off_cfn = offsetof(JSObject, u.cfunc.c_function);
    l->off_cfn_magic = offsetof(JSObject, u.cfunc.magic);
    l->off_rt_classes = offsetof(JSRuntime, class_array);
    l->class_size = sizeof(JSClass);
    l->off_class_call = offsetof(JSClass, call);
#if QJS_EMBED
    l->off_hs_ctx = offsetof(QJSHostState, ctx);
    l->off_hs_slot = offsetof(QJSHostState, ctx_slot);
    l->off_ctx_host = offsetof(JSContext, host_value);
    l->off_host_data = offsetof(JSObject, u.host_data);
    l->off_big_len = offsetof(JSBigInt, len);
    l->off_big_tab = offsetof(JSBigInt, tab);
    _Static_assert(JS_LIMB_BITS == 64 && JS_SHORT_BIG_INT_BITS == 48, "fast_bigint reads them");
    l->off_tpl_depth = offsetof(QJSHostTemplate, depth);
    l->off_tpl_chain = offsetof(QJSHostTemplate, chain);
    l->cls_host = JS_CLASS_HOST;
    l->cls_host_data = JS_CLASS_HOST_DATA;
    l->cls_host_fn = JS_CLASS_HOST_FUNCTION;
#endif
    l->off_rt_frame = offsetof(JSRuntime, current_stack_frame);
    l->off_rt_cur = offsetof(JSRuntime, regvm_cur);
    l->off_rt_forin_shape = offsetof(JSRuntime, forin_shape);
    l->off_rt_forin_key = offsetof(JSRuntime, forin_key);
    l->off_rt_forin_idx = offsetof(JSRuntime, forin_idx);
    l->off_rt_forin_atom = offsetof(JSRuntime, forin_atom);
    l->off_rt_atoms = offsetof(JSRuntime, atom_array);
    l->off_forin = offsetof(JSObject, u.for_in_iterator);
    l->off_forin_obj = offsetof(JSForInIterator, obj);
    l->off_forin_idx = offsetof(JSForInIterator, idx);
    l->off_forin_pin = offsetof(JSForInIterator, pin_shape);
    l->cls_mapit = JS_CLASS_MAP_ITERATOR;
    l->off_mapit = offsetof(JSObject, u.map_iterator_data);
    l->off_mapit_kind = offsetof(JSMapIteratorData, kind);
    l->off_mapit_cur = offsetof(JSMapIteratorData, cur_record);
    l->off_rec_count = offsetof(JSMapRecord, ref_count);
    l->off_rec_empty = offsetof(JSMapRecord, empty);
    l->off_rec_map = offsetof(JSMapRecord, map);
    l->off_rec_link = offsetof(JSMapRecord, link);
    l->off_rec_next = offsetof(JSMapRecord, link.next);
    l->off_rec_key = offsetof(JSMapRecord, key);
    l->off_rec_value = offsetof(JSMapRecord, value);
    l->off_map_records = offsetof(JSMapState, records);
    l->off_shape_table = offsetof(JSShape, hash_table);
    l->off_shape_mask = offsetof(JSShape, prop_hash_mask);
#if QJS_HEAD8
    l->off_shape_prop = offsetof(JSShape, prop);
#endif
    l->off_shape_count = offsetof(JSShape, prop_count);
    l->off_shape_ysite = offsetof(JSShape, y_site);
    l->off_str_hash = offsetof(JSString, hash_next) - 4;
    l->cls_forin = JS_CLASS_FOR_IN_ITERATOR;
    _Static_assert(sizeof(JSShapeProperty) == 8 && offsetof(JSShapeProperty, atom) == 4 && sizeof(((JSShape *)0)->hash_table[0]) == 4 &&
                   JS_PROP_ENUMERABLE == 4 && JS_PROP_TMASK == 48 && JS_ATOM_TYPE_STRING == 1, "the step of a for-in reads them");
    l->frame_size = sizeof(JSStackFrame);
    l->off_frame_prev = offsetof(JSStackFrame, prev_frame);
    l->off_frame_func = offsetof(JSStackFrame, cur_func);
    l->off_frame_argv = offsetof(JSStackFrame, arg_buf);
    l->off_frame_counts = offsetof(JSStackFrame, var_ref_count);
    _Static_assert(offsetof(JSStackFrame, arg_count) == offsetof(JSStackFrame, var_ref_count) + 2 &&
                   offsetof(JSStackFrame, is_strict_mode) == offsetof(JSStackFrame, var_ref_count) + 4 &&
                   offsetof(JSStackFrame, is_constructor) == offsetof(JSStackFrame, var_ref_count) + 5 &&
                   offsetof(JSStackFrame, cur_sp) == offsetof(JSStackFrame, var_ref_count) + 8, "compiled code writes them as one word");
    l->off_frame_regs = offsetof(JSStackFrame, rv_regs);
    l->off_frame_light = offsetof(JSStackFrame, rv_light);
    l->off_frame_rec = offsetof(JSStackFrame, rv_rec);
    l->off_ctx_undef = offsetof(JSContext, jit_undef);
    l->off_ctx_false = offsetof(JSContext, jit_false);
#if QJS_FIELD4
    l->off_ctx_more = offsetof(JSContext, jit_word_more);
#endif
    l->off_ctx_jitfp = offsetof(JSContext, jit_fp);
    l->off_ctx_osr = offsetof(JSContext, jit_osr);
    l->off_run_fr = offsetof(JSRegRun, fr);
    l->off_run_var_buf = offsetof(JSRegRun, var_buf);
    l->off_run_arg_buf = offsetof(JSRegRun, arg_buf);
    l->off_rt_act = offsetof(JSRuntime, jit_act);
    l->off_act_argc = offsetof(JSJitAct, argc);
    l->off_act_argv = offsetof(JSJitAct, argv);
    l->off_run_argv = offsetof(JSRegRun, argv);
    _Static_assert(sizeof(((JSRegRun *)0)->argc) == 2, "read with 16 bits");
    l->off_run_argc = offsetof(JSRegRun, argc);
    l->off_run_ctl = offsetof(JSRegRun, ctl);
    l->off_run_nctl = offsetof(JSRegRun, nctl);
    l->ctl_size = sizeof(JSRegCtl);
    l->off_ctl_kind = offsetof(JSRegCtl, kind);
    l->off_ctl_pc = offsetof(JSRegCtl, pc);
    l->ctl_iter = REG_CTL_ITER;
    l->off_str_len = 0;             /* 31 bits, and above them whether the characters are wide */
    l->str_header = sizeof(JSString);
    {
        /* `kind` is a bit field: find its place by setting it */
        union { JSString s; uint16_t h[sizeof(JSString) / 2]; } u;
        uint32_t k;

        memset(&u, 0, sizeof(u));
        u.s.kind = JS_STRING_KIND_SLICE;
        for (k = 0; k < countof(u.h) && u.h[k] == 0; k++)
            ;
        if (k == countof(u.h) || offsetof(JSStringSlice, start) != 8)
            return 0;
        l->off_str_kind = (int32_t)(2 * k);
        l->str_slice = u.h[k];
        u.s.kind = 3;
        l->str_other = u.h[k];
    }
    l->off_bc_jitnat = offsetof(JSFunctionBytecode, jit_nat);
    l->off_bc_jitany = offsetof(JSFunctionBytecode, jit_any);
    l->off_bc_nargs = offsetof(JSFunctionBytecode, arg_count);
    l->off_bc_realm = offsetof(JSFunctionBytecode, realm);
    l->cls_object = JS_CLASS_OBJECT;
    l->atom_length = JS_ATOM_length;
    l->atom_done = JS_ATOM_done;
    l->atom_value = JS_ATOM_value;
    l->cls_array = JS_CLASS_ARRAY;
    l->cls_bytecode_fn = JS_CLASS_BYTECODE_FUNCTION;
    l->cls_c_fn = JS_CLASS_C_FUNCTION;
    l->cls_proxy = JS_CLASS_PROXY;
    l->cls_dataview = JS_CLASS_DATAVIEW;
    l->off_shape_proto = offsetof(JSShape, proto);
    l->cls_ta_first = JS_CLASS_UINT8C_ARRAY;
    l->cls_ta_last = JS_CLASS_FLOAT64_ARRAY;
    memset(l->ta_kind, TA_NONE, sizeof(l->ta_kind));
#define TA(c, k) l->ta_kind[JS_CLASS_##c##_ARRAY - JS_CLASS_UINT8C_ARRAY] = k
    TA(UINT8C, TA_U8C); TA(INT8, TA_I8); TA(UINT8, TA_U8); TA(INT16, TA_I16); TA(UINT16, TA_U16); TA(INT32, TA_I32); TA(UINT32, TA_U32);
    TA(FLOAT32, TA_F32); TA(FLOAT64, TA_F64);
#undef TA
    l->p_zct_len = &rt->zct_len;
    l->p_zct_nobj = &rt->zct_nobj;
    l->p_zct_limit = &rt->zct_limit;
    {
        JSValue nan = __JS_NewFloat64(NAN);

        memcpy(&l->canon_nan, &nan, 8);
    }
#if defined(__x86_64__)
    l->has_sse41 = __builtin_cpu_supports("sse4.1") != 0;
    {
        /* Intel's processors from Skylake to Comet Lake, by their model numbers */
        uint32_t a = 0, b = 0, c = 0, d = 0, model;

        if (__get_cpuid(0, &a, &b, &c, &d) && b == 0x756e6547 && __get_cpuid(1, &a, &b, &c, &d) && (a >> 8 & 15) == 6) {
            model = (a >> 4 & 15) | (a >> 12 & 0xf0);
            l->slow_jumps = model == 0x4e || model == 0x5e || model == 0x55 || model == 0x8e || model == 0x9e || model == 0xa5 || model == 0xa6 || model == 0xae;
        }
    }
#endif
    return 1;
}

/* ---- watching ---- */

static int watch_dep(JSAotFact *g, JSJitCode *co)
{
    int i;

    for (i = g->ndep; i-- > 0;)
        if (g->dep[i] == co)
            return 1;
    if (g->ndep == g->depcap) {
        int cap = g->depcap ? g->depcap * 2 : 4;
        JSJitCode **d = js_realloc_rt(g->rt, g->dep, sizeof(d[0]) * (size_t)cap);

        if (d == NULL)
            return 0;
        g->dep = d;
        g->depcap = cap;
    }
    g->dep[g->ndep++] = co;
    return 1;
}

/* A group that says `p` has the value `v` under `atom` (JS_UNINITIALIZED: has no such property, and keeps its prototype), and nothing
   about anything else. */
static JSAotFact *watch_find(JSRuntime *rt, JSObject *p, JSAtom atom, JSValue v, int getter)
{
    JSAotFacts *F = rt->aot_facts;
    uint32_t flags = JS_IsUninitialized(v) ? QJS_AOT_FACT_PROTO : 0;
    JSAotFact *g;

    for (g = F ? *js_aot_facts_of(F, p, atom) : NULL; g != NULL; g = g->same) {
        if (g->obj == p && g->state == QJS_AOT_FACT_VALID && g->nprops == 1 && g->flags == flags && g->props[0].atom == atom &&
            g->props[0].getter == getter && js_aot_fact_same(g->props[0].val, v))
            return g;
    }
    return NULL;
}

/* From now on `co` is thrown away when `atom` of `p` stops being the plain value `v`; 0 also when it is not that value any more. */
static int watch_value(JSContext *ctx, JSJitCode *co, JSObject *p, JSAtom atom, JSValue v)
{
    JSAotFact *g;

    if (js_aot_facts_off_mask() != 0)
        return 0;
    g = watch_find(ctx->rt, p, atom, v, 0);
    if (g == NULL) {
        g = qjs_aot_fact_new(ctx, JIT_OBJVAL(p), JS_UNDEFINED, 0, &atom, 1);
        if (g == NULL)
            return 0;
        if (qjs_aot_fact_validate(ctx, g) != QJS_AOT_FACT_VALID || !js_aot_fact_same(g->props[0].val, v)) {
            qjs_aot_fact_break(ctx, g);
            return 0;
        }
        js_aot_facts_list(ctx->rt->aot_facts, g);
    }
    return watch_dep(g, co);
}

/* ... when `fn` stops being its getter (which 1) or setter (2). */
static int watch_accessor(JSContext *ctx, JSJitCode *co, JSObject *p, JSAtom atom, JSObject *fn, int which)
{
    JSAotFact *g;

    if (js_aot_facts_off_mask() != 0)
        return 0;
    g = watch_find(ctx->rt, p, atom, JIT_OBJVAL(fn), which);
    if (g == NULL) {
        g = js_aot_fact_accessor(ctx, JIT_OBJVAL(p), atom, JIT_OBJVAL(fn), which);
        if (g == NULL)
            return 0;
        js_aot_facts_list(ctx->rt->aot_facts, g);
    }
    return watch_dep(g, co);
}

/* ... when `p` gains a property `atom`, or gets another prototype. */
static int watch_link(JSContext *ctx, JSJitCode *co, JSObject *p, JSAtom atom)
{
    JSAotFact *g;
    JSObject *next = JS_SHAPE(p)->proto;

    if (js_aot_facts_off_mask() != 0 || (JO_W(p)->is_exotic && JS_CLASS(p) != JS_CLASS_ARRAY))
        return 0;
    g = watch_find(ctx->rt, p, atom, JS_UNINITIALIZED, 0);
    if (g == NULL) {
        g = qjs_aot_fact_new(ctx, JIT_OBJVAL(p), next ? JIT_OBJVAL(next) : JS_NULL, QJS_AOT_FACT_PROTO, NULL, 0);
        if (g == NULL)
            return 0;
        if (qjs_aot_fact_absent(ctx, g, atom) != 0 || qjs_aot_fact_validate(ctx, g) != QJS_AOT_FACT_VALID) {
            qjs_aot_fact_break(ctx, g);
            return 0;
        }
        js_aot_facts_list(ctx->rt->aot_facts, g);
    }
    return watch_dep(g, co);
}

/* ---- the engine's JS versions of builtins ---- */

/* The iterating methods of arrays, for being built into their caller together with the function they are given. The index loop, the holes
   and the moment the length is read are those of the builtins. `r` is an array made beforehand, as long as `this`. After those `new Promise`: `p` is
   the promise, `r` the function that resolves it, both made beforehand, and `x` is js_jit_promise_fail. And the call of an async function `f` that
   never waits: `f()` stands for its body alone with what the call was given, `p` is the promise, or null where an `await` gets the result (see
   JSAwaitedCall), and `y` is js_jit_promise_done. The last one is `new Promise` again, for
   a function that can tell whether it is given one to reject with, `j`. */
static const char js_jit_self_src[] =
    "(function(x,y){return[function(f){for(var n=this.length,i=0;i<n;i++)if(i in this)f(this[i],i,this)},"
    "function(f){for(var n=this.length,i=0;i<n;i++)if((i in this)&&f(this[i],i,this))return true;return false},"
    "function(f){for(var n=this.length,i=0;i<n;i++)if((i in this)&&!f(this[i],i,this))return false;return true},"
    "function(f){for(var n=this.length,i=0,v;i<n;i++){v=this[i];if(f(v,i,this))return v}},"
    "function(f){for(var n=this.length,i=0;i<n;i++)if(f(this[i],i,this))return i;return -1},"
    /* `k`: how many elements were taken already, 1 when the first (or last) one is `a` */
    "function(f,a,k){for(var n=this.length,r=a,i=k;i<n;i++)if(i in this)r=f(r,this[i],i,this);return r},"
    "function(f,r){for(var n=this.length,i=0;i<n;i++)if(i in this)r[i]=f(this[i],i,this);else delete r[i];return r},"
    "function(f,r){for(var n=this.length,i=0,k=0,v;i<n;i++)if(i in this){v=this[i];if(f(v,i,this))r[k++]=v}r.length=k;return r},"
    /* js_array_sort_small over a copy of the elements: the same comparisons in the same order, and nothing is stored when one throws */
    "function(f,t){var n=t.length,i=2,j,k,l,v;if(n>1){if(+f(t[1],t[0])<0){while(i<n&&+f(t[i],t[i-1])<0)i++;"
    "for(l=0,k=i-1;l<k;l++,k--){v=t[l];t[l]=t[k];t[k]=v}}else while(i<n&&!(+f(t[i],t[i-1])<0))i++;"
    "for(;i<n;i++){v=t[i];l=0;k=i;while(l<k){j=l+(k-l>>1);if(+f(v,t[j])<0)k=j;else l=j+1}for(k=i;k>l;k--)t[k]=t[k-1];t[l]=v}}"
    "for(i=0;i<n;i++)this[i]=t[i];return this},"
    "function(f,a,k){for(var i=this.length-1-k,r=a;i>=0;i--)if(i in this)r=f(r,this[i],i,this);return r},"
    "function(f){for(var i=this.length-1,v;i>=0;i--){v=this[i];if(f(v,i,this))return v}},"
    "function(f){for(var i=this.length-1;i>=0;i--)if(f(this[i],i,this))return i;return -1},"
    "function(f,p,r){try{f(r)}catch(e){x(p,r,e)}return p},"
    "function(f,p){var v;try{v=f()}catch(e){return x(p,null,e)}return y(p,v)},"
    "function(f,p,r,j){try{f(r,j)}catch(e){x(p,r,e)}return p}]})";
enum { SELF_FOREACH, SELF_SOME, SELF_EVERY, SELF_FIND, SELF_FINDINDEX, SELF_REDUCE, SELF_MAP, SELF_FILTER, SELF_SORT, SELF_REDUCERIGHT, SELF_FINDLAST, SELF_FINDLASTINDEX,
       SELF_PROMISE, SELF_ASYNC, SELF_PROMISE2, SELF_COUNT };

_Static_assert(SELF_ASYNC == JIT_SELF_ASYNC, "backtraces leave it out");

_Static_assert(SELF_COUNT == countof(((JSJit *)0)->selfs), "JSJit.selfs has a place for each");

/* A function that was not called yet, or was called a few times only, gets its instructions now. 0: it cannot. */
static int jit_whole_fn(JSContext *ctx, JSFunctionBytecode *b)
{
    if (b->is_late && js_has_baseline(b) && ((JSBaselineBlock *)b->late_block)->active != 0)
        return 0;                       /* a call of it runs the program that would be replaced */
    if (b->is_lazy &&
        (b->is_late ? js_lower_late_function(ctx, b, js_has_baseline(b) ? JS_LATE_REPLACE : JS_LATE_OPTIMIZE) : js_materialize_function_body(ctx, b)))
        JS_FreeValue(ctx, JS_GetException(ctx));
    return !b->is_lazy;
}

/* What was given to `new Promise` threw `argv[2]`: the promise argv[0] is rejected, unless its resolving function argv[1] was called before.
   Null: it is the promise of an async function. */
static JSValue js_jit_promise_fail(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSValue f, r;

    if (JS_IsNull(argv[1])) {
        if (JS_IsNull(argv[0]))
            return js_settled_promise(ctx, argv[2], true, false);
        js_promise_settle(ctx, argv[0], argv[2], true);
        return js_dup(argv[0]);
    }
    f = js_settle_function(ctx, argv[0], JS_VALUE_GET_OBJ(argv[1]));
    if (JS_IsException(f))
        return f;
#if JS_ENABLE_DEBUGGER
    const bool no_reject = ctx->rt->debug_no_reject;

    ctx->rt->debug_no_reject = true;    /* the throw was told */
#endif
    r = JS_Call(ctx, f, JS_UNDEFINED, 1, &argv[2]);
#if JS_ENABLE_DEBUGGER
    ctx->rt->debug_no_reject = no_reject;
#endif
    JS_FreeValue(ctx, f);
    return r;
}

static JSValue js_jit_promise_done(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    if (JS_IsNull(argv[0]))
        return js_settles_at_once(ctx, argv[1]) ? js_dup(argv[1]) : js_settled_promise(ctx, argv[1], false, false);
    js_promise_settle(ctx, argv[0], argv[1], false);
    return js_dup(argv[0]);
}

static void js_jit_selfs_init(JSJit *J, JSContext *ctx)
{
    JSValue arr;
    int k;

    /* they belong to one realm, the one code is compiled for now: a program may run in another than the script that started it. Realms that
       take turns do not get them made again and again. */
    if (J->ctx == ctx || J->selfs_tried >= JIT_MAX_SELFS || ctx->rt->current_exception != JS_UNINITIALIZED)
        return;
    J->selfs_tried++;
    J->selfs_made = 0;
    J->ctx = NULL;
    for (k = 0; k < SELF_COUNT; k++) {
        JS_FreeValueRT(ctx->rt, J->selfs[k]);
        J->selfs[k] = JS_UNDEFINED;
        /* saved code may have named the builtin before */
        if (JS_VALUE_GET_TAG(J->selfb[k]) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(J->selfb[k])->u.cfunc.realm == ctx)
            continue;
        JS_FreeValueRT(ctx->rt, J->selfb[k]);
        J->selfb[k] = JS_UNDEFINED;
    }
    {
#if JS_ENABLE_DEBUGGER
        /* no debugger stops in the engine's own functions */
        JSDebugTraceFunc *trace = ctx->debug_trace;

        ctx->debug_trace = NULL;
#endif
        arr = JS_Eval(ctx, js_jit_self_src, sizeof(js_jit_self_src) - 1, "<builtin>", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_STRICT);
#if JS_ENABLE_DEBUGGER
        ctx->debug_trace = trace;
#endif
    }
    if (!JS_IsException(arr)) {
        JSValue make = arr, f[2] = { JS_NewCFunction(ctx, js_jit_promise_fail, "", 3), JS_NewCFunction(ctx, js_jit_promise_done, "", 2) };

        arr = JS_IsException(f[0]) || JS_IsException(f[1]) ? JS_EXCEPTION : JS_Call(ctx, make, JS_UNDEFINED, 2, vc(f));
        JS_FreeValue(ctx, f[0]);
        JS_FreeValue(ctx, f[1]);
        JS_FreeValue(ctx, make);
    }
    if (JS_IsException(arr)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return;
    }
    for (k = 0; k < SELF_COUNT; k++) {
        JSValue v = JS_GetPropertyUint32(ctx, arr, (uint32_t)k);
        JSFunctionBytecode *b = jit_bc_of(v);
        JSJitFn *jf;

        if (b != NULL && jit_whole_fn(ctx, b) && (b->regvm_light || (k >= SELF_PROMISE && jit_framable(b))) && b->regvm_code != NULL && (jf = jit_fn(ctx->rt, b)) != NULL) {
            /* never compiled by itself; `sup` 4 tells a backtrace that there is no line to show */
            jf->state = JIT_REFUSED;
            jf->sup = 4;
            J->selfs[k] = jit_keep(ctx->rt, v);
            J->selfs_made++;
        }
        JS_FreeValue(ctx, v);
    }
    JS_FreeValue(ctx, arr);
    J->ctx = ctx;
}

/* Which of them the builtin `p` is, or -1. */
static int self_of(const JSObject *p)
{
    const void *f = (const void *)p->u.cfunc.c_function.generic;

    if (p->u.cfunc.cproto == JS_CFUNC_generic && f == (const void *)js_array_sort)
        return SELF_SORT;
    if (p->u.cfunc.cproto == JS_CFUNC_constructor && p->u.cfunc.c_function.constructor == js_promise_constructor)
        return SELF_PROMISE;
    if (p->u.cfunc.cproto != JS_CFUNC_generic_magic)
        return -1;
    if (f == (const void *)js_array_every)
        switch (p->u.cfunc.magic) {
        case special_every: return SELF_EVERY;
        case special_some: return SELF_SOME;
        case special_forEach: return SELF_FOREACH;
        case special_map: return SELF_MAP;
        case special_filter: return SELF_FILTER;
        default: return -1;
        }
    if (f == (const void *)js_array_reduce)
        return p->u.cfunc.magic == special_reduce ? SELF_REDUCE : p->u.cfunc.magic == special_reduceRight ? SELF_REDUCERIGHT : -1;
    if (f == (const void *)js_array_find)
        switch (p->u.cfunc.magic) {
        case ArrayFind: return SELF_FIND;
        case ArrayFindIndex: return SELF_FINDINDEX;
        case ArrayFindLast: return SELF_FINDLAST;
        case ArrayFindLastIndex: return SELF_FINDLASTINDEX;
        default: return -1;
        }
    return -1;
}

/* Code names the function `p`: when it is a builtin with a JS version, a backtrace shows it in the place of that one. */
static void jit_self_name(JSContext *ctx, JSObject *p)
{
    JSJit *J = ctx->rt->jit;
    int k = JS_CLASS(p) == JS_CLASS_C_FUNCTION && p->u.cfunc.realm == ctx ? self_of(p) : -1;

    if (k >= 0 && (J->ctx == ctx || J->ctx == NULL) && JS_VALUE_GET_TAG(J->selfb[k]) != JS_TAG_OBJECT)
        J->selfb[k] = jit_keep(ctx->rt, JIT_OBJVAL(p));
    if (k == SELF_PROMISE && (J->ctx == ctx || J->ctx == NULL) && JS_VALUE_GET_TAG(J->selfb[SELF_PROMISE2]) != JS_TAG_OBJECT)
        J->selfb[SELF_PROMISE2] = jit_keep(ctx->rt, JIT_OBJVAL(p));
}

/* Is there something in the function that reads what the call passed? Compiled code never calls such a function directly: every entry into its
   code comes through js_jit_call. */
static int jit_reads_args(const JSFunctionBytecode *b)
{
    const JSRegRopInfo *info = b->realm->rt->regvm_rop_info;
    const uint8_t *p = b->regvm_code, *end = p + b->regvm_len;

    for (; p < end; p += 1 + regvm_rop_wsize(info, *p))
        if (*p == ROP_rest || *p == ROP_get_arg_el || *p == ROP_apply_arguments || *p == ROP_init_ctor ||
            (*p == ROP_special_object && (p[3] == JJ_ARGUMENTS || p[3] == JJ_MAPPED_ARGUMENTS || p[3] == JJ_ARG_COUNT)))
            return 1;
    return 0;
}

/* Does the function look at how it was called: with how many arguments, or as what? */
static int jit_counts_args(const JSFunctionBytecode *b)
{
    const JSRegRopInfo *info = b->realm->rt->regvm_rop_info;
    const uint8_t *p = b->regvm_code, *end = p + b->regvm_len;

    for (; p < end; p += 1 + regvm_rop_wsize(info, *p))
        if (*p == ROP_rest || *p == ROP_get_arg_el || *p == ROP_apply_arguments || *p == ROP_init_ctor || (*p == ROP_special_object && p[3] != JJ_NULL_PROTO))
            return 1;
    return 0;
}

/* `match` and `replace` with /g start at 0 and leave 0. */
static int jit_regexp_keeps(uint64_t bc)
{
    JSValue v;
    int f;

    memcpy(&v, &bc, sizeof(v));
    f = lre_get_flags(str8(JS_VALUE_GET_STRING(v)));
    return f & LRE_FLAG_STICKY ? 2 : f & LRE_FLAG_GLOBAL ? 1 : 0;
}

/* How compiled code calls `p` with no helper in between, NK_*; 0 when it cannot, or when the helper has something shorter for it. */
static uint32_t native_of(JSContext *ctx, JSObject *p)
{
    static const uint8_t kinds[] = { [JS_CFUNC_generic] = NK_GENERIC, [JS_CFUNC_generic_magic] = NK_GENERIC_MAGIC, [JS_CFUNC_constructor_or_func] = NK_FUNC,
        [JS_CFUNC_constructor_or_func_magic] = NK_FUNC_MAGIC, [JS_CFUNC_getter] = NK_GETTER, [JS_CFUNC_getter_magic] = NK_GETTER_MAGIC,
        [JS_CFUNC_setter] = NK_SETTER, [JS_CFUNC_setter_magic] = NK_SETTER_MAGIC };
    static const uint8_t fields[] = { [JS_FIELD_BOOL] = TA_NONE, [JS_FIELD_INT8] = TA_I8, [JS_FIELD_UINT8] = TA_U8, [JS_FIELD_INT16] = TA_I16,
        [JS_FIELD_UINT16] = TA_U16, [JS_FIELD_INT32] = TA_I32, [JS_FIELD_UINT32] = TA_U32, [JS_FIELD_FLOAT32] = TA_F32, [JS_FIELD_FLOAT64] = TA_F64 };
    int k;

    if (JS_CLASS(p) != JS_CLASS_C_FUNCTION)
        return NK_CLASS | (uint32_t)JS_CLASS(p) << 16;
    if (p->u.cfunc.realm == ctx && p->u.cfunc.cproto == JS_CFUNC_field)
        return NK_FIELD | (uint32_t)fields[p->u.cfunc.magic] << 8;
    if (p->u.cfunc.realm != ctx || p->u.cfunc.cproto >= countof(kinds) || (k = kinds[p->u.cfunc.cproto]) == NK_NONE)
        return 0;
    switch (p->u.cfunc.lean_i != 0 ? p->u.cfunc.lean_i : js_lean_kind_interp(p)) {
    case JS_LEAN_CHARCODE: case JS_LEAN_ISARRAY: case JS_LEAN_FCALL: case JS_LEAN_PUSH: case JS_LEAN_POP: return 0;
    default: break;
    }
    /* a setter is given its value also where there is none */
    return (uint32_t)k | (k == NK_GETTER || k == NK_GETTER_MAGIC ? 0 : k == NK_SETTER || k == NK_SETTER_MAGIC ? 1u << 8 : (uint32_t)p->u.cfunc.length << 8);
}

/* The same for `new p()`. */
static uint32_t native_new_of(JSContext *ctx, const JSObject *p)
{
    int c = JS_CLASS(p) == JS_CLASS_C_FUNCTION ? p->u.cfunc.cproto : JS_CFUNC_generic;

    if ((c != JS_CFUNC_constructor && c != JS_CFUNC_constructor_magic && c != JS_CFUNC_constructor_or_func && c != JS_CFUNC_constructor_or_func_magic) ||
        p->u.cfunc.realm != ctx || !JS_IS_CTOR(p))
        return 0;
    return (c == JS_CFUNC_constructor || c == JS_CFUNC_constructor_or_func ? NK_NEW : NK_NEW_MAGIC) | (uint32_t)p->u.cfunc.length << 8;
}

/* The builtins the optimizer has code for. */
static int intrin_of(const JSObject *p)
{
    const void *f = (const void *)p->u.cfunc.c_function.generic;

    if (f == (const void *)js_array_constructor)
        return JI_ARRAY;
    if (f == (const void *)js_boolean_constructor)
        return JI_BOOLEAN;
    switch (p->u.cfunc.cproto) {
    case JS_CFUNC_f_f:
        return f == (const void *)js_math_floor ? JI_FLOOR : f == (const void *)js_math_ceil ? JI_CEIL : f == (const void *)js_math_trunc ? JI_TRUNC :
               f == (const void *)js_math_round ? JI_ROUND : f == (const void *)js_math_fabs ? JI_ABS : f == (const void *)js_math_sqrt ? JI_SQRT :
               JI_F1;
    case JS_CFUNC_iterator_next:
        return f == (const void *)js_generator_next && p->u.cfunc.magic == GEN_MAGIC_NEXT ? JI_GENNEXT :
               f == (const void *)js_map_iterator_next ? (p->u.cfunc.magic == 0 ? JI_MAPNEXT : JI_SETNEXT) : JI_NONE;
    case JS_CFUNC_f_f_f:
        return f == (const void *)js_math_pow ? JI_POW : JI_F2;
    case JS_CFUNC_generic:
        return f == (const void *)js_math_imul ? JI_IMUL : f == (const void *)js_string_charCodeAt ? JI_CHARCODEAT :
               f == (const void *)js_string_codePointAt ? JI_CODEPOINTAT : f == (const void *)js_string_charAt ? JI_CHARAT : f == (const void *)js_string_at ? JI_STRAT : f == (const void *)js_array_at ? JI_AT :
               f == (const void *)js_string_substring || f == (const void *)js_string_slice || f == (const void *)js_string_substr ? JI_SUBSTR :
               f == (const void *)js_string_fromCharCode ? JI_FROMCHARCODE : f == (const void *)js_math_clz32 ? JI_CLZ32 :
               f == (const void *)js_array_isArray ? JI_ISARRAY : f == (const void *)js_object_is ? JI_OBJIS : f == (const void *)js_object_assign ? JI_ASSIGN : f == (const void *)js_parseInt ? JI_PARSEINT :
               f == (const void *)js_function_call ? JI_FNCALL : f == (const void *)js_reflect_apply ? JI_REFLAPPLY : f == (const void *)js_array_concat ? JI_CONCAT : f == (const void *)js_array_indexOf || f == (const void *)js_array_includes ? JI_INDEXOF :
               f == (const void *)js_number_isInteger ? JI_ISINT : f == (const void *)js_number_isSafeInteger ? JI_ISSAFE :
               f == (const void *)js_number_isNaN ? JI_ISNAN : f == (const void *)js_number_isFinite ? JI_ISFINITE :
               f == (const void *)js_global_isNaN ? JI_GISNAN : f == (const void *)js_global_isFinite ? JI_GISFINITE :
               f == (const void *)js_object_hasOwnProperty ? JI_HASOWN : f == (const void *)js_object_hasOwn ? JI_HASOWNOF :
               f == (const void *)js_regexp_test || f == (const void *)js_regexp_exec ? JI_RERUN : JI_NONE;
    case JS_CFUNC_generic_magic:
        if (f == (const void *)js_math_min_max)
            return p->u.cfunc.magic ? JI_MAX : JI_MIN;
        if (f == (const void *)js_function_apply && p->u.cfunc.magic == 0)
            return JI_FNAPPLY;
        if (f == (const void *)js_bigint_asUintN)
            return p->u.cfunc.magic ? JI_BIGINT : JI_BIGUINT;
        if (f == (const void *)js_array_push && p->u.cfunc.magic == 0)
            return JI_PUSH;
        if (f == (const void *)js_array_pop && p->u.cfunc.magic == 0)
            return JI_POP;
        if (f == (const void *)js_array_pop)
            return JI_SHIFT;
        if (f == (const void *)js_map_get)
            return JI_MAPGET;
        if (f == (const void *)js_map_has)
            return JI_MAPHAS;
        if (f == (const void *)js_string_match && p->u.cfunc.magic == JS_ATOM_Symbol_match)
            return JI_REMATCH;
        if (f == (const void *)js_string_replace)
            return JI_REPLACE;
        if (f == (const void *)js_string_includes || f == (const void *)js_string_indexOf)
            return JI_STRHAS;
        if (f == (const void *)js_array_slice)
            return p->u.cfunc.magic ? JI_SPLICE : JI_SLICE;
        if (f == (const void *)js_dataview_getValue || f == (const void *)js_dataview_setValue) {
            int first = f == (const void *)js_dataview_getValue ? JI_DVGET - TA_I8 : JI_DVSET - TA_I8;

            switch (p->u.cfunc.magic) {
            case JS_CLASS_INT8_ARRAY: return first + TA_I8;
            case JS_CLASS_UINT8_ARRAY: return first + TA_U8;
            case JS_CLASS_INT16_ARRAY: return first + TA_I16;
            case JS_CLASS_UINT16_ARRAY: return first + TA_U16;
            case JS_CLASS_INT32_ARRAY: return first + TA_I32;
            case JS_CLASS_UINT32_ARRAY: return first + TA_U32;
            case JS_CLASS_FLOAT32_ARRAY: return first + TA_F32;
            case JS_CLASS_FLOAT64_ARRAY: return first + TA_F64;
            default: return JI_NONE;
            }
        }
        return JI_NONE;
    default:
        return JI_NONE;
    }
}

/* ---- the snapshot ---- */

/* What compiled code needs to make a plain object the way js_new_plain_object_ex does. */
static void take_nursery(JSContext *ctx, JJLayout *l)
{
    YNursery *yn = ctx->rt->nursery;
    int i;

    l->y_cls = NULL;
    if (!JS_RELAXED_LOAD(y_interp_on) || !y_mine(ctx) || !qjs_y_region())
        return;                     /* it keeps the nursery to its end; whether there is one is the same from the first compile on */
    l->y_cls = yn->cls;
    l->y_site = yn->site;
    l->y_epoch = &yn->ep48;
    l->y_cls_size = sizeof(YCls);
    l->y_site_size = sizeof(YSite);
    l->off_y_bump = offsetof(YCls, bump);
    l->off_y_end = offsetof(YCls, end);
    l->off_y_pre = offsetof(YSite, pre);
    l->off_y_made = offsetof(YSite, made);
    l->off_y_pad = offsetof(YSite, pad);
    l->objsite = ctx->rt->jit->objsite;
    l->nobjsite = countof(ctx->rt->jit->objsite);
    static_assert(Y_CLS_CELL == JJ_CLS_CELL, "the cells of captured variables");
    static_assert(Y_NCLS == JJ_NURSERY_CLASSES && Y_CLS_WIDE == JJ_CLS_WIDE, "the compiler knows every size class of the nursery");
    for (i = 0; i <= JS_OBJ_LEARNED_INLINE_MAX; i++)
        assert(jj_next_size(i, i + 1) == js_prop_next_size(i, i + 1));
    for (i = 0; i < Y_NCLS; i++) {
        l->y_stride[i] = yn->cls[i].ready ? yn->cls[i].stride : 0;
        l->y_head[i] = yn->cls[i].hdrw - ((uint64_t)1 << 32);     /* nobody owns it: a register names it */
    }
    for (i = 0; i < 4; i++) {
        uint32_t c = i < 3 ? 13 + (uint32_t)i : Y_CLS_CELL, bsi;

        if (yn->cls[c].ready)
            continue;
        bsi = (uint32_t)arena_get_size_index(sizeof(JSMallocBlockHeader) + (i < 3 ? sizeof(JSObject) + (4 + 4 * i) * 8 : sizeof(JSVarRef)));
        l->y_stride[c] = arena_block_sizes[bsi];
        l->y_head[c] = (uint64_t)Y_CHUNK_IDX | (uint64_t)bsi << 16 | (i < 3 ? JS_PLAIN_GCBYTE() : jit_cell_gcbyte()) << 24 | (uint64_t)Y_RCB << 32;
    }
    if (y_gate_want)
        l->y_stride[Y_CLS_CELL] = 0;
    /* what a class not used yet will have, so that code does not depend on what ran before */
    static_assert(JJ_PLAIN_ROOM_MAX == JS_OBJ_LEARNED_INLINE_MAX, "the room an object is given at most");
    static_assert(JJ_ARRAY_EMPTY == JS_YARR_EMPTY, "the room of an empty array");
    for (i = 1; i <= JJ_PLAIN_ROOM_MAX; i++) {
        uint32_t c = y_plain_cls(i), bsi = JS_RELAXED_LOAD(js_plain_obj_bsi[y_plain_cap(i)]);

        if (yn->cls[c].ready || bsi >= JS_ARENA_BLOCK_SIZE_COUNT)
            continue;
        l->y_stride[c] = arena_block_sizes[bsi];
        l->y_head[c] = (uint64_t)Y_CHUNK_IDX | (uint64_t)bsi << 16 | (uint64_t)JS_PLAIN_GCBYTE() << 24 | (uint64_t)Y_RCB << 32;
    }
    for (i = 1; i <= JS_YARR_MAX; i++) {
        uint32_t c = 4 + (uint32_t)i, bsi;

        if (yn->cls[c].ready)
            continue;
        bsi = (uint32_t)arena_get_size_index(sizeof(JSMallocBlockHeader) + ((sizeof(JSObject) + (1 + (size_t)i) * sizeof(JSValue) + JS_ARENA_ALIGN - 1) & ~(size_t)(JS_ARENA_ALIGN - 1)));
        l->y_stride[c] = arena_block_sizes[bsi];
        l->y_head[c] = (uint64_t)Y_CHUNK_IDX | (uint64_t)bsi << 16 | (uint64_t)JS_PLAIN_GCBYTE() << 24 | (uint64_t)Y_RCB << 32;
    }
    {
#if QJS_HEAD8
        JSObjHead h = { .word = JS_HEAD_OBJECT };
        JSVarRef r;

        for (i = 0; i < Y_NCLS; i++)
            if (i != Y_CLS_CELL)
                l->y_head[i] = (uint64_t)Y_RCB << 32 | JS_HEAD_OBJECT;
        l->y_word = 0;
        l->y_room_shift = -1;
        l->off_flagword = 0;
        memset(&r, 0, sizeof(r));
        r.is_detached = 1;
        r.y_kind = 0x80;
        l->y_var_word = 0;
        memcpy(&l->y_var_word, &r, 8);
        h.is_exotic = h.fast_array = 1;
        l->y_arr_word = h.word;
        l->arr_head = h.word | (uint32_t)(uintptr_t)ctx->array_shape;
#else
        /* the flags lie in one word with the class, in bit-fields: read off an object */
        JSObject o, z;
        uint64_t a = 0, b = 0;

        memset(&o, 0, sizeof(o));
        o.extensible = true;
        JS_SET_CLASS(&o, JS_CLASS_OBJECT);
        JS_SET_ARR_KIND(&o, 0x80);
        z = o;
        JS_SET_ROOM(&z, 1);
        memcpy(&a, &o, offsetof(JSObject, shape_));
        memcpy(&b, &z, offsetof(JSObject, shape_));
        l->y_word = a;
        l->y_room_shift = QJS_SMALL_HEAD ? -1 : ctz64(a ^ b);
        l->off_flagword = 0;
        l->y_arr_word = 0;
        {
            JSVarRef r;

            memset(&r, 0, sizeof(r));
            r.is_detached = 1;
            r.y_kind = 0x80;
            memcpy(&l->y_var_word, &r, 8);
        }
        js_young_array_flags(&o, 1);
        memcpy(&l->y_arr_word, &o, offsetof(JSObject, shape_));
#endif
    }
}

/* The room for an object that compiled code makes with its fields at once: what one that starts empty would get, if that is more. */
static uint32_t jit_shape_want(JSShape *sh)
{
    uint32_t a = JS_WANT(sh), b = JS_WANT(js_shape_root(sh));

    return a > b ? a : b;
}

/*
 * A compile takes along many functions that it may build in, the same ones again and again, and asks for a few kinds of instructions in each.
 * Where those are does not change: it is found once. at[first[k]] to at[first[k + 1] - 1] are the addresses of kind k, in order.
 */
enum { JA_ATOM, JA_GLOBAL, JA_CALL, JA_FIELD, JA_KINDS };     /* constants that are atoms; globals; calls; fields with a name */
struct JSJitAt {
    uint32_t first[JA_KINDS + 1];
    uint32_t at[];
};

static int jit_at_kind(int op)
{
    switch (regvm_rop_canonical(op)) {
    case ROP_load_const: case ROP_binary_cpool:
        return JA_ATOM;
    case ROP_put_global: case ROP_get_global:
        return JA_GLOBAL;
    case ROP_call: case ROP_call_method: case ROP_construct: case ROP_tail_call: case ROP_tail_call_method: case ROP_apply_arguments: case ROP_init_fields:
    case ROP_apply: case ROP_init_ctor:
        return JA_CALL;
    case ROP_put_field: case ROP_put_field_xfer: case ROP_put_field_cn: case ROP_put_field2: case ROP_put_field3: case ROP_get_field: case ROP_get_field2:
    case ROP_get_this_field: case ROP_get_this_field2: case ROP_get_local_field: case ROP_get_arg_field: case ROP_get_local_field_0:
    case ROP_get_local_field_1: case ROP_get_local_field_2: case ROP_get_local_field_3: case ROP_get_field_chain:
        return JA_FIELD;
    default:
        return JA_KINDS;
    }
}

/* NULL: no memory. */
static const struct JSJitAt *jit_at_of(JSRuntime *rt, const JJLayout *lay, JSFunctionBytecode *b)
{
    uint32_t n[JA_KINDS + 1] = { 0 }, pc, k, len = (uint32_t)b->regvm_len;
    struct JSJitAt *l = b->jit_at;
    int pass;

    if (l != NULL)
        return l;
    for (pass = 0; pass < 2; pass++) {
        for (pc = 0; pc < len && lay->opsize[b->regvm_code[pc]] != 0; pc += lay->opsize[b->regvm_code[pc]]) {
            k = (uint32_t)jit_at_kind(b->regvm_code[pc]);
            if (k == JA_KINDS)
                continue;
            if (k == JA_ATOM) {
                JIns s;

                if (jj_decode(lay, b->regvm_code, len, pc, &s) < 0 || s.v[regvm_rop_canonical(b->regvm_code[pc]) == ROP_load_const ? 1 : 3] != REG_CONST_ATOM)
                    continue;
            }
            if (pass == 0)
                n[k]++;
            else
                l->at[n[k]++] = pc;
        }
        if (pass == 0) {
            uint32_t sum = 0, c;

            for (k = 0; k < JA_KINDS; k++)
                sum += n[k];
            if ((l = js_malloc_rt(rt, sizeof(*l) + sum * sizeof(l->at[0]))) == NULL)
                return NULL;
            for (k = 0, sum = 0; k < JA_KINDS; k++) {
                c = n[k];
                l->first[k] = n[k] = sum;
                sum += c;
            }
            l->first[JA_KINDS] = sum;
        }
    }
    return b->jit_at = l;
}

/* `pc` goes over the instructions of kind `kind`. `l` is a list, `k` a counter. */
#define JA_EACH(l, kind, k, pc) for (k = (l)->first[kind]; k < (l)->first[(kind) + 1] && ((pc) = (l)->at[k], 1); k++)

static inline uint32_t jit_shape_hash(const void *sh) { return (uint32_t)(((uintptr_t)sh >> 4) * 0x9E3779B97F4A7C15ull >> 56); }

/* The number of a function that was taken, or -1. */
static int32_t jit_taken(const JSJitJob *job, const void *b)
{
    uint32_t i;

    for (i = 0; i < job->in.nfns; i++)
        if (job->fnb[i] == b)
            return (int32_t)i;
    return -1;
}

static int32_t take_shape(JSContext *ctx, JSJitJob *job, JSShape *sh)
{
    JJInput *in = &job->in;
    JSJitRefs *r = &job->co->refs;
    JJShape *s;
    uint32_t i, h = jit_shape_hash(sh);

    /* the shape of one object alone is changed in place, so its address says nothing */
    if (sh == NULL || !sh->is_hashed)
        return -1;
    if (in->nshapes == 0)
        memset(job->shape_at, 0, sizeof(job->shape_at));
    for (i = job->shape_at[h]; i != 0; i = in->shapes[i - 1].next)
        if (in->shapes[i - 1].sh == sh)
            return (int32_t)(i - 1);
    if (in->nshapes == in->shapecap) {
        uint32_t cap = in->shapecap ? in->shapecap * 2 : 64;

        s = jj_alloc_raw(&in->arena, cap * sizeof(*s));
        if (s == NULL)
            return -1;
        if (in->nshapes)
            memcpy(s, in->shapes, in->nshapes * sizeof(*s));
        in->shapes = s;
        in->shapecap = cap;
    }
    if (!jit_room(ctx->rt, &r->sh, sizeof(r->sh[0]), &r->csh, r->nsh + 1))
        return -1;
    r->sh[r->nsh++] = js_dup_shape(sh);
    s = &in->shapes[in->nshapes];
    memset(s, 0, sizeof(*s));
    s->sh = sh;
    s->proto = sh->proto;
    s->nprops = (uint32_t)sh->prop_count;
    s->psize = (uint32_t)sh->prop_size;
    s->at = jit_slot_off(sh, 0);
    s->want = (uint8_t)jit_shape_want(sh);
    s->ysite = (uint16_t)qjs_y_site_assign(ctx->rt->nursery, sh);
    s->next = job->shape_at[h];
    job->shape_at[h] = in->nshapes + 1;
    return (int32_t)in->nshapes++;
}

/* The only function object of `b`, which the code being made will hold. Code that cannot be made again keeps it when there are more. */
static JSObject *jit_take_lone(const JSJit *J, JSFunctionBytecode *b)
{
    if (!im_only(J))
        b->jit_lone = 1;
    return b->jit_self;
}

/* Direct calls go through the callee's own entry: give it one that works before there is code. */
static int jit_direct(JSJit *J, JSFunctionBytecode *b, JSContext *realm)
{
    if (b->realm != realm || !js_jit_light(b) || b->jit_light == 3 || b->is_lazy || b->regvm_code == NULL || b->func_kind != JS_FUNC_NORMAL ||
        b->arg_count > JJ_MAX_CALL_ARGS || jit_class_ctor(realm->rt, b))
        return 0;
    if (b->jit_nat == NULL)
        b->jit_nat = J->call_stub;
    return 1;
}

/* May compiled code make the instance itself and call the constructor `b` with it? 2: its result is never an object, so the instance is what
   `new` gives. Plus 4: it looks at new.target, which its code takes for the function itself. */
static int jit_makes(JSJit *J, JSFunctionBytecode *b, JSContext *realm)
{
    const uint8_t *p = b->regvm_code, *end, *size = J->lay.opsize;
    int cls, r = 2;

    if (b->is_derived_class_constructor || p == NULL || b->regvm_len > 4096 || jit_fn(realm->rt, b) == NULL)
        return 0;
    end = p + b->regvm_len;
    cls = b->jit->ctor;
    if (!cls && !jit_direct(J, b, realm))
        return 0;
    if (cls && (b->realm != realm || !js_jit_light(b) || b->jit_light == 3 || b->is_lazy || b->func_kind != JS_FUNC_NORMAL ||
                b->arg_count > JJ_MAX_CALL_ARGS))
        return 0;
    for (; p < end; p += size[*p]) {
        if (size[*p] == 0)
            return 0;
        if (*p == ROP_return || *p == ROP_tail_call || *p == ROP_tail_call_method)
            r = (r & 4) | 1;
        else if (*p == ROP_special_object && !cls && p[3] != JJ_NULL_PROTO)
            return 0;               /* it may ask whether it was called by `new` */
        else if (*p == ROP_special_object && p[3] == JJ_NEW_TARGET)
            r |= 4;
    }
    if (cls && b->jit_nat == NULL)
        b->jit_nat = J->ctor_stub;
    return r;
}

/* The strings of the atoms that instructions name as values: the builder runs beside the program and cannot look them up. */
static void take_atoms(JSRuntime *rt, JSJitJob *job, JJFn *fn)
{
    const JJLayout *lay = &job->lay;
    const struct JSJitAt *l = fn->at;
    uint32_t pc, k, n = l->first[JA_ATOM + 1] - l->first[JA_ATOM];
    JJAtomV *t;

    if (n == 0 || (t = jj_alloc_raw(&job->in.arena, n * sizeof(JJAtomV))) == NULL)
        return;
    n = 0;
    JA_EACH(l, JA_ATOM, k, pc) {
        uint32_t atom;
        JSValue v;
        JIns s;

        if (jj_decode(lay, fn->code, fn->len, pc, &s) < 0)
            break;
        atom = (uint32_t)s.v[regvm_rop_canonical(fn->code[pc]) == ROP_load_const ? 2 : 4];
        if (__JS_AtomIsTaggedInt(atom) || rt->atom_array[atom]->atom_type != JS_ATOM_TYPE_STRING)
            continue;
        v = JS_MKPTR(JS_TAG_STRING, rt->atom_array[atom]);
        t[n].pc = pc;
        memcpy(&t[n++].v, &v, 8);
    }
    if (n == 0)
        return;
    fn->atomv = t;
    fn->natomv = n;
}

/* What the compiler has to know about a function's kind. */
static uint32_t jit_fn_flags(JSContext *ctx, JSFunctionBytecode *b, int self)
{
    return (b->is_strict_mode ? JFN_STRICT : 0) | (jit_class_ctor(ctx->rt, b) ? JFN_CTOR : 0) | (b->is_derived_class_constructor ? JFN_DERIVED : 0) |
           (js_jit_light(b) ? JFN_LIGHT : 0) | (jit_framable(b) ? JFN_FRAME : 0) | (self ? JFN_SELF : 0) | (b->func_kind != JS_FUNC_NORMAL ? JFN_GEN : 0) | (b->func_kind == JS_FUNC_ASYNC ? JFN_ASYNC : 0) | (jit_direct(ctx->rt->jit, b, ctx) ? JFN_DIRECT : 0);
}

/* The number of a function in the snapshot, entering it if it may be built into its caller; -1 when not. */
/* self: 1, the engine's JS version of a builtin; 2, a constructor called by `new`. */
static int32_t take_fn(JSContext *ctx, JSJitJob *job, JSFunctionBytecode *b, int self)
{
    JJInput *in = &job->in;
    const struct JSJitAt *at;
    JJFn *fn;
    int32_t i = jit_taken(job, b);
    uint8_t *code;

    if (i >= 0)
        return i;
    if (in->nfns == JJ_MAX_FNS)
        return -1;
    if (in->nfns != 0) {
        if (b->has_stops || b->realm != ctx || b->is_lazy || b->regvm_code == NULL || b->regvm_len > (self == 1 ? JJ_INL_SELF : b->jit != NULL && b->jit->watched ? JJ_INL_WATCHED : self == 2 ? JJ_INL_CTOR : JJ_INL_MAX) || (!js_jit_light(b) && !jit_framable(b)) ||
            (b->func_kind != JS_FUNC_NORMAL && (b->func_kind != JS_FUNC_ASYNC || !jit_gen_plain(b))) || b->arg_count > JJ_MAX_CALL_ARGS ||
            job->bytes > 10 * JJ_INL_TOTAL)
            return -1;
    }
    if (!jit_ref(ctx->rt, &job->co->refs, JIT_BCVAL(b)))
        return -1;
    if ((at = jit_at_of(ctx->rt, &job->lay, b)) == NULL)
        return -1;
    code = jj_alloc_raw(&in->arena, (size_t)b->regvm_len + 8);
    if (code == NULL)
        return -1;
    memcpy(code, b->regvm_code, (size_t)b->regvm_len);
    memset(code + b->regvm_len, 0, 8);
    job->bytes += (uint32_t)b->regvm_len;
    fn = &in->fns[in->nfns];
    memset(fn, 0, sizeof(*fn));
    fn->b = job->fnb[in->nfns] = b;
    fn->at = at;
    fn->code = code;
    fn->len = (uint32_t)b->regvm_len;
    fn->nregs = (uint32_t)b->regvm_reg_count;
    fn->nargs = b->arg_count;
    fn->nvars = b->var_count;
    fn->nsites = b->regvm_pic_count;
    take_atoms(ctx->rt, job, fn);
    fn->npool = (uint32_t)b->cpool_count;
    fn->ncells = (uint32_t)b->closure_var_count;
    fn->flags = jit_fn_flags(ctx, b, self == 1);
    /* nothing was recorded, or code made on the assumption failed too often: what is not known then does not mean that it never ran */
    if ((b->jit != NULL && b->jit->ninval >= JIT_WARY) || b->jit == NULL || !b->jit->watched || (in->nfns != 0 && b->jit->seen < b->jit->nins && JIT_IS_PROF(b->jit->state) && b->jit->ninval == 0 && b->jit->ncold == 0)) {
        fn->flags |= JFN_AOT;
        /* a getter that only reads is not called by the interpreter: watching it never ends, and what it reads is noted where it is asked for */
        if (!self && (b->jit == NULL || b->jit->ninval < JIT_WARY) && !regvm_trivial_getter(ctx->rt, b))
            job->co->early = JIT_EARLY;
    }
    return (int32_t)in->nfns++;
}

static int prop_atom(const JSShape *sh, uint32_t off, JSAtom *atom)
{
    uint32_t i = off / (uint32_t)sizeof(JSProperty);
    const JSShapeProperty *prs;

    if (i >= (uint32_t)sh->prop_count)
        return 0;
    prs = &get_shape_prop((JSShape *)sh)[i];
    *atom = prs->atom;
    return prs->atom != JS_ATOM_NULL && !(prs->flags & JS_PROP_TMASK);
}

/* Globals are read and written where they are, and those who go through the global object would not know: they ask the engine. */
static int jit_is_global(JSContext *ctx, const JSShape *sh)
{
    return sh != NULL && (sh == JS_SHAPE(JS_VALUE_GET_OBJ(ctx->global_obj)) || sh == JS_SHAPE(JS_VALUE_GET_OBJ(ctx->global_var_obj)));
}

/* With QJS_HEAD8, whether objects of the shape may be ones that cannot be extended: sealed and frozen ones share shapes, any other that cannot
   be extended has its own, which is never taken into code. */
static bool jit_sealed(JSShape *sh)
{
    JSShapeProperty *pr = get_shape_prop(sh);
    int i;

    for (i = 0; i < sh->prop_count; i++)
        if (pr[i].flags & JS_PROP_CONFIGURABLE)
            return false;
    return QJS_HEAD8 && sh->prop_count != 0;
}

/* One entry of an inline cache, as far as it is still right. */
static int take_way(JSContext *ctx, JSJitJob *job, JSFunctionBytecode *b, uint32_t i, JJPicWay *w)
{
    const JSRegPIC *e = &b->regvm_pic[i];
    uint32_t nw = (uint32_t)REGVM_PIC_WAYS * b->regvm_pic_count;
    JSJitCode *co = job->co;
    JSObject *h, *mid = NULL;
    JSValue v;
    JSAtom atom;

    memset(w, 0, sizeof(*w));
    w->shape = w->hshape = w->mshape = -1;
    if (e->kind == REG_PIC_EMPTY || e->kind == REG_PIC_GLOBAL || e->shape == NULL)
        return 0;
    if (jit_is_global(ctx, e->shape))
        return 0;
    if (js_shape_retired(e->shape) || (REGVM_PIC_HOLDERS(b)[i] != NULL && js_shape_retired(REGVM_PIC_HOLDERS(b)[i]))) {
        regvm_pic_drop(ctx->rt, b, (uint32_t)i);
        return 0;
    }
    w->kind = (uint8_t)e->kind;
    w->off = e->slot_off;
    switch (REG_PIC_KIND(e)) {
    case REG_PIC_OWN: case REG_PIC_OWN_W:
        w->off = jit_slot_off(e->shape, JS_SLOT_NO(e->shape, e->slot_off));
        break;
    case REG_PIC_ADD_W:
        if (e->misses != (uint16_t)ctx->rt->ic_put_epoch || jit_sealed(e->shape))
            return 0;
        w->off = jit_slot_off(REGVM_PIC_HOLDERS(b)[i], e->slot_off / (uint32_t)sizeof(JSProperty));
        w->hshape = take_shape(ctx, job, REGVM_PIC_HOLDERS(b)[i]);
        break;
    case REG_PIC_PROTO: case REG_PIC_PROTO2:
        h = e->shape->proto;
        if (e->kind == REG_PIC_PROTO2) {
            mid = h;
            if (mid == NULL || JS_SHAPE(mid) != REGVM_PIC_HOLDERS(b)[nw + i])
                return 0;
            h = JS_SHAPE(mid)->proto;
        }
        if (h == NULL || JS_SHAPE(h) != REGVM_PIC_HOLDERS(b)[i] || jit_is_global(ctx, JS_SHAPE(h)) || !prop_atom(JS_SHAPE(h), e->slot_off, &atom))
            return 0;
        v = *(JSValue *)((uint8_t *)JS_PROPS(h) + e->slot_off);
        w->off = jit_slot_off(JS_SHAPE(h), e->slot_off / (uint32_t)sizeof(JSProperty));
        if (!jit_ref(ctx->rt, &co->refs, JIT_OBJVAL(h)) || (mid != NULL && !jit_ref(ctx->rt, &co->refs, JIT_OBJVAL(mid))))
            return 0;
        w->holder = h;
        w->atom = atom;
        w->mid = mid;
        w->hshape = take_shape(ctx, job, JS_SHAPE(h));
        if (mid != NULL)
            w->mshape = take_shape(ctx, job, JS_SHAPE(mid));
        /* a method: its identity is worth more than its value, and it hardly ever changes. One that does is read each time. */
        if (ctx->rt->jit->flips[JIT_FLIP(h, atom)] < JIT_FLIPS_MAX && JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT &&
            (JS_CLASS(JS_VALUE_GET_OBJ(v)) == JS_CLASS_BYTECODE_FUNCTION || JS_CLASS(JS_VALUE_GET_OBJ(v)) == JS_CLASS_C_FUNCTION) &&
            jit_ref(ctx->rt, &co->refs, v) && watch_value(ctx, co, h, atom, v) && (mid == NULL || watch_link(ctx, co, mid, atom))) {
            JSFunctionBytecode *fb = jit_bc_of(v);

            w->watched = 1;
            memcpy(&w->val, &v, 8);
            if (fb != NULL) {
                w->valbc = fb;
                take_fn(ctx, job, fb, 0);
            }
        }
        break;
    default:
        return 0;
    }
    if (w->off == JJ_NOWHERE)
        return 0;
    w->shape = take_shape(ctx, job, e->shape);
    return w->shape >= 0;
}

/* The getters that the compiler has code of its own for. */
enum { JIT_NG_NONE, JIT_NG_VIEWLEN, JIT_NG_BUFLEN, JIT_NG_TALEN };
static int jit_native_getter(const JSObject *f)
{
    const void *c = JS_CLASS(f) == JS_CLASS_C_FUNCTION ? (const void *)f->u.cfunc.c_function.generic : NULL;

    return c == NULL ? JIT_NG_NONE : c == (const void *)js_dataview_get_byteLength ? JIT_NG_VIEWLEN : c == (const void *)js_array_buffer_get_byteLength ? JIT_NG_BUFLEN :
           c == (const void *)js_typed_array_get_length ? JIT_NG_TALEN : JIT_NG_NONE;
}

/* The function a read finds: a getter, or a method. */
static void take_getter(JSContext *ctx, JSJitJob *job, JSObject *f, JJPicWay *w)
{
    JSValue v = JIT_OBJVAL(f);
    JSFunctionBytecode *fb = jit_bc_of(v);

    memcpy(&w->val, &v, 8);
    w->valbc = fb;
    if (fb != NULL)
        take_fn(ctx, job, fb, 0);
    else if ((w->kind == JP_GETTER || w->kind == JP_SETTER) && JS_CLASS(f) == JS_CLASS_C_FUNCTION)
        w->nat = native_of(ctx, f), w->field = f->u.cfunc.cproto == JS_CFUNC_field ? (uint32_t)(uintptr_t)f->u.cfunc.c_function.generic : 0;
    if (w->kind == JP_GETTER && fb == NULL && JS_CLASS(f) == JS_CLASS_C_FUNCTION && f->u.cfunc.realm == ctx) {
        int c = jit_native_getter(f);

        if (c == JIT_NG_VIEWLEN)
            w->nat = NK_VIEWLEN;
        else if (c == JIT_NG_BUFLEN && !(QJS_EMBED && f->u.cfunc.magic == JS_CLASS_SHARED_ARRAY_BUFFER))     /* a detached buffer has the length 0 */
            w->nat = NK_FIELD | TA_I32 << 8, w->field = (uint32_t)f->u.cfunc.magic << 16 | (uint32_t)offsetof(JSArrayBuffer, byte_length);
    }
}

/* `super.name` asked of the object `g->holder`: what that or one of its prototypes has. */
static int take_super(JSContext *ctx, JSJitJob *job, const JSJitGet *g, JJPicWay *w)
{
    JSRuntime *rt = ctx->rt;
    JSShapeProperty *prs;
    JSPlace pr;
    JSObject *q, *f;
    int n = 0;

    memset(w, 0, sizeof(*w));
    w->hshape = w->mshape = w->shape = -1;
    w->atom = g->atom;
    w->holder = g->holder;
    w->watched = 1;
    for (q = g->holder; ; q = JS_SHAPE(q)->proto) {
        if (q == NULL || JO_W(q)->is_exotic || ++n > JIT_CHAIN || !jit_ref(rt, &job->co->refs, JIT_OBJVAL(q)))
            return 0;
        prs = find_own_property(&pr, q, g->atom);
        if (prs != NULL)
            break;
        if (!watch_link(ctx, job->co, q, g->atom))
            return 0;
    }
    if ((prs->flags & JS_PROP_TMASK) == JS_PROP_GETSET && (f = JS_PR_GS(js_place_wide(pr)).getter) != NULL) {
        if (!jit_ref(rt, &job->co->refs, JIT_OBJVAL(f)) || !watch_accessor(ctx, job->co, q, g->atom, f, 1))
            return 0;
        w->kind = JP_GETTER;
        take_getter(ctx, job, f, w);
        return 1;
    }
    if ((prs->flags & JS_PROP_TMASK) || rt->jit->flips[JIT_FLIP(q, g->atom)] >= JIT_FLIPS_MAX || !jit_ref(rt, &job->co->refs, js_place_get(pr)) ||
        !watch_value(ctx, job->co, q, g->atom, js_place_get(pr)))
        return 0;
    w->kind = JP_OBJ;
    jit_bits(&w->val, js_place_get(pr));
    w->valbc = jit_bc_of(js_place_get(pr));
    return 1;
}

/* The method, getter or setter that `g` found in its holder may have been replaced since: the one that is there now, or NULL when there is none, or
   when methods there are replaced again and again. */
static JSObject *noted_function(JSContext *ctx, const JSJitGet *g)
{
    JSPlace pr;
    JSShapeProperty *prs = find_own_property(&pr, g->holder, g->atom);
    int class_id;

    if (prs == NULL)
        return NULL;
    if (!g->value)
        return (prs->flags & JS_PROP_TMASK) != JS_PROP_GETSET ? NULL : g->put ? JS_PR_GS(js_place_wide(pr)).setter : JS_PR_GS(js_place_wide(pr)).getter;
    if ((prs->flags & JS_PROP_TMASK) || JS_VALUE_GET_TAG(js_place_get(pr)) != JS_TAG_OBJECT || ctx->rt->jit->flips[JIT_FLIP(g->holder, g->atom)] >= JIT_FLIPS_MAX)
        return NULL;
    class_id = JS_CLASS(JS_VALUE_GET_OBJ(js_place_get(pr)));
    return class_id == JS_CLASS_BYTECODE_FUNCTION || class_id == JS_CLASS_C_FUNCTION ? JS_VALUE_GET_OBJ(js_place_get(pr)) : NULL;
}

/* A getter on the prototype chain, or a name that no object of the chain has. */
static int take_get(JSContext *ctx, JSJitJob *job, const JSJitGet *g, JJPicWay *w)
{
    JSObject *q, *f;
    int n = 0;

    memset(w, 0, sizeof(*w));
    w->hshape = w->mshape = w->shape = -1;
    w->atom = g->atom;
    if (g->value == 4) {
        if (!jit_ref(ctx->rt, &job->co->refs, JIT_OBJVAL(g->holder)) || !jit_ref(ctx->rt, &job->co->refs, JIT_OBJVAL(g->getter)) ||
            !watch_accessor(ctx, job->co, g->holder, g->atom, g->getter, 1))
            return 0;
        w->kind = JP_GETTER;
        w->holder = g->holder;
        w->own = w->watched = 1;
        take_getter(ctx, job, g->getter, w);
        return 1;
    }
    if (g->shape == NULL) {
        JSPlace pr;
        JSShapeProperty *prs = find_own_property(&pr, g->holder, g->atom);

        if (prs == NULL || (prs->flags & JS_PROP_TMASK) || !jit_ref(ctx->rt, &job->co->refs, js_place_get(pr)) ||
            ctx->rt->jit->flips[JIT_FLIP(g->holder, g->atom)] >= JIT_FLIPS_MAX ||       /* one that is replaced again and again is read each time */
            (g->value == 3 && !jit_ref(ctx->rt, &job->co->refs, JIT_OBJVAL(g->holder))) ||
            !watch_value(ctx, job->co, g->holder, g->atom, js_place_get(pr)))
            return 0;
        w->kind = g->value == 3 ? JP_OBJ : g->holder == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_STRING]) ? JP_STR : JP_NUM;
        w->holder = g->holder;
        w->watched = 1;
        jit_bits(&w->val, js_place_get(pr));
        w->valbc = jit_bc_of(js_place_get(pr));
        return 1;
    }
    w->shape = take_shape(ctx, job, g->shape);
    if (w->shape < 0)
        return 0;
    if (g->own == 2) {
        const JSShapeProperty *prs = get_shape_prop(g->shape);
        JSFunctionBytecode *fb = jit_bc_of(JIT_OBJVAL(g->getter));
        uint32_t i;

        for (i = 0; i < (uint32_t)g->shape->prop_count && prs[i].atom != g->atom; i++)
            ;
        if (fb == NULL || i == (uint32_t)g->shape->prop_count || (prs[i].flags & JS_PROP_TMASK) != JS_PROP_GETSET || !jit_ref(ctx->rt, &job->co->refs, JIT_BCVAL(fb)))
            return 0;
        w->kind = g->put ? JP_SET_OWN : JP_GET_OWN;
        w->off = jit_slot_off(g->shape, i);
        if (w->off == JJ_NOWHERE)
            return 0;
        w->valbc = fb;
        take_fn(ctx, job, fb, 0);
        return 1;
    }
    w->own = g->own;
    if (g->value == 2) {
        const JSShapeProperty *prs = get_shape_prop(g->shape);
        uint32_t i;

        for (i = 0; i < (uint32_t)g->shape->prop_count && prs[i].atom != g->atom; i++)
            ;
        if (i == (uint32_t)g->shape->prop_count || (prs[i].flags & (JS_PROP_TMASK | JS_PROP_LENGTH)) || jit_is_global(ctx, g->shape))
            return 0;
        w->own = 0;
        w->kind = JP_OWN;
        w->off = jit_slot_off(g->shape, i);
        return w->off != JJ_NOWHERE;
    }
    for (q = g->own ? g->holder : g->shape->proto; q != g->holder; q = JS_SHAPE(q)->proto)
        if (q == NULL || ++n > JIT_CHAIN || !jit_ref(ctx->rt, &job->co->refs, JIT_OBJVAL(q)) || !watch_link(ctx, job->co, q, g->atom))
            return 0;               /* the receiver's own getter is not on its chain */
    if (g->holder == NULL) {
        w->kind = JP_ABSENT;
        return 1;
    }
    f = noted_function(ctx, g);
    if (f == NULL || !jit_ref(ctx->rt, &job->co->refs, JIT_OBJVAL(f)) ||
        !(g->value ? watch_value(ctx, job->co, g->holder, g->atom, JIT_OBJVAL(f)) : watch_accessor(ctx, job->co, g->holder, g->atom, f, g->put ? 2 : 1)))
        return 0;
    w->kind = g->put ? JP_SETTER : g->value ? JP_PROTO : JP_GETTER;
    w->holder = g->holder;
    w->watched = 1;
    take_getter(ctx, job, f, w);
    if (w->kind == JP_GETTER && jit_native_getter(f) == JIT_NG_TALEN && f->u.cfunc.realm == ctx) {
        /* the class of the typed arrays with this shape is that whose prototype comes first; the code makes sure of it */
        for (q = g->shape->proto; q != NULL && w->nat != NK_TALEN; q = JS_SHAPE(q)->proto)
            for (n = 0; n <= JS_CLASS_FLOAT64_ARRAY - JS_CLASS_UINT8C_ARRAY; n++)
                if (JS_VALUE_GET_TAG(ctx->class_proto[JS_CLASS_UINT8C_ARRAY + n]) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_UINT8C_ARRAY + n]) == q) {
                    w->nat = NK_TALEN | (uint32_t)n << 8;
                    return 1;
                }
    }
    return 1;
}

/* One more way for the place `t`: what `g` says, of a receiver that is told by its shape. */
static void take_noted(JSContext *ctx, JSJitJob *job, JJSite *t, const JSJitGet *g)
{
    JJPicWay one;
    uint32_t j;

    if (g->value) {
        /* it may have come into the cache since */
        if (!take_get(ctx, job, g, &one))
            return;
        for (j = 0; j < t->n && t->w[j].shape != one.shape; j++)
            ;
        if (j < t->n)
            return;
        if (t->n == countof(t->w))
            t->mega = 1;
        else
            t->w[t->n++] = one;
    } else if (t->n == countof(t->w)) {
        for (j = 0; j < t->n && t->w[j].kind == (g->put ? JP_SETTER : JP_GETTER) && !t->w[j].own && t->w[j].val == t->w[0].val; j++)
            ;
        if (j == t->n && t->nmore < countof(t->more) && take_get(ctx, job, g, &one) && one.kind == t->w[0].kind && !one.own && one.val == t->w[0].val)
            t->more[t->nmore++] = one.shape;
        else
            t->mega = 1;
    } else if (take_get(ctx, job, g, &t->w[t->n])) {
        t->n++;
    }
}

static void take_sites(JSContext *ctx, JSJitJob *job, JJFn *fn, JSFunctionBytecode *b)
{
    uint32_t s, k, n = b->regvm_pic_count;
    JSRuntime *rt = ctx->rt;

    fn->sites = jj_alloc(&job->in.arena, n * sizeof(JJSite) + 8);
    if (fn->sites == NULL) {
        fn->nsites = 0;
        return;
    }
    for (s = 0; s < n && b->regvm_pic != NULL; s++) {
        JJSite *t = &fn->sites[s];
        const JSRegPIC *e = &b->regvm_pic[s];

        if (e->kind == REG_PIC_GLOBAL) {
            continue;                   /* take_accs asks for the global by its name */
        }
        if (e->kind == REG_PIC_EMPTY && e->misses >= REG_PIC_MISS_LIMIT) {
            t->mega = 1;
            continue;
        }
        for (k = 0; k < REGVM_PIC_WAYS; k++) {
            uint32_t j;

            t->mega |= jit_is_global(ctx, b->regvm_pic[k * n + s].shape);
            if (!take_way(ctx, job, b, k * n + s, &t->w[t->n]))
                continue;
            for (j = 0; j < t->n; j++)
                if (t->w[j].shape == t->w[t->n].shape && t->w[j].kind == t->w[t->n].kind)
                    break;
            if (j == t->n)
                t->n++;
        }
    }
    for (k = 0; b->jit != NULL && k < b->jit->naccs; k++) {
        const JSJitAcc *a = &b->jit->accs[k];
        uint32_t at = a->pc & 0x7fffffff, i, j;
        JJSite *t;

        if (a->kind == ACC_STORE && a->many && at < n)
            fn->sites[at].open = 1;
        if (a->kind != ACC_STORE || a->many || at >= n || b->regvm_pic == NULL)
            continue;
        t = &fn->sites[at];
        if (t->mega && !(b->regvm_pic[at].kind == REG_PIC_EMPTY && b->regvm_pic[at].misses >= REG_PIC_MISS_LIMIT))
            continue;
        t->mega = 0;
        for (i = 0; i < a->n; i++) {
            JJPicWay one, *w = &one;

            if (a->w[i].to != NULL && a->w[i].epoch != (uint16_t)rt->ic_put_epoch)
                continue;
            if (js_shape_retired(a->w[i].sh) || (a->w[i].to != NULL && js_shape_retired(a->w[i].to)))
                continue;
            if (jit_is_global(ctx, a->w[i].sh)) {
                t->mega = 1;
                break;
            }
            memset(w, 0, sizeof(*w));
            w->kind = a->w[i].to != NULL ? JP_ADD_W : JP_OWN_W;
            w->off = jit_slot_off(a->w[i].to != NULL ? a->w[i].to : a->w[i].sh, a->w[i].off);
            if (w->off == JJ_NOWHERE)
                continue;
            w->mshape = w->hshape = -1;
            w->shape = take_shape(ctx, job, a->w[i].sh);
            if (a->w[i].to != NULL)
                w->hshape = take_shape(ctx, job, a->w[i].to);
            if (w->shape < 0 || (a->w[i].to != NULL && w->hshape < 0))
                continue;
            for (j = 0; j < t->n && t->w[j].shape != w->shape; j++)
                ;
            if (j < t->n)
                continue;
            if (t->n == countof(t->w)) {
                t->mega = 1;
                break;
            }
            t->w[t->n++] = one;
        }
    }
    for (k = s = 0; b->jit != NULL && k < b->jit->ngets; k++)
        s += b->jit->gets[k].site >= JIT_SUPER_AT(0) && !b->jit->gets[k].many;
    if (s != 0)
        fn->supers = jj_alloc(&job->in.arena, s * sizeof(JJSuper));
    for (k = 0; b->jit != NULL && k < b->jit->ngets; k++) {
        const JSJitGet *g = &b->jit->gets[k];
        JJSite *t;

        if (g->site >= JIT_KEY_AT(0))
            continue;                       /* see take_accs */
        if (g->site >= JIT_SUPER_AT(0)) {
            if (!g->many && fn->supers != NULL && take_super(ctx, job, g, &fn->supers[fn->nsupers].w)) {
                fn->supers[fn->nsupers].w.mid = rt->atom_array[g->atom];
                fn->supers[fn->nsupers++].pc = g->site & 0x7fffffff;
            }
            continue;
        }
        t = &fn->sites[g->site];
        if (g->site < n && g->many && g->value < 3)
            t->open = 1;                    /* more than there was room for: code for those in the cache alone would soon meet another */
        if (g->site >= n || g->many)
            continue;
        if (g->value >= 3) {
            JJPicWay one;

            /* the object says more than its shape */
            if ((t->n == 0 || (t->n == 1 && t->w[0].shape >= 0 && job->in.shapes[t->w[0].shape].sh == (const void *)JS_SHAPE(g->holder))) && take_get(ctx, job, g, &one)) {
                t->mega = 0;
                t->n = 1;
                t->w[0] = one;
            }
            continue;
        }
        if (t->mega && t->n == 0 && (b->regvm_pic == NULL || b->regvm_pic[g->site].kind == REG_PIC_EMPTY))
            t->mega = 0;                    /* the cache only gave up on what it cannot hold */
        if (t->mega || (t->n != 0 && (g->shape == NULL || t->w[0].kind == JP_STR || t->w[0].kind == JP_NUM || t->w[0].kind == JP_OBJ)))
            continue;
        take_noted(ctx, job, t, g);
    }
}

/* The code names the global `atom`: it is thrown away when what that is changes, also while it is made. */
static int jit_names_global(JSRuntime *rt, JSJitJob *job, JSAtom atom)
{
    JSJitRefs *r = &job->co->refs;
    uint32_t i;

    for (i = 0; i < r->nga && r->ga[i] != atom; i++)
        ;
    if (i == r->nga) {
        if (!jit_room(rt, &r->ga, sizeof(r->ga[0]), &r->cga, r->nga + 1))
            return 0;
        r->ga[r->nga++] = atom;
    }
    job->globals = 1;
    return 1;
}

/* Where a global's value is, if it is a plain one; to be written, too. */
static JSPlace jit_global_slot(JSContext *ctx, JSJitJob *job, JSAtom atom, int write)
{
    JSPlace pr;
    int k;

    for (k = 0; k < 2; k++) {
        JSObject *p = JS_VALUE_GET_OBJ(k == 0 ? ctx->global_var_obj : ctx->global_obj);
        JSShapeProperty *prs = find_own_property(&pr, p, atom);

        if (prs == NULL)
            continue;
        if ((prs->flags & JS_PROP_TMASK) || JS_IsUninitialized(js_place_get(pr)) || !JO_W(p)->gv_watched || JO_W(p)->is_exotic)
            return NULL;
        if (write)
            ctx->rt->jit->gvar[atom % JIT_GSEEN] = 1;
        if (write && ((prs->flags & (JS_PROP_WRITABLE | JS_PROP_LENGTH)) != JS_PROP_WRITABLE || js_aot_gwatched(ctx->rt, atom)))
            return NULL;
        return jit_names_global(ctx->rt, job, atom) ? pr : NULL;
    }
    return NULL;
}

/* A global that is an accessor of the global object, as hosts define `process`: its getter is called, or built in, like that of any object. Code
   for later runs asks the engine: the function is only good here. */
static int jit_global_getter(JSContext *ctx, JSJitJob *job, JSAtom atom, JJPicWay *w)
{
    JSObject *vars = JS_VALUE_GET_OBJ(ctx->global_var_obj), *p = JS_VALUE_GET_OBJ(ctx->global_obj), *f;
    JSRuntime *rt = ctx->rt;
    JSShapeProperty *prs;
    JSPlace pr;

    if (rt->jit->save != NULL || JO_W(p)->is_exotic || !JO_W(vars)->gv_watched || !JO_W(p)->gv_watched || find_own_property(&pr, vars, atom) != NULL ||
        (prs = find_own_property(&pr, p, atom)) == NULL || (prs->flags & JS_PROP_TMASK) != JS_PROP_GETSET || (f = JS_PR_GS(js_place_wide(pr)).getter) == NULL ||
        (JS_CLASS(f) == JS_CLASS_C_FUNCTION && (jit_native_getter(f) != 0 || f->u.cfunc.cproto == JS_CFUNC_field)) ||
        !jit_ref(rt, &job->co->refs, JIT_OBJVAL(p)) || !jit_ref(rt, &job->co->refs, JIT_OBJVAL(f)) || !jit_names_global(rt, job, atom))
        return 0;
    memset(w, 0, sizeof(*w));
    w->shape = w->mshape = w->hshape = -1;
    w->kind = JP_GETTER;
    w->holder = p;
    w->atom = atom;
    w->own = w->watched = 1;
    take_getter(ctx, job, f, w);
    return 1;
}

/*
 * Whether code may have the value of a global in it. A function is taken for one at once, for next to nobody writes to such a name later; other
 * values when an earlier snapshot saw the same. The first write to it throws the code away, and from then on it is a variable. Code for later
 * runs has no such values: they are only good here.
 */
static int jit_global_const(JSContext *ctx, JSJitJob *job, JSAtom atom, JSPlace pr, JJPicWay *w)
{
    JSRuntime *rt = ctx->rt;
    JSJit *J = rt->jit;
    JSJitRefs *r = &job->co->refs;
    uint32_t h = atom % JIT_GSEEN, i;
    int tag = JS_VALUE_GET_TAG(js_place_get(pr)), was;
    uint64_t v;

    if (J->save != NULL || J->gvar[h] ||
        (tag != JS_TAG_OBJECT && tag != JS_TAG_INT && tag != JS_TAG_BOOL && tag != JS_TAG_STRING && !JS_TAG_IS_FLOAT64(tag)))
        return 0;
    jit_bits(&v, js_place_get(pr));
    was = J->gseen[h].atom == atom && J->gseen[h].v == v;
    if (!was || J->gseen[h].turn == J->turn) {
        if (!was) {
            J->gseen[h].atom = atom;
            J->gseen[h].v = v;
            J->gseen[h].turn = J->turn;
        }
        if (tag != JS_TAG_OBJECT || jit_bc_of(js_place_get(pr)) == NULL)
            return 0;
    }
    for (i = 0; i < r->ngk && r->gk[i] != atom; i++)
        ;
    if (i == r->ngk) {
        if (!jit_ref(rt, r, js_place_get(pr)) || !jit_room(rt, &r->gk, sizeof(r->gk[0]), &r->cgk, r->ngk + 1) || !js_jit_gwatch(rt, atom))
            return 0;
        r->gk[r->ngk++] = atom;
    }
    jit_bits(&w->val, js_place_get(pr));
    w->valbc = jit_bc_of(js_place_get(pr));
    w->watched = 1;
    return 1;
}

/* What the profiler kept about accesses without an inline cache. */
/* Which field of which object each field of an object that took those of others is. */
static int take_copy(JSJitJob *job, const JSJitAcc *a, JJAcc *o)
{
    const JSShape *t = a->w[0].sh, *to = a->w[0].to;
    int i, k, f, last = a->kind == ACC_COPY ? 1 : a->n - 1;
    uint16_t *m;

    if (to->prop_count > 100 || t->prop_count > to->prop_count || (m = jj_alloc_raw(&job->in.arena, ((size_t)to->prop_count + 1) * sizeof(*m))) == NULL)
        return 0;
    for (i = 0; i < to->prop_count; i++) {
        JSAtom atom = get_shape_prop(to)[i].atom;

        if (i < t->prop_count && get_shape_prop(t)[i].atom != atom)
            return 0;
        for (k = last, f = -1; k > 0 && f < 0; k--) {
            f = shape_index(a->w[k].sh, atom);
            if (f >= 0 && (!(get_shape_prop(a->w[k].sh)[f].flags & JS_PROP_ENUMERABLE) ||
                           (a->kind == ACC_COPY && a->n == 3 && shape_index(a->w[2].sh, atom) >= 0)))
                f = -1;
            if (f >= 0)
                m[i] = (uint16_t)(k << 8 | f);
        }
        if (f > 255 || (f < 0 && i >= t->prop_count))
            return 0;
        if (f < 0)
            m[i] = (uint16_t)i;
    }
    o->map = m;
    o->nmap = (uint8_t)to->prop_count;
    return 1;
}

static void take_accs(JSContext *ctx, JSJitJob *job, JJFn *fn, const JSJitFn *jf)
{
    static const uint8_t way[9] = { [ACC_COPY] = JP_OWN, [ACC_ASSIGN] = JP_OWN, [ACC_INSTOF] = JP_OWN, [ACC_GET] = JP_OWN, [ACC_PUT] = JP_OWN_W, [ACC_DEFINE] = JP_ADD_W, [ACC_BRAND] = JP_OWN, [ACC_MARK] = JP_ADD_W };
    uint32_t i;
    int k, ok;

    uint32_t n = jf != NULL ? jf->naccs : 0, pc, at;

    JA_EACH(fn->at, JA_GLOBAL, at, pc)
        if (fn->code[pc] == ROP_put_global) {
            n++;
        } else if (fn->code[pc] == ROP_get_global) {
            JIns s;
            JSPlace pr;

            if (jj_decode(&job->lay, fn->code, fn->len, pc, &s) < 0 || (uint32_t)s.v[3] >= fn->nsites || fn->sites == NULL)
                continue;
            if ((pr = jit_global_slot(ctx, job, (JSAtom)s.v[1], 0)) == NULL) {
                fn->sites[s.v[3]].n = (uint8_t)jit_global_getter(ctx, job, (JSAtom)s.v[1], &fn->sites[s.v[3]].w[0]);
                continue;
            }
            fn->sites[s.v[3]].w[0].kind = JP_GLOBAL;
            fn->sites[s.v[3]].w[0].holder = &js_place_wide(pr)->u.value;
            fn->sites[s.v[3]].w[0].atom = (JSAtom)s.v[1];
            jit_global_const(ctx, job, (JSAtom)s.v[1], pr, &fn->sites[s.v[3]].w[0]);
            fn->sites[s.v[3]].n = 1;
        }
    if (n == 0 || (fn->accs = jj_alloc(&job->in.arena, n * sizeof(JJAcc))) == NULL)
        return;
    /* a global that can be written in place: its cell is dropped when that ends */
    JA_EACH(fn->at, JA_GLOBAL, at, pc) {
        JSPlace pr;

        if (fn->code[pc] != ROP_put_global || fn->code[pc + 7] != 0 ||
            (pr = jit_global_slot(ctx, job, get_u32(fn->code + pc + 1), 1)) == NULL)
            continue;
        fn->accs[fn->naccs].pc = pc;
        fn->accs[fn->naccs].s.w[0].atom = get_u32(fn->code + pc + 1);
        fn->accs[fn->naccs++].key = (uint64_t)(uintptr_t)&js_place_wide(pr)->u.value;
    }
    if (jf == NULL)
        return;
    for (i = 0; i < jf->naccs; i++) {
        const JSJitAcc *a = &jf->accs[i];
        JJAcc *o = &fn->accs[fn->naccs];

        if (a->kind == ACC_ASSIGN && a->w[0].epoch != (uint16_t)ctx->rt->ic_put_epoch)
            continue;
        if (a->kind == ACC_STORE || a->many || (a->n == 0 && a->kind != ACC_GET) || (!JS_IsUndefined(a->key) && !jit_ref(ctx->rt, &job->co->refs, a->key)))
            continue;
        o->pc = a->pc;
        /* AOT code does not learn from an exit */
        o->s.open = (fn->flags & JFN_AOT) && JS_VALUE_GET_TAG(a->key) == JS_TAG_STRING && (a->kind == ACC_GET || a->kind == ACC_PUT);
        memcpy(&o->key, &a->key, 8);
        for (k = 0; k < a->n; k++) {
            JJPicWay *w = &o->s.w[o->s.n];

            if (a->kind == ACC_INSTOF)          /* the function, then what it inherits from */
                w->holder = k == 0 ? (const void *)JS_VALUE_GET_OBJ(a->key) : (const void *)a->w[k - 1].sh->proto;

            w->kind = a->kind == ACC_DEFINE && a->w[k].to == NULL ? JP_OWN_W : a->kind == ACC_PUT && a->w[k].to != NULL ? JP_ADD_W : way[a->kind];
            if (a->kind == ACC_PUT && a->w[k].to != NULL && a->w[k].epoch != (uint16_t)ctx->rt->ic_put_epoch)
                break;
            w->watched = w->kind == JP_ADD_W && a->kind != ACC_PUT;     /* a store looks at what the object inherits from, a definition does not */
            w->off = jit_slot_off(a->w[k].to != NULL ? a->w[k].to : a->w[k].sh, a->w[k].off);
            if (w->off == JJ_NOWHERE)
                break;
            w->mshape = w->hshape = -1;
            w->shape = take_shape(ctx, job, a->w[k].sh);
            if (a->w[k].to != NULL)
                w->hshape = take_shape(ctx, job, a->w[k].to);
            if (w->shape >= 0 && (a->w[k].to == NULL || w->hshape >= 0))
                o->s.n++;
        }
        ok = o->s.n == a->n;
        for (k = 0; ok && a->kind == ACC_GET && (uint32_t)k < jf->ngets; k++)
            if (jf->gets[k].site == JIT_KEY_AT(a->pc)) {
                if (jf->gets[k].many)
                    o->s.open = 1;
                else
                    take_noted(ctx, job, &o->s, &jf->gets[k]);
            }
        if (ok && o->s.n != 0 && ((a->kind != ACC_COPY && a->kind != ACC_ASSIGN) || take_copy(job, a, o)))
            fn->naccs++;
        else
            memset(o, 0, sizeof(*o));
    }
}

/* The constants a field initializer defines. */
static const JJTpl *take_tpl(JSContext *ctx, JSJitJob *job, const JSFunctionBytecode *b)
{
    const JSFieldTpl *t = js_field_tpl(b);
    JJTpl *o;
    int k;

    if (t == NULL || t->nc == 0 || t->n > JJ_MAX_VFIELDS || (o = jj_alloc(&job->in.arena, sizeof(*o) + (size_t)t->n * 8)) == NULL)
        return NULL;
    o->n = (uint32_t)t->n;
    o->nc = t->nc;
    o->vals = (const uint64_t *)(o + 1);
    memcpy(o + 1, t->vals, (size_t)t->n * 8);
    for (k = 0; k < t->nc; k++) {
        o->from[k] = take_shape(ctx, job, t->from[k]);
        o->to[k] = take_shape(ctx, job, t->to[k]);
    }
    return o;
}

/* The shape the instances of a constructor start with, if replacing its `prototype` is reported. */
static int32_t take_instance(JSContext *ctx, JSJitJob *job, JSObject *co)
{
    JSFunctionBytecode *b = co->u.func.function_bytecode;
    JSValue o, pv;
    JSPlace pr;
    JSShapeProperty *prs;
    int32_t sh = -1;

    if (JO_W(co)->is_exotic)
        return -1;
    o = js_create_from_ctor_cap_y(ctx, JIT_OBJVAL(co), JS_CLASS_OBJECT, JS_INST_ROOM(b), 1);
    if (JS_IsException(o)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return -1;
    }
    prs = find_own_property(&pr, co, JS_ATOM_prototype);
    if (prs != NULL && !(prs->flags & JS_PROP_TMASK)) {
        pv = js_place_get(pr);
        if (JS_VALUE_GET_TAG(pv) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(o)) == JS_CLASS_OBJECT &&
            JS_SHAPE(JS_VALUE_GET_OBJ(o))->prop_count == 0 && 
            JS_SHAPE(JS_VALUE_GET_OBJ(o))->proto == JS_VALUE_GET_OBJ(pv) && watch_value(ctx, job->co, co, JS_ATOM_prototype, pv))
        {
            if (b->inst_cap_samples >= 8)
                js_instance_room_known(b, JS_SHAPE(JS_VALUE_GET_OBJ(o)));
            sh = take_shape(ctx, job, JS_SHAPE(JS_VALUE_GET_OBJ(o)));
        }
    }
    REG_ADOPT(ctx->rt, o);
    return sh;
}

static bool jit_looks_at_this(const JSFunctionBytecode *b)
{
    const JSRegRopInfo *ri = b->realm->rt->regvm_rop_info;

    return regvm_code_has_op(ri, b->regvm_code, b->regvm_len, ROP_load_this) || regvm_code_has_op(ri, b->regvm_code, b->regvm_len, ROP_get_this_field) ||
        regvm_code_has_op(ri, b->regvm_code, b->regvm_len, ROP_get_this_field2);
}

#if QJS_EMBED
/* What compiled code needs for the entries with C types that the host function `p` has. */
static void take_fast(JSContext *ctx, JSJitJob *job, const JSObject *p, JJCallee *c)
{
    const QJSHostFn *fn = p->u.host_fn.fn;
    JJInput *in = &job->in;
    uint32_t i, k, room;

    _Static_assert((int)QJS_FAST_VOID == (int)JFT_VOID && (int)QJS_FAST_FLOAT32 == (int)JFT_F32 && (int)QJS_FAST_VALUE == (int)JFT_VALUE &&
                   (int)QJS_FAST_OPTIONS == (int)JFT_OPTIONS, "the types have the same numbers");
    if (fn == NULL || fn->n_fast == 0 || p->u.host_fn.realm != ctx)
        return;
    if (in->fasts == NULL && (in->fasts = jj_alloc(&in->arena, JJ_MAX_FAST * sizeof(JJFast))) == NULL)
        return;
    c->fast = (uint16_t)in->nfasts;
    /* on Windows C counts integers and doubles together to say where they go (jj_fast_places does not): the ordinary call is made */
    for (i = 0; i < fn->n_fast && i < JJ_FAST_EACH && in->nfasts < JJ_MAX_FAST && !JJ_HOST_STUB; i++) {
        const QJSFastFn *q = &fn->fast[i];
        JJFast *f = &in->fasts[in->nfasts];
        uint32_t ns = 0;
        bool ok = q->address != NULL && q->n_args >= 1 && q->n_args <= countof(f->args) && q->args[0] == QJS_FAST_VALUE && q->result <= QJS_FAST_POINTER;

        for (k = 0; ok && k < q->n_args; k++) {
            int t = q->args[k];

            ns += t == QJS_FAST_ONE_BYTE_STRING;
            ok = t > QJS_FAST_VOID && t <= QJS_FAST_OPTIONS && (t != QJS_FAST_OPTIONS || k + 1u == q->n_args);
            f->args[k] = (uint8_t)t;
        }
        if (!ok)
            continue;
        f->address = &q->address;
        f->data = &fn->data;
        f->receiver = fn->receiver;
        f->receiver_at = &fn->receiver;
        f->depth = fn->receiver != NULL ? fn->receiver->depth : 0;
        f->result = q->result;
        f->n = q->n_args;
        f->bigint = q->int64_as_bigint;
        jj_fast_places(f);
        room = JJ_FAST_AREA + 16 * ns;
        if (room < sizeof(JSStackFrame))
            room = sizeof(JSStackFrame);        /* the ordinary call of a C function has its frame there */
        f->room = (uint16_t)((f->stack + room + 7) / 8);
        f->nvalues = (uint8_t)(q->n_args - 1 - (q->args[q->n_args - 1] == QJS_FAST_OPTIONS));
        in->nfasts++;
        c->nfast++;
    }
}
#endif

static int take_callee(JSContext *ctx, JSJitJob *job, const JSJitTarget *t, int ctor, JJCallee *c);

/* The bound function of `t`: the one it leads to, and the values it holds. They are its own, so code for later runs cannot have them. */
static const JJBound *take_bound(JSContext *ctx, JSJitJob *job, const JSJitTarget *t)
{
    JSJitRefs *refs = &job->co->refs;
    JSJitTarget to;
    JSJitBound r;
    JJBound *b;
    int k;

    if (ctx->rt->jit->save != NULL || !jit_bound_of(ctx->rt, t->fobj, &r) || (b = jj_alloc(&job->in.arena, sizeof(*b))) == NULL)
        return NULL;
    memset(b, 0, sizeof(*b));
    memset(&to, 0, sizeof(to));
    to.bc = jit_bc_of(JIT_OBJVAL(r.to));
    if (to.bc == NULL) {
        to.fobj = r.to;
        to.extra = t->extra;
    }
    if (!jit_ref(ctx->rt, refs, JIT_OBJVAL(r.to)) || !jit_ref(ctx->rt, refs, r.thisv) || !take_callee(ctx, job, &to, 0, &b->to))
        return NULL;
    b->fn = r.to;
    memcpy(&b->thisv, &r.thisv, 8);
    for (k = 0; k < r.n; k++) {
        if (!jit_ref(ctx->rt, refs, r.v[k]))
            return NULL;
        memcpy(&b->v[k], &r.v[k], 8);
    }
    b->first = (uint8_t)r.first;
    b->drop = (uint8_t)r.drop;
    b->n = (uint8_t)r.n;
    b->spread = (uint8_t)r.spread;
    return b;
}

static int take_callee(JSContext *ctx, JSJitJob *job, const JSJitTarget *t, int ctor, JJCallee *c)
{
    JSJit *J = ctx->rt->jit;

    memset(c, 0, sizeof(*c));
    c->fn = c->selffn = c->ishape = -1;
    if (t->bc != NULL) {
        c->kind = JC_JS;
        c->obj = t->bc;
        c->nargs = t->bc->arg_count;
        c->fn = take_fn(ctx, job, t->bc, ctor ? 2 : 0);
        if (c->fn >= 0 && t->extra != NULL)
            take_fn(ctx, job, t->extra, 0);
        c->direct = (uint8_t)jit_direct(J, t->bc, ctx);
        c->tpl = take_tpl(ctx, job, t->bc);
        if (js_jit_only(ctx->rt, t->bc) != NULL && jit_ref(ctx->rt, &job->co->refs, JIT_OBJVAL(t->bc->jit_self)))
            c->only = jit_take_lone(J, t->bc);
        if (!jit_ref(ctx->rt, &job->co->refs, JIT_BCVAL(t->bc)))
            return 0;
        if (ctor && t->fobj != NULL && jit_ref(ctx->rt, &job->co->refs, JIT_OBJVAL(t->fobj))) {
            c->fobj = t->fobj;
            c->ishape = take_instance(ctx, job, t->fobj);
            c->make = (uint8_t)jit_makes(J, t->bc, ctx);
            c->asks = c->make >> 2;
            c->make &= 3;
            c->icap = JS_INST_ROOM((const JSFunctionBytecode *)t->bc);
        }
        return 1;
    }
    if (t->fobj == NULL || !jit_ref(ctx->rt, &job->co->refs, JIT_OBJVAL(t->fobj)))
        return 0;
    c->kind = JC_NATIVE;
    c->obj = t->fobj;
    if (JS_CLASS(t->fobj) == JS_CLASS_BOUND_FUNCTION)
        return (c->bound = take_bound(ctx, job, t)) != NULL;
    if (JS_CLASS(t->fobj) == JS_CLASS_ASYNC_FUNCTION) {
        JSFunctionBytecode *b = t->fobj->u.func.function_bytecode;

        if (ctor || !jit_gen_plain(b) || !jit_ref(ctx->rt, &job->co->refs, JIT_BCVAL(b)))
            return 0;
        c->fn = take_fn(ctx, job, b, 0);
        if (c->fn >= 0 && job->in.asyncfn == 0 && J->ctx == ctx && jit_bc_of(J->selfs[SELF_ASYNC]) != NULL &&
            jit_ref(ctx->rt, &job->co->refs, J->selfs[SELF_ASYNC])) {
            job->in.asyncfn = take_fn(ctx, job, jit_bc_of(J->selfs[SELF_ASYNC]), 1) + 1;
            job->in.asyncobj = JS_VALUE_GET_OBJ(J->selfs[SELF_ASYNC]);
        }
        return c->fn >= 0;
    }
    c->nat = native_of(ctx, t->fobj);
    if (js_is_async_next(t->fobj))
        c->nat = NK_NONE;                   /* the call is told when an `await` gets its result (JH_CALL_AWAITED) */
    c->natnew = native_new_of(ctx, t->fobj);
#if QJS_EMBED
    if (!ctor && JS_CLASS(t->fobj) == JS_CLASS_HOST_FUNCTION)
        take_fast(ctx, job, t->fobj, c);
#endif
    if (JS_CLASS(t->fobj) != JS_CLASS_C_FUNCTION)
        return 1;
    c->intrin = (uint8_t)intrin_of(t->fobj);
    if ((c->intrin == JI_ARRAY || c->intrin == JI_MAPGET || c->intrin == JI_MAPHAS) && t->fobj->u.cfunc.realm != ctx)
        c->intrin = JI_NONE;                /* its results and errors belong to another realm */
    c->cfn = &t->fobj->u.cfunc.c_function;
    c->own = t->own;
    if (c->intrin >= JI_GENNEXT && c->intrin <= JI_SETNEXT && (t->fobj->u.cfunc.realm != ctx || ctx->iter_result_shape == NULL ||
                                    (job->in.result_shape < 0 && (job->in.result_shape = take_shape(ctx, job, ctx->iter_result_shape)) < 0)))
        c->intrin = JI_NONE;
    if (t->extra != NULL && jit_ref(ctx->rt, &job->co->refs, JIT_BCVAL(t->extra))) {
        int k = self_of(t->fobj);

        if (k == SELF_SORT && (t->extra->is_lazy || js_array_cmp_numeric_shape(t->extra)))
            k = -1;                     /* the engine sorts numbers without calling it */
        if ((k == SELF_PROMISE) != (ctor != 0))
            k = -1;
        else if (k == SELF_PROMISE && (t->extra->arg_count > 1 || js_sees_argc(t->extra)))
            k = SELF_PROMISE2;          /* it can tell whether it was given a function to reject with */
        if (job->in.nfns != 0 && ((const JSFunctionBytecode *)job->in.fns[0].b)->jit != NULL && (((const JSFunctionBytecode *)job->in.fns[0].b)->jit->selfbits & 8))
            k = -1;

        c->extra = t->extra;
        take_fn(ctx, job, t->extra, 0);
        if (k >= 0 && J->ctx == ctx && t->fobj->u.cfunc.realm == ctx && JS_VALUE_GET_TAG(J->selfs[k]) == JS_TAG_OBJECT) {
            JSObject *s = JS_VALUE_GET_OBJ(J->selfs[k]);

            c->selffn = take_fn(ctx, job, s->u.func.function_bytecode, 1);
            c->selfobj = s;
            jit_self_name(ctx, t->fobj);
            c->selfargs = k == SELF_REDUCE || k == SELF_PROMISE2 ? 2 : k == SELF_REDUCERIGHT ? 3 : 1;
            c->selfplain = c->selfargs == 1 && k != SELF_SORT && !t->extra->is_lazy && !jit_looks_at_this(t->extra);
            c->selfchk = k == SELF_MAP ? JH_ARR_PRISTINE : k == SELF_FILTER ? JH_ARR_LIKE : k == SELF_SORT ? JH_SORT_TAKE : 0;
        }
    }
    return 1;
}

/* What was seen at one call. */
static void take_targets(JSContext *ctx, JSJitJob *job, const JSJitCall *c, JJCall *o, int ctor)
{
    int k;

    o->n = c->n;
    o->list = c->list;
    /* several are only told apart by their bytecode */
    for (k = 0; k < o->n && o->n > 1 && o->n != JC_MANY; k++)
        if (c->t[k].bc == NULL)
            o->n = JC_MANY;
    for (k = 0; k < o->n && o->n != JC_MANY; k++)
        if (!take_callee(ctx, job, &c->t[k], ctor, &o->t[k]))
            o->n = JC_MANY;
}

static void take_calls(JSContext *ctx, JSJitJob *job, JJFn *fn, const JSJitFn *jf)
{
    const JJLayout *lay = &job->lay;
    uint32_t pc, at;

    if (jf == NULL)
        return;                                 /* with JFN_AOT what was seen counts too; only a call without a record says nothing */
    fn->calls = jj_alloc(&job->in.arena, (fn->at->first[JA_CALL + 1] - fn->at->first[JA_CALL]) * sizeof(JJCall) + 8);
    if (fn->calls == NULL)
        return;
    {
        JA_EACH(fn->at, JA_CALL, at, pc) {
            int op = fn->code[pc];
            const JSJitCall *c;
            JJCall *o;

            c = jit_find_call(jf, pc);
            if (c == NULL && (!jf->watched || jf->fb[pc] != 0))
                continue;                       /* it ran, but there was no room to say what it called */
            o = &fn->calls[fn->ncalls++];
            o->pc = pc;
            if (c == NULL)
                continue;
            take_targets(ctx, job, c, o, op == ROP_construct || op == ROP_init_ctor || (op == ROP_apply && (fn->code[pc + lay->opsize[ROP_apply] - 2] | fn->code[pc + lay->opsize[ROP_apply] - 1]) != 0));
            if (o->n == 1 && o->t[0].kind == JC_NATIVE && !(fn->flags & JFN_AOT) && (c = jit_find_call(jf, JIT_GIVEN_AT(pc))) != NULL) {
                JJCall *g = jj_alloc(&job->in.arena, sizeof(*g));

                if (g == NULL)
                    return;
                g->pc = pc;
                take_targets(ctx, job, c, g, 0);
                o->t[0].given = g;
            }
        }
    }
}

/* What js_young_fn writes for a function object of `c`, for compiled code to do it in place. */
static void young_clos(JJClos *o, JSContext *ctx, JSFunctionBytecode *c)
{
    YNursery *yn = ctx->rt->nursery;
    JSShape *sh = ctx->closure_shape[JS_FUNC_NORMAL * 2 + c->has_prototype];
    uint32_t cls = sh != NULL ? js_young_fn_class(ctx, c, sh) : 0;
#if !QJS_HEAD8
    JSObject p;
#endif

    if (cls == 0 || c->func_kind != JS_FUNC_NORMAL || sh->proto != object_or_null(ctx->class_proto[JS_CLASS_BYTECODE_FUNCTION]) ||
        (c->y_site == 0 && yn->site_n >= countof(yn->site)))
        return;
    if (c->y_site == 0)
        c->y_site = (uint16_t)yn->site_n++;
    o->y.word = 0;
#if !QJS_HEAD8
    memset(&p, 0, sizeof(p));
    p.extensible = true;
    p.is_constructor = c->has_prototype;
    JS_SET_ROOM(&p, sh->room);
    JS_SET_CLASS(&p, JS_CLASS_BYTECODE_FUNCTION);
    p.values_inline = c->closure_var_count != 0;
    JS_SET_ARR_KIND(&p, 0x80);
    memcpy(&o->y.word, &p, offsetof(JSObject, shape_));
#endif
    o->y.name = JS_MKPTR(JS_TAG_STRING, ctx->rt->atom_array[c->func_name == JS_ATOM_NULL ? JS_ATOM_empty_string : c->func_name]);
    o->y.realm = (uint64_t)(uintptr_t)ctx;
    o->y.shape = sh;
    o->y.len = c->defined_arg_count;
    o->y.site = c->y_site;
    o->y.room = sh->room;
    o->y.proto = c->has_prototype;
    o->y.cls = (uint8_t)cls;
}

/* What the function `c`, constant `k` of `b`, captures. */
static void take_clos(JSJitJob *job, JJFn *fn, const JSFunctionBytecode *b, uint32_t k, const JSFunctionBytecode *c)
{
    JJArena *a = &job->in.arena;
    JJClos *o;
    uint8_t *vm = (uint8_t *)fn->varmem, *am = (uint8_t *)fn->argcap;
    int j, n;

    if (fn->clos == NULL && (fn->clos = jj_alloc(a, fn->npool * sizeof(JJClos))) == NULL)
        return;
    o = &fn->clos[fn->nclos];
    o->pool = k;
    o->b = c;
    o->ncv = (uint32_t)c->closure_var_count;
    o->cv = jj_alloc(a, o->ncv * sizeof(int32_t) + 4);
    o->src = jj_alloc(a, o->ncv * sizeof(uint16_t) + 2);
    if (o->cv == NULL || o->src == NULL)
        return;
    fn->nclos++;
    for (j = 0; j < c->closure_var_count; j++) {
        const JSClosureVar *v = &c->closure_var[j];
        int arg = v->closure_type == JS_CLOSURE_ARG;

        if (arg || v->closure_type == JS_CLOSURE_LOCAL) {
            uint8_t **m = arg ? &am : &vm;
            uint32_t cnt = arg ? fn->nargs : fn->nvars;

            if (v->var_idx >= cnt || (*m == NULL && (*m = jj_alloc(a, cnt + 1)) == NULL)) {
                fn->nclos--;
                break;
            }
            (*m)[v->var_idx] = 1;               /* it is where that function finds it */
            n = jit_own_index(c, j);
            o->cv[j] = n;
            o->src[n] = (uint16_t)((arg ? ARGB : VARB) + v->var_idx);
            if (o->own <= (uint32_t)n)
                o->own = (uint32_t)n + 1;
            if (!b->vardefs[arg ? v->var_idx : b->arg_count + v->var_idx].is_captured) {
                fn->nclos--;                    /* made for `eval`: the engine keeps no place for its cell */
                break;
            }
        } else {
            o->cv[j] = ~(int32_t)v->var_idx;
        }
    }
    fn->varmem = vm;
    fn->argcap = am;
    if (fn->nclos != 0 && fn->clos[fn->nclos - 1].b == c)
        young_clos(&fn->clos[fn->nclos - 1], b->realm, (JSFunctionBytecode *)c);
}

/* Everything about function `i` beyond its code. This may enter more functions behind it. */
#define JIT_TRANS_ATOMS  48
#define JIT_TRANS_MAX    4000

/*
 * A function of a base class is called for objects of many classes. Inlined where the class is known, its reads and stores can be as good as
 * those of a site that sees one shape, if only it is known what they do to that shape. The shapes the job names are tried with the names such
 * sites use, and so are the shapes that come out of it.
 */
static void take_trans(JSContext *ctx, JSJitJob *job)
{
    JJInput *in = &job->in;
    uint32_t atoms[JIT_TRANS_ATOMS], na = 0, i, k, j, first = in->nshapes, room = 0;
    uint8_t puts[JIT_TRANS_ATOMS];
    JIns s;

    if (first == 0 || first > JJ_TRANS_SHAPES)
        return;
    for (i = 0; i < in->nfns; i++) {
        const JJFn *fn = &in->fns[i];
        uint32_t pc, l;

        for (k = 0; k < fn->nsites && fn->sites != NULL && !fn->sites[k].mega && fn->sites[k].n < 2; k++)
            ;
        if (fn->sites == NULL || k == fn->nsites)
            continue;
        JA_EACH(fn->at, JA_FIELD, l, pc) {
            int at[3][2], n = 0, put = 0;

            if (jj_decode(&job->lay, fn->code, fn->len, pc, &s) < 0)
                break;
            switch (s.op) {
            case ROP_put_field: case ROP_put_field_xfer: case ROP_put_field_cn: at[n][0] = s.v[1]; at[n++][1] = s.v[2]; put = 1; break;
            case ROP_put_field2: case ROP_put_field3:
                for (k = 0; k < (s.op == ROP_put_field2 ? 2 : 3); k++, n++)
                    at[n][0] = s.v[1 + 3 * k], at[n][1] = s.v[2 + 3 * k];
                put = 1;
                break;
            case ROP_get_field: case ROP_get_field_own: case ROP_get_field2: case ROP_get_field2_own: case ROP_get_this_field:
            case ROP_get_this_field2: case ROP_get_local_field: case ROP_get_arg_field: at[n][0] = s.v[2]; at[n++][1] = s.v[3]; break;
            case ROP_get_local_field_0: case ROP_get_local_field_1: case ROP_get_local_field_2: case ROP_get_local_field_3:
                at[n][0] = s.v[1]; at[n++][1] = s.v[2]; break;
            case ROP_get_field_chain: case ROP_get_field_chain_own:
                at[n][0] = s.v[2]; at[n++][1] = s.v[3]; at[n][0] = s.v[6]; at[n++][1] = s.v[7]; break;
            }
            while (n-- > 0) {
                if ((uint32_t)at[n][1] >= fn->nsites || (!fn->sites[at[n][1]].mega && fn->sites[at[n][1]].n < 2))
                    continue;
                for (k = 0; k < na && atoms[k] != (uint32_t)at[n][0]; k++)
                    ;
                if (k == na) {
                    if (na == JIT_TRANS_ATOMS)
                        continue;
                    puts[na] = 0;
                    atoms[na++] = (uint32_t)at[n][0];
                }
                puts[k] |= put;
            }
        }
    }
    if (na == 0 || (in->tfirst = jj_alloc(&in->arena, (JJ_TRANS_SHAPES + 1) * sizeof(uint16_t))) == NULL)
        return;
    for (i = 0; i < in->nshapes && i < JJ_TRANS_SHAPES; in->tfirst[++i] = (uint16_t)in->ntrans) {
        JSShape *sh = (JSShape *)in->shapes[i].sh;

        if ((int32_t)i == in->array_shape || jit_is_global(ctx, sh))
            continue;
        if (in->ntrans + na > room) {
            uint32_t cap = max_uint32(2 * room, 128);
            JJTrans *v = in->ntrans + na <= JIT_TRANS_MAX ? jj_alloc_raw(&in->arena, cap * sizeof(JJTrans)) : NULL;

            if (v == NULL)
                continue;
            if (in->ntrans != 0)
                memcpy(v, in->trans, in->ntrans * sizeof(*v));
            in->trans = v;
            room = cap;
        }
        for (j = 0; j < na; j++) {
            JSShapeProperty *prs = find_shape_property(sh, atoms[j]);
            JJTrans *t = &in->trans[in->ntrans];

            t->from = (int32_t)i;
            t->to = -1;
            t->atom = atoms[j];
            if (prs != NULL) {
                if (prs->flags & (JS_PROP_TMASK | JS_PROP_LENGTH))
                    continue;
                t->off = jit_slot_off(sh, (uint32_t)(prs - get_shape_prop(sh)));
                if (t->off == JJ_NOWHERE)
                    continue;
                t->writable = (prs->flags & JS_PROP_WRITABLE) != 0;
                in->ntrans++;
            } else if (puts[j] && sh->had_add) {
                const JSPutAddEntry *pe = js_putadd_probe(ctx->rt, sh, atoms[j]);

                if (pe == NULL)
                    continue;
                t->off = jit_slot_off(pe->to_shape, pe->off);
                if (t->off == JJ_NOWHERE)
                    continue;
                t->writable = 1;
                t->to = take_shape(ctx, job, pe->to_shape);
                if (t->to >= 0)
                    in->ntrans++;
            }
        }
    }
}

/* The shape of typed arrays of the class `k` whose length nobody changed the meaning of, and a watch on that. -1: there is none. */
static int32_t take_ta_length(JSContext *ctx, JSJitJob *job, uint32_t k)
{
    JSObject *proto, *base;
    JSPlace pr;
    int32_t s;

    if (k > JS_CLASS_FLOAT64_ARRAY - JS_CLASS_UINT8C_ARRAY || k >= countof(job->in.ta_shape))
        return -1;
    if (job->in.ta_shape[k] >= 0)
        return job->in.ta_shape[k];
    if (ctx->regvm_ta_len_epoch != ctx->rt->ic_watchpoint_epoch && !regvm_ta_len_validate(ctx))
        return -1;
    proto = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_UINT8C_ARRAY + k]);
    base = JS_SHAPE(proto)->proto;
    s = take_shape(ctx, job, find_hashed_shape_first(ctx->rt, proto, JS_CLASS_UINT8C_ARRAY + k));
    if (s < 0 || find_own_property(&pr, base, JS_ATOM_length) == NULL || !jit_ref(ctx->rt, &job->co->refs, JIT_OBJVAL(proto)) ||
        !jit_ref(ctx->rt, &job->co->refs, JIT_OBJVAL(base)) || !watch_link(ctx, job->co, proto, JS_ATOM_length) ||
        !watch_accessor(ctx, job->co, base, JS_ATOM_length, JS_PR_GS(js_place_wide(pr)).getter, 1))
        return -1;
    return job->in.ta_shape[k] = s;
}

static void take_rest(JSContext *ctx, JSJitJob *job, uint32_t i)
{
    JJArena *a = &job->in.arena;
    JJFn *fn = &job->in.fns[i];
    JSFunctionBytecode *b = (JSFunctionBytecode *)fn->b;
    uint8_t *fb = jj_alloc(a, 2 * ((size_t)fn->len + 2)), *vm;
    uint64_t *pool;
    int32_t *tm;
    uint32_t k;

    if (fb == NULL)
        return;
    fn->fb = fb;
    if (job->in.count == 1 && b->jit != NULL && b->jit->cnt == NULL && (b->jit->cnt = js_malloc_rt(b->realm->rt, (fn->len + 1) * sizeof(uint32_t))) != NULL)
        memset(b->jit->cnt, 0xff, (fn->len + 1) * sizeof(uint32_t));
    fn->cnt = job->in.count && b->jit != NULL ? b->jit->cnt : NULL;
    fn->weight = fn->cnt != NULL ? b->jit->weight : 0;
    fn->fbx = fb + fn->len + 2;
    if (b->jit != NULL && b->jit->fb != NULL) {
        memcpy(fb, b->jit->fb, 2 * ((size_t)fn->len + 2));
        for (k = 0; k < fn->len; k++)
            fb[fn->len + 2 + k] &= 7;                /* where it was watched is of no interest to the code */
    }
    if ((fn->flags & JFN_SELF) && ((const JSFunctionBytecode *)job->in.fns[0].b)->jit != NULL) {
        int q = ((const JSFunctionBytecode *)job->in.fns[0].b)->jit->selfbits;

        for (k = 0; k < fn->len; k++) {
            fb[k] |= q & 1 ? JF_HOIST : 0;
            fb[fn->len + 2 + k] |= (q & 2 ? 4 : 0) | (q & 4 ? 3 : 0);
        }
    }
    for (k = 0; b->jit != NULL && b->jit->ta_len >> k != 0; k++)
        if (b->jit->ta_len >> k & 1)
            take_ta_length(ctx, job, k);
#if QJS_FIELD4
    if (b->jit != NULL && b->jit->wide_at != ctx->rt->wide_epoch)
        prof_drop_retired(ctx->rt, b->jit);
#endif
    take_sites(ctx, job, fn, b);
    take_accs(ctx, job, fn, b->jit);
    take_calls(ctx, job, fn, b->jit);
    pool = jj_alloc_raw(a, fn->npool * sizeof(uint64_t) + 8);
    tm = jj_alloc_raw(a, b->objlit_count * sizeof(int32_t) + 8);
    if (pool == NULL || tm == NULL)
        return;
    for (k = 0; k < fn->npool; k++) {
        JSFunctionBytecode *c;

        memcpy(&pool[k], &b->cpool[k], 8);
        if (JS_VALUE_GET_TAG(b->cpool[k]) != JS_TAG_FUNCTION_BYTECODE)
            continue;
        c = JS_VALUE_GET_PTR(b->cpool[k]);
        take_clos(job, fn, b, k, c);
        take_fn(ctx, job, c, 0);
    }
    vm = (uint8_t *)fn->varmem;
    /* a variable that an instruction run on the frame uses has its home there as well */
    if (b->jit != NULL && b->jit->sup == 2 && i == 0 && job->in.osr_pc != JJ_NO_OSR)
        for (k = 0; k < fn->len && job->lay.opsize[fn->code[k]] != 0; k += job->lay.opsize[fn->code[k]]) {
            int op = fn->code[k], m = op == ROP_close_local ? 0 : op == ROP_get_arg_el ? 1 : op == ROP_apply_arguments ? 2 : -1;
            JIns s;

            if (m < 0 || jj_decode(&job->lay, fn->code, fn->len, k, &s) < 0 || (uint32_t)s.v[m] >= fn->nvars)
                continue;
            if (vm == NULL)
                vm = jj_alloc(a, fn->nvars + 1);
            if (vm != NULL)
                vm[s.v[m]] = 1;
        }
    fn->varmem = vm;
    fn->pool = pool;
    for (k = 0; k < b->objlit_count; k++) {
        JSObjLitTemplate *t = &b->objlit_tab[k];

#if QJS_FIELD4
        if (t->shape != NULL && unlikely(t->shape->goes_wide)) {
            JSShape *wide = js_shape_wide(ctx->rt, t->shape, 63);

            if (wide != NULL) {
                js_free_shape(ctx->rt, t->shape);
                t->shape = wide;
            }
        }
#endif
        tm[k] = t->shape != NULL && t->shape->prop_count == (int)t->prop_count ? take_shape(ctx, job, t->shape) : -1;
    }
    fn->tmpl = tm;
    fn->tmused = jj_alloc(a, (size_t)b->objlit_count + 1);
    fn->ntmpl = b->objlit_count;
}

static uint16_t jit_type_of(JSValue v)
{
    int t = JS_VALUE_GET_TAG(v);

    if (JS_TAG_IS_FLOAT64(t))
        return JT_DBL;
    switch (t) {
    case JS_TAG_INT: return JT_INT;
    case JS_TAG_BOOL: return JT_BOOL;
    case JS_TAG_NULL: return JT_NULL;
    case JS_TAG_UNDEFINED: return JT_UNDEF;
    case JS_TAG_UNINITIALIZED: return JT_UNINIT;
    case JS_TAG_OBJECT: return JT_OBJ;
    case JS_TAG_STRING: case JS_TAG_STRING_ROPE: return JT_STR;
    default: return JT_OTHER;
    }
}

/* Fill a job for compiling `b` from `pc` on. 0: no memory. */
static int jit_is_function(JSValue v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && (JS_CLASS(JS_VALUE_GET_OBJ(v)) == JS_CLASS_BYTECODE_FUNCTION || JS_CLASS(JS_VALUE_GET_OBJ(v)) == JS_CLASS_C_FUNCTION);
}

/* Does the function call from one place, itself or by way of `call`, `apply` or Reflect.apply, more than one function? */
static int calls_several(const JJFn *fn)
{
    uint32_t i;

    for (i = 0; i < fn->ncalls; i++)
        if (fn->calls[i].n > 1 || (fn->calls[i].n == 1 && ((fn->calls[i].t[0].given != NULL && fn->calls[i].t[0].given->n > 1) ||
                                                           (fn->fb != NULL && (fn->fb[fn->calls[i].pc] & JF_SHAPE)))))
            return 1;
    return 0;
}

/*
 * One wrapper around many functions: `(fn) => (...args) => Reflect.apply(fn, this, args)`. What is noted belongs to the code, which all the closures
 * share, so it names several, or says "many"; but where one closure is called, its own variable holds one function, and that one is taken along. Before the
 * constants are looked at in take_fobjs, which finds the same closures.
 */
static void take_wrapped(JSContext *ctx, JSJitJob *job)
{
    enum { MANY = 64, FEW = 8 };        /* closures looked at; variables of a wrapper */
    JJInput *in = &job->in;
    JSJitRefs *r = &job->co->refs;
    JSObject *todo[MANY];
    uint32_t n = 0, at, i, k, done = in->nfns, nv = r->nv;

    for (i = 0; i < in->nfns && !calls_several(&in->fns[i]); i++)
        ;
    if (i == in->nfns)
        return;
    if (in->self_obj != NULL)
        todo[n++] = (JSObject *)in->self_obj;
    for (i = 0; i < nv && n < MANY; i++)
        if (JS_VALUE_GET_TAG(r->v[i]) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(r->v[i])) == JS_CLASS_BYTECODE_FUNCTION)
            todo[n++] = JS_VALUE_GET_OBJ(r->v[i]);
    for (at = 0; at < n; at++) {
        JSFunctionBytecode *b = todo[at]->u.func.function_bytecode;
        int many;

        if (jit_taken(job, b) < 0)
            continue;
        k = (uint32_t)jit_taken(job, b);
        if (b->is_lazy || todo[at]->u.func.var_refs == NULL)
            continue;
        many = b->closure_var_count <= FEW && calls_several(&in->fns[k]);
        for (i = 0; i < (uint32_t)b->closure_var_count && n < MANY; i++) {
            const JSVarRef *vr = todo[at]->u.func.var_refs[i];
            JSObject *p;

            if (vr == NULL || !vr->is_detached || vr->pvalue != &vr->value || JS_VALUE_GET_TAG(vr->value) != JS_TAG_OBJECT)
                continue;
            p = JS_VALUE_GET_OBJ(vr->value);
            if (JS_CLASS(p) != JS_CLASS_BYTECODE_FUNCTION)
                continue;
            if (jit_taken(job, p->u.func.function_bytecode) < 0 && (!many || take_fn(ctx, job, p->u.func.function_bytecode, 0) < 0))
                continue;
            for (k = 0; k < n && todo[k] != p; k++)
                ;
            if (k == n)
                todo[n++] = p;
        }
        for (; done < in->nfns; done++)
            take_rest(ctx, job, done);
    }
}

/* Whether the captured variable `k` of `b`, whose cell is `vr`, is a const that has its value: nothing writes it any more. */
static int jit_cell_fixed(JSRuntime *rt, const JSFunctionBytecode *b, uint32_t k, const JSVarRef *vr)
{
    const JSClosureVar *cv = &b->closure_var[k];
    int tag = JS_VALUE_GET_TAG(vr->value);

    if (!cv->is_const || vr->is_live || rt->jit->save != NULL ||
        !(cv->closure_type == JS_CLOSURE_LOCAL || cv->closure_type == JS_CLOSURE_ARG || cv->closure_type == JS_CLOSURE_REF ||
          cv->closure_type == JS_CLOSURE_MODULE_DECL || cv->closure_type == JS_CLOSURE_MODULE_IMPORT ||
          cv->closure_type == JS_CLOSURE_GLOBAL_DECL || cv->closure_type == JS_CLOSURE_GLOBAL_REF))
        return 0;
    return tag == JS_TAG_OBJECT || tag == JS_TAG_INT || tag == JS_TAG_BOOL || tag == JS_TAG_STRING || tag == JS_TAG_SYMBOL || tag == JS_TAG_UNDEFINED || tag == JS_TAG_NULL ||
           JS_TAG_IS_FLOAT64(tag);
}

/* What the function objects among the constants captured, and those found there. A variable that holds a function nearly always keeps it: the
   code compares it with what it is now, instead of finding out each time what function it is. */
static void take_fobjs(JSContext *ctx, JSJitJob *job)
{
    JJInput *in = &job->in;
    JSJitRefs *r = &job->co->refs;
    const void *seen[128];
    uint32_t i, k, cells = 0;

    in->fobjs = jj_alloc_raw(&in->arena, JJ_MAX_FOBJS * sizeof(JJFobj));
    in->cobjs = jj_alloc_raw(&in->arena, JJ_MAX_COBJS * sizeof(JJCobj));
    if (in->fobjs == NULL || in->cobjs == NULL)
        return;
    memset(seen, 0, sizeof(seen));
    for (i = 0; i < r->nv && in->nfobjs < JJ_MAX_FOBJS; i++) {
        JSObject *p;
        JSFunctionBytecode *b;
        uint32_t lo = 0, hi = in->nfobjs, n;
        uint64_t *c = NULL;

        if (JS_VALUE_GET_TAG(r->v[i]) != JS_TAG_OBJECT || JS_CLASS(p = JS_VALUE_GET_OBJ(r->v[i])) != JS_CLASS_BYTECODE_FUNCTION)
            continue;
        b = p->u.func.function_bytecode;
        while (lo < hi) {
            uint32_t mid = (lo + hi) / 2;

            if ((uintptr_t)in->fobjs[mid].obj < (uintptr_t)p)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo < in->nfobjs && in->fobjs[lo].obj == p)
            continue;
        n = p->u.func.var_refs == NULL || b->is_lazy ? 0 : (uint32_t)b->closure_var_count;
        if (jit_taken(job, b) < 0 || cells + n > 4096)
            n = 0;                          /* its code is not looked at */
        if (n != 0 && (c = jj_alloc(&in->arena, n * (2 * sizeof(uint64_t) + 2))) == NULL)
            return;
        cells += n;
        memmove(&in->fobjs[lo + 1], &in->fobjs[lo], (in->nfobjs - lo) * sizeof(JJFobj));
        in->nfobjs++;
        in->fobjs[lo] = (JJFobj){ p, b, c, n, 0, c != NULL ? (uint8_t *)(c + 2 * n) : NULL, c != NULL ? (uint8_t *)(c + 2 * n) + n : NULL };
        for (k = 0; k < n; k++) {
            const JSVarRef *vr = p->u.func.var_refs[k];
            uint32_t h;
            int fixed;

            if (vr == NULL || !vr->is_detached || vr->pvalue != &vr->value)
                continue;
            if (Y_IS(vr))
                y_promote_now((JSObject *)p->u.func.var_refs[k]);       /* its address is taken for one of an ordinary cell */
            c[2 * k] = (uint64_t)(uintptr_t)&vr->value;
            fixed = jit_cell_fixed(ctx->rt, b, k, vr);
            if (fixed && JS_VALUE_GET_TAG(vr->value) != JS_TAG_OBJECT) {
                if (!jit_ref(ctx->rt, r, vr->value))
                    return;
                memcpy(&c[2 * k + 1], &vr->value, sizeof(uint64_t));
                in->fobjs[lo].fixed[k] = 1;
                continue;
            }
            if (!fixed && !jit_is_function(vr->value))
                continue;
            h = (uint32_t)((uintptr_t)JS_VALUE_GET_OBJ(vr->value) >> 4) & 127;
            if (seen[h] != JS_VALUE_GET_OBJ(vr->value) && !jit_ref(ctx->rt, r, vr->value))
                return;
            seen[h] = JS_VALUE_GET_OBJ(vr->value);
            memcpy(&c[2 * k + 1], &vr->value, sizeof(uint64_t));
            in->fobjs[lo].fixed[k] = (uint8_t)fixed;
            if (fixed && in->ncobjs < JJ_MAX_COBJS && !jit_is_function(vr->value))
                in->cobjs[in->ncobjs++] = (JJCobj){ JS_VALUE_GET_OBJ(vr->value), JS_CLASS(JS_VALUE_GET_OBJ(vr->value)) };
        }
    }
}

static int js_jit_take(JSJitJob *job, JSFunctionBytecode *b, uint32_t pc, int framed, JSRegRun *f)
{
    JSContext *ctx = b->realm;
    JSRuntime *rt = ctx->rt;
    JSJit *J = rt->jit;
    JJInput *in = &job->in;
    JSJitCode *co = job->co;
    JJArena arena = in->arena;
    uint32_t i;

    J->turn++;
    jj_arena_reset(&arena);
    memset(in, 0, sizeof(*in));
    in->arena = arena;
    job->lay = J->lay;
    job->lay.ctx = ctx;
    take_nursery(ctx, &job->lay);
    job->lay.p_global_obj = &ctx->global_obj;
#if QJS_EMBED
    job->lay.host_state = ctx->rt->embed.hs;
#endif
    job->lay.no_text = ctx->rt->atom_array[JS_ATOM_empty_string];
    job->bytes = 0;
    job->globals = 0;
    in->lay = &job->lay;
    in->ctx = ctx;
    in->debug = J->shown || JS_DEBUG_THROWS(ctx) || JS_DEBUG_STOPS(ctx);
    in->osr_pc = framed ? pc : JJ_NO_OSR;
    in->global_obj = JS_VALUE_GET_OBJ(ctx->global_obj);
    in->array_shape = take_shape(ctx, job, ctx->array_shape);
    in->object_shape = take_shape(ctx, job, ctx->object_shape);
    in->null_shape = take_shape(ctx, job, ctx->null_shape);
    in->regexp_shape = take_shape(ctx, job, ctx->regexp_shape);
    memset(in->ta_shape, 0xff, sizeof(in->ta_shape));
    in->result_shape = -1;
    in->asyncfn = 0;
    in->inline_total = J->inl != 0 ? J->inl : JJ_INL_TOTAL;
    in->inline_floor = -in->inline_total;
    in->count = J->count;
    in->hot = J->hot;
    in->copies = J->copies;
    in->small = J->small;
    in->few = J->few;
    in->some = J->some;
    in->within = 0;
    in->verify = J->verify;
    in->dump = J->dump;
    in->exit_every = J->exit_every;
    job->lay.iter_plain = jit_iter_plain(b->realm);
    job->lay.regexp_keeps = jit_regexp_keeps;
    js_fnbc_gc_force_trace(rt, b);          /* its code may refer to anything from now on */
    {
        JSPlace q;
        JSShapeProperty *qs = find_own_property(&q, JS_VALUE_GET_OBJ(ctx->function_proto), JS_ATOM_apply);

        job->lay.fn_apply = NULL;
        if (qs != NULL && !(qs->flags & JS_PROP_TMASK) && js_args_apply_is_builtin(js_place_get(q)) != NULL && jit_ref(rt, &co->refs, js_place_get(q)))
            job->lay.fn_apply = JS_VALUE_GET_OBJ(js_place_get(q));
    }
    if (js_jit_only(rt, b) != NULL && jit_ref(rt, &co->refs, JIT_OBJVAL(b->jit_self)))
        in->self_obj = jit_take_lone(rt->jit, b);
    if (take_fn(ctx, job, b, 0) != 0)
        return 0;
    in->this_shape = b->func_kind == JS_FUNC_NORMAL && b->ctor != NULL && b->ctor->inst_shape[0] != NULL && b->ctor->inst_shape[1] == NULL && b->ctor->inst_shape[0]->prop_count == 0 ?
                     take_shape(ctx, job, b->ctor->inst_shape[0]) : -1;
    for (i = 0; i < in->nfns; i++)
        take_rest(ctx, job, i);
    take_wrapped(ctx, job);
#if QJS_JIT_DEBUG
    if (in->dump)
        for (i = 0; i < in->nfns; i++)
            fprintf(stderr, "taken along %u: line %d, %u bytes, flags %x, several %d\n", i, ((JSFunctionBytecode *)in->fns[i].b)->line_num, in->fns[i].len,
                    in->fns[i].flags, calls_several(&in->fns[i]));
#endif
    take_trans(ctx, job);
    memset(&in->self_new, 0, sizeof(in->self_new));
    in->self_new.fn = in->self_new.selffn = in->self_new.ishape = -1;
    if (in->self_obj != NULL && b->is_derived_class_constructor && !framed) {
        in->self_new.kind = JC_JS;
        in->self_new.obj = b;
        in->self_new.fobj = in->self_obj;
        in->self_new.ishape = take_instance(ctx, job, b->jit_self);
        in->self_new.icap = JS_INST_ROOM(b);
    }
    take_fobjs(ctx, job);
    if (f != NULL && framed) {
        uint32_t nr = in->fns[0].nregs, nv = in->fns[0].nvars, have = f->sf != NULL ? nv : jit_frame_vars(b);
        uint16_t *t = jj_alloc(&in->arena, (nr + nv) * sizeof(uint16_t) + 2);

        if (t == NULL)
            return 0;
        for (i = 0; i < nr; i++)
            t[i] = jit_type_of(f->fr[i]);
        for (i = 0; i < nv && i < have; i++)
            t[nr + i] = jit_type_of(f->var_buf[i]);
        in->osr_types = t;
    }
    if (in->arena.oom)
        return 0;
    co->nfns = in->nfns;
    co->fns = js_malloc_rt(rt, in->nfns * sizeof(co->fns[0]));
    if (co->fns == NULL)
        return 0;
    for (i = 0; i < in->nfns; i++)
        co->fns[i] = (JSFunctionBytecode *)in->fns[i].b;
    /* taken last: making the groups above may itself have moved them on */
    job->epoch = rt->ic_put_epoch;
    job->gen = rt->jit->gv_gen;
    job->co->born = rt->jit->ntaught;
    return 1;
}

/* ---- compiling ---- */

static uint64_t jit_now(void)
{
#if defined(_WIN32)
    return jwin_now();
#else
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
#endif
}

static void js_jit_run_job(JSJitJob *job)
{
    uint64_t t0 = jit_now();

    job->out.ok = 0;
    if (!jit_cancelled(&job->in))
        job->out.ok = jj_compile(&job->in, &job->out);
    job->ns = jit_now() - t0;
}

static void *js_jit_thread(void *arg)
{
    JSJit *J = arg;

    pthread_mutex_lock(&J->lock);
    for (;;) {
        JSJitJob *job, **p;

        while (J->todo == NULL && !J->quit)
            pthread_cond_wait(&J->wake, &J->lock);
        if (J->quit)
            break;
        job = J->todo;
        J->todo = job->next;
        pthread_mutex_unlock(&J->lock);
        js_jit_run_job(job);
        pthread_mutex_lock(&J->lock);
        job->next = NULL;
        for (p = &J->done; *p != NULL; p = &(*p)->next)
            ;
        *p = job;
        JS_RELAXED_STORE(J->ndone, J->ndone + 1);
    }
    pthread_mutex_unlock(&J->lock);
    return NULL;
}

static void js_jit_cancel(JSJitJob *job) { jit_cancel(&job->in); }

/* The function is being freed, and its code with it: the job goes on without an owner and its result is dropped. */
static void js_jit_drop_job(JSJit *J, JSJitJob *job)
{
    (void)J;
    jit_cancel(&job->in);
    job->co->job = NULL;
    job->co = NULL;
}

/* ---- installing ---- */

static void js_jit_perf_note(JSJit *J, const void *code, uint32_t len, const char *kind, JSFunctionBytecode *b, uint32_t pc)
{
    char name[64], file[1024];

    if (J->perf == NULL)
        return;
    /* as V8 writes them, which is what the tools around perf look for: ^ baseline, * optimized, ~ interpreted */
    fprintf(J->perf, "%lx %x JS:%s%s %s:%d:%d\n", (unsigned long)(uintptr_t)code, len,
            !strcmp(kind, "base") ? "^" : !strcmp(kind, "bytecode") ? "~" : "*'",
            JS_AtomGetStrRT(J->rt, name, sizeof(name), b->func_name),
            JS_AtomGetStrRT(J->rt, file, sizeof(file), b->filename), b->line_num, b->col_num);
    (void)pc;
    fflush(J->perf);
}

#if QJS_JIT_DEBUG
/* Name and place of a function, as one word each. */
static void jit_log_name(JSJit *J, FILE *to, const JSFunctionBytecode *b)
{
    char n[96], f[256], *q;

    JS_AtomGetStrRT(J->rt, n, sizeof(n), b->func_name);
    JS_AtomGetStrRT(J->rt, f, sizeof(f), b->filename);
    for (q = n; *q; q++)
        if (*q == ' ')
            *q = '_';
    for (q = f; *q; q++)
        if (*q == ' ')
            *q = '_';
    fprintf(to, "%s %s:%d", *n && strcmp(n, "<null>") ? n : "(anonymous)", f, b->line_num);
}

/* For a debugger: the interpreter's frames from f outwards, with what each of their functions has. */
__attribute__((used, noinline)) void js_jit_where(JSRuntime *rt, JSRegRun *f)
{
    for (; f != NULL; f = f->caller) {
        const JSFunctionBytecode *b = f->b;
        const JSJitFn *jf = b->jit;

        jit_log_name(rt->jit, stderr, b);
        JIT_SAY(" at %d, flags %x, entry %d, table %s, light %d, state %d, invalidated %d, failed %d, no entry %d, first %d\n", (int)(f->cap_ip - b->regvm_code), (unsigned)f->flags,
                b->jit_opt != NULL, f->jk == (const void *)regvm_threaded ? "plain" : f->jk == (const void *)regvm_base_table ? "base" : f->jk == (const void *)regvm_opt_table ? "opt" : f->jk == (const void *)regvm_prof_table ? "watch" : "other",
                b->regvm_light, jf ? (int)jf->state : -1, jf ? (int)jf->ninval : 0, jf ? (int)jf->nfailed : 0, jf ? (int)jf->no_entry : 0, b->jit_first);
    }
}

/* The functions of a compile with their instructions and what was seen there. */
static void jit_log_open(JSJit *J, JSJitJob *job, JSJitCode *co)
{
    char name[512];
    uint32_t i, pc;
    FILE *to;

    job->in.log = NULL;
    if (J->log == NULL)
        return;
    co->log_no = ++J->nlog;
    snprintf(name, sizeof(name), "%s/%u.txt", J->log_dir, co->log_no);
    to = fopen(name, "w");
    if (to == NULL)
        return;
    job->in.log = to;
    fprintf(to, "code %u entry %u framed %d ", co->log_no, co->pc, co->framed);
    jit_log_name(J, to, co->b);
    fputc('\n', to);
    for (i = 0; i < co->nfns; i++) {
        JSFunctionBytecode *b = co->fns[i];
        const JSJitFn *jf = b->jit;
        JIns ins;

        fprintf(to, "fn %u ", i);
        jit_log_name(J, to, b);
        fprintf(to, " args %d vars %d regs %d bytes %d\n", b->arg_count, b->var_count, regvm_frame_regs(b), b->regvm_len);
        for (pc = 0; jj_decode(&J->lay, b->regvm_code, (uint32_t)b->regvm_len, pc, &ins) >= 0; pc = ins.next) {
            int k, col, line = b->realm != NULL ? find_line_num(b->realm, b, pc + 1, &col) : 0;

            fprintf(to, "i %u %u %d %d", pc, ins.op, line, jf != NULL && jf->fb != NULL ? jf->fb[pc] : -1);
            for (k = 0; k < ins.nv; k++)
                fprintf(to, " %d", ins.v[k]);
            fputc('\n', to);
        }
        for (pc = 0; pc < job->in.fns[i].nsites; pc++) {
            static const char *const kind[] = { "empty", "own", "proto", "own_w", "add_w", "proto2", "global", "getter", "absent", "str", "obj", "num", "setter", "getter of its own", "setter of its own" };
            const JJSite *s = &job->in.fns[i].sites[pc];
            int k;

            if (s->n == 0 && !s->mega)
                continue;
            fprintf(to, "ic %u%s%s", pc, s->mega ? " many" : "", s->open ? " open" : "");
            for (k = 0; k < s->n; k++)
                fprintf(to, " %s:%d%s>%d+%u", kind[s->w[k].kind], s->w[k].shape, s->w[k].watched ? "w" : "", s->w[k].hshape, s->w[k].off);
            fputc('\n', to);
        }
        for (pc = 0; pc < job->in.fns[i].ncalls; pc++) {
            const JJCall *c = &job->in.fns[i].calls[pc];
            int k;

            fprintf(to, "ic call@%u%s", c->pc, c->n == JC_MANY ? " many" : c->n == 0 ? " none" : "");
            for (k = 0; k < c->n && c->n != JC_MANY; k++)
                fprintf(to, c->t[k].kind == JC_JS ? " js:%d%s" : " native:%d%s", c->t[k].kind == JC_JS ? c->t[k].fn : c->t[k].intrin, c->t[k].selffn >= 0 ? "+self" : "");
            fputc('\n', to);
        }
    }
}

/* After it was compiled: `why` it has no code, or the code. */
static void jit_log_close(JSJit *J, JSJitJob *job, JSJitCode *co, const char *why)
{
    const JJOutput *o = &job->out;
    FILE *to = job->in.log, *bin;
    char name[512];
    uint32_t i;

    if (J->log == NULL || to == NULL)
        return;
    job->in.log = NULL;
    fprintf(J->log, "%s %u %u %d %u %u %.3f ", why != NULL ? "refused" : "code", co->log_no, co->pc, co->framed, o->code_len, co->nfns, (double)job->ns / 1e6);
    jit_log_name(J, J->log, co->b);
    fprintf(J->log, " %s\n", why != NULL ? why : "");
    if (why == NULL) {
        fprintf(to, "base %lx len %u frame %u\n", (unsigned long)(uintptr_t)co->code, o->code_len, o->frame_size);
        for (i = 0; i < o->nmarks; i++)
            fprintf(to, "mark %u %u\n", o->marks[i].pos, o->marks[i].helper);
        for (i = 0; i < o->nrelocs; i++)
            fprintf(to, "call %u %u\n", o->relocs[i].pos, o->relocs[i].helper & ~JRL_TAIL);
        for (i = 0; i < co->nsites; i++)
            fprintf(to, "site %u %d\n", i, co->sites[i].bt == JN_NONE ? -1 : (int)jit_snap(co, co->sites[i].bt).cur_pc);
        for (i = 0; i < co->nexits; i++)
            fprintf(to, "exitno %u %u %u %u\n", i, co->exits[i].reason, co->exits[i].blame >> 16, co->exits[i].blame & 0xffff);
        snprintf(name, sizeof(name), "%s/%u.bin", J->log_dir, co->log_no);
        bin = fopen(name, "wb");
        if (bin != NULL) {
            fwrite(co->code != NULL ? co->code : o->code, 1, o->code_len, bin);     /* saved code is nowhere yet */
            fclose(bin);
        }
    }
    fclose(to);
}
#endif

static size_t block_part(size_t *n, size_t size)
{
    size_t at = *n;

    *n = (at + size + 7) & ~(size_t)7;
    return at;
}

/* Copy the result out of the job and put the code in memory. */
static int jit_place(JSRuntime *rt, JSJitJob *job)
{
    JSJit *J = rt->jit;
    JJOutput *o = &job->out;
    JSJitCode *co = job->co;
    size_t n = 0, e, s, m, w, sn, sa, v, c, p;
    uint8_t *q, *code;
    uint32_t i;
    int ok = 1, own = o->mapped == NULL;

    e = block_part(&n, o->nexits * sizeof(o->exits[0]));
    s = block_part(&n, o->nsites * sizeof(o->sites[0]));
    m = block_part(&n, o->nmaps * sizeof(o->maps[0]));
    w = block_part(&n, o->nwords * sizeof(o->words[0]));
    sn = block_part(&n, jit_pack_snaps(o->snaps, o->nsnaps, NULL, NULL));
    sa = block_part(&n, (o->nsnaps + JIT_SNAP_RUN - 1) / JIT_SNAP_RUN * sizeof(co->snap_at[0]));
    v = block_part(&n, o->nvobjs * sizeof(o->vobjs[0]));
    c = block_part(&n, o->nconsts * sizeof(o->consts[0]));
    p = block_part(&n, o->npatches * sizeof(o->patches[0]));
    q = js_malloc_rt(rt, n + 8);
    if (q == NULL)
        return 0;
    co->block = q;
#define PART(f, at, cnt) co->f = memcpy(q + (at), o->cnt ? (const void *)o->f : (const void *)q, o->cnt * sizeof(o->f[0]))
    PART(exits, e, nexits);
    PART(sites, s, nsites);
    PART(maps, m, nmaps);
    PART(words, w, nwords);
    PART(vobjs, v, nvobjs);
    PART(consts, c, nconsts);
    PART(patches, p, npatches);
#undef PART
    co->snaps = q + sn;
    co->snap_at = (uint32_t *)(void *)(q + sa);
    jit_pack_snaps(o->snaps, o->nsnaps, co->snaps, co->snap_at);
    co->nexits = o->nexits;
    co->nsites = o->nsites;
    co->npatches = o->npatches;
    co->nvobjs = o->nvobjs;
    co->exits_at = o->at_exits;
    co->frame_size = o->frame_size;
    co->save_at = o->save_at;
    co->ninstr = o->code_len - (o->table != NULL && own ? (uint32_t)(o->code_len - ((uint8_t *)o->table - o->code)) : 0);
    if (o->table != NULL)
        o->table[JJ_LINK_SELF] = (uint64_t)(uintptr_t)co;
    if (o->mapped != NULL) {
        co->mapped = 1;
        co->table = o->table;
        co->len = o->code_len;
        co->code = (uint8_t *)o->mapped;
        return 1;
    }
    code = js_jit_mem_alloc(J->mem, o->code_len, 1);
    if (code == NULL)
        return 0;
    if (js_jit_mem_begin(J->mem, code, o->code_len) != 0) {
        js_jit_mem_free(J->mem, code, o->code_len);
        return 0;
    }
    if (o->table != NULL)
        co->table = (uint64_t *)(code + ((uint8_t *)o->table - o->code));
    else
        memcpy(o->code + o->self_pos, &co, 8);
    memcpy(code, o->code, o->code_len);
    for (i = 0; i < o->nrelocs && ok; i++)
        ok = js_jit_link_helper(J->mem, code + o->relocs[i].pos, J->helper[o->relocs[i].helper & ~JRL_TAIL], (o->relocs[i].helper & JRL_TAIL) != 0) == 0;
    js_jit_mem_end(J->mem);
    if (!ok) {
        js_jit_mem_free(J->mem, code, o->code_len);
        return 0;
    }
    co->len = o->code_len;
    co->code = code;
    return 1;
}

/* The code that `co` is to replace, if any. */
static JSJitCode *jit_older(const JSJitCode *co)
{
    JSJitCode *o;

    for (o = co->b->jit->code; o != NULL; o = o->next)
        if (o != co && o->early == JIT_AGAIN && !o->dead && o->pc == co->pc && o->framed == co->framed)
            break;
    return o;
}

/* Take a code record that never became code out of its function and free it. */
static void jit_code_drop(JSRuntime *rt, JSJitCode *co)
{
    JSJitCode **p, *o = jit_older(co);

    if (o != NULL) {
        o->early = JIT_EARLY;               /* it stays, and asks again */
        o->polls = 0;
    }
    for (p = &co->b->jit->code; *p != NULL && *p != co; p = &(*p)->next)
        ;
    if (*p == co)
        *p = co->next;
    jit_code_free(rt, co);
}

/* The optimizer has no code for this entry, and would not have any the next time. */
static void jit_failed(JSRuntime *rt, JSJitCode *co, const char *why)
{
    JSJit *J = rt->jit;
    JSJitFn *jf = co->b->jit;

    J->st_fail++;
#if QJS_JIT_DEBUG
    if (J->verify && why != NULL && !strcmp(why, "code size"))
        abort();                        /* nothing in the program is a reason for that: it would only be slow, and nobody would know */
#endif
    if (J->stats > 1) {
        char name[64];

        JIT_SAY("jit: no code for %s@%u%s: %s\n", JS_AtomGetStrRT(rt, name, sizeof(name), co->b->func_name), co->pc,
                co->framed ? " (framed)" : "", why ? why : "?");
    }
    if (co->pc == 0 && !co->framed && jf->bare)
        jf->bare = 0;                       /* on the interpreter's frame it may do */
    else if (co->pc == 0)
        jf->no_entry = 1;
    else if (jf->nfailed < JIT_MAX_FAILED)
        jf->failed[jf->nfailed++] = co->pc;
    if (jf->nfailed == JIT_MAX_FAILED)
        jf->state = JIT_REFUSED;
}

/* Notes the shapes that the code makes objects with. 0: they need more room by now than it gives them. */
static int jit_made_shapes(JSRuntime *rt, const JSJitJob *job, JSJitCode *co)
{
    uint32_t i, n = job->in.nshapes < co->refs.nsh ? job->in.nshapes : co->refs.nsh;

    for (i = 0; i < n; i++) {
        const JJShape *s = &job->in.shapes[i];
        JSShape *sh = co->refs.sh[i];

        if (!s->made || s->sh != sh)
            continue;
        if (jit_shape_want(sh) != s->want)
            return 0;
        if (co->refs.made == NULL && (co->refs.made = js_mallocz_rt(rt, n / 8 + 1)) == NULL)
            return 1;
        co->refs.nmade = n;
        co->refs.made[i / 8] |= (uint8_t)(1 << (i & 7));
        sh->want |= JS_WANT_CODED;
        js_shape_root(sh)->want |= JS_WANT_CODED;
    }
    return 1;
}

static void js_jit_finish(JSRuntime *rt, JSJitJob *job)
{
    JSJit *J = rt->jit;
    JSJitCode *co = job->co, *old;
    JSFunctionBytecode *b;

    J->st_ns += job->ns;
    if (co == NULL)
        return;
    b = co->b;
    co->job = NULL;
    job->co = NULL;
    /* what it was made for changed while it was made: a later tick asks again */
    if (co->dead || b->jit->state != JIT_READY || (job->out.uses_put_epoch && job->epoch != rt->ic_put_epoch) ||
        (job->globals && job->gen != J->gv_gen) || (job->out.uses_iter && b->realm->iter_same[0] == NULL)) {
        jit_code_drop(rt, co);
        return;
    }
    if (job->out.ok && !jit_made_shapes(rt, job, co)) {
        jit_code_drop(rt, co);
        return;
    }
    job->co = co;
    if (!job->out.ok || !jit_place(rt, job)) {
        job->co = NULL;
#if QJS_JIT_DEBUG
        jit_log_close(J, job, co, job->out.ok ? "memory" : job->out.why);
#endif
        if (jit_older(co) != NULL) {
            jit_code_drop(rt, co);
            return;
        }
        jit_failed(rt, co, job->out.ok ? "memory" : job->out.why);
        jit_code_drop(rt, co);
        js_jit_set_tab(rt, b);
        return;
    }
    job->co = NULL;
    co->uses = (uint8_t)((job->out.uses_put_epoch ? JIT_USES_PUT_EPOCH : 0) | (job->globals ? JIT_USES_GLOBALS : 0) |
                          (job->out.uses_iter ? JIT_USES_ITER : 0));
#if QJS_JIT_DEBUG
    jit_log_close(J, job, co, NULL);
#endif
    J->st_opt++;
    J->st_bytes += co->len;
    b->jit->code_made += co->len;
    jit_form(rt, b)->made = b->jit->code_made;
    if ((old = jit_older(co)) != NULL) {
        old->early = JIT_OLD;
        old->polls = 0;
        J->nold++;
    }
    if (!co->framed) {
        b->jit_opt = co;
        b->jit_nat = co->code;
        b->jit_any = b->jit->ctor || jit_counts_args(b) ? NULL : co->code;
        b->regvm_light_fast = 0;            /* the interpreter's calls look at jit_opt on the way they take then */
    }
    js_jit_set_tab(rt, b);
    js_jit_perf_note(J, co->code, co->len, co->framed ? "jit-loop" : "jit", b, co->pc);
    if (J->stats > 1) {
        char name[64];

        uint32_t i, blind = 0;

        for (i = 0; i < job->in.nfns; i++)
            blind += (job->in.fns[i].flags & (JFN_AOT | JFN_SELF)) == JFN_AOT;
        JIT_SAY("jit: %s@%u%s: %d bytes of bytecode, %u functions (%u of %u taken along without a profile), %u bytes of code, %.2f ms, thrown away %u + %u times\n",
                JS_AtomGetStrRT(rt, name, sizeof(name), b->func_name), co->pc, co->framed ? " (framed)" : "", b->regvm_len, co->nfns, blind, job->in.nfns, co->len,
                (double)job->ns / 1e6, b->jit->ninval, b->jit->ncold);
    }
}

/* Put finished code in place, and ask for what waited for room. */
static __attribute__((noinline)) void js_jit_install(JSJit *J)
{
    JSJitJob *l;

    pthread_mutex_lock(&J->lock);
    l = J->done;
    J->done = NULL;
    JS_RELAXED_STORE(J->ndone, 0);
    pthread_mutex_unlock(&J->lock);
    while (l != NULL) {
        JSJitJob *next = l->next;

        js_jit_finish(J->rt, l);
        jj_arena_count(&l->in.arena);
        if (l->in.arena.host != NULL && l->in.arena.host->in_use > J->mem_limit) {
            jj_arena_free(&l->in.arena);        /* a host counts it with the code */
            l->arena = 0;
        }
        J->jobs_out--;
        l->next = J->free;
        J->free = l;
        l = next;
    }
    while (J->free != NULL && !list_empty(&J->want)) {
        JSJitFn *jf = list_entry(J->want.next, JSJitFn, wlink);

        list_del(&jf->wlink);
        jf->waits = 0;
        if (jf->state == JIT_READY && !jf->no_entry)
            js_jit_request(jf->b->realm, jf->b, 0, !jit_unframed(jf->b), NULL);
    }
}

/* At a poll: also free code nobody runs any more. */
static void js_jit_job_poll(JSJit *J)
{
    if (JS_RELAXED_LOAD(J->ndone) != 0)
        js_jit_install(J);
    if (J->jobs_out == 0 && J->idle >= 0 && ++J->idle > JIT_IDLE_POLLS) {
        JSJitJob *job;

        for (job = J->free; job != NULL; job = job->next) {
            if (job->arena)
                jj_arena_free(&job->in.arena);
            job->arena = 0;
        }
        J->idle = -1;
    }
    if (J->nold) {
        struct list_head *el, *el1;

        J->nold = 0;
        list_for_each_safe(el, el1, &J->codes) {
            JSJitCode *co = list_entry(el, JSJitCode, link);

            if (co->early != JIT_OLD)
                continue;
            if (++co->polls < JIT_OLD_POLLS && jit_live(J->rt, co)) {
                J->nold++;
                continue;
            }
#if QJS_JIT_DEBUG
            J->log_why = "old";
#endif
            jit_kill(J->rt, co);
#if QJS_JIT_DEBUG
            J->log_why = NULL;
#endif
        }
    }
    if (J->ndead)
        jit_sweep(J->rt);
}

/* ---- asking for code ---- */

static void js_jit_start2(JSJit *J);

static void js_jit_request(JSContext *ctx, JSFunctionBytecode *b, uint32_t pc, int framed, JSRegRun *f)
{
    JSRuntime *rt = ctx->rt;
    JSJit *J = rt->jit;
    JSJitFn *jf = b->jit;
    JSJitCode *co;
    JSJitJob *job;

    if (QJS_JIT_AHEAD || jf == NULL || jf->state != JIT_READY || J->mode < JS_JIT_FULL || (pc == 0 && jf->no_entry) || J->tight || im_only(J))
        return;
    for (co = jf->code; co != NULL; co = co->next)
        if (co->pc == pc && co->framed == framed && !co->dead && co->early != JIT_AGAIN)
            return;                         /* there, or being made */
#if QJS_JIT_DEBUG
    {
        char name[64];

        if ((J->only != NULL && strcmp(J->only, JS_AtomGetStrRT(rt, name, sizeof(name), b->func_name)) != 0) ||
            (J->max >= 0 && J->st_opt >= (uint64_t)J->max))
            return;
    }
#endif
    js_jit_start(J);
    job = J->free;
    if (job == NULL) {
        /* all busy: the next tick asks again, or, for a function known to be hot, the next free job */
        if (jf->seeded && !jf->waits && pc == 0) {
            jf->waits = 1;
            list_add_tail(&jf->wlink, &J->want);
        }
        return;
    }
    if (J->ctx != b->realm)
        js_jit_selfs_init(J, b->realm);
    if (!job->arena) {
        if (jj_arena_init(&job->in.arena, js_jit_host(rt)) != 0)
            return;
        job->arena = 1;
    }
    co = js_mallocz_rt(rt, sizeof(*co));
    if (co == NULL)
        return;
    J->free = job->next;
    job->next = NULL;
    co->b = b;
    co->pc = pc;
    co->framed = (uint8_t)framed;
    co->next = jf->code;
    jf->code = co;
    list_add_tail(&co->link, &J->codes);
    co->job = job;
    job->co = co;
    if (!js_jit_take(job, b, pc, framed, f)) {
        co->job = NULL;
        job->co = NULL;
        if (jit_older(co) == NULL)
            jit_failed(rt, co, "snapshot");
        jit_code_drop(rt, co);
        job->next = J->free;
        J->free = job;
        return;
    }
#if QJS_JIT_DEBUG
    jit_log_open(J, job, co);
#endif
    if (J->save != NULL)
        im_made(rt, jf, job);
    if (J->sync || !J->threaded) {
        js_jit_run_job(job);
        js_jit_finish(rt, job);
        job->next = J->free;
        J->free = job;
        return;
    }
    J->jobs_out++;
    J->idle = 0;
    if (jf->seeded && !J->hurry && ctx->interrupt_counter > JIT_SPEED_TICK)
        ctx->interrupt_counter = JIT_SPEED_TICK;
    {
        JSJitJob **p;
        int waits;

        pthread_mutex_lock(&J->lock);
        waits = J->todo != NULL;
        for (p = &J->todo; *p != NULL; p = &(*p)->next)
            ;
        *p = job;
        pthread_cond_signal(&J->wake);
        pthread_mutex_unlock(&J->lock);
        if (waits && !J->threaded2 && !J->one_thread)
            js_jit_start2(J);
    }
}
