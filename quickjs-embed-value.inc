/*
 * Values of the embedding interface (quickjs-embed.h): kinds, strings, symbols, big integers, properties made by the host, and small questions.
 * Included at the end of quickjs.c.
 */

/* ---- what a value is ---- */

#if QJS_WASM && !QJS_JIT_TPL
static QJSKind js_wasm_kind(JSRuntime *rt, unsigned class_id);
#endif
static JSValueConst js_known_constructor(JSObject *p);
static JSContext *js_function_context(JSValueConst v);

QJSKind JS_GetKind(JSValueConst v)
{
    static const uint8_t kinds[] = {
        [JS_CLASS_ARRAY] = QJS_KIND_ARRAY,
        [JS_CLASS_ERROR] = QJS_KIND_ERROR,
        [JS_CLASS_DOM_EXCEPTION] = QJS_KIND_ERROR,
        [JS_CLASS_NUMBER] = QJS_KIND_NUMBER,
        [JS_CLASS_STRING] = QJS_KIND_STRING,
        [JS_CLASS_BOOLEAN] = QJS_KIND_BOOLEAN,
        [JS_CLASS_SYMBOL] = QJS_KIND_SYMBOL,
        [JS_CLASS_BIG_INT] = QJS_KIND_BIGINT,
        [JS_CLASS_ARGUMENTS] = QJS_KIND_ARGUMENTS,
        [JS_CLASS_MAPPED_ARGUMENTS] = QJS_KIND_ARGUMENTS,
        [JS_CLASS_DATE] = QJS_KIND_DATE,
        [JS_CLASS_MODULE_NS] = QJS_KIND_MODULE_NAMESPACE,
        [JS_CLASS_C_FUNCTION] = QJS_KIND_FUNCTION,
        [JS_CLASS_BYTECODE_FUNCTION] = QJS_KIND_FUNCTION,
        [JS_CLASS_BOUND_FUNCTION] = QJS_KIND_FUNCTION,
        [JS_CLASS_C_FUNCTION_DATA] = QJS_KIND_FUNCTION,
        [JS_CLASS_C_CLOSURE] = QJS_KIND_FUNCTION,
        [JS_CLASS_PROMISE_RESOLVE_FUNCTION] = QJS_KIND_FUNCTION,
        [JS_CLASS_PROMISE_REJECT_FUNCTION] = QJS_KIND_FUNCTION,
        [JS_CLASS_HOST_FUNCTION] = QJS_KIND_FUNCTION,
        [JS_CLASS_GENERATOR_FUNCTION] = QJS_KIND_GENERATOR_FUNCTION,
        [JS_CLASS_ASYNC_FUNCTION] = QJS_KIND_ASYNC_FUNCTION,
        [JS_CLASS_ASYNC_GENERATOR_FUNCTION] = QJS_KIND_ASYNC_GENERATOR_FUNCTION,
        [JS_CLASS_GENERATOR] = QJS_KIND_GENERATOR,
        [JS_CLASS_ASYNC_GENERATOR] = QJS_KIND_GENERATOR,
        [JS_CLASS_REGEXP] = QJS_KIND_REGEXP,
        [JS_CLASS_ARRAY_BUFFER] = QJS_KIND_ARRAY_BUFFER,
        [JS_CLASS_SHARED_ARRAY_BUFFER] = QJS_KIND_SHARED_ARRAY_BUFFER,
        [JS_CLASS_DATAVIEW] = QJS_KIND_DATA_VIEW,
        [JS_CLASS_MAP] = QJS_KIND_MAP,
        [JS_CLASS_SET] = QJS_KIND_SET,
        [JS_CLASS_WEAKMAP] = QJS_KIND_WEAK_MAP,
        [JS_CLASS_WEAKSET] = QJS_KIND_WEAK_SET,
        [JS_CLASS_MAP_ITERATOR] = QJS_KIND_MAP_ITERATOR,
        [JS_CLASS_SET_ITERATOR] = QJS_KIND_SET_ITERATOR,
        [JS_CLASS_PROXY] = QJS_KIND_PROXY,
        [JS_CLASS_PROMISE] = QJS_KIND_PROMISE,
        [JS_CLASS_WEAK_REF] = QJS_KIND_WEAK_REF,
#if QJS_WASM
        [JS_CLASS_WASM_MEMORY] = QJS_KIND_WASM_MEMORY,
#endif
        [JS_CLASS_HOST] = QJS_KIND_HOST,
        [JS_CLASS_HOST_EXOTIC] = QJS_KIND_HOST,
        [JS_CLASS_HOST_CALLABLE] = QJS_KIND_HOST,
        [JS_CLASS_HOST_CALLABLE_EXOTIC] = QJS_KIND_HOST,
        [JS_CLASS_HOST_DATA] = QJS_KIND_HOST_DATA,
    };
    unsigned id;

    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
        return QJS_KIND_NONE;
    id = JS_CLASS(JS_VALUE_GET_OBJ(v));
    if (id >= JS_CLASS_UINT8C_ARRAY && id <= JS_CLASS_FLOAT64_ARRAY)
        return QJS_KIND_TYPED_ARRAY;
    if (id < countof(kinds) && kinds[id] != 0)
        return kinds[id];
#if QJS_WASM && !QJS_JIT_TPL
    if (id >= JS_CLASS_INIT_COUNT) {
        JSContext *ctx = js_function_context(js_known_constructor(JS_VALUE_GET_OBJ(v)));

        if (ctx)
            return js_wasm_kind(ctx->rt, id);
    }
#endif
    return QJS_KIND_OBJECT;
}

