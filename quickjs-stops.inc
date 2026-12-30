/* A debugger that comes to a program that runs. With JS_KeepScripts() the runtime remembers what it compiled, and the functions of such a script
   get code that can stop when somebody asks for that.

   The script is compiled once more, and each function of it gets the code of the function at the same place. What it captured stays, matched by the
   names: a debugger is shown those of the variables around it that it had captured. A function that a frame runs gets the code when the frame is gone.
   One whose counterpart is not certain keeps the code it has: nothing stops in that one. When the debugger goes, all get code without stops the same
   way, which can be compiled. */

typedef struct JSKeptScript {
    uint32_t id;
    JSContext *ctx;             /* not counted: js_forget_scripts_of */
    JSSourceText *text;         /* the whole of it, which the functions share (counted); NULL: it came as bytecode */
    char *name;
    int line, col;              /* where the text starts, 1-based; col as the compiler wants it */
    int flags;                  /* what it was compiled with, or -1: it cannot be compiled again */
    int body;                   /* of what the Function constructor made: the place of the body */
    bool own_mark;              /* text->kept is ours */
    bool alive;
} JSKeptScript;

struct JSKeptScripts {
    JSKeptScript *tab;
    int count, size;
    int sweep_count;            /* with so many, or with so much text, those that no function is left of are looked for */
    size_t bytes, sweep_bytes;
};

static void js_kept_free(JSRuntime *rt, JSKeptScript *k)
{
    if (k->text != NULL) {
        rt->kept_scripts->bytes -= k->text->len;
        if (k->own_mark)
            k->text->kept = false;
        js_free_source_text(rt, k->text);
    }
    js_free_rt(rt, k->name);
}

static JSKeptScript *js_kept_find(JSRuntime *rt, uint32_t id)
{
    struct JSKeptScripts *l = rt->kept_scripts;

    for (int i = l != NULL ? l->count : 0; i-- > 0;)
        if (l->tab[i].id == id)
            return &l->tab[i];
    return NULL;
}

static int js_kept_order(const void *a, const void *b)
{
    const uint32_t x = ((const JSKeptScript *)a)->id, y = ((const JSKeptScript *)b)->id;

    return x < y ? -1 : x > y;
}

/* Forgets the scripts that no function is left of. */
static void js_kept_sweep(JSRuntime *rt)
{
    struct JSKeptScripts *l = rt->kept_scripts;
    struct list_head *lists[2] = { &rt->gc_obj_list, &rt->gc_notrace_list }, *el;
    int n = 0;

    js_gc_settle(rt);       /* a function that the collector has on a list of its own is there, too */
    /* a script can end up behind those that it imports */
    qsort(l->tab, l->count, sizeof(*l->tab), js_kept_order);
    for (int i = 0; i < 2; i++) {
        list_for_each(el, lists[i]) {
            const JSFunctionBytecode *b = (JSFunctionBytecode *)list_entry(el, JSGCObjectHeader, link);
            JSKeptScript key, *k;

            if (JS_GC_TYPE(&b->header) != JS_GC_OBJ_TYPE_FUNCTION_BYTECODE)
                continue;
            key.id = b->script_id;
            k = bsearch(&key, l->tab, l->count, sizeof(*l->tab), js_kept_order);
            if (k != NULL)
                k->alive = true;
        }
    }
    for (int i = 0; i < l->count; i++) {
        if (l->tab[i].alive) {
            l->tab[n] = l->tab[i];
            l->tab[n++].alive = false;
        } else {
            js_kept_free(rt, &l->tab[i]);
        }
    }
    l->count = n;
    l->sweep_count = max_int(256, 2 * n);
    l->sweep_bytes = (1 << 20) + 2 * l->bytes;
}

/* Remembers a script whose functions are there. Without memory for it, it is as if it had not been asked for. `col` is that of the compiler. */
static void js_keep_script(JSRuntime *rt, uint32_t id, JSContext *ctx, JSSourceText *text, const char *name, int line, int col, int flags, int body)
{
    struct JSKeptScripts *l = rt->kept_scripts;
    JSKeptScript *k;
    const size_t n = strlen(name);

    if (l->count >= l->sweep_count || l->bytes > l->sweep_bytes)
        js_kept_sweep(rt);
    if (l->count == l->size) {
        const int size = max_int(16, 2 * l->size);

        k = js_realloc_rt(rt, l->tab, size * sizeof(*k));
        if (k == NULL)
            return;
        l->tab = k;
        l->size = size;
    }
    k = &l->tab[l->count];
    *k = (JSKeptScript){ .id = id, .ctx = ctx, .text = text, .line = line, .col = col, .flags = flags, .body = body };
    k->name = js_malloc_rt(rt, n + 1);
    if (k->name == NULL)
        return;
    memcpy(k->name, name, n + 1);
    if (text != NULL) {
        text->ref_count++;
        k->own_mark = !text->kept;
        text->kept = true;
        l->bytes += text->len;
    }
    l->count++;
}

