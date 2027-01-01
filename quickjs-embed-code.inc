/*
 * Scripts and modules of the embedding interface (quickjs-embed.h). Included at the end of quickjs.c, after quickjs-embed.inc.
 */

/* ---- texts and places ---- */

/* The number of UTF-16 units that `len` bytes of UTF-8 stand for */
static size_t js_utf16_units(const char *p, size_t len)
{
    size_t i, n = 0;

    for (i = 0; i < len; i++) {
        uint8_t c = p[i];

        n += (c & 0xC0) != 0x80;
        n += c >= 0xF0;
    }
    return n;
}

/* The byte at which `units` UTF-16 units end */
static size_t js_utf16_offset(const char *p, size_t len, size_t units)
{
    size_t i;

    for (i = 0; i < len; i++) {
        uint8_t c = p[i];

        if ((c & 0xC0) == 0x80)
            continue;
        if (units == 0)
            break;
        units -= c >= 0xF0 && units > 1 ? 2 : 1;
    }
    return i;
}

/* The host's part of the text */
static const char *js_script_text(const JSScript *s, size_t *len)
{
    if (!s->text)
        return NULL;
    *len = s->text->len - s->skip - s->skip_end;
    return s->text->buf + s->skip;
}

/* The start of the line that holds the byte at `pos` */
static size_t js_line_start(const char *text, size_t pos)
{
    while (pos > 0) {
        uint8_t c = text[pos - 1];

        if (c == '\n' || (c == '\r' && text[pos] != '\n') || (pos >= 3 && c >= 0xA8 && c <= 0xA9 && (uint8_t)text[pos - 2] == 0x80 && (uint8_t)text[pos - 3] == 0xE2))
            break;
        pos--;
    }
    return pos;
}

/* The place of the byte `pos` of the host's text, counted from 0, with the offsets of the script */
static void js_script_place(const JSScript *s, size_t pos, int *line, int *column)
{
    size_t len, start, i;
    const char *text = js_script_text(s, &len);
    int n = 0;

    if (pos > len)
        pos = len;
    start = js_line_start(text, pos);
    for (i = 0; i < start; i++) {
        uint8_t c = text[i];

        if (c == '\n' || (c == '\r' && text[i + 1] != '\n') || (c == 0xE2 && (uint8_t)text[i + 1] == 0x80 && ((uint8_t)text[i + 2] | 1) == 0xA9))
            n++;
    }
    *line = n + s->line_offset;
    *column = (int)js_utf16_units(text + start, pos - start) + (n == 0 ? s->column_offset : 0);
}

/* ---- the record of a script ---- */

static void js_place_in_script(JSContext *ctx, JSObject *script);

/* The value of the last comment `//# name=value` in the text, or undefined */
static void js_magic_comments(JSContext *ctx, const char *text, size_t len, JSValue *source_url, JSValue *map_url)
{
    const char *p = text, *end = text + len, *url[2] = { NULL, NULL }, *q;
    size_t url_len[2] = { 0, 0 };
    int i;

    while ((p = memchr(p, '#', end - p)) != NULL) {
        const char *c = p++;

        if (c - text < 2 || c[-1] != '/' || c[-2] != '/' || (*p != ' ' && *p != '\t'))
            continue;
        p++;
        if (!strncmp(p, "sourceURL=", 10))
            i = 0, q = p + 10;
        else if (!strncmp(p, "sourceMappingURL=", 17))
            i = 1, q = p + 17;
        else
            continue;
        while (*q == ' ' || *q == '\t')
            q++;
        for (p = q; p < end && !strchr(" \t\r\n\"'", *p); p++)
            ;
        url[i] = q;
        url_len[i] = p - q;
        while (p < end && (*p == ' ' || *p == '\t'))
            p++;
        if (p < end && *p != '\n' && *p != '\r')
            url[i] = NULL;
    }
    *source_url = url[0] && url_len[0] ? JS_NewStringLen(ctx, url[0], url_len[0]) : JS_UNDEFINED;
    *map_url = url[1] && url_len[1] ? JS_NewStringLen(ctx, url[1], url_len[1]) : JS_UNDEFINED;
    if (JS_IsException(*source_url))
        *source_url = JS_UNDEFINED;
    if (JS_IsException(*map_url))
        *map_url = JS_UNDEFINED;
}

/* The lexer is at the comment `p`. */
static void js_note_magic(JSContext *ctx, const char *p, const char *end)
{
    JSScript *s = ctx->rt->embed.magic;
    JSValue url, map;
    const char *q;

    for (q = p; q < end && *q != '\n' && *q != '\r'; q++)
        ;
    js_magic_comments(ctx, p, q - p, &url, &map);
    if (!JS_IsUndefined(url)) {
        JS_FreeValue(ctx, s->source_url);
        s->source_url = url;
    }
    if (!JS_IsUndefined(map)) {
        JS_FreeValue(ctx, s->source_map_url);
        s->source_map_url = map;
    }
}

/* Makes the text that a script and its functions share. `before` and `after` are put around the host's: then it is a copy. */
static JSSourceText *js_embed_text(JSContext *ctx, const QJSSource *src, const char *before, const char *after)
{
    size_t n = strlen(before), n2 = strlen(after);
    bool copy = !src->free_func || n != 0 || n2 != 0;
    JSSourceText *t = src->len > INT32_MAX - n - n2 - 1 ? NULL : js_malloc(ctx, sizeof(*t) + (copy ? n + src->len + n2 + 1 : 0));

    if (t) {
        memset(t, 0, sizeof(*t));
        t->ref_count = 1;
        t->kept = true;
        t->len = n + src->len + n2;
        if (copy) {
            char *p = (char *)(t + 1);

            memcpy(p, before, n);
            if (src->len)
                memcpy(p + n, src->text, src->len);
            memcpy(p + n + src->len, after, n2 + 1);
            t->buf = p;
        } else {
            t->buf = src->text;
            t->free_buf = src->free_func;
            t->free_buf_opaque = src->free_opaque;
        }
    } else if (!JS_HasException(ctx)) {
        JS_ThrowRangeError(ctx, "the source is too long");
    }
    if (src->free_func && (copy || !t))
        src->free_func(ctx->rt, src->free_opaque, (const uint8_t *)src->text);
    return t;
}

static bool js_has_high_byte(const char *p, size_t len)
{
    uint64_t w, any = 0;
    size_t i;

    for (i = 0; i + 8 <= len; i += 8) {
        memcpy(&w, p + i, 8);
        any |= w;
    }
    for (; i < len; i++)
        any |= (uint64_t)(uint8_t)p[i] << 56;
    return (any & 0x8080808080808080u) != 0;
}

