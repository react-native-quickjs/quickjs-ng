/*
 * Errors of the embedding interface (quickjs-embed.h): stacks, call sites and places as V8 gives them. Included at the end of quickjs.c.
 */

/* One frame of a stack. The position is looked up when somebody asks for it. */
typedef struct JSSite {
    JSValue func;           /* undefined: only the code is known */
    JSValue name;           /* a string, or null */
    JSValue receiver;       /* `this`; uninitialized: not known */
    JSFunctionBytecode *bc; /* counted; NULL: a function that is not made of JS */
    JSValue wasm;           /* of a function of WebAssembly: the address of its module, a string; else undefined */
    uint32_t number;        /* its number in there. `key` is the byte its instruction is at, or 0 */
    uint32_t key;
    int line, col;          /* from 1; 0: unknown; LINE_UNRESOLVED */
    int promise_index;      /* of Promise.all, else -1 */
    bool constructor, async;
} JSSite;
#define LINE_UNRESOLVED (-2)

/* What an error keeps: it stays when the text of `stack` is made. */
typedef struct JSErrorStackData {
    JSValue text;  /* the value of `stack`, or uninitialized */
    JSThrowPlace place;
    uint32_t count;
    JSSite sites[];
} JSErrorStackData;

#define JS_MAX_SITES 127

static void js_place_free(JSRuntime *rt, JSThrowPlace *p)
{
    if (p->bc)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, p->bc));
    if (p->script)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, p->script));
    memset(p, 0, sizeof(*p));
}

static void js_site_free(JSRuntime *rt, JSSite *s)
{
    JS_FreeValueRT(rt, s->func);
    JS_FreeValueRT(rt, s->name);
    JS_FreeValueRT(rt, s->receiver);
    JS_FreeValueRT(rt, s->wasm);
    if (s->bc)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, s->bc));
}

static void js_site_mark(JSRuntime *rt, JSSite *s, JS_MarkFunc *mark_func)
{
    JS_MarkValue(rt, s->func, mark_func);
    JS_MarkValue(rt, s->receiver, mark_func);
    if (s->bc)
        JS_MarkValue(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, s->bc), mark_func);
}

static void js_free_stack_data(JSRuntime *rt, JSErrorStackData *esd)
{
    uint32_t i;

    if (!esd)
        return;
    for (i = 0; i < esd->count; i++)
        js_site_free(rt, &esd->sites[i]);
    JS_FreeValueRT(rt, esd->text);
    js_place_free(rt, &esd->place);
    js_free_rt(rt, esd);
}

static void js_error_stack_finalizer(JSRuntime *rt, JSValueConst val)
{
    js_free_stack_data(rt, JS_GetOpaque(val, JS_CLASS_ERROR_STACK));
}

static void js_error_stack_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JSErrorStackData *esd = JS_GetOpaque(val, JS_CLASS_ERROR_STACK);
    uint32_t i;

    if (!esd)
        return;
    for (i = 0; i < esd->count; i++)
        js_site_mark(rt, &esd->sites[i], mark_func);
    JS_MarkValue(rt, esd->text, mark_func);
    if (esd->place.bc)
        JS_MarkValue(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, esd->place.bc), mark_func);
    if (esd->place.script)
        JS_MarkValue(rt, JS_MKPTR(JS_TAG_OBJECT, esd->place.script), mark_func);
}

/* What the error `v` keeps, or NULL */
static JSErrorStackData *js_stack_data_of(JSValueConst v)
{
    JSObject *p = JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(v) : NULL;

    if (!p || p->class_id != JS_CLASS_ERROR || JS_VALUE_GET_TAG(p->u.object_data) != JS_TAG_OBJECT)
        return NULL;
    return JS_GetOpaque(p->u.object_data, JS_CLASS_ERROR_STACK);
}

static void js_drop_exception(JSContext *ctx)
{
    JS_FreeValue(ctx, JS_GetException(ctx));
}

/* ---- positions ---- */

/* The position of `key` in the code, with the column in UTF-16 units */
static void js_code_place1(JSContext *ctx, JSFunctionBytecode *b, uint32_t key, int *line, int *col)
{
    JSScript *s = b->script ? js_script_of(b->script) : NULL;
    const char *text;
    size_t len, pos, i;
    int first, n;

    *line = find_line_num(ctx, b, key, col);
    if (!s || s->ascii || !(text = js_script_text(s, &len)))
        return;
    /* the engine counts bytes */
    first = s->line_offset + 1;
    for (pos = 0, n = first; n < *line && pos < len; pos++) {
        uint8_t c = text[pos];

        n += c == '\n' || (c == '\r' && text[pos + 1] != '\n') || (c == 0xA8 || c == 0xA9 ? pos >= 2 && (uint8_t)text[pos - 1] == 0x80 && (uint8_t)text[pos - 2] == 0xE2 : 0);
    }
    n = *line == first ? s->column_offset : 0;
    i = *col - 1 > n ? *col - 1 - n : 0;
    if (pos + i <= len)
        *col = 1 + n + (int)js_utf16_units(text + pos, i);
}

static void js_code_place(JSContext *ctx, JSFunctionBytecode *b, uint32_t key, int *line, int *col)
{
    js_code_place1(ctx, b, key, line, col);
#if JS_ENABLE_DEBUGGER
    if (unlikely(ctx->rt->debug_nstarts != 0))
        JS_GetDebugStackPlace(ctx->rt, b->script_id, line, col);
#endif
}

static void js_site_resolve(JSContext *ctx, JSSite *s)
{
    if (s->line == LINE_UNRESOLVED)
        js_code_place(ctx, s->bc, s->key, &s->line, &s->col);
}

static void js_site_code(JSContext *ctx, JSSite *s, JSFunctionBytecode *b, int pc)
{
    s->bc = b;
    js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b));
    s->key = pc;
    if (pc < 0)
        s->line = s->col = 0;
    else if (js_has_baseline(b))
        js_code_place(ctx, b, pc, &s->line, &s->col); /* the table of positions goes with the program */
    else
        s->line = LINE_UNRESOLVED;
}

/* ---- the walk ---- */

/* The bytecode that the frame runs, and where in it */
static JSFunctionBytecode *js_frame_code(const JSRegBtFrame *f, int *pc)
{
    JSFunctionBytecode *b = f->bc;

    if (!b && js_class_has_bytecode(JS_VALUE_GET_OBJ(f->func)->class_id))
        b = JS_VALUE_GET_OBJ(f->func)->u.func.function_bytecode;
    if (b && f->rpc >= 0 && f->program)
        b = f->program;
    *pc = f->rpc;
    return b;
}

/* The promise that is settled with the outcome of `promise`, if only one is; NULL if there is none. *waiter: the function that awaits it. */
static JSObject *js_awaiting(JSObject *promise, JSAsyncFunctionData **waiter, int *index)
{
    JSJobEntry *e;
    JSObject *p;

    *waiter = NULL;
    *index = -1;
    if (promise->u.promise.state != JS_PROMISE_PENDING || !(e = promise->u.promise.u.reactions) || e->next != e)
        return NULL;
    if (e->kind == JS_JOB_AWAIT) {
        *waiter = js_job_waiter(e);
        return js_promise_of((*waiter)->resolving_funcs[0]);
    }
    if (e->kind != JS_JOB_REACTION)
        return NULL;
    if (JS_IsObject(e->argv[JR_HANDLER]) && (p = JS_VALUE_GET_OBJ(e->argv[JR_HANDLER]))->class_id == JS_CLASS_C_FUNCTION_DATA) {
        JSCFunctionDataRecord *r = p->u.c_function_data_record;

        /* the function is for one element, or for all, and then the reaction has the place */
        const JSValue at = JS_VALUE_GET_TAG(e->argv[JR_RESOLVE]) == JS_TAG_INT ? e->argv[JR_RESOLVE] : r->data[1];

        if (r->func != js_promise_all_resolve_element || (r->magic & 3) != 0 || !JS_IsObject(r->data[3]) || JS_VALUE_GET_TAG(at) != JS_TAG_INT)
            return NULL;
        *index = JS_VALUE_GET_INT(at);
        p = JS_VALUE_GET_OBJ(r->data[3]);
        return p->class_id == JS_CLASS_PROMISE_RESOLVE_FUNCTION ? js_promise_of(p->u.promise_function_data->promise) : NULL;
    }
    return js_promise_of(e->argv[JR_RESOLVE]);
}

static bool js_is_text(JSContext *ctx, JSValueConst v, const char *text)
{
    const char *s = JS_IsString(v) ? JS_ToCString(ctx, v) : NULL;
    const bool is = s != NULL && !strcmp(s, text);

    JS_FreeCString(ctx, s);
    return is;
}