/* What was read from bytecode has no text, but a name. */
static void js_keep_read_script(JSContext *ctx, uint32_t id, JSValueConst v)
{
    const JSFunctionBytecode *b = NULL;
    const char *name;

    if (JS_VALUE_GET_TAG(v) == JS_TAG_MODULE)
        v = ((JSModuleDef *)JS_VALUE_GET_PTR(v))->func_obj;
    if (JS_VALUE_GET_TAG(v) == JS_TAG_FUNCTION_BYTECODE)
        b = JS_VALUE_GET_PTR(v);
    if (b == NULL)
        return;
    name = JS_AtomToCString(ctx, b->filename);
    if (name == NULL) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return;
    }
    js_keep_script(ctx->rt, id, ctx, NULL, name, 1, 1, -1, 0);
    JS_FreeCString(ctx, name);
}

static void js_stops_forget(JSRuntime *rt, const JSContext *ctx, uint32_t script);

static void js_forget_scripts_of(JSContext *ctx)
{
    struct JSKeptScripts *l = ctx->rt->kept_scripts;
    int n = 0;

    if (l == NULL)
        return;
    for (int i = 0; i < l->count; i++) {
        if (l->tab[i].ctx == ctx)
            js_kept_free(ctx->rt, &l->tab[i]);
        else
            l->tab[n++] = l->tab[i];
    }
    l->count = n;
}

void JS_KeepScripts(JSRuntime *rt, bool on)
{
    struct JSKeptScripts *l = rt->kept_scripts;

    if (!on)
        js_stops_forget(rt, NULL, 0);
    if (on == (l != NULL))
        return;
    if (on) {
        l = js_mallocz_rt(rt, sizeof(*l));
        if (l != NULL) {
            l->sweep_count = 256;
            l->sweep_bytes = 1 << 20;
        }
        rt->kept_scripts = l;
        return;
    }
    while (l->count > 0)
        js_kept_free(rt, &l->tab[--l->count]);
    js_free_rt(rt, l->tab);
    js_free_rt(rt, l);
    rt->kept_scripts = NULL;
}

#if QJS_WASM && !QJS_JIT_TPL
static void js_wasm_list_older(JSContext *ctx, JSDebugScriptFunc *cb, void *opaque);
#endif

bool JS_KeepsScripts(JSRuntime *rt) { return rt->kept_scripts != NULL; }

void JS_ListKeptScripts(JSContext *ctx, JSDebugScriptFunc *cb, void *opaque)
{
    JSRuntime *rt = ctx->rt;
    struct JSKeptScripts *l = rt->kept_scripts;

    if (l != NULL)
        qsort(l->tab, l->count, sizeof(*l->tab), js_kept_order);
    /* the handler does not compile anything */
    for (int i = 0; l != NULL && i < l->count; i++) {
        const JSKeptScript *k = &l->tab[i];
        const int type = k->flags & JS_EVAL_TYPE_MASK;
        JSDebugScript info = { .id = k->id, .ctx = ctx, .filename = k->name, .line = k->line, .col = k->col, .given_name = k->name, .older = true };
        char *own;

        if (k->ctx != ctx)
            continue;
        if (k->text != NULL) {
            info.source = k->text->buf;
            info.source_len = k->text->len;
        }
        if (k->flags >= 0) {
            info.is_module = type == JS_EVAL_TYPE_MODULE;
            info.is_eval = type >= JS_EVAL_TYPE_DIRECT;
        }
        own = info.source != NULL ? js_debug_source_name(info.source, info.source_len) : NULL;
        if (own != NULL) {
            info.filename = own;
            info.named_by_source = true;
        }
        cb(&info, opaque);
        insp_free(own);
    }
#if QJS_WASM && !QJS_JIT_TPL
    js_wasm_list_older(ctx, cb, opaque);
#endif
}

/* ---- the same functions with stops ---- */

typedef struct JSStopSwap {
    JSFunctionBytecode *from, *to; /* `to`: NULL if the function keeps its code */
} JSStopSwap;

typedef struct JSStopList {
    JSFunctionBytecode **b;
    int count, size;
    bool failed;
} JSStopList;

/* A function that waits, and what holds it. */
typedef struct JSStopWaiting {
    JSGCObjectHeader *owner;    /* counted */
    JSAsyncFunctionState *state;
    JSObject *stand_in;         /* has the old code for it: the function itself gets the new one */
    JSFunctionBytecode *b;
} JSStopWaiting;

static void js_stops_push(JSStopList *l, JSFunctionBytecode *b)
{
    if (l->count == l->size) {
        const int size = l->size ? l->size * 2 : 64;
        JSFunctionBytecode **p = insp_realloc(l->b, sizeof(*p) * size);

        if (p == NULL) {
            l->failed = true;
            return;
        }
        l->b = p;
        l->size = size;
    }
    l->b[l->count++] = b;
}