/* The record of a new script, whose text it takes over. */
static JSObject *js_new_script(JSContext *ctx, JSSourceText *text, JSValueConst name)
{
    JSRuntime *rt = ctx->rt;
    JSScript *s = js_mallocz(ctx, sizeof(*s));
    JSObject *p;
    const char *str = NULL;

    if (!s || !(p = js_new_host_block(ctx, JS_CLASS_SCRIPT, 3, JS_NULL, false))) {
        js_free(ctx, s);
        js_free_source_text(rt, text);
        return NULL;
    }
    s->obj = p;
#if JS_ENABLE_DEBUGGER
    s->id = rt->embed.last_script_id = (int)++rt->next_script; /* the debugger knows it by the same number */
#else
    s->id = ++rt->embed.last_script_id;
#endif
    s->name = js_dup(name);
    s->source_url = s->source_map_url = s->host_data = s->eval_name = s->import_name = JS_UNDEFINED;
    s->text = text;
    s->ascii = !text || !js_has_high_byte(text->buf, text->len);
    if (JS_IsString(name) || JS_IsNumber(name))
        str = JS_ToCString(ctx, name);
    s->filename = JS_NewAtom(ctx, str ? str : "<anonymous>");
    JS_FreeCString(ctx, str);
    list_add_tail(&s->link, &rt->embed.scripts);
    p->u.opaque = s;
    if (s->filename == JS_ATOM_NULL) {
        JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, p));
        return NULL;
    }
    return p;
}

static JSObject *js_script_from(JSContext *ctx, const QJSSource *src, const char *before, const char *after, bool is_module)
{
    JSSourceText *t = js_embed_text(ctx, src, before, after);
    JSObject *p = t ? js_new_script(ctx, t, src->name) : NULL;
    JSScript *s;
    const char *text;
    size_t len;

    if (!p)
        return NULL;
    s = js_script_of(p);
    s->skip = (int)strlen(before);
    s->skip_end = (int)strlen(after);
    s->line_offset = src->line_offset;
    s->column_offset = src->column_offset;
    s->host_hash = src->host_hash;
    s->host_data = js_dup(src->host_data);
    s->is_module = is_module;
    text = js_script_text(s, &len);
    js_magic_comments(ctx, text, len, &s->source_url, &s->source_map_url);
    if (JS_IsUndefined(s->source_map_url))
        s->source_map_url = js_dup(src->source_map_url);
    return p;
}

static void js_script_info(const JSScript *s, QJSScriptInfo *out)
{
    out->id = s->id;
    out->name = s->name;
    out->source_url = s->source_url;
    out->source_map_url = s->source_map_url;
    out->host_data = s->host_data;
    out->line_offset = s->line_offset;
    out->column_offset = s->column_offset;
    out->host_hash = s->host_hash;
    out->is_module = s->is_module;
}

/* The bytecode of a function, a script or the body of a module; or NULL */
static JSFunctionBytecode *js_code_of(JSValueConst v)
{
    switch (JS_VALUE_GET_TAG(v)) {
    case JS_TAG_FUNCTION_BYTECODE:
        return JS_VALUE_GET_PTR(v);
    case JS_TAG_OBJECT:
        return js_class_has_bytecode(JS_CLASS(JS_VALUE_GET_OBJ(v))) ? JS_VALUE_GET_OBJ(v)->u.func.function_bytecode : NULL;
    case JS_TAG_MODULE:
        return js_code_of(((JSModuleDef *)JS_VALUE_GET_PTR(v))->func_obj);
    }
    return NULL;
}

static JSObject *js_script_object(JSValueConst v)
{
    JSFunctionBytecode *b;

    if (JS_VALUE_GET_TAG(v) == JS_TAG_MODULE)
        return ((JSModuleDef *)JS_VALUE_GET_PTR(v))->script;
    b = js_code_of(v);
    return b ? b->script : NULL;
}

bool JS_GetScriptInfo(JSContext *ctx, JSValueConst v, QJSScriptInfo *out)
{
    JSObject *p = js_script_object(v);

    if (!p)
        return false;
    js_script_info(js_script_of(p), out);
    return true;
}

static JSScript *js_script_by_id(JSContext *ctx, int id)
{
    struct list_head *el;

    /* one that is asked for is mostly a late one. A debugger's own scripts have numbers out of the order. */
    for (el = ctx->rt->embed.scripts.prev; el != &ctx->rt->embed.scripts; el = el->prev) {
        JSScript *s = list_entry(el, JSScript, link);

        if (s->id == id)
            return s;
    }
    return NULL;
}

bool JS_GetScriptInfoById(JSContext *ctx, int script_id, QJSScriptInfo *out)
{
    JSScript *s = js_script_by_id(ctx, script_id);

    if (!s)
        return false;
    js_script_info(s, out);
    return true;
}

int JS_GetNextScriptId(JSRuntime *rt, int script_id)
{
    struct list_head *el;
    int next = 0;

    list_for_each(el, &rt->embed.scripts) {
        JSScript *s = list_entry(el, JSScript, link);

        if (s->id > script_id && (next == 0 || s->id < next))
            next = s->id;
    }
    return next;
}

JSValue JS_GetScriptSource(JSContext *ctx, int script_id)
{
    JSScript *s = js_script_by_id(ctx, script_id);
    const char *text;
    size_t len;

    text = s ? js_script_text(s, &len) : NULL;
    return text ? JS_NewStringLen(ctx, text, len) : JS_UNDEFINED;
}

/* The script of the code that runs: of the innermost frame that has one. *name and *place: of that frame */
static JSObject *js_running_frame(JSContext *ctx, JSValue *name, JSThrowPlace *place)
{
    JSRegBtFrame bt[16];
    int i, n = regvm_fill_backtrace_frames(ctx->rt, bt, countof(bt), false);

    for (i = 0; i < n; i++) {
        JSFunctionBytecode *b = bt[i].bc ? bt[i].bc : js_code_of(bt[i].func);

        if (!b || !(b->script || (place && js_eval_debugged(ctx))))
            continue;
        if (place && bt[i].rpc >= 0) {
            *name = b->func_name != JS_ATOM_NULL && b->func_name != JS_ATOM__eval_ ? JS_AtomToString(ctx, b->func_name) : JS_NULL;
            place->bc = bt[i].program ? bt[i].program : b;
            js_dup(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, place->bc));
            place->key = bt[i].rpc;
        }
        return b->script;
    }
    return NULL;
}

static JSObject *js_running_script(JSContext *ctx)
{
    return js_running_frame(ctx, NULL, NULL);
}

/* The script of evaluated text, which `from` evaluated at `place` in the function of that name. Takes `name` and `place`. */
static JSObject *js_embed_script_of_eval(JSContext *ctx, const char *text, size_t len, JSObject *from, JSValue name, JSThrowPlace place)
{
    JSObject *p;
    JSScript *s;
    QJSSource src = { .text = text, .len = len };
    JSSourceText *t;

    if (!from && !place.bc) {
        JS_FreeValue(ctx, name);
        return NULL;
    }
    t = js_embed_text(ctx, &src, "", "");
    p = t ? js_new_script(ctx, t, JS_UNDEFINED) : NULL;
    if (!p) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        JS_FreeValue(ctx, name);
        js_place_free(ctx->rt, &place);
        return NULL;
    }
    s = js_script_of(p);
    s->eval_name = name;
    s->eval_place = place;
    s->is_eval = true;
    if (from) {
        s->import_name = js_dup(js_script_of(from)->is_eval ? js_script_of(from)->import_name : js_script_of(from)->name);
        s->module = js_script_of(from)->module;
        s->host_data = js_dup(js_script_of(from)->host_data);
    }
    js_magic_comments(ctx, text, len, &s->source_url, &s->source_map_url);
    return p;
}