/* The frames, innermost first. With `skip` the first one is left out; with `filter` all up to that function are. NULL: no memory */
static JSErrorStackData *js_capture_sites(JSContext *ctx, int limit, JSValueConst filter, bool skip, bool async)
{
    JSRuntime *rt = ctx->rt;
    JSRegBtFrame bt[JS_MAX_SITES + 1];
    JSErrorStackData *esd;
    const bool filtered = JS_IsFunction(ctx, filter);
    int nb, i, start = 0, count = 0, pc;
    JSObject *promise = NULL;
    JSFunctionBytecode *b;

    limit = max_int(0, min_int(limit, JS_MAX_SITES));
    nb = limit == 0 ? 0 : regvm_fill_backtrace_frames(rt, bt, filtered || async ? countof(bt) : limit + skip, true);
    if (filtered) {
        while (start < nb && !js_same_value(ctx, bt[start].func, filter))
            start++;
        start = min_int(start + 1, nb);
    } else if (skip && nb > 0) {
        start = 1;
    }
    esd = js_mallocz_rt(rt, sizeof(*esd) + (min_int(limit, nb - start) + (async ? min_int(limit, 16) : 0)) * sizeof(JSSite));
    if (!esd)
        return NULL;
    esd->text = JS_UNINITIALIZED;
    for (i = start; i < nb && count < limit; i++) {
        JSSite *s = &esd->sites[count];

#if JS_ENABLE_DEBUGGER
        /* the copy of a frame that is further out too */
        if (bt[i].sf != NULL && bt[i].sf == rt->debug_eval_frame)
            continue;
#endif
        if (JS_IsObject(bt[i].func) && JS_VALUE_GET_OBJ(bt[i].func)->class_id == JS_CLASS_C_FUNCTION && JS_VALUE_GET_OBJ(bt[i].func)->u.cfunc.hidden)
            continue;
        /* V8's constructor of arrays has no frame */
        if (JS_IsObject(bt[i].func) && JS_VALUE_GET_OBJ(bt[i].func)->class_id == JS_CLASS_C_FUNCTION &&
            JS_VALUE_GET_OBJ(bt[i].func)->u.cfunc.c_function.generic == js_array_constructor)
            continue;
        count++;
        s->wasm = JS_UNDEFINED;
#if QJS_WASM && !QJS_JIT_TPL
        if (bt[i].wasm) {
            s->func = JS_UNDEFINED;
            s->receiver = JS_UNINITIALIZED;
            s->promise_index = -1;
            js_wasm_bt_names(ctx, &bt[i], &s->name, &s->wasm);
            if (JS_IsUndefined(s->wasm))
                s->wasm = js_empty_string(rt);
            s->number = js_wasm_bt_number(&bt[i]);
            s->key = bt[i].wasm_at;
            s->line = s->key != 0 ? 1 : 0;
            s->col = s->key != 0 ? (int)s->key + 1 : 0;
            continue;
        }
#endif
        s->func = js_dup(bt[i].func);
        s->receiver = js_dup(bt[i].receiver);
        if (bt[i].receiver_shape) {
            JSObject *proto = bt[i].receiver_shape->proto;

            s->receiver = JS_NewObjectProto(ctx, proto ? JS_MKPTR(JS_TAG_OBJECT, proto) : JS_NULL);
            if (JS_IsException(s->receiver)) {
                js_drop_exception(ctx);
                s->receiver = JS_UNINITIALIZED;
            }
        }
        s->constructor = bt[i].is_constructor;
        s->promise_index = -1;
        b = js_frame_code(&bt[i], &pc);
        s->name = get_func_name_value(ctx, bt[i].func);
        if (JS_IsNull(s->name) && b && b->func_name != JS_ATOM_NULL)
            s->name = JS_AtomToString(ctx, b->func_name);
        if (JS_IsException(s->name)) {
            js_drop_exception(ctx);
            s->name = JS_NULL;
        }
        if (b) {
            /* what `new Function` made: its text is that of an evaluation */
            if (b->script && b->script_pos <= 1 && js_script_of(b->script)->is_eval && js_is_text(ctx, s->name, "anonymous")) {
                JS_FreeValue(ctx, s->name);
                s->name = JS_AtomToString(ctx, JS_ATOM_eval);
            }
            if (b->func_name == JS_ATOM__eval_) {
                JS_FreeValue(ctx, s->name);
                s->name = b->script && js_script_of(b->script)->is_eval ? JS_AtomToString(ctx, JS_ATOM_eval) : JS_NULL;
                JS_FreeValue(ctx, s->func);
                s->func = JS_UNDEFINED;
                JS_FreeValue(ctx, s->receiver);
                s->receiver = JS_UNDEFINED;
            }
            js_site_code(ctx, s, b, pc);
        }
        if (b && b->backtrace_barrier)
            break;
    }
    /* only the frame of an async function names its object; that of a builtin leaves the field as it was */
    b = async && nb > 0 && nb < (int)countof(bt) && bt[nb - 1].sf ? js_frame_code(&bt[nb - 1], &pc) : NULL;
#if QJS_REGVM_RECORD
    if (b)
        regvm_sf_materialize(rt, bt[nb - 1].sf);        /* a frame in the arena has the field only when asked for it */
#endif
    if (b && b->func_kind == JS_FUNC_ASYNC && bt[nb - 1].sf->cur_gc_obj &&
        JS_GC_TYPE(bt[nb - 1].sf->cur_gc_obj) == JS_GC_OBJ_TYPE_ASYNC_FUNCTION)
        promise = js_promise_of(((JSAsyncFunctionData *)bt[nb - 1].sf->cur_gc_obj)->resolving_funcs[0]);
    for (i = 0; promise != NULL && count < limit && i < 16; i++) {
        JSAsyncFunctionData *w;
        int index;
        JSSite *s;

        promise = js_awaiting(promise, &w, &index);
        if (!w && index < 0)
            continue;
        s = &esd->sites[count++];
        s->wasm = JS_UNDEFINED;
        s->func = JS_UNDEFINED;
        s->receiver = JS_UNINITIALIZED;
        s->name = JS_NULL;
        s->async = true;
        s->promise_index = index;
        if (w) {
            JSStackFrame *sf = &w->func_state.frame;

            b = js_code_of(sf->cur_func);
            pc = b && sf->cur_pc && sf->cur_pc >= b->regvm_code && sf->cur_pc < b->regvm_code + b->regvm_len ? (int)(sf->cur_pc - b->regvm_code) : -1;
            s->func = js_dup(sf->cur_func);
            s->name = get_func_name_value(ctx, sf->cur_func);
            if (b)
                js_site_code(ctx, s, b, pc);
        }
    }
    esd->count = count;
    return esd;
}

/* ---- the text ---- */

static void js_put_value(JSContext *ctx, DynBuf *d, JSValueConst v)
{
    size_t len;
    const char *str = JS_ToCStringLen(ctx, &len, v);

    if (!str) {
        js_drop_exception(ctx);
        return;
    }
    dbuf_put(d, (const uint8_t *)str, len);
    JS_FreeCString(ctx, str);
}

static uint32_t js_string_length(JSValueConst v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_STRING_ROPE ? 1 : JS_VALUE_GET_STRING(v)->len;
}

static bool js_site_has_name(const JSSite *s)
{
    return JS_IsString(s->name) && js_string_length(s->name) != 0;
}

static JSScript *js_site_script(const JSSite *s)
{
    return s->bc && s->bc->script ? js_script_of(s->bc->script) : NULL;
}

/* The name of the script: a string, or undefined */
static JSValueConst js_shown_name(const JSScript *s)
{
    return !JS_IsUndefined(s->source_url) ? s->source_url : s->name;
}

static void js_put_eval_origin(JSContext *ctx, DynBuf *d, const JSScript *s)
{
    int line, col;

    dbuf_putstr(d, "eval at ");
    if (JS_IsString(s->eval_name) && js_string_length(s->eval_name) != 0)
        js_put_value(ctx, d, s->eval_name);
    else
        dbuf_putstr(d, "<anonymous>");
    if (!s->eval_place.bc)
        return;
    js_code_place(ctx, s->eval_place.bc, s->eval_place.key, &line, &col);
    dbuf_putstr(d, " (");
    if (s->eval_place.bc->script) {
        const JSScript *from = js_script_of(s->eval_place.bc->script);

        if (from->is_eval && JS_IsUndefined(from->source_url)) {
            js_put_eval_origin(ctx, d, from);
            dbuf_putstr(d, ", <anonymous>");
        } else if (JS_IsUndefined(js_shown_name(from))) {
            dbuf_putstr(d, "<anonymous>");
        } else {
            js_put_value(ctx, d, js_shown_name(from));
        }
    } else if (s->eval_place.bc->filename != JS_ATOM_NULL) {
        JSValue file = JS_AtomToString(ctx, s->eval_place.bc->filename);

        js_put_value(ctx, d, file);
        JS_FreeValue(ctx, file);
    }
    dbuf_printf(d, ":%d:%d)", line, col);
}

