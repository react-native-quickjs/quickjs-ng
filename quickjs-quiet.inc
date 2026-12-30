/*
 * Evaluation without side effects, for a debugger that shows values while the program does not go on (JS_SetDebugSideEffects). Part of quickjs.c.
 *
 * What was there before the evaluation is not to change: code may write only to objects that it made itself, and may call only the built-in functions
 * that are known to change nothing, or nothing but the object they are called on. At the first thing else the evaluation ends, with an error that no
 * `catch` takes. The lists are those of V8.
 *
 * Nothing of this costs the ordinary program time:
 *  - An object is new if the collector's list has it, or the list of those that only registers refer to: both are put aside at the start. There is no
 *    collection until the end, and no object of the nursery is new, because it gives no cells meanwhile.
 *  - The register VM runs one instruction after the other with regvm_step() and looks at each before. The stack VM looks at a function when it is
 *    called, and refuses those that write to any object.
 *  - The functions that call native code are exchanged in the runtime's table of classes.
 */
#if JS_ENABLE_DEBUGGER

enum { QUIET_NO, QUIET_YES, QUIET_RECEIVER };

typedef struct JSQuiet {
    struct list_head old;           /* the list of the collector as it was */
    JSClassCall **calls;            /* the functions of the table of classes as they were */
    int ncalls;
    bool stopped;
    struct JSQuietSet { void **tab; uint32_t size, count; } /* hash tables by address */
        late,                       /* objects made late for an old one, as the `prototype` of a function: they count as old */
        made;                       /* new objects that were found before. One that is freed stays in it, so `late` is asked first */
    bool own_call;                  /* the instruction that runs is a call made by a function with JSFunctionBytecode.quiet */
    int making;                     /* functions with JS_QUIET_MAKE that run */
    struct list_head old_zero;      /* and that of the objects that nothing counts */
    uint32_t nzero;
    /* what RegExp.$1 and the like come from, of each realm: a match is no change */
    struct JSQuietMatch { JSContext *ctx; bool valid; int n; JSValue input, subject; const uint8_t *cap[20], *last[2]; } *matches;
    int nmatches;
#if QJS_REGVM
    struct { uint8_t *bump, *end; } cells[Y_NCLS];
#endif
} JSQuiet;

typedef struct JSQuietFn {
    void *func;
    int magic;
    int how;
} JSQuietFn;

