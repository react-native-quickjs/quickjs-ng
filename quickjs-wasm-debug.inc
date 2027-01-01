/*
 * WebAssembly: what a debugger shows of a frame. Included by quickjs-wasm-rt.inc.
 *
 * The expression stack, the locals and the parts of the instance are objects without a prototype that make a value when it is read, by its number
 * or by its name. Only the names are listed, as modules can have very many functions. A name starts with `$`. A value is an object with its type
 * and what JavaScript has for it.
 */
#if JS_ENABLE_DEBUGGER

enum { JWN_FUNC, JWN_TABLE, JWN_MEMORY, JWN_GLOBAL, JWN_COUNT, JWN_LOCALS = JWN_COUNT, JWN_STACK, JWN_STRUCT, JWN_ARRAY, JWN_ALL };

/* The names of the things of one kind: `index` is an object that has the number of the first one of each name. */
typedef struct JWNames { uint32_t n; JSAtom *v; JSValue index; } JWNames;
struct JWDebugNames { JWNames kind[JWN_COUNT]; };

typedef struct JWView {
    uint8_t kind;                   /* JWN_* */
    JSValue inst;                   /* the instance object, or undefined: a struct or an array of a table has none */
    JWOwner *own;                   /* its, or NULL */
    JSValue obj;                    /* of a struct or an array: what JavaScript has for it */
    JWNames names;                  /* of locals and fields */
    uint32_t n;
    JSValue *v;                     /* of locals and of the stack */
} JWView;

/* ---- names ---- */

typedef struct JWBytes { const uint8_t *p, *end; } JWBytes;

static uint32_t jd_leb(JWBytes *b)
{
    uint32_t v = 0, s = 0;

    while (b->p < b->end) {
        const uint8_t c = *b->p++;

        if (s < 32)
            v |= (uint32_t)(c & 127) << s;
        s += 7;
        if (c < 128)
            break;
    }
    return v;
}
static JWBytes jd_part(JWBytes *b)
{
    const uint32_t n = jd_leb(b);
    JWBytes r = { b->p, b->p };

    if (n > (size_t)(b->end - b->p)) {
        b->p = b->end;              /* what is wrong in the custom section ends it */
        return r;
    }
    r.end = b->p += n;
    return r;
}

/* Part `id` of the section with the names, or nothing. */
static JWBytes jd_names_part(const JWModule *m, int id)
{
    JWBytes all = { m->bytes + 8, m->bytes + m->len }, none = { NULL, NULL };

    while (all.p < all.end) {
        const int section = *all.p++;
        JWBytes s = jd_part(&all), name;

        if (section != 0)
            continue;
        name = jd_part(&s);
        if (name.end - name.p != 4 || memcmp(name.p, "name", 4) != 0)
            continue;
        while (s.p < s.end) {
            const int part = *s.p++;
            const JWBytes r = jd_part(&s);

            if (part == id)
                return r;
        }
    }
    return none;
}

static JSAtom jd_name(JSContext *ctx, const void *a, size_t na, const void *b, size_t nb)
{
    DynBuf d;
    JSAtom r;

    js_dbuf_init(ctx, &d);
    dbuf_putc(&d, '$');
    dbuf_put(&d, a, na);
    if (b != NULL) {
        dbuf_putc(&d, '.');
        dbuf_put(&d, b, nb);
    }
    r = dbuf_error(&d) ? JS_ATOM_NULL : JS_NewAtomLen(ctx, (const char *)d.buf, d.size);
    dbuf_free(&d);
    return r;
}

static void jd_names_free(JSRuntime *rt, JWNames *k)
{
    uint32_t i;

    for (i = 0; k->v != NULL && i < k->n; i++)
        JS_FreeAtomRT(rt, k->v[i]);
    js_free_rt(rt, k->v);
    JS_FreeValueRT(rt, k->index);
    memset(k, 0, sizeof(*k));
    k->index = JS_UNDEFINED;
}

/* The list of pairs of a number and a name that `b` is. */
static void jd_names_read(JSContext *ctx, JWNames *k, JWBytes b)
{
    uint32_t count = jd_leb(&b);

    while (count-- != 0 && b.p < b.end) {
        const uint32_t i = jd_leb(&b);
        const JWBytes s = jd_part(&b);

        if (i < k->n && s.p != s.end && k->v[i] == JS_ATOM_NULL)
            k->v[i] = jd_name(ctx, s.p, (size_t)(s.end - s.p), NULL, 0);
    }
}

