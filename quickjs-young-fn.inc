/*
 * Function objects in the nursery, and the captured variables they name.
 *
 * Such a function object counts nothing it names. The variables are ordinary cells: one that nothing counts is on the list of the runtime, which has a
 * reference to each, until a collection of the nursery has seen which functions live; those count what they name then.
 */

/* So many places are free after the list has grown. Without memory for it they are what the cells take that cannot do without one. */
#define JS_CELLS_SPARE 32
static_assert(JS_CLOSURE_INLINE_REFS <= JS_CELLS_SPARE, "the variables of one function fit");

/* Room for `n` cells more on the list, at most JS_CELLS_SPARE; false without memory for it. */
static inline bool js_cells_room(JSRuntime *rt, uint32_t n)
{
    uint32_t cap = rt->cells.cap ? rt->cells.cap * 2 : 128;
    JSVarRef **v;

    if (likely(rt->cells.n + JS_CELLS_SPARE < rt->cells.cap))
        return true;
    v = js_realloc_rt(rt, rt->cells.v, cap * sizeof(*v));
    if (v == NULL)
        return rt->cells.n + n <= rt->cells.cap;
    rt->cells.v = v;
    rt->cells.cap = cap;
    return true;
}
/* The runtime ends. Function objects in the nursery name cells without counting them; after a reconcile they do. */
static void js_cells_end(JSRuntime *rt)
{
    if (rt->cells.n != 0)
        js_drc_reconcile(rt);
    while (rt->cells.n != 0)
        free_var_ref(rt, rt->cells.v[--rt->cells.n]);
    js_free_rt(rt, rt->cells.v);
    rt->cells.v = NULL;
    rt->cells.cap = 0;
}
/* A young collection is about to start. A cell only the list has, and nursery function objects, which count nothing, does not keep the
   nursery object it holds: the collection counts that again when it finds one of those functions alive. */
static void js_cells_hold(JSRuntime *rt)
{
    uint32_t i;

    for (i = rt->cells.seen; i < rt->cells.n; i++) {
        JSVarRef *c = rt->cells.v[i];

        if (JS_REF_COUNT(c) == 1 && !JS_GC_ENROLLED(c) && c->is_detached && JS_VALUE_GET_TAG(c->value) == JS_TAG_OBJECT && Y_IS(JS_VALUE_GET_OBJ(c->value)) &&
            !JS_GC_ENROLLED(JS_VALUE_GET_OBJ(c->value))) {
            JS_REF_COUNT(JS_VALUE_GET_OBJ(c->value))--;
            c->is_lexical = Y_CELL_HELD;
        }
    }
}

/* Give up the cells no compiled frame names any more. Their closures, which all count them now, keep those they have. */
static void js_cells_sweep(JSRuntime *rt)
{
    uint32_t i, m = rt->cells.n;

    rt->cells.n = rt->cells.seen;
    for (i = rt->cells.seen; i < m; i++) {
        JSVarRef *c = rt->cells.v[i];

        if (c->is_lexical == Y_CELL_HELD) {
            c->is_lexical = 0;
            c->value = JS_UNDEFINED;        /* it died with the nursery */
        }
        free_var_ref(rt, c);
    }
}

/* Nothing counts the cell, but compiled frames and function objects in the nursery may name it: it goes on the list of cells, which has a reference to each. */
static void js_cell_listed(JSRuntime *rt, JSVarRef *c)
{
    JS_REF_COUNT(c) = 1;
    if (js_cells_room(rt, 1))
        rt->cells.v[rt->cells.n++] = c;          /* without room it stays until the runtime goes */
}

/* The engine is about to free what nobody names. */
static void js_cells_look(JSRuntime *rt)
{
    rt->cells.seen = 0;
#if QJS_JIT
    js_jit_cells_look(rt);
#endif
}

/*
 * The size class of the nursery whose cells hold a function object with `room` words of properties and captured variables. Above 12 words these
 * are the cells of plain objects with 16, 24 and 31 fields, which begin inside what a function object is without its properties, and then those
 * of arrays with 32 elements and one property.
 */