/* `b` and all functions in it */
static void js_stops_tree(JSStopList *l, JSFunctionBytecode *b)
{
    int first = l->count;

    js_stops_push(l, b);
    for (; first < l->count && !l->failed; first++) {
        b = l->b[first];
        for (int i = 0; b->cpool != NULL && !b->is_lazy && i < b->cpool_count; i++)
            if (JS_VALUE_GET_TAG(b->cpool[i]) == JS_TAG_FUNCTION_BYTECODE)
                js_stops_push(l, JS_VALUE_GET_PTR(b->cpool[i]));
    }
}

/* By their places in the text, which both have in common. With stops a function has other lines and columns, and its name can be one that it gets
   when it is made. What initializes the fields of a class has no text, but the place of the first one. */
static int js_stops_order(const JSFunctionBytecode *a, const JSFunctionBytecode *b)
{
    if (a->source != b->source)
        return (uintptr_t)a->source < (uintptr_t)b->source ? -1 : 1;
    if (a->source_len != b->source_len)
        return a->source_len < b->source_len ? -1 : 1;
    if (a->source != NULL && a->source_len != 0)
        return 0;
    if (a->line_num != b->line_num)
        return a->line_num < b->line_num ? -1 : 1;
    if (a->col_num != b->col_num)
        return a->col_num < b->col_num ? -1 : 1;
    return 0;
}

static int js_stops_compare(const void *a, const void *b)
{
    return js_stops_order(*(JSFunctionBytecode *const *)a, *(JSFunctionBytecode *const *)b);
}

/* Whether they capture the same variables in the same order, from the same places of the function around them */
static bool js_stops_same_captures(const JSFunctionBytecode *a, const JSFunctionBytecode *b)
{
    if (a->closure_var_count != b->closure_var_count)
        return false;
    for (int i = 0; i < a->closure_var_count; i++) {
        const JSClosureVar *x = &a->closure_var[i], *y = &b->closure_var[i];

        if (x->var_name != y->var_name || x->closure_type != y->closure_type || x->var_idx != y->var_idx)
            return false;
    }
    return true;
}

/* Which captured variable of `from` each one of `to` is; false if that is not certain. A function whose body was read late lists them in the order
   of the text, and perhaps some that it does not use; one that was parsed at once in the order in which they were looked up. With `all` none of
   `from` may be left over: what a direct eval evaluates finds a variable around it nowhere else. */
static bool js_stops_map(const JSFunctionBytecode *from, const JSFunctionBytecode *to, int *map, bool all)
{
    if (to->closure_var_count > from->closure_var_count || (all && to->closure_var_count != from->closure_var_count))
        return false;
    for (int i = 0; i < to->closure_var_count; i++) {
        const JSClosureVar *y = &to->closure_var[i];
        int at = -1;

        for (int j = 0; j < from->closure_var_count; j++) {
            const JSClosureVar *x = &from->closure_var[j];

            if (x->var_name != y->var_name)
                continue;
            if (at >= 0)
                return false; /* two of one name */
            at = j;
            /* is_lexical says only whether it is looked at if the variable is initialized, which can be known */
            if (x->is_const != y->is_const || x->var_kind != y->var_kind)
                return false;
        }
        for (int j = 0; j < i; j++)
            if (to->closure_var[j].var_name == y->var_name)
                return false;
        if (at < 0)
            return false;
        if (map != NULL)
            map[i] = at;
    }
    return true;
}

/* The function object gets the code, and its references the order of that. The caller holds both codes. */
static bool js_stops_give(JSRuntime *rt, JSObject *p, JSFunctionBytecode *from, JSFunctionBytecode *to)
{
    JSVarRef **refs = p->u.func.var_refs, **old;
    const int count = from->closure_var_count, used = to->closure_var_count;
    int *map, i;

    if (count != 0) {
        if (refs == NULL)
            return false;
        old = insp_malloc((sizeof(*old) + sizeof(*map)) * count);
        if (old == NULL)
            return false;
        map = (int *)(old + count);
        if (!js_stops_map(from, to, map, false)) {
            insp_free(old);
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
            if (old[i] != NULL)
                free_var_ref(rt, old[i]);
        insp_free(old);
    }
    p->u.func.function_bytecode = to;
    js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, to));
    JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, from));
    return true;
}

/* The function of the sorted list that is at the place of `b`; NULL: none, or it is not certain which */
static JSFunctionBytecode *js_stops_find(const JSStopList *l, JSFunctionBytecode *b, bool all)
{
    JSFunctionBytecode **p = bsearch(&b, l->b, l->count, sizeof(*l->b), js_stops_compare), *to;
    int i;

    if (p == NULL)
        return NULL;
    i = p - l->b;
    to = *p;
    if ((i > 0 && js_stops_order(l->b[i - 1], to) == 0) || (i + 1 < l->count && js_stops_order(l->b[i + 1], to) == 0))
        return NULL;
    if (to->func_kind != b->func_kind || to->is_strict_mode != b->is_strict_mode || to->arg_count != b->arg_count ||
        to->defined_arg_count != b->defined_arg_count || to->has_prototype != b->has_prototype || to->need_home_object != b->need_home_object ||
        to->is_derived_class_constructor != b->is_derived_class_constructor || !js_stops_map(b, to, NULL, all))
        return NULL;
    return to;
}

