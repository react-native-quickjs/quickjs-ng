/*
 * The embedding interface (quickjs-embed.h). Included at the end of quickjs.c, so it sees every struct. What it needs in the engine's own code is
 * there under QJS_EMBED.
 */

#if QJS_HEAD8
_Static_assert(offsetof(JSShape, class_id) == QJS_SHAPE_CLASS_ID_OFFSET && JS_HEAD_SHAPE == 0x0fffffe0u && offsetof(JSObjHead, rc) == 4, "and of its shape");
#elif QJS_SHAPE32
_Static_assert(offsetof(JSShape, class_id) == QJS_SHAPE_CLASS_ID_OFFSET && offsetof(JSObject, shape_) == 4, "quickjs-embed.h reads the class from the shape");
#else
_Static_assert(offsetof(JSObject, class_id_) == QJS_OBJECT_CLASS_ID_OFFSET, "quickjs-embed.h says where the class is");
#endif
_Static_assert(offsetof(JSObject, u) == QJS_OBJECT_DATA_OFFSET &&
               sizeof(JSObject) == QJS_OBJECT_SIZE, "quickjs-embed.h says where the parts of an object are");
_Static_assert(offsetof(JSMallocBlockHeader, user_data) - offsetof(JSMallocBlockHeader, ref_count) == 4 && (!QJS_NAN_BOXING64 || (JS_TAG_OBJECT == 0 && JS_TAG_INT == 7)),
               "quickjs-embed.h reads values and their counts");
_Static_assert(offsetof(JSString, hash_next) == 8 && offsetof(JSString, atom_index) == 12 + 4 * (sizeof(void *) == 8) && JS_ATOM_TYPE_SYMBOL == 3, "quickjs-embed.h reads the atom of a string");

/* ---- the state that host and engine share ---- */

#define JS_OWN_SLOTS 65536 /* what a runtime without a state of the host has */

static js_once_t js_embed_once = JS_ONCE_INIT;
static js_mutex_t js_embed_mutex; /* for the requests of other threads */

static void js_embed_once_init(void)
{
    js_mutex_init(&js_embed_mutex);
}

/* Its address names the thread. */
static _Thread_local char js_thread_mark;

static void js_embed_init(JSRuntime *rt)
{
    JSEmbedRT *e = &rt->embed;

    e->owner = &js_thread_mark;
    js_once(&js_embed_once, js_embed_once_init);
    e->own.rt = rt;
    e->hs = &e->own;
    init_list_head(&e->scripts);
    init_list_head(&e->queues);
    e->continuation = JS_UNDEFINED;
    e->thrown = JS_UNINITIALIZED;
    e->requests_end = &e->requests;
    js_random_bytes(&e->hash_seed, sizeof(e->hash_seed));
}

void JS_SetHostState(JSRuntime *rt, QJSHostState *hs)
{
    rt->embed.hs = hs != NULL ? hs : &rt->embed.own;
    rt->embed.hs->rt = rt;
}

QJSHostState *JS_GetHostState(JSRuntime *rt)
{
    return rt->embed.hs;
}

JSValue *JS_GetContextHostSlot(JSContext *ctx)
{
    return &ctx->host_value;
}

void JS_SetContextHostValue(JSContext *ctx, JSValue v)
{
    set_value(ctx, &ctx->host_value, v);
}

void JS_CountReachedZero(JSRuntime *rt, JSValue v)
{
#if QJS_HEAD8
    if (js_rc_left(JS_VALUE_GET_PTR(v)))
        return;
#endif
    js_free_value_rt(rt, v);
}

/* What a call into the host changes in the state. */
typedef struct JSHostSaved {
    JSContext *ctx;
    JSValue *ctx_slot, *top;
    void *native_frame;
} JSHostSaved;

static inline void js_host_enter(JSContext *ctx, JSHostSaved *s)
{
    QJSHostState *hs = ctx->rt->embed.hs;

    s->ctx = hs->ctx;
    s->ctx_slot = hs->ctx_slot;
    s->top = hs->top;
    s->native_frame = hs->native_frame;
    hs->ctx = ctx;
    hs->ctx_slot = &ctx->host_value;
    hs->native_frame = s;
}

static inline void js_host_leave(JSContext *ctx, const JSHostSaved *s)
{
    QJSHostState *hs = ctx->rt->embed.hs;

    hs->ctx = s->ctx;
    hs->ctx_slot = s->ctx_slot;
    hs->top = s->top;
    hs->native_frame = s->native_frame;
}

/* Room for `n` slots above those in use, NULL with an exception if there is none. The caller moves `top` once they hold values. */
static inline JSValue *js_host_slots(JSContext *ctx, size_t n)
{
    QJSHostState *hs = ctx->rt->embed.hs;

    if (unlikely(hs->base == NULL)) {
        /* the runtime's own; the system gives memory for them as they are used */
        hs->base = hs->top = js_table_malloc(ctx->rt, JS_OWN_SLOTS * sizeof(JSValue));
        if (hs->base == NULL) {
            JS_ThrowOutOfMemory(ctx);
            return NULL;
        }
        hs->limit = hs->base + JS_OWN_SLOTS;
    }
    if (unlikely(hs->limit != NULL && (size_t)(hs->limit - hs->top) < n)) {
        JS_ThrowStackOverflow(ctx);
        return NULL;
    }
    return hs->top;
}

/* The context's exception decides: a host function or hook leaves one, or none. While a termination is raised there always is one. */
static inline bool js_host_failed(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;

    if (unlikely(rt->embed.attention & JS_ATT_TERMINATING) && !JS_HasException(ctx))
        JS_ThrowInterrupted(ctx);
    return JS_HasException(ctx);
}

/* ---- host objects ---- */

#define JS_HOST_INFO_FIELDS(w) ((unsigned)((w) & 0xff))

static inline bool js_is_host_class(unsigned id)
{
    return id == JS_CLASS_HOST || id == JS_CLASS_HOST_EXOTIC || id == JS_CLASS_HOST_CALLABLE || id == JS_CLASS_HOST_CALLABLE_EXOTIC;
}

static inline JSObject *js_host_object_of(JSValueConst v)
{
    JSObject *p = JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(v) : NULL;

    return p != NULL && js_is_host_class(JS_CLASS(p)) ? p : NULL;
}

static inline JSValue *js_host_field(JSObject *p, unsigned i)
{
    return (JSValue *)&p->u.host_data[1] + i;
}

/* Behind the fields. */
static inline const QJSHostTemplate **js_host_template_slot(JSObject *p)
{
    unsigned n = JS_HOST_INFO_FIELDS(p->u.host_data[0]);

    return (const QJSHostTemplate **)js_host_field(p, n > 2 ? n : 2);
}

static inline uint64_t *js_host_value_bits(JSObject *p)
{
    /* a word behind the start of the template, which can be shorter than one */
    return (uint64_t *)js_host_template_slot(p) + 1;
}

static inline bool js_host_field_counted(JSObject *p, unsigned i)
{
    if (JS_HOST_INFO_FIELDS(p->u.host_data[0]) > 8)
        return js_host_value_bits(p)[i / 64] >> (i % 64) & 1;
    return p->u.host_data[0] >> (8 + i) & 1;
}

static void js_host_set_counted(JSObject *p, unsigned i, bool counted)
{
    uint64_t *w = &p->u.host_data[0];

    if (i < 8)
        *w = (*w & ~((uint64_t)1 << (8 + i))) | (uint64_t)counted << (8 + i);
    if (JS_HOST_INFO_FIELDS(*w) > 8) {
        w = &js_host_value_bits(p)[i / 64];
        *w = (*w & ~((uint64_t)1 << (i % 64))) | (uint64_t)counted << (i % 64);
    }
}

/* What js_free_rt frees for a function's `u` is not touched: free_object clears three words of it. */
static void js_host_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    unsigned i, n;

    if (rt->embed.hooks && rt->embed.hooks->finalize)
        rt->embed.hooks->finalize(rt, val, JS_CLASS(p));
    if (JS_CLASS(p) == JS_CLASS_HOST_DATA)
        return;
    n = JS_HOST_INFO_FIELDS(p->u.host_data[0]);
    for (i = 0; i < n; i++)
        if (js_host_field_counted(p, i))
            JS_FreeValueRT(rt, *js_host_field(p, i));
}

static void js_host_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    unsigned i, n;

    if (rt->embed.hooks && rt->embed.hooks->mark)
        rt->embed.hooks->mark(rt, val, JS_CLASS(p), mark_func);
    if (JS_CLASS(p) == JS_CLASS_HOST_DATA)
        return;
    n = JS_HOST_INFO_FIELDS(p->u.host_data[0]);
    for (i = 0; i < n; i++)
        if (js_host_field_counted(p, i))
            JS_MarkValue(rt, *js_host_field(p, i), mark_func);
}

void JS_SetHostHooks(JSRuntime *rt, const QJSHostHooks *hooks)
{
    rt->embed.hooks = hooks;
}

/* The words of a host object with `n` fields: the info, at least two fields, the template and, for many, the value bits */
static inline unsigned js_host_words(unsigned n)
{
    return 2 + (n > 2 ? n : 2) * (sizeof(JSValue) / sizeof(uint64_t)) + (n > 8 ? (n + 63) / 64 : 0);
}