bool JS_IsDenseArray(JSValueConst v)
{
    JSObject *p;
    JSValue len;

    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
        return false;
    p = JS_VALUE_GET_OBJ(v);
    if (JS_CLASS(p) != JS_CLASS_ARRAY || (!JO_W(p)->fast_array && !js_array_is_frozen(p)) || (JO_W(p)->fast_array && JO_W(p)->holey))
        return false;
    len = JS_PROPS(p)[0].u.value;
    return JS_VALUE_GET_TAG(len) == JS_TAG_INT && (uint32_t)JS_VALUE_GET_INT(len) == js_array_held(p);
}

bool JS_HasOwnClass(JSValueConst v)
{
    unsigned id;

    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
        return false;
    id = JS_CLASS(JS_VALUE_GET_OBJ(v));
    return id != JS_CLASS_OBJECT && id != JS_CLASS_HOST && id != JS_CLASS_HOST_EXOTIC && id != JS_CLASS_HOST_CALLABLE &&
        id != JS_CLASS_HOST_CALLABLE_EXOTIC;
}

/* The function that `constructor` names in the first object of the chain that has such a property; no user code runs. */
static JSValueConst js_known_constructor(JSObject *p)
{
    JSPlace pr;
    JSShapeProperty *prs;

    for (; p != NULL; p = JS_SHAPE(p)->proto) {
        if (JS_CLASS(p) == JS_CLASS_PROXY)
            break;
        prs = find_own_property(&pr, p, JS_ATOM_constructor);
        if (!prs)
            continue;
        if ((prs->flags & JS_PROP_TMASK) == JS_PROP_NORMAL && JS_IsObject(js_place_get(pr)))
            return js_place_get(pr);
        break;
    }
    return JS_UNDEFINED;
}

/* The context a function belongs to, or NULL */
static JSContext *js_function_context(JSValueConst v)
{
    JSObject *p;
    int depth;

    for (depth = 0; JS_IsObject(v) && depth < 1000; depth++) {
        p = JS_VALUE_GET_OBJ(v);
        if (js_class_has_bytecode(JS_CLASS(p)))
            return p->u.func.function_bytecode->realm;
        switch (JS_CLASS(p)) {
        case JS_CLASS_C_FUNCTION:
            return p->u.cfunc.realm;
        case JS_CLASS_HOST_FUNCTION:
            return p->u.host_fn.realm;
        case JS_CLASS_BOUND_FUNCTION:
            v = p->u.bound_function->func_obj;
            break;
        case JS_CLASS_PROXY:
            if (!p->u.proxy_data)
                return NULL;
            v = p->u.proxy_data->target;
            break;
        default:
            return NULL;
        }
    }
    return NULL;
}

JSContext *JS_GetObjectContext(JSValueConst obj)
{
    JSObject *p, *q;
    JSContext *ctx;
    JSValueConst c;
    struct list_head *el;

    if (!JS_IsObject(obj))
        return NULL;
    if ((ctx = js_function_context(obj)) != NULL)
        return ctx;
    p = JS_VALUE_GET_OBJ(obj);
    c = js_known_constructor(p);
    if ((ctx = js_function_context(c)) == NULL)
        return NULL;
    /* a global object is made before the constructors of its context, and its prototype can be the host's */
    list_for_each(el, &ctx->rt->context_list) {
        JSContext *ctx1 = list_entry(el, JSContext, link);

        if (JS_VALUE_GET_TAG(ctx1->global_obj) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(ctx1->global_obj) == p)
            return ctx1;
        for (q = JS_SHAPE(p)->proto; q != NULL && JS_IsObject(ctx1->class_proto[JS_CLASS_OBJECT]); q = JS_SHAPE(q)->proto)
            if (q == JS_VALUE_GET_OBJ(ctx1->class_proto[JS_CLASS_OBJECT]) && JS_SHAPE(q)->proto == NULL && q == JS_SHAPE(p)->proto)
                return ctx1;
    }
    return ctx;
}

int JS_GetIdentityHash(JSContext *ctx, JSValueConst v)
{
    uint64_t h;
    uint32_t len, i;
    bool wide;
    const void *chars;

    if (JS_IsString(v)) {
        chars = JS_FlatString(ctx, v, &len, &wide);
        h = ctx->rt->embed.hash_seed;
        if (chars)
            for (i = 0; i < len; i++)
                h = h * 263 + (wide ? ((const uint16_t *)chars)[i] : ((const uint8_t *)chars)[i]);
    } else if (JS_VALUE_HAS_REF_COUNT(v)) {
        h = (uintptr_t)JS_VALUE_GET_PTR(v) >> 4; /* objects do not move */
    } else {
        h = JS_VALUE_IS_NAN(v) ? 1 : JS_VALUE_GET_INT(v);
    }
    h = (h ^ ctx->rt->embed.hash_seed) * 0x9E3779B97F4A7C15u;
    h = h >> 34;
    return h ? (int)h : 1;
}

/* The object is about to lose its prototype, the only way to the name of the class that made it. V8 still knows that name, and hosts show it:
   it goes under a private symbol. */