static JSObject *js_embed_eval_script(JSContext *ctx, const char *text, size_t len)
{
    JSValue name = JS_NULL;
    JSThrowPlace place = { 0 };
    /* a debugger tells of every code where it was evaluated, also in what is no script of the host */
    JSObject *from = ctx->rt->embed.last_script_id != 0 || js_eval_debugged(ctx) ? js_running_frame(ctx, &name, &place) : NULL;

    return js_embed_script_of_eval(ctx, text, len, from, name, place);
}

/* A function whose body is still in saved code gets it. No collection starts meanwhile. */
static int js_ready_function(JSContext *ctx, JSFunctionBytecode *b)
{
    size_t *t = &ctx->rt->malloc_gc_threshold, threshold = *t;
    int ret;

    if (!b->is_lazy || js_is_late(b))
        return 0;
    *t = SIZE_MAX;
    ret = js_materialize_function_body(b->realm, b);
    *t = threshold;
    if (ret)
        JS_FreeValue(ctx, JS_GetException(ctx));
    return ret;
}

bool JS_GetFunctionPlace(JSContext *ctx, JSValueConst func, int *line, int *column, int *position)
{
    JSFunctionBytecode *b = js_code_of(func);
    const char *text;
    size_t len, pos, start;
    JSScript *s;

    if (!b || !b->script || js_ready_function(ctx, b))
        return false;
    s = js_script_of(b->script);
    if (!s->text) {
        *line = b->line_num - 1;
        *column = b->col_num - 1;
        *position = b->script_pos;
        return true;
    }
    text = js_script_text(s, &len);
    pos = b->script_pos > s->skip ? b->script_pos - s->skip : 0;
    if (pos > len)
        pos = len;
    start = js_line_start(text, pos);
    *line = b->script_pos < s->skip ? s->line_offset : b->line_num - 1;
    *column = (int)js_utf16_units(text + start, pos - start) + (start == 0 ? s->column_offset : 0);
    *position = (int)js_utf16_units(text, pos);
    return true;
}

/* ---- saved code ---- */

#define JS_CODE_MAGIC 0x43534a51 /* "QJSC" */
enum { JS_CODE_SCRIPT, JS_CODE_MODULE, JS_CODE_FUNCTION };

/* What the code was made from. It fits only the same. */
typedef struct JSCodeHead {
    uint32_t magic, engine, kind, line, column, skip;
    uint32_t requests; /* bytes behind this that say what a module asks for */
    uint32_t text_len;
    uint64_t text_hash;
} JSCodeHead;

static uint64_t js_text_hash(const char *p, size_t len)
{
    uint64_t h = len * 0x9E3779B97F4A7C15u, w;

    for (; len >= 8; p += 8, len -= 8) {
        memcpy(&w, p, 8);
        h = (h ^ w) * 0x9FB21C651E98DF25u;
        h ^= h >> 32;
    }
    w = 0;
    memcpy(&w, p, len);
    h = (h ^ w) * 0x9FB21C651E98DF25u;
    return h ^ h >> 29;
}

static void js_code_head(JSCodeHead *h, const JSScript *s, int kind)
{
    memset(h, 0, sizeof(*h));
    h->magic = JS_CODE_MAGIC;
    h->engine = (uint32_t)js_text_hash(JS_GetVersion(), strlen(JS_GetVersion())) ^ BC_VERSION;
    h->kind = kind;
    h->line = s->line_offset;
    h->column = s->column_offset;
    h->skip = s->skip;
    h->text_len = (uint32_t)s->text->len;
    h->text_hash = js_text_hash(s->text->buf, s->text->len);
}

static uint8_t *js_write_code(JSContext *ctx, size_t *plen, JSValueConst v)
{
    JSEmbedRT *e = &ctx->rt->embed;
    JSModuleDef *m = JS_VALUE_GET_TAG(v) == JS_TAG_MODULE ? JS_VALUE_GET_PTR(v) : NULL;
    JSObject *p = js_script_object(v);
    JSFunctionBytecode *b = js_code_of(v);
    JSValue func = JS_UNDEFINED;
    JSCodeHead h;
    uint8_t *code;
    size_t len;
    DynBuf d;
    int i, j;

    *plen = 0;
    if (!p || !b || !js_script_of(p)->text) {
        JS_ThrowTypeError(ctx, "not a script, function or module that has a source");
        return NULL;
    }
    if (JS_IsObject(v)) {
        if (b->closure_var_count != 0) {
            JS_ThrowTypeError(ctx, "the function has variables around it");
            return NULL;
        }
        v = JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b);
    }
    js_code_head(&h, js_script_of(p), m ? JS_CODE_MODULE : JS_VALUE_GET_TAG(v) == JS_TAG_FUNCTION_BYTECODE && js_script_of(p)->skip ? JS_CODE_FUNCTION : JS_CODE_SCRIPT);
    js_dbuf_init(ctx, &d);
    dbuf_put(&d, (uint8_t *)&h, sizeof(h));
    if (m) {
        for (i = 0; i < m->req_module_entries_count; i++) {
            JSReqModuleEntry *rme = &m->req_module_entries[i];

            dbuf_put_u32(&d, rme->position | (uint32_t)rme->source_phase << 31);
            dbuf_put_u32(&d, rme->line);
            dbuf_put_u32(&d, rme->column);
            dbuf_put_u32(&d, rme->attribute_count);
            for (j = 0; j < rme->attribute_count; j++) {
                size_t n = 0;
                const char *str = JS_ToCStringLen(ctx, &n, rme->attribute_list[j]);

                if (!str)
                    goto fail;
                dbuf_put_u32(&d, (uint32_t)n);
                dbuf_put(&d, (const uint8_t *)str, n);
                JS_FreeCString(ctx, str);
            }
        }
        h.requests = (uint32_t)(d.size - sizeof(h));
        /* a module that was linked has a function there */
        func = m->func_obj;
        m->func_obj = JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b);
    }
    e->writes_code = true;
    code = JS_WriteObject(ctx, &len, v, JS_WRITE_OBJ_BYTECODE);
    e->writes_code = false;
    if (m)
        m->func_obj = func;
    if (!code)
        goto fail;
    dbuf_put(&d, code, len);
    js_free(ctx, code);
    if (dbuf_error(&d)) {
        JS_ThrowOutOfMemory(ctx);
        goto fail;
    }
    memcpy(d.buf, &h, sizeof(h));
    *plen = d.size;
    return d.buf;
fail:
    dbuf_free(&d);
    return NULL;
}