/* An object of a class of the host with `words` words of class data and room for the first properties in one block. */
static JSObject *js_new_host_block(JSContext *ctx, JSClassID class_id, unsigned words, JSValueConst proto, bool own_shape)
{
    JSObject *p, *po = object_or_null(proto);
    size_t body = offsetof(JSObject, u) + words * sizeof(uint64_t);
    JSShape *sh;

    if (body < sizeof(JSObject))
        body = sizeof(JSObject);
    /* objects with hooks do not share shapes: what is known of a shape would not be true of them */
    if (own_shape)
        sh = js_new_shape_body(ctx, po, JS_PROP_INITIAL_HASH_SIZE, JS_PROP_INITIAL_SIZE, class_id, body);
    else if ((sh = find_hashed_shape_body(ctx->rt, po, class_id, body)) != NULL)
        sh = js_dup_shape(sh);
    else
        sh = js_new_shape3(ctx, po, JS_PROP_INITIAL_HASH_SIZE, JS_PROP_INITIAL_SIZE, class_id, body);
    if (!sh)
        return NULL;
    js_trigger_gc(ctx->rt, body);
    p = js_obj_malloc(ctx, body + sh->room * sizeof(JSProperty));
    if (!p) {
        js_free_shape(ctx->rt, sh);
        return NULL;
    }
    memset(p, 0, body + sh->room * sizeof(JSProperty));
    JS_HEAD_CLEAR(p);
    JS_SET_CLASS(p, class_id);
    JS_SET_EXTENSIBLE(p, 1);
    JS_SET_ARR_KIND(p, JS_ARR_KIND_GENERIC);
    JS_SET_ROOM(p, sh->room);
    JS_SET_SHAPE(p, sh);
    JS_REF_COUNT(p) = 1;
    add_gc_object(ctx->rt, GC_HDR(p), JS_GC_OBJ_TYPE_JS_OBJECT);
    return p;
}

JSValue JS_NewHostObject(JSContext *ctx, const QJSHostTemplate *t, JSValueConst proto)
{
    unsigned n = (unsigned)t->n_fields, i, more = n > 2 ? n - 2 : 0;
    bool exotic = t->interceptors != NULL;
    JSObject *p;

    if (t->n_fields < 0 || n > 255)
        return JS_ThrowRangeError(ctx, "too many internal fields");
    p = js_new_host_block(ctx, t->call != NULL ? exotic ? JS_CLASS_HOST_CALLABLE_EXOTIC : JS_CLASS_HOST_CALLABLE : exotic ? JS_CLASS_HOST_EXOTIC : JS_CLASS_HOST,
                          js_host_words(n), proto, exotic);
    if (!p)
        return JS_EXCEPTION;
    JO_W(p)->is_exotic = exotic;
    JS_SET_CTOR(p, t->call != NULL);
    p->u.host_data[0] = n;
    for (i = 0; i < 2 + more; i++)
        *js_host_field(p, i) = JS_UNDEFINED;
    *js_host_template_slot(p) = t;
    return JS_MKPTR(JS_TAG_OBJECT, p);
}

JSValue JS_NewHostData(JSContext *ctx, void *payload, JSValueConst proto)
{
    JSObject *p = js_new_host_block(ctx, JS_CLASS_HOST_DATA, 3, proto, false);

    if (!p)
        return JS_EXCEPTION;
    p->u.opaque = payload;
    return JS_MKPTR(JS_TAG_OBJECT, p);
}

static void js_host_put_field(JSContext *ctx, JSValueConst obj, int i, JSValue v, bool counted)
{
    JSObject *p = js_host_object_of(obj);
    JSValue old;

    if (p == NULL || i < 0 || (unsigned)i >= JS_HOST_INFO_FIELDS(p->u.host_data[0])) {
        if (counted)
            JS_FreeValue(ctx, v);
        return;
    }
    old = js_host_field_counted(p, i) ? *js_host_field(p, i) : JS_UNDEFINED;
    *js_host_field(p, i) = v;
    js_host_set_counted(p, i, counted);
    JS_FreeValue(ctx, old);
}

void JS_SetHostFieldValue(JSContext *ctx, JSValueConst obj, int i, JSValue v)
{
    js_host_put_field(ctx, obj, i, v, JS_VALUE_HAS_REF_COUNT(v));
}

void JS_SetHostFieldPointer(JSContext *ctx, JSValueConst obj, int i, void *ptr)
{
    #if QJS_NAN_BOXING64
    js_host_put_field(ctx, obj, i, (JSValue)(uintptr_t)ptr, false);
#else
    js_host_put_field(ctx, obj, i, JS_MKPTR(JS_TAG_UNDEFINED, ptr), false);
#endif
}

/* Whether the host object `p` was made from the template `t` or one that inherits from it. */
static inline bool js_host_made_from(JSObject *p, const QJSHostTemplate *t)
{
    const QJSHostTemplate *t1 = *js_host_template_slot(p);

    return t1 == t || (t1->depth >= t->depth && t1->chain != NULL && t1->chain[t->depth] == t);
}

/* ---- host functions ---- */

static void js_host_function_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);

    if (p->u.host_fn.owner)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, p->u.host_fn.owner));
    if (p->u.host_fn.realm)
        js_release_context(p->u.host_fn.realm);
}

static void js_host_function_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);

    if (p->u.host_fn.owner)
        mark_func(rt, GC_HDR(p->u.host_fn.owner));
    if (p->u.host_fn.realm)
        mark_func(rt, GC_HDR(p->u.host_fn.realm));
}

/* The prototype for an object that `new` makes with a host function. */
static JSValue js_host_new_proto(JSContext *ctx, JSValueConst new_target)
{
    JSValue proto = JS_GetProperty(ctx, new_target, JS_ATOM_prototype);
    JSContext *realm;

    if (JS_IsException(proto) || JS_IsObject(proto))
        return proto;
    JS_FreeValue(ctx, proto);
    realm = JS_GetFunctionRealm(ctx, new_target);
    if (!realm)
        return JS_EXCEPTION;
    return js_dup(realm->class_proto[JS_CLASS_OBJECT]);
}

/* Calls fn->cb. The arguments may be in the host's slots already, behind room for three more; else they are copied there. */
static JSValue js_host_call(JSContext *ctx, JSContext *realm, const QJSHostFn *fn, JSValueConst func_obj, JSValueConst this_obj, JSValueConst new_target,
                            int argc, JSValueConst *argv, bool in_place)
{
    JSRuntime *rt = ctx->rt;
    QJSHostState *hs = rt->embed.hs;
    JSStackFrame sf_s, *sf = &sf_s;
    JSHostSaved saved;
    QJSHostCall info;
    JSValue *slots, *args, ret;
    bool is_new = !JS_IsUndefined(new_target) && fn->instance != NULL;
    int i;

    if (js_check_stack_overflow(rt, 0))
        return JS_ThrowStackOverflow(ctx);
    if (unlikely(rt->embed.attention & JS_ATT_TERMINATING)) {
        JS_ThrowInterrupted(ctx);
        return JS_EXCEPTION;
    }
    slots = js_host_slots(ctx, (size_t)argc + 3);
    if (!slots)
        return JS_EXCEPTION;

    sf->prev_frame = rt->current_stack_frame;
    REGVM_ENTER_FRAME(rt, sf);
    REGVM_SET_ROOT(sf, NULL, 0);
    rt->current_stack_frame = sf;
    sf->is_strict_mode = false;
    sf->is_constructor = !JS_IsUndefined(new_target);
    sf->cur_func = unsafe_unconst(func_obj);
    sf->arg_count = argc;
    sf->arg_buf = (JSValue *)argv;

    js_host_enter(realm, &saved);
    slots[0] = JS_UNDEFINED;
    slots[1] = unsafe_unconst(new_target);
    if (in_place) {
        args = (JSValue *)argv;
        hs->top = slots + 2;
    } else {
        slots[2] = unsafe_unconst(this_obj);
        args = slots + 3;
        for (i = 0; i < argc; i++)
            args[i] = unsafe_unconst(argv[i]);
        hs->top = args + argc;
    }
    if (unlikely(rt->embed.before_call != NULL)) {
        QJSBeforeHostCall *hook = rt->embed.before_call;

        rt->embed.before_call = NULL;
        hook(rt);
    }
    ret = JS_UNDEFINED;
    if (is_new) {
        JSValue obj;

        if (fn->instantiate) {
            obj = fn->instantiate(realm, fn, new_target);
        } else {
            JSValue proto = js_host_new_proto(realm, new_target);

            obj = JS_IsException(proto) ? proto : JS_NewHostObject(realm, fn->instance, proto);
            JS_FreeValue(ctx, proto);
        }
        if (JS_IsException(obj)) {
            js_host_failed(realm);
            ret = JS_EXCEPTION;
            goto done;
        }
        /* the slot keeps it, without a count */
        args[-1] = obj;
        qjs_uncount(rt, obj);
    } else if (JS_IsUndefined(new_target)) {
        JSValueConst t = args[-1];

        if (unlikely(JS_VALUE_GET_TAG(t) != JS_TAG_OBJECT)) {
            /* as for a function in sloppy mode */
            if (JS_IsUndefined(t) || JS_IsNull(t)) {
                args[-1] = realm->global_obj;
            } else {
                JSValue obj = JS_ToObject(realm, t);

                if (JS_IsException(obj)) {
                    ret = JS_EXCEPTION;
                    goto done;
                }
                args[-1] = obj;
                qjs_uncount(rt, obj);
            }
        }
        if (fn->receiver != NULL) {
            JSObject *p = js_host_object_of(args[-1]);

            if (p == NULL || !js_host_made_from(p, fn->receiver)) {
                ret = JS_ThrowTypeError(realm, "Illegal invocation");
                goto done;
            }
        }
    }
    if (likely(fn->cb != NULL)) {
        info.implicit = slots;
        info.argv = args;
        info.argc = argc;
        info.host_state = hs;
        info.data = (JSValue *)&fn->data;
        fn->cb(&info);
        /* a callback that stops the program (process.exit() in a worker) is the last thing that runs */
        if (unlikely(JS_RELAXED_LOAD(rt->embed.attention) & JS_ATT_TERMINATE) && !JS_HasException(realm))
            js_embed_attention(realm);
        if (unlikely(js_host_failed(realm))) {
            ret = JS_EXCEPTION;
            goto done;
        }
    }
    ret = js_dup(is_new && !JS_IsObject(slots[0]) ? args[-1] : slots[0]);
done:
    js_host_leave(realm, &saved);
    REGVM_LEAVE_FRAME(rt, sf);
    rt->current_stack_frame = sf->prev_frame;
    return ret;
}