/* Those without one are called by `word` and their number. -1: with an exception. */
static int jd_names_end(JSContext *ctx, JWNames *k, const char *word)
{
    uint32_t i;

    k->index = JS_NewObjectProto(ctx, JS_NULL);
    if (JS_IsException(k->index))
        goto fail;
    for (i = 0; i < k->n; i++) {
        char buf[32];
        int has;

        if (k->v[i] == JS_ATOM_NULL) {
            snprintf(buf, sizeof(buf), "%s%u", word, i);
            k->v[i] = jd_name(ctx, buf, strlen(buf), NULL, 0);
        }
        if (k->v[i] == JS_ATOM_NULL)
            goto fail;
        has = JS_GetOwnProperty(ctx, NULL, k->index, k->v[i]);
        if (has < 0 || (!has && JS_DefinePropertyValue(ctx, k->index, k->v[i], js_uint32(i), JS_PROP_ENUMERABLE) < 0))
            goto fail;
    }
    return 0;
fail:
    if (JS_IsException(k->index))
        k->index = JS_UNDEFINED;
    jd_names_free(ctx->rt, k);
    if (!JS_HasException(ctx))
        JS_ThrowOutOfMemory(ctx);
    return -1;
}

static uint32_t jd_count(const JWModule *m, int kind)
{
    return kind == JWN_FUNC ? m->nfuncs : kind == JWN_TABLE ? m->ntables : kind == JWN_MEMORY ? m->nmems : m->nglobals;
}

/* What the module calls its things: by its section for names, else as they are imported or exported. NULL: with an exception. */
static const JWNames *jd_names(JSContext *ctx, JWOwner *own, int kind)
{
    static const struct { uint8_t part, kind; char word[8]; } how[JWN_COUNT] = {
        { 1, JWK_FUNC, "func" }, { 5, JWK_TABLE, "table" }, { 6, JWK_MEMORY, "memory" }, { 7, JWK_GLOBAL, "global" },
    };
    const JWModule *m = own->m;
    JWNames *k;
    uint32_t i;

    if (own->names == NULL) {
        own->names = js_mallocz(ctx, sizeof(*own->names));
        if (own->names == NULL)
            return NULL;
        for (i = 0; i < JWN_COUNT; i++)
            own->names->kind[i].index = JS_UNDEFINED;
    }
    k = &own->names->kind[kind];
    if (!JS_IsUndefined(k->index))
        return k;
    k->n = jd_count(m, kind);
    k->v = js_mallocz(ctx, (k->n + 1) * sizeof(*k->v));
    if (k->v == NULL)
        return NULL;
    jd_names_read(ctx, k, jd_names_part(m, how[kind].part));
    for (i = 0; i < m->nimports; i++) {
        const JWImport *x = &m->imports[i];

        if (x->kind == how[kind].kind && k->v[x->idx] == JS_ATOM_NULL)
            k->v[x->idx] = jd_name(ctx, m->bytes + x->mod.off, x->mod.len, m->bytes + x->name.off, x->name.len);
    }
    for (i = 0; i < m->nexports; i++) {
        const JWExport *x = &m->exports[i];

        if (x->kind == how[kind].kind && k->v[x->idx] == JS_ATOM_NULL)
            k->v[x->idx] = jd_name(ctx, m->bytes + x->name.off, x->name.len, NULL, 0);
    }
    return jd_names_end(ctx, k, how[kind].word) < 0 ? NULL : k;
}

/* The names inside of thing number `of`: part 2 has them for the locals of functions, part 10 for the fields of types. `m`: or NULL. */
static int jd_inner_names(JSContext *ctx, const JWModule *m, int part, uint32_t of, const char *word, JWNames *k)
{
    JWBytes b = m != NULL ? jd_names_part(m, part) : (JWBytes){ NULL, NULL };
    uint32_t count = jd_leb(&b);

    k->index = JS_UNDEFINED;
    k->v = js_mallocz(ctx, (k->n + 1) * sizeof(*k->v));
    if (k->v == NULL)
        return -1;
    while (count-- != 0 && b.p < b.end) {
        const int found = jd_leb(&b) == of;
        uint32_t i;

        if (found) {
            jd_names_read(ctx, k, b);
            break;
        }
        for (i = jd_leb(&b); i != 0 && b.p < b.end; i--) {
            jd_leb(&b);
            jd_part(&b);
        }
    }
    return jd_names_end(ctx, k, word);
}

static void js_wasm_debug_names_free(JSRuntime *rt, JWOwner *own)
{
    int i;

    for (i = 0; own->names != NULL && i < JWN_COUNT; i++)
        jd_names_free(rt, &own->names->kind[i]);
    js_free_rt(rt, own->names);
    own->names = NULL;
}

/* The name of a function, or an exception. */
static JSValue jd_func_name(JSContext *ctx, JWOwner *own, uint32_t i)
{
    const JWNames *k = jd_names(ctx, own, JWN_FUNC);

    return k != NULL ? JS_AtomToString(ctx, k->v[i]) : JS_EXCEPTION;
}

/* ---- values ---- */

/* An own property as it is stored, without a new reference. */
static JSValue jd_own(JSContext *ctx, JSValueConst o, const char *name)
{
    const JSAtom a = JS_NewAtom(ctx, name);
    JSValue v = JS_UNDEFINED;

    if (a == JS_ATOM_NULL)
        JS_FreeValue(ctx, JS_GetException(ctx));
    else
        v = insp_own(ctx->rt, JS_VALUE_GET_OBJ(o), a);
    JS_FreeAtom(ctx, a);
    return v;
}