uint8_t *JS_WriteCode(JSContext *ctx, size_t *len, JSValueConst v)
{
    return js_write_code(ctx, len, v);
}

/* Restores what a module asks for. -1: it is not as js_write_code left it, or there is an exception */
static int js_read_requests(JSContext *ctx, JSModuleDef *m, const uint8_t *p, const uint8_t *end)
{
    int i, j;

    for (i = 0; i < m->req_module_entries_count; i++) {
        JSReqModuleEntry *rme = &m->req_module_entries[i];
        uint32_t n, k;

        if (end - p < 16)
            return -1;
        rme->position = get_u32(p) & INT32_MAX;
        rme->source_phase = get_u32(p) >> 31;
        rme->line = get_u32(p + 4);
        rme->column = get_u32(p + 8);
        n = get_u32(p + 12);
        p += 16;
        if (n == 0)
            continue;
        if ((n & 1) || n > (size_t)(end - p) / 4)
            return -1;
        rme->attributes = JS_NewObjectProto(ctx, JS_NULL);
        rme->attribute_list = js_malloc(ctx, n * sizeof(JSValue));
        if (JS_IsException(rme->attributes) || !rme->attribute_list)
            return -1;
        for (j = 0; j < (int)n; j++) {
            JSValue v;

            if (end - p < 4 || (k = get_u32(p)) > (size_t)(end - p) - 4)
                return -1;
            v = JS_NewStringLen(ctx, (const char *)p + 4, k);
            if (JS_IsException(v))
                return -1;
            rme->attribute_list[rme->attribute_count++] = v;
            p += 4 + k;
            if (j & 1) {
                JSAtom key = JS_ValueToAtom(ctx, rme->attribute_list[j - 1]);
                int r = key == JS_ATOM_NULL ? -1 : JS_DefinePropertyValue(ctx, rme->attributes, key, js_dup(v), JS_PROP_C_W_E);

                JS_FreeAtom(ctx, key);
                if (r < 0)
                    return -1;
            }
        }
    }
    return p == end ? 0 : -1;
}

/* The script, module or function that the code is, with its functions in `ctx`; JS_UNINITIALIZED if it does not fit. */
static JSValue js_read_code(JSContext *ctx, JSObject *obj, const uint8_t *data, size_t len, int kind)
{
    JSEmbedRT *e = &ctx->rt->embed;
    JSScript *s = js_script_of(obj);
    JSObject *cur = e->cur_script;
    JSSourceText *text = e->text;
    JSCodeHead h, h1;
    JSValue v;

    if (!data || len < sizeof(h))
        return JS_UNINITIALIZED;
    memcpy(&h, data, sizeof(h));
    js_code_head(&h1, s, kind);
    h1.requests = h.requests;
    if (memcmp(&h, &h1, sizeof(h)) != 0 || h.requests > len - sizeof(h))
        return JS_UNINITIALIZED;
    data += sizeof(h);
    len -= sizeof(h) + h.requests;
    e->cur_script = obj;
    e->text = s->text;
    e->reads_code = true;
    v = JS_ReadObject(ctx, data + h.requests, len, JS_READ_OBJ_BYTECODE | JS_READ_OBJ_LAZY);
    e->reads_code = false;
    e->text = text;
    e->cur_script = cur;
    if (!JS_IsException(v)) {
        if (JS_VALUE_GET_TAG(v) == (kind == JS_CODE_MODULE ? JS_TAG_MODULE : JS_TAG_FUNCTION_BYTECODE) &&
            (kind != JS_CODE_MODULE || js_read_requests(ctx, JS_VALUE_GET_PTR(v), data, data + h.requests) == 0))
            return v;
        if (JS_VALUE_GET_TAG(v) == JS_TAG_MODULE)
            js_free_module_def(ctx, JS_VALUE_GET_PTR(v));
        else
            JS_FreeValue(ctx, v);
    }
    JS_FreeValue(ctx, JS_GetException(ctx));
    return JS_UNINITIALIZED;
}

/* ---- compiling ---- */

#if JS_ENABLE_DEBUGGER
static void js_tell_of_script(JSContext *ctx, const JSScript *s, JSDebugScriptFunc *tell, void *opaque);
#endif
JSValue JS_ReadScript(JSContext *ctx, const uint8_t *data, size_t len, int flags, const char *name)
{
    JSEmbedRT *e = &ctx->rt->embed;
    JSObject *cur = e->cur_script, *p;
    JSValue v = JS_NewString(ctx, name);

    if (JS_IsException(v))
        return v;
    p = js_new_script(ctx, NULL, v);
    JS_FreeValue(ctx, v);
    if (!p)
        return JS_EXCEPTION;
    e->cur_script = p;
    v = JS_ReadObject(ctx, data, len, flags);
    e->cur_script = cur;
#if JS_ENABLE_DEBUGGER
    if (unlikely(ctx->rt->debug_script != NULL) && !JS_IsException(v))
        js_tell_of_script(ctx, js_script_of(p), ctx->rt->debug_script, ctx->rt->debug_script_opaque);
#endif
    JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, p));
    return v;
}

/* What a module asks for, as the host sees it. The positions so far are in bytes. */
static int js_make_requests(JSContext *ctx, JSModuleDef *m, bool compiled)
{
    const JSScript *s = js_script_of(m->script);
    size_t len;
    const char *text = js_script_text(s, &len);
    int i;

    for (i = 0; i < m->req_module_entries_count; i++) {
        JSReqModuleEntry *rme = &m->req_module_entries[i];
        JSPropertyEnum *tab;
        uint32_t n, j;

        rme->specifier = JS_AtomToString(ctx, rme->module_name);
        if (JS_IsException(rme->specifier)) {
            rme->specifier = JS_UNDEFINED;
            return -1;
        }
        if (!compiled)
            continue;
        js_script_place(s, rme->position, &rme->line, &rme->column);
        rme->position = (int)js_utf16_units(text, rme->position);
        if (!JS_IsObject(rme->attributes))
            continue;
        if (JS_GetOwnPropertyNames(ctx, &tab, &n, rme->attributes, JS_GPN_STRING_MASK))
            return -1;
        rme->attribute_list = js_malloc(ctx, (n * 2 + 1) * sizeof(JSValue));
        for (j = 0; j < n && rme->attribute_list; j++) {
            JSValue key = JS_AtomToString(ctx, tab[j].atom), v = JS_GetProperty(ctx, rme->attributes, tab[j].atom);

            if (JS_IsException(key) || JS_IsException(v)) {
                JS_FreeValue(ctx, key);
                JS_FreeValue(ctx, v);
                break;
            }
            rme->attribute_list[rme->attribute_count++] = key;
            rme->attribute_list[rme->attribute_count++] = v;
        }
        JS_FreePropertyEnum(ctx, tab, n);
        if (j < n)
            return -1;
    }
    return 0;
}