static void js_keep_constructor_name(JSContext *ctx, JSObject *p)
{
    JSEmbedRT *e = &ctx->rt->embed;
    JSValue name;

    if (!JS_EXTENSIBLE(p) || JO_W(p)->is_exotic || JS_SHAPE(p)->proto == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_OBJECT]))
        return;
    name = get_func_name_value(ctx, js_known_constructor(p));
    if (!JS_IsString(name) || js_string_length(name) == 0) {
        JS_FreeValue(ctx, name);
        return;
    }
    if (!js_own_key(ctx, &e->kept_name))
        JS_FreeValue(ctx, name);
    else if (JS_DefinePropertyValue(ctx, JS_MKPTR(JS_TAG_OBJECT, p), e->kept_name, name, JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE) < 0) {
        js_drop_exception(ctx);
    }
}

/* `proto` is the prototype of an object that the function `ctor` makes. When no object of the chain says who made it, `proto` keeps the name:
   V8 knows an object's constructor also then. */
static void js_note_maker(JSContext *ctx, JSObject *proto, JSObject *ctor)
{
    JSEmbedRT *e = &ctx->rt->embed;
    JSValue name;

    if (JO_W(proto)->is_exotic || !JS_EXTENSIBLE(proto) || !JS_IsUndefined(js_known_constructor(proto)))
        return;
    name = get_func_name_value(ctx, JS_MKPTR(JS_TAG_OBJECT, ctor));
    if (!JS_IsString(name) || js_string_length(name) == 0 || !js_own_key(ctx, &e->maker_name))
        JS_FreeValue(ctx, name);
    else if (JS_DefinePropertyValue(ctx, JS_MKPTR(JS_TAG_OBJECT, proto), e->maker_name, name, JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE) < 0)
        js_drop_exception(ctx);
}

JSValue JS_GetConstructorName(JSContext *ctx, JSValueConst obj)
{
    JSValue name = JS_NULL;

    if (JS_IsObject(obj)) {
        JSObject *p = JS_VALUE_GET_OBJ(obj);
        JSPlace pr;

        if (!JS_SHAPE(p)->proto && ctx->rt->embed.kept_name != JS_ATOM_NULL && find_own_property(&pr, p, ctx->rt->embed.kept_name))
            return js_dup(js_place_get(pr));
        name = get_func_name_value(ctx, js_known_constructor(JS_VALUE_GET_OBJ(obj)));
        if (JS_IsString(name) && js_string_length(name) != 0)
            return name;
        JS_FreeValue(ctx, name);
        if (JS_SHAPE(p)->proto && ctx->rt->embed.maker_name != JS_ATOM_NULL && find_own_property(&pr, JS_SHAPE(p)->proto, ctx->rt->embed.maker_name))
            return js_dup(js_place_get(pr));
        if (JS_CLASS(p) == JS_CLASS_ARRAY)
            return JS_AtomToString(ctx, JS_ATOM_Array);
    }
    return JS_AtomToString(ctx, JS_ATOM_Object);
}

JSValue JS_PreviewEntries(JSContext *ctx, JSValueConst obj, bool *is_key_value)
{
    JSObject *p;
    JSMapState *s;
    JSMapIteratorData *it = NULL;
    struct list_head *el;
    JSValue arr;
    uint32_t n = 0;
    int kind;

    *is_key_value = false;
    if (!JS_IsObject(obj))
        return JS_UNDEFINED;
    p = JS_VALUE_GET_OBJ(obj);
    switch (JS_CLASS(p)) {
    case JS_CLASS_MAP:
    case JS_CLASS_WEAKMAP:
        s = p->u.map_state;
        kind = JS_ITERATOR_KIND_KEY_AND_VALUE;
        break;
    case JS_CLASS_SET:
    case JS_CLASS_WEAKSET:
        s = p->u.map_state;
        kind = JS_ITERATOR_KIND_KEY;
        break;
    case JS_CLASS_MAP_ITERATOR:
    case JS_CLASS_SET_ITERATOR:
        it = p->u.map_iterator_data;
        s = it && JS_IsObject(it->obj) ? JS_VALUE_GET_OBJ(it->obj)->u.map_state : NULL;
        kind = it ? it->kind : JS_ITERATOR_KIND_KEY;
        if (JS_CLASS(p) == JS_CLASS_SET_ITERATOR && kind == JS_ITERATOR_KIND_VALUE)
            kind = JS_ITERATOR_KIND_KEY;
        break;
    default:
        return JS_UNDEFINED;
    }
    *is_key_value = kind == JS_ITERATOR_KIND_KEY_AND_VALUE;
    arr = JS_NewArray(ctx);
    if (JS_IsException(arr) || !s)
        return arr;
    for (el = it && it->cur_record ? it->cur_record->link.next : s->records.next; el != &s->records; el = el->next) {
        JSMapRecord *mr = list_entry(el, JSMapRecord, link);

        if (mr->empty)
            continue;
        if (kind != JS_ITERATOR_KIND_VALUE && JS_DefinePropertyValueUint32(ctx, arr, n++, js_dup(mr->key), JS_PROP_C_W_E) < 0)
            goto fail;
        if (kind != JS_ITERATOR_KIND_KEY &&
            JS_DefinePropertyValueUint32(ctx, arr, n++, js_dup(JS_CLASS(p) == JS_CLASS_SET_ITERATOR ? mr->key : mr->value), JS_PROP_C_W_E) < 0)
            goto fail;
    }
    return arr;
fail:
    JS_FreeValue(ctx, arr);
    return JS_EXCEPTION;
}