#define JS_FN_ROOM_MAX 33
#define JS_FN_ROOM_LESS ((uint32_t)((sizeof(JSObject) - offsetof(JSObject, u) + 7) / 8))
#define JS_FN_CLS_LONG (Y_CLS_LONG + 3)
static_assert(JS_CLOSURE_INLINE_REFS + 3 <= JS_FN_ROOM_MAX, "a function with its variables in one block fits");
static inline __attribute__((always_inline)) uint32_t js_fn_room_class(uint32_t room)
{
    return room <= 4 ? 13 : room <= 8 ? 14 : room <= 12 ? 15 : room <= 16 - JS_FN_ROOM_LESS ? 21 : room <= 24 - JS_FN_ROOM_LESS ? 22 :
           room <= 31 - JS_FN_ROOM_LESS ? 23 : JS_FN_CLS_LONG;
}

/* The nursery's size class for function objects of `c`; 0: they are ordinary ones. */
static inline uint32_t js_young_fn_class(JSContext *ctx, JSFunctionBytecode *c, JSShape *sh)
{
    uint32_t room = sh->prop_size + c->closure_var_count;
    JSAtomStruct *name = ctx->rt->atom_array[c->func_name == JS_ATOM_NULL ? JS_ATOM_empty_string : __JS_AtomIsTaggedInt(c->func_name) ? JS_ATOM_NULL :
                                             c->func_name];

    if (sizeof(JSValue) != 8)
        return 0;
#if QJS_JIT
    if (c->jit_clos < 2)                    /* compiled code may know the only one there is, which stays an ordinary object */
        return 0;
#endif
    if (c->need_home_object || c->closure_var_count > JS_CLOSURE_INLINE_REFS || room > JS_FN_ROOM_MAX || sh->prop_size > JS_OBJ_INLINE_PROPS || !JS_RELAXED_LOAD(y_interp_on) || !y_mine(ctx) ||
        name == NULL || name->atom_type != JS_ATOM_TYPE_STRING || ctx->rt->class_array[JS_CLASS_BYTECODE_FUNCTION].exotic)
        return 0;
    return js_fn_room_class(room);
}

/* Write the function object of `c` into a cell of the nursery, whose first word is `head`. */
static inline __attribute__((always_inline)) JSObject *js_young_fn_fill(JSContext *ctx, JSFunctionBytecode *c, JSShape *sh, uint8_t *cell, uint64_t head, uint32_t si)
{
    JSObject *p = (JSObject *)(cell + 8);

    *(uint64_t *)cell = head;
    *(uint32_t *)p = si;
    memset((uint8_t *)p + offsetof(JSObject, class_id) - 2, 0, 8);
    p->extensible = true;
    p->is_constructor = c->has_prototype;
    p->prop_inline_cap = sh->prop_size;
    p->class_id = JS_CLASS_BYTECODE_FUNCTION;
    p->values_inline = c->closure_var_count != 0;
    p->arr_kind = 0x80;
    *(uint16_t *)((uint8_t *)p + 22) = (uint16_t)(ctx->rt->nursery->ep48 >> 48);
    p->shape = sh;
    p->prop = (JSProperty *)(p + 1);
    p->prop[0].u.value = js_int32(c->defined_arg_count);
    p->prop[1].u.value = JS_MKPTR(JS_TAG_STRING, ctx->rt->atom_array[c->func_name == JS_ATOM_NULL ? JS_ATOM_empty_string : c->func_name]);
    if (c->has_prototype) {                     /* JS_AUTOINIT_ID_PROTOTYPE */
#if QJS_NAN_BOXING64
        p->prop[2].u.init = (uintptr_t)ctx;
#else
        p->prop[2].u.init.realm_and_id = (uintptr_t)ctx;
        p->prop[2].u.init.opaque = NULL;
#endif
    }
    p->u.func.function_bytecode = c;
    p->u.func.home_object = NULL;
    p->u.func.var_refs = c->closure_var_count != 0 ? (JSVarRef **)(p->prop + p->prop_inline_cap) : NULL;
    return p;
}

/* A function object in the nursery, whose variables the caller fills in. It counts nothing it names: its bytecode belongs to the maker's, its cells to
   the maker or to the list of cells, and what those let go is freed by a collection at the earliest, which begins with the nursery. The first
   two of a function are ordinary objects, since compiled code may know the only one there is. NULL: make an ordinary one. */
