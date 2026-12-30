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

static uint8_t js_no_bytes[16]; /* the memory of a buffer over a store without any: NULL would mean that the buffer is detached */

static QJSStore *js_store_new(QJSStore *s, void *data, size_t len, size_t max_len, bool resizable, bool shared)
{
    if (s != NULL) {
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
            free(s);
        }
        rt->embed.nstores[k] = 0;
    }
}

/* Zeroed memory for a new buffer, all that it can ever have, so that it never moves. max_len NULL: it keeps its length. */
static QJSStore *js_store_alloc(JSRuntime *rt, size_t len, const uint64_t *max_len, bool shared)
{
    size_t size = max_len != NULL ? *max_len : len, k = js_store_size_of(size);
    QJSStore *s;

    if (rt->malloc_state.malloc_size + len > rt->malloc_state.malloc_limit - 1 && !JS_LIMIT_MOVES(rt, len))
        return NULL;
    if (k < JS_STORE_KEPT_SIZES) {
        s = rt->embed.stores[k];
        if (s != NULL) {
            rt->embed.stores[k] = s->opaque;
            rt->embed.nstores[k]--;
            memset(s, 0, JS_STORE_HEAD + (k + 1) * 64);
        } else {
            s = calloc(1, JS_STORE_HEAD + (k + 1) * 64);
        }
    } else {
        s = calloc(1, JS_STORE_HEAD + size);
    }
    return js_store_new(s, (uint8_t *)s + JS_STORE_HEAD, len, size, max_len != NULL, shared);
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

/* The bytes of the engine's own stores are not from js_malloc, and count like that: for the limit and for when to collect. */
static void js_buffer_count(JSRuntime *rt, int64_t change)
{
    rt->malloc_state.malloc_size += (size_t)change;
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
    js_array_buffer_update_typed_arrays(abuf);
}

static void js_array_buffer_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JSArrayBuffer *abuf = JS_VALUE_GET_OBJ(val)->u.array_buffer;

    if (abuf != NULL)
        JS_MarkValue(rt, abuf->detach_key, mark_func);
}

QJSStore *JS_NewStore(void *data, size_t len, size_t max_len, bool shared, void (*free_func)(void *data, size_t len, void *opaque), void *opaque)
{
    QJSStore *s = js_store_new(max_len != 0 && max_len < len ? NULL : calloc(1, sizeof(*s)), data, len, max_len, max_len != 0, shared);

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
    free(s);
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

    if (abuf == NULL || abuf->detached)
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
    s = js_store_new(calloc(1, sizeof(*s)), abuf->data, abuf->byte_length, abuf->max_byte_length, array_buffer_is_resizable(abuf), abuf->shared);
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
    if (p->class_id != JS_CLASS_DATAVIEW) {
        out->type = p->class_id - JS_CLASS_UINT8C_ARRAY;
        out->data = p->u.array.u.ptr;
        out->byte_length = (size_t)p->u.array.count << typed_array_size_log2(p->class_id);
    } else if (!dataview_is_oob(p)) {
        out->data = abuf->data + ta->offset;
        out->byte_length = ta->track_rab ? (size_t)abuf->byte_length - ta->offset : ta->length;
    }
}

/* argc 2: up to the end of the buffer, also when that moves */
static JSValue js_new_view(JSContext *ctx, JSValueConst buffer, size_t offset, size_t length, int type, int argc)
{
    JSValueConst args[3] = { buffer, JS_NewInt64(ctx, offset), argc == 3 ? JS_NewInt64(ctx, length) : JS_UNDEFINED };

    if (js_buffer_of(buffer) == NULL || type < -1 || type >= JS_TYPED_ARRAY_COUNT)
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

    if (abuf != NULL)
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
    m->bytes = NULL; /* they are those of `s` */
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
        s->bytes = m->bytes;
        s->len = m->len;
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
        uint8_t *p = malloc(s->len != 0 ? s->len : 1);

        if (p == NULL)
            return JS_ThrowOutOfMemory(ctx);
        memcpy(p, s->bytes, s->len);
        m = jw_module_new(ctx, p, (uint32_t)s->len, "WebAssembly.Module()");
        if (m == NULL)
            return JS_EXCEPTION;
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