static const char *jd_type(JWVal t)
{
    switch (jw_kind(t)) {
    case JWT_I32: return "i32";
    case JWT_I64: return "i64";
    case JWT_F32: return "f32";
    case JWT_F64: return "f64";
    case JWT_V128: return "v128";
    case JWT_I8: return "i8";
    case JWT_I16: return "i16";
    case JWT_FUNCREF: return "funcref";
    case JWT_EXTERNREF: return "externref";
    case JWT_EXNREF: return "exnref";
    case JWT_ANYREF: return "anyref";
    case JWT_EQREF: return "eqref";
    case JWT_I31REF: return "i31ref";
    case JWT_STRUCT: return "structref";
    case JWT_ARRAY: return "arrayref";
    case JWT_NONE: return "nullref";
    case JWT_NOFUNC: return "nullfuncref";
    case JWT_NOEXTERN: return "nullexternref";
    case JWT_NOEXN: return "nullexnref";
    default: return "ref";
    }
}

#if QJS_WASM_GC
static JSValue jd_object(JSContext *ctx, JWOwner *own, JSValueConst v, const JWObj *obj, JSValue *ptype);
#endif

/* The value at `p`, a vector of two words, for a debugger that looks at the instance, or at none. */
static JSValue jd_value(JSContext *ctx, JWOwner *own, JWVal type, const uint64_t *p)
{
    JSValue o, v, name = JS_UNDEFINED;

    if (type == JWT_V128) {
        uint32_t w[4];
        char buf[64];

        memcpy(w, p, sizeof(w));
        snprintf(buf, sizeof(buf), "i32x4 0x%08X 0x%08X 0x%08X 0x%08X", w[0], w[1], w[2], w[3]);
        v = JS_NewString(ctx, buf);
    } else if (jw_top(type) == JWT_EXNREF) {
        v = *p == 0 ? JS_NULL : js_dup((JSValue)*p);
    } else if (type == JWT_I8 || type == JWT_I16) {
        v = js_int32(type == JWT_I8 ? (int8_t)*p : (int16_t)*p);
    } else {
        v = jw_to_js(ctx, type, *p);
    }
#if QJS_WASM_GC
    if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT) {
        const JWWrap *w = JS_GetOpaque(v, ctx->rt->wasm->cls[JO_OBJECT]);

        if (w != NULL) {
            o = jd_object(ctx, own, v, w->obj, &name);
            JS_FreeValue(ctx, v);
            v = o;
        }
    }
#else
    (void)own;
#endif
    if (JS_IsException(v))
        return v;
    if (JS_IsUndefined(name))
        name = JS_NewString(ctx, jd_type(type));
    o = JS_NewObjectProtoClass(ctx, JS_NULL, ctx->rt->wasm->value_cls);
    if (JS_IsException(o)) {
        JS_FreeValue(ctx, v);
        JS_FreeValue(ctx, name);
        return o;
    }
    if (JS_DefinePropertyValueStr(ctx, o, "type", name, JS_PROP_ENUMERABLE) < 0) {
        JS_FreeValue(ctx, v);
    } else if (JS_DefinePropertyValueStr(ctx, o, "value", v, JS_PROP_ENUMERABLE) >= 0 && JS_PreventExtensions(ctx, o) >= 0) {
        return o;
    }
    JS_FreeValue(ctx, o);
    return JS_EXCEPTION;
}

JSValue JS_GetDebugWasmType(JSContext *ctx, JSValueConst v)
{
    const JWStore *st = ctx->rt->wasm;

    if (st == NULL || st->value_cls == JS_INVALID_CLASS_ID || JS_GetClassID(v) != st->value_cls)
        return JS_UNDEFINED;
    return js_dup(jd_own(ctx, v, "type"));
}

/* ---- the objects with many values ---- */

static JSValue jd_view_get(JSContext *ctx, const JWView *w, uint32_t i)
{
    JWInstance *in = w->own != NULL ? w->own->in : NULL;

    switch (w->kind) {
    case JWN_FUNC: return jw_func_object(ctx, jw_func(in, i));
    case JWN_TABLE: return js_dup(w->own->tabs[i]);
    case JWN_MEMORY: return js_dup(w->own->mems[i]);
    case JWN_GLOBAL: return jd_value(ctx, w->own, jw_rtype(w->own->m, w->own->m->globals[i].type), jw_global_at(in, i));
#if QJS_WASM_GC
    case JWN_STRUCT:
    case JWN_ARRAY: {
        const JWObj *o = ((const JWWrap *)JS_GetOpaque(w->obj, ctx->rt->wasm->cls[JO_OBJECT]))->obj;
        const JWVal t = o->type->v[w->kind == JWN_ARRAY ? 0 : i] & ~JWR_MUT;
        uint64_t v[2] = { 0, 0 };

        memcpy(v, w->kind == JWN_ARRAY ? jw_elem_at(o, i) : (const uint8_t *)o + o->type->off[i], jw_size_of(t));
        return jd_value(ctx, w->own, t, v);
    }
#endif
    default: return js_dup(w->v[i]);
    }
}