static inline JSObject *js_young_fn_in(JSContext *ctx, JSFunctionBytecode *c, JSShape *sh, uint32_t cls)
{
    static uint8_t bsis[3];
    uint32_t si;
    YNursery *yn = ctx->rt->nursery;
    YCls *yk;
    YSite *ys;
    uint8_t *cell;

    yk = &yn->cls[cls];
    si = c->y_site;
    if (unlikely(si == 0) && yn->site_n < countof(yn->site))
        si = c->y_site = (uint16_t)yn->site_n++;
    ys = &yn->site[si];
    if (unlikely(ys->pre) && (++ys->tick & 63))
        return NULL;
    if (unlikely((uintptr_t)yk->bump + yk->stride > (uintptr_t)yk->end)) {
        uint32_t bsi;

        if (cls <= 15) {
            if (!bsis[cls - 13])
                bsis[cls - 13] = (uint8_t)(arena_get_size_index(sizeof(JSMallocBlockHeader) + sizeof(JSObject) + (4 + 4 * (cls - 13)) * 8) + 1);
            bsi = bsis[cls - 13] - 1u;
        } else if (cls == JS_FN_CLS_LONG) {
            assert(y_long_room[JS_FN_CLS_LONG - Y_CLS_LONG] == 32);
            bsi = (uint32_t)arena_get_size_index(sizeof(JSMallocBlockHeader) + sizeof(JSObject) + JS_FN_ROOM_MAX * 8);
        } else {
            bsi = JS_RELAXED_LOAD(js_plain_obj_bsi[cls == 21 ? 16 : cls == 22 ? 24 : 31]);
        }
        if (bsi >= JS_ARENA_BLOCK_SIZE_COUNT)
            return NULL;
        if (!qjs_y_refill(ctx, cls, bsi, JS_PLAIN_GCBYTE()))
            return NULL;
    }
    ys->made++;
    cell = yk->bump;
    yk->bump = cell + yk->stride;
    assert(yk->stride >= 8 + sizeof(JSObject) + ((size_t)sh->prop_size + c->closure_var_count) * 8);
    return js_young_fn_fill(ctx, c, sh, cell, yk->hdrw, si);
}
static inline JSObject *js_young_fn(JSContext *ctx, JSFunctionBytecode *c, JSShape *sh)
{
    const uint32_t cls = js_young_fn_class(ctx, c, sh);

    return cls == 0 ? NULL : js_young_fn_in(ctx, c, sh, cls);
}

/* The interpreter's function object in the nursery. Its variables are ordinary ones: a new one is on the list of cells until a collection has seen which
   functions live. NULL: make an ordinary one, nothing was done that matters. */
static JSObject *js_young_closure(JSContext *ctx, JSFunctionBytecode *b, JSVarRef **cur_var_refs, JSStackFrame *sf)
{
    JSShape *sh = ctx->closure_shape[JS_FUNC_NORMAL * 2 + b->has_prototype];
    JSVarRef *refs[JS_CLOSURE_INLINE_REFS], *vr;
    JSObject *p;
    uint32_t cls;
    int i;

#if QJS_AOT
    if (unlikely(b->is_lazy))
        js_aot_closure_body(ctx, b);
#endif
    if (b->func_kind != JS_FUNC_NORMAL || sf == NULL || sh == NULL || sh->proto != object_or_null(ctx->class_proto[JS_CLASS_BYTECODE_FUNCTION]) ||
        (cls = js_young_fn_class(ctx, b, sh)) == 0 || !js_cells_room(ctx->rt, b->closure_var_count))
        return NULL;
    for (i = 0; i < b->closure_var_count; i++) {
        const JSClosureVar *cv = &b->closure_var[i];

        if (cv->closure_type != JS_CLOSURE_LOCAL && cv->closure_type != JS_CLOSURE_ARG) {
            refs[i] = cur_var_refs[cv->var_idx];
            continue;
        }
        vr = get_var_ref(ctx, sf, cv->var_idx, cv->closure_type == JS_CLOSURE_ARG);
        if (vr == NULL) {
            JS_FreeValue(ctx, JS_GetException(ctx));    /* the ordinary one fails again, or does not */
            return NULL;
        }
        if (JS_REF_COUNT(vr) == 1)
            js_cell_listed(ctx->rt, vr);
        else
            JS_REF_COUNT(vr)--;
        refs[i] = vr;
    }
    p = js_young_fn_in(ctx, b, sh, cls);
    if (p != NULL)
        for (i = 0; i < b->closure_var_count; i++)
            p->u.func.var_refs[i] = refs[i];
    return p;
}