/* JSClassCall */
static JSValue js_call_host_function(JSContext *ctx, JSValueConst func_obj, JSValueConst this_obj, int argc, JSValueConst *argv, int flags)
{
    JSObject *p = JS_VALUE_GET_OBJ(func_obj);
    bool is_new = (flags & JS_CALL_FLAG_CONSTRUCTOR) != 0;

    /* of a construction, `this_obj` is new.target */
    return js_host_call(ctx, p->u.host_fn.realm, p->u.host_fn.fn, func_obj, is_new ? JS_UNDEFINED : this_obj, is_new ? this_obj : JS_UNDEFINED, argc, argv, false);
}

/* JSClassCall of an object that the host made callable: it is `this` itself. */
static JSValue js_call_host_object(JSContext *ctx, JSValueConst func_obj, JSValueConst this_obj, int argc, JSValueConst *argv, int flags)
{
    const QJSHostFn *fn = (*js_host_template_slot(JS_VALUE_GET_OBJ(func_obj)))->call;

    return js_host_call(ctx, ctx, fn, func_obj, func_obj, flags & JS_CALL_FLAG_CONSTRUCTOR ? this_obj : JS_UNDEFINED, argc, argv, false);
}

JSValue JS_NewHostFunction(JSContext *ctx, const QJSHostFn *fn, JSValueConst owner, JSAtom name, int length)
{
    JSObject *p = js_new_host_block(ctx, JS_CLASS_HOST_FUNCTION, 3, ctx->function_proto, false);
    JSValue f;

    if (!p)
        return JS_EXCEPTION;
    p->u.host_fn.realm = JS_DupContext(ctx);
    p->u.host_fn.fn = fn;
    p->u.host_fn.owner = JS_IsObject(owner) ? JS_VALUE_GET_OBJ(js_dup(owner)) : NULL;
    JS_SET_CTOR(p, fn->instance != NULL);
    f = JS_MKPTR(JS_TAG_OBJECT, p);
    if (js_function_set_properties(ctx, f, name, length)) {
        JS_FreeValue(ctx, f);
        return JS_EXCEPTION;
    }
    return f;
}

/* Whether JS may start: not while a termination is raised, and the host's requests come first. */
static inline int js_embed_may_run(JSContext *ctx)
{
    return unlikely(JS_RELAXED_LOAD(ctx->rt->embed.attention) != 0) ? js_embed_attention(ctx) : 0;
}

/* Whether a script may be compiled or linked, which runs no JS: a termination that was only asked for waits for the next call, as in V8. */
static inline int js_embed_may_compile(JSContext *ctx)
{
    return unlikely((JS_RELAXED_LOAD(ctx->rt->embed.attention) & JS_ATT_TERMINATING) != 0) ? js_embed_attention(ctx) : 0;
}

JSValue JS_CallFromHost(JSContext *ctx, JSValueConst func, int argc, JSValue *argv)
{
    JSObject *p = JS_VALUE_GET_TAG(func) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(func) : NULL;

    if (js_embed_may_run(ctx))
        return JS_EXCEPTION;
    if (p != NULL && JS_CLASS(p) == JS_CLASS_HOST_FUNCTION) {
        QJSHostState *hs = ctx->rt->embed.hs;
        bool in_place = argv > hs->base && argv + argc <= hs->top;

        return js_host_call(ctx, p->u.host_fn.realm, p->u.host_fn.fn, func, argv[-1], JS_UNDEFINED, argc, vc(argv), in_place);
    }
    return JS_Call(ctx, func, argv[-1], argc, vc(argv));
}

JSValue JS_ConstructFromHost(JSContext *ctx, JSValueConst func, JSValueConst new_target, int argc, JSValue *argv)
{
    JSValue ret;

    if (js_embed_may_run(ctx))
        return JS_EXCEPTION;
    ret = JS_CallConstructorInternal(ctx, func, JS_IsUndefined(new_target) ? func : new_target, argc, vc(argv), JS_CALL_FLAG_COPY_ARGV);
    js_end_job(ctx->rt);
    return ret;
}

/* ---- classes, start and end ---- */

static void js_place_free(JSRuntime *rt, JSThrowPlace *p);

static void js_script_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSScript *s = JS_VALUE_GET_OBJ(val)->u.opaque;

    if (!s)
        return;
    list_del(&s->link);
    JS_FreeValueRT(rt, s->name);
    JS_FreeValueRT(rt, s->source_url);
    JS_FreeValueRT(rt, s->source_map_url);
    JS_FreeValueRT(rt, s->host_data);
    JS_FreeValueRT(rt, s->eval_name);
    js_place_free(rt, &s->eval_place);
    JS_FreeAtomRT(rt, s->filename);
    js_free_source_text(rt, s->text);
    js_free_rt(rt, s->code);
    JS_FreeValueRT(rt, s->import_name);
    while (s->name_count > 0)
        JS_FreeAtomRT(rt, s->names[--s->name_count].name);
    js_free_rt(rt, s->names);
    js_free_rt(rt, s);
}

static void js_script_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JSScript *s = JS_VALUE_GET_OBJ(val)->u.opaque;

    if (!s)
        return;
    JS_MarkValue(rt, s->name, mark_func);
    JS_MarkValue(rt, s->source_map_url, mark_func);
    JS_MarkValue(rt, s->host_data, mark_func);
    if (s->eval_place.bc)
        JS_MarkValue(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, s->eval_place.bc), mark_func);
}

static int js_embed_classes(JSRuntime *rt)
{
    static const JSClassShortDef tab[] = {
        { JS_ATOM_Object, js_script_finalizer, js_script_mark },
        { JS_ATOM_Object, js_host_finalizer, js_host_mark },
        { JS_ATOM_Object, js_host_finalizer, js_host_mark },
        { JS_ATOM_Object, js_host_finalizer, js_host_mark },
        { JS_ATOM_Function, js_host_function_finalizer, js_host_function_mark },
        { JS_ATOM_Function, js_host_finalizer, js_host_mark },
        { JS_ATOM_Function, js_host_finalizer, js_host_mark },
    };

    if (init_class_range(rt, tab, JS_CLASS_SCRIPT, countof(tab)))
        return -1;
    rt->class_array[JS_CLASS_HOST_FUNCTION].call = js_call_host_function;
    rt->class_array[JS_CLASS_HOST_CALLABLE].call = js_call_host_object;
    rt->class_array[JS_CLASS_HOST_CALLABLE_EXOTIC].call = js_call_host_object;
    return 0;
}

/* The runtime ends: everything here that holds a value lets go of it, before the last collection. */
static void js_embed_release(JSRuntime *rt)
{
    JSEmbedRT *e = &rt->embed;
    struct list_head *el, *el1;
    JSInterruptRequest *r;

    e->own.top = e->own.base;
    e->hs = &e->own;
    list_for_each_safe(el, el1, &e->queues) {
        QJSJobQueue *q = list_entry(el, QJSJobQueue, link);

        js_free_job_list(rt, q->first);
        list_del(&q->link);
        js_free_rt(rt, q);
    }
    e->finalizers = NULL;
    JS_FreeValueRT(rt, e->continuation);
    e->continuation = JS_UNDEFINED;
    JS_FreeValueRT(rt, e->thrown);
    js_drop_thrown_sites(rt);
    JS_FreeAtomRT(rt, e->kept_name);
    JS_FreeAtomRT(rt, e->maker_name);
    JS_FreeAtomRT(rt, e->kept_sites);
    e->kept_name = e->maker_name = e->kept_sites = JS_ATOM_NULL;
    e->thrown = JS_UNINITIALIZED;
    js_place_free(rt, &e->thrown_place);
    js_mutex_lock(&js_embed_mutex);
    while ((r = e->requests) != NULL) {
        e->requests = r->next;
        free(r);
    }
    e->requests_end = &e->requests;
    js_mutex_unlock(&js_embed_mutex);
    js_table_free(rt, e->own.base);
    e->own.base = e->own.top = e->own.limit = NULL;
}