static const JWNames *jd_view_names(JSContext *ctx, const JWView *w)
{
    return w->kind >= JWN_LOCALS ? &w->names : jd_names(ctx, w->own, w->kind);
}

/* The number of what `prop` names, or -1; -2 with an exception. */
static int64_t jd_view_find(JSContext *ctx, const JWView *w, JSAtom prop)
{
    const JWNames *k;
    JSPropertyDescriptor d;
    int64_t i;
    int r;

    if (__JS_AtomIsTaggedInt(prop))
        return __JS_AtomToUInt32(prop) < w->n ? (int64_t)__JS_AtomToUInt32(prop) : -1;
    if (w->kind == JWN_STACK || w->kind == JWN_ARRAY)
        return -1;
    k = jd_view_names(ctx, w);
    if (k == NULL)
        return -2;
    r = JS_GetOwnProperty(ctx, &d, k->index, prop);
    if (r <= 0)
        return r < 0 ? -2 : -1;
    i = JS_VALUE_GET_INT(d.value);
    return i;
}

static int js_wasm_view_get_own(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst obj, JSAtom prop)
{
    const JWView *w = JS_VALUE_GET_OBJ(obj)->u.opaque;
    int64_t i;

    if (w == NULL || (i = jd_view_find(ctx, w, prop)) == -1)
        return false;
    if (i < 0)
        return -1;
    if (desc != NULL) {
        desc->flags = JS_PROP_ENUMERABLE;
        desc->getter = desc->setter = JS_UNDEFINED;
        desc->value = jd_view_get(ctx, w, (uint32_t)i);
        if (JS_IsException(desc->value))
            return -1;
    }
    return true;
}

static int js_wasm_view_names(JSContext *ctx, JSPropertyEnum **ptab, uint32_t *plen, JSValueConst obj)
{
    const JWView *w = JS_VALUE_GET_OBJ(obj)->u.opaque;
    const JWNames *k;
    JSPropertyEnum *tab;
    uint32_t i;

    *ptab = NULL;
    *plen = 0;
    if (w == NULL)
        return 0;
    if (w->kind != JWN_STACK && w->kind != JWN_ARRAY) {
        k = jd_view_names(ctx, w);
        return k == NULL ? -1 : JS_GetOwnPropertyNames(ctx, ptab, plen, k->index, JS_GPN_STRING_MASK);
    }
    tab = js_mallocz(ctx, (w->n + 1) * sizeof(*tab));
    if (tab == NULL)
        return -1;
    for (i = 0; i < w->n; i++) {
        tab[i].atom = __JS_AtomFromUInt32(i);
        tab[i].is_enumerable = true;
    }
    *ptab = tab;
    *plen = w->n;
    return 0;
}

static void js_wasm_view_finalizer(JSRuntime *rt, JSValueConst val)
{
    JWView *w = JS_VALUE_GET_OBJ(val)->u.opaque;
    uint32_t i;

    if (w == NULL)
        return;
    for (i = 0; w->v != NULL && i < w->n; i++)
        JS_FreeValueRT(rt, w->v[i]);
    js_free_rt(rt, w->v);
    jd_names_free(rt, &w->names);
    JS_FreeValueRT(rt, w->obj);
    JS_FreeValueRT(rt, w->inst);
    js_free_rt(rt, w);
}

static void js_wasm_view_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JWView *w = JS_VALUE_GET_OBJ(val)->u.opaque;
    uint32_t i;

    if (w == NULL)
        return;
    for (i = 0; w->v != NULL && i < w->n; i++)
        JS_MarkValue(rt, w->v[i], mark_func);
    JS_MarkValue(rt, w->names.index, mark_func);
    JS_MarkValue(rt, w->obj, mark_func);
    JS_MarkValue(rt, w->inst, mark_func);
}

/* The names of a frame for an expression: what all the views together have. */
static int js_wasm_names_get_own(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst obj, JSAtom prop)
{
    static const char *const from[] = { "memories", "locals", "tables", "functions", "globals" };
    unsigned i;

    if (JS_AtomGetKind(ctx, prop) != JS_ATOM_KIND_STRING)
        return false;
    for (i = 0; i < countof(from); i++) {
        JSValue v = jd_own(ctx, obj, from[i]);
        int r;

        if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
            continue;
        r = js_wasm_view_get_own(ctx, desc, v, prop);
        if (r != 0)
            return r;
    }
    return false;
}

static JSClassExoticMethods js_wasm_view_methods = { .get_own_property = js_wasm_view_get_own, .get_own_property_names = js_wasm_view_names };
static JSClassExoticMethods js_wasm_names_methods = { .get_own_property = js_wasm_names_get_own };

