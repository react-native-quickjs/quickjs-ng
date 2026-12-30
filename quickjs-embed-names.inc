/* The names that V8 shows in a stack for functions without one: "a.b" for a.b = function () {}, "f.signal" for f(() => {}, { signal }).
   They follow the parser of V8 (FuncNameInferrer): the names that lead to a function wait on a stack, and the functions in a list, until an
   assignment, a declaration or a property ends. Nothing of this happens when a source is compiled: the first stack that shows such a function
   has the script parsed once more. */

typedef struct JSInferredName {
    int pos; /* of the function in the text */
    JSAtom name;
} JSInferredName;

typedef struct JSNameInfer {
    struct { JSAtom atom; bool is_var; } *names;
    int *funcs;
    JSInferredName *found;
    int name_count, name_size, func_count, func_size, found_count, found_size;
    int name_base, func_base; /* where the function that is parsed begins */
    int depth;
    const uint8_t *call_start, *call_end; /* the last expression that is a call */
    const uint8_t *hint_ptr; /* a function that begins there gets the name `hint` */
    JSAtom hint;
    bool computed; /* the method that comes next has a computed key: it is named like a function without a name */
    bool failed; /* no memory */
} JSNameInfer;

typedef struct JSNameMark {
    int names, funcs, name_base, func_base, depth;
} JSNameMark;

static void js_infer_push(JSParseState *s, JSAtom atom, bool is_var)
{
    JSNameInfer *f = s->infer;

    if (likely(!f) || atom == JS_ATOM_NULL || atom == JS_ATOM_prototype)
        return;
    if (js_resize_array(s->ctx, (void **)&f->names, sizeof(f->names[0]), &f->name_size, f->name_count + 1)) {
        f->failed = true;
        return;
    }
    f->names[f->name_count].atom = JS_DupAtom(s->ctx, atom);
    f->names[f->name_count++].is_var = is_var;
}

static void js_infer_cut(JSParseState *s, int count)
{
    JSNameInfer *f = s->infer;

    while (f->name_count > count)
        JS_FreeAtom(s->ctx, f->names[--f->name_count].atom);
}

/* Around each expression, declaration and property */
static void js_infer_enter(JSParseState *s, JSNameMark *m)
{
    JSNameInfer *f = s->infer;

    if (likely(!f))
        return;
    m->names = f->name_count;
    f->depth++;
}

static void js_infer_leave(JSParseState *s, const JSNameMark *m)
{
    JSNameInfer *f = s->infer;

    if (likely(!f))
        return;
    js_infer_cut(s, m->names);
    if (--f->depth == 0)
        f->func_count = f->func_base;
}

/* The functions that wait get the names that wait. */
static void js_infer_now(JSParseState *s)
{
    JSNameInfer *f = s->infer;
    JSContext *ctx = s->ctx;
    JSAtom name = JS_ATOM_NULL;
    DynBuf d;
    int i;

    if (likely(!f) || f->func_count == f->func_base)
        return;
    js_dbuf_init(ctx, &d);
    for (i = f->name_base; i < f->name_count; i++) {
        const char *str;

        if (f->names[i].is_var && i + 1 < f->name_count && f->names[i + 1].is_var)
            continue;
        if (d.size != 0)
            dbuf_putc(&d, '.');
        str = JS_AtomToCString(ctx, f->names[i].atom);
        if (str)
            dbuf_putstr(&d, str);
        JS_FreeCString(ctx, str);
    }
    if (d.size != 0 && !dbuf_error(&d))
        name = JS_NewAtomLen(ctx, (const char *)d.buf, d.size);
    f->failed |= dbuf_error(&d);
    dbuf_free(&d);
    for (i = f->func_base; i < f->func_count && name != JS_ATOM_NULL; i++) {
        if (js_resize_array(ctx, (void **)&f->found, sizeof(f->found[0]), &f->found_size, f->found_count + 1)) {
            f->failed = true;
            break;
        }
        f->found[f->found_count].pos = f->funcs[i];
        f->found[f->found_count++].name = JS_DupAtom(ctx, name);
    }
    JS_FreeAtom(ctx, name);
    f->func_count = f->func_base;
}

static void js_infer_drop_last(JSParseState *s)
{
    JSNameInfer *f = s->infer;

    if (unlikely(f) && f->func_count > f->func_base)
        f->func_count--;
}

/* A value was assigned, whose text begins at `start`. That of a call is none of the functions in it. */
static void js_infer_assigned(JSParseState *s, const uint8_t *start)
{
    JSNameInfer *f = s->infer;

    if (likely(!f))
        return;
    if (f->call_start == start && f->call_end == s->last_ptr)
        js_infer_drop_last(s);
    else
        js_infer_now(s);
}

/* The name after `function`, or JS_ATOM_NULL */
static JSAtom js_infer_own_name(JSContext *ctx, const uint8_t *p, const uint8_t *end)
{
    static const char *const words[] = { "async", "function" };
    const uint8_t *from;
    int i;

    for (i = 0; i < 2; i++) {
        const size_t n = strlen(words[i]);

        if ((size_t)(end - p) > n && !memcmp(p, words[i], n))
            p += n;
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == '*'))
            p++;
    }
    for (from = p; p < end && (lre_js_is_ident_next(*p) || *p >= 0x80); p++)
        ;
    return p == from ? JS_ATOM_NULL : JS_NewAtomLen(ctx, (const char *)from, p - from);
}