#if JS_ENABLE_DEBUGGER
/* What a debugger is told of a script of the host: its text without what a wrapped function has around it. */
static void js_script_debug_info(const JSScript *s, JSDebugScript *info)
{
    info->id = (uint32_t)s->id;
    if (s->text)
        info->source = js_script_text(s, &info->source_len);
    info->line = s->line_offset + 1;
    info->col = s->column_offset + 1;
    info->is_module = s->is_module;
    info->is_eval = s->is_eval;
    if (!JS_IsString(s->name))
        info->filename = info->given_name = "";
}

static void js_tell_of_script(JSContext *ctx, const JSScript *s, JSDebugScriptFunc *tell, void *opaque)
{
    const char *name = JS_AtomToCString(ctx, s->filename);
    JSDebugScript info = { .ctx = ctx, .filename = name ? name : "", .given_name = name ? name : "" };

    js_script_debug_info(s, &info);
    tell(&info, opaque);
    JS_FreeCString(ctx, name);
}

void JS_TellOfScripts(JSContext *ctx, JSDebugScriptFunc *tell, void *opaque)
{
    int id = 0;

    while ((id = JS_GetNextScriptId(ctx->rt, id)) != 0) {
        js_tell_of_script(ctx, js_script_by_id(ctx, id), tell, opaque);
    }
}
#else
void JS_TellOfScripts(JSContext *ctx, JSDebugScriptFunc *tell, void *opaque) { (void)ctx; (void)tell; (void)opaque; }
#endif

/* Compiles the script `obj`, or takes it from `code`. */
static JSValue js_embed_compile(JSContext *ctx, JSObject *obj, QJSCode *code, int kind, int line, int column, int flags)
{
    JSEmbedRT *e = &ctx->rt->embed;
    JSScript *s = js_script_of(obj);
    JSValue v = JS_UNINITIALIZED;
    const char *filename;

    if (js_embed_may_compile(ctx))
        return JS_EXCEPTION;
    if (code) {
        v = js_read_code(ctx, obj, code->data, code->len, kind);
        code->rejected = JS_IsUninitialized(v);
#if JS_ENABLE_DEBUGGER
        if (unlikely(ctx->debug_trace != NULL) && !code->rejected) {
            /* a debugger needs the places to stop at, which only new code has. The host is told that its code was good. */
            if (kind == JS_CODE_MODULE)
                js_free_module_def(ctx, JS_VALUE_GET_PTR(v));
            else
                JS_FreeValue(ctx, v);
            v = JS_UNINITIALIZED;
        } else if (unlikely(ctx->rt->debug_script != NULL) && !code->rejected) {
            js_tell_of_script(ctx, s, ctx->rt->debug_script, ctx->rt->debug_script_opaque);
        }
#endif
    }
    if (JS_IsUninitialized(v)) {
        JSSourceText *text = e->text;

        filename = JS_AtomToCString(ctx, s->filename);
        if (!filename)
            return JS_EXCEPTION;
        e->next_script = obj;
        e->column = column;
        e->hashbang = kind == JS_CODE_FUNCTION && !strncmp(s->text->buf + s->skip, "#!", 2) ? s->skip : 0;
        e->wrapped_start = kind == JS_CODE_FUNCTION ? s->skip : 0;
        e->wrapped_end = kind == JS_CODE_FUNCTION ? (int)s->text->len - s->skip_end : 0;
        e->text = s->text;
        /* what was found so far can be in a string */
        if (JS_IsString(s->source_url) || JS_IsString(s->source_map_url)) {
            JSValue url, map;

            js_magic_comments(ctx, s->text->buf, s->text->len, &url, &map);
            if (JS_IsString(url)) {
                JS_FreeValue(ctx, s->source_url);
                s->source_url = JS_UNDEFINED;
                e->magic = s;
            }
            if (JS_IsString(map)) {
                JS_FreeValue(ctx, s->source_map_url);
                s->source_map_url = JS_UNDEFINED;
                e->magic = s;
            }
            JS_FreeValue(ctx, url);
            JS_FreeValue(ctx, map);
        }
        v = JS_EvalInternal(ctx, ctx->global_obj, s->text->buf, s->text->len, filename, line,
                            (flags & ~JS_EVAL_TYPE_MASK) | (kind == JS_CODE_MODULE ? JS_EVAL_TYPE_MODULE : JS_EVAL_TYPE_GLOBAL) | JS_EVAL_FLAG_COMPILE_ONLY, -1);
        e->text = text;
        e->magic = NULL;
        e->next_script = NULL;
        e->column = 0;
        e->hashbang = 0;
        e->wrapped_start = e->wrapped_end = 0;
        JS_FreeCString(ctx, filename);
        if (JS_IsException(v)) {
            js_place_in_script(ctx, obj);
            return v;
        }
        if (kind == JS_CODE_MODULE && js_make_requests(ctx, JS_VALUE_GET_PTR(v), true)) {
            js_free_module_def(ctx, JS_VALUE_GET_PTR(v));
            return JS_EXCEPTION;
        }
    } else if (kind == JS_CODE_MODULE) {
        JSModuleDef *m = JS_VALUE_GET_PTR(v);

        m->script = obj;
        js_dup(JS_MKPTR(JS_TAG_OBJECT, obj));
        m->resolve_tried = true;
        JS_FreeAtom(ctx, m->module_name);
        m->module_name = JS_DupAtom(ctx, s->filename);
        if (js_make_requests(ctx, m, false)) {
            js_free_module_def(ctx, m);
            return JS_EXCEPTION;
        }
    }
    return v;
}

JSValue JS_CompileScript(JSContext *ctx, const QJSSource *src, QJSCode *code, int eval_flags)
{
    JSObject *p = js_script_from(ctx, src, "", "", false);
    JSValue v;

    if (!p)
        return JS_EXCEPTION;
    v = js_embed_compile(ctx, p, code, JS_CODE_SCRIPT, 1 + src->line_offset, src->column_offset, eval_flags);
    JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, p));
    return v;
}

JSValue JS_CompileModule(JSContext *ctx, const QJSSource *src, QJSCode *code, int eval_flags)
{
    JSObject *p = js_script_from(ctx, src, "", "", true);
    JSValue v;

    if (!p)
        return JS_EXCEPTION;
    v = js_embed_compile(ctx, p, code, JS_CODE_MODULE, 1 + src->line_offset, src->column_offset, eval_flags);
    if (!JS_IsException(v))
        js_script_of(p)->module = JS_VALUE_GET_PTR(v);
    JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, p));
    return v;
}

JSValue JS_RunScript(JSContext *ctx, JSValueConst script)
{
    JSFunctionBytecode *b;
    JSValue fun;

    if (JS_VALUE_GET_TAG(script) != JS_TAG_FUNCTION_BYTECODE)
        return JS_ThrowTypeError(ctx, "not a script");
    if (js_embed_may_run(ctx))
        return JS_EXCEPTION;
    b = JS_VALUE_GET_PTR(script);
    if (b->realm == ctx) {
        fun = js_dup(script);
    } else {
        /* its functions belong to the context where it was compiled: this one gets its own */
        JSScript *s;

        if (!b->script)
            return JS_ThrowTypeError(ctx, "not a script that JS_CompileScript made");
        s = js_script_of(b->script);
        if (!s->code && !(s->code = js_write_code(ctx, &s->code_len, script)))
            return JS_EXCEPTION;
        fun = js_read_code(ctx, b->script, s->code, s->code_len, JS_CODE_SCRIPT);
        if (JS_IsUninitialized(fun))
            return JS_ThrowInternalError(ctx, "the script cannot be made for this context");
    }
    return JS_EvalFunctionInternal(ctx, fun, ctx->global_obj, NULL, NULL);
}