/* ---- properties that the host makes ---- */

static JSLazyHost *js_lazy_host(JSProperty *pr)
{
    uintptr_t opaque;

    if (js_autoinit_get_id(pr) != JS_AUTOINIT_ID_BYTECODE)
        return NULL;
    opaque = (uintptr_t)js_autoinit_get_opaque(pr);
    return opaque < 4096 ? NULL : (JSLazyHost *)opaque;
}

/* The property was read for the first time. The host's function can change the object. */
static int js_make_lazy_host(JSContext *ctx, JSObject *p, JSAtom prop, JSLazyHost *l)
{
    JSContext *realm = l->realm;
    JSHostSaved saved;
    JSValue v, data = js_dup(l->data), obj = js_dup(JS_MKPTR(JS_TAG_OBJECT, p));
    JSPlace pr;
    JSShapeProperty *prs;
    int ret = -1;

    if (l->busy) {
        JS_ThrowTypeError(ctx, "a property is read while its value is made");
        goto done;
    }
    l->busy = true;
    prop = JS_DupAtom(ctx, prop);
    js_host_enter(realm, &saved);
    v = l->make(realm, obj, prop, data, l->opaque);
    js_host_leave(realm, &saved);
    prs = find_own_property(&pr, p, prop);
    if (!prs || (prs->flags & JS_PROP_TMASK) != JS_PROP_AUTOINIT || js_lazy_host(js_place_wide(pr)) != l) {
        /* it was replaced or deleted */
        if (JS_IsException(v))
            js_host_failed(realm);
        else
            JS_FreeValue(ctx, v), ret = 0;
    } else if (JS_IsException(v)) {
        l->busy = false;
        js_host_failed(realm);
    } else if (js_shape_prepare_update(ctx, p, &prs)) {
        l->busy = false;
        JS_FreeValue(ctx, v);
    } else {
        js_autoinit_free(ctx->rt, js_place_wide(pr));
        prs->flags &= ~JS_PROP_TMASK;
        js_place_put(pr, JS_UNDEFINED);
        js_aot_content_store(ctx->rt, p, js_place_no(p, pr), v);
        js_place_put(pr, v);
        ret = 0;
    }
    JS_FreeAtom(ctx, prop);
done:
    JS_FreeValue(ctx, data);
    JS_FreeValue(ctx, obj);
    return ret;
}

int JS_DefineLazyProperty(JSContext *ctx, JSValueConst obj, JSAtom name, QJSLazyFunc *make, JSValue data, void *opaque, int flags)
{
    JSObject *p = JS_IsObject(obj) ? JS_VALUE_GET_OBJ(obj) : NULL;
    JSLazyHost *l;
    JSPlace pr;

    if (!p || JS_CLASS(p) == JS_CLASS_PROXY || (JO_W(p)->is_exotic && JS_CLASS(p) != JS_CLASS_HOST_EXOTIC && JS_CLASS(p) != JS_CLASS_HOST_CALLABLE_EXOTIC)) {
        JS_FreeValue(ctx, data);
        JS_ThrowTypeError(ctx, "the object can have no such property");
        return -1;
    }
    if (find_own_property(&pr, p, name)) {
        int r = JS_DeleteRealProperty(ctx, obj, name);

        if (r <= 0) {
            JS_FreeValue(ctx, data);
            if (r == 0)
                JS_ThrowTypeErrorAtom(ctx, "Cannot redefine property: %s", name);
            return -1;
        }
    }
    l = js_mallocz(ctx, sizeof(*l));
    if (!l) {
        JS_FreeValue(ctx, data);
        return -1;
    }
    l->data = data;
    l->make = make;
    l->opaque = opaque;
    l->realm = ctx;
    if (JS_DefineAutoInitProperty(ctx, obj, name, JS_AUTOINIT_ID_BYTECODE, l, flags) < 0) {
        /* js_autoinit_free releases it, unless there was no memory for the entry that leads to it */
        return -1;
    }
    return 1;
}

/* A property that looks like data is an accessor whose functions hold: data, name, the host's opaque, its functions, the flags. */
enum { JS_ND_DATA, JS_ND_NAME, JS_ND_OPAQUE, JS_ND_GET, JS_ND_SET, JS_ND_FLAGS, JS_ND_COUNT };

static void *js_nd_pointer(JSValueConst v)
{
    return (void *)(uintptr_t)(JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(v)) ? (uint64_t)JS_VALUE_GET_FLOAT64(v) : (uint64_t)JS_VALUE_GET_INT(v));
}

static JSValue js_native_data_get(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    QJSLazyFunc *get = (QJSLazyFunc *)js_nd_pointer(data[JS_ND_GET]);
    JSAtom name = JS_ValueToAtom(ctx, data[JS_ND_NAME]);
    JSHostSaved saved;
    JSValue v;

    if (name == JS_ATOM_NULL)
        return JS_EXCEPTION;
    js_host_enter(ctx, &saved);
    v = get(ctx, this_val, name, data[JS_ND_DATA], js_nd_pointer(data[JS_ND_OPAQUE]));
    js_host_leave(ctx, &saved);
    JS_FreeAtom(ctx, name);
    if (JS_IsException(v))
        js_host_failed(ctx);
    return v;
}