/* Builds the list of the functions, in a realm that no program has touched. A name with ! may be called on a new object only. */
static const char js_quiet_text[] =
    "(()=>{let out=[];const add=(o,names)=>{if(!o)return;for(let n of names.split(' ')){let how=1;if(n[0]=='!'){how=2;n=n.slice(1)}"
    "const k=n[0]=='@'?Symbol[n.slice(1)]:n;const d=k!==undefined&&Object.getOwnPropertyDescriptor(o,k);if(!d)continue;"
    "const f=d.get||d.value;if(typeof f=='function')out.push(f,how)}};const G=globalThis,P=n=>G[n]&&G[n].prototype;"
    "const it=x=>Object.getPrototypeOf(x);"
    "add(G,'Object Array ArrayBuffer DataView Boolean Date DisposableStack AsyncDisposableStack Map WeakMap Number BigInt Set WeakSet String Symbol RegExp"
    " Error EvalError RangeError ReferenceError SyntaxError TypeError URIError AggregateError SuppressedError parseFloat parseInt decodeURI decodeURIComponent"
    " encodeURI encodeURIComponent escape unescape isFinite isNaN Int8Array Uint8Array Uint8ClampedArray Int16Array Uint16Array Int32Array Uint32Array"
    " Float16Array Float32Array Float64Array BigInt64Array BigUint64Array');"
    "add(Object,'create entries values getOwnPropertyDescriptor getOwnPropertyDescriptors getOwnPropertyNames getOwnPropertySymbols getPrototypeOf groupBy hasOwn is"
    " isExtensible isFrozen isSealed keys');"
    "add(P('Object'),'valueOf hasOwnProperty isPrototypeOf propertyIsEnumerable toString toLocaleString __proto__');"
    "add(Array,'isArray @species');"
    "add(P('Array'),'values indexOf includes at concat entries find findIndex findLast findLastIndex flat flatMap join keys lastIndexOf slice toLocaleString"
    " toReversed toSorted toSpliced toString with forEach every some filter map reduce reduceRight !fill !pop !push !reverse !shift !unshift !sort !splice');"
    "const T=it(Uint8Array);add(it(Uint8Array.prototype),'at buffer byteLength byteOffset length entries keys values find findIndex findLast findLastIndex includes join"
    " indexOf lastIndexOf slice subarray every some toLocaleString filter map reduce reduceRight forEach toReversed toSorted with toString @toStringTag !set !fill !reverse !sort !copyWithin');"
    "add(T,'@species');add(ArrayBuffer,'isView @species');add(P('ArrayBuffer'),'byteLength slice');"
    "add(P('DataView'),'buffer byteLength byteOffset getInt8 getUint8 getInt16 getUint16 getInt32 getUint32 getFloat16 getFloat32 getFloat64 getBigInt64 getBigUint64');"
    "add(P('Boolean'),'toString valueOf');add(Date,'now parse UTC');"
    "add(P('Date'),'getDate getDay getFullYear getHours getMilliseconds getMinutes getMonth getSeconds getTime getTimezoneOffset getUTCDate getUTCDay getUTCFullYear"
    " getUTCHours getUTCMilliseconds getUTCMinutes getUTCMonth getUTCSeconds getYear toDateString toISOString toUTCString toString toLocaleString toLocaleDateString"
    " toLocaleTimeString toTimeString toJSON @toPrimitive valueOf !setDate !setFullYear !setHours !setMilliseconds !setMinutes !setMonth !setSeconds !setTime"
    " !setUTCDate !setUTCFullYear !setUTCHours !setUTCMilliseconds !setUTCMinutes !setUTCMonth !setUTCSeconds !setYear');"
    "add(P('DisposableStack'),'disposed !use !dispose !adopt !defer !move');add(P('AsyncDisposableStack'),'disposed !use !disposeAsync !adopt !defer !move');"
    "add(Map,'groupBy @species');add(P('Map'),'forEach get has entries size keys values !clear !delete !set');add(P('WeakMap'),'get has !set');"
    "add(Set,'@species');add(P('Set'),'entries forEach size has values !add !clear !delete');add(P('WeakSet'),'has !add');"
    "add(Math,Object.getOwnPropertyNames(Math).filter(n=>n!='random').join(' '));"
    "add(Number,'isFinite isInteger isNaN isSafeInteger parseFloat parseInt');"
    "add(P('Number'),'toExponential toFixed toPrecision toString toLocaleString valueOf');add(BigInt,'asIntN asUintN');add(P('BigInt'),'toString valueOf');"
    "add(String,'fromCharCode fromCodePoint');add(P('String'),Object.getOwnPropertyNames(P('String')).filter(n=>n!='constructor').join(' ')+' @iterator');"
    "add(Symbol,'keyFor');add(P('Symbol'),'toString valueOf @toPrimitive description');add(JSON,'parse stringify');"
    "add(P('Function'),'toString bind call apply arguments caller @hasInstance');"
    "add(P('Error'),'stack');add(Error,'prepareStackTrace');"
    "add(Reflect,'apply construct getOwnPropertyDescriptor getPrototypeOf has isExtensible ownKeys');"
    "add(P('RegExp'),'toString source !test !exec !@split !flags !global !hasIndices !ignoreCase !@match !@matchAll !multiline !dotAll !unicode !unicodeSets !sticky !@replace !@search');"
    "add(it([].values()),'!next');add(it(new Map().keys()),'!next');add(it(new Set().keys()),'!next');add(it(''[Symbol.iterator]()),'!next');"
    "add(it(it([].values())),'@iterator');"
    "const W=G.WebAssembly;if(W){const p=n=>W[n]&&W[n].prototype;add(W,'Exception Global Instance Memory Module Suspending Table Tag validate');"
    "add(p('Global'),'value valueOf');add(p('Instance'),'exports');add(p('Memory'),'buffer');add(W.Module,'customSections exports imports');"
    "add(p('Table'),'get length');add(p('Exception'),'is getArg')}"
    "const t=G.Temporal;if(t)for(const n of Object.getOwnPropertyNames(t)){const c=t[n];const all=o=>add(o,Object.getOwnPropertyNames(o).filter(n=>n!='constructor').join(' '));"
    "if(typeof c=='function'){add(t,n);all(c);all(c.prototype)}else if(typeof c=='object')all(c)}"
    "return out})()";

static int js_quiet_fn_cmp(const void *a, const void *b)
{
    const JSQuietFn *p = a, *q = b;

    if (p->func != q->func)
        return (uintptr_t)p->func < (uintptr_t)q->func ? -1 : 1;
    return p->magic - q->magic;
}

