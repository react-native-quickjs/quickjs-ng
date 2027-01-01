/*
 * Memory, buffers, signals and WebAssembly of the embedding interface (quickjs-embed.h). Included at the end of quickjs.c, after
 * quickjs-embed-code.inc.
 */

/* The unit that the baseline code is made from has no WebAssembly. */
#define JS_MEM_WASM (QJS_WASM && !QJS_JIT_TPL)

/* ---- stores ---- */

/* The memory of buffers, also of several and in several runtimes. The engine's own has its bytes in the same block. */
struct QJSStore {
    uint32_t refs;  /* atomic */
    bool shared, resizable;
    void *data;
    size_t len;     /* atomic: that of a shared one grows on any thread */
    size_t max_len; /* there is memory for so many bytes */
    void (*free_func)(void *data, size_t len, void *opaque);
    void *opaque;
    JSRuntime *from; /* whose allocator, one of the program's own, the store itself is from; NULL: the C library's */
    /* of memory that the program gave a buffer with functions of its own */
    JSRuntime *rt;
    JSReallocArrayBufferDataFunc *realloc_func;
    void (*sab_free)(void *opaque, void *ptr);
#if JS_MEM_WASM
    JWShared *wasm; /* the shared WebAssembly.Memory that made it, which it has a reference to */
#endif
};
#define JS_STORE_HEAD ((sizeof(QJSStore) + 63) & ~(size_t)63)

/* The bytes that a runtime keeps of each size. */
#define JS_STORES_KEPT_BYTES (JS_ARENA_LARGE_BLOCKS_ONLY ? 0 : 96 * 1024)

static void *js_store_block(JSRuntime *rt, size_t size)
{
    return js_has_own_allocator(rt) ? js_table_calloc(rt, 1, size) : calloc(1, size);
}

static void js_store_free_block(QJSStore *s)
{
    if (s->from != NULL)
        js_table_free(s->from, s);
    else
        free(s);
}

static uint8_t js_no_bytes[16]; /* the memory of a buffer over a store without any: NULL would mean that the buffer is detached */

static QJSStore *js_store_new(JSRuntime *rt, QJSStore *s, void *data, size_t len, size_t max_len, bool resizable, bool shared)
{
    if (s != NULL) {
        s->from = rt != NULL && js_has_own_allocator(rt) ? rt : NULL;
        s->refs = 1;
        s->data = data;
        s->len = len;
        s->max_len = resizable ? max_len : len;
        s->resizable = resizable;
        s->shared = shared;
    }
    return s;
}

/* Which of the kept sizes, steps of 64 bytes, has room for `size` bytes. */
static inline size_t js_store_size_of(size_t size)
{
    return size == 0 ? 0 : (size - 1) / 64;
}

/* A buffer lets go of its store. The block of a small one that nobody else has is kept for the next buffer of the runtime. */
static void js_store_drop(JSRuntime *rt, QJSStore *s)
{
    size_t k = js_store_size_of(s->max_len);

    if (k < JS_STORE_KEPT_SIZES && s->data == (uint8_t *)s + JS_STORE_HEAD && s->free_func == NULL && s->realloc_func == NULL && s->sab_free == NULL &&
        (rt->embed.nstores[k] + 1u) * (JS_STORE_HEAD + (k + 1) * 64) <= JS_STORES_KEPT_BYTES && __atomic_load_n(&s->refs, __ATOMIC_ACQUIRE) == 1) {
        s->opaque = rt->embed.stores[k];
        rt->embed.stores[k] = s;
        rt->embed.nstores[k]++;
        return;
    }
    JS_StoreUnref(s);
}

static void js_stores_free(JSRuntime *rt)
{
    QJSStore *s;
    int k;

    for (k = 0; k < JS_STORE_KEPT_SIZES; k++) {
        while ((s = rt->embed.stores[k]) != NULL) {
            rt->embed.stores[k] = s->opaque;
            js_store_free_block(s);
        }
        rt->embed.nstores[k] = 0;
    }
}

/* Zeroed memory for a new buffer, all that it can ever have, so that it never moves. max_len NULL: it keeps its length. */
static QJSStore *js_store_alloc(JSRuntime *rt, size_t len, const uint64_t *max_len, bool shared)
{
    size_t size = max_len != NULL ? *max_len : len, k = js_store_size_of(size);
    QJSStore *s;

    if (JS_ALLOC_FAILS(rt))
        return NULL;
    if (rt->malloc_state.malloc_size + len > rt->malloc_state.malloc_limit - 1 && !JS_LIMIT_MOVES(rt, len))
        return NULL;
    if (k < JS_STORE_KEPT_SIZES) {
        s = rt->embed.stores[k];
        if (s != NULL) {
            rt->embed.stores[k] = s->opaque;
            rt->embed.nstores[k]--;
            memset(s, 0, JS_STORE_HEAD + (k + 1) * 64);
        } else {
            s = js_store_block(rt, JS_STORE_HEAD + (k + 1) * 64);
        }
    } else {
        s = js_store_block(rt, JS_STORE_HEAD + size);
    }
    return js_store_new(rt, s, (uint8_t *)s + JS_STORE_HEAD, len, size, max_len != NULL, shared);
}