static int js_stops_compare_swaps(const void *a, const void *b)
{
    const uintptr_t x = (uintptr_t)((const JSStopSwap *)a)->from, y = (uintptr_t)((const JSStopSwap *)b)->from;

    return x < y ? -1 : x > y;
}

static JSStopSwap *js_stops_swap_of(JSStopSwap *swaps, int count, JSFunctionBytecode *b)
{
    JSStopSwap key = { b, NULL };

    return b != NULL ? bsearch(&key, swaps, count, sizeof(*swaps), js_stops_compare_swaps) : NULL;
}

/* A frame has the code: it goes on where it is. */
static bool js_stops_keep(JSStopSwap *swaps, int count, JSFunctionBytecode *b)
{
    JSStopSwap *w = js_stops_swap_of(swaps, count, b);

    if (w == NULL)
        return false;
    w->to = NULL;
    return true;
}

static JSFunctionBytecode *js_stops_code_of(JSValueConst func)
{
    if (JS_VALUE_GET_TAG(func) != JS_TAG_OBJECT || !js_class_has_bytecode(JS_VALUE_GET_OBJ(func)->class_id))
        return NULL;
    return JS_VALUE_GET_OBJ(func)->u.func.function_bytecode;
}

/* What waits in the object, or NULL */
static JSAsyncFunctionState *js_stops_state(JSGCObjectHeader *g)
{
    JSObject *p = (JSObject *)g;

    if (JS_GC_TYPE(g) == JS_GC_OBJ_TYPE_ASYNC_FUNCTION)
        return ((JSAsyncFunctionData *)g)->is_active ? &((JSAsyncFunctionData *)g)->func_state : NULL;
    if (JS_GC_TYPE(g) != JS_GC_OBJ_TYPE_JS_OBJECT || p->free_mark)
        return NULL;
    if (p->class_id == JS_CLASS_GENERATOR && p->u.generator_data != NULL && p->u.generator_data->state != JS_GENERATOR_STATE_COMPLETED)
        return &p->u.generator_data->func_state;
    if (p->class_id == JS_CLASS_ASYNC_GENERATOR && p->u.async_generator_data != NULL &&
        p->u.async_generator_data->state != JS_ASYNC_GENERATOR_STATE_COMPLETED)
        return &p->u.async_generator_data->func_state;
    return NULL;
}

/* A function object like the one of the frame that waits, which only that frame has. */
static JSObject *js_stops_stand_in(JSContext *ctx, JSObject *of)
{
    JSFunctionBytecode *b = of->u.func.function_bytecode;
    JSValue v = JS_NewObjectProtoClass(ctx, ctx->function_proto, JS_CLASS_BYTECODE_FUNCTION), name;
    JSObject *p;

    if (JS_IsException(v))
        return NULL;
    p = JS_VALUE_GET_OBJ(v);
    p->u.func.function_bytecode = NULL;
    p->u.func.home_object = NULL;
    p->u.func.var_refs = NULL;
    /* stacks show it */
    name = JS_UNDEFINED;
    if (of->shape->prop_count > 1 && get_shape_prop(of->shape)[1].atom == JS_ATOM_name && !(get_shape_prop(of->shape)[1].flags & JS_PROP_TMASK))
        name = js_dup(of->prop[1].u.value);
    if (JS_DefinePropertyValue(ctx, v, JS_ATOM_name, name, JS_PROP_CONFIGURABLE) < 0)
        goto fail;
    if (b->closure_var_count != 0) {
        JSVarRef **refs = js_malloc(ctx, sizeof(*refs) * b->closure_var_count);

        if (refs == NULL)
            goto fail;
        for (int i = 0; i < b->closure_var_count; i++) {
            refs[i] = of->u.func.var_refs[i];
            if (refs[i] != NULL)
                JS_REF_COUNT(refs[i])++;
        }
        p->u.func.var_refs = refs;
    }
    if (of->u.func.home_object != NULL)
        p->u.func.home_object = JS_VALUE_GET_OBJ(js_dup(JS_MKPTR(JS_TAG_OBJECT, of->u.func.home_object)));
    p->u.func.function_bytecode = b;
    js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b));
#if QJS_JIT
    b->jit_self = NULL;
    b->jit_clos = 2;
#endif
    return p;
fail:
    JS_FreeValue(ctx, v);
    return NULL;
}

/* The constant pool is about to get a function that can be part of a cycle. */
static void js_stops_put(JSRuntime *rt, JSFunctionBytecode *in, JSValue *at, JSFunctionBytecode *to)
{
    const JSValue old = *at;

    if (in != NULL)
        js_fnbc_gc_force_trace(rt, in);
    *at = js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, to));
    JS_FreeValueRT(rt, old);
}

/* The next object of a tagged template in the constant pool, from `i` on; its length if there is none. No other array in there is sealed: those of
   array literals are only copied. */