/* Whether the name can stand in a list of parameters */
static bool js_is_param_name(JSContext *ctx, JSAtom atom)
{
    JSValue v = JS_AtomToString(ctx, atom);
    JSString *p;
    uint32_t i, c;
    bool ok;

    if (JS_IsException(v))
        return false;
    p = JS_VALUE_GET_STRING(v);
    ok = p->len != 0;
    for (i = 0; i < p->len && ok; i++) {
        c = string_get(p, i);
        if (is_hi_surrogate(c) && i + 1 < p->len && is_lo_surrogate(string_get(p, i + 1)))
            c = from_surrogate(c, string_get(p, ++i));
        ok = i == 0 ? lre_js_is_ident_first(c) : lre_js_is_ident_next(c);
    }
    JS_FreeValue(ctx, v);
    return ok;
}

/* Whether the program is nothing but one function expression in parentheses: a body cannot end it early and add code of its own */
static bool js_is_one_function(JSValueConst v)
{
    JSFunctionBytecode *b = JS_VALUE_GET_PTR(v), *f;
    int i;

    for (i = 0; i < b->cpool_count; i++) {
        if (JS_VALUE_GET_TAG(b->cpool[i]) != JS_TAG_FUNCTION_BYTECODE)
            continue;
        f = JS_VALUE_GET_PTR(b->cpool[i]);
        if (f->script_pos == 1 && (size_t)f->source_len + 2 == js_script_of(b->script)->text->len)
            return true;
    }
    return false;
}

JSValue JS_CompileFunctionWithParams(JSContext *ctx, const QJSSource *src, QJSCode *code, int n_params, const JSAtom *params, int n_scopes,
                                     JSValueConst *scopes, int eval_flags)
{
    JSObject *p = NULL;
    JSValue v = JS_EXCEPTION, fun, arr;
    QJSSource src1 = *src;
    size_t head = 0;
    DynBuf d;
    int i;

    if (code)
        code->rejected = true;
    js_dbuf_init(ctx, &d);
    dbuf_putstr(&d, "(function (");
    for (i = 0; i < n_params; i++) {
        const char *str;

        if (!js_is_param_name(ctx, params[i])) {
            if (!JS_HasException(ctx))
                JS_ThrowSyntaxError(ctx, "a parameter has no valid name");
            goto fail;
        }
        str = JS_AtomToCString(ctx, params[i]);
        if (!str)
            goto fail;
        dbuf_printf(&d, i ? ", %s" : "%s", str);
        JS_FreeCString(ctx, str);
    }
    dbuf_putstr(&d, ") {\n");
    /* the first line of the body starts where the host says */
    for (i = 0; i < src->column_offset && i < 65536; i++)
        dbuf_putc(&d, ' ');
    dbuf_putc(&d, '\0');
    if (dbuf_error(&d)) {
        JS_ThrowOutOfMemory(ctx);
        goto fail;
    }
    if (n_scopes)
        src1.free_func = NULL; /* the text is needed twice */
    p = js_script_from(ctx, &src1, (char *)d.buf, "\n})", false);
    if (!p)
        goto fail;
    v = js_embed_compile(ctx, p, n_scopes ? NULL : code, JS_CODE_FUNCTION, src->line_offset, 0, eval_flags);
    if (JS_IsException(v))
        goto done;
    if (code && !n_scopes && !code->rejected) {
        v = js_closure(ctx, v, NULL, NULL);
        goto done;
    }
    if (!js_is_one_function(v)) {
        JS_FreeValue(ctx, v);
        v = JS_ThrowSyntaxError(ctx, "Unexpected token '}'");
        goto done;
    }
    if (n_scopes == 0) {
        v = JS_EvalFunctionInternal(ctx, v, ctx->global_obj, NULL, NULL);
        goto done;
    }

    /* the same function again, in as many `with` statements. Their objects are elements of `this`, which none of them can hide. */
    JS_FreeValue(ctx, v);
    JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, p));
    p = NULL;
    v = JS_EXCEPTION;
    head = d.size;
    dbuf_putstr(&d, "(function () {");
    for (i = 0; i < n_scopes; i++)
        dbuf_printf(&d, "with (this[%d]) ", i);
    dbuf_putstr(&d, "return ");
    if (dbuf_put(&d, d.buf + 1, head - 1) || dbuf_error(&d)) {
        JS_ThrowOutOfMemory(ctx);
        goto fail;
    }
    p = js_script_from(ctx, &src1, (char *)d.buf + head, "\n}})", false);
    if (!p)
        goto fail;
    fun = js_embed_compile(ctx, p, NULL, JS_CODE_FUNCTION, src->line_offset, 0, eval_flags & ~JS_EVAL_FLAG_STRICT);
    if (!JS_IsException(fun))
        fun = JS_EvalFunctionInternal(ctx, fun, ctx->global_obj, NULL, NULL);
    if (JS_IsException(fun))
        goto done;
    arr = JS_NewArray(ctx);
    for (i = 0; i < n_scopes && !JS_IsException(arr); i++) {
        if (JS_DefinePropertyValueUint32(ctx, arr, i, js_dup(scopes[i]), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, arr);
            arr = JS_EXCEPTION;
        }
    }
    if (!JS_IsException(arr))
        v = JS_Call(ctx, fun, arr, 0, NULL);
    JS_FreeValue(ctx, arr);
    JS_FreeValue(ctx, fun);
done:
    if (n_scopes && src->free_func)
        src->free_func(ctx->rt, src->free_opaque, (const uint8_t *)src->text);
    if (p)
        JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, p));
    dbuf_free(&d);
    return v;
fail:
    if (src->free_func && (n_scopes || !p))
        src->free_func(ctx->rt, src->free_opaque, (const uint8_t *)src->text);
    dbuf_free(&d);
    return JS_EXCEPTION;
}

/* ---- import(), import.meta, eval ---- */

void JS_SetImportHooks(JSRuntime *rt, QJSImportHook *import, QJSImportMetaHook *meta, void *opaque)
{
    rt->embed.import_hook = import;
    rt->embed.meta_hook = meta;
    rt->embed.import_opaque = opaque;
}