/* JSReallocArrayBufferDataFunc of every buffer with a store, which is `opaque`. Size 0 lets go of it, so length 0 is asked for as 1. The caller says the new length afterwards. */
static void *js_store_realloc(JSRuntime *rt, void *opaque, void *ptr, size_t size)
{
    QJSStore *s = opaque;
    size_t len = s->len;
    void *p;

    if (size == 0) {
        JS_StoreUnref(s);
        return NULL;
    }
    if (size <= max_int64(s->max_len, 1) && s->realloc_func == NULL)
        return size > len && rt->malloc_state.malloc_size + (size - len) > rt->malloc_state.malloc_limit - 1 && !JS_LIMIT_MOVES(rt, size - len) ? NULL : ptr;
    if (s->realloc_func == NULL)
        return NULL;
    if (__atomic_load_n(&s->refs, __ATOMIC_ACQUIRE) != 1)       /* it may move, and somebody else has the address */
        return size <= len ? ptr : NULL;
    p = s->realloc_func(rt, s->opaque, ptr, size);
    if (p != NULL)
        s->data = p;
    return p;
}

/* False when a shared one is longer already. */
static bool js_store_set_length(QJSStore *s, size_t len)
{
    size_t old = __atomic_load_n(&s->len, __ATOMIC_ACQUIRE);

    if (!s->shared) {
        __atomic_store_n(&s->len, len, __ATOMIC_RELEASE);
        return true;
    }
    do {
        if (len < old)
            return false;
    } while (!__atomic_compare_exchange_n(&s->len, &old, len, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
    return true;
}

/* A store that nobody else has yet was made longer than what came to be in it. */
static void js_store_end(QJSStore *s, size_t len) { s->len = s->max_len = len; }

/* The bytes of the engine's own stores are not from js_malloc, and count like that: for the limit and for when to collect. */
static void js_buffer_count(JSRuntime *rt, int64_t change)
{
    rt->malloc_state.malloc_size += (size_t)change;
    rt->embed.buffer_bytes += change;
    if (change > 0)
        js_drc_malloc_pressure(rt);
}

/* Another thread may have made a shared buffer longer. */
static void js_buffer_sync(JSRuntime *rt, JSArrayBuffer *abuf)
{
    QJSStore *s = js_buffer_store(abuf);
    size_t len;

    if (s == NULL || !abuf->shared || !array_buffer_is_resizable(abuf))
        return;
    len = JS_StoreLength(s);
    if (len <= (size_t)abuf->byte_length)
        return;
    if (abuf->counted)
        js_buffer_count(rt, (int64_t)len - abuf->byte_length);
    abuf->byte_length = (int)len;
    js_array_buffer_update_typed_arrays(rt, abuf);
}

static void js_array_buffer_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JSArrayBuffer *abuf = JS_VALUE_GET_OBJ(val)->u.array_buffer;

    if (abuf != NULL)
        JS_MarkValue(rt, abuf->detach_key, mark_func);
}

QJSStore *JS_NewStore(void *data, size_t len, size_t max_len, bool shared, void (*free_func)(void *data, size_t len, void *opaque), void *opaque)
{
    QJSStore *s = js_store_new(NULL, max_len != 0 && max_len < len ? NULL : calloc(1, sizeof(*s)), data, len, max_len, max_len != 0, shared);

    if (s != NULL) {
        s->free_func = free_func;
        s->opaque = opaque;
    }
    return s;
}

static QJSStore *js_store_ref(QJSStore *s)
{
    __atomic_fetch_add(&s->refs, 1, __ATOMIC_RELAXED);
    return s;
}

void JS_StoreUnref(QJSStore *s)
{
    if (s == NULL || __atomic_fetch_sub(&s->refs, 1, __ATOMIC_ACQ_REL) != 1)
        return;
    if (s->sab_free != NULL)
        s->sab_free(s->opaque, s->data);
    else if (s->realloc_func != NULL)
        s->realloc_func(s->rt, s->opaque, s->data, 0);
    else if (s->free_func != NULL)
        s->free_func(s->data, s->len, s->opaque);
    js_store_free_block(s);
}

void *JS_StoreData(const QJSStore *s)
{
    return s->data;
}

size_t JS_StoreLength(const QJSStore *s)
{
    return __atomic_load_n(&s->len, __ATOMIC_ACQUIRE);
}

size_t JS_StoreMaxLength(const QJSStore *s)
{
    return s->resizable ? s->max_len : JS_StoreLength(s);
}

bool JS_StoreIsShared(const QJSStore *s)
{
    return s->shared;
}

bool JS_StoreIsResizable(const QJSStore *s)
{
    return s->resizable;
}

/* ---- buffers ---- */

static JSArrayBuffer *js_buffer_of(JSValueConst v)
{
    JSClassID id = JS_GetClassID(v);

    return id == JS_CLASS_ARRAY_BUFFER || id == JS_CLASS_SHARED_ARRAY_BUFFER ? JS_VALUE_GET_OBJ(v)->u.array_buffer : NULL;
}

JSValue JS_NewArrayBufferFromStore(JSContext *ctx, QJSStore *s)
{
    uint64_t max_len = s->max_len;
    JSValue v = js_array_buffer_constructor3(ctx, JS_UNDEFINED, JS_StoreLength(s), s->resizable ? &max_len : NULL,
                                             s->shared ? JS_CLASS_SHARED_ARRAY_BUFFER : JS_CLASS_ARRAY_BUFFER,
                                             s->data != NULL ? s->data : js_no_bytes, js_store_realloc, s, false);

    if (!JS_IsException(v))
        js_store_ref(s);
    return v;
}

#if JS_MEM_WASM
static JWShared *js_store_wasm(const QJSStore *s) { return s->wasm; }

/* free_func of the store of a shared memory; the bytes stay as long as anybody has the memory. */
static void js_wasm_shared_free(void *data, size_t len, void *opaque)
{
    (void)data;
    (void)len;
    jw_shared_put(opaque);
}

/* free_func of the store that has the addresses of a WebAssembly memory. */
static void js_wasm_unmap(void *data, size_t len, void *opaque)
{
    (void)len;
    munmap((uint8_t *)data - JW_FRONT, (size_t)(uintptr_t)opaque + JW_FRONT);
}

/* Of the store of one length of it. */
static void js_wasm_view_free(void *data, size_t len, void *opaque)
{
    (void)data;
    (void)len;
    JS_StoreUnref(opaque);
}

static QJSStore *js_wasm_memory_store(JWMemory *m)
{
    if (m->map == NULL && (m->map = JS_NewStore(m->base, m->size, 0, false, js_wasm_unmap, (void *)(uintptr_t)m->reserved)) == NULL)
        return NULL;
    if (m->view == NULL) {
        m->view = JS_NewStore(m->base, m->size, 0, false, js_wasm_view_free, m->map);
        if (m->view == NULL)
            return NULL;
        js_store_ref(m->map);
    }
    return js_store_ref(m->view);
}
#endif

QJSStore *JS_GetArrayBufferStore(JSContext *ctx, JSValueConst buffer)
{
    JSArrayBuffer *abuf = js_buffer_of(buffer);
    JSRuntime *rt = ctx->rt;
    QJSStore *s;

    if (abuf == NULL || abuf->detached || js_buffer_own_memory(ctx, abuf))
        return NULL;
    s = js_buffer_store(abuf);
    if (s != NULL)
        return js_store_ref(s);
#if JS_MEM_WASM
    if (abuf->realloc_func == jw_buffer_release) {
        s = js_wasm_memory_store(abuf->opaque);
        if (s == NULL)
            JS_ThrowOutOfMemory(ctx);
        return s;
    }
    if (abuf->realloc_func == jw_shared_release) {
        s = JS_NewStore(abuf->data, abuf->byte_length, 0, true, js_wasm_shared_free, abuf->opaque);
        if (s == NULL) {
            JS_ThrowOutOfMemory(ctx);
            return NULL;
        }
        s->wasm = abuf->opaque;     /* the buffer's reference is the store's now */
        abuf->realloc_func = js_store_realloc;
        abuf->opaque = s;
        return js_store_ref(s);
    }
#endif
    /* the program's memory: from now on the store lets go of it */
    s = js_store_new(rt, js_store_block(rt, sizeof(*s)), abuf->data, abuf->byte_length, abuf->max_byte_length, array_buffer_is_resizable(abuf), abuf->shared);
    if (s == NULL) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    if (abuf->shared && rt->sab_funcs.sab_free != NULL) {
        s->sab_free = rt->sab_funcs.sab_free;
        s->opaque = rt->sab_funcs.sab_opaque;
    } else if (abuf->realloc_func != NULL) {
        s->rt = rt;
        s->realloc_func = abuf->realloc_func;
        s->opaque = abuf->opaque;
    }
    abuf->realloc_func = js_store_realloc;
    abuf->opaque = s;
    return js_store_ref(s);
}

/* Whose memory may be taken away from it. */
static bool js_buffer_detachable(const JSArrayBuffer *abuf)
{
#if JS_MEM_WASM
    if (abuf->realloc_func == jw_buffer_release)
        return false;
#endif
    return !abuf->shared && !abuf->immutable;
}

void JS_GetBufferInfo(JSValueConst buffer, QJSBufferInfo *out)
{
    JSArrayBuffer *abuf = js_buffer_of(buffer);

    memset(out, 0, sizeof(*out));
    if (abuf == NULL)
        return;
    out->detached = abuf->detached;
    out->shared = abuf->shared;
    out->detachable = js_buffer_detachable(abuf);
    if (!abuf->detached) {
        out->data = abuf->data;
        out->length = abuf->shared && js_buffer_store(abuf) ? JS_StoreLength(abuf->opaque) : (size_t)abuf->byte_length;
    }
}

static JSTypedArray *js_view_of(JSValueConst v)
{
    JSClassID id = JS_GetClassID(v);

    return is_typed_array(id) || id == JS_CLASS_DATAVIEW ? JS_VALUE_GET_OBJ(v)->u.typed_array : NULL;
}

void JS_GetViewInfo(JSValueConst view, QJSViewInfo *out)
{
    JSTypedArray *ta = js_view_of(view);
    JSArrayBuffer *abuf;
    JSObject *p;

    memset(out, 0, sizeof(*out));
    out->buffer = JS_UNDEFINED;
    out->type = -1;
    if (ta == NULL)
        return;
    p = ta->obj;
    abuf = ta->buffer->u.array_buffer;
    out->buffer = JS_MKPTR(JS_TAG_OBJECT, ta->buffer);
    out->offset = ta->offset;
    if (JS_CLASS(p) != JS_CLASS_DATAVIEW) {
        out->type = JS_CLASS(p) - JS_CLASS_UINT8C_ARRAY;
        out->data = p->u.array.u.ptr;
        out->byte_length = (size_t)p->u.array.count << typed_array_size_log2(JS_CLASS(p));
    } else if (!dataview_is_oob(p)) {
        out->data = abuf->data + ta->offset;
        out->byte_length = ta->track_rab ? (size_t)abuf->byte_length - ta->offset : ta->length;
    }
}

/* argc 2: up to the end of the buffer, also when that moves */
static JSValue js_new_view(JSContext *ctx, JSValueConst buffer, size_t offset, size_t length, int type, int argc)
{
    JSValueConst args[3] = { buffer, JS_NewInt64(ctx, offset), argc == 3 ? JS_NewInt64(ctx, length) : JS_UNDEFINED };
    JSArrayBuffer *abuf = js_buffer_of(buffer);

    if (abuf != NULL && abuf->detached && offset == 0 && length == 0 && type >= -1 && type < JS_TYPED_ARRAY_COUNT) {
        JSValue view;

        /* A script cannot make one, an embedder can: an empty view of a buffer that is gone. */
        args[2] = js_int32(0);
        abuf->detached = false;
        view = type < 0 ? js_dataview_constructor(ctx, JS_UNDEFINED, 3, args) :
            js_typed_array_constructor(ctx, JS_UNDEFINED, 3, args, JS_CLASS_UINT8C_ARRAY + type);
        abuf->detached = true;
        return view;
    }
    if (abuf == NULL || type < -1 || type >= JS_TYPED_ARRAY_COUNT)
        return JS_ThrowTypeError(ctx, "not an ArrayBuffer, or no type of a view");
    if (offset > INT32_MAX || length > INT32_MAX)
        return JS_ThrowRangeError(ctx, "invalid offset or length");
    return type < 0 ? js_dataview_constructor(ctx, JS_UNDEFINED, argc, args) :
           js_typed_array_constructor(ctx, JS_UNDEFINED, argc, args, JS_CLASS_UINT8C_ARRAY + type);
}

JSValue JS_NewTypedArrayView(JSContext *ctx, JSValueConst buffer, size_t offset, size_t length, int type)
{
    return js_new_view(ctx, buffer, offset, length, type, 3);
}

JSValue JS_NewTrackingView(JSContext *ctx, JSValueConst buffer, size_t offset, int type)
{
    return js_new_view(ctx, buffer, offset, 0, type, 2);
}

bool JS_IsViewLengthTracking(JSValueConst view)
{
    JSTypedArray *ta = js_view_of(view);

    return ta != NULL && ta->track_rab;
}

void JS_SetDetachKey(JSContext *ctx, JSValueConst buffer, JSValueConst key)
{
    JSArrayBuffer *abuf = js_buffer_of(buffer);

    if (abuf == NULL)
        return;
#if QJS_REGVM
    if (Y_YOUNG(JS_VALUE_GET_OBJ(buffer)))
        y_promote_kept(JS_VALUE_GET_OBJ(buffer));       /* the nursery does not look for what it holds */
#endif
    set_value(ctx, &abuf->detach_key, js_dup(key));
}

int JS_DetachWithKey(JSContext *ctx, JSValueConst buffer, JSValueConst key)
{
    JSArrayBuffer *abuf = js_buffer_of(buffer);

    if (abuf == NULL || !js_buffer_detachable(abuf)) {
        JS_ThrowTypeError(ctx, "the buffer cannot be detached");
        return -1;
    }
    if (!js_same_value(ctx, abuf->detach_key, key)) {
        JS_ThrowTypeError(ctx, "the detach key is another one");
        return -1;
    }
    JS_DetachArrayBuffer(ctx, buffer);
    return 0;
}

/* ---- the process ---- */

void JS_KeepSignalHandlers(void)
{
#if JS_MEM_WASM && QJS_WASM_GUARD
    __atomic_store_n(&jw_keep_handlers, 1, __ATOMIC_RELEASE);
#endif
}

/* ---- WebAssembly ---- */

/* What modules of several runtimes have in common: the bytes. Each runtime compiles them for itself. */
struct QJSWasmModule {
    uint32_t refs; /* atomic */
#if JS_MEM_WASM
    JWModule *m;   /* the module it came from, which belongs to that one's runtime */
    JSRuntime *rt; /* atomic: that runtime, NULL when the module is gone */
#endif
    uint8_t *bytes;
    size_t len;
    bool js_string; /* as in JWModule */
    char *consts;
    size_t nconsts;
};

QJSWasmModule *JS_WasmModuleRef(QJSWasmModule *m)
{
    __atomic_fetch_add(&m->refs, 1, __ATOMIC_RELAXED);
    return m;
}

void JS_WasmModuleUnref(QJSWasmModule *m)
{
    if (m == NULL || __atomic_fetch_sub(&m->refs, 1, __ATOMIC_ACQ_REL) != 1)
        return;
    free(m->bytes);
    free(m->consts);
    free(m);
}

const uint8_t *JS_WasmModuleBytes(QJSWasmModule *m, size_t *len)
{
    *len = m->len;
    return m->bytes;
}

void JS_SetWasmCodegenHook(JSRuntime *rt, int (*hook)(JSContext *ctx, void *opaque), void *opaque)
{
    rt->embed.wasm_codegen_hook = hook;
    rt->embed.wasm_codegen_opaque = opaque;
}

#if JS_MEM_WASM
/* 1 allowed, 0 refused, -1 with an exception */
static int js_embed_wasm_codegen(JSContext *ctx)
{
    JSEmbedRT *e = &ctx->rt->embed;
    JSHostSaved saved;
    int r;

    js_host_enter(ctx, &saved);
    r = e->wasm_codegen_hook(ctx, e->wasm_codegen_opaque);
    js_host_leave(ctx, &saved);
    if (r >= 0)
        return r > 0;
    if (!js_host_failed(ctx))
        JS_ThrowTypeError(ctx, "Wasm code generation disallowed by embedder");
    return -1;
}

/* The last one in the runtime who had the module lets go of it. */
static void js_wasm_module_gone(JWModule *m)
{
    QJSWasmModule *s = m->shared;

    __atomic_store_n(&s->rt, NULL, __ATOMIC_RELEASE);
    s->m = NULL;
    m->shared = NULL;
#if !QJS_WASM_INTERPRET
    m->bytes = NULL; /* they are those of `s` */
    m->consts = NULL;
#endif
    JS_WasmModuleUnref(s);
}
#endif

QJSWasmModule *JS_GetWasmModule(JSContext *ctx, JSValueConst obj)
{
#if JS_MEM_WASM
    JWStore *st = ctx->rt->wasm;
    JWModule *m = st != NULL ? JS_GetOpaque(obj, st->cls[JO_MODULE]) : NULL;
    QJSWasmModule *s;

    if (m == NULL)
        return NULL;
    if (m->shared == NULL) {
        s = calloc(1, sizeof(*s));
        if (s == NULL)
            return NULL;
        s->refs = 1;
        s->m = m;
        s->rt = ctx->rt;
#if QJS_WASM_INTERPRET
        /* those of the module end with the runtime */
        s->bytes = malloc(m->len != 0 ? m->len : 1);
        s->consts = m->consts != NULL ? malloc(m->nconsts + 1) : NULL;
        if (s->bytes == NULL || (m->consts != NULL && s->consts == NULL)) {
            free(s->bytes);
            free(s->consts);
            free(s);
            return NULL;
        }
        memcpy(s->bytes, m->bytes, m->len);
        if (m->consts != NULL)
            memcpy(s->consts, m->consts, m->nconsts + 1);
#else
        s->bytes = m->bytes;
        s->consts = m->consts;
#endif
        s->len = m->len;
        s->js_string = m->js_string;
        s->nconsts = m->nconsts;
        m->shared = s;
    }
    return m->shared;
#else
    (void)ctx;
    (void)obj;
    return NULL;
#endif
}

JSValue JS_NewWasmModuleObject(JSContext *ctx, QJSWasmModule *s)
{
#if JS_MEM_WASM
    JWStore *st = ctx->rt->wasm;
    JWModule *m;
    JSValue v;

    if (st == NULL)
        return JS_ThrowTypeError(ctx, "the context has no WebAssembly");
    if (__atomic_load_n(&s->rt, __ATOMIC_ACQUIRE) == ctx->rt) {
        m = s->m;
        m->refs++;
    } else {
        uint8_t *p;

        jw_memory_of(ctx->rt);
        p = jw_malloc(s->len != 0 ? s->len : 1);

        if (p == NULL)
            return JS_ThrowOutOfMemory(ctx);
        memcpy(p, s->bytes, s->len);
        m = jw_module_new(ctx, p, (uint32_t)s->len, "WebAssembly.Module()");
        if (m == NULL)
            return JS_EXCEPTION;
        m->js_string = s->js_string;
        if (s->consts != NULL) {
            jw_memory_of(ctx->rt);
            m->consts = jw_malloc(s->nconsts + 1);
            if (m->consts == NULL) {
                jw_module_put(ctx->rt, m);
                return JS_ThrowOutOfMemory(ctx);
            }
            memcpy(m->consts, s->consts, s->nconsts + 1);
            m->nconsts = s->nconsts;
        }
    }
    v = jw_object(ctx, JS_UNDEFINED, JO_MODULE, m);
    if (JS_IsException(v))
        jw_module_put(ctx->rt, m);
    return v;
#else
    (void)s;
    return JS_ThrowTypeError(ctx, "the engine was built without WebAssembly");
#endif
}

/* Only a shared WebAssembly.Memory makes a store that may become one again. Guard pages are behind the memory of the engine only: with another store
   compiled code could leave it. Nothing of what the caller says is used but to compare it. */
JSValue JS_NewWasmMemoryObject(JSContext *ctx, QJSStore *s, int64_t maximum_pages, bool memory64)
{
#if JS_MEM_WASM
    JWShared *sh = s != NULL ? s->wasm : NULL;
    JWMemory *m;
    JSValue v;

    if (sh != NULL && ctx->rt->wasm != NULL) {
        if (maximum_pages != (int64_t)sh->max || memory64 != (sh->wide != 0))
            return JS_ThrowTypeError(ctx, "the shared WebAssembly.Memory was made with another maximum or address type");
        m = jw_memory_over(ctx, jw_shared_find(sh->base));
        if (m == NULL)
            return JS_EXCEPTION;
        v = jw_object(ctx, JS_UNDEFINED, JO_MEMORY, m);
        if (JS_IsException(v))
            jw_memory_put(ctx->rt, m);
        return v;
    }
#else
    (void)s;
    (void)maximum_pages;
    (void)memory64;
#endif
    return JS_ThrowTypeError(ctx, "the store is not that of a shared WebAssembly.Memory");
}

bool JS_GetWasmMemoryInfo(JSValueConst memory, int64_t *maximum_pages, bool *memory64)
{
#if JS_MEM_WASM
    const JWMemory *m = JS_GetOpaque(memory, JS_CLASS_WASM_MEMORY);

    if (m != NULL) {
        *maximum_pages = m->has_max ? (int64_t)m->max : -1;
        *memory64 = m->wide;
        return true;
    }
#else
    (void)memory;
    (void)maximum_pages;
    (void)memory64;
#endif
    return false;
}

/* ---- registers of suspended functions ---- */

#if QJS_REGVM && QJS_DRC
/*
 * A function that waits at an `await` or `yield` keeps all its registers, also those whose value no instruction reads again: temporaries of the
 * statement before. A full collection looks what the program can still read from there and empties the others, so that a function that waits for
 * long does not hold what it is done with. Nothing is done for this while the program runs.
 */
#define JS_LIVE_SITES 256   /* of these the answer is remembered during a collection */
#define JS_LIVE_PATHS 256   /* a program with more open paths keeps everything */

typedef struct JSLiveSite {
    const uint8_t *pc;
    uint32_t handlers;
    uint64_t live;
} JSLiveSite;

typedef struct JSLiveWalk {
    JSRuntime *rt;
    JSLiveSite *sites;
    uint64_t *seen;         /* for each byte of the program: the registers that were not yet written to on some path that comes there */
    size_t seen_size;
    JSValue *freed;
    size_t freed_count, freed_size;
} JSLiveWalk;

/* Instructions that write their destination and do nothing else with it. Of the others every register counts as read. */
static bool js_writes_only(int op)
{
    switch (op) {
    case ROP_load_const: case ROP_load_i8: case ROP_load_i8_s: case ROP_load_i32: case ROP_load_undefined: case ROP_load_null:
    case ROP_load_true: case ROP_load_false: case ROP_load_this: case ROP_load_bigint_i32: case ROP_new_object: case ROP_object_template:
    case ROP_move: case ROP_move_s: case ROP_move_xfer:
    case ROP_get_local: case ROP_get_local_s0: case ROP_get_local_s1: case ROP_get_local_s2: case ROP_get_local_s3:
    case ROP_get_arg: case ROP_get_var_ref: case ROP_get_var_ref_check: case ROP_get_local_check: case ROP_get_global:
    case ROP_make_closure: case ROP_unary: case ROP_binary: case ROP_mul: case ROP_add: case ROP_sub: case ROP_div: case ROP_mod: case ROP_pow:
    case ROP_bitand: case ROP_bitor: case ROP_bitxor: case ROP_shl: case ROP_sar: case ROP_shr:
    case ROP_lt: case ROP_lte: case ROP_gt: case ROP_gte: case ROP_eq: case ROP_neq: case ROP_strict_eq: case ROP_strict_neq:
    case ROP_neg: case ROP_inc: case ROP_dec: case ROP_not:
    case ROP_get_field: case ROP_get_local_field: case ROP_get_local_field_0: case ROP_get_local_field_1: case ROP_get_local_field_2:
    case ROP_get_local_field_3: case ROP_get_arg_field: case ROP_get_field2: case ROP_get_element: case ROP_get_length:
    case ROP_array_const: case ROP_array_from: case ROP_call: case ROP_call_method: case ROP_construct:
    case ROP_await: case ROP_yield: case ROP_typeof:
        return true;
    default:
        return false;
    }
}

/* The registers that the program `b` can read from `pc` on, or from the handlers that are open there */
static uint64_t js_live_regs(JSLiveWalk *w, JSFunctionBytecode *b, const uint8_t *pc, const JSRegCtl *ctl, int nctl)
{
    const JSRegRopInfo *ri = w->rt->regvm_rop_info;
    const uint8_t *code = b->regvm_code;
    struct { uint32_t pc; uint64_t kept; } todo[JS_LIVE_PATHS];
    uint64_t live = 0;
    int n = 0, i;

    if (b->regvm_len > w->seen_size) {
        uint64_t *seen = w->rt->mf.js_realloc(w->rt->malloc_state.opaque, w->seen, sizeof(*seen) * b->regvm_len);

        if (!seen)
            return UINT64_MAX;
        w->seen = seen;
        w->seen_size = b->regvm_len;
    }
    memset(w->seen, 0, sizeof(*w->seen) * b->regvm_len);
    todo[n].pc = pc - code;
    todo[n++].kept = UINT64_MAX;
    for (i = 0; i < nctl; i++) {
        if (ctl[i].kind == REG_CTL_ITER)
            continue;
        if (n == JS_LIVE_PATHS)
            return UINT64_MAX;
        todo[n].pc = ctl[i].pc;
        todo[n++].kept = UINT64_MAX;
    }
    while (n > 0) {
        uint32_t at = todo[--n].pc;
        uint64_t kept = todo[n].kept;

        for (;;) {
            const char *fmt;
            const uint8_t *p;
            uint32_t next;
            int64_t target = -1;
            uint64_t written = 0, base = 0;
            int op, k, last = -1, count = 0;

            if (at >= b->regvm_len)
                return UINT64_MAX;
            if ((kept & ~w->seen[at]) == 0)
                break; /* a path with no less came here before */
            kept |= w->seen[at];
            w->seen[at] = kept;
            op = code[at];
            if (op >= ROP_COUNT || (fmt = regvm_rop_fmt[op]) == NULL || regvm_rop_wsize(ri, op) < 0)
                return UINT64_MAX;
            next = at + 1 + regvm_rop_wsize(ri, op);
            switch (op) {
            case ROP_slot_get: case ROP_slot_put: case ROP_yield_star:
            case ROP_using_init: case ROP_using_dispose: case ROP_using_dispose_async: case ROP_using_merge: case ROP_using_end: case ROP_using_check:
                return UINT64_MAX; /* they name registers in another way */
            }
            for (k = 0, p = code + at + 1; fmt[k]; k++) {
                switch (fmt[k]) {
                case 'r': {
                    int r = (ri[op].narrow ? *p : regvm_ld_u16(p)) / (int)sizeof(JSValue);

                    p += ri[op].narrow ? 1 : 2;
                    last = r;
                    live |= base;
                    base = 0;
                    if (r > 63)
                        break;
                    if (js_writes_only(op) && (k == ri[op].dst || k == ri[op].dst2))
                        written |= (uint64_t)1 << r;
                    else
                        base = kept & (uint64_t)1 << r; /* of a window with a count it is only read when there is something in it */
                    break;
                }
                case 'i':
                    p += 1;
                    break;
                case 'b':
                    count = *p;
                    p += 1;
                    break;
                case 'u': case 's':
                    p += 2;
                    break;
                case 't':
                    target = (int64_t)next + (ri[op].narrow ? (int8_t)*p : (int32_t)regvm_ld_u32(p));
                    p += ri[op].narrow ? 1 : 4;
                    break;
                default:
                    p += 4;
                }
            }
            if (ri[op].flags & REGVM_INFO_WINDOW) {
                /* the last register is the first of a window. A call says how many of it are read. */
                bool counted = op == ROP_call || op == ROP_call_method || op == ROP_construct || op == ROP_array_from || op == ROP_tail_call ||
                    op == ROP_tail_call_method || op == ROP_init_fields;

                if (last < 0)
                    return UINT64_MAX;
                if (!counted)
                    live |= base;
                for (k = last; k < 64 && (!counted || k < last + count); k++)
                    live |= kept & (uint64_t)1 << k;
            }
            else {
                live |= base;
            }
            kept &= ~written;
            if (kept == 0)
                break;
            if (target >= 0) {
                if (target >= b->regvm_len || n == JS_LIVE_PATHS)
                    return UINT64_MAX;
                todo[n].pc = (uint32_t)target;
                todo[n++].kept = kept;
            }
            if (op == ROP_branch || op == ROP_branch_s || op == ROP_return || op == ROP_return_undefined || op == ROP_return_async ||
                op == ROP_throw || op == ROP_throw_error || op == ROP_finally_leave || op == ROP_tail_call || op == ROP_tail_call_method)
                break; /* where a finally block goes on is after its finally_enter, or in an entry that is open */
            at = next;
        }
    }
    return live;
}

static void js_empty_dead_regs(JSLiveWalk *w, JSAsyncFunctionState *s)
{
    JSStackFrame *sf = &s->frame;
    JSFunctionBytecode *b;
    JSLiveSite *site;
    const JSRegCtl *ctl;
    uint32_t handlers = 0, i, nregs;
    uint64_t dead;
    int nctl, op;

    if (!sf->cur_sp || !sf->rv_owns_regs || !sf->rv_regs || !sf->cur_pc || !s->regvm_depth_slot || !JS_IsObject(sf->cur_func))
        return;
#if QJS_JIT
    if (s->jit_co != NULL || sf->rv_live != 0)
        return; /* compiled code has another plan of them */
#endif
    if (!js_class_has_bytecode(JS_CLASS(JS_VALUE_GET_OBJ(sf->cur_func))))
        return;
    b = JS_VALUE_GET_OBJ(sf->cur_func)->u.func.function_bytecode;
    if (!b->regvm_code || sf->cur_pc < b->regvm_code || sf->cur_pc >= b->regvm_code + b->regvm_len)
        return;
    op = *sf->cur_pc;
    if (op != ROP_await && op != ROP_yield)
        return;
    ctl = (const JSRegCtl *)(sf->var_refs + sf->var_ref_count);
    nctl = min_int(JS_VALUE_GET_INT(*s->regvm_depth_slot), s->regvm_ctl_cap);
    nregs = min_int(regvm_frame_regs(b), 64);
    for (i = 0; (int)i < nctl; i++)
        handlers = handlers * 31 + (ctl[i].kind == REG_CTL_ITER ? 1 : ctl[i].pc + 2);
    site = &w->sites[((uintptr_t)sf->cur_pc * 0x9e3779b1u ^ handlers) % JS_LIVE_SITES];
    if (site->pc != sf->cur_pc || site->handlers != handlers) {
        site->live = js_live_regs(w, b, sf->cur_pc, ctl, nctl);
        site->pc = sf->cur_pc;
        site->handlers = handlers;
    }
    for (i = 0, dead = ~site->live; i < nregs; i++) {
        if (!(dead >> i & 1) || !JS_IsObject(sf->rv_regs[i]))
            continue;
        if (w->freed_count == w->freed_size) {
            size_t size = w->freed_size ? w->freed_size * 2 : 256;
            JSValue *freed = w->rt->mf.js_realloc(w->rt->malloc_state.opaque, w->freed, sizeof(*freed) * size);

            if (!freed)
                return;
            w->freed = freed;
            w->freed_size = size;
        }
        w->freed[w->freed_count++] = sf->rv_regs[i];
        sf->rv_regs[i] = JS_UNDEFINED;
    }
}

/* The same for the interpreted function that called the builtin which runs now, mostly the host's gc(). Its registers only borrow. The place
   is exact there: a call notes it before it leaves. */
static void js_empty_dead_caller_regs(JSLiveWalk *w)
{
    JSRuntime *rt = w->rt;
    JSStackFrame *sf = rt->current_stack_frame;
    JSFunctionBytecode *b;
    JSRegRun *rec;
    uint64_t live;
    uint32_t i, nregs;
    int pc, op;

    if (!sf || !JS_IsObject(sf->cur_func) || js_class_has_bytecode(JS_CLASS(JS_VALUE_GET_OBJ(sf->cur_func))))
        return;
    if (regvm_light_head(sf->rv_light) != NULL || !(sf = sf->prev_frame) || !JS_IsObject(sf->cur_func) || !sf->rv_regs)
        return;
#if QJS_JIT
    if (rt->jit_act != NULL)
        return;
#endif
    if (!js_class_has_bytecode(JS_CLASS(JS_VALUE_GET_OBJ(sf->cur_func))))
        return;
    b = regvm_sf_program(sf, JS_VALUE_GET_OBJ(sf->cur_func)->u.func.function_bytecode);
    rec = sf->rv_rec ? sf->rv_rec : regvm_rec_of_sf(rt, sf);
    if (!b || !b->regvm_code || js_has_baseline(b) || !rec || rec->b != b || rec->fr != sf->rv_regs || (rec->nctl != 0 && rec->ctl == NULL))
        return;
    if (rec->ctl == NULL && b->regvm_ctl_count != 0)
        return; /* its handlers are not known */
    pc = regvm_frame_pc(rt, sf, b);
    if (pc < 0)
        return;
    op = b->regvm_code[pc];
    if (op != ROP_call && op != ROP_call_method)
        return;
    live = js_live_regs(w, b, b->regvm_code + pc, rec->ctl, rec->nctl);
    nregs = min_int(regvm_frame_regs(b), 64);
    for (i = 0; i < nregs; i++) {
        if (!(live >> i & 1) && JS_IsObject(sf->rv_regs[i]))
            sf->rv_regs[i] = JS_UNDEFINED;
    }
}

static void js_gc_empty_dead_regs(JSRuntime *rt)
{
    JSLiveWalk w = { .rt = rt };
    JSGCObjectHeader *h;
    size_t i;

    w.sites = rt->mf.js_calloc(rt->malloc_state.opaque, JS_LIVE_SITES, sizeof(*w.sites));
    if (!w.sites)
        return;
    GC_EACH_USED(rt, h) {
        if (JS_GC_TYPE(h) == JS_GC_OBJ_TYPE_ASYNC_FUNCTION) {
            if (((JSAsyncFunctionData *)h)->is_active)
                js_empty_dead_regs(&w, &((JSAsyncFunctionData *)h)->func_state);
        } else if (JS_GC_TYPE(h) == JS_GC_OBJ_TYPE_JS_OBJECT) {
            JSObject *p = (JSObject *)h;

            if (JS_CLASS(p) == JS_CLASS_GENERATOR) {
                if (p->u.generator_data && p->u.generator_data->state == JS_GENERATOR_STATE_SUSPENDED_YIELD)
                    js_empty_dead_regs(&w, &p->u.generator_data->func_state);
            } else if (JS_CLASS(p) == JS_CLASS_ASYNC_GENERATOR) {
                if (p->u.async_generator_data && (p->u.async_generator_data->state == JS_ASYNC_GENERATOR_STATE_SUSPENDED_YIELD ||
                                                  p->u.async_generator_data->state == JS_ASYNC_GENERATOR_STATE_EXECUTING))
                    js_empty_dead_regs(&w, &p->u.async_generator_data->func_state);
            }
        }
    }
    js_empty_dead_caller_regs(&w);
    /* only now: an object that goes takes others off the list */
    for (i = 0; i < w.freed_count; i++)
        JS_FreeValueRT(rt, w.freed[i]);
    rt->mf.js_free(rt->malloc_state.opaque, w.freed);
    rt->mf.js_free(rt->malloc_state.opaque, w.seen);
    rt->mf.js_free(rt->malloc_state.opaque, w.sites);
}
#else
static void js_gc_empty_dead_regs(JSRuntime *rt)
{
}
#endif