static int jd_classes(JSContext *ctx)
{
    static const JSClassDef value = { "Object" }, names = { "Object", .exotic = &js_wasm_names_methods },
        view = { "Object", .finalizer = js_wasm_view_finalizer, .gc_mark = js_wasm_view_mark, .exotic = &js_wasm_view_methods };
    JSRuntime *rt = ctx->rt;
    JWStore *st = rt->wasm;

    JS_NewClassID(rt, &st->value_cls);
    JS_NewClassID(rt, &st->view_cls);
    JS_NewClassID(rt, &st->names_cls);
    if ((!JS_IsRegisteredClass(rt, st->value_cls) && JS_NewClass(rt, st->value_cls, &value) < 0) ||
        (!JS_IsRegisteredClass(rt, st->view_cls) && JS_NewClass(rt, st->view_cls, &view) < 0) ||
        (!JS_IsRegisteredClass(rt, st->names_cls) && JS_NewClass(rt, st->names_cls, &names) < 0)) {
        JS_ThrowOutOfMemory(ctx);
        return -1;
    }
    return 0;
}

/* What the class of the object is called, or NULL if it is none of these. */
static const char *js_wasm_debug_class(JSRuntime *rt, const JSObject *p)
{
    static const char name[JWN_ALL][10] = { "Functions", "Tables", "Memories", "Globals", "Locals", "Stack", "Struct", "Array" };

    static const char object[JO_FUNC][10] = { "Module", "Instance", "Memory", "Table", "Global", "Tag", "Exception" };
    int i;

    if (rt->wasm == NULL)
        return NULL;
    for (i = 0; i < JO_FUNC; i++)
        if (JS_CLASS(p) == rt->wasm->cls[i])
            return object[i];
    if (rt->wasm->view_cls == JS_INVALID_CLASS_ID || JS_CLASS(p) != rt->wasm->view_cls || p->u.opaque == NULL)
        return NULL;
    return name[((const JWView *)p->u.opaque)->kind];
}

static JSValue jd_view(JSContext *ctx, JWOwner *own, int kind, JWView **pw)
{
    JWView *w = js_mallocz(ctx, sizeof(*w));
    JSValue o;

    if (w == NULL)
        return JS_EXCEPTION;
    o = JS_NewObjectProtoClass(ctx, JS_NULL, ctx->rt->wasm->view_cls);
    if (JS_IsException(o)) {
        js_free(ctx, w);
        return o;
    }
    w->kind = (uint8_t)kind;
    w->own = own;
    w->inst = own != NULL ? js_dup(JS_MKPTR(JS_TAG_OBJECT, own->obj)) : JS_UNDEFINED;
    w->obj = w->names.index = JS_UNDEFINED;
    w->n = kind < JWN_COUNT ? jd_count(own->m, kind) : 0;
    JS_VALUE_GET_OBJ(o)->u.opaque = w;
    JS_SET_EXTENSIBLE(JS_VALUE_GET_OBJ(o), kind == JWN_ARRAY); /* it gets a length */
    if (pw != NULL)
        *pw = w;
    return o;
}

#if QJS_WASM_GC
/* What a struct or an array has in it. `*ptype`: its type, as a string. */
static JSValue jd_object(JSContext *ctx, JWOwner *own, JSValueConst v, const JWObj *obj, JSValue *ptype)
{
    const JWStore *st = ctx->rt->wasm;
    const JWModule *m = own != NULL ? own->m : NULL;
    const int arr = obj->type->kind == JWT_ARRAY;
    uint32_t sig, i = 0;
    JWView *w;
    JSValue o;
    DynBuf d;

    for (sig = 0; sig < st->nsigs && st->sigs[sig] != obj->type; sig++)
        ;
    if (m != NULL && m->sigs != NULL)
        while (i < m->ntypes && m->sigs[i] != sig)
            i++;
    if (m == NULL || m->sigs == NULL || i == m->ntypes)
        m = NULL;                   /* the type of another module */
    o = jd_view(ctx, own, arr ? JWN_ARRAY : JWN_STRUCT, &w);
    if (JS_IsException(o))
        return o;
    w->obj = js_dup(v);
    w->n = arr ? obj->n : obj->type->np;
    if (arr) {
        if (JS_DefinePropertyValueStr(ctx, o, "length", js_uint32(w->n), JS_PROP_ENUMERABLE) < 0)
            goto fail;
    } else {
        w->names.n = w->n;
        if (jd_inner_names(ctx, m, 10, i, "field", &w->names) < 0)
            goto fail;
    }
    JS_SET_EXTENSIBLE(JS_VALUE_GET_OBJ(o), false);

    js_dbuf_init(ctx, &d);
    if (m != NULL) {
        JWBytes b = jd_names_part(m, 4);
        uint32_t count = jd_leb(&b);
        bool found = false;

        while (count-- != 0 && b.p < b.end && !found) {
            const uint32_t at = jd_leb(&b);
            const JWBytes s = jd_part(&b);

            if (at == i && s.p != s.end) {
                dbuf_putstr(&d, "(ref $");
                dbuf_put(&d, s.p, (size_t)(s.end - s.p));
                dbuf_putstr(&d, ")");
                found = true;
            }
        }
        if (!found)
            dbuf_printf(&d, "(ref $type%u)", i);
    } else {
        dbuf_printf(&d, "(ref $canon%u)", sig);
    }
    *ptype = dbuf_error(&d) ? JS_ThrowOutOfMemory(ctx) : JS_NewStringLen(ctx, (const char *)d.buf, d.size);
    dbuf_free(&d);
    if (!JS_IsException(*ptype))
        return o;
    *ptype = JS_UNDEFINED;
fail:
    JS_FreeValue(ctx, o);
    return JS_EXCEPTION;
}
#endif