static void js_put_location(JSContext *ctx, DynBuf *d, JSSite *s)
{
    JSScript *script = js_site_script(s);

    if (s->promise_index >= 0) {
        dbuf_printf(d, "index %d", s->promise_index);
        return;
    }
    if (!s->bc) {
        dbuf_putstr(d, "<anonymous>");
        return;
    }
    js_site_resolve(ctx, s);
    if (!script) {
        JSValue v = JS_AtomToString(ctx, s->bc->filename);

        if (JS_IsString(v) && js_string_length(v) == 0)
            dbuf_putstr(d, "<anonymous>");
        else
            js_put_value(ctx, d, v);
        JS_FreeValue(ctx, v);
    } else {
        JSValueConst name = js_shown_name(script);

        if (JS_IsUndefined(name) || JS_IsNull(name)) {
            if (script->is_eval) {
                js_put_eval_origin(ctx, d, script);
                dbuf_putstr(d, ", ");
            }
            dbuf_putstr(d, "<anonymous>");
        } else {
            js_put_value(ctx, d, name);
        }
    }
    if (s->line > 0)
        dbuf_printf(d, ":%d:%d", s->line, s->col);
}

/* The value of an own data property that can be read without running code, or undefined */
static JSValueConst js_plain_property(JSObject *p, JSAtom atom)
{
    JSProperty *pr;
    JSShapeProperty *prs = find_own_property(&pr, p, atom);

    return prs && (prs->flags & JS_PROP_TMASK) == JS_PROP_NORMAL ? pr->u.value : JS_UNDEFINED;
}

/* The text of an atom or of a function's name: a string, or undefined */
static JSValue js_tag_or_constructor(JSContext *ctx, JSObject *p)
{
    JSValueConst v;
    JSValue name;

    for (; p != NULL && p->class_id != JS_CLASS_PROXY; p = p->shape->proto) {
        v = js_plain_property(p, JS_ATOM_Symbol_toStringTag);
        if (JS_IsString(v))
            return js_dup(v);
        v = js_plain_property(p, JS_ATOM_constructor);
        if (JS_IsFunction(ctx, v)) {
            name = get_func_name_value(ctx, v);
            if (JS_IsString(name) && js_string_length(name) != 0)
                return name;
            JS_FreeValue(ctx, name);
        }
    }
    return JS_UNDEFINED;
}

/* A builtin does not note its receiver: the class or object that has this function stands for it. */
static JSValue js_builtin_type_name(JSContext *ctx, JSValueConst func)
{
    static const char *const spaces[] = { "JSON", "Math", "Reflect", "Atomics", "Intl", "WebAssembly", "console" };
    JSObject *f = JS_VALUE_GET_OBJ(func), *p;
    JSContext *realm = f->class_id == JS_CLASS_C_FUNCTION ? f->u.cfunc.realm : NULL;
    JSValue name = JS_UNDEFINED;
    JSValueConst v, c;
    JSAtom atom, atom1;
    int i, n;

    if (!realm)
        return JS_UNDEFINED;
    v = js_plain_property(f, JS_ATOM_name);
    if (!JS_IsString(v) || (atom = JS_ValueToAtom(ctx, v)) == JS_ATOM_NULL)
        return JS_UNDEFINED;
    for (i = 1, n = ctx->rt->class_count; i < n && JS_IsUndefined(name); i++) {
        if (!JS_IsObject(realm->class_proto[i]))
            continue;
        p = JS_VALUE_GET_OBJ(realm->class_proto[i]);
        v = js_plain_property(p, atom);
        if (JS_IsObject(v) && JS_VALUE_GET_OBJ(v) == f) {
            name = js_tag_or_constructor(ctx, p);
            break;
        }
        c = js_plain_property(p, JS_ATOM_constructor);
        if (!JS_IsObject(c))
            continue;
        v = js_plain_property(JS_VALUE_GET_OBJ(c), atom);
        if (JS_IsObject(v) && JS_VALUE_GET_OBJ(v) == f)
            name = get_func_name_value(ctx, c);
    }
    for (i = 0; i < (int)countof(spaces) && JS_IsUndefined(name) && JS_IsObject(realm->global_obj); i++) {
        atom1 = JS_NewAtom(ctx, spaces[i]);
        c = js_plain_property(JS_VALUE_GET_OBJ(realm->global_obj), atom1);
        if (JS_IsObject(c)) {
            v = js_plain_property(JS_VALUE_GET_OBJ(c), atom);
            if (JS_IsObject(v) && JS_VALUE_GET_OBJ(v) == f)
                name = JS_AtomToString(ctx, atom1);
        }
        JS_FreeAtom(ctx, atom1);
    }
    JS_FreeAtom(ctx, atom);
    return name;
}

static bool js_site_is_toplevel(JSContext *ctx, const JSSite *s)
{
    JSObject *p;

    if (JS_IsUndefined(s->receiver) || JS_IsNull(s->receiver))
        return true;
    if (!s->bc)
        return false;
    if (JS_VALUE_GET_TAG(s->receiver) == JS_TAG_UNINITIALIZED)
        return true;
    if (!JS_IsObject(s->receiver))
        return false;
    p = JS_VALUE_GET_OBJ(s->receiver);
    return JS_IsObject(ctx->global_obj) && p == JS_VALUE_GET_OBJ(ctx->global_obj);
}

/* What V8 calls the type: a string, or undefined */
static JSValue js_site_type_name(JSContext *ctx, const JSSite *s)
{
    JSValue name;
    int id;

    if (!s->bc)
        return JS_IsObject(s->func) ? js_builtin_type_name(ctx, s->func) : JS_UNDEFINED;
    if (JS_VALUE_GET_TAG(s->receiver) == JS_TAG_UNINITIALIZED || JS_IsUndefined(s->receiver) || JS_IsNull(s->receiver))
        return JS_UNDEFINED;
    if (JS_IsObject(s->receiver)) {
        if (JS_VALUE_GET_OBJ(s->receiver)->class_id == JS_CLASS_PROXY)
            return JS_NewString(ctx, "Proxy");
        if (JS_IsFunction(ctx, s->receiver)) {
            name = get_func_name_value(ctx, s->receiver);
            if (JS_IsString(name) && js_string_length(name) != 0)
                return name;
            JS_FreeValue(ctx, name);
            return JS_AtomToString(ctx, JS_ATOM_Function);
        }
        name = js_tag_or_constructor(ctx, JS_VALUE_GET_OBJ(s->receiver));
        return JS_IsUndefined(name) ? JS_AtomToString(ctx, JS_ATOM_Object) : name;
    }
    id = JS_IsString(s->receiver) ? JS_CLASS_STRING : JS_IsNumber(s->receiver) ? JS_CLASS_NUMBER : JS_IsBool(s->receiver) ? JS_CLASS_BOOLEAN :
        JS_IsSymbol(s->receiver) ? JS_CLASS_SYMBOL : JS_CLASS_BIG_INT;
    return JS_IsObject(ctx->class_proto[id]) ? js_tag_or_constructor(ctx, JS_VALUE_GET_OBJ(ctx->class_proto[id])) : JS_UNDEFINED;
}

static bool js_property_is(JSShapeProperty *prs, JSProperty *pr, const JSObject *f)
{
    if ((prs->flags & JS_PROP_TMASK) == JS_PROP_NORMAL)
        return JS_IsObject(pr->u.value) && JS_VALUE_GET_OBJ(pr->u.value) == f;
    if ((prs->flags & JS_PROP_TMASK) == JS_PROP_GETSET)
        return JS_PR_GS(pr).getter == f || JS_PR_GS(pr).setter == f;
    return false;
}

/* The one property of the receiver that has the function: a string, or null */
static JSValue js_site_method_name(JSContext *ctx, const JSSite *s)
{
    JSObject *p, *f;
    JSShapeProperty *prs;
    JSProperty *pr;
    JSAtom found = JS_ATOM_NULL, atom;
    uint32_t i;

    if (!JS_IsObject(s->receiver) || !JS_IsObject(s->func) || !s->bc)
        return JS_NULL;
    f = JS_VALUE_GET_OBJ(s->func);
    atom = s->bc->func_name;
    if (atom != JS_ATOM_NULL) {
        for (p = JS_VALUE_GET_OBJ(s->receiver); p != NULL && p->class_id != JS_CLASS_PROXY; p = p->shape->proto) {
            prs = find_own_property(&pr, p, atom);
            if (prs) {
                if (js_property_is(prs, pr, f))
                    return JS_AtomToString(ctx, atom);
                break;
            }
        }
    }
    for (p = JS_VALUE_GET_OBJ(s->receiver); p != NULL && p->class_id != JS_CLASS_PROXY; p = p->shape->proto) {
        for (i = 0, prs = get_shape_prop(p->shape); i < p->shape->prop_count; i++, prs++) {
            if (prs->atom == JS_ATOM_NULL || JS_AtomGetKind(ctx, prs->atom) != JS_ATOM_KIND_STRING || !js_property_is(prs, &p->prop[i], f))
                continue;
            if (found != JS_ATOM_NULL && found != prs->atom)
                return JS_NULL;
            found = prs->atom;
        }
    }
    return found != JS_ATOM_NULL ? JS_AtomToString(ctx, found) : JS_NULL;
}