/* Without the list no native function may be called. */
static void js_quiet_functions(JSRuntime *rt)
{
    JSContext *ctx = JS_NewContext(rt);
    JSValue list;
    int64_t n = 0, i;

    if (ctx == NULL)
        return;
    rt->debug_quiet_nfns = 1;       /* once is enough */
    list = JS_Eval(ctx, js_quiet_text, sizeof(js_quiet_text) - 1, "", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(list) || JS_GetLength(ctx, list, &n) < 0 || (rt->debug_quiet_fns = insp_calloc(n / 2 + 1, sizeof(JSQuietFn))) == NULL) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        n = 0;
    }
    rt->debug_quiet_nfns = 0;
    for (i = 0; i + 1 < n; i += 2) {
        JSValue f = JS_GetPropertyInt64(ctx, list, i), how = JS_GetPropertyInt64(ctx, list, i + 1);
        JSObject *p = JS_VALUE_GET_OBJ(f);

        if (p->class_id == JS_CLASS_C_FUNCTION)
            rt->debug_quiet_fns[rt->debug_quiet_nfns++] = (JSQuietFn) { (void *)p->u.cfunc.c_function.generic, p->u.cfunc.magic, JS_VALUE_GET_INT(how) };
        JS_FreeValue(ctx, f);
        JS_FreeValue(ctx, how);
    }
    qsort(rt->debug_quiet_fns, rt->debug_quiet_nfns, sizeof(JSQuietFn), js_quiet_fn_cmp);
    if (rt->debug_quiet_nfns == 0)
        rt->debug_quiet_nfns = -1;
    JS_FreeValue(ctx, list);
    JS_FreeContext(ctx);
}

/* Ends the evaluation. */
static bool js_quiet_stop(JSContext *ctx)
{
    JSQuiet *q = ctx->rt->debug_quiet;

    if (q->making)
        return true;
    if (!q->stopped || !JS_HasException(ctx)) {
        q->stopped = true;
        JS_ThrowInternalError(ctx, "side effect");
        JS_SetUncatchableError(ctx, ctx->rt->current_exception);
    }
    return false;
}

/* The same where no exception can be thrown: the evaluation ends at its next instruction. */
static void js_quiet_refuse(JSRuntime *rt)
{
    if (!rt->debug_quiet->making)
        rt->debug_quiet->stopped = true;
}

static bool js_quiet_has(const struct JSQuietSet *t, const void *p)
{
    uint32_t i;

    if (t->size == 0)
        return false;
    for (i = ((uintptr_t)p >> 4) * 0x9E3779B1u & (t->size - 1); t->tab[i] != NULL; i = (i + 1) & (t->size - 1))
        if (t->tab[i] == p)
            return true;
    return false;
}

/* `p` is not in it. false: no memory */
static bool js_quiet_put(struct JSQuietSet *t, void *p)
{
    uint32_t i;

    if (t->count * 2 >= t->size) {
        struct JSQuietSet more = { NULL, t->size ? t->size * 2 : 64, 0 };

        more.tab = insp_calloc(more.size, sizeof(*more.tab));
        if (more.tab == NULL)
            return false;
        for (i = 0; i < t->size; i++)
            if (t->tab[i] != NULL)
                js_quiet_put(&more, t->tab[i]);
        insp_free(t->tab);
        *t = more;
    }
    for (i = ((uintptr_t)p >> 4) * 0x9E3779B1u & (t->size - 1); t->tab[i] != NULL; i = (i + 1) & (t->size - 1))
        ;
    t->tab[i] = p;
    t->count++;
    return true;
}

static bool js_quiet_made(JSRuntime *rt, JSGCObjectHeader *h)
{
    JSQuiet *q = rt->debug_quiet;
    struct list_head *const lists[] = { &rt->gc_obj_list, &rt->gc_zero_ref_count_list }, *el;
    uint32_t i;

#if QJS_REGVM
    if (Y_IS(h))
        return false;
#endif
    if (js_quiet_has(&q->late, h))
        return false;
    if (js_quiet_has(&q->made, h))
        return true;
    for (i = 0; i < countof(lists); i++)
        for (el = lists[i]->prev; el != lists[i]; el = el->prev)
            if (el == &h->link) {
                js_quiet_put(&q->made, h);
                return true;
            }
    return false;
}

/* What an object gets when it is first asked for, as a function its `prototype`, was there before if the object was. */
static void js_quiet_late(JSRuntime *rt, JSObject *of, JSValueConst v)
{
    JSQuiet *q = rt->debug_quiet;

    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT || js_quiet_made(rt, &of->header) || js_quiet_has(&q->late, JS_VALUE_GET_PTR(v)))
        return;
    /* what cannot be remembered could be written to: nothing more is run then */
    if (!js_quiet_put(&q->late, JS_VALUE_GET_PTR(v)))
        q->stopped = true;
}

#if QJS_REGVM
static void js_quiet_keep(JSRuntime *rt, JSValueConst of, JSValueConst v)
{
    if (JS_VALUE_GET_TAG(of) == JS_TAG_OBJECT)
        js_quiet_late(rt, JS_VALUE_GET_OBJ(of), v);
}
#endif

