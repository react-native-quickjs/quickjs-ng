/* A debugger that comes to a program that runs: the functions of a script that was compiled without its stops get code that has them.

   The script is compiled once more, and each function of it that no frame runs gets the code of the function at the same place. Its captured
   variables stay: they are matched by their names. Functions that are still running, and those whose
   counterpart is not certain, keep the code they have, and no breakpoint stops them. */

#if JS_ENABLE_DEBUGGER
typedef struct JSOwnStopSwap {
    JSFunctionBytecode *from, *to; /* `to`: NULL if the function keeps its code */
} JSOwnStopSwap;

typedef struct JSOwnStopList {
    JSFunctionBytecode **b;
    int count, size;
    bool failed;
} JSOwnStopList;

static void js_own_stops_push(JSOwnStopList *l, JSFunctionBytecode *b)
{
    if (l->count == l->size) {
        int size = l->size ? l->size * 2 : 64;
        JSFunctionBytecode **p = (realloc)(l->b, sizeof(*p) * size);

        if (!p) {
            l->failed = true;
            return;
        }
        l->b = p;
        l->size = size;
    }
    l->b[l->count++] = b;
}

/* `b` and all functions in it */
static void js_own_stops_tree(JSContext *ctx, JSOwnStopList *l, JSFunctionBytecode *b)
{
    int i, first = l->count;

    js_own_stops_push(l, b);
    for (; first < l->count && !l->failed; first++) {
        b = l->b[first];
        if (b->is_lazy && !js_is_late(b) && js_ready_function(ctx, b))
            continue;
        for (i = 0; b->cpool && i < b->cpool_count; i++)
            if (JS_VALUE_GET_TAG(b->cpool[i]) == JS_TAG_FUNCTION_BYTECODE)
                js_own_stops_push(l, JS_VALUE_GET_PTR(b->cpool[i]));
    }
}

static int js_own_stops_order(const JSFunctionBytecode *a, const JSFunctionBytecode *b)
{
    if (a->line_num != b->line_num)
        return a->line_num < b->line_num ? -1 : 1;
    if (a->col_num != b->col_num)
        return a->col_num < b->col_num ? -1 : 1;
    if (a->source_len != b->source_len)
        return a->source_len < b->source_len ? -1 : 1;
    return 0;
}

static int js_own_stops_compare(const void *a, const void *b)
{
    return js_own_stops_order(*(JSFunctionBytecode *const *)a, *(JSFunctionBytecode *const *)b);
}

/* Whether they capture the same variables in the same order, from the same places of the function around them */
static bool js_own_stops_same_captures(const JSFunctionBytecode *a, const JSFunctionBytecode *b)
{
    int i;

    if (a->closure_var_count != b->closure_var_count)
        return false;
    for (i = 0; i < a->closure_var_count; i++) {
        const JSClosureVar *x = &a->closure_var[i], *y = &b->closure_var[i];

        if (x->var_name != y->var_name || x->closure_type != y->closure_type || x->var_idx != y->var_idx)
            return false;
    }
    return true;
}

/* Which captured variable of `from` each one of `to` is; false if that is not certain. A function whose body was read late lists them in
   the order of the text, and perhaps some it does not use; one that was parsed at once in the order in which they were looked up. */
static bool js_own_stops_map(const JSFunctionBytecode *from, const JSFunctionBytecode *to, int *map)
{
    int i, j;

    if (to->closure_var_count > from->closure_var_count)
        return false;
    for (i = 0; i < to->closure_var_count; i++) {
        const JSClosureVar *y = &to->closure_var[i];
        int at = -1;

        for (j = 0; j < from->closure_var_count; j++) {
            const JSClosureVar *x = &from->closure_var[j];

            if (x->var_name != y->var_name)
                continue;
            if (at >= 0)
                return false; /* two of one name */
            at = j;
            if (x->is_lexical != y->is_lexical || x->is_const != y->is_const || x->var_kind != y->var_kind)
                return false;
        }
        for (j = 0; j < i; j++)
            if (to->closure_var[j].var_name == y->var_name)
                return false;
        if (at < 0)
            return false;
        if (map)
            map[i] = at;
    }
    return true;
}