static void js_embed_context_gone(JSContext *ctx)
{
    int i;

    JS_FreeValue(ctx, ctx->host_value);
    ctx->host_value = JS_UNDEFINED;
    JS_FreeValue(ctx, ctx->old_globals);
    ctx->old_globals = JS_UNDEFINED;
    for (i = 0; i < 4; i++) {
        JS_FreeValue(ctx, ctx->promise_hooks[i]);
        ctx->promise_hooks[i] = JS_UNDEFINED;
    }
    if (ctx->has_promise_hooks)
        ctx->rt->embed.context_hooks--;
    ctx->has_promise_hooks = false;
    JS_SetContextJobQueue(ctx, NULL);
}

/* ---- weak cells ---- */

/* The cell's object dies: called while its class data is still there. */
static void js_cell_dies(QJSWeakCell *cell)
{
    JSObject *p = JS_VALUE_GET_TAG(cell->value) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(cell->value) : NULL;

    cell->fields[0] = cell->fields[1] = NULL;
    if (p != NULL && (js_is_host_class(JS_CLASS(p)) || JS_CLASS(p) == JS_CLASS_HOST_DATA)) {
        cell->fields[0] = (void *)(uintptr_t)p->u.host_data[JS_CLASS(p) != JS_CLASS_HOST_DATA];
        cell->fields[1] = (void *)(uintptr_t)p->u.host_data[1 + (JS_CLASS(p) != JS_CLASS_HOST_DATA)];
    }
    cell->value = JS_UNINITIALIZED;
    cell->engine[0] = NULL;
}

int JS_WeakCellInit(JSContext *ctx, QJSWeakCell *cell, JSValueConst obj)
{
    JSWeakRefRecord *wr;

    cell->value = JS_UNINITIALIZED;
    cell->fields[0] = cell->fields[1] = NULL;
    cell->engine[0] = cell->engine[1] = NULL;
    if (!is_valid_weakref_target(obj)) {
        /* a symbol of Symbol.for stays as long as the runtime */
        if (JS_IsSymbol(obj)) {
            cell->value = unsafe_unconst(obj);
            js_dup(obj);
            return 0;
        }
        JS_ThrowTypeError(ctx, "not an object or symbol");
        return -1;
    }
    if (weak_reserve(ctx) || (wr = js_malloc(ctx, sizeof(*wr))) == NULL)
        return -1;
    wr->kind = JS_WEAK_REF_KIND_CELL;
    wr->u.cell = cell;
    insert_weakref_record(ctx->rt, obj, wr);
    ctx->rt->embed.has_cells = true;
    cell->value = unsafe_unconst(obj);
    cell->engine[0] = wr;
    return 0;
}

void JS_WeakCellClear(JSRuntime *rt, QJSWeakCell *cell)
{
    JSWeakRefRecord *wr = cell->engine[0];
    JSValue v = cell->value;

    cell->value = JS_UNINITIALIZED;
    if (wr == NULL) {
        if (JS_VALUE_GET_TAG(v) == JS_TAG_SYMBOL)
            JS_FreeValueRT(rt, v);
        return;
    }
    cell->engine[0] = NULL;
    delete_weakref_record(rt, v, wr);
}

void JS_SetDeathHook(JSRuntime *rt, QJSDeathHook *hook)
{
    rt->embed.death = hook;
}

void JS_SetBeforeHostCall(JSRuntime *rt, QJSBeforeHostCall *hook)
{
    rt->embed.before_call = hook;
}

/* ---- memory ---- */

void JS_SetGCHooks(JSRuntime *rt, const QJSGCHooks *hooks)
{
    rt->embed.has_gc_hooks = hooks != NULL;
    if (hooks)
        rt->embed.gc = *hooks;
}

static bool js_embed_gc_begin(JSRuntime *rt)
{
    JSEmbedRT *e = &rt->embed;

    if (!e->has_gc_hooks || e->in_gc_hook || rt->in_free)
        return false;
    if (e->gc.begin) {
        e->in_gc_hook = true;
        e->gc.begin(rt, e->gc.opaque);
        e->in_gc_hook = false;
    }
    return true;
}

static void js_embed_gc_end(JSRuntime *rt)
{
    JSEmbedRT *e = &rt->embed;

    if (e->has_gc_hooks && e->gc.end) {
        e->in_gc_hook = true;
        e->gc.end(rt, e->gc.opaque);
        e->in_gc_hook = false;
    }
}

/* A collection in pieces has ended. The host hears of it where it may run JS. */
static void js_embed_collected(JSRuntime *rt, bool full, uint64_t began, uint64_t cycles)
{
    JSEmbedRT *e = &rt->embed;
    QJSCollected *c = &e->collected;

    if (!e->has_gc_hooks || e->gc.collected == NULL)
        return;
    if (c->count++ == 0 || began < c->began)
        c->began = began;
    c->full |= full;
    c->took += cycles / 3;
    if (!e->in_collected_hook)
        __atomic_or_fetch(&e->attention, JS_ATT_COLLECTED, __ATOMIC_RELEASE);
}

static void js_embed_tell_collected(JSRuntime *rt)
{
    JSEmbedRT *e = &rt->embed;
    QJSCollected c = e->collected;

    __atomic_and_fetch(&e->attention, ~(uint32_t)JS_ATT_COLLECTED, __ATOMIC_ACQ_REL);
    if (e->in_collected_hook)
        return;
    memset(&e->collected, 0, sizeof(e->collected));
    if (c.count == 0 || !e->has_gc_hooks || e->gc.collected == NULL || rt->in_free)
        return;
    e->in_collected_hook = true;
    e->gc.collected(rt, &c, e->gc.opaque);
    e->in_collected_hook = false;
    if (e->collected.count != 0)        /* the hook ran JS, and one has ended meanwhile: the next check tells of it */
        __atomic_or_fetch(&e->attention, JS_ATT_COLLECTED, __ATOMIC_RELEASE);
}

static bool js_embed_limit_moves(JSRuntime *rt, size_t size)
{
    JSEmbedRT *e = &rt->embed;
    size_t limit = rt->malloc_state.malloc_limit, next;

    if (!e->has_gc_hooks || e->gc.near_limit == NULL || e->in_limit_hook || rt->in_free)
        return false;
    e->in_limit_hook = true;
    next = e->gc.near_limit(rt, limit, e->gc.opaque);
    e->in_limit_hook = false;
    if (next <= limit && next != 0)
        return false;
    rt->malloc_state.malloc_limit = next;
    return next == 0 || rt->malloc_state.malloc_size + size <= next - 1;
}

int64_t JS_AdjustExternalMemory(JSRuntime *rt, int64_t change)
{
    /* the collection that is due after so much more allocation comes earlier or later by it */
    size_t *t = &rt->malloc_gc_threshold, now = rt->malloc_state.malloc_size;

    rt->embed.external += change;
    if (change > 0) {
        size_t due = *t > now && *t - now > (size_t)change ? *t - (size_t)change : now;

        if (*t > due) {
            rt->embed.external_taken += *t - due;
            *t = due;
        }
    } else if (*t < SIZE_MAX / 2) {
        /* Only what was taken is given back. Otherwise memory that was announced while the threshold could not come down any further would move it
           away for good, a step with every buffer that is freed. */
        size_t back = (size_t)-change < rt->embed.external_taken ? (size_t)-change : rt->embed.external_taken;

        rt->embed.external_taken -= back;
        *t += back;
        /* what a collection lets go of may go only after it */
        if (rt->embed.external < rt->embed.external_then)
            rt->embed.external_then = rt->embed.external;
    }
    return rt->embed.external;
}

void JS_SetZoneNameHook(JSRuntime *rt, QJSZoneNameHook *hook)
{
    rt->embed.zone_name = hook;
}

void JS_SetGlobalNameHook(JSRuntime *rt, QJSGlobalNameHook *hook)
{
    rt->embed.global_name = hook;
}

void JS_TimeZoneChanged(JSRuntime *rt)
{
    memset(&rt->tz_cache, 0, sizeof(rt->tz_cache));
}

size_t JS_GetBufferBytes(JSRuntime *rt)
{
    return rt->embed.buffer_bytes > 0 ? (size_t)rt->embed.buffer_bytes : 0;
}

void JS_SetHostEndsJobs(JSRuntime *rt, bool host_ends)
{
    rt->host_ends_jobs = host_ends;
}

void JS_EndJob(JSRuntime *rt)
{
    if (rt->kept_count != 0)
        js_release_targets(rt);
}