/* May `v` be changed? */
static bool js_quiet_may_write(JSContext *ctx, JSValueConst v)
{
    JSObject *p;
    int depth;

    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT || ctx->rt->debug_quiet->making)
        return true;
    p = JS_VALUE_GET_OBJ(v);
    for (depth = 0; ; depth++) {
        if (depth > 100 || !js_quiet_made(ctx->rt, &p->header))
            return js_quiet_stop(ctx);
        if (is_typed_array(p->class_id) || p->class_id == JS_CLASS_DATAVIEW) {
            JSTypedArray *ta = p->u.typed_array;

            if (ta == NULL || ta->buffer == NULL)
                return true;
            p = ta->buffer;
        } else if (p->class_id == JS_CLASS_PROXY && p->u.proxy_data != NULL && JS_VALUE_GET_TAG(p->u.proxy_data->target) == JS_TAG_OBJECT) {
            p = JS_VALUE_GET_OBJ(p->u.proxy_data->target);
        } else {
            return true;
        }
    }
}

static JSFunctionBytecode *js_quiet_bc(JSValueConst func)
{
    if (JS_VALUE_GET_TAG(func) != JS_TAG_OBJECT || !js_class_has_bytecode(JS_VALUE_GET_OBJ(func)->class_id))
        return NULL;
    return JS_VALUE_GET_OBJ(func)->u.func.function_bytecode;
}

/* The function that called the one that is about to run, also through native ones; NULL: the host. */
#if QJS_REGVM
static const JSFunctionBytecode *js_quiet_caller(JSRuntime *rt, const JSRegRun *f)
#else
static const JSFunctionBytecode *js_quiet_caller(JSRuntime *rt)
#endif
{
    JSRegDebugIter it = { 0 };
    JSRegDebugFrame fr;

#if QJS_REGVM
    if (f->caller != NULL)
        return f->caller->b;
    it.light = regvm_light_head(f->sf->rv_light);
    it.sf = f->sf->prev_frame;
#else
    it.sf = rt->current_stack_frame;
#endif
    while (regvm_debug_iter_next(&it, &fr)) {
        const JSFunctionBytecode *b;

        if (fr.light == NULL && fr.sf == rt->debug_quiet_frame)
            break;
#if QJS_REGVM
        b = fr.light != NULL ? fr.light->b : js_quiet_bc(fr.sf->cur_func);
#else
        b = js_quiet_bc(fr.sf->cur_func);
#endif
        if (b != NULL)
            return b;
    }
    return NULL;
}

/* May the function run, which is in code that JS_QUIET_CODE was said of? `by`: what called it. */
static bool js_quiet_may_enter(JSContext *ctx, const JSFunctionBytecode *b, JSValueConst self, bool construct, const JSFunctionBytecode *by)
{
    switch (b->quiet) {
    case JS_QUIET_CALL:
        return true;
    case JS_QUIET_RECEIVER:
        return construct || js_quiet_may_write(ctx, self);
    }
    return (by != NULL && by->quiet) || js_quiet_stop(ctx);
}

#if !QJS_REGVM
/* Does a function with JSFunctionBytecode.quiet run a call? What an instruction converts can call something as well. */
static bool js_quiet_own_call(JSRuntime *rt)
{
    const JSStackFrame *sf = rt->current_stack_frame;
    const JSFunctionBytecode *b = sf != NULL ? js_quiet_bc(sf->cur_func) : NULL;
    int pos = 0, op = 0;

    if (b == NULL || !b->quiet || sf->cur_pc == NULL)
        return false;
    while (pos < b->byte_code_len && b->byte_code_buf + pos < sf->cur_pc) {
        op = b->byte_code_buf[pos];
        pos += short_opcode_info(op).size;
    }
    switch (op) {
    case OP_call: case OP_call0: case OP_call1: case OP_call2: case OP_call3: case OP_tail_call: case OP_call_method: case OP_tail_call_method:
    case OP_call_constructor: case OP_apply:
        return true;
    }
    return false;
}
#endif

