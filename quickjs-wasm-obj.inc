/*
 * WebAssembly: objects of structs and arrays. Part of quickjs-wasm-rt.inc.
 *
 * An object is on the engine's list of things the cycle collector looks at, with a type of its own there. As a value it has the tag of an
 * object, as a captured variable has too, so what counts, releases and marks values does the same for it. It never gets to JavaScript: that sees
 * an object of class JO_OBJECT, which has a reference to it.
 *
 * One of a type without references cannot be part of a cycle: it is on the list of things the collector does not look at.
 *
 * A new one belongs to the list of kept values, as a reference does that comes from outside. jw_sweep releases it when nothing on the stack names it.
 */
typedef struct JWObj {
    JSGCObjectHeader header;
    const JWType *type;
    uint32_t n;                     /* elements of an array; the fields of a struct start here */
} JWObj;
_Static_assert(offsetof(JWObj, type) == JW_OBJ_TYPE && offsetof(JWObj, n) == JW_OBJ_LEN && JW_OBJ_LEN == JW_OBJ_FIELDS, "code has these");
_Static_assert((int)offsetof(JSMallocBlockHeader, ref_count) - (int)offsetof(JSMallocBlockHeader, user_data) == JW_OBJ_COUNT, "and this");
_Static_assert((uint64_t)JS_MKVAL(JS_TAG_INT, 0) == JW_I31 && JS_TAG_OBJECT == 0 && JS_TAG_FUNCTION_BYTECODE == JW_ANY_OBJ && JS_TAG_MODULE == JW_ANY_INT, "of values");

#define JW_MAX_OBJ      (1u << 30)          /* bytes */
#define JW_FRESH_MAX    (16u << 20)         /* after so many bytes of new objects the stack is searched */

static inline uint8_t *jw_elem_at(const JWObj *o, uint32_t i) { return (uint8_t *)o + JW_OBJ_ELEMS + (size_t)i * jw_size_of(o->type->v[0]); }

/* A new reference in memory to what `v` names, and the end of one. A function counts the memory it is in too: when garbage with cycles is freed, the
   instance may go first. */
static void jw_count(JWVal type, uint64_t v)
{
    if (jw_top(type) == JWT_FUNCREF && v != 0)
        jw_home((JWFunc *)(uintptr_t)v)->own->refs++;
    (void)jw_hold(type, v);
}
static void jw_uncount(JSRuntime *rt, JWVal type, uint64_t v)
{
    JWOwner *own = jw_top(type) == JWT_FUNCREF && v != 0 ? jw_home((JWFunc *)(uintptr_t)v)->own : NULL;

    jw_drop(rt, jw_held(type, v));
    if (own != NULL)
        jw_owner_put(rt, own);
}

/* Memory gives up `v`, which is not null, of the kind `any`. */
static inline void jw_give(JSRuntime *rt, uint64_t v)
{
    if (v >> 48 == 0 && JS_REF_COUNT((JWObj *)(uintptr_t)v) > 1)
        JS_REF_COUNT((JWObj *)(uintptr_t)v)--;
    else if (v >> 48 != JW_I31 >> 48)
        jw_drop(rt, jw_held(JWT_ANYREF, v));
}

static void jw_put_ref(JSRuntime *rt, JWVal type, uint64_t *p, uint64_t v)
{
    uint64_t old = *p;

    if (jw_top(type) == JWT_ANYREF && v >> 48 == 0) {
        if (v != 0)
            JS_REF_COUNT((JWObj *)(uintptr_t)v)++;
        *p = v;
        if (old != 0)
            jw_give(rt, old);
        return;
    }
    jw_count(type, v);
    *p = v;
    jw_uncount(rt, type, old);
}

/* The references an object has, one after the other. */
#define JW_EACH_REF(o, t, p, body) \
    do { \
        const JWType *ty_ = (o)->type; \
        uint32_t i_, n_ = !ty_->refs ? 0 : ty_->kind == JWT_ARRAY ? (o)->n : ty_->np; \
        for (i_ = 0; i_ < n_; i_++) { \
            JWVal t = ty_->v[ty_->kind == JWT_ARRAY ? 0 : i_]; \
            uint64_t *p = (uint64_t *)(void *)(ty_->kind == JWT_ARRAY ? jw_elem_at(o, i_) : (uint8_t *)(o) + ty_->off[i_]); \
            if (jw_is_ref(t)) \
                body; \
        } \
    } while (0)