/* ---- a frame ---- */

/* How many operands the call at `p` takes from the stack: they are the callee's now. */
static uint32_t jd_call_args(const JWModule *m, uint32_t at)
{
    JWBytes b = { m->bytes + at, m->bytes + m->len };
    const int op = *b.p++;
    const uint32_t i = jd_leb(&b);

    switch (op) {
    case 0x10: case 0x12: return m->types[m->ftype[i]].np;
    case 0x11: case 0x13: case 0x14: case 0x15: return m->types[i].np + 1;
    default: return 0;
    }
}

/* The function a frame is in, without the imported ones, and the instruction it is at. -1 if it has none yet. */
static int jd_frame_place(const JSDebugFrame *f, uint32_t *pat)
{
    const JWModule *m = ((JWInstance *)f->wasm)->own->m;
    JSDebugFrameInfo info = { 0 };
    uint32_t lo = 0, hi = m->nfuncs - m->nimpf;

    js_wasm_debug_info(f, &info);
    if (info.col <= 0)
        return -1;
    *pat = (uint32_t)info.col - 1;
    while (lo < hi) {               /* the last body that starts at it or in front of it */
        const uint32_t mid = (lo + hi) / 2;

        if (m->body[mid].off <= *pat)
            lo = mid + 1;
        else
            hi = mid;
    }
    return (int)lo - 1;
}

/* What the frame has where: its code is translated again up to there, so that nothing has to be kept for it. -1 with an exception; else the number
   of its function. The values of `probe` are from malloc. */
static int jd_probe(JSContext *ctx, const JSDebugFrame *f, int level, JWProbe *probe)
{
    const JWModule *m = ((JWInstance *)f->wasm)->own->m;
    int func;

    memset(probe, 0, sizeof(*probe));
    func = jd_frame_place(f, &probe->at);
    if (func < 0) {
        JS_ThrowInternalError(ctx, "the frame is not at an instruction");
        return -1;
    }
    jw_ifn_free(jw_translate(m, (uint32_t)func, probe));
    if (!probe->found) {
        jw_free(probe->v);
        probe->v = NULL;
        JS_ThrowOutOfMemory(ctx);
        return -1;
    }
    if (level != 0) {
        const uint32_t n = jd_call_args(m, probe->at);

        probe->nstack -= n < probe->nstack ? n : probe->nstack;
    }
    return func;
}

/* The locals or the expression stack of a frame. */
static JSValue jd_frame_view(JSContext *ctx, const JSDebugFrame *f, const JWProbe *probe, uint32_t func, int kind)
{
    JWOwner *own = ((JWInstance *)f->wasm)->own;
    const JWModule *m = own->m;
    const JWSlot *fp = f->wasm_fp;
    const JWProbeVal *from = kind == JWN_STACK ? probe->v + probe->nlocals : probe->v;
    const uint32_t n = kind == JWN_STACK ? probe->nstack : probe->nlocals;
    JWView *w;
    JSValue o = jd_view(ctx, own, kind, &w);
    uint32_t i;

    if (JS_IsException(o))
        return o;
    w->v = js_mallocz(ctx, (n + 1) * sizeof(*w->v));
    if (w->v == NULL)
        goto fail;
    for (i = 0; i < n; i++) {
        w->v[i] = jd_value(ctx, own, from[i].type, &fp[from[i].slot].u);
        if (JS_IsException(w->v[i]))
            goto fail;
        w->n = i + 1;
    }
    if (kind == JWN_LOCALS) {
        w->names.n = n;
        if (jd_inner_names(ctx, m, 2, m->nimpf + func, "var", &w->names) < 0)
            goto fail;
    }
    return o;
fail:
    JS_FreeValue(ctx, o);
    return JS_EXCEPTION;
}

static const struct { uint8_t kind; char name[10], slot[14]; } jd_part_of[JWN_COUNT] = {
    { JWN_FUNC, "functions", "[[Functions]]" }, { JWN_GLOBAL, "globals", "[[Globals]]" },
    { JWN_MEMORY, "memories", "[[Memories]]" }, { JWN_TABLE, "tables", "[[Tables]]" },
};

static JSValue jd_module(JSContext *ctx, JWOwner *own)
{
    JSValue mod = jw_object(ctx, JS_UNDEFINED, JO_MODULE, own->m);

    if (!JS_IsException(mod))
        own->m->refs++;
    return mod;
}