static int js_stops_template(const JSFunctionBytecode *b, int i)
{
    for (; i < b->cpool_count; i++)
        if (JS_VALUE_GET_TAG(b->cpool[i]) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(b->cpool[i])->class_id == JS_CLASS_ARRAY &&
            !JS_VALUE_GET_OBJ(b->cpool[i])->extensible)
            break;
    return i;
}

/* A place in the source has one template object for as long as the program runs, and the program can use it as a key: `to` gets those of `from`.
   The rest of the two pools can differ, as code with stops has functions for the debugger in there. A body that was never made has none yet. */
static void js_stops_share_templates(JSRuntime *rt, JSFunctionBytecode *from, JSFunctionBytecode *to)
{
    int i, j, n = 0;

    if (from->is_lazy || to->is_lazy || from->cpool == NULL || to->cpool == NULL)
        return;
    for (i = js_stops_template(from, 0); i < from->cpool_count; i = js_stops_template(from, i + 1))
        n++;
    for (j = js_stops_template(to, 0); j < to->cpool_count; j = js_stops_template(to, j + 1))
        n--;
    if (n != 0)
        return;
    i = js_stops_template(from, 0);
    j = js_stops_template(to, 0);
    for (; i < from->cpool_count && j < to->cpool_count; i = js_stops_template(from, i + 1), j = js_stops_template(to, j + 1)) {
        const JSValue old = to->cpool[j];

        if (JS_VALUE_GET_OBJ(old) == JS_VALUE_GET_OBJ(from->cpool[i]))
            continue;
        if (Y_YOUNG(JS_VALUE_GET_PTR(from->cpool[i])))
            y_promote_now(JS_VALUE_GET_OBJ(from->cpool[i]));
        js_fnbc_gc_force_trace(rt, to);
        to->cpool[j] = js_dup(from->cpool[i]);
        JS_FreeValueRT(rt, old);
    }
}

#if QJS_EMBED
/* The host's script that has the functions, or NULL */
static JSObject *js_stops_embed_script(JSRuntime *rt, uint32_t script)
{
    struct list_head *lists[2] = { &rt->gc_obj_list, &rt->gc_notrace_list }, *el;

    js_gc_settle(rt);
    for (int i = 0; i < 2; i++) {
        list_for_each(el, lists[i]) {
            const JSFunctionBytecode *b = (JSFunctionBytecode *)list_entry(el, JSGCObjectHeader, link);

            if (JS_GC_TYPE(&b->header) == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE && b->script_id == script && b->script != NULL)
                return b->script;
        }
    }
    return NULL;
}
#endif

/* Every object that is there is on the lists afterwards, and nothing is in the middle of looking at them. */
static void js_stops_settle(JSRuntime *rt)
{
    JS_RunGC(rt);
}

/* ---- those that run ---- */

/* The functions that will get other code as soon as none of their frames is left. All are counted. */
struct JSStopsLater {
    int count, size;
    JSStopSwap tab[];
};

static JSValue js_stops_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    js_stops_retry(ctx->rt);
    return JS_UNDEFINED;
}

static void js_stops_later(JSContext *ctx, const JSStopSwap *w)
{
    JSRuntime *rt = ctx->rt;
    struct JSStopsLater *l = rt->stops_later;

    if (l == NULL || l->count == l->size) {
        const int size = l != NULL ? 2 * l->size : 8;

        l = insp_realloc(l, sizeof(*l) + size * sizeof(l->tab[0]));
        if (l == NULL)
            return;
        if (rt->stops_later == NULL)
            l->count = 0;
        l->size = size;
        rt->stops_later = l;
    }
    js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, w->from));
    js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, w->to));
    l->tab[l->count++] = *w;
    /* what the program runs now is over when its next job begins */
    if (l->count == 1)
        js_enqueue_job(ctx, js_stops_job, 0, NULL);
}

/* Nobody waits any more for the functions of a script (0: of all) in the context (NULL: in all). */
static void js_stops_forget(JSRuntime *rt, const JSContext *ctx, uint32_t script)
{
    struct JSStopsLater *l = rt->stops_later;
    JSStopSwap *gone;
    int n = 0, ngone = 0;

    if (l == NULL || (gone = insp_malloc(sizeof(*gone) * l->count + 1)) == NULL)
        return;
    for (int i = 0; i < l->count; i++) {
        const JSFunctionBytecode *b = l->tab[i].from;

        if ((ctx == NULL || b->realm == ctx) && (script == 0 || b->script_id == script))
            gone[ngone++] = l->tab[i];
        else
            l->tab[n++] = l->tab[i];
    }
    l->count = n;
    if (n == 0) {
        rt->stops_later = NULL;
        insp_free(l);
    }
    for (int i = 0; i < ngone; i++) {
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, gone[i].from));
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, gone[i].to));
    }
    insp_free(gone);
}