static JSValue js_native_data_set(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    QJSDataSetter *set = (QJSDataSetter *)js_nd_pointer(data[JS_ND_SET]);
    JSAtom name = JS_ValueToAtom(ctx, data[JS_ND_NAME]);
    const bool obj = JS_VALUE_GET_TAG(this_val) == JS_TAG_OBJECT;
    JSShapeProperty *prs;
    JSHostSaved saved;
    JSPlace pr;
    int r = 0, own;

    if (name == JS_ATOM_NULL)
        return JS_EXCEPTION;
    prs = obj && set ? find_own_property(&pr, JS_VALUE_GET_OBJ(this_val), name) : NULL;
    if (prs && (prs->flags & JS_PROP_TMASK) == JS_PROP_GETSET && js_native_data_flags(JS_PR_GS(js_place_wide(pr)).getter) >= 0) {
        js_host_enter(ctx, &saved);
        r = set(ctx, this_val, name, argv[0], data[JS_ND_DATA], js_nd_pointer(data[JS_ND_OPAQUE]));
        js_host_leave(ctx, &saved);
        if (r < 0)
            js_host_failed(ctx);
    } else {
        /* as for any data: an object that only inherits the property gets one of its own, and one without a function for its value takes the value */
        if (obj)
            r = JS_GetOwnPropertyFlagsInternal(ctx, &own, JS_VALUE_GET_OBJ(this_val), name);
        if (r > 0 && ((own & JS_PROP_GETSET) || !(own & JS_PROP_WRITABLE)))
            r = JS_ThrowTypeErrorReadOnly(ctx, JS_PROP_THROW, this_val, name);
        else if (r >= 0)
            r = JS_DefineProperty(ctx, this_val, name, argv[0], JS_UNDEFINED, JS_UNDEFINED, JS_PROP_HAS_VALUE | JS_PROP_THROW |
                                  (r ? 0 : JS_PROP_C_W_E | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_ENUMERABLE));
    }
    JS_FreeAtom(ctx, name);
    return r < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

/* The flags of a property that JS sees as data although it has functions, or -1 */
static int js_native_data_flags(JSObject *getter)
{
    JSCFunctionDataRecord *r;

    if (!getter || JS_CLASS(getter) != JS_CLASS_C_FUNCTION_DATA)
        return -1;
    r = getter->u.c_function_data_record;
    return r->func == js_native_data_get ? JS_VALUE_GET_INT(r->data[JS_ND_FLAGS]) : -1;
}

/* The property gets the function for its value back, or loses it. Both functions are made anew, because objects made from one another can share them. */
static int js_native_data_writable(JSContext *ctx, JSObject *p, JSAtom prop, int writable)
{
    JSValue vals[JS_ND_COUNT], getter, setter = JS_UNDEFINED;
#if QJS_NAN_BOXING64
    JSGetSet *gs = NULL;
#endif
    JSPlace pr;
    bool made = false;

    find_own_property(&pr, p, prop);
    memcpy(vals, JS_PR_GS(js_place_wide(pr)).getter->u.c_function_data_record->data, sizeof(vals));
    vals[JS_ND_FLAGS] = js_int32((JS_VALUE_GET_INT(vals[JS_ND_FLAGS]) & ~JS_PROP_WRITABLE) | writable);
    getter = JS_NewCFunctionData(ctx, js_native_data_get, 0, 0, JS_ND_COUNT, vc(vals));
    if (!JS_IsException(getter) && writable)
        setter = JS_NewCFunctionData(ctx, js_native_data_set, 1, 0, JS_ND_COUNT, vc(vals));
    if (!JS_IsException(getter) && !JS_IsException(setter))
#if QJS_NAN_BOXING64
        made = (gs = js_getset_new(ctx)) != NULL;
#else
        made = true;
#endif
    if (made) {
        /* the shape stays as it is, so whoever recorded one of the functions is told here */
        if (JO_W(p)->gv_watched) {
            js_gv_obj_changes(ctx->rt, p, prop);
            js_aot_obj_event(ctx->rt, p, JS_AOT_EV_EDIT, prop, JS_UNDEFINED);
        }
        find_own_property(&pr, p, prop);
        js_prop_free_getset(ctx->rt, js_place_wide(pr));
#if QJS_NAN_BOXING64
        js_place_wide(pr)->u.getset = gs;
#endif
        JS_PR_GS(js_place_wide(pr)).getter = JS_VALUE_GET_OBJ(js_dup(getter));
        JS_PR_GS(js_place_wide(pr)).setter = writable ? JS_VALUE_GET_OBJ(js_dup(setter)) : NULL;
        if (JO_W(p)->is_prototype) {
            ic_watchpoint_bump(ctx->rt);
        }
    }
    JS_FreeValue(ctx, getter);
    JS_FreeValue(ctx, setter);
    return made ? 0 : -1;
}

/* A definition of `prop`, which JS_DefineNativeDataProperty made. To a program it is data whose value the host keeps: what the definition leaves out
   stays as it is, a value goes to the host's function, and a property that only becomes read-only, as when its object is frozen, is read from the host
   as before. Returns -1 for an exception, 0 when the definition is refused, 1 when it is done, and 2 when the rest of it, which is in `*pflags` then, is
   as for any other property. */
static int js_native_data_define(JSContext *ctx, JSObject *p, JSAtom prop, JSValueConst val, int *pflags)
{
    JSValueConst obj = JS_MKPTR(JS_TAG_OBJECT, p);
    int flags = *pflags, had, want, mask = 0, r;
    JSShapeProperty *prs;
    JSValue getter, v;
    JSPlace pr;
    bool has_set;

    prs = find_own_property(&pr, p, prop);
    had = js_native_data_flags(JS_PR_GS(js_place_wide(pr)).getter) & JS_PROP_WRITABLE;
    has_set = js_nd_pointer(JS_PR_GS(js_place_wide(pr)).getter->u.c_function_data_record->data[JS_ND_SET]) != NULL;
    if (!check_define_prop_flags((prs->flags & (JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE)) | had, flags))
        return 0;
    if (flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET)) {
        *pflags = flags | JS_PROP_HAS_GET | JS_PROP_HAS_SET;    /* nothing of it stays */
        return 2;
    }
    if (!(flags & (JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE)))
        return 2;
    if (!had && !(prs->flags & JS_PROP_CONFIGURABLE)) {         /* nothing can change: only the value that it has is not refused */
        if (!(flags & JS_PROP_HAS_VALUE))
            return 1;
        getter = js_dup(JS_MKPTR(JS_TAG_OBJECT, JS_PR_GS(js_place_wide(pr)).getter));
        v = JS_Call(ctx, getter, obj, 0, NULL);
        JS_FreeValue(ctx, getter);
        if (JS_IsException(v))
            return -1;
        r = js_same_value(ctx, v, val);
        JS_FreeValue(ctx, v);
        return r;
    }
    want = flags & JS_PROP_HAS_WRITABLE ? flags & JS_PROP_WRITABLE : had;
    if ((flags & JS_PROP_HAS_VALUE) && !has_set) {              /* it becomes ordinary data */
        *pflags = (flags & ~JS_PROP_WRITABLE) | JS_PROP_HAS_WRITABLE | want;
        return 2;
    }
    if (want != had && js_native_data_writable(ctx, p, prop, want))
        return -1;
    if (!(flags & JS_PROP_HAS_VALUE)) {
        *pflags = flags & ~(JS_PROP_HAS_WRITABLE | JS_PROP_WRITABLE);
        return 2;
    }
    /* the host's function can change the property, so it comes last */
    if (flags & JS_PROP_HAS_CONFIGURABLE)
        mask |= JS_PROP_CONFIGURABLE;
    if (flags & JS_PROP_HAS_ENUMERABLE)
        mask |= JS_PROP_ENUMERABLE;
    prs = find_own_property(&pr, p, prop);
    if (js_update_property_flags(ctx, p, &prs, (prs->flags & ~mask) | (flags & mask)))
        return -1;
    getter = js_dup(JS_MKPTR(JS_TAG_OBJECT, JS_PR_GS(js_place_wide(pr)).getter));
    v = js_native_data_set(ctx, obj, 1, &val, 0, vc(JS_VALUE_GET_OBJ(getter)->u.c_function_data_record->data));
    JS_FreeValue(ctx, getter);
    return JS_IsException(v) ? -1 : 1;
}