static bool js_quiet_may_call(JSContext *ctx, JSValueConst func, JSValueConst self, int flags)
{
    JSRuntime *rt = ctx->rt;
    JSObject *p = JS_VALUE_GET_OBJ(func);
    int lo = 0, hi = rt->debug_quiet_nfns - 1, magic = 0, i;
    void *native = NULL;
#if QJS_REGVM
    const bool own = rt->debug_quiet->own_call;
#else
    const bool own = js_quiet_own_call(rt);
#endif

    rt->debug_quiet->own_call = false;      /* what the function calls is no longer the call of the program that is let through */
    if (rt->debug_quiet->making)
        return true;
    if (rt->debug_quiet->stopped)
        return js_quiet_stop(ctx);
    switch (p->class_id) {
    case JS_CLASS_BOUND_FUNCTION:
    case JS_CLASS_PROXY:
    case JS_CLASS_ASYNC_FUNCTION:
        return true;
    case JS_CLASS_PROMISE_RESOLVE_FUNCTION:
        /* what waits for the promise would become a job, which is refused where it is made */
        return js_quiet_may_write(ctx, p->u.promise_function_data->promise);
    case JS_CLASS_C_FUNCTION_DATA:
        native = (void *)p->u.c_function_data_record->func;
        magic = p->u.c_function_data_record->magic;
        break;
    case JS_CLASS_C_FUNCTION:
        native = (void *)p->u.cfunc.c_function.generic;
        magic = p->u.cfunc.magic;
        if (native == (void *)js_debug_private_method || (native == (void *)js_debug_private && magic != 1))
            return true;
#if QJS_WASM && !QJS_JIT_TPL
        if (native == (void *)js_wasm_debug_body)
            return true;
#endif
        if (p->u.cfunc.cproto == JS_CFUNC_field)
            return true;
        while (lo <= hi) {
            int m = (lo + hi) / 2, c = js_quiet_fn_cmp(&(JSQuietFn) { native, magic, 0 }, &rt->debug_quiet_fns[m]);

            if (c == 0)
                return own || rt->debug_quiet_fns[m].how == QUIET_YES || (flags & JS_CALL_FLAG_CONSTRUCTOR) || js_quiet_may_write(ctx, self);
            if (c < 0)
                hi = m - 1;
            else
                lo = m + 1;
        }
        break;
    }
    if (own && native != NULL)
        return true;
    for (i = 0; i < rt->debug_quiet_nown; i++)
        if (js_quiet_fn_cmp(&(JSQuietFn) { native, magic, 0 }, &rt->debug_quiet_own[i]) == 0)
            return rt->debug_quiet_own[i].how != JS_QUIET_RECEIVER || (flags & JS_CALL_FLAG_CONSTRUCTOR) || js_quiet_may_write(ctx, self);
    if (rt->debug_quiet_ask != NULL && rt->debug_quiet_ask(ctx, func, native, magic, rt->debug_quiet_opaque))
        return true;
    return js_quiet_stop(ctx);
}

static void js_quiet_move(struct list_head *to, struct list_head *from);

/* What the function makes counts as old. */
static JSValue js_quiet_make(JSContext *ctx, JSValueConst func, JSValueConst self, int argc, JSValueConst *argv, int flags)
{
    JSRuntime *rt = ctx->rt;
    JSQuiet *q = rt->debug_quiet;
    struct list_head made, zero;
    JSValue r;

    init_list_head(&made);
    init_list_head(&zero);
    js_quiet_move(&made, &rt->gc_obj_list);
    js_quiet_move(&zero, &rt->gc_zero_ref_count_list);
    q->making++;
    r = q->calls[JS_VALUE_GET_OBJ(func)->class_id](ctx, func, self, argc, argv, flags);
    q->making--;
    js_quiet_move(&q->old, &rt->gc_obj_list);
    js_quiet_move(&q->old_zero, &rt->gc_zero_ref_count_list);
    js_quiet_move(&rt->gc_obj_list, &made);
    js_quiet_move(&rt->gc_zero_ref_count_list, &zero);
    /* an address in there can be that of an old object now */
    insp_free(q->made.tab);
    q->made = (struct JSQuietSet){ 0 };
    return r;
}

static JSValue js_quiet_call(JSContext *ctx, JSValueConst func, JSValueConst self, int argc, JSValueConst *argv, int flags)
{
    JSQuiet *q = ctx->rt->debug_quiet;
    const JSObject *p = JS_VALUE_GET_OBJ(func);

    if (!js_quiet_may_call(ctx, func, self, flags))
        return JS_EXCEPTION;
    if (p->class_id == JS_CLASS_C_FUNCTION && !q->making)
        for (int i = 0; i < ctx->rt->debug_quiet_nown; i++)
            if (ctx->rt->debug_quiet_own[i].how == JS_QUIET_MAKE && ctx->rt->debug_quiet_own[i].func == (void *)p->u.cfunc.c_function.generic &&
                ctx->rt->debug_quiet_own[i].magic == p->u.cfunc.magic)
                return js_quiet_make(ctx, func, self, argc, argv, flags);
    return ctx->rt->debug_quiet->calls[JS_VALUE_GET_OBJ(func)->class_id](ctx, func, self, argc, argv, flags);
}

#if QJS_REGVM
/* A captured variable is new when the object that holds it is, or the frame it is in. */
static bool js_quiet_may_set(JSContext *ctx, JSVarRef *v, const JSRegRun *f)
{
    const JSStackFrame *sf;

    if (v->is_detached ? js_quiet_made(ctx->rt, &v->header) : false)
        return true;
    if (!v->is_detached)
        for (sf = ctx->rt->current_stack_frame; sf != NULL && sf != ctx->rt->debug_quiet_frame; sf = sf->prev_frame)
            if (sf == v->stack_frame)
                return true;
    (void)f;
    return js_quiet_stop(ctx);
}