/* Takes `to` from each of the pairs that a frame has. The program of a frame can be another one than that of its function. */
static void js_stops_keep_running(JSRuntime *rt, JSStopSwap *swaps, int count)
{
    JSDebugWalk walk;
    JSDebugFrame f;

    js_debug_walk_init(rt, &walk);
    while (js_debug_walk_any(rt, &walk, &f)) {
        js_stops_keep(swaps, count, js_debug_frame_fn(&f));
#if QJS_REGVM
        if (f.at.light != NULL) {
            if (f.at.light->func != NULL)
                js_stops_keep(swaps, count, f.at.light->func->u.func.function_bytecode);
            continue;
        }
#endif
        if (f.at.sf != NULL)
            js_stops_keep(swaps, count, js_stops_code_of(f.at.sf->cur_func));
    }
}

/* Every function object of `from` gets `to`, and so does what makes more of them. The pairs are of one script, sorted, and all counted by the
   caller; what is on the lists of objects is all that there is (js_stops_settle). */
static void js_stops_apply(JSContext *ctx, JSStopSwap *swaps, int count)
{
    JSRuntime *rt = ctx->rt;
    const uint32_t id = swaps[0].from->script_id;
    struct list_head *lists[2] = { &rt->gc_obj_list, &rt->gc_notrace_list }, *el;
    JSStopList code = { 0 };
    JSStopSwap *before = insp_malloc(sizeof(*before) * count);
    JSStopWaiting *waiting = NULL;
    JSObject **funcs = NULL;
    int i, j, n = 0, nwaiting = 0, nfuncs = 0, size = 0;

    if (before == NULL)
        return;
    memcpy(before, swaps, sizeof(*before) * count);
    js_stops_keep_running(rt, swaps, count);
    for (i = 0; i < count; i++)
        if (before[i].to != NULL && swaps[i].to == NULL)
            js_stops_later(ctx, &before[i]);

    /* what waits goes on with the old code */
    for (j = 0; j < 2; j++) {
        list_for_each(el, &rt->gc_obj_list) {
            JSGCObjectHeader *g = list_entry(el, JSGCObjectHeader, link);
            JSAsyncFunctionState *s = js_stops_state(g);
            JSStopSwap *w = s != NULL ? js_stops_swap_of(swaps, count, js_stops_code_of(s->frame.cur_func)) : NULL;

            if (w == NULL || w->to == NULL)
                continue;
            if (j == 0) {
                n++;
            } else if (nwaiting < n) {
                waiting[nwaiting++] = (JSStopWaiting){ .owner = g, .state = s, .b = w->from };
                JS_REF_COUNT(g)++;
            }
        }
        if (n == 0)
            break;
        if (j == 0 && (waiting = insp_malloc(sizeof(*waiting) * n)) == NULL)
            goto done;
    }
    for (i = 0; i < nwaiting; i++) {
        JSStopWaiting *t = &waiting[i];
        JSValue *func = &t->state->frame.cur_func, was = *func;

        t->stand_in = js_stops_stand_in(ctx, JS_VALUE_GET_OBJ(was));
        if (t->stand_in == NULL) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            js_stops_keep(swaps, count, t->b);
            continue;
        }
        *func = JS_MKPTR(JS_TAG_OBJECT, t->stand_in);
        JS_FreeValue(ctx, was);
    }
    if (nwaiting != 0) {
        js_stops_settle(rt);
        /* so that they are passed over */
        for (i = 0; i < nwaiting; i++)
            if (waiting[i].stand_in != NULL)
                waiting[i].stand_in->u.func.function_bytecode = NULL;
    }

#if QJS_JIT
    /* compiled code has others built into it */
    if (rt->jit != NULL)
        js_jit_invalidate_kind(rt, JIT_USES_ALL);