/* The same for a type whose references are all of the kind `any`: `v` is each that is not null. */
#define JW_EACH_ANY(o, v, body) \
    do { \
        const JWType *ty_ = (o)->type; \
        int arr_ = ty_->kind == JWT_ARRAY; \
        uint32_t i_, n_ = arr_ ? (o)->n : ty_->nat; \
        for (i_ = 0; i_ < n_; i_++) { \
            uint64_t v = *(const uint64_t *)(const void *)((const uint8_t *)(o) + (arr_ ? JW_OBJ_ELEMS + 8 * (size_t)i_ : ty_->at[i_])); \
            if (v != 0) \
                body; \
        } \
    } while (0)

static void js_wasm_obj_mark(JSRuntime *rt, JSGCObjectHeader *h, JS_MarkFunc *mark_func)
{
    JWObj *o = (JWObj *)h;

    if (!o->type->refs)
        return;
    if (o->type->simple) {
        JW_EACH_ANY(o, v, {
            if (v >> 48 == 0)
                mark_func(rt, &((JWObj *)(uintptr_t)v)->header);
            else
                JS_MarkValue(rt, jw_held(JWT_ANYREF, v), mark_func);
        });
        return;
    }
    JW_EACH_REF(o, t, p, JS_MarkValue(rt, jw_held(t, *p), mark_func));
}

static void js_wasm_obj_free(JSRuntime *rt, JSGCObjectHeader *h)
{
    JWObj *o = (JWObj *)h;

    if (o->type->refs) {
        if (o->type->simple)
            JW_EACH_ANY(o, v, jw_give(rt, v));
        else
            JW_EACH_REF(o, t, p, jw_uncount(rt, t, *p));
    }
    remove_gc_object(h);
    if (rt->gc_phase == JS_GC_PHASE_REMOVE_CYCLES && JS_REF_COUNT(h) != 0)
        list_add_tail(&h->link, &rt->gc_zero_ref_count_list);
    else
        js_free_rt(rt, o);
}

/* Nothing has `h` any more. What it alone had is put behind it, so a long list needs no stack. */
static void js_wasm_obj_zero(JSRuntime *rt, JSGCObjectHeader *h)
{
    JWStore *st = rt->wasm;

    if (rt->gc_phase == JS_GC_PHASE_REMOVE_CYCLES && !JS_GC_NOTRACE(h))
        return;                     /* it is garbage already */
    list_del(&h->link);
    list_add_tail(&h->link, &st->dead);
    if (st->freeing)
        return;
    st->freeing = 1;
    while (!list_empty(&st->dead))
        js_wasm_obj_free(rt, list_entry(st->dead.next, JSGCObjectHeader, link));
    st->freeing = 0;
}

/* An object of type `type`, a number of this runtime: all fields are 0 or null. NULL with an exception. */
static JWObj *jw_obj_new(JSContext *ctx, uint32_t type, uint32_t n)
{
    JSRuntime *rt = ctx->rt;
    JWStore *st = rt->wasm;
    const JWType *t = st->sigs[type];
    uint64_t size = t->kind == JWT_STRUCT ? t->off[t->np] : JW_OBJ_ELEMS + (uint64_t)n * jw_size_of(t->v[0]);
    JWObj *o;

    if (size > JW_MAX_OBJ) {
        jw_throw(ctx, JO_RUNTIME_ERROR, "requested new array is too large");
        return NULL;
    }
    if (st->depth != 0 && (st->nkeep > st->limkeep || st->fresh > JW_FRESH_MAX))
        jw_sweep(rt);
    st->fresh += size;
    js_trigger_gc(rt, size);
    o = js_malloc_rt(rt, size);
    if (o == NULL) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    memset(o, 0, size);
    o->type = t;
    if (t->kind == JWT_ARRAY)
        o->n = n;
    if (!t->simple)
        JW_EACH_REF(o, f, p, if (jw_top(f) == JWT_EXTERNREF) *p = (uint64_t)JS_NULL);
    JS_REF_COUNT(o) = 1;
    if (t->refs) {
        add_gc_object(rt, &o->header, JS_GC_OBJ_TYPE_WASM);
    } else {
        JS_GC_MARK(o) = 0;
        JS_GC_TYPE(o) = JS_GC_OBJ_TYPE_WASM;
        JS_GC_NOTRACE(o) = 1;
        list_add_tail(&o->header.link, &rt->gc_notrace_list);
    }
    st->has_objs = 1;
    (void)jw_keep(rt, JS_MKPTR(JS_TAG_OBJECT, o));
    return o;
}