/* The instructions that ask an iterator for the next value do that of the built-in ones themselves. An array stands for itself there, and the place
   in it is the program's own. */
static bool js_quiet_may_advance(JSContext *ctx, JSValueConst it)
{
    return JS_VALUE_GET_TAG(it) != JS_TAG_OBJECT || JS_VALUE_GET_OBJ(it)->class_id == JS_CLASS_OBJECT ||
        JS_VALUE_GET_OBJ(it)->class_id == JS_CLASS_ARRAY || js_quiet_may_write(ctx, it);
}

/* May the instruction run? */
static bool js_quiet_op(JSContext *ctx, JSRegRun *f, const uint8_t *ip, const JSValue *regs)
{
#define QUIET_REG(at) (regs[regvm_ld_u16(ip + (at)) / (int)sizeof(JSValue)])
    JSQuiet *q = ctx->rt->debug_quiet;

    q->own_call = false;
    if (q->making)
        return true;
    if (ctx->rt->debug_quiet->stopped)
        return js_quiet_stop(ctx);
    if (unlikely(js_atomic_load_relaxed(&ctx->rt->debug_interrupt)) && js_debug_interrupted(ctx))
        return false;
    if (f->b->quiet) {
        if (ip == f->b->regvm_code && !js_quiet_may_enter(ctx, f->b, f->this_obj, (f->flags & JS_CALL_FLAG_CONSTRUCTOR) != 0, js_quiet_caller(ctx->rt, f)))
            return false;
        switch (*ip) {
        case ROP_call:
        case ROP_call_method:
        case ROP_construct:
        case ROP_tail_call:
        case ROP_tail_call_method:
        case ROP_apply:
            q->own_call = true;
            break;
        /* what is stored in an old object stays, too */
        case ROP_put_field3:
            js_quiet_keep(ctx->rt, QUIET_REG(1), QUIET_REG(25));
            /* fall through */
        case ROP_put_field2:
            js_quiet_keep(ctx->rt, QUIET_REG(1), QUIET_REG(17));
            /* fall through */
        case ROP_put_field:
        case ROP_put_field_xfer:
            js_quiet_keep(ctx->rt, QUIET_REG(1), QUIET_REG(9));
            break;
        case ROP_put_element:
        case ROP_put_element_xfer:
            js_quiet_keep(ctx->rt, QUIET_REG(1), QUIET_REG(5));
            break;
        }
        return true;
    }
    switch (*ip) {
    case ROP_put_global:
    case ROP_check_define:
    case ROP_define_global:
    case ROP_define_global_func:
    case ROP_delete_var:
    case ROP_dynamic_import:
    case ROP_with_put:
    case ROP_with_delete:
    case ROP_put_ref_value:
    case ROP_yield:
    case ROP_yield_star:
    case ROP_await:
        return js_quiet_stop(ctx);
    case ROP_put_var_ref:
    case ROP_put_var_ref_check:
        return js_quiet_may_set(ctx, f->var_refs[regvm_ld_u16(ip + 1)], f);
    case ROP_put_field:
    case ROP_put_field_xfer:
    case ROP_put_field_cn:
    case ROP_put_field2:
    case ROP_put_field3:
    case ROP_define_field:
    case ROP_object_fill:
    case ROP_put_private:
    case ROP_put_element:
    case ROP_put_element_xfer:
    case ROP_define_element:
    case ROP_define_method:
    case ROP_define_method_computed:
    case ROP_set_proto:
    case ROP_add_brand:
    case ROP_copy_props:
        return js_quiet_may_write(ctx, QUIET_REG(1));
    case ROP_define_private:
    case ROP_put_super_value:
    case ROP_delete:
        return js_quiet_may_write(ctx, QUIET_REG(3));
    case ROP_iter_next:
        return js_quiet_may_advance(ctx, QUIET_REG(1));
    case ROP_iterator_next:
        return js_quiet_may_advance(ctx, QUIET_REG(9));
    }
#undef QUIET_REG
    return true;
}
#else
/* The stack VM does not look at single instructions: a function that writes to objects or captured variables is refused. */
static bool js_quiet_code(JSContext *ctx, const JSFunctionBytecode *b, JSValueConst self, bool construct)
{
    int pos = 0;

    if (ctx->rt->debug_quiet->making)
        return true;
    if (ctx->rt->debug_quiet->stopped)
        return js_quiet_stop(ctx);
    if (b->quiet)
        return js_quiet_may_enter(ctx, b, self, construct, js_quiet_caller(ctx->rt));
    while (pos < b->byte_code_len) {
        const int op = b->byte_code_buf[pos];

        switch (op) {
        case OP_put_var:
        case OP_put_var_init:
        case OP_define_var:
        case OP_check_define_var:
        case OP_define_func:
        case OP_put_field:
        case OP_put_field_ic:
        case OP_put_private_field:
        case OP_put_array_el:
        case OP_put_el_recv:
        case OP_put_super_value:
        case OP_put_ref_value:
        case OP_delete:
        case OP_delete_var:
        case OP_with_put_var:
        case OP_with_delete_var:
        case OP_import:
        case OP_await:
        case OP_yield:
        case OP_yield_star:
        case OP_async_yield_star:
        case OP_put_var_ref:
        case OP_set_var_ref:
        case OP_put_var_ref_check:
        case OP_put_var_ref_check_init:
        case OP_put_var_ref0:
        case OP_set_var_ref0:
            return js_quiet_stop(ctx);
        }
        pos += short_opcode_info(op).size;
    }
    return true;
}
#endif