#endif
    /* what a function captured and does not use goes, perhaps with other functions: they are held meanwhile */
    list_for_each(el, &rt->gc_obj_list) {
        JSObject *p = (JSObject *)list_entry(el, JSGCObjectHeader, link);
        JSStopSwap *w;

        if (JS_GC_TYPE(&p->header) != JS_GC_OBJ_TYPE_JS_OBJECT || p->free_mark || !js_class_has_bytecode(p->class_id))
            continue;
        w = js_stops_swap_of(swaps, count, p->u.func.function_bytecode);
        if (w == NULL || w->to == NULL)
            continue;
        if (nfuncs == size) {
            JSObject **q = insp_realloc(funcs, sizeof(*q) * (size ? size * 2 : 64));

            if (q == NULL)
                break;
            funcs = q;
            size = size ? size * 2 : 64;
        }
        funcs[nfuncs++] = JS_VALUE_GET_OBJ(js_dup(JS_MKPTR(JS_TAG_OBJECT, p)));
    }
    for (i = 0; i < nfuncs; i++) {
        JSObject *p = funcs[i];
        JSStopSwap *w = js_stops_swap_of(swaps, count, p->u.func.function_bytecode);

        if (!js_stops_give(rt, p, w->from, w->to))
            continue;
#if QJS_JIT
        if (w->from->jit_self == p)
            w->from->jit_self = NULL;
        w->to->jit_self = NULL;
        w->to->jit_clos = 2; /* what it captured is not constant for all of them */
#endif
    }
    for (i = 0; i < nwaiting; i++)
        if (waiting[i].stand_in != NULL)
            waiting[i].stand_in->u.func.function_bytecode = waiting[i].b;

    /* the functions that will be made. A constant pool can move its function to the other list. */
    for (i = 0; i < 2; i++) {
        list_for_each(el, lists[i]) {
            JSFunctionBytecode *b = (JSFunctionBytecode *)list_entry(el, JSGCObjectHeader, link);

            if (JS_GC_TYPE(&b->header) == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE && b->script_id == id && !b->is_lazy && b->cpool != NULL)
                js_stops_push(&code, b);
        }
    }
    for (i = 0; i < code.count; i++) {
        JSFunctionBytecode *b = code.b[i];

        for (j = 0; j < b->cpool_count; j++) {
            JSStopSwap *w = JS_VALUE_GET_TAG(b->cpool[j]) != JS_TAG_FUNCTION_BYTECODE ? NULL :
                js_stops_swap_of(swaps, count, JS_VALUE_GET_PTR(b->cpool[j]));

            if (w != NULL && w->to != NULL && js_stops_same_captures(w->from, w->to))
                js_stops_put(rt, b, &b->cpool[j], w->to);
        }
    }
    /* and a module that has not been linked */
    list_for_each(el, &ctx->loaded_modules) {
        JSModuleDef *m = list_entry(el, JSModuleDef, link);
        JSStopSwap *w = JS_VALUE_GET_TAG(m->func_obj) != JS_TAG_FUNCTION_BYTECODE ? NULL :
            js_stops_swap_of(swaps, count, JS_VALUE_GET_PTR(m->func_obj));

        if (w != NULL && w->to != NULL && js_stops_same_captures(w->from, w->to))
            js_stops_put(rt, NULL, &m->func_obj, w->to);
    }
done:
    for (i = 0; i < nwaiting; i++) {
        if (JS_GC_TYPE(waiting[i].owner) == JS_GC_OBJ_TYPE_ASYNC_FUNCTION)
            js_async_function_free(rt, (JSAsyncFunctionData *)waiting[i].owner);
        else
            JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, waiting[i].owner));
    }
    for (i = 0; i < nfuncs; i++)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, funcs[i]));
    insp_free(code.b);
    insp_free(funcs);
    insp_free(waiting);
    insp_free(before);
}

/* Looks whether some of those that ran do not any more. */
static no_inline void js_stops_retry(JSRuntime *rt)
{
    struct JSStopsLater *l = rt->stops_later;
    JSStopSwap *swaps, *held;
    JSContext *ctx = NULL;
    uint32_t id = 0;
    int count, n = 0, left = 0;

    if (l == NULL || rt->stops_busy || (swaps = insp_malloc(2 * sizeof(*swaps) * l->count)) == NULL)
        return;
    rt->stops_busy = true;
    count = l->count;
    held = swaps + count;
    qsort(l->tab, count, sizeof(*swaps), js_stops_compare_swaps);
    memcpy(swaps, l->tab, sizeof(*swaps) * count);
    js_stops_keep_running(rt, swaps, count);
    /* those of one script at a time */
    for (int i = 0; i < count; i++) {
        if (swaps[i].to != NULL && ctx == NULL) {
            ctx = JS_DupContext(swaps[i].from->realm);
            id = swaps[i].from->script_id;
        }
        if (swaps[i].to != NULL && swaps[i].from->realm == ctx && swaps[i].from->script_id == id)
            swaps[n++] = swaps[i];
        else
            l->tab[left++] = l->tab[i];
    }
    l->count = left;
    if (left == 0) {
        rt->stops_later = NULL;
        insp_free(l);
    }
    if (n != 0) {
        const JSValue pending = JS_GetException(ctx);

        memcpy(held, swaps, sizeof(*held) * n);
        js_stops_settle(rt);
        js_stops_apply(ctx, swaps, n);
        for (int i = 0; i < n; i++) {
            JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, held[i].from));
            JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, held[i].to));
        }
        if (!JS_IsUninitialized(pending))
            JS_Throw(ctx, pending);
    }
    if (ctx != NULL)
        JS_FreeContext(ctx);
    insp_free(swaps);
    rt->stops_busy = false;
}

/* ---- a whole script ---- */

/* Compiles it again, with stops if there is a trace handler, and gives the functions that are of the other kind the code of the new ones. Those run
   on that run. Returns the new program, or an exception, which is not thrown. */