/* Is `v` of type `t`, of this runtime? */
static int jw_is_of(const JWStore *st, JWVal t, uint64_t v)
{
    uint32_t top = (uint32_t)jw_top(t), kind = jw_kind(t), tag = (uint32_t)(v >> 48);

    if (v == (top == JWT_EXTERNREF ? (uint64_t)JS_NULL : 0))
        return !(t & JWR_NONNULL);
    if (kind == top && t >> JWR_SHIFT == 0)
        return 1;
    if (top == JWT_FUNCREF)
        return jw_rsub(st, jw_sig_ref(jw_origin((JWFunc *)(uintptr_t)v)->sig), t);
    if (top != JWT_ANYREF)
        return 0;
    if (tag == JS_TAG_INT)
        return kind == JWT_EQREF || kind == JWT_I31REF;
    if (tag != 0)
        return 0;
    {
        const JWType *o = ((const JWObj *)(uintptr_t)v)->type;

        if (t >> JWR_SHIFT == 0)
            return kind == JWT_EQREF || kind == o->kind;
        t = (t >> JWR_SHIFT) - 1;
        return st->sigs[t] == o || (st->sigs[t]->depth < o->depth && jw_supers(o)[st->sigs[t]->depth] == t);
    }
}

/* ---- to JavaScript and back ---- */

/* The object JavaScript has for one of wasm, which knows it by its address. */
typedef struct JWWrap { struct JWWrap *next; JSObject *js; JWObj *obj; } JWWrap;

static JWWrap **jw_wrap_at(JWStore *st, const JWObj *o)
{
    JWWrap **p = &st->wraps[(uint32_t)((uintptr_t)o >> 4) * 0x9e3779b1u & (st->capwraps - 1)];

    while (*p != NULL && (*p)->obj != o)
        p = &(*p)->next;
    return p;
}

static JSValue jw_wrapped(JSContext *ctx, JWObj *o)
{
    JSRuntime *rt = ctx->rt;
    JWStore *st = rt->wasm;
    JWWrap *w, **p;
    JSValue v;

    if (st->nwraps >= st->capwraps) {
        uint32_t cap = st->capwraps * 2 + (st->capwraps == 0) * 64, i, old = st->capwraps;
        JWWrap **to = js_mallocz_rt(rt, cap * sizeof(*to)), **from = st->wraps;

        if (to == NULL)
            return JS_ThrowOutOfMemory(ctx);
        st->wraps = to;
        st->capwraps = cap;
        for (i = 0; i < old; i++)
            while ((w = from[i]) != NULL) {
                from[i] = w->next;
                w->next = NULL;
                *jw_wrap_at(st, w->obj) = w;
            }
        js_free_rt(rt, from);
    }
    if ((w = *jw_wrap_at(st, o)) != NULL)
        return js_dup(JS_MKPTR(JS_TAG_OBJECT, w->js));
    w = js_malloc(ctx, sizeof(*w));
    if (w == NULL)
        return JS_EXCEPTION;
    v = JS_NewObjectProtoClass(ctx, JS_NULL, st->cls[JO_OBJECT]);
    if (JS_IsException(v)) {
        js_free(ctx, w);
        return v;
    }
    JS_VALUE_GET_OBJ(v)->extensible = 0;
    w->next = NULL;
    w->js = JS_VALUE_GET_OBJ(v);
    w->obj = o;
    JS_REF_COUNT(o)++;
    p = jw_wrap_at(st, o);
    *p = w;
    st->nwraps++;
    JS_SetOpaque(v, w);
    return v;
}