void JS_ReleaseSpareMemory(JSRuntime *rt)
{
    if (rt->current_stack_frame == NULL && regvm_light_head(rt->regvm_cur) == NULL)
        js_drc_reconcile(rt);
    js_arena_rest(rt);
    y_pool_rest(rt);
#if defined(__GLIBC__)
    malloc_trim(0);
#endif
}

/* ---- other threads ---- */

static void js_embed_wake(JSRuntime *rt, uint32_t why)
{
    __atomic_or_fetch(&rt->embed.attention, why, __ATOMIC_RELEASE);
    js_once(&js_atomics_once, js__atomics_init);
    js_mutex_lock(&js_atomics_mutex);
    if (rt->embed.waiter != NULL)
        js_cond_signal(&rt->embed.waiter->cond);
    js_mutex_unlock(&js_atomics_mutex);
}

void JS_RequestInterrupt(JSRuntime *rt, void (*fn)(JSContext *ctx, void *opaque), void *opaque)
{
    JSInterruptRequest *r = malloc(sizeof(*r));

    if (!r)
        return;
    r->next = NULL;
    r->fn = fn;
    r->opaque = opaque;
    js_mutex_lock(&js_embed_mutex);
    *rt->embed.requests_end = r;
    rt->embed.requests_end = &r->next;
    js_mutex_unlock(&js_embed_mutex);
    js_embed_wake(rt, JS_ATT_REQUESTS);
}

void JS_TerminateExecution(JSRuntime *rt)
{
    js_embed_wake(rt, JS_ATT_TERMINATE);
}

bool JS_IsTerminating(JSRuntime *rt)
{
    return (JS_RELAXED_LOAD(rt->embed.attention) & JS_ATT_TERMINATING) != 0;
}

void JS_EndTermination(JSRuntime *rt)
{
    uint32_t was = __atomic_fetch_and(&rt->embed.attention, ~(uint32_t)JS_ATT_TERMINATING, __ATOMIC_ACQ_REL);

    if ((was & JS_ATT_TERMINATING) && JS_IsUncatchableError(rt->current_exception)) {
        JS_FreeValueRT(rt, rt->current_exception);
        rt->current_exception = JS_UNINITIALIZED;
    }
}

void JS_CancelTerminate(JSRuntime *rt)
{
    __atomic_and_fetch(&rt->embed.attention, ~(uint32_t)JS_ATT_TERMINATE, __ATOMIC_ACQ_REL);
    if (rt->embed.owner == &js_thread_mark)
        JS_EndTermination(rt);
}

/* On the runtime's thread: the termination that was asked for is raised. */
static void js_embed_raise(JSRuntime *rt)
{
    __atomic_or_fetch(&rt->embed.attention, JS_ATT_TERMINATING, __ATOMIC_ACQ_REL);
    __atomic_and_fetch(&rt->embed.attention, ~(uint32_t)JS_ATT_TERMINATE, __ATOMIC_ACQ_REL);
}

/* On the runtime's thread, when `attention` says something: calls what was asked for, and raises a termination. -1: there is an exception. */
static __attribute__((noinline)) int js_embed_attention(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    JSEmbedRT *e = &rt->embed;
    JSInterruptRequest *r, *next;
    uint32_t a = __atomic_load_n(&e->attention, __ATOMIC_ACQUIRE);

    if (a & JS_ATT_REQUESTS) {
        JSHostSaved saved;

        __atomic_and_fetch(&e->attention, ~(uint32_t)JS_ATT_REQUESTS, __ATOMIC_ACQ_REL);
        js_mutex_lock(&js_embed_mutex);
        r = e->requests;
        e->requests = NULL;
        e->requests_end = &e->requests;
        js_mutex_unlock(&js_embed_mutex);
        for (; r != NULL; r = next) {
            next = r->next;
            js_host_enter(ctx, &saved);
            r->fn(ctx, r->opaque);
            js_host_leave(ctx, &saved);
            free(r);
        }
        a = __atomic_load_n(&e->attention, __ATOMIC_ACQUIRE);
    }
    if (a & JS_ATT_COLLECTED) {
        JSHostSaved saved;

        js_host_enter(ctx, &saved);
        js_embed_tell_collected(rt);
        js_host_leave(ctx, &saved);
        a = __atomic_load_n(&e->attention, __ATOMIC_ACQUIRE);
    }
    if (a & JS_ATT_TERMINATE) {
        js_embed_raise(rt);
        a |= JS_ATT_TERMINATING;
    }
    if (a & JS_ATT_TERMINATING)
        JS_ThrowInterrupted(ctx);
    return JS_HasException(ctx) ? -1 : 0;
}

void JS_SetOwnerThread(JSRuntime *rt)
{
    JS_UpdateStackTop(rt);
    rt->embed.owner = &js_thread_mark;
}

/* ---- jobs ---- */

QJSJobQueue *JS_NewJobQueue(JSRuntime *rt)
{
    QJSJobQueue *q = js_mallocz_rt(rt, sizeof(*q));

    if (q)
        list_add_tail(&q->link, &rt->embed.queues);
    return q;
}

static void js_job_queue_delete(JSRuntime *rt, QJSJobQueue *q)
{
    list_del(&q->link);
    js_free_rt(rt, q);
}

void JS_FreeJobQueue(JSRuntime *rt, QJSJobQueue *q)
{
    struct list_head *el;
    JSJobEntry *e;

    if (!q)
        return;
    if (q->users != 0) {
        list_for_each(el, &rt->context_list) {
            JSContext *ctx = list_entry(el, JSContext, link);

            if (ctx->job_queue == q)
                JS_SetContextJobQueue(ctx, NULL);
        }
    }
    if (rt->embed.finalizers == q)
        rt->embed.finalizers = NULL;
    e = q->first;
    q->first = q->last = NULL;
    js_free_job_list(rt, e);
    if (q->running)
        q->freed = true;
    else
        js_job_queue_delete(rt, q);
}

void JS_SetFinalizerQueue(JSRuntime *rt, QJSJobQueue *q, void (*wake)(JSRuntime *rt, void *opaque), void *opaque)
{
    rt->embed.finalizers = q;
    rt->embed.wake_finalizers = wake;
    rt->embed.wake_finalizers_opaque = opaque;
}

void JS_SetContextJobQueue(JSContext *ctx, QJSJobQueue *q)
{
    if (ctx->job_queue)
        ctx->job_queue->users--;
    ctx->job_queue = q;
    if (q)
        q->users++;
}

/* Queues an entry in `q`, whatever queue its context has. */
static void js_embed_enqueue(JSRuntime *rt, QJSJobQueue *q, JSJobEntry *e)
{
    QJSJobQueue *own = e->ctx->job_queue;

    if (q != NULL) {
        js_job_put(q, e);
    } else {
        e->ctx->job_queue = NULL;
        js_job_queue(rt, e);
        e->ctx->job_queue = own;
    }
}

static JSValue js_job_call_function(JSContext *ctx, int argc, JSValueConst *argv)
{
    return JS_Call(ctx, argv[0], JS_UNDEFINED, 0, NULL);
}

int JS_EnqueueFunction(JSContext *ctx, QJSJobQueue *q, JSValueConst func)
{
    JSJobFunc *f = js_job_call_function;
    JSContext *realm = JS_GetFunctionRealm(ctx, func);
    JSJobEntry *e;

    if (!realm)
        return -1;
    e = js_job_new(realm, JS_JOB_CALL, 2, 1, &func);
    if (!e) {
        JS_ThrowOutOfMemory(ctx);
        return -1;
    }
    memcpy(&e->argv[1], &f, sizeof(f));
    js_embed_enqueue(ctx->rt, q, e);
    return 0;
}

int JS_EnqueueCallback(JSContext *ctx, QJSJobQueue *q, void (*cb)(void *), void *opaque)
{
    JSJobEntry *e = js_job_new(ctx, JS_JOB_HOST, 2, 0, NULL);

    if (!e) {
        JS_ThrowOutOfMemory(ctx);
        return -1;
    }
    memcpy(&e->argv[0], &cb, sizeof(cb));
    memcpy(&e->argv[1], &opaque, sizeof(opaque));
    js_embed_enqueue(ctx->rt, q, e);
    return 0;
}

static JSValue js_host_job(JSContext *ctx, JSJobEntry *e)
{
    void (*cb)(void *), *opaque;
    JSHostSaved saved;

    memcpy(&cb, &e->argv[0], sizeof(cb));
    memcpy(&opaque, &e->argv[1], sizeof(opaque));
    js_host_enter(ctx, &saved);
    cb(opaque);
    js_host_leave(ctx, &saved);
    return js_host_failed(ctx) ? JS_EXCEPTION : JS_UNDEFINED;
}

void JS_SetPromiseHookErrorHook(JSRuntime *rt, QJSJobErrorHook *hook, void *opaque)
{
    rt->embed.promise_hook_error = hook;
    rt->embed.promise_hook_error_opaque = opaque;
}

static int js_run_jobs(JSRuntime *rt, QJSJobQueue *q, QJSJobErrorHook *hook, void *opaque);