/* Puts what is on the list `from` behind what is on `to`. */
static void js_quiet_move(struct list_head *to, struct list_head *from)
{
    if (!list_empty(from)) {
        to->prev->next = from->next;
        from->next->prev = to->prev;
        from->prev->next = to;
        to->prev = from->prev;
        init_list_head(from);
    }
}

static bool js_quiet_keep_matches(JSRuntime *rt, JSQuiet *q)
{
    struct list_head *el;
    int n = 0;

    list_for_each(el, &rt->context_list)
        n++;
    q->matches = insp_calloc(n + 1, sizeof(*q->matches));
    if (q->matches == NULL)
        return false;
    list_for_each(el, &rt->context_list) {
        JSContext *ctx = list_entry(el, JSContext, link);
        struct JSQuietMatch *m = &q->matches[q->nmatches++];

        m->ctx = JS_DupContext(ctx);
        m->valid = ctx->re_legacy_valid;
        m->n = ctx->re_legacy_n;
        m->input = js_dup(ctx->re_input);
        m->subject = js_dup(ctx->re_subject);
        memcpy(m->cap, ctx->re_legacy_cap, sizeof(m->cap));
        memcpy(m->last, ctx->re_legacy_last, sizeof(m->last));
    }
    return true;
}

static void js_quiet_put_matches(JSQuiet *q)
{
    for (int i = 0; i < q->nmatches; i++) {
        struct JSQuietMatch *m = &q->matches[i];
        JSContext *ctx = m->ctx;

        JS_FreeValue(ctx, ctx->re_input);
        JS_FreeValue(ctx, ctx->re_subject);
        ctx->re_legacy_valid = m->valid;
        ctx->re_legacy_n = m->n;
        ctx->re_input = m->input;
        ctx->re_subject = m->subject;
        memcpy(ctx->re_legacy_cap, m->cap, sizeof(m->cap));
        memcpy(ctx->re_legacy_last, m->last, sizeof(m->last));
        JS_FreeContext(ctx);
    }
    insp_free(q->matches);
}

static bool js_quiet_begin(JSRuntime *rt)
{
    JSQuiet *q;
    int i;

    if (rt->debug_quiet != NULL)
        return false;
    if (rt->debug_quiet_nfns == 0)
        js_quiet_functions(rt);
    q = insp_calloc(1, sizeof(*q));
    if (q == NULL)
        return false;
    q->calls = insp_calloc(rt->class_count, sizeof(*q->calls));
    if (q->calls == NULL || !js_quiet_keep_matches(rt, q)) {
        insp_free(q->calls);
        insp_free(q);
        return false;
    }
    /* The old objects are known by the lists they are on. A collection in pieces takes them off, and puts one back when somebody uses it: that one would
       look new. None begins while collections are held off. */
    js_gc_settle(rt);
    q->ncalls = rt->class_count;
    for (i = 0; i < q->ncalls; i++)
        if ((q->calls[i] = rt->class_array[i].call) != NULL)
            rt->class_array[i].call = js_quiet_call;
    init_list_head(&q->old);
    js_quiet_move(&q->old, &rt->gc_obj_list);
    init_list_head(&q->old_zero);
    js_quiet_move(&q->old_zero, &rt->gc_zero_ref_count_list);
#if QJS_DRC
    q->nzero = rt->zct_nobj;
    rt->zct_nobj = 0;
#endif
#if QJS_REGVM
    if (rt->nursery != NULL)
        for (i = 0; i < Y_NCLS; i++) {
            YCls *k = &rt->nursery->cls[i];

            q->cells[i].bump = k->bump;
            q->cells[i].end = k->end;
            k->end = (uint8_t *)((uintptr_t)k->bump - 1);     /* a class that was never used has cells of size 0, and `bump` is no address */
        }
#endif
    rt->aot_gc_hold++;
    rt->debug_quiet = q;
    rt->debug_quiet_frame = rt->current_stack_frame;
    return true;
}