/* Is `p` what JavaScript has for a struct or an array? */
static bool js_is_wasm_object(JSRuntime *rt, const JSObject *p)
{
    return rt->wasm != NULL && p->class_id == rt->wasm->cls[JO_OBJECT];
}

/* JavaScript sees nothing of what is in the object, and says so also where it is silent about other objects that take no properties. */
static int js_wasm_object_set(JSContext *ctx, JSValueConst obj, JSAtom atom, JSValueConst value, JSValueConst receiver, int flags)
{
    JS_ThrowTypeError(ctx, "WebAssembly objects are opaque");
    return -1;
}
static int js_wasm_object_delete(JSContext *ctx, JSValueConst obj, JSAtom prop)
{
    JS_ThrowTypeError(ctx, "WebAssembly objects are opaque");
    return -1;
}
static JSClassExoticMethods js_wasm_object_methods = { .delete_property = js_wasm_object_delete, .set_property = js_wasm_object_set };

static void js_wasm_object_finalizer(JSRuntime *rt, JSValueConst val)
{
    JWStore *st = rt->wasm;
    JWWrap *w = JS_GetOpaque(val, st->cls[JO_OBJECT]);
    JWObj *o;

    if (w == NULL)
        return;
    o = w->obj;
    *jw_wrap_at(st, o) = w->next;
    st->nwraps--;
    js_free_rt(rt, w);
    jw_drop(rt, JS_MKPTR(JS_TAG_OBJECT, o));
}

static void js_wasm_object_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JWWrap *w = JS_GetOpaque(val, rt->wasm->cls[JO_OBJECT]);

    if (w != NULL)
        mark_func(rt, &w->obj->header);
}

/* A value of JavaScript as a reference of type `any`. No reference is taken. */
static uint64_t jw_to_any(JSRuntime *rt, JSValueConst v)
{
    int tag = JS_VALUE_GET_TAG(v);

    if (tag == JS_TAG_NULL)
        return 0;
    if (tag == JS_TAG_OBJECT) {
        JWWrap *w = JS_GetOpaque(v, rt->wasm->cls[JO_OBJECT]);

        return w != NULL ? (uintptr_t)w->obj : (uint64_t)v | (uint64_t)JW_ANY_OBJ << 48;
    }
    if (JS_TAG_IS_FLOAT64(tag)) {
        double d = JS_VALUE_GET_FLOAT64(v);

        if (!(d >= -0x40000000 && d < 0x40000000 && d == (double)(int32_t)d && (d != 0 || !signbit(d))))
            return (uint64_t)v;
        v = JS_MKVAL(JS_TAG_INT, (int32_t)d);
        tag = JS_TAG_INT;
    }
    if (tag == JS_TAG_INT && (uint32_t)JS_VALUE_GET_INT(v) + 0x40000000u >= 0x80000000u)
        return (uint64_t)JW_ANY_INT << 48 | (uint32_t)JS_VALUE_GET_INT(v);
    return (uint64_t)v;
}

/* The other way: a new reference, or an exception. */
static JSValue jw_from_any(JSContext *ctx, uint64_t v)
{
    if (v == 0)
        return JS_NULL;
    return v >> 48 == 0 ? jw_wrapped(ctx, (JWObj *)(uintptr_t)v) : js_dup(jw_held(JWT_ANYREF, v));
}

/* ---- what code calls ---- */

static uint64_t JJ_CC jwh_OBJ_NEW(JWInstance *in, uint32_t type, uint32_t n)
{
    JWObj *o = jw_obj_new(in->own->ctx, in->own->m->sigs[type], n);

    if (o == NULL)
        jw_unwind(in->own->ctx->rt);           /* no code catches that there is no memory */
    return (uintptr_t)o;
}

/* `at`: where the field is in the object; `top`: jw_top of its type */
static void JJ_CC jwh_REF_SET(JWInstance *in, uint64_t obj, uint64_t at, uint64_t v, uint32_t top)
{
    jw_put_ref(in->own->ctx->rt, top, (uint64_t *)(void *)((uint8_t *)(uintptr_t)obj + at), v);
}