static bool js_is_name_byte(uint8_t c);

/* "Type.name [as other]" */
static void js_put_method(JSContext *ctx, DynBuf *d, const JSSite *s)
{
    JSValue type = js_site_type_name(ctx, s), method = js_site_method_name(ctx, s);
    const char *t = JS_IsString(type) ? JS_ToCString(ctx, type) : NULL, *m = JS_IsString(method) ? JS_ToCString(ctx, method) : NULL,
        *n = js_site_has_name(s) ? JS_ToCString(ctx, s->name) : NULL;
    size_t tl = t ? strlen(t) : 0, ml = m ? strlen(m) : 0, nl = n ? strlen(n) : 0;

    if (nl != 0) {
        const bool access = !strncmp(n, "get ", 4) || !strncmp(n, "set ", 4);
        size_t i;

        /* no type for a name that is no identifier */
        for (i = 0; i < nl && (js_is_name_byte(n[i]) && !(i == 0 && n[0] >= '0' && n[0] <= '9')); i++)
            ;
        if (tl != 0 && strncmp(n, t, tl) && i == nl && n[0] != '#')
            dbuf_putstr(d, t), dbuf_putc(d, '.');
        dbuf_putstr(d, n);
        if (ml != 0 && !access && !(nl >= ml && !strcmp(n + nl - ml, m) && (nl == ml || n[nl - ml - 1] == '.' || n[nl - ml - 1] == ' ')))
            dbuf_putstr(d, " [as "), dbuf_putstr(d, m), dbuf_putc(d, ']');
    } else {
        if (tl != 0)
            dbuf_putstr(d, t), dbuf_putc(d, '.');
        dbuf_putstr(d, ml ? m : "<anonymous>");
    }
    JS_FreeCString(ctx, t);
    JS_FreeCString(ctx, m);
    JS_FreeCString(ctx, n);
    JS_FreeValue(ctx, type);
    JS_FreeValue(ctx, method);
    if (JS_HasException(ctx))
        js_drop_exception(ctx);
}

static void js_put_site(JSContext *ctx, DynBuf *d, JSSite *s)
{
    if (JS_IsString(s->wasm)) {
        const bool named = js_site_has_name(s);

        if (named)
            js_put_value(ctx, d, s->name), dbuf_putstr(d, " (");
        js_put_wasm_place(ctx, d, s->wasm, s->number, s->key);
        if (named)
            dbuf_putc(d, ')');
        return;
    }
    if (s->async)
        dbuf_putstr(d, "async ");
    else if (s->constructor)
        dbuf_putstr(d, "new ");
    if (s->promise_index >= 0)
        dbuf_putstr(d, "Promise.all (");
    else if (!s->async && !s->constructor && !js_site_is_toplevel(ctx, s))
        js_put_method(ctx, d, s), dbuf_putstr(d, " (");
    else if (js_site_has_name(s))
        js_put_value(ctx, d, s->name), dbuf_putstr(d, " (");
    else if (s->constructor || !s->bc)
        dbuf_putstr(d, "<anonymous> (");
    else {
        js_put_location(ctx, d, s);
        return;
    }
    js_put_location(ctx, d, s);
    dbuf_putc(d, ')');
}

static JSValue js_dbuf_string(JSContext *ctx, DynBuf *d)
{
    JSValue v = dbuf_error(d) ? JS_ThrowOutOfMemory(ctx) : JS_NewStringLen(ctx, (char *)d->buf, d->size);

    dbuf_free(d);
    return v;
}

static JSValue js_new_site(JSContext *ctx, const JSSite *s)
{
    JSValue obj = JS_NewObjectClass(ctx, JS_CLASS_CALL_SITE);
    JSSite *s1;

    if (JS_IsException(obj))
        return obj;
    s1 = js_malloc(ctx, sizeof(*s1));
    if (!s1) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    *s1 = *s;
    js_dup(s1->func);
    js_dup(s1->name);
    js_dup(s1->receiver);
    js_dup(s1->wasm);
    if (s1->bc)
        js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, s1->bc));
    JS_SetOpaqueInternal(obj, s1);
    return obj;
}

/* Error.prepareStackTrace, as the program has it now */
static JSValue js_prepare_function(JSContext *ctx)
{
    JSValue f = JS_IsObject(ctx->error_ctor) ? JS_GetPropertyStr(ctx, ctx->error_ctor, "prepareStackTrace") : JS_UNDEFINED;

    if (JS_IsException(f)) {
        js_drop_exception(ctx);
        return JS_UNDEFINED;
    }
    if (JS_IsFunction(ctx, f))
        return f;
    JS_FreeValue(ctx, f);
    return JS_UNDEFINED;
}

/* The value of `stack`. The host's function makes it, or Error.prepareStackTrace; else it is a text. */
static JSValue js_make_stack(JSContext *ctx, JSErrorStackData *esd, JSValueConst error)
{
    JSRuntime *rt = ctx->rt;
    JSEmbedRT *e = &rt->embed;
    JSValue f = rt->in_build_stack_trace || e->prepare_hook ? JS_UNDEFINED : js_prepare_function(ctx);
    const bool prepared = !rt->in_build_stack_trace && (e->prepare_hook != NULL || !JS_IsUndefined(f));
    JSValue v;
    DynBuf d;
    uint32_t i;

    if (prepared) {
        JSValue sites = JS_NewArray(ctx);
        JSValueConst args[2];

        if (JS_IsException(sites)) {
            JS_FreeValue(ctx, f);
            return sites;
        }
        for (i = 0; i < esd->count; i++) {
            v = js_new_site(ctx, &esd->sites[i]);
            if (JS_IsException(v) || JS_DefinePropertyValueUint32(ctx, sites, i, v, JS_PROP_C_W_E) < 0) {
                JS_FreeValue(ctx, sites);
                JS_FreeValue(ctx, f);
                return JS_EXCEPTION;
            }
        }
        rt->in_build_stack_trace = true; /* the errors in there get the text */
        if (e->prepare_hook) {
            JSHostSaved saved;

            js_host_enter(ctx, &saved);
            v = e->prepare_hook(ctx, error, sites, e->prepare_opaque);
            js_host_leave(ctx, &saved);
            if (JS_IsException(v))
                js_host_failed(ctx);
        } else {
            args[0] = error;
            args[1] = sites;
            v = JS_Call(ctx, f, ctx->error_ctor, 2, args);
            JS_FreeValue(ctx, f);
        }
        rt->in_build_stack_trace = false;
        JS_FreeValue(ctx, sites);
        return v;
    }
    js_dbuf_init(ctx, &d);
    v = js_error_toString(ctx, error, 0, NULL);
    if (JS_IsException(v)) {
        if (JS_IsUncatchableError(rt->current_exception)) {
            dbuf_free(&d);
            return v;
        }
        js_drop_exception(ctx);
        dbuf_putstr(&d, "<error>");
    } else {
        js_put_value(ctx, &d, v);
        JS_FreeValue(ctx, v);
    }
    for (i = 0; i < esd->count; i++) {
        dbuf_putstr(&d, "\n    at ");
        js_put_site(ctx, &d, &esd->sites[i]);
    }
    return js_dbuf_string(ctx, &d);
}

static JSValue js_embed_error_stack(JSContext *ctx, JSValueConst error)
{
    JSErrorStackData *esd = js_stack_data_of(error);
    JSValue keep, v;

    if (!esd)
        return JS_UNDEFINED;
    if (JS_VALUE_GET_TAG(esd->text) == JS_TAG_UNINITIALIZED) {
        keep = js_dup(JS_VALUE_GET_OBJ(error)->u.object_data);
        v = js_make_stack(ctx, esd, error);
        if (JS_IsException(v)) {
            JS_FreeValue(ctx, keep);
            return v;
        }
        if (JS_VALUE_GET_TAG(esd->text) == JS_TAG_UNINITIALIZED)
            esd->text = v;
        else
            JS_FreeValue(ctx, v); /* the function that made it has read `stack` */
        v = js_dup(esd->text);
        JS_FreeValue(ctx, keep);
        return v;
    }
    return js_dup(esd->text);
}

#if JS_ENABLE_DEBUGGER
/* Makes the text of an error that the program has not made: Error.prepareStackTrace is not asked. */
static void js_plain_error_stack(JSContext *ctx, JSValueConst error)
{
    JSRuntime *rt = ctx->rt;
    const bool building = rt->in_build_stack_trace;

    rt->in_build_stack_trace = true;
    JS_FreeValue(ctx, js_embed_error_stack(ctx, error));
    rt->in_build_stack_trace = building;
}
#endif

/* ---- the name of what was called ---- */