int JS_DefineNativeDataProperty(JSContext *ctx, JSValueConst obj, JSAtom name, QJSLazyFunc *get, QJSDataSetter *set, JSValue data, void *opaque,
                                int flags)
{
    JSValue vals[JS_ND_COUNT], getter, setter = JS_UNDEFINED;
    int r = -1;

    flags &= JS_PROP_C_W_E;
    vals[JS_ND_DATA] = data;
    vals[JS_ND_NAME] = JS_AtomToValue(ctx, name);
    vals[JS_ND_OPAQUE] = js_int64((uintptr_t)opaque);
    vals[JS_ND_GET] = js_int64((uintptr_t)get);
    vals[JS_ND_SET] = js_int64((uintptr_t)set);
    vals[JS_ND_FLAGS] = js_int32(flags);
    getter = JS_NewCFunctionData(ctx, js_native_data_get, 0, 0, JS_ND_COUNT, vc(vals));
    if (!JS_IsException(getter) && (flags & JS_PROP_WRITABLE))
        setter = JS_NewCFunctionData(ctx, js_native_data_set, 1, 0, JS_ND_COUNT, vc(vals));
    if (!JS_IsException(getter) && !JS_IsException(setter))
        r = JS_DefineRealProperty(ctx, obj, name, JS_UNDEFINED, getter, setter,
                          (flags & ~JS_PROP_WRITABLE) | JS_PROP_HAS_GET | JS_PROP_HAS_SET | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE | JS_PROP_THROW);
    JS_FreeValue(ctx, getter);
    JS_FreeValue(ctx, setter);
    JS_FreeValue(ctx, vals[JS_ND_NAME]);
    JS_FreeValue(ctx, data);
    return r;
}

/* ---- strings ---- */

uint32_t JS_StringLength(JSValueConst str)
{
    if (JS_VALUE_GET_TAG(str) == JS_TAG_STRING_ROPE)
        return JS_VALUE_GET_STRING_ROPE(str)->len;
    return JS_VALUE_GET_STRING(str)->len;
}

bool JS_StringIsWide(JSValueConst str)
{
    if (JS_VALUE_GET_TAG(str) == JS_TAG_STRING_ROPE)
        return JS_VALUE_GET_STRING_ROPE(str)->is_wide_char;
    return JS_VALUE_GET_STRING(str)->is_wide_char;
}