/* Elements `i` up to `i` + `n` of an array. */
static inline __attribute__((always_inline)) uint8_t *jw_elems(JWInstance *in, const JWObj *o, uint32_t i, uint32_t n)
{
    if ((uint64_t)i + n > o->n)
        jw_trap(in, JWTR_ARRAY);
    return jw_elem_at(o, i);
}

/* A number with a fraction or a vector is in in->results. */
static void JJ_CC jwh_ARR_FILL(JWInstance *in, uint64_t obj, uint32_t i, uint64_t v, uint32_t n)
{
    JWObj *o = (JWObj *)(uintptr_t)obj;
    uint8_t *p = jw_elems(in, o, i, n);
    JWVal t = o->type->v[0];
    uint32_t size = jw_size_of(t), k;

    for (k = 0; k < n; k++, p += size)
        if (jw_is_ref(t))
            jw_put_ref(in->own->ctx->rt, t, (uint64_t *)(void *)p, v);
        else
            memcpy(p, jw_is_fp((int)jw_kind(t)) ? (const void *)in->results : &v, size);
}

/* `at`: the first element written, above it the first one read */
static void JJ_CC jwh_ARR_COPY(JWInstance *in, uint64_t to, uint64_t from, uint64_t at, uint32_t n)
{
    JWObj *a = (JWObj *)(uintptr_t)to, *b = (JWObj *)(uintptr_t)from;
    uint8_t *d = jw_elems(in, a, (uint32_t)at, n), *s = jw_elems(in, b, (uint32_t)(at >> 32), n);
    JWVal t = a->type->v[0];
    uint32_t k;

    if (!jw_is_ref(t))
        memmove(d, s, (size_t)n * jw_size_of(t));
    else
        for (k = 0; k < n; k++) {
            uint32_t e = 8 * (d <= s ? k : n - 1 - k);

            jw_put_ref(in->own->ctx->rt, t, (uint64_t *)(void *)(d + e), *(const uint64_t *)(const void *)(s + e));
        }
}

/* `at`: the first element, above it the first byte or item of the segment */
static void JJ_CC jwh_ARR_DATA(JWInstance *in, uint64_t obj, uint32_t seg, uint64_t at, uint32_t n)
{
    const JWModule *m = in->own->m;
    JWObj *o = (JWObj *)(uintptr_t)obj;
    uint8_t *p = jw_elems(in, o, (uint32_t)at, n);
    uint64_t len = in->own->dropped[m->nelems + seg] ? 0 : m->datas[seg].len, size = (uint64_t)n * jw_size_of(o->type->v[0]);

    if ((at >> 32) + size > len)
        jw_trap(in, JWTR_DATA_SEG);
    memcpy(p, m->bytes + m->datas[seg].off + (at >> 32), size);
}
static void JJ_CC jwh_ARR_ELEM(JWInstance *in, uint64_t obj, uint32_t seg, uint64_t at, uint32_t n)
{
    const JWElem *e = &in->own->m->elems[seg];
    JWObj *o = (JWObj *)(uintptr_t)obj;
    uint64_t *p = (uint64_t *)(void *)jw_elems(in, o, (uint32_t)at, n);
    uint32_t k;

    if ((at >> 32) + n > (in->own->dropped[seg] ? 0 : e->n))
        jw_trap(in, JWTR_ELEM_SEG);
    for (k = 0; k < n; k++)
        jw_put_ref(in->own->ctx->rt, o->type->v[0], &p[k], jw_item(in, e, (uint32_t)(at >> 32) + k));
}

static uint32_t JJ_CC jwh_REF_TEST(JWInstance *in, uint64_t v, uint32_t type) { return (uint32_t)jw_is_of(in->own->ctx->rt->wasm, jw_rtype(in->own->m, type), v); }
static uint64_t JJ_CC jwh_TO_ANY(JWInstance *in, uint64_t v) { return jw_to_any(in->own->ctx->rt, (JSValue)v); }
static uint64_t JJ_CC jwh_TO_EXTERN(JWInstance *in, uint64_t v)
{
    JSRuntime *rt = in->own->ctx->rt;
    JSValue r = jw_from_any(in->own->ctx, v);

    if (JS_IsException(r))
        jw_unwind(rt);
    (void)jw_keep(rt, r);
    return (uint64_t)r;
}