int JS_RunJobs(JSRuntime *rt, QJSJobQueue *q, QJSJobErrorHook *hook, void *opaque)
{
    JSStackFrame *outer = rt->embed.jobs_frame;
    int ret;

    rt->embed.jobs_frame = rt->current_stack_frame;
    ret = js_run_jobs(rt, q, hook, opaque);
    rt->embed.jobs_frame = outer;
    return ret;
}

static int js_run_jobs(JSRuntime *rt, QJSJobQueue *q, QJSJobErrorHook *hook, void *opaque)
{
    bool nested = q != NULL && q->running;
    int ret = 0, r;
    JSContext *ctx;
    JSJobEntry *e;
    JSValue err;

    if (q)
        q->running = true;
    for (;;) {
        if (q != NULL) {
            e = q->first;
            if (e == NULL)
                break;
            q->first = e->next;
            if (e->next == NULL)
                q->last = NULL;
            r = js_run_job(rt, e, &ctx);
        } else {
            r = JS_ExecutePendingJob(rt, &ctx);
            if (r == 0)
                break;
        }
        if (JS_IsTerminating(rt)) {
            if (q != NULL) {
                e = q->first;
                q->first = q->last = NULL;
                js_free_job_list(rt, e);
            } else {
                JS_DropPendingJobs(rt);
            }
            ret = -1;
            break;
        }
        if (r < 0) {
            err = JS_GetException(ctx);
            if (JS_IsUninitialized(err))
                continue;
            if (hook)
                hook(ctx, err, opaque);
            else
                JS_FreeValueRT(rt, err);
        }
    }
    if (q != NULL && !nested) {
        q->running = false;
        if (q->freed)
            js_job_queue_delete(rt, q);
    }
    return ret;
}

JSValueConst JS_GetContinuationData(JSRuntime *rt)
{
    return rt->embed.continuation;
}

void JS_SetContinuationData(JSRuntime *rt, JSValue v)
{
    JSValue old = rt->embed.continuation;

    rt->embed.continuation = v;
    JS_FreeValueRT(rt, old);
}

/* ---- promises ---- */

void JS_SetContextPromiseHooks(JSContext *ctx, JSValueConst hooks[4])
{
    bool any = false;
    int i;

    for (i = 0; i < 4; i++) {
        any |= !JS_IsUndefined(hooks[i]);
        set_value(ctx, &ctx->promise_hooks[i], js_dup(hooks[i]));
    }
    ctx->rt->embed.context_hooks += any - ctx->has_promise_hooks;
    ctx->has_promise_hooks = any;
}

static bool js_is_overflow(JSContext *ctx, JSValueConst error)
{
    JSPlace pr;
    JSObject *p;
    const char *text;
    bool is;

    if (!JS_IsObject(error))
        return false;
    p = JS_VALUE_GET_OBJ(error);
    if (JS_CLASS(p) != JS_CLASS_ERROR || !find_own_property(&pr, p, JS_ATOM_message) || !JS_IsString(js_place_get(pr)))
        return false;
    text = JS_ToCString(ctx, js_place_get(pr));
    is = text != NULL && strcmp(text, "Maximum call stack size exceeded") == 0;
    JS_FreeCString(ctx, text);
    return is;
}

/* Calls the context's function for the event. What it throws is dropped: there is nobody to give it to. */
static __attribute__((noinline)) void js_context_promise_event(JSContext *ctx, int event, JSValueConst promise, JSValueConst parent)
{
    int i = event == JS_PROMISE_HOOK_INIT ? 0 : event == JS_PROMISE_HOOK_BEFORE ? 1 : event == JS_PROMISE_HOOK_AFTER ? 2 : 3;
    JSValueConst args[2] = { promise, parent };
    JSValue f = ctx->promise_hooks[i], ret, pending;

    if (JS_IsUndefined(f))
        return;
    f = js_dup(f);
    pending = JS_GetException(ctx);
    ret = JS_Call(ctx, f, JS_UNDEFINED, i == 0 ? 2 : 1, args);
    JS_FreeValue(ctx, f);
    if (JS_IsException(ret) && !JS_IsTerminating(ctx->rt)) {
        ret = JS_GetException(ctx);
        /* nobody catches it: it is reported as that of a job is. A hook that finds no room on the stack says nothing about the program,
           which overflows by itself. */
        if (ctx->rt->embed.promise_hook_error && !(ctx->rt->current_stack_frame && js_is_overflow(ctx, ret)))
            ctx->rt->embed.promise_hook_error(ctx, ret, ctx->rt->embed.promise_hook_error_opaque);
        else
            JS_FreeValue(ctx, ret);
        ret = JS_UNDEFINED;
    }
    JS_FreeValue(ctx, ret);
    if (!JS_IsUninitialized(pending))
        JS_Throw(ctx, pending);
}

JSValue JS_NewPendingPromise(JSContext *ctx)
{
    return js_promise_new1(ctx, JS_UNDEFINED, NULL, false);
}

int JS_SettlePromise(JSContext *ctx, JSValueConst promise, JSValueConst value, bool reject)
{
    JSObject *p = js_promise_of(promise);

    if (p == NULL) {
        JS_ThrowTypeErrorInvalidClass(ctx, promise, JS_CLASS_PROMISE);
        return -1;
    }
    if (p->u.promise.state != JS_PROMISE_PENDING || p->u.promise.is_following)
        return 0;
    js_promise_settle(ctx, promise, value, reject);
    return JS_HasException(ctx) && JS_IsTerminating(ctx->rt) ? -1 : 0;
}

void JS_SetPromiseRejectHook(JSRuntime *rt, QJSRejectHook *hook, void *opaque)
{
    rt->embed.reject_hook = hook;
    rt->embed.reject_opaque = opaque;
}

static void js_reject_event(JSContext *ctx, JSValueConst promise, QJSPromiseEvent event, JSValueConst value)
{
    JSEmbedRT *e = &ctx->rt->embed;
    JSHostSaved saved;

    js_host_enter(ctx, &saved);
    e->reject_hook(ctx, promise, event, value, e->reject_opaque);
    js_host_leave(ctx, &saved);
}

bool JS_PromiseHasHandler(JSValueConst promise)
{
    JSObject *p = js_promise_of(promise);

    return p != NULL && p->u.promise.is_handled;
}

/* ---- interceptors ---- */

static inline const QJSInterceptors *js_hooks_of(JSObject *p)
{
    return (*js_host_template_slot(p))->interceptors;
}

/* Private names and private symbols are never the host's. */
#define JS_HOOK_ATOM(ctx, prop) likely(__JS_AtomIsTaggedInt(prop) || JS_AtomGetKind(ctx, prop) != JS_ATOM_KIND_PRIVATE)

/* What a hook answered, once its exception is settled. */
static inline int js_hook_done(JSContext *ctx, JSObject *p, const JSHostSaved *s, int r)
{
    js_host_leave(ctx, s);
    if (unlikely(r < 0 || (ctx->rt->embed.attention & JS_ATT_TERMINATING))) {
        js_host_failed(ctx);
        r = -1;
    }
    JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, p));
    return r;
}

#define JS_HOOK_TOO_DEEP(rt) js_check_stack_overflow(rt, 0)

/* A prototype can lose its last reference while its hook runs: js_hook_done gives this one back. */
#define JS_HOOK_ENTER(ctx, p, s) (js_dup(JS_MKPTR(JS_TAG_OBJECT, p)), js_host_enter(ctx, s))