const void *JS_FlatString(JSContext *ctx, JSValueConst str, uint32_t *len, bool *wide)
{
    JSString *p;

    if (JS_VALUE_GET_TAG(str) == JS_TAG_STRING_ROPE) {
        JSValue flat = js_linearize_string_rope(ctx, str);

        if (JS_IsException(flat))
            return NULL;
        if (JS_VALUE_GET_STRING_ROPE(str)->listed)
            js_large_entry(JS_VALUE_GET_STRING_ROPE(str))->fixed = true;       /* its characters stay where the host has seen them */
        p = JS_VALUE_GET_STRING(flat);
        JS_FreeValue(ctx, flat); /* the rope has it */
    } else {
        p = JS_VALUE_GET_STRING(str);
    }
    *len = p->len;
    *wide = p->is_wide_char;
    return p->is_wide_char ? (const void *)str16(p) : (const void *)str8(p);
}

JSValue JS_NewStringUninitialized(JSContext *ctx, size_t len, bool wide, void **chars)
{
    JSString *p;

    *chars = NULL;
    if (len > JS_STRING_LEN_MAX)
        return JS_ThrowRangeError(ctx, "Invalid string length");
    p = js_alloc_string(ctx, (int)len, wide);
    if (!p)
        return JS_EXCEPTION;
    if (wide)
        *chars = str16(p);
    else
        *chars = str8(p), str8(p)[len] = 0;
    return JS_MKPTR(JS_TAG_STRING, p);
}

JSValue JS_NewStringLatin1(JSContext *ctx, const uint8_t *chars, size_t len)
{
    if (len > JS_STRING_LEN_MAX)
        return JS_ThrowRangeError(ctx, "Invalid string length");
    return js_large_text(ctx, js_new_string8_len(ctx, (const char *)chars, (int)len));
}

JSValue JS_ConcatStrings(JSContext *ctx, JSValueConst a, JSValueConst b)
{
    return JS_ConcatString(ctx, js_dup(a), js_dup(b));
}

JSAtom JS_KeyToAtom(JSContext *ctx, JSValueConst key)
{
    return JS_ValueToAtom(ctx, key);
}

JSValue JS_InternString(JSContext *ctx, JSValue str)
{
    JSAtom atom = JS_ValueToAtom(ctx, str);
    JSValue v;

    if (atom == JS_ATOM_NULL) {
        JS_FreeValue(ctx, str);
        return JS_EXCEPTION;
    }
    if (__JS_AtomIsTaggedInt(atom))
        return str;
    v = JS_AtomToString(ctx, atom);
    JS_FreeAtom(ctx, atom);
    JS_FreeValue(ctx, str);
    return v;
}

/* ---- symbols ---- */

JSValue JS_NewSymbolValue(JSContext *ctx, JSValueConst description, bool is_private)
{
    JSValue v, symbol;
    JSAtom atom;

    if (JS_IsUndefined(description))
        return JS_NewSymbolInternal(ctx, NULL, is_private ? JS_ATOM_TYPE_PRIVATE : JS_ATOM_TYPE_SYMBOL);
    v = JS_ToString(ctx, description);
    if (JS_IsException(v))
        return v;
    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING_ROPE) {
        JSValue flat = js_linearize_string_rope(ctx, v);

        JS_FreeValue(ctx, v);
        if (JS_IsException(flat))
            return flat;
        v = flat;
    }
    /* the symbol takes over a string of its own; a text that is an atom already is copied from there */
    atom = js_new_atom_throw(ctx, JS_VALUE_GET_STRING(v), JS_ATOM_TYPE_STRING);
    if (atom == JS_ATOM_NULL)
        return JS_EXCEPTION;
    symbol = JS_NewSymbolFromAtom(ctx, atom, is_private ? JS_ATOM_TYPE_PRIVATE : JS_ATOM_TYPE_SYMBOL);
    JS_FreeAtom(ctx, atom);
    return symbol;
}

bool JS_IsPrivateSymbol(JSValueConst v)
{
    JSString *p = JS_VALUE_GET_TAG(v) == JS_TAG_SYMBOL ? JS_VALUE_GET_PTR(v) : NULL;

    return p != NULL && p->atom_type == JS_ATOM_TYPE_SYMBOL && p->hash == JS_ATOM_HASH_PRIVATE;
}

JSValue JS_SymbolFor(JSContext *ctx, JSValueConst key)
{
    return js_symbol_for(ctx, JS_UNDEFINED, 1, &key);
}

JSValue JS_GetSymbolDescription(JSContext *ctx, JSValueConst symbol)
{
    if (!JS_IsSymbol(symbol))
        return JS_ThrowTypeErrorNotASymbol(ctx);
    return js_symbol_get_description(ctx, symbol);
}

JSValue JS_GetWellKnownSymbol(JSContext *ctx, const char *name)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    JSAtom atom;

    for (atom = JS_ATOM_Symbol_toPrimitive; atom <= JS_ATOM_Symbol_asyncDispose; atom++) {
        const char *str = JS_AtomGetStrRT(ctx->rt, buf, sizeof(buf), atom);

        if (!strncmp(str, "Symbol.", 7) && !strcmp(str + 7, name))
            return JS_AtomToValue(ctx, atom);
    }
    return JS_UNDEFINED;
}

/* ---- big integers ---- */

#define JS_WORD_LIMBS (64 / JS_LIMB_BITS)