static JSValue js_embed_import(JSContext *ctx, JSValueConst specifier, int phase, JSValueConst attributes)
{
    JSEmbedRT *e = &ctx->rt->embed;
    JSObject *p = js_running_script(ctx);
    QJSScriptInfo info;
    JSHostSaved saved;
    JSValue ret;

    memset(&info, 0, sizeof(info));
    info.name = info.source_url = info.source_map_url = info.host_data = JS_UNDEFINED;
    if (p) {
        js_script_info(js_script_of(p), &info);
        if (js_script_of(p)->is_eval)
            info.name = js_script_of(p)->import_name;
        js_dup(JS_MKPTR(JS_TAG_OBJECT, p));
    }
    js_host_enter(ctx, &saved);
    ret = e->import_hook(ctx, &info, specifier, phase, attributes, e->import_opaque);
    js_host_leave(ctx, &saved);
    if (JS_IsException(ret))
        js_host_failed(ctx);
    if (p)
        JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, p));
    return ret;
}

static JSModuleDef *js_embed_running_module(JSContext *ctx)
{
    JSObject *p = ctx->rt->embed.last_script_id != 0 ? js_running_script(ctx) : NULL;

    return p ? js_script_of(p)->module : NULL;
}

static int js_embed_import_meta(JSContext *ctx, JSModuleDef *m, JSValueConst meta)
{
    JSEmbedRT *e = &ctx->rt->embed;
    JSHostSaved saved;

    js_host_enter(ctx, &saved);
    e->meta_hook(ctx, m, meta, e->import_opaque);
    js_host_leave(ctx, &saved);
    return js_host_failed(ctx) ? -1 : 0;
}

void JS_SetCodegenHook(JSRuntime *rt, QJSCodegenHook *hook, void *opaque)
{
    rt->embed.codegen_hook = hook;
    rt->embed.codegen_opaque = opaque;
}

static int js_embed_codegen(JSContext *ctx, JSValueConst source, JSValue *replacement)
{
    JSEmbedRT *e = &ctx->rt->embed;
    JSHostSaved saved;
    int r;

    /* anything else is the value of the `eval` */
    if (!JS_IsString(source) && js_host_object_of(source) == NULL)
        return 1;
    js_host_enter(ctx, &saved);
    r = e->codegen_hook(ctx, source, !JS_IsString(source), replacement, e->codegen_opaque);
    js_host_leave(ctx, &saved);
    if (r > 0)
        return 1;
    JS_FreeValue(ctx, *replacement);
    *replacement = JS_UNDEFINED;
    if (r == 0) {
        JSValue err = JS_MakeError2(ctx, JS_EVAL_ERROR, true, "Code generation from strings disallowed for this context");

        if (!JS_IsException(err))
            JS_Throw(ctx, err);
        return -1;
    }
    js_host_failed(ctx);
    return -1;
}

/* ---- modules ---- */

static void js_embed_module_gone(JSContext *ctx, JSModuleDef *m)
{
    struct list_head *el;

    if (m->script) {
        if (js_script_of(m->script) != NULL && js_script_of(m->script)->module == m) { /* the script can be gone before the module */
            /* the scripts of an `eval` in it name it too */
            list_for_each(el, &ctx->rt->embed.scripts)
                if (list_entry(el, JSScript, link)->module == m)
                    list_entry(el, JSScript, link)->module = NULL;
        }
        JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, m->script));
    }
    if (m->running)
        js_async_function_free(ctx->rt, m->running);
    JS_FreeValue(ctx, m->steps_result);
}

int JS_ModuleRequestCount(JSModuleDef *m)
{
    return m->req_module_entries_count;
}

void JS_GetModuleRequest(JSModuleDef *m, int i, QJSModuleRequest *out)
{
    JSReqModuleEntry *rme = &m->req_module_entries[i];

    out->specifier = rme->specifier;
    out->phase = !rme->source_phase;
    out->n_attributes = rme->attribute_count / 2;
    out->attributes = rme->attribute_list;
    out->position = rme->position;
    out->line = rme->line;
    out->column = rme->column;
}

void JS_SetModuleRequestSource(JSContext *ctx, JSModuleDef *m, int i, JSValueConst source)
{
    JSReqModuleEntry *rme = &m->req_module_entries[i];

    JS_FreeValue(ctx, rme->source);
    rme->source = js_dup(source);
}

static int js_embed_resolve(JSContext *ctx, JSModuleDef *m, QJSResolveHook *resolve, void *opaque)
{
    JSHostSaved saved;
    JSModuleDef *m1;
    int i;

    if (m->resolved)
        return 0;
    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
    m->resolved = m->resolve_tried = true;
    for (i = 0; i < m->req_module_entries_count; i++) {
        js_host_enter(ctx, &saved);
        m1 = resolve(ctx, m, i, opaque);
        js_host_leave(ctx, &saved);
        if (!m1) {
            if (!js_host_failed(ctx))
                JS_ThrowReferenceError(ctx, "a module was not found");
            goto fail;
        }
        if (m->req_module_entries[i].source_phase)
            continue;
        m->req_module_entries[i].module = m1;
        if (js_embed_resolve(ctx, m1, resolve, opaque))
            goto fail;
    }
    return 0;
fail:
    js_unresolve_module(ctx, m);
    return -1;
}

int JS_LinkModule(JSContext *ctx, JSModuleDef *m, QJSResolveHook *resolve, void *opaque)
{
    if (js_embed_may_compile(ctx))
        return -1;
    if (m->status != JS_MODULE_STATUS_UNLINKED)
        return 0;
    if (js_embed_resolve(ctx, m, resolve, opaque) || js_create_module_function(ctx, m) < 0 || js_link_module(ctx, m) < 0)
        return -1;
    return 0;
}

JSValue JS_EvaluateModule(JSContext *ctx, JSModuleDef *m)
{
    JSValue ret;

    if (js_embed_may_run(ctx))
        return JS_EXCEPTION;
    if (m->status == JS_MODULE_STATUS_UNLINKED || m->status == JS_MODULE_STATUS_LINKING)
        return JS_ThrowTypeError(ctx, "the module is not linked");
    if (m->status == JS_MODULE_STATUS_EVALUATING)
        return JS_ThrowTypeError(ctx, "the module is being evaluated");
    ctx->rt->job_depth++;
    ret = js_evaluate_module(ctx, m);
    ctx->rt->job_depth--;
    if (!JS_IsException(ret) && m->steps != NULL && !m->eval_has_exception && js_promise_of(m->steps_result) != NULL) {
        JS_FreeValue(ctx, ret);
        ret = js_dup(m->steps_result);
    }
    if (JS_IsTerminating(ctx->rt)) {
        JS_FreeValue(ctx, ret);
        js_host_failed(ctx);
        ret = JS_EXCEPTION;
    }
    js_end_job(ctx->rt);
    return ret;
}

QJSModuleStatus JS_GetModuleStatus(JSModuleDef *m)
{
    if (m->eval_has_exception)
        return QJS_MODULE_ERRORED;
    switch (m->status) {
    case JS_MODULE_STATUS_UNLINKED:
        return QJS_MODULE_UNINSTANTIATED;
    case JS_MODULE_STATUS_LINKING:
        return QJS_MODULE_INSTANTIATING;
    case JS_MODULE_STATUS_LINKED:
        return QJS_MODULE_INSTANTIATED;
    case JS_MODULE_STATUS_EVALUATING:
        return QJS_MODULE_EVALUATING;
    default:
        return QJS_MODULE_EVALUATED; /* with an `await` in it, it is that before its promise is settled */
    }
}