static JSValue js_stops_remake(JSContext *ctx, uint32_t script, bool stops)
{
    JSRuntime *rt = ctx->rt;
    const JSKeptScript *found = js_kept_find(rt, script);
    struct list_head *lists[2] = { &rt->gc_obj_list, &rt->gc_notrace_list }, *el;
    JSKeptScript k;
    JSStopList made = { 0 }, old = { 0 };
    JSStopSwap *swaps = NULL;
    JSFunctionBytecode *top;
    JSModuleDef *m = NULL;
    JSValue v, pending;
    int flags, i;

    if (found == NULL || found->flags < 0 || found->text == NULL || found->ctx != ctx || stops != (ctx->debug_trace != NULL) || ctx->eval_internal == NULL)
        return JS_EXCEPTION;
    js_stops_forget(rt, ctx, script);
    k = *found;
    k.text->ref_count++;
    pending = JS_GetException(ctx);
    /* FOR_WRITE: no function waits for its first call */
    flags = k.flags | JS_EVAL_FLAG_COMPILE_ONLY | JS_EVAL_FLAG_FOR_WRITE;
    /* the variables around a direct eval are gone: its functions that use none of those are found all the same */
    if ((flags & JS_EVAL_TYPE_MASK) == JS_EVAL_TYPE_DIRECT)
        flags |= JS_EVAL_TYPE_INDIRECT;
    rt->again_script = script;
    rt->again_text = k.text;
    rt->next_col = k.col;
#if QJS_EMBED
    JSSourceText *text = rt->embed.text;

    /* the new functions belong to the same script as the old ones */
    rt->embed.next_script = js_stops_embed_script(rt, script);
    rt->embed.text = k.text;
#endif
    v = ctx->eval_internal(ctx, ctx->global_obj, k.text->buf, k.text->len, k.name, k.line, flags, k.body);
#if QJS_EMBED
    rt->embed.next_script = NULL;
    rt->embed.text = text;
#endif
    rt->again_script = 0;
    rt->again_text = NULL;
    rt->next_col = 0;
    if (JS_IsException(v)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        goto done;
    }
    if (JS_VALUE_GET_TAG(v) == JS_TAG_MODULE) {
        m = JS_VALUE_GET_PTR(v);
        v = js_dup(m->func_obj);
        js_free_module_def(ctx, m);
    }
    top = JS_VALUE_GET_TAG(v) == JS_TAG_FUNCTION_BYTECODE ? JS_VALUE_GET_PTR(v) : js_stops_code_of(v);
    if (top == NULL)
        goto done;
    js_stops_tree(&made, top);
    if (made.failed)
        goto done;
    qsort(made.b, made.count, sizeof(*made.b), js_stops_compare);

    js_stops_settle(rt);
    for (i = 0; i < 2; i++) {
        list_for_each(el, lists[i]) {
            JSFunctionBytecode *b = (JSFunctionBytecode *)list_entry(el, JSGCObjectHeader, link);

            if (JS_GC_TYPE(&b->header) == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE && b->script_id == script && b->realm == ctx &&
                (insp_info(rt, b) == NULL) == stops)
                js_stops_push(&old, b);
        }
    }
    /* they stay until the end */
    for (i = 0; i < old.count; i++)
        js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, old.b[i]));
    if (!old.failed && old.count != 0 && (swaps = insp_malloc(sizeof(*swaps) * old.count)) != NULL) {
        for (i = 0; i < old.count; i++)
            swaps[i] = (JSStopSwap){ old.b[i], js_stops_find(&made, old.b[i], (k.flags & JS_EVAL_TYPE_MASK) == JS_EVAL_TYPE_DIRECT) };
        qsort(swaps, old.count, sizeof(*swaps), js_stops_compare_swaps);
        /* also for those that run or wait: both codes are in use then */
        for (i = 0; i < old.count; i++)
            if (swaps[i].to != NULL)
                js_stops_share_templates(rt, swaps[i].from, swaps[i].to);
        js_stops_apply(ctx, swaps, old.count);
    }
    for (i = 0; i < old.count; i++)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, old.b[i]));
done:
    insp_free(swaps);
    insp_free(old.b);
    insp_free(made.b);
    if (!JS_IsUninitialized(pending))
        JS_Throw(ctx, pending);
    js_free_source_text(rt, k.text);
    return v;
}

int JS_AddDebugStops(JSContext *ctx, uint32_t script, JSDebugStop **pstops)
{
    JSValue v = js_stops_remake(ctx, script, true);
    int n = -1;

    *pstops = NULL;
    if (!JS_IsException(v))
        n = JS_GetDebugStops(ctx, script, pstops);
    JS_FreeValue(ctx, v);
    return n;
}

static void js_stops_mark(uint32_t script, void *opaque)
{
    JSKeptScript *k = js_kept_find(opaque, script);

    if (k != NULL)
        k->alive = true;
}

void JS_DropDebugStops(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    struct JSKeptScripts *l = rt->kept_scripts;

    if (l == NULL || ctx->debug_trace != NULL)
        return;
    js_stops_forget(rt, ctx, 0);
    JS_GetDebugLiveScripts(rt, js_stops_mark, rt);
    /* nothing is added to the list meanwhile */
    for (int i = 0; i < l->count; i++) {
        const bool has = l->tab[i].alive;

        l->tab[i].alive = false;
        if (has && l->tab[i].ctx == ctx)
            JS_FreeValue(ctx, js_stops_remake(ctx, l->tab[i].id, false));
    }
}