static bool js_is_name_byte(uint8_t c)
{
    return c >= 0x80 || c == '_' || c == '$' || c == '#' || (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z');
}

static bool js_is_blank(uint8_t c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

/* Behind the bracket that closes the one at `i`; `end` if none does */
static size_t js_skip_brackets(const char *t, size_t i, size_t end)
{
    int depth = 0;

    for (; i < end; i++) {
        char c = t[i];

        if (c == '"' || c == '\'' || c == '`') {
            for (i++; i < end && t[i] != c; i++)
                i += t[i] == '\\';
        } else if (c == '(' || c == '[' || c == '{') {
            depth++;
        } else if (c == ')' || c == ']' || c == '}') {
            if (--depth == 0)
                return i + 1;
        }
    }
    return end;
}

static bool js_is_statement_word(const char *t, size_t len)
{
    static const char words[] = " function class async var let const return throw await yield for if while do switch case typeof void delete ";
    size_t i;

    for (i = 0; i + len + 1 < sizeof(words); i++)
        if (words[i] == ' ' && words[i + len + 1] == ' ' && !memcmp(words + i + 1, t, len))
            return true;
    return false;
}

/* Prints the expression whose value was called at `pos`: V8 names it in this way. False: it is not one of the simple kinds. */
static bool js_put_callee(DynBuf *d, const char *t, size_t len, size_t pos)
{
    size_t i = pos, j, end = min_int64(len, pos + 2000), low = pos > 2000 ? pos - 2000 : 0;
    bool any = false;

    if (pos >= len)
        return false;
    /* back to the start of a.b[c].d */
    for (;;) {
        for (j = i; j > low && js_is_blank(t[j - 1]); j--)
            ;
        if (i == pos && (t[pos] == '(' || t[pos] == '`') && j > low && (js_is_name_byte(t[j - 1]) || t[j - 1] == ')' || t[j - 1] == ']')) {
            /* the brackets of the call: what is called is before them */
        } else if (j > low && t[j - 1] == '.' && !(j > low + 1 && t[j - 2] == '.')) {
            j--;
            if (j > low && t[j - 1] == '?')
                j--;
        } else if (!(j > low && t[j - 1] == '[' && i == pos && pos > 0)) {
            break;
        } else {
            j--;
        }
        while (j > low && js_is_blank(t[j - 1]))
            j--;
        while (j > low && (t[j - 1] == ')' || t[j - 1] == ']')) {
            int depth = 0;

            do {
                j--;
                if (t[j] == '"' || t[j] == '\'') {
                    uint8_t quote = t[j];

                    while (j > low && t[--j] != quote)
                        ;
                    if (j == low || t[j - 1] == '\\')
                        return false;
                    continue;
                }
                if (t[j] == '`')
                    return false;
                depth += (t[j] == ')' || t[j] == ']') - (t[j] == '(' || t[j] == '[');
            } while (depth > 0 && j > low);
            if (depth)
                return false;
        }
        while (j > low && js_is_name_byte(t[j - 1]))
            j--;
        if (j == i)
            return false;
        i = j;
    }
    if (end - i > 4 && !memcmp(t + i, "new", 3) && !js_is_name_byte(t[i + 3]))
        for (i += 3; i < end && js_is_blank(t[i]); i++)
            ;
    for (; i < end; ) {
        uint8_t c = t[i];

        if (js_is_blank(c)) {
            i++;
        } else if (js_is_name_byte(c)) {
            if (any && d->buf[d->size - 1] != '.')
                break;
            j = i;
            while (i < end && js_is_name_byte(t[i]))
                i++;
            if (!any && js_is_statement_word(t + j, i - j))
                return false;
            dbuf_put(d, (const uint8_t *)t + j, i - j);
            any = true;
        } else if (c == '.' && any) {
            dbuf_putc(d, '.');
            i++;
        } else if (c == '?' && any && t[i + 1] == '.') {
            i += 2;
            if (t[i] != '(' && t[i] != '[')
                dbuf_putstr(d, "?.");
        } else if (c == '[' && any) {
            j = js_skip_brackets(t, i, end);
            if (t[i + 1] == '"' || t[i + 1] == '\'') {
                dbuf_putc(d, '.');
                dbuf_put(d, (const uint8_t *)t + i + 2, max_int(0, (int)(j - i) - 4));
            } else {
                size_t k = i + 1;

                while (k < j - 1 && (js_is_name_byte(t[k]) || t[k] == '.'))
                    k++;
                if (k == j - 1)
                    dbuf_put(d, (const uint8_t *)t + i, j - i);
                else
                    dbuf_putstr(d, "[(intermediate value)]");
            }
            i = j;
        } else if (c == '(' && !any) {
            size_t k = i + 1;

            j = js_skip_brackets(t, i, end);
            while (k < j - 1 && (js_is_name_byte(t[k]) || t[k] == '.'))
                k++;
            if (k == i + 1 && k + 1 >= j)
                return false; /* (): there is no value in them */
            if (k == j - 1)
                dbuf_put(d, (const uint8_t *)t + i + 1, j - i - 2);
            else
                dbuf_putstr(d, "(intermediate value)");
            any = true;
            i = j;
        } else if (c == '(' && i < pos) {
            dbuf_putstr(d, "(...)");
            i = js_skip_brackets(t, i, end);
        } else {
            break;
        }
    }
    return any && d->buf[d->size - 1] != '.';
}

/* The text at the position of `key`: *len bytes from *pos on belong to the script. */
static const char *js_code_text(JSContext *ctx, JSFunctionBytecode *b, uint32_t key, size_t *len, size_t *pos)
{
    JSScript *s = b->script ? js_script_of(b->script) : NULL;
    const char *text = s ? js_script_text(s, len) : NULL;
    int line, col, n;
    size_t i;

    if (!text)
        return NULL;
    line = find_line_num(ctx, b, key, &col);
    for (i = 0, n = s->line_offset + 1; n < line && i < *len; i++) {
        uint8_t c = text[i];

        n += c == '\n' || (c == '\r' && text[i + 1] != '\n') || ((c == 0xA8 || c == 0xA9) && i >= 2 && (uint8_t)text[i - 1] == 0x80 && (uint8_t)text[i - 2] == 0xE2);
    }
    if (n != line)
        return NULL;
    col -= 1 + (line == s->line_offset + 1 ? s->column_offset : 0);
    if (col < 0 || (size_t)col > *len - i)
        return NULL;
    *pos = i + col;
    return text;
}

/* Puts the name of what was called into the message of an error that was made without it. */
static void js_name_callee(JSContext *ctx, JSObject *error, const JSSite *s, int kind)
{
    static const char *const before[] = { "", "", "Class constructor ", "" };
    static const char *const after[] = { " is not a function", " is not a constructor", " cannot be invoked without 'new'", " is not iterable" };
    const char *text;
    size_t len, pos;
    JSValue v;
    DynBuf d;

    if (kind == 3) {
        js_dbuf_init(ctx, &d);
        if (js_site_has_name(s))
            js_put_value(ctx, &d, s->name);
    } else if (!s->bc || (int)s->key < 0 || !(text = js_code_text(ctx, s->bc, s->key, &len, &pos))) {
        return;
    } else if (js_dbuf_init(ctx, &d), !js_put_callee(&d, text, len, pos)) {
        if (kind == 4) {
            dbuf_free(&d);
            return; /* it says the value */
        }
        d.size = 0;
        dbuf_putstr(&d, "(intermediate value)");
    }
    dbuf_putstr(&d, after[kind - 1]);
    dbuf_putc(&d, 0);
    if (!dbuf_error(&d)) {
        DynBuf d1;

        js_dbuf_init(ctx, &d1);
        dbuf_putstr(&d1, before[kind - 1]);
        dbuf_put(&d1, d.buf, d.size - 1);
        v = js_dbuf_string(ctx, &d1);
        if (JS_IsException(v) || JS_DefinePropertyValue(ctx, JS_MKPTR(JS_TAG_OBJECT, error), JS_ATOM_message, v, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
            js_drop_exception(ctx);
    }
    dbuf_free(&d);
}

/* ---- where a value was thrown ---- */

/* The value that was thrown leaves the innermost frame, or meets a handler there. */
static void js_note_throw(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    JSEmbedRT *e = &rt->embed;
    JSValueConst exc = rt->current_exception;
    JSRegBtFrame bt[8];
    JSThrowPlace *place;
    JSErrorStackData *esd;
    JSFunctionBytecode *b = NULL;
    const char *text;
    size_t len, pos;
    int i, n, pc = -1;
    bool again;

    e->place_waits = false;
    if (JS_IsUninitialized(exc) || JS_IsNull(exc) || JS_IsUncatchableError(exc))
        return;
    n = regvm_fill_backtrace_frames(rt, bt, countof(bt), false);
    for (i = 0; i < n; i++) {
        b = js_frame_code(&bt[i], &pc);
        if (b && b->script && pc >= 0)
            break;
    }
    if (i == n)
        return;
    esd = js_stack_data_of(exc);
    place = esd ? &esd->place : &e->thrown_place;
    again = place->bc != NULL || place->line != 0;
    if (!esd) {
        again = again && !JS_IsUninitialized(e->thrown) && js_same_value(ctx, e->thrown, exc);
        if (!again) {
            JS_FreeValueRT(rt, e->thrown);
            e->thrown = js_dup(exc);
        }
    }
    /* a value that is on its way out keeps its place, unless a `throw` took it up again */
    if (again && !((text = js_code_text(ctx, b, pc, &len, &pos)) != NULL && len - pos > 5 && !memcmp(text + pos, "throw", 5) && !js_is_name_byte(text[pos + 5])))
        return;
    js_place_free(rt, place);
    if (js_has_baseline(b)) {
        js_code_place(ctx, b, pc, &place->line, &place->col);
        place->script = b->script;
        js_dup(JS_MKPTR(JS_TAG_OBJECT, b->script));
    } else {
        place->bc = b;
        js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b));
        place->key = pc;
    }
}

/* The place of a mistake in a source that was not compiled, which js_parse_error left, belongs to `script`. */
static void js_place_in_script(JSContext *ctx, JSObject *script)
{
    JSErrorStackData *esd = js_stack_data_of(ctx->rt->current_exception);

    if (esd && esd->place.line > 0 && !esd->place.script && !esd->place.bc) {
        esd->place.script = script;
        js_dup(JS_MKPTR(JS_TAG_OBJECT, script));
    }
}

bool JS_GetThrowPlace(JSContext *ctx, JSValueConst error, QJSPlace *out)
{
    JSEmbedRT *e = &ctx->rt->embed;
    JSErrorStackData *esd = js_stack_data_of(error);
    JSThrowPlace *place = esd ? &esd->place : &e->thrown_place;
    const char *text;
    size_t len, start, end, i;
    JSScript *s;
    int line, col, n;

    if (!esd && (JS_IsUninitialized(e->thrown) || !js_same_value(ctx, e->thrown, error)))
        return false;
    if (place->bc) {
        js_code_place(ctx, place->bc, place->key, &line, &col);
        s = js_script_of(place->bc->script);
    } else if (place->script) {
        line = place->line;
        col = place->col;
        s = js_script_of(place->script);
    } else {
        return false;
    }
    js_script_info(s, &out->script);
    out->line = line;
    out->start_column = max_int(col - 1, 0);
    out->end_column = out->start_column + 1;
    out->source_line = JS_UNDEFINED;
    if ((text = js_script_text(s, &len)) != NULL) {
        for (start = 0, n = s->line_offset + 1; n < line && start < len; start++)
            n += text[start] == '\n';
        for (end = start; end < len && text[end] != '\n' && text[end] != '\r'; end++)
            ;
        if (n == line) {
            out->source_line = JS_NewStringLen(ctx, text + start, end - start);
            if (JS_IsException(out->source_line)) {
                js_drop_exception(ctx);
                out->source_line = JS_UNDEFINED;
            }
            /* a word is marked as a whole */
            i = start + js_utf16_offset(text + start, end - start, max_int(0, out->start_column - (n == s->line_offset + 1 ? s->column_offset : 0)));
            for (n = 0; i + n < end && js_is_name_byte(text[i + n]); n++)
                ;
            if (n > 1)
                out->end_column = out->start_column + (int)js_utf16_units(text + i, n);
        }
    }
    return true;
}

/* ---- the engine's way to a stack ---- */

static int js_stack_limit(JSContext *ctx)
{
    JSValueConst v = ctx->error_stack_trace_limit;
    double d;

    if (!JS_IsNumber(v) || JS_ToFloat64(ctx, &d, v) || !(d > 0))
        return 0;
    return d > JS_MAX_SITES ? JS_MAX_SITES : (int)d;
}

static void build_backtrace(JSContext *ctx, JSValueConst error_val, JSValueConst filter_func, const char *filename, int line_num, int col_num,
                            int backtrace_flags)
{
    JSRuntime *rt = ctx->rt;
    JSEmbedRT *e = &rt->embed;
    JSErrorStackData *esd;
    JSValue pending, obj;
    const bool kept = can_store_error_stack(error_val), waits = e->place_waits;

    if (kept || (backtrace_flags & JS_BACKTRACE_FLAG_FILTER_FUNC) || can_add_backtrace(error_val)) {
        pending = JS_GetException(ctx); /* an error of the allocations here must not take its place */
        esd = js_capture_sites(ctx, js_stack_limit(ctx), filter_func, (backtrace_flags & JS_BACKTRACE_FLAG_SKIP_FIRST_LEVEL) != 0, true);
        if (esd && kept && !(backtrace_flags & JS_BACKTRACE_FLAG_FILTER_FUNC)) {
            if (e->unnamed == JS_VALUE_GET_OBJ(error_val) && esd->count > 0)
                js_name_callee(ctx, e->unnamed, &esd->sites[0], e->unnamed_kind);
            if (e->unnamed == JS_VALUE_GET_OBJ(error_val) && e->unnamed_kind == 3 && esd->count > 1) {
                /* the class was not entered */
                js_site_free(rt, &esd->sites[0]);
                memmove(&esd->sites[0], &esd->sites[1], --esd->count * sizeof(esd->sites[0]));
            }
            if (filename) {
                esd->place.line = max_int(line_num, 1);
                esd->place.col = max_int(col_num, 1);
            }
            obj = JS_NewObjectClass(ctx, JS_CLASS_ERROR_STACK);
            if (JS_IsException(obj)) {
                js_free_stack_data(rt, esd);
            } else {
                JS_SetOpaqueInternal(obj, esd);
                JS_VALUE_GET_OBJ(error_val)->u.object_data = obj;
            }
        } else if (esd) {
            obj = js_make_stack(ctx, esd, error_val);
            js_free_stack_data(rt, esd);
            if (JS_IsException(obj)) {
                /* it is the exception of Error.captureStackTrace */
                if (backtrace_flags & JS_BACKTRACE_FLAG_FILTER_FUNC) {
                    JS_FreeValue(ctx, pending);
                    return;
                }
            } else {
                JS_DefinePropertyValue(ctx, error_val, JS_ATOM_stack, obj, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
            }
        }
        if (JS_HasException(ctx))
            js_drop_exception(ctx);
        rt->current_exception = pending;
        e->place_waits = waits;
#if JS_ENABLE_DEBUGGER
        if (unlikely(ctx->debug_error != NULL) && kept && !(backtrace_flags & JS_BACKTRACE_FLAG_FILTER_FUNC))
            js_debug_error(ctx, error_val, filename ? max_int(line_num, 1) : 0, filename ? max_int(col_num, 1) : 0);
#endif
    }
    e->unnamed = NULL;
    if (waits && !filename && JS_VALUE_GET_TAG(error_val) == JS_VALUE_GET_TAG(rt->current_exception) && js_same_value(ctx, error_val, rt->current_exception))
        js_note_throw(ctx);
}

/* ---- frames for the host ---- */

static int js_give_frames(JSContext *ctx, JSErrorStackData *esd, QJSFrame **out)
{
    QJSFrame *f;
    uint32_t i;

    *out = NULL;
    if (esd->count == 0)
        return 0;
    f = js_mallocz(ctx, esd->count * sizeof(*f));
    if (!f)
        return -1;
    for (i = 0; i < esd->count; i++) {
        JSSite *s = &esd->sites[i];
        JSScript *script = js_site_script(s);

        js_site_resolve(ctx, s);
        f[i].function_name = js_site_has_name(s) ? js_dup(s->name) : JS_UNDEFINED;
        f[i].script_name = script ? js_dup(script->name) : s->bc ? JS_AtomToString(ctx, s->bc->filename) : js_dup(s->wasm);
        f[i].source_url = script ? js_dup(script->source_url) : JS_UNDEFINED;
        f[i].script_id = script ? script->id : 0;
        f[i].line = max_int(s->line, 0);
        f[i].column = max_int(s->col, 0);
        f[i].is_eval = script && script->is_eval;
        f[i].is_constructor = s->constructor;
        f[i].is_user_code = script != NULL;
        f[i].is_native = s->bc == NULL && !JS_IsString(s->wasm);
        f[i].is_async = s->async;
    }
    *out = f;
    return esd->count;
}

int JS_CaptureFrames(JSContext *ctx, int max, QJSFrame **out)
{
    JSErrorStackData *esd = js_capture_sites(ctx, max, JS_UNDEFINED, false, false);
    int n;

    *out = NULL;
    if (!esd) {
        JS_ThrowOutOfMemory(ctx);
        return -1;
    }
    n = js_give_frames(ctx, esd, out);
    js_free_stack_data(ctx->rt, esd);
    return n;
}

int JS_GetErrorFrames(JSContext *ctx, JSValueConst error, QJSFrame **out)
{
    JSErrorStackData *esd = js_stack_data_of(error);

    *out = NULL;
    return esd ? js_give_frames(ctx, esd, out) : 0;
}

void JS_FreeFrames(JSContext *ctx, QJSFrame *frames, int n)
{
    int i;

    for (i = 0; i < n; i++) {
        JS_FreeValue(ctx, frames[i].function_name);
        JS_FreeValue(ctx, frames[i].script_name);
        JS_FreeValue(ctx, frames[i].source_url);
    }
    js_free(ctx, frames);
}

int JS_CaptureStackTrace(JSContext *ctx, JSValueConst obj)
{
    if (!JS_IsObject(obj)) {
        JS_ThrowTypeErrorNotAnObject(ctx);
        return -1;
    }
    build_backtrace(ctx, obj, JS_UNDEFINED, NULL, 0, 0, JS_BACKTRACE_FLAG_FILTER_FUNC);
    return JS_HasException(ctx) ? -1 : 0;
}

void JS_SetStackTraceLimit(JSContext *ctx, int limit)
{
    JS_FreeValue(ctx, ctx->error_stack_trace_limit);
    ctx->error_stack_trace_limit = js_int32(limit);
}

void JS_SetPrepareStackHook(JSRuntime *rt, QJSPrepareStackHook *hook, void *opaque)
{
    rt->embed.prepare_hook = hook;
    rt->embed.prepare_opaque = opaque;
}

/* ---- CallSite ---- */

static void js_callsite_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSSite *s = JS_GetOpaque(val, JS_CLASS_CALL_SITE);

    if (s) {
        js_site_free(rt, s);
        js_free_rt(rt, s);
    }
}

static void js_callsite_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JSSite *s = JS_GetOpaque(val, JS_CLASS_CALL_SITE);

    if (s)
        js_site_mark(rt, s, mark_func);
}

static JSValue js_callsite_get(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    JSSite *s = JS_GetOpaque2(ctx, this_val, JS_CLASS_CALL_SITE);
    JSScript *script;
    JSValue v;
    DynBuf d;
    size_t len, pos;
    const char *text;

    if (!s)
        return JS_EXCEPTION;
    script = js_site_script(s);
    switch (magic) {
    case JS_SITE_LINE:
    case JS_SITE_COLUMN:
        js_site_resolve(ctx, s);
        if (s->line <= 0)
            return JS_NULL;
        return js_int32(magic == JS_SITE_LINE ? s->line : s->col);
    case JS_SITE_ENCLOSING_LINE:
        return s->bc ? js_int32(s->bc->line_num) : JS_NULL;
    case JS_SITE_ENCLOSING_COLUMN:
        return s->bc ? js_int32(s->bc->col_num) : JS_NULL;
    case JS_SITE_FILE:
        if (script)
            return js_dup(script->name);
        if (!s->bc)
            return JS_IsString(s->wasm) ? js_dup(s->wasm) : JS_NULL;
        return JS_AtomToString(ctx, s->bc->filename);
    case JS_SITE_URL:
        if (script)
            return js_dup(js_shown_name(script));
        return s->bc ? JS_AtomToString(ctx, s->bc->filename) : JS_IsString(s->wasm) ? js_dup(s->wasm) : JS_NULL;
    case JS_SITE_FUNCTION:
        if (JS_IsString(s->wasm))
            return js_int32((int)s->number);
        return s->bc && !s->bc->is_strict_mode ? js_dup(s->func) : JS_UNDEFINED;
    case JS_SITE_NAME:
        return js_site_has_name(s) ? js_dup(s->name) : JS_NULL;
    case JS_SITE_POSITION:
        if (JS_IsString(s->wasm))
            return s->key != 0 ? js_int32((int)s->key) : JS_NULL;
        if (!s->bc || (int)s->key < 0 || !(text = js_code_text(ctx, s->bc, s->key, &len, &pos)))
            return js_int32(0);
        return js_int32((int)js_utf16_units(text, pos));
    case JS_SITE_PROMISE_INDEX:
        return s->promise_index >= 0 ? js_int32(s->promise_index) : JS_NULL;
    case JS_SITE_ORIGIN:
        if (!script || !script->is_eval)
            return JS_UNDEFINED;
        js_dbuf_init(ctx, &d);
        js_put_eval_origin(ctx, &d, script);
        return js_dbuf_string(ctx, &d);
    case JS_SITE_TYPE:
        if (s->constructor)
            return JS_NULL;
        v = js_site_type_name(ctx, s);
        return JS_IsUndefined(v) ? JS_NULL : v;
    case JS_SITE_METHOD:
        if (s->constructor)
            return JS_NULL;
        if (!s->bc && !JS_IsString(s->wasm) && js_site_has_name(s))
            return js_dup(s->name);
        return js_site_method_name(ctx, s);
    case JS_SITE_THIS:
        if (!s->bc || s->bc->is_strict_mode || JS_VALUE_GET_TAG(s->receiver) == JS_TAG_UNINITIALIZED)
            return JS_UNDEFINED;
        return JS_IsUndefined(s->receiver) || JS_IsNull(s->receiver) ? js_dup(ctx->global_obj) : js_dup(s->receiver);
    case JS_SITE_HASH:
        return js_empty_string(ctx->rt);
    case JS_SITE_IS_ASYNC:
        return js_bool(s->async);
    case JS_SITE_IS_CONSTRUCTOR:
        return js_bool(s->constructor);
    case JS_SITE_IS_EVAL:
        return js_bool(script && script->is_eval);
    case JS_SITE_IS_NATIVE:
        return JS_FALSE; /* builtins are not that for V8 either */
    case JS_SITE_IS_PROMISE_ALL:
        return js_bool(s->promise_index >= 0);
    case JS_SITE_IS_TOPLEVEL:
        return js_bool(js_site_is_toplevel(ctx, s));
    default:
        js_dbuf_init(ctx, &d);
        js_put_site(ctx, &d, s);
        v = js_dbuf_string(ctx, &d);
        return v;
    }
}

/* ---- V8's words ---- */

typedef struct JSTextPair {
    const char *ours, *theirs; /* `theirs` takes the same arguments, or the first ones. NULL: it is about the token that is there. */
} JSTextPair;

static const JSTextPair js_v8_texts[] = {
    { "cannot read property '%s' of null", "Cannot read properties of null (reading '%s')" },
    { "cannot read property '%s' of undefined", "Cannot read properties of undefined (reading '%s')" },
    { "cannot set property '%s' of null", "Cannot set properties of null (setting '%s')" },
    { "cannot set property '%s' of undefined", "Cannot set properties of undefined (setting '%s')" },
    { "'%s' is read-only", "Cannot assign to read only property '%s' of object" },
    { "private class field '%s' does not exist", "Cannot read private member %s from an object whose class did not declare it" },
    { "private class field '%s' already exists", "Cannot initialize %s twice on the same object" },
    { "invalid 'instanceof' right operand", "Right-hand side of 'instanceof' is not callable" },
    { "cannot convert symbol to string", "Cannot convert a Symbol value to a string" },
    { "cannot convert symbol to number", "Cannot convert a Symbol value to a number" },
    { "cannot block in this thread", "Atomics.wait cannot be called in this context" },
    { "circular reference", "Converting circular structure to JSON" },
    { "empty array", "Reduce of empty array with no initial value" },
    { "invalid repeat count", "Invalid count value" },
    { "invalid array length", "Invalid array length" },
    { "cannot convert to BigInt: not an integer", "The number cannot be converted to a BigInt because it is not an integer" },
    { "Unexpected string template", "Unexpected template string" },
    { "expecting '%c'", NULL },
    { "unexpected token in expression: '%.*s'", NULL },
    { "variable name expected", NULL },
    { "expecting field name", NULL },
    { "identifier expected", NULL },
    { "string expected", NULL },
    { "identifier or string expected", NULL },
    { "identifier or string expected expected", NULL },
    { "from clause expected", NULL },
    { "expecting 'as'", NULL },
    { "invalid property name", NULL },
    { "invalid method name", NULL },
    { "invalid field name", NULL },
    { "class statement requires a name", NULL },
    { "expected '}' after template expression", NULL },
    { "invalid export syntax", NULL },
    { "cannot mix ?? with && or ||", NULL },
    { "expecting target", NULL },
    { "missing formal parameter", NULL },
    { "expected 'of' or 'in' in for control expression", NULL },
    { "invalid switch statement", NULL },
    { "unsupported keyword: %s", NULL },
    { "'%s' is a reserved identifier", NULL },
    { "yield is a reserved identifier", "Unexpected strict mode reserved word" },
    { "unexpected end of string", "Invalid or unexpected token" },
    { "invalid number literal", "Invalid or unexpected token" },
    { "unexpected character", "Invalid or unexpected token" },
    { "unexpected end of comment", "Invalid or unexpected token" },
    { "invalid UTF-8 sequence", "Invalid or unexpected token" },
    { "invalid first character of private name", "Invalid or unexpected token" },
    { "unexpected end of regexp", "Invalid regular expression: missing /" },
    { "unexpected line terminator in regexp", "Invalid regular expression: missing /" },
    { "invalid assignment left-hand side", "Invalid left-hand side in assignment" },
    { "invalid lvalue in strict mode", "Unexpected eval or arguments in strict mode" },
    { "invalid variable name in strict mode", "Unexpected eval or arguments in strict mode" },
    { "invalid function name in strict code", "Unexpected eval or arguments in strict mode" },
    { "invalid argument name in strict code", "Unexpected eval or arguments in strict mode" },
    { "invalid for in/of left hand-side", "Invalid left-hand side in for-loop" },
    { "invalid increment/decrement operand", "Invalid left-hand side expression in postfix operation" },
    { "invalid destructuring target", "Invalid destructuring assignment target" },
    { "invalid lexical variable name 'let'", "let is disallowed as a lexically bound name" },
    { "'let' is not a valid lexical identifier", "let is disallowed as a lexically bound name" },
    { "assignment rest property must be last", "Rest element must be last element" },
    { "rest element must be the last one", "Rest element must be last element" },
    { "new.target only allowed within functions", "new.target expression is not allowed here" },
    { "super() is only valid in a derived class constructor", "'super' keyword unexpected here" },
    { "'super' is only valid in a method", "'super' keyword unexpected here" },
    { "invalid use of 'super'", "'super' keyword unexpected here" },
    { "import.meta only valid in module code", "Cannot use 'import.meta' outside a module" },
    { "an optional chain cannot be the operand of new", "Invalid optional chain from new expression" },
    { "template literal cannot appear in an optional chain", "Invalid tagged template on optional chain" },
    { "cannot delete a private class field", "Private fields can not be deleted" },
    { "cannot delete a direct reference in strict mode", "Delete of an unqualified identifier in strict mode." },
    { "unexpected 'await' keyword", "await is only valid in async functions and the top level bodies of modules" },
    { "await in default expression", "Illegal await-expression in formal parameters of async function" },
    { "yield in default expression", "Yield expression not allowed in formal parameter" },
    { "unparenthesized unary expression can't appear on the left-hand side of '**'",
      "Unary operator used immediately before exponentiation expression. Parenthesis must be used to disambiguate operator precedence" },
    { "continue must be inside loop", "Illegal continue statement: no surrounding iteration statement" },
    { "break must be inside loop or switch", "Illegal break statement" },
    { "missing initializer for variable", "Missing initializer in const declaration" },
    { "return not in a function", "Illegal return statement" },
    { "return in a static initializer block", "Illegal return statement" },
    { "line terminator not allowed after throw", "Illegal newline after throw" },
    { "lexical declarations can't appear in single-statement context", "Lexical declaration cannot appear in a single-statement context" },
    { "duplicate default", "More than one default clause in switch statement" },
    { "expecting catch or finally", "Missing catch or finally after try" },
    { "invalid keyword: with", "Strict mode code may not include a with statement" },
    { "function name expected", "Function statements require a function name" },
    { "\"use strict\" not allowed in function with default or destructuring parameter",
      "Illegal 'use strict' directive in function with non-simple parameter list" },
    { "a setter cannot have a rest parameter", "Setter function argument must not be a rest parameter" },
    { "duplicate __proto__ property name", "Duplicate __proto__ fields are not allowed in object literals" },
    { "property constructor appears more than once", "A class may only have one constructor" },
    { "Octal literals are not allowed in strict mode", "Octal literals are not allowed in strict mode." },
    { "duplicate exported name '%s'", "Duplicate export of '%s'" },
};

/* The text that V8 has in the place of this one; *unexpected: the parser names the token. */
static const char *js_v8_text(const char *fmt, bool *unexpected)
{
    size_t i;

    for (i = 0; i < countof(js_v8_texts); i++) {
        if (!strcmp(js_v8_texts[i].ours, fmt)) {
            if (js_v8_texts[i].theirs)
                return js_v8_texts[i].theirs;
            if (unexpected)
                *unexpected = true;
            return fmt;
        }
    }
    return fmt;
}

/* The errors whose texts begin with a name that is only known when the frame is: js_name_callee. 0: not one of them */
static int js_unnamed_kind(const char *fmt)
{
    return !strcmp(fmt, "not a function") ? 1 : !strcmp(fmt, "not a constructor") || !strcmp(fmt, "%s is not a constructor") ? 2 :
        !strcmp(fmt, "class constructors must be invoked with 'new'") ? 3 :
        !strcmp(fmt, "%s is not iterable (cannot read property Symbol(Symbol.iterator))") || !strcmp(fmt, "value is not iterable") ? 4 : 0;
}

/* A value in a message */
static const char *js_brief_value(JSContext *ctx, JSValueConst v, char *buf, size_t size)
{
    const char *str;

    if (JS_IsObject(v)) {
        str = NULL;
        if (JS_IsFunction(ctx, v)) {
            snprintf(buf, size, "function");
        } else {
            JSValue name = JS_GetConstructorName(ctx, v);

            str = JS_IsString(name) ? JS_ToCString(ctx, name) : NULL;
            snprintf(buf, size, "#<%s>", str && *str ? str : "Object");
            JS_FreeValue(ctx, name);
        }
    } else if (JS_IsSymbol(v)) {
        snprintf(buf, size, "Symbol()");
        return buf;
    } else {
        str = JS_ToCString(ctx, v);
        snprintf(buf, size, JS_IsString(v) ? "\"%s\"" : "%s", str ? str : "");
    }
    JS_FreeCString(ctx, str);
    if (JS_HasException(ctx))
        js_drop_exception(ctx);
    return buf;
}

/* The same after the word for its type, as V8 shows what a builtin could not call or iterate */
static const char *js_typed_value(JSContext *ctx, JSValueConst v, char *buf, size_t size)
{
    char one[48];
    const char *type = JS_IsString(v) ? "string" : JS_IsNumber(v) ? "number" : JS_IsBool(v) ? "boolean" : JS_IsUndefined(v) ? "undefined" :
        JS_IsSymbol(v) ? "symbol" : JS_IsBigInt(v) ? "bigint" : JS_IsFunction(ctx, v) ? "function" : "object";

    if (JS_IsString(v) || JS_IsNumber(v) || JS_IsBool(v) || JS_IsNull(v))
        snprintf(buf, size, "%s %s", type, js_brief_value(ctx, v, one, sizeof(one)));
    else
        snprintf(buf, size, "%s", type);
    return buf;
}

/* A method that takes one kind of object was called on another value. */
static JSValue js_wrong_receiver(JSContext *ctx, const char *method, JSValueConst v)
{
    char buf[128];
    const char *str = JS_IsString(v) ? JS_ToCString(ctx, v) : NULL;

    while (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(v)->class_id == JS_CLASS_PROXY && JS_VALUE_GET_OBJ(v)->u.proxy_data != NULL)
        v = JS_VALUE_GET_OBJ(v)->u.proxy_data->target;
    JS_ThrowTypeError(ctx, "Method %s called on incompatible receiver %s", method, str ? str : js_brief_value(ctx, v, buf, sizeof(buf)));
    JS_FreeCString(ctx, str);
    return JS_EXCEPTION;
}

/* As JS_ThrowError, with a text of any length */
static void js_throw_text(JSContext *ctx, JSErrorEnum error_num, const char *text)
{
    const JSStackFrame *sf = ctx->rt->current_stack_frame;
    JSValue obj = JS_MakeError2(ctx, error_num, !sf || JS_GetFunctionBytecode(sf->cur_func) == NULL, text);

    if (!JS_IsException(obj))
        JS_Throw(ctx, obj);
}

/* The pattern is not valid: the text shows it, however long it is. */
static JSValue js_regexp_error(JSContext *ctx, JSValueConst pattern, int re_flags, const char *reason)
{
    static const struct { char name; int flag; } flags[] = { { 'd', LRE_FLAG_INDICES }, { 'g', LRE_FLAG_GLOBAL }, { 'i', LRE_FLAG_IGNORECASE },
        { 'm', LRE_FLAG_MULTILINE }, { 's', LRE_FLAG_DOTALL }, { 'u', LRE_FLAG_UNICODE }, { 'v', LRE_FLAG_UNICODE_SETS }, { 'y', LRE_FLAG_STICKY } };
    const char *str = JS_ToCString(ctx, pattern);
    DynBuf d;
    size_t i;

    if (!str)
        return JS_EXCEPTION;
    js_dbuf_init(ctx, &d);
    dbuf_printf(&d, "Invalid regular expression: /");
    dbuf_putstr(&d, str);
    dbuf_putc(&d, '/');
    for (i = 0; i < countof(flags); i++)
        if (re_flags & flags[i].flag)
            dbuf_putc(&d, flags[i].name);
    dbuf_putstr(&d, ": ");
    dbuf_putstr(&d, reason);
    dbuf_putc(&d, '\0');
    JS_FreeCString(ctx, str);
    if (dbuf_error(&d))
        JS_ThrowOutOfMemory(ctx);
    else
        js_throw_text(ctx, JS_SYNTAX_ERROR, (const char *)d.buf);
    dbuf_free(&d);
    return JS_EXCEPTION;
}