JSValue JS_NewBigIntWords(JSContext *ctx, bool negative, int count, const uint64_t *words)
{
    JSBigInt *r;
    js_limb_t *tab;
    int i, k, n = count * JS_WORD_LIMBS;

    if (count < 0 || count > JS_BIGINT_MAX_SIZE / JS_WORD_LIMBS)
        return JS_ThrowRangeError(ctx, "Maximum BigInt size exceeded");
    r = js_bigint_new(ctx, n + 1);
    if (!r)
        return JS_EXCEPTION;
    tab = r->tab;
    for (i = 0; i < count; i++)
        for (k = 0; k < JS_WORD_LIMBS; k++)
            tab[i * JS_WORD_LIMBS + k] = (js_limb_t)(words[i] >> (k * (JS_LIMB_BITS % 64)));
    tab[n] = 0;
    if (negative)
        js_mp_neg(tab, tab, n + 1);
    r = js_bigint_normalize(ctx, r);
    return JS_CompactBigInt(ctx, r);
}

/* The magnitude of a big integer: `n` words at least, the number that it needs is returned. */
static int js_bigint_words(JSValueConst v, bool *negative, int n, uint64_t *words)
{
    const js_limb_t *tab;
    js_limb_t one, limb, carry;
    int len, i, used = 0;

    if (JS_VALUE_GET_TAG(v) == JS_TAG_SHORT_BIG_INT) {
        one = (js_limb_t)(js_slimb_t)JS_VALUE_GET_SHORT_BIG_INT(v);
        tab = &one;
        len = 1;
    } else if (JS_VALUE_GET_TAG(v) == JS_TAG_BIG_INT) {
        tab = ((JSBigInt *)JS_VALUE_GET_PTR(v))->tab;
        len = ((JSBigInt *)JS_VALUE_GET_PTR(v))->len;
    } else {
        if (negative)
            *negative = false;
        return 0;
    }
    const bool neg = tab[len - 1] >> (JS_LIMB_BITS - 1);
    if (negative)
        *negative = neg;
    for (i = 0; i < n; i++)
        words[i] = 0;
    for (i = 0, carry = neg; i < len; i++) {
        limb = tab[i];
        if (neg) {
            limb = ~limb + carry;
            carry = limb < carry;
        }
        if (limb)
            used = i / JS_WORD_LIMBS + 1;
        if (i / JS_WORD_LIMBS < n)
            words[i / JS_WORD_LIMBS] |= (uint64_t)limb << (i % JS_WORD_LIMBS * JS_LIMB_BITS);
    }
    return used;
}

int JS_BigIntWordCount(JSValueConst v)
{
    return js_bigint_words(v, NULL, 0, NULL);
}

void JS_GetBigIntWords(JSValueConst v, bool *negative, int count, uint64_t *words)
{
    js_bigint_words(v, negative, count, words);
}

uint64_t JS_BigIntLow64(JSValueConst v, bool is_signed, bool *lossless)
{
    bool negative;
    uint64_t w = 0;
    int n = js_bigint_words(v, &negative, 1, &w);

    if (lossless)
        *lossless = n <= 1 && (is_signed ? w <= (uint64_t)INT64_MAX + negative : !negative || w == 0);
    return negative ? 0 - w : w;
}

/* ---- small questions ---- */

int JS_SetImmutablePrototype(JSContext *ctx, JSValueConst obj)
{
    JSObject *p = JS_IsObject(obj) ? JS_VALUE_GET_OBJ(obj) : NULL;

    if (!p || JS_CLASS(p) == JS_CLASS_ERROR || JS_CLASS(p) == JS_CLASS_PROXY) {
        JS_ThrowTypeError(ctx, "the prototype of this value cannot be made immutable");
        return -1;
    }
#if QJS_HEAD8
    if (js_shape_prepare_update(ctx, p, NULL))
        return -1;
    JS_SHAPE(p)->is_uncatchable = 1;
#else
    JO_T(p)->is_uncatchable_error = 1;
#endif
    return 0;
}

int JS_RevokeProxy(JSContext *ctx, JSValueConst proxy)
{
    JSProxyData *s = JS_GetOpaque2(ctx, proxy, JS_CLASS_PROXY);

    if (!s)
        return -1;
    s->is_revoked = true;
    return 0;
}

JSValue JS_GetBoundTarget(JSContext *ctx, JSValueConst func)
{
    if (!JS_IsObject(func) || JS_CLASS(JS_VALUE_GET_OBJ(func)) != JS_CLASS_BOUND_FUNCTION)
        return JS_UNDEFINED;
    return js_dup(JS_VALUE_GET_OBJ(func)->u.bound_function->func_obj);
}

bool JS_JITIsRunning(JSRuntime *rt, const char **reason)
{
    const char *why = "the engine was built without the JIT";
    bool runs = false;
#if QJS_JIT
    switch (JS_GetJITMode(rt)) {
    case JS_JIT_BASELINE:
    case JS_JIT_FULL: runs = true; why = NULL; break;
    case JS_JIT_OFF: why = "it was switched off"; break;
    case JS_JIT_AHEAD: why = "only code that was compiled ahead of time is used"; break;
    case JS_JIT_NO_MEMORY: why = "there was too little memory"; break;
    case JS_JIT_NO_EXEC: why = "the system gives no memory for machine code"; break;
    default: why = "the compiler does not fit this build of the engine"; break;
    }
#endif
    if (reason)
        *reason = why;
    return runs;
}