JSValue JS_GetModuleError(JSContext *ctx, JSModuleDef *m)
{
    return m->eval_has_exception ? js_dup(m->eval_exception) : JS_UNDEFINED;
}

bool JS_ModuleHasTopLevelAwait(JSModuleDef *m)
{
    return m->has_tla;
}

/* The modules that `m` needs, itself first. NULL: no memory */
static JSModuleDef **js_module_graph(JSContext *ctx, JSModuleDef *m, int *pn)
{
    JSModuleDef **tab = js_malloc_rt(ctx->rt, 8 * sizeof(*tab)), **tab1;
    int n = 1, size = 8, i, j, k;

    if (!tab)
        return NULL;
    tab[0] = m;
    for (i = 0; i < n; i++) {
        for (j = 0; j < tab[i]->req_module_entries_count; j++) {
            JSModuleDef *m1 = tab[i]->req_module_entries[j].module;

            for (k = 0; k < n && tab[k] != m1; k++)
                ;
            if (k < n || m1 == NULL)
                continue;
            if (n == size) {
                size *= 2;
                tab1 = js_realloc_rt(ctx->rt, tab, size * sizeof(*tab));
                if (!tab1) {
                    js_free_rt(ctx->rt, tab);
                    return NULL;
                }
                tab = tab1;
            }
            tab[n++] = m1;
        }
    }
    *pn = n;
    return tab;
}

static JSContext *js_module_context(JSModuleDef *m)
{
    JSFunctionBytecode *b = js_code_of(m->func_obj);

    return b ? b->realm : m->steps_context;
}

bool JS_ModuleGraphIsAsync(JSModuleDef *m)
{
    JSContext *ctx = js_module_context(m);
    JSModuleDef **tab;
    bool found = false;
    int n, i;

    if (m->has_tla || !ctx || !(tab = js_module_graph(ctx, m, &n)))
        return m->has_tla;
    for (i = 0; i < n; i++)
        found |= tab[i]->has_tla;
    js_free_rt(ctx->rt, tab);
    return found;
}

/* Where in the code of `b` the address `pc` is, or -1 */
static int js_code_offset(const JSFunctionBytecode *b, const uint8_t *pc)
{
#if QJS_REGVM
    return pc != NULL && pc >= b->regvm_code && pc < b->regvm_code + b->regvm_len ? (int)(pc - b->regvm_code) : -1;
#else
    /* the address is behind the instruction's first byte */
    return pc != NULL && pc > b->byte_code_buf && pc <= b->byte_code_buf + b->byte_code_len ? (int)(pc - b->byte_code_buf - 1) : -1;
#endif
}

/* Where a function that waits goes on: its line and column, from 1 */
static int js_async_place(JSContext *ctx, JSAsyncFunctionData *s, int *column)
{
    JSStackFrame *sf = &s->func_state.frame;
    JSFunctionBytecode *b = js_code_of(sf->cur_func);

    int pc = b && s->is_active ? js_code_offset(b, sf->cur_pc) : -1;

    return pc >= 0 ? find_line_num(ctx, b, pc, column) : 0;
}

int JS_GetStalledAwaits(JSContext *ctx, JSModuleDef *m, QJSStalled **out)
{
    JSModuleDef **tab;
    QJSStalled *list;
    int n, i, count = 0;

    *out = NULL;
    tab = js_module_graph(ctx, m, &n);
    list = tab ? js_malloc(ctx, n * sizeof(*list)) : NULL;
    if (!list) {
        js_free(ctx, tab);
        return -1;
    }
    for (i = 0; i < n; i++) {
        JSModuleDef *m1 = tab[i];
        int line, column = 1;

        if (m1->status != JS_MODULE_STATUS_EVALUATING_ASYNC || !m1->has_tla || m1->pending_async_dependencies > 0 || m1->eval_has_exception ||
            !m1->running || !m1->running->is_active)
            continue;
        line = js_async_place(ctx, m1->running, &column);
        list[count].module = m1;
        list[count].line = max_int(line - 1, 0);
        list[count].column = max_int(column - 1, 0);
        count++;
    }
    js_free(ctx, tab);
    *out = list;
    return count;
}

static int js_synthetic_init(JSContext *ctx, JSModuleDef *m)
{
    JSHostSaved saved;
    JSValue v;

    js_host_enter(ctx, &saved);
    v = m->steps(ctx, m, m->steps_opaque);
    js_host_leave(ctx, &saved);
    if (JS_IsException(v)) {
        js_host_failed(ctx);
        return -1;
    }
    set_value(ctx, &m->steps_result, v);
    return 0;
}

JSValue JS_NewSyntheticModule(JSContext *ctx, JSValueConst name, int n_exports, const JSAtom *exports, QJSSyntheticSteps *steps, void *opaque)
{
    QJSSource src = { .text = "", .len = 0, .name = name, .source_map_url = JS_UNDEFINED, .host_data = JS_UNDEFINED };
    JSObject *p = js_script_from(ctx, &src, "", "", true);
    JSModuleDef *m;
    int i;

    if (!p)
        return JS_EXCEPTION;
    m = js_new_module_def(ctx, JS_DupAtom(ctx, js_script_of(p)->filename));
    if (!m) {
        JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, p));
        return JS_EXCEPTION;
    }
    m->script = p;
    js_script_of(p)->module = m;
    m->init_func = js_synthetic_init;
    m->steps = steps;
    m->steps_opaque = opaque;
    m->steps_context = ctx;
    m->resolved = m->resolve_tried = true;
    for (i = 0; i < n_exports; i++)
        if (!add_export_entry2(ctx, NULL, m, JS_ATOM_NULL, exports[i], JS_EXPORT_TYPE_LOCAL))
            goto fail;
    /* its exports can be set from now on */
    if (js_create_module_function(ctx, m))
        goto fail;
    return JS_NewModuleValue(ctx, m);
fail:
    js_free_module_def(ctx, m);
    return JS_EXCEPTION;
}

int JS_SetSyntheticExport(JSContext *ctx, JSModuleDef *m, JSAtom name, JSValue v)
{
    JSExportEntry *me = m->steps_context ? find_export_entry(ctx, m, name) : NULL;

    if (!me) {
        JS_FreeValue(ctx, v);
        JS_ThrowReferenceErrorNotDefined(ctx, name);
        return -1;
    }
    set_value(ctx, me->u.local.var_ref->pvalue, v);
    return 0;
}

bool JS_ModuleOffsetToPlace(JSModuleDef *m, int offset, int *line, int *column)
{
    const char *text;
    size_t len;

    if (!m->script || offset < 0 || !(text = js_script_text(js_script_of(m->script), &len)))
        return false;
    js_script_place(js_script_of(m->script), js_utf16_offset(text, len, offset), line, column);
    return true;
}