static bool js_quiet_end(JSRuntime *rt)
{
    JSQuiet *q = rt->debug_quiet;
    bool stopped;
    int i;

    if (q == NULL)
        return false;
    stopped = q->stopped;
    rt->debug_quiet = NULL;
    rt->aot_gc_hold--;
#if QJS_REGVM
    if (rt->nursery != NULL)
        for (i = 0; i < Y_NCLS; i++) {
            YCls *k = &rt->nursery->cls[i];

            if (k->bump == q->cells[i].bump && k->end == (uint8_t *)((uintptr_t)k->bump - 1))
                k->end = q->cells[i].end;
        }
#endif
    /* the new objects come after the old ones, as they would */
    js_quiet_move(&q->old, &rt->gc_obj_list);
    js_quiet_move(&rt->gc_obj_list, &q->old);
    js_quiet_move(&q->old_zero, &rt->gc_zero_ref_count_list);
    js_quiet_move(&rt->gc_zero_ref_count_list, &q->old_zero);
#if QJS_DRC
    rt->zct_nobj += q->nzero;
#endif
    for (i = 0; i < q->ncalls; i++)
        if (q->calls[i] != NULL)
            rt->class_array[i].call = q->calls[i];
    js_quiet_put_matches(q);
    insp_free(q->calls);
    insp_free(q->late.tab);
    insp_free(q->made.tab);
    insp_free(q);
    return stopped;
}

static void js_quiet_free(JSRuntime *rt)
{
    insp_free(rt->debug_quiet_fns);
    insp_free(rt->debug_quiet_own);
    rt->debug_quiet_fns = rt->debug_quiet_own = NULL;
}

bool JS_SetDebugSideEffects(JSRuntime *rt, bool allowed)
{
    return allowed ? js_quiet_end(rt) : js_quiet_begin(rt);
}

static void js_quiet_mark(JSFunctionBytecode *b)
{
    if (b->quiet)
        return;
    b->quiet = JS_QUIET_CODE;
    js_quiet_mark_inner(b);
}

static void js_quiet_mark_inner(JSFunctionBytecode *b)
{
    int i;

    if (b->cpool == NULL)
        return;
    for (i = 0; i < b->cpool_count; i++)
        if (JS_VALUE_GET_TAG(b->cpool[i]) == JS_TAG_FUNCTION_BYTECODE)
            js_quiet_mark(JS_VALUE_GET_PTR(b->cpool[i]));
}

void JS_SetQuietFunction(JSContext *ctx, JSValueConst func, JSQuietKind kind)
{
    JSRuntime *rt = ctx->rt;
    JSFunctionBytecode *b = JS_VALUE_GET_TAG(func) == JS_TAG_FUNCTION_BYTECODE ? JS_VALUE_GET_PTR(func) : js_quiet_bc(func);
    JSQuietFn fn = { NULL, 0, kind }, *v;
    const JSObject *p;
    int i;

    if (b != NULL) {
        if (kind == JS_QUIET_CODE)
            js_quiet_mark(b);
        else if (b->quiet && kind != JS_QUIET_MAKE)
            b->quiet = kind;
        return;
    }
    if (JS_VALUE_GET_TAG(func) != JS_TAG_OBJECT || kind == JS_QUIET_CODE)
        return;
    p = JS_VALUE_GET_OBJ(func);
    if (p->class_id == JS_CLASS_C_FUNCTION) {
        fn.func = (void *)p->u.cfunc.c_function.generic;
        fn.magic = p->u.cfunc.magic;
    } else if (p->class_id == JS_CLASS_C_FUNCTION_DATA && kind != JS_QUIET_MAKE) {
        fn.func = (void *)p->u.c_function_data_record->func;
        fn.magic = p->u.c_function_data_record->magic;
    } else {
        return;
    }
    for (i = 0; i < rt->debug_quiet_nown; i++)
        if (js_quiet_fn_cmp(&fn, &rt->debug_quiet_own[i]) == 0)
            return;
    v = insp_calloc(i + 1, sizeof(*v));
    if (v == NULL)
        return;
    if (i != 0)
        memcpy(v, rt->debug_quiet_own, i * sizeof(*v));
    v[i] = fn;
    insp_free(rt->debug_quiet_own);
    rt->debug_quiet_own = v;
    rt->debug_quiet_nown = i + 1;
}

void JS_SetDebugCodegen(JSRuntime *rt, bool on)
{
    rt->debug_codegen += on ? 1 : -1;
}

void JS_SetDebugQuietFilter(JSRuntime *rt, JSDebugQuietFunc *cb, void *opaque)
{
    rt->debug_quiet_ask = cb;
    rt->debug_quiet_opaque = opaque;
}
#endif /* JS_ENABLE_DEBUGGER */