static int js_hook_get(JSContext *ctx, JSObject *p, JSAtom prop, JSValueConst receiver, JSValue *out)
{
    const QJSInterceptors *h = js_hooks_of(p);
    JSHostSaved s;
    int r;

    if (!h->get || !JS_HOOK_ATOM(ctx, prop))
        return 0;
    if (JS_HOOK_TOO_DEEP(ctx->rt)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
    *out = JS_UNDEFINED;
    JS_HOOK_ENTER(ctx, p, &s);
    r = h->get(ctx, JS_MKPTR(JS_TAG_OBJECT, p), prop, receiver, out);
    r = js_hook_done(ctx, p, &s, r);
    if (r <= 0)
        JS_FreeValue(ctx, *out);
    return r;
}

static int js_hook_set(JSContext *ctx, JSObject *p, JSAtom prop, JSValueConst val, JSValueConst receiver, bool strict)
{
    const QJSInterceptors *h = js_hooks_of(p);
    JSHostSaved s;

    if (!h->set || !JS_HOOK_ATOM(ctx, prop))
        return 0;
    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
    JS_HOOK_ENTER(ctx, p, &s);
    return js_hook_done(ctx, p, &s, h->set(ctx, JS_MKPTR(JS_TAG_OBJECT, p), prop, val, receiver, strict));
}

static int js_hook_query(JSContext *ctx, JSObject *p, JSAtom prop, int *flags)
{
    const QJSInterceptors *h = js_hooks_of(p);
    JSHostSaved s;
    JSValue v;
    int r;

    if (h->query) {
        *flags = 0;
        JS_HOOK_ENTER(ctx, p, &s);
        r = h->query(ctx, JS_MKPTR(JS_TAG_OBJECT, p), prop, flags);
        *flags &= JS_PROP_C_W_E;
        return js_hook_done(ctx, p, &s, r);
    }
    r = js_hook_get(ctx, p, prop, JS_MKPTR(JS_TAG_OBJECT, p), &v);
    if (r > 0) {
        JS_FreeValue(ctx, v);
        *flags = JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE;
    }
    return r;
}

/* The own property as the host has it. Its value comes from the `get` hook, and from the real property when that has none. */
static int js_hook_own(JSContext *ctx, JSObject *p, JSAtom prop, JSPropertyDescriptor *desc, int *pflags)
{
    const QJSInterceptors *h = js_hooks_of(p);
    JSPropertyDescriptor d;
    JSHostSaved s;
    int r, flags;

    if (!JS_HOOK_ATOM(ctx, prop))
        return 0;
    if (JS_HOOK_TOO_DEEP(ctx->rt)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
    if (desc && h->descriptor) {
        d.flags = 0;
        d.value = d.getter = d.setter = JS_UNDEFINED;
        JS_HOOK_ENTER(ctx, p, &s);
        r = h->descriptor(ctx, JS_MKPTR(JS_TAG_OBJECT, p), prop, &d);
        r = js_hook_done(ctx, p, &s, r);
        if (r < 0)
            js_free_desc(ctx, &d);
        if (r != 0) {
            d.flags &= JS_PROP_C_W_E | JS_PROP_GETSET;
            *desc = d;
            return r;
        }
    }
    r = js_hook_query(ctx, p, prop, &flags);
    if (r <= 0)
        return r;
    if (!desc) {
        if (pflags)
            *pflags = flags;
        return 1;
    }
    desc->flags = flags;
    desc->value = desc->getter = desc->setter = JS_UNDEFINED;
    r = js_hook_get(ctx, p, prop, JS_MKPTR(JS_TAG_OBJECT, p), &desc->value);
    if (r < 0)
        return -1;
    if (r == 0) {
        desc->value = JS_UNDEFINED;
        ctx->rt->embed.real = p;
        r = JS_GetOwnPropertyInternal(ctx, &d, p, prop);
        if (r < 0)
            return -1;
        if (r > 0) {
            if (d.flags & JS_PROP_GETSET) {
                JS_FreeValue(ctx, d.setter);
                desc->value = JS_CallFree(ctx, d.getter, JS_MKPTR(JS_TAG_OBJECT, p), 0, NULL);
                if (JS_IsException(desc->value))
                    return -1;
            } else {
                desc->value = d.value;
            }
        }
    }
    return 1;
}

static int js_hook_define(JSContext *ctx, JSObject *p, JSAtom prop, JSValueConst val, JSValueConst getter, JSValueConst setter, int flags)
{
    const QJSInterceptors *h = js_hooks_of(p);
    JSHostSaved s;

    if (!h->define || !JS_HOOK_ATOM(ctx, prop))
        return 0;
    JS_HOOK_ENTER(ctx, p, &s);
    return js_hook_done(ctx, p, &s, h->define(ctx, JS_MKPTR(JS_TAG_OBJECT, p), prop, val, getter, setter, flags));
}

/* The host left a definition or an assignment to the engine: 1 if the property that it says is there forbids it. */
static int js_hook_forbids(JSContext *ctx, JSObject *p, JSAtom prop, JSValueConst val, int flags)
{
    JSPropertyDescriptor d;
    int r;

    if (!JS_HOOK_ATOM(ctx, prop) || find_own_property1(p, prop) != NULL)
        return 0;
    r = JS_GetOwnPropertyInternal(ctx, &d, p, prop);
    if (r <= 0)
        return r;
    r = !(d.flags & JS_PROP_CONFIGURABLE) && (!check_define_prop_flags(d.flags, flags) ||
        ((flags & JS_PROP_HAS_VALUE) && !(d.flags & (JS_PROP_WRITABLE | JS_PROP_GETSET)) && !js_same_value(ctx, d.value, val)));
    js_free_desc(ctx, &d);
    return r;
}

static int js_hook_delete(JSContext *ctx, JSObject *p, JSAtom prop)
{
    const QJSInterceptors *h = js_hooks_of(p);
    JSHostSaved s;

    if (!h->remove || !JS_HOOK_ATOM(ctx, prop))
        return 0;
    JS_HOOK_ENTER(ctx, p, &s);
    return js_hook_done(ctx, p, &s, h->remove(ctx, JS_MKPTR(JS_TAG_OBJECT, p), prop, is_strict_mode(ctx)));
}

/* The host's names that `flags` asks for, without those that are real properties too and without repetitions */
static int js_hook_names(JSContext *ctx, JSObject *p, int flags, JSPropertyEnum **ptab, uint32_t *pn)
{
    const QJSInterceptors *h = js_hooks_of(p);
    JSPropertyEnum *tab = NULL;
    uint32_t n = 0, i, j, k, mask, *seen;
    JSHostSaved s;
    int r;

    if (!h->names)
        return 0;
    if (JS_HOOK_TOO_DEEP(ctx->rt)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
    JS_HOOK_ENTER(ctx, p, &s);
    r = h->names(ctx, JS_MKPTR(JS_TAG_OBJECT, p), &tab, &n);
    r = js_hook_done(ctx, p, &s, r);
    if (r < 0)
        js_free_prop_enum(ctx, tab, n);
    if (r <= 0)
        return r;
    for (mask = 7; mask < n * 2; mask = mask * 2 + 1)
        ;
    seen = js_mallocz(ctx, (mask + 1) * sizeof(*seen));
    if (!seen) {
        js_free_prop_enum(ctx, tab, n);
        return -1;
    }
    for (i = j = 0; i < n; i++) {
        JSAtom atom = tab[i].atom;

        for (k = atom * 0x9e3779b1u >> 8 & mask; seen[k] != 0 && seen[k] != atom; k = (k + 1) & mask)
            ;
        if (seen[k] == atom || !((flags >> JS_AtomGetKind(ctx, atom)) & 1) || ((flags & JS_GPN_ENUM_ONLY) && !tab[i].is_enumerable) ||
            find_own_property1(p, atom) != NULL) {
            JS_FreeAtom(ctx, atom);
            continue;
        }
        seen[k] = atom;
        tab[j++] = tab[i];
    }
    js_free(ctx, seen);
    *ptab = tab;
    *pn = j;
    return 0;
}

/* An assignment to a name that is no lexical variable, in a context whose global object has hooks: the host is asked first, and the name is
   looked for behind its answer. */
static int js_embed_set_global(JSContext *ctx, JSAtom prop, JSValue val, int strict)
{
    JSObject *p = JS_VALUE_GET_OBJ(ctx->global_obj);
    JSRuntime *rt = ctx->rt;
    int r = js_hook_set(ctx, p, prop, val, JS_UNDEFINED, strict); /* a name has no receiver, by which the host tells it from this.name */

    if (r != 0) {
        JS_FreeValue(ctx, val);
        return r == 2 ? JS_ThrowTypeErrorReadOnly(ctx, strict ? JS_PROP_THROW : 0, JS_UNINITIALIZED, prop) : r < 0 ? -1 : 0;
    }
    if (strict) {
        r = JS_HasProperty(ctx, ctx->global_obj, prop);
        if (r <= 0) {
            JS_FreeValue(ctx, val);
            if (r == 0)
                JS_ThrowReferenceErrorNotDefined(ctx, prop);
            return -1;
        }
    }
    rt->embed.real = p;
    return JS_SetPropertyInternal(ctx, ctx->global_obj, prop, val, strict ? JS_PROP_THROW : 0);
}

/* A private symbol on a proxy: it is a property of the proxy itself. */
static inline bool js_on_proxy_itself(JSContext *ctx, JSObject *p, JSAtom name)
{
    return JS_CLASS(p) == JS_CLASS_PROXY && !JS_HOOK_ATOM(ctx, name);
}

static inline JSObject *js_embed_object(JSContext *ctx, JSValueConst obj)
{
    if (JS_VALUE_GET_TAG(obj) == JS_TAG_OBJECT)
        return JS_VALUE_GET_OBJ(obj);
    JS_ThrowTypeErrorNotAnObject(ctx);
    return NULL;
}

/* JS_GetOwnProperty that asks no hook, and no proxy about a private symbol */
static int js_real_own(JSContext *ctx, JSPropertyDescriptor *desc, JSObject *p, JSAtom name)
{
    int r;

    if (js_on_proxy_itself(ctx, p, name) && find_own_property1(p, name) == NULL)
        return 0;
    ctx->rt->embed.real = js_is_host_class(JS_CLASS(p)) ? p : NULL;
    r = JS_GetOwnPropertyInternal(ctx, desc, p, name);
    ctx->rt->embed.real = NULL;
    return r;
}

int JS_GetRealOwnProperty(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst obj, JSAtom name)
{
    JSObject *p = js_embed_object(ctx, obj);

    return p ? js_real_own(ctx, desc, p, name) : -1;
}

int JS_GetRealProperty(JSContext *ctx, JSValueConst obj, JSAtom name, JSValue *out, int *flags)
{
    JSPropertyDescriptor d;
    JSObject *p, *next;
    int r;

    if (out)
        *out = JS_UNDEFINED;
    if (JS_IsObject(obj))
        p = JS_VALUE_GET_OBJ(obj);
    else if (JS_IsNull(obj) || JS_IsUndefined(obj))
        return js_embed_object(ctx, obj) ? 0 : -1;
    else
        p = JS_VALUE_GET_OBJ(JS_GetPrototypePrimitive(ctx, obj));
    for (; p != NULL; p = next) {
        if (JS_CLASS(p) == JS_CLASS_PROXY && JS_HOOK_ATOM(ctx, name)) {
            js_dup(JS_MKPTR(JS_TAG_OBJECT, p));
            r = JS_HasProperty(ctx, JS_MKPTR(JS_TAG_OBJECT, p), name);
            if (r > 0) {
                if (out) {
                    *out = JS_GetPropertyInternal(ctx, JS_MKPTR(JS_TAG_OBJECT, p), name, obj, false);
                    if (JS_IsException(*out))
                        r = -1;
                }
                if (flags)
                    *flags = JS_PROP_C_W_E;
            }
            JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, p));
            return r;
        }
        r = js_real_own(ctx, &d, p, name);
        if (r < 0)
            return -1;
        if (r > 0) {
            if (flags)
                *flags = d.flags & (JS_PROP_C_W_E | JS_PROP_GETSET);
            if (!out) {
                js_free_desc(ctx, &d);
                return 1;
            }
            if (d.flags & JS_PROP_GETSET) {
                JS_FreeValue(ctx, d.setter);
                *out = JS_IsUndefined(d.getter) ? JS_UNDEFINED : JS_CallFree(ctx, d.getter, obj, 0, NULL);
                return JS_IsException(*out) ? -1 : 1;
            }
            *out = d.value;
            return 1;
        }
        next = JS_CLASS(p) == JS_CLASS_PROXY ? NULL : JS_SHAPE(p)->proto;
    }
    return 0;
}

int JS_DefineRealProperty(JSContext *ctx, JSValueConst obj, JSAtom name, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    JSObject *p = js_embed_object(ctx, obj);
    JSProperty *pr;
    int r;

    if (!p)
        return -1;
    if (js_on_proxy_itself(ctx, p, name) && find_own_property1(p, name) == NULL) {
        if (flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET)) {
            JS_ThrowTypeError(ctx, "cannot define property");
            return -1;
        }
        pr = add_property(ctx, p, name, get_prop_flags(flags, 0));
        if (!pr)
            return -1;
        pr->u.value = js_dup(value);
        return 1;
    }
    ctx->rt->embed.real = js_is_host_class(JS_CLASS(p)) ? p : NULL;
    r = JS_DefineProperty(ctx, obj, name, value, getter, setter, flags);
    ctx->rt->embed.real = NULL;
    return r;
}