/* `o` gets the parts of the instance; with `all` also those that are empty. */
static int jd_put_instance(JSContext *ctx, JSValueConst o, JWOwner *own, int all)
{
    JSValue mod;
    int i;

    if (JS_DefinePropertyValueStr(ctx, o, "instance", js_dup(JS_MKPTR(JS_TAG_OBJECT, own->obj)), JS_PROP_ENUMERABLE) < 0)
        return -1;
    mod = jd_module(ctx, own);
    if (JS_IsException(mod) || JS_DefinePropertyValueStr(ctx, o, "module", mod, JS_PROP_ENUMERABLE) < 0)
        return -1;
    for (i = 0; i < JWN_COUNT; i++) {
        JSValue v;

        if (!all && jd_count(own->m, jd_part_of[i].kind) == 0)
            continue;
        v = jd_view(ctx, own, jd_part_of[i].kind, NULL);
        if (JS_IsException(v) || JS_DefinePropertyValueStr(ctx, o, jd_part_of[i].name, v, JS_PROP_ENUMERABLE) < 0)
            return -1;
    }
    return 0;
}

/* What is inside of an instance, a module or a table, for JS_GetDebugInternals(). -1 with an exception. */
/* The memory whose bytes the ArrayBuffer has, or undefined */
static JSValue js_wasm_debug_memory_of(const JSArrayBuffer *ab)
{
    const JWMemory *m = ab->realloc_func == jw_buffer_release ? ab->opaque : NULL;

    return m != NULL && m->object != NULL ? js_dup(JS_MKPTR(JS_TAG_OBJECT, m->object)) : JS_UNDEFINED;
}

static int js_wasm_debug_internals(JSContext *ctx, JSValue list, uint32_t *pn, JSValueConst v)
{
    JWStore *st = ctx->rt->wasm;
    const JSClassID id = JS_GetClassID(v);
    int r = 0, i;

    if (st == NULL || JS_GetOpaque(v, id) == NULL)
        return 0;
    if (id == st->cls[JO_INSTANCE]) {
        JWOwner *own = JS_GetOpaque(v, id);

        if (jd_classes(ctx) < 0)
            return -1;
        r |= insp_add2(ctx, list, pn, "[[Module]]", jd_module(ctx, own));
        for (i = 0; i < JWN_COUNT; i++)
            if (jd_count(own->m, jd_part_of[i].kind) != 0)
                r |= insp_add2(ctx, list, pn, jd_part_of[i].slot, jd_view(ctx, own, jd_part_of[i].kind, NULL));
    } else if (id == st->cls[JO_MODULE]) {
        r |= insp_add2(ctx, list, pn, "[[Exports]]", js_wasm_module_list(ctx, JS_UNDEFINED, 1, &v, JWL_EXPORTS));
        r |= insp_add2(ctx, list, pn, "[[Imports]]", js_wasm_module_list(ctx, JS_UNDEFINED, 1, &v, JWL_IMPORTS));
    } else if (id == st->cls[JO_TABLE]) {
        const JWTable *t = JS_GetOpaque(v, id);
        JSValue a;
        uint32_t k;

        if (jd_classes(ctx) < 0)
            return -1;
        a = JS_NewArray(ctx);
        if (JS_IsException(a) || JS_SetPrototype(ctx, a, JS_NULL) < 0)
            r = -1;
        for (k = 0; r == 0 && k < t->n; k++) {
            uint64_t w = t->v[k];
            JSValue e = jd_value(ctx, NULL, t->type, &w);

            if (JS_IsException(e) || JS_DefinePropertyValueUint32(ctx, a, k, e, JS_PROP_C_W_E) < 0)
                r = -1;
        }
        if (r != 0) {
            JS_FreeValue(ctx, a);
            return -1;
        }
        r = insp_add2(ctx, list, pn, "[[Entries]]", a);
    }
    return r;
}

/* The three scopes of a frame; their number, or -1 with an exception. */
static int js_wasm_debug_scopes(JSContext *ctx, const JSDebugFrame *f, int level, JSDebugScope **pscopes)
{
    static const char *const kind[3] = { "wasm-expression-stack", "local", "module" };
    JWOwner *own = ((JWInstance *)f->wasm)->own;
    JSDebugScope *s;
    JWProbe probe;
    JSValue v;
    int i, func;

    if (jd_classes(ctx) < 0 || (func = jd_probe(ctx, f, level, &probe)) < 0)
        return -1;
    s = js_mallocz(ctx, 3 * sizeof(*s));
    if (s == NULL) {
        jw_free(probe.v);
        return -1;
    }
    for (i = 0; i < 3; i++) {
        s[i].kind = kind[i];
        s[i].name = JS_ATOM_NULL;
        s[i].object = JS_UNDEFINED;
        s[i].variables = JS_DEBUG_SCOPE_AVAILABLE;
    }
    s[1].object = jd_frame_view(ctx, f, &probe, (uint32_t)func, JWN_LOCALS);
    v = JS_IsException(s[1].object) ? JS_EXCEPTION : jd_frame_view(ctx, f, &probe, (uint32_t)func, JWN_STACK);
    jw_free(probe.v);
    if (JS_IsException(v))
        goto fail;
    s[0].object = JS_NewObjectProto(ctx, JS_NULL);
    if (JS_IsException(s[0].object)) {
        JS_FreeValue(ctx, v);
        goto fail;
    }
    if (JS_DefinePropertyValueStr(ctx, s[0].object, "stack", v, JS_PROP_ENUMERABLE) < 0)
        goto fail;
    s[2].object = JS_NewObjectProto(ctx, JS_NULL);
    if (JS_IsException(s[2].object) || jd_put_instance(ctx, s[2].object, own, 0) < 0)
        goto fail;
    *pscopes = s;
    return 3;
fail:
    JS_FreeDebugScopes(ctx, s, 3);
    return -1;
}