/* The function object gets the code. Its references are put in the order of that. */
static bool js_own_stops_give(JSRuntime *rt, JSObject *p, JSFunctionBytecode *from, JSFunctionBytecode *to)
{
    JSVarRef **refs = p->u.func.var_refs, **old;
    const int count = from->closure_var_count, used = to->closure_var_count;
    int *map, i;

    if (count) {
        if (!refs)
            return false;
        old = (malloc)((sizeof(*old) + sizeof(*map)) * count);
        if (!old)
            return false;
        map = (int *)(old + count);
        if (!js_own_stops_map(from, to, map)) {
            (free)(old);
            return false;
        }
        memcpy(old, refs, sizeof(*old) * count);
        for (i = 0; i < used; i++) {
            refs[i] = old[map[i]];
            old[map[i]] = NULL;
        }
        for (i = used; i < count; i++)
            refs[i] = NULL;
        p->u.func.function_bytecode = to;
        for (i = 0; i < count; i++)
            if (old[i])
                free_var_ref(rt, old[i]);
        (free)(old);
    }
    p->u.func.function_bytecode = to;
    /* that of `const f = () => 1` is found out in one of them only */
    if (to->func_name == JS_ATOM_NULL && from->func_name != JS_ATOM_NULL)
        to->func_name = JS_DupAtomRT(rt, from->func_name);
    js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, to));
    JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, from)); /* not the last one: JS_AddScriptStops has it */
    return true;
}

/* The function of the sorted list that is at the place of `b`; NULL: none, or it is not certain which */
static JSFunctionBytecode *js_own_stops_find(const JSOwnStopList *l, JSFunctionBytecode *b)
{
    JSFunctionBytecode **p, *to;
    int i;

    p = l->count ? bsearch(&b, l->b, l->count, sizeof(*l->b), js_own_stops_compare) : NULL;
    if (!p)
        return NULL;
    i = p - l->b;
    to = *p;
    if ((i > 0 && !js_own_stops_order(l->b[i - 1], to)) || (i + 1 < l->count && !js_own_stops_order(l->b[i + 1], to)))
        return NULL;
    if (to->func_kind != b->func_kind || to->is_strict_mode != b->is_strict_mode || to->arg_count != b->arg_count ||
        to->defined_arg_count != b->defined_arg_count || to->has_prototype != b->has_prototype ||
        to->is_derived_class_constructor != b->is_derived_class_constructor || !js_own_stops_map(b, to, NULL))
        return NULL;
    return to;
}

static int js_own_stops_compare_swaps(const void *a, const void *b)
{
    uintptr_t x = (uintptr_t)((const JSOwnStopSwap *)a)->from, y = (uintptr_t)((const JSOwnStopSwap *)b)->from;

    return x < y ? -1 : x > y;
}

static JSOwnStopSwap *js_own_stops_swap_of(JSOwnStopSwap *swaps, int count, JSFunctionBytecode *b)
{
    JSOwnStopSwap key = { b, NULL };

    return count ? bsearch(&key, swaps, count, sizeof(*swaps), js_own_stops_compare_swaps) : NULL;
}

/* A frame has the code: it goes on where it is. */
static void js_own_stops_keep(JSOwnStopSwap *swaps, int count, JSFunctionBytecode *b)
{
    JSOwnStopSwap *w = b ? js_own_stops_swap_of(swaps, count, b) : NULL;

    if (w)
        w->to = NULL;
}

static void js_own_stops_keep_state(JSOwnStopSwap *swaps, int count, const JSAsyncFunctionState *state)
{
    js_own_stops_keep(swaps, count, js_code_of(state->frame.cur_func));
}

