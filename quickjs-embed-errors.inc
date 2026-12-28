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
    int promise_index;      /* of Promise.all and the like, else -1 */
    const char *promise_method;
    bool constructor, async;
} JSSite;
#define LINE_UNRESOLVED (-2)

/* What an error keeps: it stays when the text of `stack` is made. */
typedef struct JSErrorStackData {
    JSValue text;  /* the value of `stack`, or uninitialized */
    JSThrowPlace place;
    uint32_t count;
    bool in_builtin; /* made in a builtin that has no frame here */
    bool is_trap;    /* WebAssembly's code cannot catch it: js_wasm_set_trap */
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

/* A trap's mark is `true` where the stack goes, until there is one. */
static bool js_error_is_trap(JSValueConst error)
{
    JSErrorStackData *esd = js_stack_data_of(error);

    return esd ? esd->is_trap : JS_IsObject(error) && JS_VALUE_GET_OBJ(error)->class_id == JS_CLASS_ERROR &&
                                JS_IsBool(JS_VALUE_GET_OBJ(error)->u.object_data);
}

static void js_error_set_trap(JSValueConst error)
{
    JSErrorStackData *esd = js_stack_data_of(error);

    if (esd)
        esd->is_trap = true;
    else
        JS_VALUE_GET_OBJ(error)->u.object_data = JS_TRUE;
}

static void js_drop_exception(JSContext *ctx)
{
    JS_FreeValue(ctx, JS_GetException(ctx));
}

/* A private symbol of the engine's own, made when it is first needed */
static bool js_own_key(JSContext *ctx, JSAtom *key)
{
    JSValue sym;

    if (*key == JS_ATOM_NULL) {
        sym = JS_NewSymbolFromAtom(ctx, JS_ATOM_name, JS_ATOM_TYPE_PRIVATE);
        if (JS_IsException(sym)) {
            js_drop_exception(ctx);
            return false;
        }
        *key = js_symbol_to_atom(ctx, sym);
    }
    return *key != JS_ATOM_NULL;
}

/* As js_stack_data_of, also for an object that Error.captureStackTrace() was given */
static JSErrorStackData *js_sites_of(JSContext *ctx, JSValueConst v)
{
    JSErrorStackData *esd = js_stack_data_of(v);
    JSProperty *pr;

    if (!esd && JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && ctx->rt->embed.kept_sites != JS_ATOM_NULL &&
        find_own_property(&pr, JS_VALUE_GET_OBJ(v), ctx->rt->embed.kept_sites))
        esd = JS_GetOpaque(pr->u.value, JS_CLASS_ERROR_STACK);
    return esd;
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

static void js_drop_thrown_sites(JSRuntime *rt)
{
    JSErrorStackData *esd = rt->embed.thrown_sites;

    rt->embed.thrown_sites = NULL;
    if (esd)
        js_free_stack_data(rt, esd);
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

/* The promise that `func` settles, if it is one of a promise's own two functions */
static JSObject *js_settled_by(JSValueConst func)
{
    JSObject *p = JS_IsObject(func) ? JS_VALUE_GET_OBJ(func) : NULL;

    if (!p || (p->class_id != JS_CLASS_PROMISE_RESOLVE_FUNCTION && p->class_id != JS_CLASS_PROMISE_REJECT_FUNCTION))
        return NULL;
    return js_promise_of(p->u.promise_function_data->promise);
}

/* The promise of the call that an async generator works on */
static JSObject *js_generator_promise(const JSAsyncGeneratorData *g)
{
    return list_empty(&g->queue) ? NULL : js_promise_of(list_entry(g->queue.next, JSAsyncGeneratorRequest, link)->promise);
}

/* What waits for a promise */
typedef struct JSWaiter {
    const JSAsyncFunctionState *state; /* a function that awaits it */
    int index;                         /* it is that element of Promise.all and the like, else -1 */
    const char *method;
} JSWaiter;

/* The promise that is settled with the outcome of `promise`, if only one is; NULL if there is none. */
static JSObject *js_awaiting(JSObject *promise, JSWaiter *w)
{
    static const char *const methods[] = { "all", "allSettled", "any" };
    JSJobEntry *e;
    JSObject *p;
    int i;

    w->state = NULL;
    w->index = -1;
    if (promise->u.promise.state != JS_PROMISE_PENDING || !(e = promise->u.promise.u.reactions) || e->next != e)
        return NULL;
    if (e->kind == JS_JOB_AWAIT) {
        w->state = &js_job_waiter(e)->func_state;
        return js_promise_of(js_job_waiter(e)->resolving_funcs[0]);
    }
    if (e->kind != JS_JOB_REACTION)
        return NULL;
    /* the function for a fulfilment, and that for a rejection, where JR_VALUE is until then */
    for (i = 0; i < 2; i++) {
        JSValueConst f = e->argv[i ? JR_VALUE : JR_HANDLER];
        JSCFunctionDataRecord *r;

        if (!JS_IsObject(f) || (p = JS_VALUE_GET_OBJ(f))->class_id != JS_CLASS_C_FUNCTION_DATA)
            continue;
        r = p->u.c_function_data_record;
        if (r->func == js_promise_all_resolve_element) {
            /* the function is for one element, or for all, and then the reaction has the place */
            const JSValue at = JS_VALUE_GET_TAG(e->argv[JR_RESOLVE]) == JS_TAG_INT ? e->argv[JR_RESOLVE] : r->data[1];

            if (JS_VALUE_GET_TAG(at) != JS_TAG_INT)
                return NULL;
            w->index = JS_VALUE_GET_INT(at);
            w->method = methods[r->magic & 3];
            return js_settled_by(r->data[3]);
        }
        if (r->func == js_async_generator_resolve_function && (r->magic & 2) == 0) {
            const JSAsyncGeneratorData *g = JS_GetOpaque(r->data[0], JS_CLASS_ASYNC_GENERATOR);

            if (!g)
                return NULL;
            w->state = &g->func_state;
            return js_generator_promise(g);
        }
    }
    p = js_settled_by(e->argv[JR_HANDLER]);
    return p ? p : js_promise_of(e->argv[JR_RESOLVE]);
}

static bool js_resumes_generator(JSValueConst func)
{
    return JS_IsObject(func) && JS_VALUE_GET_OBJ(func)->class_id == JS_CLASS_C_FUNCTION_DATA &&
           JS_VALUE_GET_OBJ(func)->u.c_function_data_record->func == js_async_generator_resolve_function;
}

/* The functions that V8 leaves out: those of the host, and the builtins that become the call they make */
static bool js_has_no_site(JSValueConst func)
{
    JSObject *p;
    JSCFunction *f;

    if (!JS_IsObject(func))
        return false;
    p = JS_VALUE_GET_OBJ(func);
    if (p->class_id == JS_CLASS_HOST_FUNCTION || js_resumes_generator(func))
        return true;
    if (p->class_id != JS_CLASS_C_FUNCTION)
        return false;
    f = p->u.cfunc.c_function.generic;
    return f == js_array_constructor || f == (JSCFunction *)js_function_apply || f == js_reflect_apply || f == js_reflect_construct;
}

static bool js_is_word(JSContext *ctx, JSValueConst v, const char *word)
{
    const char *str = JS_IsString(v) ? JS_ToCString(ctx, v) : NULL;
    const bool same = str && !strcmp(str, word);

    JS_FreeCString(ctx, str);
    return same;
}

/* Whether the frame runs `func`. One that was found from a return address knows its code only. */
static bool js_frame_runs(JSContext *ctx, const JSRegBtFrame *f, JSValueConst func)
{
    JSObject *p = JS_VALUE_GET_OBJ(func);

    if (JS_IsObject(f->func))
        return JS_VALUE_GET_OBJ(f->func) == p;
    return f->bc && js_class_has_bytecode(p->class_id) && p->u.func.function_bytecode == f->bc;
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
    nb = limit == 0 ? 0 : regvm_fill_backtrace_frames(rt, bt, countof(bt), true);
    if (filtered) {
        while (start < nb && !js_frame_runs(ctx, &bt[start], filter))
            start++;
        /* the constructor of an error: from the call of the class on. A class without a frame leaves that of the builtin out. */
        if (skip && start == nb)
            start = 0;
        start = min_int(start + 1, nb);
    } else if (skip && nb > 0) {
        start = 1;
    }
    esd = js_mallocz_rt(rt, sizeof(*esd) + (min_int(limit, nb - start) + (async ? min_int(limit, 64) : 0)) * sizeof(JSSite));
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
        if (js_has_no_site(bt[i].func)) {
            esd->in_builtin |= count == 0;
            continue;
        }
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
            if (b->script && js_script_of(b->script)->is_eval &&
                (!JS_IsString(s->name) || js_string_length(s->name) == 0 || js_is_word(ctx, s->name, "anonymous"))) {
                /* new Function(), and what has no name in the code of an eval */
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
    /* the frames of the job that runs end where the jobs were started */
    if (async && rt->embed.jobs_frame) {
        for (i = 0; i < nb && bt[i].sf != rt->embed.jobs_frame; i++)
            ;
        nb = i;
    }
    /* the function that goes on with an async generator is the engine's */
    if (async && nb > 1 && nb < (int)countof(bt) && js_resumes_generator(bt[nb - 1].func))
        nb--;
    /* only the frame of an async function names its object; that of a builtin leaves the field as it was */
    b = async && nb > 0 && nb < (int)countof(bt) && bt[nb - 1].sf ? js_frame_code(&bt[nb - 1], &pc) : NULL;
#if QJS_REGVM_RECORD
    if (b)
        regvm_sf_materialize(rt, bt[nb - 1].sf);        /* a frame in the arena has the field only when asked for it */
#endif
    /* a handler given to then(): what waits for the promise that then() made */
    if (async && rt->embed.reaction && !(b && (b->func_kind == JS_FUNC_ASYNC || b->func_kind == JS_FUNC_ASYNC_GENERATOR)))
        promise = js_promise_of(rt->embed.reaction->argv[JR_RESOLVE]);
    if (b && b->func_kind == JS_FUNC_ASYNC && bt[nb - 1].sf->cur_gc_obj &&
        JS_GC_TYPE(bt[nb - 1].sf->cur_gc_obj) == JS_GC_OBJ_TYPE_ASYNC_FUNCTION)
        promise = js_promise_of(((JSAsyncFunctionData *)bt[nb - 1].sf->cur_gc_obj)->resolving_funcs[0]);
    if (b && b->func_kind == JS_FUNC_ASYNC_GENERATOR && bt[nb - 1].sf->cur_gc_obj && JS_GC_TYPE(bt[nb - 1].sf->cur_gc_obj) == JS_GC_OBJ_TYPE_JS_OBJECT) {
        const JSObject *g = container_of(bt[nb - 1].sf->cur_gc_obj, JSObject, header);

        promise = g->class_id == JS_CLASS_ASYNC_GENERATOR && g->u.async_generator_data ? js_generator_promise(g->u.async_generator_data) : NULL;
    }
    for (i = 0; promise != NULL && count < limit && i < 64; i++) {
        JSWaiter w;
        JSSite *s;

        promise = js_awaiting(promise, &w);
        if (!w.state && w.index < 0)
            continue;
        s = &esd->sites[count++];
        s->wasm = JS_UNDEFINED;
        s->func = JS_UNDEFINED;
        s->receiver = JS_UNINITIALIZED;
        s->name = JS_NULL;
        s->async = true;
        s->promise_index = w.index;
        s->promise_method = w.method;
        if (w.state) {
            const JSStackFrame *sf = &w.state->frame;

            b = js_code_of(sf->cur_func);
            pc = b && sf->cur_pc && sf->cur_pc >= b->regvm_code && sf->cur_pc < b->regvm_code + b->regvm_len ? (int)(sf->cur_pc - b->regvm_code) : -1;
            s->func = js_dup(sf->cur_func);
            s->receiver = js_dup(w.state->this_val);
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

/* A function without a name gets the one that V8 infers. */
static void js_site_infer(JSContext *ctx, JSSite *s)
{
    JSAtom name;

    if (js_site_has_name(s) || !s->bc || (name = js_inferred_name(ctx, s->bc)) == JS_ATOM_NULL)
        return;
    JS_FreeValue(ctx, s->name);
    s->name = JS_AtomToString(ctx, name);
    if (JS_IsException(s->name)) {
        js_drop_exception(ctx);
        s->name = JS_NULL;
    }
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
        } else if (JS_IsString(name) && js_string_length(name) == 0) {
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
static bool js_is_identifier(const char *str, size_t len)
{
    size_t i;

    for (i = 0; i < len; i++) {
        const uint8_t c = str[i];

        if (!(c >= 0x80 || c == '_' || c == '$' || (c >= '0' && c <= '9' && i > 0) || ((c | 32) >= 'a' && (c | 32) <= 'z')))
            return false;
    }
    return len != 0;
}

static void js_put_method(JSContext *ctx, DynBuf *d, const JSSite *s)
{
    JSValue type = js_site_type_name(ctx, s), method = js_site_method_name(ctx, s);
    const char *t = JS_IsString(type) ? JS_ToCString(ctx, type) : NULL, *m = JS_IsString(method) ? JS_ToCString(ctx, method) : NULL,
        *n = js_site_has_name(s) ? JS_ToCString(ctx, s->name) : NULL;
    size_t tl = t ? strlen(t) : 0, ml = m ? strlen(m) : 0, nl = n ? strlen(n) : 0;

    if (nl != 0) {
        const bool access = !strncmp(n, "get ", 4) || !strncmp(n, "set ", 4);
        size_t i;

        if (tl != 0 && strcmp(n, t) && js_is_identifier(n, nl))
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
    js_site_infer(ctx, s);
    if (s->async)
        dbuf_putstr(d, "async ");
    else if (s->constructor)
        dbuf_putstr(d, "new ");
    if (s->promise_index >= 0)
        dbuf_printf(d, "Promise.%s (", s->promise_method);
    else if (!s->constructor && !js_site_is_toplevel(ctx, s))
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

/* What V8's setter does: any value, also of a frozen error. */
static int js_embed_set_error_stack(JSContext *ctx, JSValueConst error, JSValueConst value)
{
    JSErrorStackData *esd = js_stack_data_of(error);
    JSObject *p = JS_VALUE_GET_OBJ(error);
    JSValue old;

    if (!esd) {
        /* a slot that holds something else is not an error's stack */
        const bool is_trap = js_error_is_trap(error);

        if (!JS_IsUndefined(p->u.object_data) && !is_trap)
            return 0;
        esd = js_mallocz(ctx, sizeof(*esd));
        if (!esd)
            return -1;
        esd->text = JS_UNINITIALIZED;
        old = JS_NewObjectClass(ctx, JS_CLASS_ERROR_STACK);
        if (JS_IsException(old)) {
            js_free_stack_data(ctx->rt, esd);
            return -1;
        }
        esd->is_trap = is_trap;
        JS_SetOpaqueInternal(old, esd);
        p->u.object_data = old;
    }
    old = esd->text;
    esd->text = js_dup(value);
    JS_FreeValue(ctx, old);
    return 0;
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

/* The start of a.b[c].d, of which `pos` is a part. -1: it is not one of the simple kinds */
static int64_t js_chain_start(const char *t, size_t pos)
{
    size_t i = pos, j, low = pos > 2000 ? pos - 2000 : 0;

    for (;;) {
        for (j = i; j > low && js_is_blank(t[j - 1]); j--)
            ;
        if (i == pos && (t[pos] == '(' || t[pos] == '`') && j > low && (js_is_name_byte(t[j - 1]) || t[j - 1] == ')' || t[j - 1] == ']' || t[j - 1] == '`')) {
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
        while (j > low && (t[j - 1] == ')' || t[j - 1] == ']' || t[j - 1] == '`')) {
            int depth = 0;

            if (t[j - 1] == '`') { /* the template of a tag, if nothing is put into it */
                for (j--; j > low && t[j - 1] != '`' && t[j - 1] != '}' && t[j - 1] != '\\'; j--)
                    ;
                if (j == low || t[--j] != '`')
                    return -1;
                continue;
            }
            do {
                j--;
                if (t[j] == '"' || t[j] == '\'') {
                    uint8_t quote = t[j];

                    while (j > low && t[--j] != quote)
                        ;
                    if (j == low || t[j - 1] == '\\')
                        return -1;
                    continue;
                }
                if (t[j] == '`')
                    return -1;
                depth += (t[j] == ')' || t[j] == ']') - (t[j] == '(' || t[j] == '[');
            } while (depth > 0 && j > low);
            if (depth)
                return -1;
        }
        while (j > low && js_is_name_byte(t[j - 1]))
            j--;
        if (j == i)
            return -1;
        i = j;
    }
    return i;
}

/* "text"(): the value of the literal between double quotes. `pos` is the bracket or the start. */
static bool js_put_called_string(DynBuf *d, const char *t, size_t end, size_t pos)
{
    static const char codes[] = "n\nt\tr\rb\bf\fv\v";
    size_t i = pos, j = pos;
    const char *c;

    if (t[pos] == '(') {
        while (j > 0 && js_is_blank(t[j - 1]))
            j--;
        if (j < 2 || (t[j - 1] != '"' && t[j - 1] != '\''))
            return false;
        for (i = j - 2; i > 0 && (t[i] != t[j - 1] || t[i - 1] == '\\'); i--)
            ;
        if (t[i] != t[j - 1])
            return false;
    } else if (t[pos] != '"' && t[pos] != '\'') {
        return false;
    } else {
        for (j = i + 1; j < end && t[j] != t[i]; j++)
            j += t[j] == '\\';
        for (j++; j < end && js_is_blank(t[j]); j++)
            ;
        if (j >= end || t[j] != '(')
            return false;
    }
    dbuf_putc(d, '"');
    for (j = i + 1; j < end && t[j] != t[i]; j++) {
        if (t[j] == '\\' && ++j < end && (c = strchr(codes, t[j])) != NULL && t[j] >= 'a')
            dbuf_putc(d, c[1]);
        else
            dbuf_putc(d, t[j]);
    }
    dbuf_putc(d, '"');
    return true;
}

/* Prints the expression whose value was called at `pos`: V8 names it in this way. False: it is not one of the simple kinds. */
static bool js_put_callee(DynBuf *d, const char *t, size_t len, size_t pos)
{
    size_t i, j, end = min_int64(len, pos + 2000);
    int64_t start;
    bool any = false;

    if (pos >= len)
        return false;
    if (js_put_called_string(d, t, end, pos))
        return true;
    start = js_chain_start(t, pos);
    if (start < 0)
        return false;
    i = start;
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
                dbuf_putstr(d, j - i == 8 && !memcmp(t + i, "(void 0)", 8) ? "(void 0)" : "(intermediate value)");
            any = true;
            i = j;
        } else if (c == '(' && i < pos) {
            dbuf_putstr(d, "(...)");
            i = js_skip_brackets(t, i, end);
        } else if (c == '`' && i < pos && any) {
            dbuf_putstr(d, "(...)");
            for (i++; i < pos && t[i] != '`'; i++)
                ;
            i++;
        } else {
            break;
        }
    }
    return any && d->size > 0 && d->buf[d->size - 1] != '.';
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

/* ---- what a pattern, a loop or a spread took apart ---- */

static size_t js_blanks_before(const char *t, size_t i)
{
    for (;;) {
        while (i > 0 && js_is_blank(t[i - 1]))
            i--;
        if (i < 4 || t[i - 1] != '/' || t[i - 2] != '*')
            return i;
        for (i -= 2; i > 1 && !(t[i - 1] == '*' && t[i - 2] == '/'); i--)
            ;
        if (i < 2)
            return 0;
        i -= 2;
    }
}

static size_t js_blanks_after(const char *t, size_t i, size_t end)
{
    for (;;) {
        while (i < end && js_is_blank(t[i]))
            i++;
        if (end - i < 4 || i >= end || t[i] != '/' || t[i + 1] != '*')
            return i;
        for (i += 2; i + 1 < end && !(t[i] == '*' && t[i + 1] == '/'); i++)
            ;
        i = min_int64(i + 2, end);
    }
}

/* The word `w` ends at `i`. */
static bool js_word_before(const char *t, size_t i, const char *w)
{
    const size_t n = strlen(w);

    return i >= n && !memcmp(t + i - n, w, n) && (i == n || !js_is_name_byte(t[i - n - 1]));
}

static bool js_declared_before(const char *t, size_t i)
{
    return js_word_before(t, i, "let") || js_word_before(t, i, "const") || js_word_before(t, i, "var");
}

/* The bracket that is open at `i`; -1: none is found */
static int64_t js_open_bracket(const char *t, size_t i)
{
    const size_t low = i > 2000 ? i - 2000 : 0;
    int depth = 0;

    while (i > low) {
        const char c = t[--i];

        if (c == '"' || c == '\'' || c == '`') {
            while (i > low && t[--i] != c)
                ;
        } else if (c == ')' || c == ']' || c == '}') {
            depth++;
        } else if ((c == '(' || c == '[' || c == '{') && depth-- == 0) {
            return i;
        }
    }
    return -1;
}

static bool js_ends_expression(const char *t, size_t i, size_t end)
{
    return i >= end || t[i] == ',' || t[i] == ';' || t[i] == ')' || t[i] == ']' || t[i] == '}' || t[i] == '\n';
}

enum { JS_SHOWN_NOT, JS_SHOWN_NAME, JS_SHOWN_MEMBER, JS_SHOWN_CALL, JS_SHOWN_OTHER };

/* Prints a.b[c](...) from `i` on; *pend is behind it. In front of the last call, if `callee` is set. */
static int js_put_chain(DynBuf *d, const char *t, size_t i, size_t end, bool callee, size_t *pend)
{
    size_t j, before_call = 0;
    int kind = JS_SHOWN_NAME;

    for (j = i; j < end && js_is_name_byte(t[j]); j++)
        ;
    if (j == i || js_is_statement_word(t + i, j - i) || (j - i == 3 && !memcmp(t + i, "new", 3)))
        return JS_SHOWN_NOT;
    dbuf_put(d, (const uint8_t *)t + i, j - i);
    for (i = j;;) {
        const size_t k = js_blanks_after(t, i, end);

        if (k >= end || (t[k] != '.' && t[k] != '[' && t[k] != '('))
            break;
        if (t[k] == '.') {
            i = js_blanks_after(t, k + 1, end);
            for (j = i; j < end && (js_is_name_byte(t[j]) || t[j] == '#'); j++)
                ;
            if (j == i)
                return JS_SHOWN_NOT;
            dbuf_putc(d, '.');
            dbuf_put(d, (const uint8_t *)t + i, j - i);
            kind = JS_SHOWN_MEMBER;
        } else {
            j = js_skip_brackets(t, k, end);
            if (t[k] == '(') {
                before_call = d->size;
                dbuf_putstr(d, "(...)");
                kind = JS_SHOWN_CALL;
            } else if ((t[k + 1] == '"' || t[k + 1] == '\'') && j - k > 4) {
                dbuf_putc(d, '.');
                dbuf_put(d, (const uint8_t *)t + k + 2, j - k - 4);
                kind = JS_SHOWN_MEMBER;
            } else {
                for (i = k + 1; i < j - 1 && (js_is_name_byte(t[i]) || t[i] == '.'); i++)
                    ;
                if (i == j - 1)
                    dbuf_put(d, (const uint8_t *)t + k, j - k);
                else
                    dbuf_putstr(d, "[(intermediate value)]");
                kind = JS_SHOWN_MEMBER;
            }
        }
        i = j;
    }
    if (callee && kind == JS_SHOWN_CALL && !dbuf_error(d))
        d->size = before_call;
    *pend = i;
    return kind;
}

/* Prints the expression that begins at `i`, as V8 does. */
static int js_put_expression(DynBuf *d, const char *t, size_t i, size_t end, bool callee);

/* [a, 1]: its bracket is at `i`, and `end` is behind the other one */
static void js_put_array(DynBuf *d, const char *t, size_t i, size_t end)
{
    size_t from, k;
    bool first = true;

    dbuf_putc(d, '[');
    for (i = js_blanks_after(t, i + 1, end); i < end - 1; i = js_blanks_after(t, k + 1, end)) {
        for (from = k = i; k < end - 1 && t[k] != ','; k++) {
            if (t[k] == '(' || t[k] == '[' || t[k] == '{')
                k = js_skip_brackets(t, k, end - 1) - 1;
            else if (t[k] == '"' || t[k] == '\'' || t[k] == '`') {
                const char quote = t[k];

                for (k++; k < end - 1 && t[k] != quote; k++)
                    k += t[k] == '\\';
            }
        }
        if (!first)
            dbuf_putc(d, ',');
        first = false;
        js_put_expression(d, t, from, js_blanks_before(t, min_int64(k, end - 1)), false);
    }
    dbuf_putc(d, ']');
}

static int js_put_expression(DynBuf *d, const char *t, size_t i, size_t end, bool callee)
{
    static const char *const joins[] = { "||", "&&", "??" };
    const size_t size = d->size;
    size_t j, k, n;
    int kind;

    i = js_blanks_after(t, i, end);
    if (end - i > 4 && !memcmp(t + i, "new", 3) && !js_is_name_byte(t[i + 3]) && callee) {
        i = js_blanks_after(t, i + 3, end);
        kind = js_put_chain(d, t, i, end, true, &j);
        if (kind != JS_SHOWN_NOT && js_ends_expression(t, js_blanks_after(t, j, end), end))
            return JS_SHOWN_CALL;
        goto other;
    }
    if (i < end && t[i] == '(') {
        j = js_skip_brackets(t, i, end);
        if (!js_ends_expression(t, js_blanks_after(t, j, end), end))
            goto other;
        if (j - i == 8 && !memcmp(t + i, "(void 0)", 8)) {
            dbuf_put(d, (const uint8_t *)t + i, 8);
            return JS_SHOWN_OTHER;
        }
        kind = js_put_expression(d, t, i + 1, j, callee);
        return kind == JS_SHOWN_NOT ? kind : JS_SHOWN_OTHER;
    }
    if (i < end && t[i] == '{') {
        j = js_skip_brackets(t, i, end);
        if (!js_ends_expression(t, js_blanks_after(t, j, end), end))
            goto other;
        dbuf_putstr(d, js_blanks_after(t, i + 1, end) == j - 1 ? "{}" : "{(intermediate value)}");
        return JS_SHOWN_NAME;
    }
    if (i < end && t[i] == '[') {
        j = js_skip_brackets(t, i, end);
        if (!js_ends_expression(t, js_blanks_after(t, j, end), end))
            goto other;
        js_put_array(d, t, i, j);
        return JS_SHOWN_NAME;
    }
    kind = js_put_chain(d, t, i, end, callee, &j);
    if (kind == JS_SHOWN_NOT)
        goto other;
    j = js_blanks_after(t, j, end);
    if (js_ends_expression(t, j, end))
        return kind;
    for (n = 0; n < countof(joins); n++) {
        if (end - j > 2 && !memcmp(t + j, joins[n], 2) && !dbuf_error(d)) {
            d->size = size;
            dbuf_putc(d, '(');
            js_put_chain(d, t, i, end, false, &k);
            dbuf_printf(d, " %s ", joins[n]);
            if (js_put_chain(d, t, js_blanks_after(t, j + 2, end), end, false, &k) == JS_SHOWN_NOT || !js_ends_expression(t, js_blanks_after(t, k, end), end))
                break;
            dbuf_putc(d, ')');
            return JS_SHOWN_OTHER;
        }
    }
 other:
    if (!dbuf_error(d))
        d->size = size;
    dbuf_putstr(d, "(intermediate value)");
    return JS_SHOWN_NOT;
}

/* The message for the pattern {...} that met undefined or null. The place is the target of its first property, or the bracket. */
static bool js_put_pattern(DynBuf *d, const char *t, size_t len, size_t pos, bool is_null)
{
    const char *const what = is_null ? "null" : "undefined";
    const size_t end = min_int64(len, pos + 2000);
    size_t open = pos, key = 0, key_end = 0, i, close;
    int64_t outer;
    bool plain = true, nested = false;

    if (pos >= len)
        return false;
    if (t[pos] != '{' || ((i = js_blanks_before(t, pos)) > 0 && t[i - 1] == ':')) {
        /* back from the target */
        open = js_blanks_before(t, pos);
        if (open > 0 && t[open - 1] == ':') {
            key_end = js_blanks_before(t, open - 1);
            if (key_end > 0 && (t[key_end - 1] == '"' || t[key_end - 1] == '\'')) {
                const char quote = t[--key_end];

                for (key = key_end; key > 0 && t[key - 1] != quote; key--)
                    ;
                open = key > 0 ? key - 1 : 0;
            } else {
                for (key = key_end; key > 0 && js_is_name_byte(t[key - 1]); key--)
                    ;
                open = key;
            }
            open = js_blanks_before(t, open);
        } else if (open > 2 && !memcmp(t + open - 3, "...", 3)) {
            open = js_blanks_before(t, open - 3);
        } else {
            for (key = key_end = pos; key_end < end && js_is_name_byte(t[key_end]); key_end++)
                ;
        }
        if (key_end > key) {
            /* V8 reads the property first where the target is more than a name or a pattern */
            i = pos;
            if (t[i] == '{' || t[i] == '[')
                i = js_skip_brackets(t, i, end);
            else
                while (i < end && js_is_name_byte(t[i]))
                    i++;
            i = js_blanks_after(t, i, end);
            plain = i < end && (t[i] == ',' || t[i] == '}');
        }
        if (open == 0 || t[open - 1] != '{') {
            /* the bracket of a pattern without a first property, inside another one */
            if (t[pos] != '{')
                return false;
            open = pos + 1;
            key = key_end = 0;
            plain = true;
        }
        open--;
    }
    close = js_skip_brackets(t, open, min_int64(len, open + 2000));
    i = js_blanks_after(t, close, len);
    const bool has_value = i + 1 < len && t[i] == '=' && t[i + 1] != '=' && t[i + 1] != '>';
    const size_t before = js_blanks_before(t, open);
    const char c = before > 0 ? t[before - 1] : 0;

    if (c == ':' || c == '[')
        nested = true;
    else if ((before > 2 && c == '.') || (c == '(' && js_word_before(t, js_blanks_before(t, before - 1), "for")))
        nested = true;
    else if (c == ',' && !has_value)
        nested = (outer = js_open_bracket(t, before)) >= 0 && t[outer] == '[';
    if (key_end > key && (!plain || (nested && !has_value))) {
        dbuf_printf(d, "Cannot read properties of %s (reading '%.*s')", what, (int)(key_end - key), t + key);
        return true;
    }
    dbuf_putstr(d, "Cannot destructure ");
    if (key_end > key)
        dbuf_printf(d, "property '%.*s' of ", (int)(key_end - key), t + key);
    dbuf_putc(d, '\'');
    if (has_value) {
        bool param = false;

        if ((c == '(' || c == ',') && (outer = js_open_bracket(t, before)) >= 0 && t[outer] == '(') {
            const size_t k = js_blanks_after(t, js_skip_brackets(t, outer, len), len);

            param = k + 1 < len && (t[k] == '{' || (t[k] == '=' && t[k + 1] == '>'));
        }
        if (param)
            dbuf_putstr(d, "(intermediate value)(intermediate value)(intermediate value)");
        else
            js_put_expression(d, t, i + 1, min_int64(len, i + 2000), false);
    } else if (js_declared_before(t, before)) {
        dbuf_putstr(d, ".for");
    } else if (c == '(' && js_word_before(t, js_blanks_before(t, before - 1), "catch")) {
        dbuf_putstr(d, ".catch");
    } else {
        dbuf_putstr(d, is_null ? "object null" : "undefined");
    }
    dbuf_printf(d, "' as it is %s.", what);
    return true;
}

/* The message for what could not be iterated. False: the one that says the value stays. */
static bool js_put_iterated(DynBuf *d, const char *t, size_t len, size_t pos, bool nullish)
{
    const size_t end = min_int64(len, pos + 2000);
    int64_t start, open;
    size_t i, k;
    int kind;

    if (pos >= len)
        return false;
    i = js_blanks_before(t, pos);
    if (t[pos] == '[' && js_declared_before(t, i)) {
        k = js_blanks_after(t, js_skip_brackets(t, pos, end), end);
        if (k < end && t[k] == '=')
            return false;
        dbuf_putstr(d, ".for is not iterable");
        return true;
    }
    start = js_chain_start(t, pos);
    if (start < 0)
        return false;
    i = js_blanks_before(t, start);
    if (js_word_before(t, i, "new"))
        i = js_blanks_before(t, start = i - 3);
    if (i > 2 && !memcmp(t + i - 3, "...", 3)) {
        open = js_open_bracket(t, i - 3);
        if (open >= 0 && t[open] == '(') {
            kind = js_put_expression(d, t, start, end, false);
            /* only one that is the last argument is spread by the call itself */
            k = js_skip_brackets(t, open, len);
            for (i = start; i < k; i++) {
                if (t[i] == '(' || t[i] == '[' || t[i] == '{')
                    i = js_skip_brackets(t, i, k) - 1;
                else if (t[i] == ',' || t[i] == ')')
                    break;
            }
            if (i < k && t[i] == ',' && t[js_blanks_after(t, i + 1, k)] != ')')
                return false;
            if (nullish) {
                dbuf_putstr(d, " is not iterable (cannot read property ");
                return true; /* the value and the bracket are put by the caller */
            }
            d->size = 0;
            dbuf_putstr(d, "Spread syntax requires ...iterable[Symbol.iterator] to be a function");
            return true;
        }
    } else if (i > 0 && t[i - 1] == '=') {
        /* a name, a literal or a call in a declaration */
        k = js_blanks_before(t, i - 1);
        if (k == 0 || t[k - 1] != ']' || (open = js_open_bracket(t, k - 1)) < 0 || !js_declared_before(t, js_blanks_before(t, open)))
            return false;
        kind = js_put_expression(d, t, start, end, true);
        if (kind != JS_SHOWN_NAME && kind != JS_SHOWN_CALL)
            return false;
        dbuf_putstr(d, kind == JS_SHOWN_CALL ? " is not a function or its return value is not iterable" : " is not iterable");
        return true;
    } else if (!js_word_before(t, i, "of")) {
        return false;
    }
    kind = js_put_expression(d, t, start, end, true);
    dbuf_putstr(d, kind == JS_SHOWN_CALL ? " is not a function or its return value is not iterable" : " is not iterable");
    return true;
}

/* Puts the name of what was called into the message of an error that was made without it. */
static void js_name_callee(JSContext *ctx, JSObject *error, const JSSite *s, int kind)
{
    static const char *const before[] = { "", "", "Class constructor " };
    static const char *const after[] = { " is not a function", " is not a constructor", " cannot be invoked without 'new'" };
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
    } else if (kind >= 4) {
        JSValueConst said = js_plain_property(error, JS_ATOM_message);
        const char *str = JS_IsString(said) ? JS_ToCString(ctx, said) : NULL;
        const bool is_undefined = str && !strncmp(str, "undefined ", 10), is_null = str && !strncmp(str, "object null ", 12);

        JS_FreeCString(ctx, str);
        js_dbuf_init(ctx, &d);
        if (!(kind == 4 ? js_put_iterated(&d, text, len, pos, is_undefined || is_null) : js_put_pattern(&d, text, len, pos, kind == 6))) {
            dbuf_free(&d);
            return; /* the message stays */
        }
        if (kind == 4 && !dbuf_error(&d) && d.size > 15 && !memcmp(d.buf + d.size - 15, "(cannot read property " + 7, 15))
            dbuf_putstr(&d, is_null ? "null)" : "undefined)");
        goto put;
    } else if (js_dbuf_init(ctx, &d), !js_put_callee(&d, text, len, pos)) {
        d.size = 0;
        dbuf_putstr(&d, "(intermediate value)");
    }
    dbuf_putstr(&d, after[kind - 1]);
    if (kind == 1) {
        const int64_t start = js_chain_start(text, pos);
        const size_t end = min_int64(len, pos + 2000);
        size_t i;

        if (start > 0 && js_word_before(text, js_blanks_before(text, start), "of")) {
            for (i = pos; i < end && js_is_name_byte(text[i]); i++)
                ;
            i = js_blanks_after(text, i, end);
            if (i < end && text[i] == '(' && js_ends_expression(text, js_blanks_after(text, js_skip_brackets(text, i, end), end), end))
                dbuf_putstr(&d, " or its return value is not iterable");
        }
    }
 put:
    dbuf_putc(&d, 0);
    if (!dbuf_error(&d)) {
        DynBuf d1;

        js_dbuf_init(ctx, &d1);
        if (kind < 4)
            dbuf_putstr(&d1, before[kind - 1]);
        dbuf_put(&d1, d.buf, d.size - 1);
        v = js_dbuf_string(ctx, &d1);
        if (JS_IsException(v) || JS_DefinePropertyValue(ctx, JS_MKPTR(JS_TAG_OBJECT, error), JS_ATOM_message, v, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
            js_drop_exception(ctx);
    }
    dbuf_free(&d);
}

/* ---- where a value was thrown ---- */

#if JS_ENABLE_DEBUGGER
static bool js_is_throw_at(JSRuntime *rt, const JSFunctionBytecode *b, int at);
#endif

/* The same as the text says, for code that has none: not the end of a `finally` */
static bool js_place_of_throw(JSRuntime *rt, const JSFunctionBytecode *b, int pc)
{
#if JS_ENABLE_DEBUGGER
    return b->regvm_code != NULL && pc < b->regvm_len && js_is_throw_at(rt, b, pc);
#else
    return false;
#endif
}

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
    if (JS_IsUninitialized(exc) || JS_IsUncatchableError(exc))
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
    if (again && !((text = js_code_text(ctx, b, pc, &len, &pos)) != NULL ? len - pos > 5 && !memcmp(text + pos, "throw", 5) && !js_is_name_byte(text[pos + 5])
                                                                        : js_place_of_throw(rt, b, pc)))
        return;
    if (!esd && e->keep_frames && !again) {
        js_drop_thrown_sites(rt);
        e->keep_frames = false; /* nothing in there comes back here */
        e->thrown_sites = js_capture_sites(ctx, js_stack_limit(ctx), JS_UNDEFINED, false, true);
        e->keep_frames = true;
    }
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
        esd->place.in_source = true;
        esd->place.len = ctx->rt->embed.mistake_len;
        js_dup(JS_MKPTR(JS_TAG_OBJECT, script));
    }
}

/* So does that of a name which another module does not have. Without a place of its own (line 0) it is that of the request. */
static void js_place_of_request(JSContext *ctx, JSModuleDef *m, int idx, int line, int col, int len)
{
    JSErrorStackData *esd = js_stack_data_of(ctx->rt->current_exception);

    if (!esd || !m->script)
        return;
    if (line == 0) {
        line = m->req_module_entries[idx].line;
        col = m->req_module_entries[idx].column;
        len = 1;
    }
    js_place_free(ctx->rt, &esd->place);
    memset(&esd->place, 0, sizeof(esd->place));
    esd->place.line = line;
    esd->place.col = col;
    esd->place.len = len;
    esd->place.in_source = true;
    esd->place.script = m->script;
    js_dup(JS_MKPTR(JS_TAG_OBJECT, m->script));
}

static bool js_give_place(JSContext *ctx, const JSThrowPlace *place, QJSPlace *out);

void JS_SetKeepThrownFrames(JSRuntime *rt, bool on)
{
    rt->embed.keep_frames = on;
}

bool JS_GetThrowPlace(JSContext *ctx, JSValueConst error, QJSPlace *out)
{
    JSEmbedRT *e = &ctx->rt->embed;
    JSErrorStackData *esd = js_stack_data_of(error);

    if (!esd && (JS_IsUninitialized(e->thrown) || !js_same_value(ctx, e->thrown, error)))
        return false;
    return js_give_place(ctx, esd ? &esd->place : &e->thrown_place, out);
}

static bool js_first_place(JSContext *ctx, JSErrorStackData *esd, QJSPlace *out);

bool JS_GetErrorPlace(JSContext *ctx, JSValueConst error, QJSPlace *out)
{
    JSErrorStackData *esd = js_sites_of(ctx, error);

    if (!esd)
        return false;
    if (esd->place.in_source)
        return js_give_place(ctx, &esd->place, out);
    return js_first_place(ctx, esd, out);
}

bool JS_GetCurrentPlace(JSContext *ctx, QJSPlace *out)
{
    JSErrorStackData *esd = js_capture_sites(ctx, 10, JS_UNDEFINED, false, false);
    bool ok = esd && js_first_place(ctx, esd, out);

    if (esd)
        js_free_stack_data(ctx->rt, esd);
    return ok;
}

static bool js_first_place(JSContext *ctx, JSErrorStackData *esd, QJSPlace *out)
{
    JSThrowPlace place = { 0 };
    uint32_t i;

    for (i = 0; i < esd->count; i++) {
        JSSite *s = &esd->sites[i];

        if (!s->bc || !s->bc->script || s->line == 0)
            continue;
        if (s->line == LINE_UNRESOLVED) {
            place.bc = s->bc;
            place.key = s->key;
        } else {
            place.script = s->bc->script;
            place.line = s->line;
            place.col = s->col;
        }
        return js_give_place(ctx, &place, out);
    }
    return false;
}

static bool js_give_place(JSContext *ctx, const JSThrowPlace *place, QJSPlace *out)
{
    const char *text;
    size_t len, start, end, i;
    JSScript *s;
    int line, col, n;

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
            n += js_line_ends_at((const uint8_t *)text, (const uint8_t *)text + start);
        for (end = start; end < len && text[end] != '\r' && !js_line_ends_at((const uint8_t *)text, (const uint8_t *)text + end); end++)
            ;
        if (end < len && ((uint8_t)text[end] & 0xfe) == 0xa8)
            end -= 2;                   /* U+2028 and U+2029 */
        if (n == line) {
            out->source_line = JS_NewStringLen(ctx, text + start, end - start);
            if (JS_IsException(out->source_line)) {
                js_drop_exception(ctx);
                out->source_line = JS_UNDEFINED;
            }
            /* a word that is a mistake is marked as a whole */
            const int before = n == s->line_offset + 1 ? s->column_offset : 0;  /* what stands before the text in its first line */

            i = max_int(0, out->start_column - before);
            if (place->in_source) {     /* the parser counts bytes */
                i = min_int(i, (int)(end - start));
                out->start_column = before + (int)js_utf16_units(text + start, i);
                out->end_column = out->start_column + 1;
            } else {
                i = js_utf16_offset(text + start, end - start, i);
            }
            i += start;
            for (n = 0; place->in_source && i + n < end && js_is_name_byte(text[i + n]); n++)
                ;
            if (place->in_source && place->len >= 0 && (text[i] != '/' || text[i + 1] == '*'))      /* the end of the source has nothing to mark */
                n = min_int(place->len, (int)(end - i));
            if (place->in_source && n == 0 && i < end && text[i] == '/') {     /* and so is a regular expression */
                bool in_class = false;

                for (n = 1; i + n < end && (in_class || text[i + n] != '/'); n++) {
                    if (text[i + n] == '\\' && i + n + 1 < end)
                        n++;
                    else if (text[i + n] == '[' || text[i + n] == ']')
                        in_class = text[i + n] == '[';
                }
                if (i + n < end) {      /* if it has an end; one with wrong flags is no such word either */
                    const char *flags = text + i + ++n;
                    int k, m = 0;

                    while (i + n < end && js_is_name_byte(text[i + n]))
                        n++, m++;
                    for (k = 0; k < m; k++)
                        if (!strchr("dgimsuvy", flags[k]) || memchr(flags, flags[k], k))
                            n = 1;
                } else {
                    n = 1;
                }
            }
            if (n > 1 || (place->in_source && place->len == 0))
                out->end_column = out->start_column + (int)js_utf16_units(text + i, n);
        }
    }
    return true;
}

/* ---- the engine's way to a stack ---- */

static int js_stack_limit(JSContext *ctx)
{
    JSProperty *pr;
    JSShapeProperty *prs;
    JSValueConst v;
    JSAtom key;
    double d;

    if (!JS_IsObject(ctx->error_ctor))
        return 10;
    key = JS_NewAtom(ctx, "stackTraceLimit");
    prs = find_own_property(&pr, JS_VALUE_GET_OBJ(ctx->error_ctor), key);
    JS_FreeAtom(ctx, key);
    if (!prs || (prs->flags & JS_PROP_TMASK) != JS_PROP_NORMAL)
        return 0;
    v = pr->u.value;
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
    const bool waits = e->place_waits;
    /* an error whose frames are taken once more keeps the new ones in the same way */
    const bool again = (backtrace_flags & JS_BACKTRACE_FLAG_FILTER_FUNC) && JS_IsObject(error_val) && JS_VALUE_GET_OBJ(error_val)->class_id == JS_CLASS_ERROR && js_has_error_stack(JS_VALUE_GET_OBJ(error_val));
    const bool kept = again || can_store_error_stack(error_val);

    if (kept || (backtrace_flags & JS_BACKTRACE_FLAG_FILTER_FUNC) || can_add_backtrace(error_val)) {
        pending = JS_GetException(ctx); /* an error of the allocations here must not take its place */
        esd = js_capture_sites(ctx, js_stack_limit(ctx), filter_func, (backtrace_flags & JS_BACKTRACE_FLAG_SKIP_FIRST_LEVEL) != 0, true);
        if (esd && kept && (again || !(backtrace_flags & JS_BACKTRACE_FLAG_FILTER_FUNC))) {
            if (e->unnamed == JS_VALUE_GET_OBJ(error_val) && esd->count > 0 && !esd->in_builtin)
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
                JSValue old = JS_VALUE_GET_OBJ(error_val)->u.object_data;

                esd->is_trap = js_error_is_trap(error_val);

                JS_SetOpaqueInternal(obj, esd);
                JS_VALUE_GET_OBJ(error_val)->u.object_data = obj;
                JS_FreeValue(ctx, old);
            }
        } else if (esd) {
            obj = js_make_stack(ctx, esd, error_val);
            if (!JS_IsException(obj) && JS_VALUE_GET_OBJ(error_val)->class_id == JS_CLASS_OBJECT && js_own_key(ctx, &e->kept_sites)) {
                /* V8 keeps the frames of any object, and hosts ask for the first one */
                JSValue keep = JS_NewObjectClass(ctx, JS_CLASS_ERROR_STACK);

                if (!JS_IsException(keep)) {
                    JS_SetOpaqueInternal(keep, esd);
                    esd = NULL;
                    JS_DefinePropertyValue(ctx, error_val, e->kept_sites, keep, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
                }
                if (JS_HasException(ctx))
                    js_drop_exception(ctx);
            }
            if (esd)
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
        js_site_infer(ctx, s);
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
    JSErrorStackData *esd = js_sites_of(ctx, error);
    JSEmbedRT *e = &ctx->rt->embed;

    if (!esd && e->thrown_sites && js_same_value(ctx, e->thrown, error))
        esd = e->thrown_sites;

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
    const bool pending = JS_HasException(ctx);

    if (!JS_IsObject(obj)) {
        JS_ThrowTypeErrorNotAnObject(ctx);
        return -1;
    }
    /* an error keeps its frames, and its text is made when somebody reads it */
    build_backtrace(ctx, obj, JS_UNDEFINED, NULL, 0, 0, can_store_error_stack(obj) ? 0 : JS_BACKTRACE_FLAG_FILTER_FUNC);
    return JS_HasException(ctx) && !pending ? -1 : 0;
}

void JS_SetStackTraceLimit(JSContext *ctx, int limit)
{
    if (JS_DefinePropertyValueStr(ctx, ctx->error_ctor, "stackTraceLimit", js_int32(limit), JS_PROP_C_W_E) < 0)
        js_drop_exception(ctx);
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
        js_site_infer(ctx, s);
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
        if (JS_IsString(script->source_url) && js_string_length(script->source_url) != 0)
            return js_dup(script->source_url);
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
    { "setter is forbidden", "Cannot set property which has only a getter" },
    { "private class field '%s' does not exist", "Cannot read private member %s from an object whose class did not declare it" },
    { "private class field '%s' already exists", "Cannot initialize %s twice on the same object" },
    { "invalid 'instanceof' right operand", "Right-hand side of 'instanceof' is not callable" },
    { "cannot convert symbol to string", "Cannot convert a Symbol value to a string" },
    { "cannot convert symbol to number", "Cannot convert a Symbol value to a number" },
    { "cannot block in this thread", "Atomics.wait cannot be called in this context" },
    { "circular reference", "Converting circular structure to JSON" },
    { "empty array", "Reduce of empty array with no initial value" },
    { "invalid repeat count", "Invalid count value" },
    { "string too long", "Invalid string length" },
    { "invalid regular expression flags", "Invalid flags supplied to RegExp constructor" },
    { "circular prototype chain", "Cyclic __proto__ value" },
    { "cannot invoke a running generator", "Generator is already running" },
    { "Date value is NaN", "Invalid time value" },
    { "bad normalization form", "The normalization form should be one of NFC, NFD, NFKC, NFKD." },
    { "BigInt division by zero", "Division by zero" },
    { "BigInt negative exponent", "Exponent must be non-negative" },
    { "BigInt are forbidden in JSON.stringify", "Do not know how to serialize a BigInt" },
    { "not a Date object", "this is not a Date object." },
    { "object prototype may only be an Object or null", "Object prototype may only be an Object or null" },
    { "invalid array buffer length", "Array buffer allocation failed" },
    { "out of bound", "Offset is outside the bounds of the DataView" },
    { "invalid typed array index", "Invalid typed array index" },
    { "not a SharedArrayBuffer TypedArray", "[object Int32Array] is not a shared typed array." },
    { "invalid array index", "Invalid array buffer length" },
    { "invalid array length", "Invalid array length" },
    { "cannot convert to BigInt: not an integer", "The number cannot be converted to a BigInt because it is not an integer" },
    { "Unexpected string template", "Unexpected template string" },
    { "BigInt division by zero", "Division by zero" },
    { "BigInt negative exponent", "Exponent must be non-negative" },
    { "string too long", "Invalid string length" },
    { "invalid string length", "Invalid string length" },
    { "bad normalization form", "The normalization form should be one of NFC, NFD, NFKC, NFKD." },
    { "Date value is NaN", "Invalid time value" },
    { "invalid array buffer max length", "Invalid array buffer max length" },
    { "invalid max array buffer length", "Invalid array buffer max length" },
    { "length out of bounds", "offset is out of bounds" },
    { "out-of-bound access", "Invalid atomic access index" },
    { "BigInt are forbidden in JSON.stringify", "Do not know how to serialize a BigInt" },
    { "cannot invoke a running generator", "Generator is already running" },
    { "cannot invoke a running iterator", "Generator is already running" },
    { "iterator does not have a throw method", "The iterator does not provide a 'throw' method." },
    { "derived class constructor must return an object or undefined", "Derived constructors may only return object or undefined" },
    { "promise self resolution", "Chaining cycle detected for promise #<Promise>" },
    { "resolving function already set", "Promise executor has already been invoked with non-undefined arguments" },
    { "bad undersized option", "Invalid undersized option" },
    { "invalid rawJSON string", "Invalid value for JSON.rawJSON" },
    { "invalid value used as WeakMap key", "Invalid value used as weak map key" },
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
    { "class statement requires a name", NULL },
    { "expected '}' after template expression", "Missing } in template expression" },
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

/* ---- texts with values and names ---- */

/* The object has the toString of Object's prototype: V8 then shows the class. */
static bool js_has_plain_to_string(JSContext *ctx, JSObject *p)
{
    JSProperty *pr;

    for (; p != NULL; p = p->shape->proto) {
        if (p->class_id == JS_CLASS_PROXY)
            return true;
        if (find_own_property(&pr, p, JS_ATOM_toString))
            return JS_IsObject(ctx->class_proto[JS_CLASS_OBJECT]) && p == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_OBJECT]);
    }
    return false;
}

/* A value as V8 puts it into a message. Runs no code of the program. */
static void js_put_shown(JSContext *ctx, DynBuf *d, JSValueConst v)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    JSObject *p;
    JSValue s;
    JSValueConst tag;

    if (JS_IsSymbol(v)) {
        JSAtom atom = js_symbol_to_atom(ctx, js_dup(v));
        const bool named = JS_AtomGetKind(ctx, atom) != JS_ATOM_KIND_PRIVATE;

        if (named)
            dbuf_putstr(d, "Symbol(");
        dbuf_putstr(d, JS_AtomGetStr(ctx, buf, sizeof(buf), atom));
        if (named)
            dbuf_putc(d, ')');
        JS_FreeAtom(ctx, atom);
        return;
    }
    if (!JS_IsObject(v)) {
        s = JS_ToString(ctx, v);
        js_put_value(ctx, d, s);
        JS_FreeValue(ctx, s);
        return;
    }
    p = JS_VALUE_GET_OBJ(v);
    if (JS_IsFunction(ctx, v) && p->class_id != JS_CLASS_PROXY) {
        s = js_function_toString(ctx, v, 0, NULL);
        js_put_value(ctx, d, s);
        JS_FreeValue(ctx, s);
        return;
    }
    if (p->class_id == JS_CLASS_ERROR) {
        s = js_tag_or_constructor(ctx, p);
        if (JS_IsString(s))
            js_put_value(ctx, d, s);
        else
            dbuf_putstr(d, "Error");
        JS_FreeValue(ctx, s);
        tag = js_plain_property(p, JS_ATOM_message);
        if (JS_IsString(tag) && js_string_length(tag) != 0) {
            dbuf_putstr(d, ": ");
            js_put_value(ctx, d, tag);
        }
        return;
    }
    if (js_has_plain_to_string(ctx, p)) {
        s = JS_GetConstructorName(ctx, v);
        dbuf_putstr(d, "#<");
        if (JS_IsString(s) && js_string_length(s) != 0)
            js_put_value(ctx, d, s);
        else
            dbuf_putstr(d, "Object");
        dbuf_putc(d, '>');
        JS_FreeValue(ctx, s);
        return;
    }
    dbuf_putstr(d, "[object ");
    for (tag = JS_UNDEFINED; p != NULL && !JS_IsString(tag); p = p->shape->proto)
        tag = js_plain_property(p, JS_ATOM_Symbol_toStringTag);
    p = JS_VALUE_GET_OBJ(v);
    if (JS_IsString(tag))
        js_put_value(ctx, d, tag);
    else if (p->class_id == JS_CLASS_ARRAY || p->class_id == JS_CLASS_DATE || p->class_id == JS_CLASS_REGEXP || is_typed_array(p->class_id))
        dbuf_putstr(d, JS_AtomGetStr(ctx, buf, sizeof(buf), ctx->rt->class_array[p->class_id].class_name));
    else
        dbuf_putstr(d, "Object");
    dbuf_putc(d, ']');
}

static const char *js_type_word(JSContext *ctx, JSValueConst v)
{
    return JS_IsString(v) ? "string" : JS_IsNumber(v) ? "number" : JS_IsBool(v) ? "boolean" : JS_IsUndefined(v) ? "undefined" : JS_IsSymbol(v) ? "symbol" :
        JS_IsBigInt(v) ? "bigint" : JS_IsFunction(ctx, v) ? "function" : "object";
}

/* The own property of `p` that is `f`, or whose getter or setter it is */
static bool js_holds_function(JSObject *p, JSAtom name, const JSObject *f)
{
    JSProperty *pr;
    JSShapeProperty *prs = p->class_id == JS_CLASS_PROXY ? NULL : find_own_property(&pr, p, name);

    if (!prs)
        return false;
    if ((prs->flags & JS_PROP_TMASK) == JS_PROP_GETSET)
        return JS_PR_GS(pr).getter == f || JS_PR_GS(pr).setter == f;
    return (prs->flags & JS_PROP_TMASK) == JS_PROP_NORMAL && JS_IsObject(pr->u.value) && JS_VALUE_GET_OBJ(pr->u.value) == f;
}

/* The builtin that runs, or NULL */
static JSObject *js_running_builtin(JSContext *ctx)
{
    JSStackFrame *sf = ctx->rt->current_stack_frame;

    if (sf == NULL || !JS_IsObject(sf->cur_func) || JS_VALUE_GET_OBJ(sf->cur_func)->class_id != JS_CLASS_C_FUNCTION)
        return NULL;
    return JS_VALUE_GET_OBJ(sf->cur_func);
}

/* Its bare name, without "get ": a string, or undefined */
static JSValue js_builtin_name(JSContext *ctx, JSObject *f, bool *is_getter)
{
    JSValueConst v = js_plain_property(f, JS_ATOM_name);
    const char *str;
    JSValue ret;

    *is_getter = false;
    if (!JS_IsString(v) || !(str = JS_ToCString(ctx, v)))
        return JS_UNDEFINED;
    if (strncmp(str, "get ", 4) && strncmp(str, "set ", 4)) {
        ret = js_dup(v);
    } else {
        *is_getter = true;
        ret = JS_NewString(ctx, str + 4);
    }
    JS_FreeCString(ctx, str);
    return ret;
}

/* Prints the builtin that runs, such as Set.prototype.add, get Map.prototype.size or Object.groupBy. False: it is not one of the realm's. */
static bool js_put_builtin(JSContext *ctx, DynBuf *d)
{
    static const char *const spaces[] = { "Object", "Reflect", "Math", "JSON", "Atomics", "Array", "Symbol", "Promise", "Iterator", "Proxy", "RegExp" };
    JSObject *f = js_running_builtin(ctx), *p;
    JSContext *realm = f ? f->u.cfunc.realm : NULL;
    JSValue name, type = JS_UNDEFINED;
    JSValueConst c;
    JSAtom atom, atom1;
    bool is_getter, is_own = false, is_symbol = false;
    const char *str;
    int i, n;

    if (!realm)
        return false;
    name = js_builtin_name(ctx, f, &is_getter);
    if (JS_IsString(name) && (str = JS_ToCString(ctx, name)) != NULL) {
        const size_t len = strlen(str);

        /* [Symbol.x] is the name of the method that the symbol leads to */
        if (len > 9 && !memcmp(str, "[Symbol.", 8) && str[len - 1] == ']') {
            JS_FreeValue(ctx, name);
            name = JS_NewStringLen(ctx, str + 8, len - 9);
            is_symbol = true;
        }
        JS_FreeCString(ctx, str);
    }
    if (!JS_IsString(name) || (atom = JS_ValueToAtom(ctx, name)) == JS_ATOM_NULL) {
        JS_FreeValue(ctx, name);
        return false;
    }
    if (is_symbol && JS_IsObject(realm->global_obj)) {
        c = js_plain_property(JS_VALUE_GET_OBJ(realm->global_obj), JS_ATOM_Symbol);
        c = JS_IsObject(c) ? js_plain_property(JS_VALUE_GET_OBJ(c), atom) : JS_UNDEFINED;
        if (JS_IsSymbol(c)) {
            JS_FreeAtom(ctx, atom);
            atom = JS_ValueToAtom(ctx, c);
        }
    }
    for (i = 1, n = ctx->rt->class_count; i < n && JS_IsUndefined(type); i++) {
        if (!JS_IsObject(realm->class_proto[i]))
            continue;
        /* the methods of typed arrays are in the prototype of their prototypes */
        for (p = JS_VALUE_GET_OBJ(realm->class_proto[i]); p != NULL && p->class_id != JS_CLASS_PROXY; p = is_typed_array(i) ? p->shape->proto : NULL) {
            if (js_holds_function(p, atom, f)) {
                type = i == JS_CLASS_ITERATOR ? JS_NewString(ctx, "Iterator") : js_tag_or_constructor(ctx, p);
                break;
            }
        }
    }
    for (i = 0; i < (int)countof(spaces) && JS_IsUndefined(type) && JS_IsObject(realm->global_obj); i++) {
        atom1 = JS_NewAtom(ctx, spaces[i]);
        c = js_plain_property(JS_VALUE_GET_OBJ(realm->global_obj), atom1);
        if (JS_IsObject(c) && js_holds_function(JS_VALUE_GET_OBJ(c), atom, f)) {
            type = JS_AtomToString(ctx, atom1);
            is_own = true;
        }
        JS_FreeAtom(ctx, atom1);
    }
    for (i = 1; i < n && JS_IsUndefined(type); i++) {
        c = JS_IsObject(realm->class_proto[i]) ? js_plain_property(JS_VALUE_GET_OBJ(realm->class_proto[i]), JS_ATOM_constructor) : JS_UNDEFINED;
        if (JS_IsObject(c) && js_holds_function(JS_VALUE_GET_OBJ(c), atom, f)) {
            type = get_func_name_value(ctx, c);
            is_own = true;
        }
    }
    if (JS_IsString(type)) {
        const char *str = JS_ToCString(ctx, type), *str1 = JS_ToCString(ctx, name);

        if (str && str1) {
            if (is_getter)
                dbuf_putstr(d, "get ");
            dbuf_printf(d, !strcmp(str, "Generator") || !strcmp(str, "AsyncGenerator") ? "[%s]" : !strcmp(str, "TypedArray") && !is_getter ? "%%%s%%" : "%s", str);
            if (is_symbol)
                dbuf_printf(d, is_own ? ".@@%s" : ".prototype.@@%s", str1);
            else
                dbuf_printf(d, is_own ? ".%s" : ".prototype.%s", str1);
        }
        JS_FreeCString(ctx, str);
        JS_FreeCString(ctx, str1);
    }
    JS_FreeAtom(ctx, atom);
    JS_FreeValue(ctx, name);
    n = JS_IsString(type);
    JS_FreeValue(ctx, type);
    return n;
}

/* Prints a text of V8's: {a} and {b} are the values as js_put_shown gives them, {T} is the type of `a`, {t} is the type and the value, {n} is the name
   of the builtin that runs and {m} the one with its class, {o} the same or "Construct". False: there is no such name. */
static bool js_put_v8(JSContext *ctx, DynBuf *d, const char *fmt, JSValueConst a, JSValueConst b)
{
    JSObject *f = js_running_builtin(ctx);
    JSValue v;
    bool ok = true, is_getter;

    for (; *fmt != '\0' && ok; fmt++) {
        if (fmt[0] != '{' || fmt[1] == '\0' || fmt[2] != '}') {
            dbuf_putc(d, *fmt);
            continue;
        }
        fmt += 2;
        switch (fmt[-1]) {
        case 'a':
            js_put_shown(ctx, d, a);
            break;
        case 'A': {
            /* what Object.prototype.toString says of an object */
            const size_t from = d->size;

            js_put_shown(ctx, d, a);
            if (!dbuf_error(d) && d->size - from > 3 && d->buf[from] == '#' && d->buf[from + 1] == '<') {
                d->size = from;
                dbuf_putstr(d, "[object Object]");
            }
            break;
        }
        case 'b':
            js_put_shown(ctx, d, b);
            break;
        case 'T':
            dbuf_putstr(d, js_type_word(ctx, a));
            break;
        case 't':
            dbuf_putstr(d, js_type_word(ctx, a));
            if (!JS_IsUndefined(a)) {
                dbuf_putc(d, ' ');
                js_put_shown(ctx, d, a);
            }
            break;
        case 'n':
            v = f ? js_builtin_name(ctx, f, &is_getter) : JS_UNDEFINED;
            ok = JS_IsString(v);
            if (ok)
                js_put_value(ctx, d, v);
            JS_FreeValue(ctx, v);
            break;
        case 'o':
            if (f && f->is_constructor) {
                dbuf_putstr(d, "Construct");
                break;
            }
            /* fall through */
        case 'm':
            ok = js_put_builtin(ctx, d);
            break;
        }
    }
    return ok;
}

/* Throws the error with V8's text, or with `ours` where that cannot be made. */
static JSValue js_throw_v8(JSContext *ctx, JSErrorEnum kind, const char *ours, const char *fmt, JSValueConst a, JSValueConst b)
{
    DynBuf d;
    bool ok;
    JSValue ret;

    js_dbuf_init(ctx, &d);
    ok = js_put_v8(ctx, &d, fmt, a, b);
    dbuf_putc(&d, 0);
    if (JS_HasException(ctx))
        js_drop_exception(ctx);
    if (ok && !dbuf_error(&d))
        ours = (const char *)d.buf;
    ret = kind == JS_RANGE_ERROR ? JS_ThrowRangeError(ctx, "%s", ours) : kind == JS_SYNTAX_ERROR ? JS_ThrowSyntaxError(ctx, "%s", ours) :
        JS_ThrowTypeError(ctx, "%s", ours);
    dbuf_free(&d);
    return ret;
}

/* The same for the property `prop`, which is {b}, of the object {a} */
static JSValue js_throw_v8_prop(JSContext *ctx, const char *ours, const char *fmt, JSValueConst obj, JSAtom prop)
{
    JSValue name = JS_AtomToValue(ctx, prop), ret;

    ret = js_throw_v8(ctx, JS_TYPE_ERROR, ours, fmt, obj, name);
    JS_FreeValue(ctx, name);
    return ret;
}

/* null or undefined where an object is needed */
static JSValue js_throw_v8_object(JSContext *ctx)
{
    static const char *const named[] = { "concat", "find", "findIndex", "findLast", "findLastIndex", "indexOf", "forEach", "filter", "map", "every",
        "some", "reduce", "reduceRight" };
    const char *fmt = "Cannot convert undefined or null to object", *str;
    DynBuf d;
    size_t i;

    js_dbuf_init(ctx, &d);
    if (js_put_builtin(ctx, &d) && !dbuf_putc(&d, 0)) {
        str = (const char *)d.buf;
        for (i = 0; i < countof(named); i++)
            if (!strncmp(str, "Array.prototype.", 16) && !strcmp(str + 16, named[i]))
                fmt = "{m} called on null or undefined";
    }
    dbuf_free(&d);
    return js_throw_v8(ctx, JS_TYPE_ERROR, "Cannot convert undefined or null to object", fmt, JS_UNDEFINED, JS_UNDEFINED);
}

/* `v` where a builtin needs a function */
static int js_check_function_v8(JSContext *ctx, JSValueConst v, const char *fmt)
{
    if (likely(JS_IsFunction(ctx, v)))
        return 0;
    js_throw_v8(ctx, JS_TYPE_ERROR, "not a function", fmt, v, JS_UNDEFINED);
    return -1;
}

/* A private method or accessor was called for an object that does not have it: `func` is that of the class. */
static void js_throw_v8_brand(JSContext *ctx, JSValueConst func)
{
    JSObject *home = JS_VALUE_GET_OBJ(func)->u.func.home_object;
    const bool is_static = JS_IsFunction(ctx, JS_MKPTR(JS_TAG_OBJECT, home));
    JSValueConst c = is_static ? JS_MKPTR(JS_TAG_OBJECT, home) : js_plain_property(home, JS_ATOM_constructor);
    JSValue name = JS_IsObject(c) ? get_func_name_value(ctx, c) : JS_UNDEFINED;

    if (JS_IsString(name) && js_string_length(name) == 0) {
        JS_FreeValue(ctx, name);
        name = JS_NewString(ctx, "anonymous");
    }
    js_throw_v8(ctx, JS_TYPE_ERROR, "invalid brand on object", is_static ? "Receiver must be class {a}" : "Receiver must be an instance of class {a}", name, JS_UNDEFINED);
    JS_FreeValue(ctx, name);
}

/* A pattern met undefined or null. The names are found later: js_name_callee. */
static JSValue js_throw_v8_pattern(JSContext *ctx, JSValueConst v)
{
    JSEmbedRT *e = &ctx->rt->embed;

    JS_ThrowTypeError(ctx, "Cannot convert undefined or null to object");
    if (JS_IsObject(ctx->rt->current_exception)) {
        e->unnamed = JS_VALUE_GET_OBJ(ctx->rt->current_exception);
        e->unnamed_kind = JS_IsNull(v) ? 6 : 5;
    }
    return JS_EXCEPTION;
}

/* Something that cannot be iterated. For JS code the name is found later: js_name_callee. */
static JSValue js_throw_v8_iterable(JSContext *ctx, JSValueConst v)
{
    char buf[64];

    return JS_ThrowTypeError(ctx, "%s is not iterable (cannot read property Symbol(Symbol.iterator))", js_typed_value(ctx, v, buf, sizeof(buf)));
}

/* `v` is no Date, or no typed array if `kind` is 'T'. V8 names some of the methods. */
static void js_throw_v8_receiver(JSContext *ctx, JSValueConst v, int kind)
{
    JSObject *f = js_running_builtin(ctx);
    bool is_getter = false, named;
    JSValue name = f ? js_builtin_name(ctx, f, &is_getter) : JS_UNDEFINED;
    const char *str = JS_IsString(name) ? JS_ToCString(ctx, name) : NULL, *fmt;
    char words[64];

    snprintf(words, sizeof(words), " %s ", str ? str : "");
    if (kind == 'T') {
        named = strstr(" at join slice sort subarray toReversed toSorted length byteLength byteOffset ", words) != NULL;
        fmt = !named ? "this is not a typed array." : is_getter ? "Method get TypedArray.prototype.{n} called on incompatible receiver {A}" :
            "Method %TypedArray%.prototype.{n} called on incompatible receiver {A}";
    } else {
        named = str && (!strncmp(str, "set", 3) || !strncmp(str, "to", 2) || !strcmp(str, "getYear"));
        fmt = named ? "Method Date.prototype.{n} called on incompatible receiver {a}" : "this is not a Date object.";
    }
    JS_FreeCString(ctx, str);
    JS_FreeValue(ctx, name);
    js_throw_v8(ctx, JS_TYPE_ERROR, kind == 'T' ? "not a TypedArray" : "not a Date object", fmt, v, JS_UNDEFINED);
}

/* A number that is no index: the text depends on who asked for one. */
static JSValue js_throw_v8_index(JSContext *ctx, JSValueConst val)
{
    JSObject *f = js_running_builtin(ctx);
    const char *fmt = "Invalid value: not (convertible to) a safe integer", *str = NULL;
    DynBuf d;
    JSValue ret;

    js_dbuf_init(ctx, &d);
    if (f && f->is_constructor) {
        JSValueConst name = js_plain_property(f, JS_ATOM_name);

        str = JS_IsString(name) ? JS_ToCString(ctx, name) : NULL;
        if (str)
            fmt = !strcmp(str, "ArrayBuffer") || !strcmp(str, "SharedArrayBuffer") ? "Invalid array buffer length" :
                !strcmp(str, "DataView") ? "Start offset {a} is outside the bounds of the buffer" : "Invalid typed array length: {a}";
        JS_FreeCString(ctx, str);
    } else if (js_put_builtin(ctx, &d) && !dbuf_putc(&d, 0)) {
        str = (const char *)d.buf;
        if (!strncmp(str, "DataView.", 9))
            fmt = "Offset is outside the bounds of the DataView";
        else if (!strncmp(str, "Atomics.", 8))
            fmt = "Invalid atomic access index";
        else if (strstr(str, ".prototype.resize") || strstr(str, ".prototype.grow"))
            fmt = "{m}: Invalid length parameter";
    }
    dbuf_free(&d);
    ret = js_throw_v8(ctx, JS_RANGE_ERROR, "invalid array index", fmt, val, JS_UNDEFINED);
    return ret;
}

static bool js_json_is_digit(int c)
{
    return c >= '0' && c <= '9';
}

/* What is wrong with the _ in a number. NULL: nothing */
static const char *js_wrong_separator(const char *t, const char *end)
{
    const char *p = t;

    if (end - t > 1 && t[0] == '0' && t[1] == '_')
        return "Numeric separator can not be used after leading 0.";
    for (; p < end && (js_is_name_byte(*p) || *p == '.'); p++) {
        if (*p != '_')
            continue;
        if (p + 1 < end && p[1] == '_')
            return "Only one underscore is allowed as numeric separator";
        if (p + 1 >= end || !js_is_name_byte(p[1]))
            return "Numeric separators are not allowed at the end of numeric literals";
    }
    return NULL;
}

/* ---- RegExp ---- */

static bool js_string_find_char(const JSString *p, int c)
{
    int i;

    for (i = 0; i < p->len; i++)
        if (string_get(p, i) == c)
            return true;
    return false;
}

static bool js_regexp_flags_are_good(JSValueConst flags)
{
    const JSString *p;
    uint32_t seen = 0;
    int i;

    if (JS_VALUE_GET_TAG(flags) != JS_TAG_STRING)
        return true;
    p = JS_VALUE_GET_STRING(flags);
    for (i = 0; i < p->len; i++) {
        const int c = string_get(p, i);

        if (c > 'y' || c < 'a' || !strchr("dgimsuvy", c) || (seen >> (c - 'a') & 1))
            return false;
        seen |= 1u << (c - 'a');
    }
    return !(seen >> ('u' - 'a') & 1) || !(seen >> ('v' - 'a') & 1);
}

/* The first escape that a pattern with the flag u or v cannot have */
static const char *js_bad_escape(const char *t, size_t len)
{
    size_t i, k;
    bool in_class = false;

    for (i = 0; i < len; i++) {
        if (t[i] == '[')
            in_class = true;
        else if (t[i] == ']')
            in_class = false;
        if (t[i] != '\\')
            continue;
        if (++i >= len)
            break;
        if (t[i] == 'u') {
            if (i + 1 < len && t[i + 1] == '{') {
                uint32_t v = 0;

                for (k = i + 2; k < len && from_hex(t[k]) >= 0 && v <= 0x10FFFF; k++)
                    v = v * 16 + from_hex(t[k]);
                if (k == i + 2 || k >= len || t[k] != '}' || v > 0x10FFFF)
                    return "Invalid Unicode escape";
            } else {
                for (k = 1; k <= 4; k++)
                    if (i + k >= len || from_hex(t[i + k]) < 0)
                        return "Invalid Unicode escape";
            }
        } else if (t[i] == 'c') {
            if (i + 1 >= len || !((t[i + 1] | 32) >= 'a' && (t[i + 1] | 32) <= 'z'))
                return "Invalid Unicode escape";
        } else if (t[i] == 'x') {
            if (i + 2 >= len || from_hex(t[i + 1]) < 0 || from_hex(t[i + 2]) < 0)
                return "Invalid escape";
        } else if (t[i] >= '0' && t[i] <= '9') {
            if (in_class && (t[i] != '0' || (i + 1 < len && js_json_is_digit(t[i + 1]))))
                return "Invalid decimal escape";
        } else if (!strchr("dDwWsSbBfnrtvkpP^$\\.*+?()[]{}|/", t[i]) && !(in_class && t[i] == '-')) {
            return "Invalid escape";
        }
    }
    return "Invalid escape";
}

/* A quantifier in braces is where there is nothing to repeat. */
static bool js_repeats_nothing(const char *t, size_t len)
{
    size_t i, k;

    for (i = 0; i < len; i++) {
        if (t[i] == '\\') {
            i++;
        } else if (t[i] == '{' && (i == 0 || strchr("}(|*+?", t[i - 1]))) {
            for (k = i + 1; k < len && (js_json_is_digit(t[k]) || (t[k] == ',' && k > i + 1)); k++)
                ;
            if (k < len && k > i + 1 && t[k] == '}')
                return true;
        }
    }
    return false;
}

/* An assertion like (?=a) is followed by a quantifier. */
static bool js_repeats_assertion(const char *t, size_t len)
{
    size_t i;

    for (i = 1; i < len; i++) {
        if (t[i - 1] == ')' && strchr("*+?{", t[i])) {
            const int64_t open = js_open_bracket(t, i - 1);

            if (open >= 0 && t[open + 1] == '?' && (t[open + 2] == '=' || t[open + 2] == '!' || t[open + 2] == '<') && (t[open + 2] != '<' || t[open + 3] == '=' || t[open + 3] == '!'))
                return true;
        }
    }
    return false;
}

/* The SyntaxError for a pattern that libregexp refused with `msg` */
static void js_throw_v8_regexp(JSContext *ctx, JSValueConst pattern, JSValueConst flags, const char *msg)
{
    static const char *const texts[][2] = {
        { "expecting ')'", "Unterminated group" },
        { "expecting ':'", "Invalid group" },
        { "invalid group", "Invalid group" },
        { "extraneous characters at the end", "Unmatched ')'" },
        { "duplicate group name", "Duplicate capture group name" },
        { "invalid group name", "Invalid capture group name" },
        { "expecting group name", "Invalid named reference" },
        { "group name not defined", "Invalid named capture referenced" },
        { "expecting '{' after \\p", "Invalid property name" },
        { "unknown unicode property value", "Invalid property name" },
        { "unknown unicode script", "Invalid property name" },
        { "unknown unicode general category", "Invalid property name" },
        { "unknown unicode property name", "Invalid property name" },
        { "back reference out of range in regular expression", "Invalid escape" },
        { "expecting '{' after \\q", "Invalid escape" },
        { "invalid decimal escape in regular expression", "Invalid decimal escape" },
        { "malformed unicode char", "Invalid Unicode escape" },
        { "invalid character in class in regular expression", "Invalid character in character class" },
        { "invalid operation in regular expression", "Invalid set operation in character class" },
        { "negated character class with strings in regular expression", "Negated character class may contain strings" },
        { "too many captures", "Too many captures" },
        { "stack overflow", "Regular expression too large" },
    };
    const bool full = JS_VALUE_GET_TAG(flags) == JS_TAG_STRING && (js_string_find_char(JS_VALUE_GET_STRING(flags), 'u') || js_string_find_char(JS_VALUE_GET_STRING(flags), 'v'));
    const char *t, *v8 = msg, *mark;
    size_t len, i;
    DynBuf d;
    JSValue v;

    t = JS_ToCStringLen(ctx, &len, pattern);
    if (!t)
        return;
    for (i = 0; i < countof(texts); i++)
        if (!strcmp(msg, texts[i][0]))
            v8 = texts[i][1];
    if (!strcmp(msg, "unexpected end")) {
        for (i = len; i > 0 && t[i - 1] == '\\'; i--)
            ;
        v8 = (len - i) & 1 ? "\\ at end of pattern" : "Unterminated character class";
    } else if (!strcmp(msg, "nothing to repeat")) {
        v8 = js_repeats_assertion(t, len) ? "Invalid quantifier" : "Nothing to repeat";
    } else if (!strcmp(msg, "syntax error")) {
        v8 = js_repeats_nothing(t, len) ? "Nothing to repeat" : "Lone quantifier brackets";
    } else if (!strcmp(msg, "invalid class range")) {
        v8 = full && (strstr(t, "\\d") || strstr(t, "\\D") || strstr(t, "\\w") || strstr(t, "\\W") || strstr(t, "\\s") || strstr(t, "\\S") || strstr(t, "\\p") || strstr(t, "\\P")) ?
            "Invalid character class" : "Range out of order in character class";
    } else if (!strcmp(msg, "invalid repetition count")) {
        v8 = "numbers out of order in {} quantifier";
        for (mark = t; full && (mark = strchr(mark, '{')) != NULL; mark++) {
            for (i = 1; js_json_is_digit(mark[i]) || (mark[i] == ',' && i > 1); i++)
                ;
            if ((i == 1 || mark[i] != '}') && !(mark > t && strchr("upPq", mark[-1])))
                v8 = "Incomplete quantifier";
        }
    } else if (!strcmp(msg, "expecting '}'")) {
        v8 = strstr(t, "\\p") || strstr(t, "\\P") ? "Invalid property name" : "Incomplete quantifier";
    } else if (!strncmp(msg, "duplicate modifier", 18)) {
        v8 = "Repeated flag in flag group";
    } else if (!strcmp(msg, "invalid modifiers")) {
        v8 = "Invalid group";
        for (mark = t; (mark = strstr(mark, "(?")) != NULL; mark += 2) {
            const size_t n = strspn(mark + 2, "ims-");

            if (n > 0 && mark[2 + n] == ':' && memchr(mark + 2, '-', n))
                v8 = n == 1 ? "Invalid flag group" : "Repeated flag in flag group";
        }
    } else if (!strcmp(msg, "invalid escape sequence in regular expression")) {
        v8 = js_bad_escape(t, len);
    } else if (!strcmp(msg, "invalid class set operation in regular expression")) {
        v8 = strstr(t, "&&&") ? "Invalid character in character class" : "Invalid set operation in character class";
    }
    js_dbuf_init(ctx, &d);
    dbuf_putstr(&d, "Invalid regular expression: /");
    dbuf_put(&d, (const uint8_t *)t, len);
    dbuf_putc(&d, '/');
    JS_FreeCString(ctx, t);
    if (!JS_IsUndefined(flags))
        js_put_value(ctx, &d, flags);
    dbuf_printf(&d, ": %s", v8);
    v = js_dbuf_string(ctx, &d);
    JS_ThrowSyntaxError(ctx, "%s", v8);
    if (JS_IsObject(ctx->rt->current_exception) && !JS_IsException(v)) {
        JSValue err = JS_GetException(ctx);

        JS_DefinePropertyValue(ctx, err, JS_ATOM_message, v, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
        if (JS_HasException(ctx))
            js_drop_exception(ctx);
        ctx->rt->current_exception = err;
    } else {
        JS_FreeValue(ctx, v);
    }
}

/* ---- JSON ---- */

typedef struct JSJsonScan {
    const JSString *p;
    int i; /* where the error is */
    const char *what; /* NULL: the character or the token there is the error */
} JSJsonScan;

static int js_json_unit(const JSJsonScan *s)
{
    return s->i < s->p->len ? string_get(s->p, s->i) : -1;
}

static int js_json_skip(JSJsonScan *s)
{
    int c;

    while ((c = js_json_unit(s)) == ' ' || c == '\t' || c == '\n' || c == '\r')
        s->i++;
    return c;
}

static bool js_json_error(JSJsonScan *s, const char *what)
{
    s->what = what;
    return false;
}

/* Behind the opening quote */
static bool js_json_string(JSJsonScan *s)
{
    int c, k;

    for (;;) {
        c = js_json_unit(s);
        if (c < 0)
            return js_json_error(s, "Unterminated string in JSON");
        if (c < 0x20)
            return js_json_error(s, "Bad control character in string literal in JSON");
        s->i++;
        if (c == '"')
            return true;
        if (c != '\\')
            continue;
        c = js_json_unit(s);
        if (c < 0)
            return js_json_error(s, "Unterminated string in JSON");
        if (c == 'u') {
            for (k = 0; k < 4; k++) {
                s->i++;
                c = js_json_unit(s);
                if (c < 0)
                    return js_json_error(s, "Bad Unicode escape in JSON");
                if (from_hex(c) < 0)
                    return js_json_error(s, "Bad Unicode escape in JSON");
            }
        } else if (c > 127 || !strchr("\"\\/bfnrt", c)) {
            return js_json_error(s, "Bad escaped character in JSON");
        }
        s->i++;
    }
}

static bool js_json_number(JSJsonScan *s)
{
    int c = js_json_unit(s);

    if (c == '-') {
        s->i++;
        c = js_json_unit(s);
        if (!js_json_is_digit(c))
            return js_json_error(s, "No number after minus sign in JSON");
    }
    s->i++;
    if (c == '0') {
        if (js_json_is_digit(js_json_unit(s)))
            return js_json_error(s, "Unexpected number in JSON");
    } else {
        while (js_json_is_digit(js_json_unit(s)))
            s->i++;
    }
    if (js_json_unit(s) == '.') {
        s->i++;
        if (!js_json_is_digit(js_json_unit(s)))
            return js_json_error(s, "Unterminated fractional number in JSON");
        while (js_json_is_digit(js_json_unit(s)))
            s->i++;
    }
    c = js_json_unit(s);
    if (c == 'e' || c == 'E') {
        s->i++;
        c = js_json_unit(s);
        if (c == '+' || c == '-')
            s->i++;
        if (!js_json_is_digit(js_json_unit(s)))
            return js_json_error(s, "Exponent part is missing a number in JSON");
        while (js_json_is_digit(js_json_unit(s)))
            s->i++;
    }
    return true;
}

static bool js_json_key(JSJsonScan *s, const char *what)
{
    if (js_json_skip(s) != '"')
        return js_json_error(s, what);
    s->i++;
    if (!js_json_string(s))
        return false;
    if (js_json_skip(s) != ':')
        return js_json_error(s, "Expected ':' after property name in JSON");
    s->i++;
    return true;
}

/* The first error in the text. `nest` has a byte for each character: the brackets that are open. True: there is none. */
static bool js_json_scan(JSJsonScan *s, char *nest)
{
    int n = 0, c;
    const char *word;

    for (;;) {
        /* a value */
        s->what = NULL;
        c = js_json_skip(s);
        if (c == '"') {
            s->i++;
            if (!js_json_string(s))
                return false;
        } else if (c == '-' || js_json_is_digit(c)) {
            if (!js_json_number(s))
                return false;
        } else if (c == '{' || c == '[') {
            s->i++;
            if (js_json_skip(s) == c + 2) {
                s->i++;
            } else {
                nest[n++] = c;
                if (c == '{' && !js_json_key(s, "Expected property name or '}' in JSON"))
                    return false;
                continue;
            }
        } else if (c == 't' || c == 'f' || c == 'n') {
            for (word = c == 't' ? "true" : c == 'f' ? "false" : "null"; *word; word++, s->i++)
                if (js_json_unit(s) != *word)
                    return false;
        } else {
            return false;
        }
        /* what follows it */
        for (;;) {
            c = js_json_skip(s);
            if (n == 0)
                return c < 0 || js_json_error(s, "Unexpected non-whitespace character after JSON");
            if (c == ',') {
                s->i++;
                if (nest[n - 1] == '{' && !js_json_key(s, "Expected double-quoted property name in JSON"))
                    return false;
                break;
            }
            if (c != nest[n - 1] + 2)
                return js_json_error(s, nest[n - 1] == '{' ? "Expected ',' or '}' after property value in JSON" : "Expected ',' or ']' after array element in JSON");
            s->i++;
            n--;
        }
    }
}

/* Gives the SyntaxError that the parser of JSON threw V8's text, if the text of `source` can be scanned for it. */
static void js_name_json_error(JSContext *ctx, JSValueConst source)
{
    static const char *const special[] = { "NaN", "Infinity", "undefined", "[object Object]" };
    JSValueConst err = ctx->rt->current_exception;
    JSJsonScan s = { NULL, 0, NULL };
    JSValue str, part, one, pending;
    char *nest;
    DynBuf d;
    int i, from, to, line = 1, start = 0, len;
    JSObject *p;

    if (!JS_IsObject(err) || (p = JS_VALUE_GET_OBJ(err))->class_id != JS_CLASS_ERROR || p->shape->proto == NULL ||
        !JS_IsObject(ctx->native_error_proto[JS_SYNTAX_ERROR]) || p->shape->proto != JS_VALUE_GET_OBJ(ctx->native_error_proto[JS_SYNTAX_ERROR]))
        return;
    pending = JS_GetException(ctx);
    str = JS_ToString(ctx, source); /* a string already */
    if (JS_VALUE_GET_TAG(str) != JS_TAG_STRING)
        goto done;
    s.p = JS_VALUE_GET_STRING(str);
    len = s.p->len;
    nest = js_malloc(ctx, len + 1);
    if (!nest)
        goto done;
    if (js_json_scan(&s, nest)) {
        js_free(ctx, nest);
        goto done;
    }
    js_free(ctx, nest);
    js_dbuf_init(ctx, &d);
    if (s.what || js_json_unit(&s) == '"' || js_json_is_digit(js_json_unit(&s)) || js_json_unit(&s) == '-') {
        for (i = 0; i < s.i; i++) {
            const int c = string_get(s.p, i);

            if (c == '\n' || c == '\r') {
                if (c == '\r' && i + 1 < s.i && string_get(s.p, i + 1) == '\n')
                    i++;
                line++;
                start = i + 1;
            }
        }
        dbuf_printf(&d, "%s at position %d (line %d column %d)", s.what ? s.what : js_json_unit(&s) == '"' ? "Unexpected string in JSON" : "Unexpected number in JSON",
                    s.i, line, s.i - start + 1);
    } else if (s.i >= len) {
        dbuf_putstr(&d, "Unexpected end of JSON input");
    } else {
        for (i = 0; i < (int)countof(special); i++)
            if (len == (int)strlen(special[i]) && !s.p->is_wide_char && !memcmp(str8(s.p), special[i], len))
                break;
        from = len > 20 && s.i >= 10 ? s.i - 10 : 0;
        to = len > 20 && s.i < len - 10 ? s.i + 10 : len;
        part = js_sub_string(ctx, (JSString *)s.p, from, to);
        if (i == (int)countof(special)) {
            one = js_sub_string(ctx, (JSString *)s.p, s.i, s.i + 1);
            dbuf_putstr(&d, "Unexpected token '");
            js_put_value(ctx, &d, one);
            dbuf_putstr(&d, "', ");
            JS_FreeValue(ctx, one);
        }
        dbuf_putstr(&d, from > 0 ? "...\"" : "\"");
        js_put_value(ctx, &d, part);
        dbuf_putstr(&d, to < len ? "\"... is not valid JSON" : "\" is not valid JSON");
        JS_FreeValue(ctx, part);
    }
    part = js_dbuf_string(ctx, &d);
    if (!JS_IsException(part))
        JS_DefinePropertyValue(ctx, pending, JS_ATOM_message, part, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
 done:
    JS_FreeValue(ctx, str);
    if (JS_HasException(ctx))
        js_drop_exception(ctx);
    ctx->rt->current_exception = pending;
}

/* Prints how `p` leads to `q`: the own property that holds it. False: it is not found, since a getter or toJSON gave it. */
static bool js_put_link(JSContext *ctx, DynBuf *d, JSObject *p, const JSObject *q)
{
    uint32_t i;
    JSShapeProperty *prs;
    char buf[ATOM_GET_STR_BUF_SIZE];

    if (p->class_id == JS_CLASS_ARRAY) {
        uint32_t len;

        if (!js_get_length32(ctx, &len, JS_MKPTR(JS_TAG_OBJECT, p))) {
            for (i = 0; i < len; i++) {
                JSValue v = p->fast_array ? JS_GetPropertyUint32(ctx, JS_MKPTR(JS_TAG_OBJECT, p), i) : JS_UNDEFINED;
                const bool found = JS_IsObject(v) && JS_VALUE_GET_OBJ(v) == q;

                JS_FreeValue(ctx, v);
                if (found) {
                    dbuf_printf(d, "index %u", i);
                    return true;
                }
            }
        }
    }
    if (p->class_id == JS_CLASS_PROXY)
        return false;
    for (i = 0, prs = get_shape_prop(p->shape); i < p->shape->prop_count; i++, prs++) {
        if (prs->atom == JS_ATOM_NULL || (prs->flags & JS_PROP_TMASK) != JS_PROP_NORMAL)
            continue;
        if (JS_IsObject(p->prop[i].u.value) && JS_VALUE_GET_OBJ(p->prop[i].u.value) == q) {
            const char *name = JS_AtomGetStr(ctx, buf, sizeof(buf), prs->atom);

            dbuf_printf(d, __JS_AtomIsTaggedInt(prs->atom) ? "index %s" : "property '%s'", name);
            return true;
        }
    }
    return false;
}

static void js_put_maker(JSContext *ctx, DynBuf *d, JSObject *p)
{
    JSValue name = JS_GetConstructorName(ctx, JS_MKPTR(JS_TAG_OBJECT, p));

    dbuf_putstr(d, "object with constructor '");
    if (JS_IsString(name) && js_string_length(name) != 0)
        js_put_value(ctx, d, name);
    else
        dbuf_putstr(d, "Object");
    dbuf_putc(d, '\'');
    JS_FreeValue(ctx, name);
}

/* JSON.stringify met `p` again, which is on the stack of the objects that are open. */
static void js_throw_v8_circular(JSContext *ctx, JSObject **stack, int len, JSObject *p)
{
    DynBuf d;
    int from, i;

    for (from = 0; from < len && stack[from] != p; from++)
        ;
    js_dbuf_init(ctx, &d);
    dbuf_putstr(&d, "Converting circular structure to JSON\n    --> starting at ");
    js_put_maker(ctx, &d, p);
    for (i = from + 1; i < len; i++) {
        if (i - from > 2 && i < len - 1) {
            if (i - from == 3)
                dbuf_putstr(&d, "\n    |     ...");
            continue;
        }
        dbuf_putstr(&d, "\n    |     ");
        if (!js_put_link(ctx, &d, stack[i - 1], stack[i]))
            dbuf_putstr(&d, "property 'toJSON'");
        dbuf_putstr(&d, " -> ");
        js_put_maker(ctx, &d, stack[i]);
    }
    dbuf_putstr(&d, "\n    --- ");
    if (!js_put_link(ctx, &d, stack[len - 1], p))
        dbuf_putstr(&d, "property 'toJSON'");
    dbuf_putstr(&d, " closes the circle");
    dbuf_putc(&d, 0);
    if (JS_HasException(ctx))
        js_drop_exception(ctx);
    JS_ThrowTypeError(ctx, "%s", dbuf_error(&d) ? "Converting circular structure to JSON" : (const char *)d.buf);
    dbuf_free(&d);
}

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

/* The same, also of its prototypes */
static JSValueConst js_plain_inherited(JSObject *p, JSAtom atom)
{
    JSProperty *pr;

    for (; p != NULL && p->class_id != JS_CLASS_PROXY; p = p->shape->proto)
        if (find_own_property(&pr, p, atom))
            return js_plain_property(p, atom);
    return JS_UNDEFINED;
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