/* An evaluation at a frame of wasm, which has no JavaScript scope to do it in: a small function has the names in a `with`, and calls this from
   there, so that the text itself is evaluated as at any other frame. */
typedef struct JWEval { struct JWEval *prev; const char *input, *filename; size_t len; } JWEval;

static JSValue js_wasm_debug_body(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JWStore *st = ctx->rt->wasm;
    JWEval *e = st->eval;
    JSDebugFrame f;
    JSValue v;
    int level;

    (void)this_val; (void)argc; (void)argv;
    if (e == NULL)
        return JS_UNDEFINED;
    for (level = 0; js_debug_find_frame(ctx->rt, level, &f); level++)
        if (js_debug_frame_fn(&f) != NULL)
            break;
    st->eval = NULL;                /* the text can get at the function, but not call this again */
    v = JS_EvalInDebugScope(ctx, level, 0, e->input, e->len, e->filename);
    st->eval = e;
    return v;
}

static JSValue js_wasm_debug_eval(JSContext *ctx, const JSDebugFrame *f, int level, const char *input, size_t len, const char *filename)
{
    static const char text[] = "(function(){with(arguments[0])return arguments[1]()})";
    JSRuntime *rt = ctx->rt;
    JWStore *st = rt->wasm;
    JWOwner *own = ((JWInstance *)f->wasm)->own;
    JWEval e = { st->eval, input, filename, len };
    JSValue arg[2] = { JS_UNDEFINED, JS_UNDEFINED }, fn, r = JS_EXCEPTION;
    JWProbe probe;
    int kind, func;

    if (jd_classes(ctx) < 0 || (func = jd_probe(ctx, f, level, &probe)) < 0)
        return JS_EXCEPTION;
    arg[0] = JS_NewObjectProtoClass(ctx, JS_NULL, st->names_cls);
    if (JS_IsException(arg[0]) || jd_put_instance(ctx, arg[0], own, 1) < 0)
        goto done;
    for (kind = JWN_LOCALS; kind <= JWN_STACK; kind++) {
        JSValue v = jd_frame_view(ctx, f, &probe, (uint32_t)func, kind);

        if (JS_IsException(v) || JS_DefinePropertyValueStr(ctx, arg[0], kind == JWN_LOCALS ? "locals" : "stack", v, JS_PROP_ENUMERABLE) < 0)
            goto done;
    }
    arg[1] = JS_NewCFunction(ctx, js_wasm_debug_body, "", 0);
    if (JS_IsException(arg[1]))
        goto done;
    fn = js_debug_hidden_eval(ctx, -1, text, sizeof(text) - 1);
    if (JS_IsException(fn))
        goto done;
    st->eval = &e;
    r = JS_Call(ctx, fn, JS_UNDEFINED, 2, (JSValueConst *)arg);
    st->eval = e.prev;
    JS_FreeValue(ctx, fn);
done:
    jw_free(probe.v);
    JS_FreeValue(ctx, arg[0]);
    JS_FreeValue(ctx, arg[1]);
    return r;
}

/* The name of a frame's function: a string, or an exception. */
static JSValue js_wasm_debug_name(JSContext *ctx, const JSDebugFrame *f)
{
    JWOwner *own = ((JWInstance *)f->wasm)->own;
    uint32_t at;
    const int i = jd_frame_place(f, &at);

    return i < 0 ? JS_UNDEFINED : jd_func_name(ctx, own, own->m->nimpf + (uint32_t)i);
}

/* The text of an exported function; undefined if it is none. */
static JSValue js_wasm_debug_text(JSContext *ctx, JSValueConst v)
{
    JWFunc *f = ctx->rt->wasm != NULL ? jw_exported(ctx, v) : NULL;
    JSValue name, r;
    const char *s;
    DynBuf d;

    if (f == NULL)
        return JS_UNDEFINED;
    f = jw_origin(f);
    name = jd_func_name(ctx, jw_home(f)->own, f->idx & JWF_IDX);
    s = JS_IsException(name) ? NULL : JS_ToCString(ctx, name);
    JS_FreeValue(ctx, name);
    if (s == NULL)
        return JS_EXCEPTION;
    js_dbuf_init(ctx, &d);
    dbuf_putstr(&d, "function ");
    dbuf_putstr(&d, s);
    dbuf_putstr(&d, "() { [native code] }");
    r = dbuf_error(&d) ? JS_ThrowOutOfMemory(ctx) : JS_NewStringLen(ctx, (const char *)d.buf, d.size);
    dbuf_free(&d);
    JS_FreeCString(ctx, s);
    return r;
}
#endif