int JS_AddScriptStops(JSContext *ctx, int script_id, JSDebugStop **stops)
{
    JSRuntime *rt = ctx->rt;
    JSScript *s = js_script_by_id(ctx, script_id);
    JSOwnStopList made = { 0 }, old = { 0 };
    JSOwnStopSwap *swaps = NULL;
    struct list_head *el;
    JSObject *script;
    JSFunctionBytecode *top;
    JSValue v, pending;
    JSDebugWalk walk;
    JSDebugFrame frame;
    int i, j, kind;
    int count = -1;

    *stops = NULL;
    if (!s || !s->text || s->is_eval || !ctx->debug_trace)
        return -1;
    script = s->obj;
    js_dup(JS_MKPTR(JS_TAG_OBJECT, script));
    pending = JS_GetException(ctx);
    kind = s->is_module ? JS_CODE_MODULE : s->skip ? JS_CODE_FUNCTION : JS_CODE_SCRIPT;
    rt->debug_adds_stops = true;
    v = js_embed_compile(ctx, script, NULL, kind, s->line_offset + (kind != JS_CODE_FUNCTION), kind == JS_CODE_FUNCTION ? 0 : s->column_offset, 0);
    rt->debug_adds_stops = false;
    top = JS_IsException(v) ? NULL : js_code_of(v);
    if (!top)
        goto done;
    count = JS_GetDebugStops(ctx, (uint32_t)script_id, stops);
    js_own_stops_tree(ctx, &made, top);
    if (made.failed)
        goto done;
    qsort(made.b, made.count, sizeof(*made.b), js_own_stops_compare);

    /* every object is on a list then: code that refers to nothing has one of its own */
    JS_RunGC(rt);
    for (i = 0; i < 2; i++) {
        list_for_each(el, i ? &rt->gc_notrace_list : &rt->gc_obj_list) {
            JSFunctionBytecode *b = (JSFunctionBytecode *)list_entry(el, JSGCObjectHeader, link);

            if (JS_GC_TYPE(&b->header) == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE && b->script == script && b->realm == ctx && !b->has_stops)
                js_own_stops_push(&old, b);
        }
    }
    if (old.failed || !old.count)
        goto done;
    /* they stay until the end */
    for (i = 0; i < old.count; i++)
        js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, old.b[i]));
    swaps = (malloc)(sizeof(*swaps) * old.count);
    if (!swaps)
        goto release;
    for (i = 0; i < old.count; i++) {
        /* what is in saved code does not say yet where it is */
        const bool ready = !old.b[i]->is_lazy || js_is_late(old.b[i]) || !js_ready_function(ctx, old.b[i]);

        swaps[i].from = old.b[i];
        swaps[i].to = ready ? js_own_stops_find(&made, old.b[i]) : NULL;
    }
    qsort(swaps, old.count, sizeof(*swaps), js_own_stops_compare_swaps);

    js_debug_walk_init(rt, &walk);
    while (js_debug_walk_next(rt, &walk, &frame))
        js_own_stops_keep(swaps, old.count, js_debug_frame_fn(&frame));
    list_for_each(el, &rt->gc_obj_list) {
        JSGCObjectHeader *g = list_entry(el, JSGCObjectHeader, link);

        if (JS_GC_TYPE(g) == JS_GC_OBJ_TYPE_ASYNC_FUNCTION) {
            if (((JSAsyncFunctionData *)g)->is_active)
                js_own_stops_keep_state(swaps, old.count, &((JSAsyncFunctionData *)g)->func_state);
        } else if (JS_GC_TYPE(g) == JS_GC_OBJ_TYPE_JS_OBJECT) {
            JSObject *p = (JSObject *)g;

            if (p->class_id == JS_CLASS_GENERATOR && p->u.generator_data && p->u.generator_data->state != JS_GENERATOR_STATE_COMPLETED)
                js_own_stops_keep_state(swaps, old.count, &p->u.generator_data->func_state);
            else if (p->class_id == JS_CLASS_ASYNC_GENERATOR && p->u.async_generator_data &&
                     p->u.async_generator_data->state != JS_ASYNC_GENERATOR_STATE_COMPLETED)
                js_own_stops_keep_state(swaps, old.count, &p->u.async_generator_data->func_state);
        }
    }

#if QJS_JIT
    /* compiled code has others built into it */
    if (rt->jit)
        js_jit_invalidate_kind(rt, JIT_USES_ALL);
#endif
    list_for_each(el, &rt->gc_obj_list) {
        JSObject *p = (JSObject *)list_entry(el, JSGCObjectHeader, link);
        JSOwnStopSwap *w;

        if (JS_GC_TYPE(&p->header) != JS_GC_OBJ_TYPE_JS_OBJECT || !js_class_has_bytecode(p->class_id) || !p->u.func.function_bytecode)
            continue;
        w = js_own_stops_swap_of(swaps, old.count, p->u.func.function_bytecode);
        if (!w || !w->to || !js_own_stops_give(rt, p, w->from, w->to))
            continue;
#if QJS_JIT
        if (w->from->jit_self == p)
            w->from->jit_self = NULL;
        w->to->jit_self = NULL;
        w->to->jit_clos = 2; /* what it captured is not constant for all of them */
#endif
    }
    /* the functions that will be made */
    for (i = 0; i < old.count; i++) {
        JSFunctionBytecode *b = old.b[i];

        for (j = 0; !b->is_lazy && b->cpool && j < b->cpool_count; j++) {
            JSOwnStopSwap *w;

            if (JS_VALUE_GET_TAG(b->cpool[j]) != JS_TAG_FUNCTION_BYTECODE)
                continue;
            w = js_own_stops_swap_of(swaps, old.count, JS_VALUE_GET_PTR(b->cpool[j]));
            if (w && w->to && js_own_stops_same_captures(w->from, w->to)) {
                b->cpool[j] = js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, w->to));
                JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, w->from));
            }
        }
    }
release:
    for (i = 0; i < old.count; i++)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, old.b[i]));
done:
    if (JS_VALUE_GET_TAG(v) == JS_TAG_MODULE)
        js_free_module_def(ctx, JS_VALUE_GET_PTR(v));
    else
        JS_FreeValue(ctx, v);
    (free)(swaps);
    (free)(made.b);
    (free)(old.b);
    JS_FreeValue(ctx, JS_GetException(ctx));
    if (!JS_IsUninitialized(pending))
        JS_Throw(ctx, pending);
    JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, script));
    return count;
}
#else
int JS_AddScriptStops(JSContext *ctx, int script_id, JSDebugStop **stops)
{
    (void)ctx; (void)script_id;
    *stops = NULL;
    return -1;
}
#endif