int JS_DeleteRealProperty(JSContext *ctx, JSValueConst obj, JSAtom name)
{
    JSObject *p = js_embed_object(ctx, obj);
    int r;

    if (!p)
        return -1;
    if (js_on_proxy_itself(ctx, p, name) && find_own_property1(p, name) == NULL)
        return 1;
    ctx->rt->embed.real = js_is_host_class(JS_CLASS(p)) ? p : NULL;
    r = delete_property(ctx, p, name);
    ctx->rt->embed.real = NULL;
    return r;
}

int JS_SetPropertySloppy(JSContext *ctx, JSValueConst obj, JSAtom name, JSValue v)
{
    return JS_SetPropertyInternal(ctx, obj, name, v, 0);
}

int JS_SetIndexSloppy(JSContext *ctx, JSValueConst obj, uint32_t index, JSValue v)
{
    return JS_SetPropertyValue(ctx, obj, js_uint32(index), v, 0);
}

/* ---- contexts ---- */

struct JSNewGlobal {
    const QJSHostTemplate *t; /* NULL: an ordinary object */
    JSObject *reuse;          /* the object that becomes the global object again */
};

/* Takes all properties from `p` and gives it the prototype `proto` */
static int js_object_reset(JSContext *ctx, JSObject *p, JSObject *proto)
{
    JSShape *old, *sh;
    JSShapeProperty *prs;
    uint32_t i, n, hash = JS_PROP_INITIAL_HASH_SIZE;
    JSProperty *prop;

    if (js_obj_widen(ctx, p))
        return -1;
    old = JS_SHAPE(p);
    prs = get_shape_prop(old);
    n = old->prop_count;
    /* the memory for the properties stays, and with it its size */
    while (hash < old->prop_size)
        hash *= 2;
    sh = js_new_shape_body(ctx, proto, hash, old->prop_size, old->class_id, old->props_at & ~1u);
    if (!sh)
        return -1;
    sh->room = old->room;
    sh->props_at = old->props_at;
    prop = js_malloc(ctx, (n + 1) * sizeof(*prop));
    if (!prop) {
        js_free_shape(ctx->rt, sh);
        return -1;
    }
    /* freeing a value can look at the object, which has none of them by then */
    memcpy(prop, JS_PROPS(p), n * sizeof(*prop));
    JS_SET_SHAPE(p, sh);
    for (i = 0; i < n; i++)
        if (prs[i].atom != JS_ATOM_NULL)
            free_property(ctx->rt, &prop[i], prs[i].flags);
    js_free(ctx, prop);
    js_free_shape(ctx->rt, old);
    JS_SET_EXTENSIBLE(p, 1);
    return 0;
}

static JSValue js_embed_new_global(JSContext *ctx)
{
    const struct JSNewGlobal *g = ctx->rt->embed.new_global;
    JSValue proto = JS_NewObjectProto(ctx, ctx->class_proto[JS_CLASS_OBJECT]), v;

    if (JS_IsException(proto))
        return proto;
    if (g->reuse != NULL) {
        v = js_object_reset(ctx, g->reuse, JS_VALUE_GET_OBJ(proto)) ? JS_EXCEPTION : js_dup(JS_MKPTR(JS_TAG_OBJECT, g->reuse));
    } else if (g->t != NULL) {
        v = JS_NewHostObject(ctx, g->t, proto);
    } else {
        v = JS_NewObjectProtoClassAlloc(ctx, proto, JS_CLASS_OBJECT, 64);
    }
    JS_FreeValue(ctx, proto);
    if (!JS_IsException(v)) {
        ctx->rt->embed.setup = JS_VALUE_GET_OBJ(v);
        ctx->global_has_hooks = JS_CLASS(JS_VALUE_GET_OBJ(v)) == JS_CLASS_HOST_EXOTIC || JS_CLASS(JS_VALUE_GET_OBJ(v)) == JS_CLASS_HOST_CALLABLE_EXOTIC;
    }
    return v;
}

static JSContext *js_embed_new_context(JSRuntime *rt, const QJSHostTemplate *t, JSObject *reuse)
{
    struct JSNewGlobal g = { t, reuse };
    JSContext *ctx;

    rt->embed.new_global = &g;
    ctx = JS_NewContext(rt);
    rt->embed.new_global = NULL;
    rt->embed.setup = NULL;
    return ctx;
}

JSContext *JS_NewContextWithGlobal(JSRuntime *rt, const QJSHostTemplate *t)
{
    return js_embed_new_context(rt, t, NULL);
}

JSContext *JS_NewContextReusingGlobal(JSRuntime *rt, const QJSHostTemplate *t, JSValueConst global)
{
    JSObject *p = JS_IsObject(global) ? JS_VALUE_GET_OBJ(global) : NULL;
    struct list_head *el;

    if (p == NULL || (t != NULL ? !js_is_host_class(JS_CLASS(p)) || *js_host_template_slot(p) != t : JS_CLASS(p) != JS_CLASS_OBJECT))
        return NULL;
    list_for_each(el, &rt->context_list)
        if (JS_VALUE_GET_OBJ(list_entry(el, JSContext, link)->global_obj) == p)
            return NULL;
    return js_embed_new_context(rt, t, p);
}

int JS_DetachGlobalObject(JSContext *ctx)
{
    JSValue v = JS_NewObjectProtoClassAlloc(ctx, JS_NULL, JS_CLASS_OBJECT, 8), old = ctx->global_obj;
    int64_t n = 0;

    if (JS_IsException(v))
        return -1;
    if (JS_IsUndefined(ctx->old_globals)) {
        JSValue a = JS_NewArray(ctx);

        if (JS_IsException(a)) {
            JS_FreeValue(ctx, v);
            return -1;
        }
        ctx->old_globals = a;
    }
    if (JS_GetLength(ctx, ctx->old_globals, &n) || JS_DefinePropertyValueInt64(ctx, ctx->old_globals, n, js_dup(old), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, v);
        return -1;
    }
    JO_W(JS_VALUE_GET_OBJ(v))->gv_watched = 1;
    js_gv_cell_invalidate(ctx->rt);
    ctx->global_obj = v;
    ctx->global_has_hooks = false;
    JS_FreeValue(ctx, old);
    return 0;
}

#undef JS_MarkContext
void JS_MarkContext(JSRuntime *rt, JSContext *ctx, JS_MarkFunc *mark_func)
{
    mark_func(rt, GC_HDR(ctx));
}
