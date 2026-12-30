/*
 * What tools see of a running program: a CPU profile, a heap snapshot, where memory is allocated, and how often functions ran.
 *
 * Part of quickjs.c. Nothing here costs anything while it is not in use: the profilers hang on slow paths that exist anyway (the poll for
 * interrupts, the limit of the allocator). Their own memory comes from malloc(), so that they do not show up in what they measure and may run
 * inside an allocation of the engine.
 */

/* ---- text ---- */

typedef struct InspOut {
    char *buf;
    size_t len, cap;
    bool failed;
    JSInspectWriteFunc *write;      /* where full buffers go; NULL: the text is kept */
    void *opaque;
} InspOut;

enum { INSP_CHUNK = 100 * 1024 };

static bool insp_room(InspOut *o, size_t n)
{
    if (o->failed)
        return false;
    if (o->write != NULL && o->len + n > INSP_CHUNK && o->len != 0) {
        if (!o->write(o->opaque, o->buf, o->len))
            o->failed = true;
        o->len = 0;
        if (o->failed)
            return false;
    }
    if (o->len + n > o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 4096;
        char *p;

        while (cap < o->len + n)
            cap *= 2;
        p = insp_realloc(o->buf, cap);
        if (p == NULL) {
            o->failed = true;
            return false;
        }
        o->buf = p;
        o->cap = cap;
    }
    return true;
}

static void insp_put(InspOut *o, const char *s, size_t n)
{
    if (insp_room(o, n)) {
        memcpy(o->buf + o->len, s, n);
        o->len += n;
    }
}

static void insp_puts(InspOut *o, const char *s) { insp_put(o, s, strlen(s)); }

static void insp_num(InspOut *o, uint64_t v)
{
    char tmp[24], *p = tmp + sizeof(tmp);

    do {
        *--p = (char)('0' + v % 10);
        v /= 10;
    } while (v != 0);
    insp_put(o, p, tmp + sizeof(tmp) - p);
}

static void insp_int(InspOut *o, int64_t v)
{
    if (v < 0)
        insp_put(o, "-", 1);
    insp_num(o, v < 0 ? -(uint64_t)v : (uint64_t)v);
}

/* A JSON string of UTF-8 as the engine writes it: half of a surrogate pair is three bytes there, and an escape here. */
static void insp_quote(InspOut *o, const char *s, size_t n)
{
    size_t i;

    insp_put(o, "\"", 1);
    for (i = 0; i < n; i++) {
        uint8_t c = (uint8_t)s[i];
        char esc[8];

        if (c == '"' || c == '\\') {
            esc[0] = '\\';
            esc[1] = (char)c;
            insp_put(o, esc, 2);
        } else if (c < 0x20) {
            insp_put(o, esc, (size_t)snprintf(esc, sizeof(esc), "\\u%04x", c));
        } else if (c == 0xed && n - i >= 3 && (uint8_t)s[i + 1] >= 0xa0) {
            insp_put(o, esc, (size_t)snprintf(esc, sizeof(esc), "\\u%04x", 0xd000 | (s[i + 1] & 0x3f) << 6 | (s[i + 2] & 0x3f)));
            i += 2;
        } else {
            insp_put(o, s + i, 1);
        }
    }
    insp_put(o, "\"", 1);
}

/* An atom as text, without an allocation of the engine: at most `max` bytes. */
static size_t insp_atom(JSRuntime *rt, char *buf, size_t max, JSAtom atom)
{
    buf[0] = '\0';
    if (atom != JS_ATOM_NULL)
        JS_AtomGetStrRT(rt, buf, (int)max, atom);
    return strlen(buf);
}

/* ---- names ---- */

static bool insp_index(JSRuntime *rt, JSAtom atom, uint32_t *pidx)
{
    if (!__JS_AtomIsTaggedInt(atom))
        return false;
    (void)rt;
    *pidx = __JS_AtomToUInt32(atom);
    return true;
}

/* The characters of a string as UTF-8, as many as fit. */
static size_t insp_string(const JSString *s, char *buf, size_t max)
{
    size_t n = 0;
    uint32_t i;

    for (i = 0; i < s->len && n + 5 < max; i++) {
        uint32_t c = s->is_wide_char ? str16((JSString *)s)[i] : str8((JSString *)s)[i];

        if (c >= 0xd800 && c < 0xdc00 && i + 1 < s->len && s->is_wide_char) {
            uint32_t d = str16((JSString *)s)[i + 1];

            if (d >= 0xdc00 && d < 0xe000) {
                c = 0x10000 + ((c & 0x3ff) << 10) + (d & 0x3ff);
                i++;
            }
        }
        if (c < 0x80) {
            buf[n++] = (char)c;
        } else if (c < 0x800) {
            buf[n++] = (char)(0xc0 | c >> 6);
            buf[n++] = (char)(0x80 | (c & 0x3f));
        } else if (c < 0x10000) {
            buf[n++] = (char)(0xe0 | c >> 12);
            buf[n++] = (char)(0x80 | (c >> 6 & 0x3f));
            buf[n++] = (char)(0x80 | (c & 0x3f));
        } else {
            buf[n++] = (char)(0xf0 | c >> 18);
            buf[n++] = (char)(0x80 | (c >> 12 & 0x3f));
            buf[n++] = (char)(0x80 | (c >> 6 & 0x3f));
            buf[n++] = (char)(0x80 | (c & 0x3f));
        }
    }
    buf[n] = '\0';
    return n;
}

static JSValue insp_own(JSRuntime *rt, JSObject *p, JSAtom atom)
{
    JSProperty *pr;
    JSShapeProperty *prs = find_own_property(&pr, p, atom);

    (void)rt;
    if (prs == NULL || (prs->flags & JS_PROP_TMASK) != JS_PROP_NORMAL)
        return JS_UNDEFINED;
    return pr->u.value;
}

/* The object's own Symbol.toStringTag, if it is a string. The ones of the engine are only made when a program reads them. */
static size_t insp_tag(JSRuntime *rt, JSObject *p, char *buf, size_t max)
{
    JSProperty *pr;
    JSShapeProperty *prs = find_own_property(&pr, p, JS_ATOM_Symbol_toStringTag);

    if (prs != NULL && (prs->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT && js_autoinit_get_id(pr) == JS_AUTOINIT_ID_PROP) {
        const JSCFunctionListEntry *e = js_autoinit_get_opaque(pr);
        const size_t n = e->def_type == JS_DEF_PROP_STRING ? strlen(e->u.str) : 0;

        if (n != 0 && n < max) {
            memcpy(buf, e->u.str, n + 1);
            return n;
        }
        return 0;
    }
    JSValue v = insp_own(rt, p, JS_ATOM_Symbol_toStringTag);
    return JS_VALUE_GET_TAG(v) == JS_TAG_STRING ? insp_string(JS_VALUE_GET_STRING(v), buf, max) : 0;
}

/* The name in the text of a class. Its constructor has none of its own, and the property `name` can be a static member of the program's. */
static size_t insp_source_class(const JSFunctionBytecode *b, char *buf, size_t max)
{
    const char *s, *end;
    size_t n = 0;

    if (b->source == NULL || b->source_len < 7 || (b->is_lazy && !js_is_late(b)) || memcmp(b->source, "class", 5) != 0)
        return 0;
    s = b->source + 5;
    end = b->source + b->source_len;
    if (*s != ' ' && *s != '\t' && *s != '\n' && *s != '\r')
        return 0;
    while (s < end && (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r'))
        s++;
    while (s + n < end && ((s[n] >= 'a' && s[n] <= 'z') || (s[n] >= 'A' && s[n] <= 'Z') || (s[n] >= '0' && s[n] <= '9') || s[n] == '_' ||
                           s[n] == '$'))
        n++;
    /* behind any other name, one with letters that are not ASCII or with an escape, there would be more of it */
    if (n == 0 || n >= max || s + n == end || (s[n] != ' ' && s[n] != '\t' && s[n] != '\n' && s[n] != '\r' && s[n] != '{' && s[n] != '/') ||
        (n == 7 && memcmp(s, "extends", 7) == 0))
        return 0;
    memcpy(buf, s, n);
    buf[n] = '\0';
    return n;
}

/* The name of a function object, as far as it can be read without running code. */
static size_t insp_fn_name(JSRuntime *rt, JSObject *p, char *buf, size_t max)
{
    JSProperty *pr;
    JSShapeProperty *prs = find_own_property(&pr, p, JS_ATOM_name);
    JSValue v = prs != NULL && (prs->flags & JS_PROP_TMASK) == JS_PROP_NORMAL ? pr->u.value : JS_UNDEFINED;

    buf[0] = '\0';
    /* the one in the source, whatever a static `name` of the class is */
    if (js_class_has_bytecode(p->class_id) && p->u.func.function_bytecode != NULL && p->u.func.function_bytecode->func_name != JS_ATOM_NULL &&
        p->u.func.function_bytecode->func_name != JS_ATOM_empty_string)
        return insp_atom(rt, buf, max, p->u.func.function_bytecode->func_name);
    if (js_class_has_bytecode(p->class_id) && p->u.func.function_bytecode != NULL) {
        const size_t n = insp_source_class(p->u.func.function_bytecode, buf, max);

        if (n != 0)
            return n;
    }
    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING) {
        JSString *s = JS_VALUE_GET_STRING(v);

        return insp_string(s, buf, max);
    }
    return 0;
}

static JSAsyncFunctionState *insp_generator(JSObject *p);
static void insp_code_place(JSRuntime *rt, const JSFunctionBytecode *b, int *line, int *col);

/* What an object is an instance of, as far as it can be told without running code. */
static size_t insp_class_name(JSRuntime *rt, JSObject *p, char *buf, size_t max)
{
    JSObject *o = p->shape->proto;
    int i;
#if QJS_WASM && !QJS_JIT_TPL
    const char *wasm = js_wasm_debug_class(rt, p);

    if (wasm != NULL)
        return (size_t)snprintf(buf, max, "%s", wasm);
#endif

    /* the object of a generator is one of its function */
    if (p->class_id == JS_CLASS_GENERATOR || p->class_id == JS_CLASS_ASYNC_GENERATOR) {
        const JSAsyncFunctionState *s = insp_generator(p);
        const size_t n = s != NULL ? insp_fn_name(rt, JS_VALUE_GET_OBJ(s->frame.cur_func), buf, max) : 0;

        if (n != 0)
            return n;
    }
    /* what `new F` of a function or of a class without a parent made is an F, whatever its prototype calls itself */
    if (o != NULL) {
        JSValue c = insp_own(rt, o, JS_ATOM_constructor);

        if (JS_VALUE_GET_TAG(c) == JS_TAG_OBJECT && js_class_has_bytecode(JS_VALUE_GET_OBJ(c)->class_id) &&
            !JS_VALUE_GET_OBJ(c)->u.func.function_bytecode->is_derived_class_constructor) {
            size_t n = insp_fn_name(rt, JS_VALUE_GET_OBJ(c), buf, max);

            if (n != 0 && !(n == 6 && memcmp(buf, "Object", 6) == 0))
                return n;
        }
    }
    for (i = 0, o = p; o != NULL && i < 1000; i++, o = o->shape->proto) {
        const size_t tag = insp_tag(rt, o, buf, max);
        JSValue c;

        if (tag != 0)
            return tag;
        /* a prototype is no instance of the class that it is for */
        c = o != p ? insp_own(rt, o, JS_ATOM_constructor) : JS_UNDEFINED;
        if (JS_VALUE_GET_TAG(c) == JS_TAG_OBJECT) {
            size_t n = insp_fn_name(rt, JS_VALUE_GET_OBJ(c), buf, max);

            if (n != 0 && !(n == 6 && memcmp(buf, "Object", 6) == 0))
                return n;
        }
    }
    if (p->class_id == JS_CLASS_ARGUMENTS || p->class_id == JS_CLASS_MAPPED_ARGUMENTS)
        return snprintf(buf, max, "Arguments");
    if (p->class_id != JS_CLASS_OBJECT && p->class_id < rt->class_count)
        return insp_atom(rt, buf, max, rt->class_array[p->class_id].class_name);
    snprintf(buf, max, "Object");
    return 6;
}

/* ---- the CPU profiler ---- */

/*
 * A sample is taken where the program polls for interrupts: at calls and at the ends of loops, in the interpreter as in compiled code. While
 * a profile runs the polls come often and look at the clock. Between two polls the time is that of the function that runs, with two
 * exceptions. A native function does not poll, so its end does, with its frame still there. And a program that is not running does not
 * poll at all: in a long gap that no native function explains, the time the thread did not run for is shown as idle.
 */

typedef struct ProfNode {
    struct ProfNode *parent, *child, *next;
    char *name;
    JSAtom file;                    /* counted */
    uint32_t id, script;
    int line, col;                  /* of the function, from 1; 0: it has none */
    uint32_t hits;
    uint32_t nticks;
    struct { int line; uint32_t n; } *ticks;    /* the hits of each line */
    uint64_t self;                  /* allocated bytes, in a profile of allocations */
} ProfNode;

typedef struct ProfSample { uint32_t node; uint64_t at; } ProfSample;

typedef struct CPUProfile {
    struct CPUProfile *next;
    uint32_t id;
    uint64_t start;
    ProfNode *root, *program, *idle, *gc;
    uint32_t nnodes;
    ProfSample *samples;
    size_t nsamples, cap;
    bool failed;
} CPUProfile;

typedef struct ProfFrame { char name[128]; JSAtom file; uint32_t script; int line, col, at; } ProfFrame;

enum { PROF_DEPTH = 256 };

struct JSProfiler {
    CPUProfile *cpu;
    uint32_t next_id;
    uint64_t interval, last_poll, last_sample;  /* ns */
    uint64_t ran, ran_at;           /* the thread's own time, and when it was read */
    ProfFrame *frames;              /* PROF_DEPTH of them, innermost first */
    JSObject *over;                 /* of js_prof_edge, while it takes a sample */
    bool skip;

    /* where memory is allocated */
    bool alloc_on, alloc_busy;
    size_t alloc_every, alloc_since, alloc_real_limit;
    int alloc_depth;
    ProfNode *alloc_root;
    uint32_t alloc_nodes;
    int alloc_flags;                /* JS_ALLOC_PROFILE_x */
    struct ProfAlloc {
        size_t size;
        ProfNode *node;             /* NULL: the place is free */
        uint64_t ordinal;
        void *ptr;                  /* the block while it is in use */
        uint32_t next;              /* of the same bucket, or the next free place, plus one */
    } *allocs;
    uint32_t *alloc_buckets;        /* `allocs_cap` of them, a power of two: the first sample of each plus one */
    size_t nallocs, allocs_cap;
    uint32_t alloc_free, alloc_now; /* the first free place and the sample whose block is being allocated, plus one */
    uint64_t alloc_ordinal;
};

static ProfNode *prof_node(ProfNode *parent, uint32_t *pcount, const char *name, JSRuntime *rt, JSAtom file, uint32_t script, int line, int col)
{
    ProfNode *n, **at = parent != NULL ? &parent->child : NULL;

    for (; at != NULL && *at != NULL; at = &(*at)->next) {
        n = *at;
        if (n->script == script && n->line == line && n->col == col && strcmp(n->name, name) == 0) {
            if (n != parent->child) {       /* the one that was asked for last is found first the next time */
                *at = n->next;
                n->next = parent->child;
                parent->child = n;
            }
            return n;
        }
    }
    n = insp_calloc(1, sizeof(*n));
    if (n == NULL)
        return NULL;
    n->name = insp_malloc(strlen(name) + 1);
    if (n->name == NULL) {
        insp_free(n);
        return NULL;
    }
    strcpy(n->name, name);
    n->parent = parent;
    n->file = file != JS_ATOM_NULL ? JS_DupAtomRT(rt, file) : JS_ATOM_NULL;
    n->id = ++*pcount;
    n->script = script;
    n->line = line;
    n->col = col;
    if (parent != NULL) {
        n->next = parent->child;
        parent->child = n;
    }
    return n;
}

static void prof_free_nodes(JSRuntime *rt, ProfNode *root)
{
    ProfNode *n = root;

    /* the tree is as deep as the program's recursion */
    while (n != NULL) {
        ProfNode *up;

        if (n->child != NULL) {
            ProfNode *c = n->child;

            n->child = c->next;
            n = c;
            continue;
        }
        up = n == root ? NULL : n->parent;
        if (n->file != JS_ATOM_NULL)
            JS_FreeAtomRT(rt, n->file);
        insp_free(n->ticks);
        insp_free(n->name);
        insp_free(n);
        n = up;
    }
}

static uint32_t js_script_id(const JSFunctionBytecode *b) { return b->script_id; }

static void prof_native(JSRuntime *rt, JSObject *p, ProfFrame *f)
{
#if QJS_JIT && QJS_WASM && !QJS_JIT_TPL
    if (js_wasm_is_func(rt, p))
        strcpy(f->name, "js-to-wasm");
    else
#endif
        insp_fn_name(rt, p, f->name, sizeof(f->name));
    f->file = JS_ATOM_NULL;
    f->script = 0;
    f->line = f->col = f->at = 0;
}

/* `p`: its closure, or NULL */
static void prof_function(JSRuntime *rt, JSFunctionBytecode *b, JSObject *p, ProfFrame *f)
{
    /* a method, an accessor or a function in a variable is named by its closure */
    JSAtom name = insp_code_name(rt, b);

    if (name != JS_ATOM_NULL || p == NULL || insp_fn_name(rt, p, f->name, sizeof(f->name)) == 0)
        insp_atom(rt, f->name, sizeof(f->name), name);
    if (strcmp(f->name, "<eval>") == 0)
        strcpy(f->name, "(anonymous)");
    f->file = b->filename;
    f->script = js_script_id(b);
    f->line = b->line_num;
    f->col = b->col_num;
    insp_code_place(rt, b, &f->line, &f->col);
}

/* The stack, innermost first. Without `natives` only what is written in JavaScript. */
static int prof_walk(JSContext *ctx, ProfFrame *out, int max, bool natives)
{
    JSRuntime *rt = ctx->rt;
    JSDebugWalk w;
    JSDebugFrame fr;
    int n = 0;

    js_debug_walk_init(rt, &w);
#if QJS_JIT && QJS_WASM && !QJS_JIT_TPL
    w.prof = natives;
    w.out = js_wasm_prof_outs(rt);
#endif
    while (n < max && js_debug_walk_next(rt, &w, &fr)) {
        JSFunctionBytecode *b = js_debug_frame_fn(&fr);
        ProfFrame *f = &out[n];

        if (b == NULL) {
            if (!natives)
                continue;
#if QJS_JIT && QJS_WASM && !QJS_JIT_TPL
            if (fr.wasm != NULL) {
                f->file = JS_ATOM_NULL;
                f->script = 0;
                f->line = f->col = 0;
                if (js_wasm_prof_info(&fr, f->name, sizeof(f->name), &f->script, &f->col))
                    f->line = 1;
                else
                    strcpy(f->name, "wasm-to-js");
                f->at = f->line;
                n++;
                continue;
            }
#endif
            /* what the engine wrote in JavaScript has no object at hand; it is told by its record's name */
            if (fr.cb != NULL) {
                insp_atom(rt, f->name, sizeof(f->name), fr.cb->func_name);
                f->file = JS_ATOM_NULL;
                f->script = 0;
                f->line = f->col = f->at = 0;
            } else {
                if (fr.at.sf == NULL || JS_VALUE_GET_TAG(fr.at.sf->cur_func) != JS_TAG_OBJECT)
                    continue;
                prof_native(rt, JS_VALUE_GET_OBJ(fr.at.sf->cur_func), f);
            }
        } else {
            int col;

            prof_function(rt, b, fr.at.sf != NULL && JS_VALUE_GET_TAG(fr.at.sf->cur_func) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(fr.at.sf->cur_func) : NULL, f);
            f->at = js_debug_frame_line(ctx, &fr, &col);
        }
        n++;
    }
    return n;
}

static void prof_tick(ProfNode *n, int line)
{
    uint32_t i;
    void *p;

    if (line <= 0)
        return;
    for (i = 0; i < n->nticks; i++) {
        if (n->ticks[i].line == line) {
            n->ticks[i].n++;
            return;
        }
    }
    p = insp_realloc(n->ticks, sizeof(n->ticks[0]) * (n->nticks + 1));
    if (p == NULL)
        return;
    n->ticks = p;
    n->ticks[n->nticks].line = line;
    n->ticks[n->nticks++].n = 1;
}

static ProfNode *prof_path(JSRuntime *rt, ProfNode *n, uint32_t *pcount, const ProfFrame *f, int count)
{
    while (count-- > 0 && n != NULL)
        n = prof_node(n, pcount, f[count].name, rt, f[count].file, f[count].script, f[count].line, f[count].col);
    return n;
}

static void prof_add(CPUProfile *c, ProfNode *n, uint64_t at)
{
    if (n == NULL || c->failed) {
        c->failed = true;
        return;
    }
    if (c->nsamples == c->cap) {
        size_t cap = c->cap ? c->cap * 2 : 1024;
        ProfSample *s = insp_realloc(c->samples, cap * sizeof(*s));

        if (s == NULL) {
            c->failed = true;
            return;
        }
        c->samples = s;
        c->cap = cap;
    }
    n->hits++;
    c->samples[c->nsamples].node = n->id;
    c->samples[c->nsamples++].at = at;
}

/* A sample of the stack, taken at `at`, for one profile or for all that run. */
static void prof_sample(JSContext *ctx, CPUProfile *only, uint64_t at)
{
    struct JSProfiler *pr = ctx->rt->prof;
    ProfFrame *f = pr->frames;
    const int more = pr->over != NULL;
    int n = prof_walk(ctx, f + more, PROF_DEPTH - more, true) + more;
    CPUProfile *c;

    if (more && js_class_has_bytecode(pr->over->class_id)) {
        prof_function(ctx->rt, pr->over->u.func.function_bytecode, pr->over, f);
        f->at = f->line;
    } else if (more) {
        prof_native(ctx->rt, pr->over, f);
    }
    if (pr->skip && n > 1) {
        f++;
        n--;
    }

    for (c = pr->cpu; c != NULL; c = c->next) {
        ProfNode *node;

        if (only != NULL && c != only)
            continue;
        if (n == 0) {
            node = c->program;
        } else {
            node = prof_path(ctx->rt, c->root, &c->nnodes, f, n);
            if (node != NULL)
                prof_tick(node, f->at);
        }
        prof_add(c, node, at);
    }
}

/* At a poll. `native`: a native function is about to return, and its frame is still there. */
static no_inline void js_prof_poll(JSContext *ctx, bool native)
{
    struct JSProfiler *pr = ctx->rt->prof;
    uint64_t now, gap;
    CPUProfile *c;

    if (pr == NULL || pr->cpu == NULL)
        return;
    now = js__hrtime_ns();
    gap = now - pr->last_poll;
    if (native) {
        /* it ran since the last poll at the latest: the sample is that of its start, and what follows is the caller's */
        if (gap >= pr->interval) {
            prof_sample(ctx, NULL, pr->last_poll + 1);
            pr->last_sample = pr->last_poll + 1;
        }
        pr->last_poll = now;
        return;
    }
    if (gap >= 2 * pr->interval && gap >= 1000000) {
        const uint64_t ran = js__thread_time_ns() - pr->ran, passed = now - pr->ran_at;

        if (ran < passed && passed - ran >= gap / 2) {
            for (c = pr->cpu; c != NULL; c = c->next)
                prof_add(c, c->idle, pr->last_poll + 1);
        } else {
            prof_sample(ctx, NULL, pr->last_poll + 1);
        }
        pr->last_sample = 0;
    }
    pr->last_poll = now;
    if (now - pr->last_sample >= pr->interval) {
        prof_sample(ctx, NULL, now);
        pr->last_sample = pr->ran_at = now;
        pr->ran = js__thread_time_ns();
    }
}

/* The program goes from JavaScript to WebAssembly or back. Neither would be seen when it is only short each time, as the polls are where the other
   one runs for longer; a sample that is due is of what ran until now. `over`: the function that has just returned, whose frame is gone. `skip`: the
   innermost frame has just been made. */
static no_inline void js_prof_edge(JSContext *ctx, JSObject *over, bool skip)
{
    struct JSProfiler *pr = ctx->rt->prof;
    const uint64_t now = js__hrtime_ns();

    if (pr == NULL || pr->cpu == NULL)
        return;
    pr->last_poll = now;
    if (now - pr->last_sample < pr->interval)
        return;
    pr->over = over;
    pr->skip = skip;
    prof_sample(ctx, NULL, now);
    pr->over = NULL;
    pr->skip = false;
    pr->last_sample = pr->ran_at = now;
    pr->ran = js__thread_time_ns();
}

/* A collection ran from `from` until now. */
static no_inline void js_prof_gc(JSRuntime *rt, uint64_t from)
{
    struct JSProfiler *pr = rt->prof;
    uint64_t now = js__hrtime_ns();
    CPUProfile *c;

    if (pr->cpu == NULL)
        return;
    if (now - from >= pr->interval / 2) {
        for (c = pr->cpu; c != NULL; c = c->next)
            prof_add(c, c->gc, from);
        pr->last_sample = 0;    /* and the next poll takes one of what goes on */
    }
    pr->last_poll = now;
}

static struct JSProfiler *js_profiler(JSRuntime *rt)
{
    struct JSProfiler *pr = rt->prof;

    if (pr == NULL) {
        pr = insp_calloc(1, sizeof(*pr));
        if (pr == NULL)
            return NULL;
        pr->frames = insp_malloc(sizeof(ProfFrame) * PROF_DEPTH);
        if (pr->frames == NULL) {
            insp_free(pr);
            return NULL;
        }
        rt->prof = pr;
    }
    return pr;
}

/* The program looks for what is asked of it at its next call or turn of a loop. On its thread only. */
static void js_debug_poll_soon(JSRuntime *rt)
{
    struct list_head *el;

    rt->debug_hurry = js_atomic_load_relaxed(&rt->debug_interrupt);
    list_for_each(el, &rt->context_list) {
        JSContext *ctx = list_entry(el, JSContext, link);

        ctx->interrupt_counter = 1;
#if QJS_JIT
        ctx->jit_tick = 1;
#endif
    }
#if QJS_WASM && !QJS_JIT_TPL
    js_wasm_poll_soon(rt);
#endif
}

static void prof_set_poll(JSRuntime *rt)
{
    rt->prof_cpu = rt->prof->cpu != NULL;
    js_debug_poll_soon(rt);
}

static void prof_free_cpu(JSRuntime *rt, CPUProfile *c)
{
    prof_free_nodes(rt, c->root);
    insp_free(c->samples);
    insp_free(c);
}

uint32_t JS_StartCPUProfile(JSContext *ctx, uint32_t interval_us)
{
    JSRuntime *rt = ctx->rt;
    struct JSProfiler *pr = js_profiler(rt);
    CPUProfile *c;
    uint64_t ns = (interval_us ? interval_us : 1000) * (uint64_t)1000;

    if (pr == NULL || (c = insp_calloc(1, sizeof(*c))) == NULL)
        return 0;
    c->root = prof_node(NULL, &c->nnodes, "(root)", rt, JS_ATOM_NULL, 0, 0, 0);
    if (c->root != NULL) {
        c->program = prof_node(c->root, &c->nnodes, "(program)", rt, JS_ATOM_NULL, 0, 0, 0);
        c->idle = prof_node(c->root, &c->nnodes, "(idle)", rt, JS_ATOM_NULL, 0, 0, 0);
        c->gc = prof_node(c->root, &c->nnodes, "(garbage collector)", rt, JS_ATOM_NULL, 0, 0, 0);
    }
    if (c->root == NULL || c->program == NULL || c->idle == NULL || c->gc == NULL) {
        prof_free_cpu(rt, c);
        return 0;
    }
    if (pr->cpu == NULL || ns < pr->interval)
        pr->interval = ns;
    if (++pr->next_id == 0)
        pr->next_id = 1;
    c->id = pr->next_id;
    c->next = pr->cpu;
    pr->cpu = c;
    c->start = pr->last_poll = js__hrtime_ns();
    prof_sample(ctx, c, c->start);
    pr->last_sample = pr->last_poll = pr->ran_at = js__hrtime_ns();
    pr->ran = js__thread_time_ns();
    prof_set_poll(rt);
    return c->id;
}

static void prof_write_frame(JSRuntime *rt, InspOut *o, const ProfNode *n)
{
    char tmp[1024];

    insp_puts(o, "\"callFrame\":{\"functionName\":");
    if (strcmp(n->name, "(anonymous)") == 0 && n->script != 0)
        insp_puts(o, "\"\"");
    else
        insp_quote(o, n->name, strlen(n->name));
    insp_puts(o, ",\"scriptId\":\"");
    insp_num(o, n->script);
    insp_puts(o, "\",\"url\":");
    insp_quote(o, tmp, insp_atom(rt, tmp, sizeof(tmp), n->file));
    insp_puts(o, ",\"lineNumber\":");
    insp_int(o, n->line - 1);
    insp_puts(o, ",\"columnNumber\":");
    insp_int(o, n->col - 1);
    insp_puts(o, "}");
}

/* The next node in an order that has parents before children. */
static ProfNode *prof_after(ProfNode *n)
{
    if (n->child != NULL)
        return n->child;
    while (n != NULL && n->next == NULL)
        n = n->parent;
    return n != NULL ? n->next : NULL;
}

static void prof_write_cpu(JSRuntime *rt, InspOut *o, CPUProfile *c, uint64_t end)
{
    ProfNode *n, *k;
    uint64_t at = c->start;
    size_t i;

    insp_puts(o, "{\"nodes\":[");
    for (n = c->root; n != NULL; n = prof_after(n)) {
        insp_puts(o, n == c->root ? "{\"id\":" : ",{\"id\":");
        insp_num(o, n->id);
        insp_puts(o, ",");
        prof_write_frame(rt, o, n);
        insp_puts(o, ",\"hitCount\":");
        insp_num(o, n->hits);
        if (n->child != NULL) {
            insp_puts(o, ",\"children\":[");
            for (k = n->child; k != NULL; k = k->next) {
                insp_num(o, k->id);
                insp_puts(o, k->next ? "," : "]");
            }
        }
        if (n->nticks != 0) {
            insp_puts(o, ",\"positionTicks\":[");
            for (i = 0; i < n->nticks; i++) {
                insp_puts(o, i ? ",{\"line\":" : "{\"line\":");
                insp_num(o, (uint64_t)n->ticks[i].line);
                insp_puts(o, ",\"ticks\":");
                insp_num(o, n->ticks[i].n);
                insp_puts(o, "}");
            }
            insp_puts(o, "]");
        }
        insp_puts(o, "}");
    }
    insp_puts(o, "],\"startTime\":");
    insp_num(o, c->start / 1000);
    insp_puts(o, ",\"endTime\":");
    insp_num(o, end / 1000);
    insp_puts(o, ",\"samples\":[");
    for (i = 0; i < c->nsamples; i++) {
        if (i)
            insp_puts(o, ",");
        insp_num(o, c->samples[i].node);
    }
    insp_puts(o, "],\"timeDeltas\":[");
    for (i = 0; i < c->nsamples; i++) {
        /* rounded so that the errors do not add up */
        int64_t d = (int64_t)(c->samples[i].at / 1000) - (int64_t)(at / 1000);

        if (i)
            insp_puts(o, ",");
        insp_int(o, d);
        at = c->samples[i].at;
    }
    insp_puts(o, "]}");
}

JSContext *JS_GetFirstContext(JSRuntime *rt) { return list_empty(&rt->context_list) ? NULL : list_entry(rt->context_list.next, JSContext, link); }

char *JS_StopCPUProfile(JSContext *ctx, uint32_t id, size_t *plen)
{
    JSRuntime *rt = ctx->rt;
    struct JSProfiler *pr = rt->prof;
    CPUProfile *c, **at;
    InspOut o = { 0 };

    if (plen)
        *plen = 0;
    if (pr == NULL)
        return NULL;
    for (at = &pr->cpu; *at != NULL && (*at)->id != id; at = &(*at)->next)
        ;
    c = *at;
    if (c == NULL)
        return NULL;
    prof_sample(ctx, c, js__hrtime_ns());
    *at = c->next;
    prof_set_poll(rt);
    if (!c->failed) {
        prof_write_cpu(rt, &o, c, js__hrtime_ns());
        insp_put(&o, "", 1);
    }
    prof_free_cpu(rt, c);
    if (o.failed || o.len == 0) {
        insp_free(o.buf);
        return NULL;
    }
    if (plen)
        *plen = o.len - 1;
    return o.buf;
}

void JS_FreeInspectText(char *text) { insp_free(text); }

/* ---- where memory is allocated ---- */

/*
 * The allocator compares what is in use with a limit. While allocations are sampled that limit is passed by every one of them, and the slow way
 * that they take then counts bytes. A sample stands for the bytes since the last one. Its block is one outside of the arenas, whatever its size:
 * freeing those is the rare way, so that only there it has to be asked whether the block is a sample.
 */

static uint32_t *prof_bucket(struct JSProfiler *pr, const void *ptr)
{
    return &pr->alloc_buckets[((uintptr_t)ptr >> 4) * 0x9E3779B1u >> 7 & (pr->allocs_cap - 1)];
}

static bool prof_more_allocs(struct JSProfiler *pr)
{
    size_t i, cap = pr->allocs_cap ? pr->allocs_cap * 2 : 256;
    uint32_t *buckets = insp_calloc(cap, sizeof(*buckets));
    void *a = buckets ? insp_realloc(pr->allocs, cap * sizeof(pr->allocs[0])) : NULL;

    if (a == NULL) {
        insp_free(buckets);
        return false;
    }
    insp_free(pr->alloc_buckets);
    pr->alloc_buckets = buckets;
    pr->allocs = a;
    pr->allocs_cap = cap;
    for (i = 0; i < pr->nallocs; i++)
        if (pr->allocs[i].node != NULL && pr->allocs[i].ptr != NULL) {
            uint32_t *slot = prof_bucket(pr, pr->allocs[i].ptr);

            pr->allocs[i].next = *slot;
            *slot = (uint32_t)i + 1;
        }
    return true;
}

static void prof_forget_alloc(struct JSProfiler *pr, uint32_t i)
{
    struct ProfAlloc *a = &pr->allocs[i];

    a->node->self -= a->size;
    a->node = NULL;
    a->ptr = NULL;
    a->next = pr->alloc_free;
    pr->alloc_free = i + 1;
}

/* The sample of a block, which is no longer found under it: its number plus one, or 0 */
static uint32_t prof_take_alloc(struct JSProfiler *pr, const void *ptr)
{
    uint32_t *slot, i;

    if (pr->allocs_cap == 0)
        return 0;
    for (slot = prof_bucket(pr, ptr); (i = *slot) != 0; slot = &pr->allocs[i - 1].next)
        if (pr->allocs[i - 1].ptr == ptr) {
            *slot = pr->allocs[i - 1].next;
            pr->allocs[i - 1].ptr = NULL;
            return i;
        }
    return 0;
}

static void prof_put_alloc(struct JSProfiler *pr, uint32_t i, void *ptr)
{
    uint32_t *slot = prof_bucket(pr, ptr);

    pr->allocs[i].ptr = ptr;
    pr->allocs[i].next = *slot;
    *slot = i + 1;
}

/* A block outside of the arenas is freed. */
static no_inline void js_prof_freed(JSRuntime *rt, void *ptr)
{
    struct JSProfiler *pr = rt->prof;
    const uint32_t i = prof_take_alloc(pr, ptr);

    if (i != 0 && !(pr->alloc_flags & (rt->gc_phase == JS_GC_PHASE_REMOVE_CYCLES ? JS_ALLOC_PROFILE_COLLECTED : JS_ALLOC_PROFILE_FREED)))
        prof_forget_alloc(pr, i - 1);
}

/* The block of the sample that js_prof_alloc() has just taken */
static no_inline void *js_prof_malloc(JSRuntime *rt, size_t size, bool zero)
{
    struct JSProfiler *pr = rt->prof;
    const uint32_t i = pr->alloc_now;
    void *ptr = zero ? arena_calloc_large(rt, size) : arena_malloc_large(rt, size);

    pr->alloc_now = 0;
    rt->prof_block = false;
    if (ptr == NULL) {
        prof_forget_alloc(pr, i - 1);
        return NULL;
    }
    prof_put_alloc(pr, i - 1, ptr);
    rt->malloc_state.malloc_count++;
    rt->malloc_state.malloc_size += js_arena_usable_size(rt, ptr) + MALLOC_OVERHEAD;
    js_drc_malloc_pressure(rt);
    return ptr;
}

static no_inline void *js_prof_realloc(JSRuntime *rt, void *ptr, size_t size)
{
    struct JSProfiler *pr = rt->prof;
    const size_t old = js_arena_usable_size(rt, ptr);
    JSMallocBlockHeader *b, *nb;
    uint32_t i;
    void *to;

    if (rt->prof_block) {
        to = js_prof_malloc(rt, size, false);
        if (to == NULL)
            return NULL;
        b = container_of(ptr, JSMallocBlockHeader, user_data);
        nb = container_of(to, JSMallocBlockHeader, user_data);
        nb->gc_obj_type = b->gc_obj_type;
        nb->mark = b->mark;
        nb->gc_notrace = b->gc_notrace;
        nb->in_zct = b->in_zct;
        nb->ref_count = b->ref_count;
        memcpy(to, ptr, size < old ? size : old);
        js_free_rt(rt, ptr);
        return to;
    }
    /* the block may move, and with it its sample */
    i = js_blk_in_arena(ptr) ? 0 : prof_take_alloc(pr, ptr);
    to = js_arena_realloc(rt, ptr, size);
    if (i != 0)
        prof_put_alloc(pr, i - 1, to != NULL ? to : ptr);
    if (to != NULL) {
        rt->malloc_state.malloc_size += js_arena_usable_size(rt, to) - old;
        js_drc_malloc_pressure(rt);
    }
    return to;
}

/* An allocation of `size` bytes. False: it is over the real limit. */
static no_inline bool js_prof_alloc(JSRuntime *rt, size_t size)
{
    struct JSProfiler *pr = rt->prof;
    size_t real = pr->alloc_real_limit;
    ProfNode *node;
    int n;

    if (real != 0 && rt->malloc_state.malloc_size + size > real - 1)
        return false;
    pr->alloc_since += size;
    if (pr->alloc_since < pr->alloc_every || pr->alloc_busy || list_empty(&rt->context_list))
        return true;
    pr->alloc_busy = true;
    n = prof_walk(list_entry(rt->context_list.next, JSContext, link), pr->frames, min_int(pr->alloc_depth, PROF_DEPTH), false);
    node = prof_path(rt, pr->alloc_root, &pr->alloc_nodes, pr->frames, n);
    if (node != NULL) {
        struct ProfAlloc *a = NULL;

        if (pr->alloc_free != 0) {
            a = &pr->allocs[pr->alloc_free - 1];
            pr->alloc_free = a->next;
        } else if (pr->nallocs < pr->allocs_cap || prof_more_allocs(pr)) {
            a = &pr->allocs[pr->nallocs++];
        }
        if (a != NULL) {
            a->size = pr->alloc_since;
            a->node = node;
            a->ordinal = ++pr->alloc_ordinal;
            a->ptr = NULL;
            node->self += a->size;
            pr->alloc_now = (uint32_t)(a - pr->allocs) + 1;
            rt->prof_block = true;
        }
    }
    pr->alloc_since = 0;
    pr->alloc_busy = false;
    return true;
}

/* `size` more bytes are over the limit that the allocator knows. True: they are not any more. */
static no_inline bool js_debug_memory(JSRuntime *rt, size_t size)
{
    size_t *limit = rt->prof_alloc ? &rt->prof->alloc_real_limit : &rt->malloc_state.malloc_limit;

    if (*limit == 0 || rt->debug_memory_limit != 0 || rt->malloc_state.malloc_size + size <= *limit - 1 || *limit > SIZE_MAX / 2 ||
        !rt->debug_memory(rt, rt->debug_memory_opaque))
        return false;
    rt->debug_memory_limit = *limit;
    *limit *= 2;
    /* some programs would use that up, too, before they look the next time */
    js_debug_poll_soon(rt);
    return !rt->prof_alloc && rt->malloc_state.malloc_size + size <= *limit - 1;
}

void JS_SetDebugMemoryHandler(JSRuntime *rt, JSDebugMemoryFunc *cb, void *opaque)
{
    rt->debug_memory = cb;
    rt->debug_memory_opaque = opaque;
}

void JS_RestoreMemoryLimit(JSRuntime *rt)
{
    const size_t limit = rt->debug_memory_limit;

    /* a program that goes on with what it has would reach the limit again at once */
    rt->debug_memory_over = limit != 0 && rt->debug_memory != NULL && rt->malloc_state.malloc_size > limit - limit / 8;
    if (limit == 0 || rt->debug_memory_over)
        return;
    *(rt->prof_alloc ? &rt->prof->alloc_real_limit : &rt->malloc_state.malloc_limit) = limit;
    rt->debug_memory_limit = 0;
}

/* The limit an embedder sets while allocations are sampled. */
static void js_prof_limit(JSRuntime *rt, size_t limit)
{
    rt->prof->alloc_real_limit = limit;
    rt->malloc_state.malloc_limit = 1;
}
/* The limit that the host has set, also while the allocation profile has its own in that place. */
static size_t js_memory_limit(JSRuntime *rt) { return unlikely(rt->prof_alloc) ? rt->prof->alloc_real_limit : rt->malloc_state.malloc_limit; }

bool JS_StartAllocationProfile(JSContext *ctx, size_t interval, int depth, int flags)
{
    JSRuntime *rt = ctx->rt;
    struct JSProfiler *pr = js_profiler(rt);

    if (pr == NULL || pr->alloc_on)
        return false;
    pr->alloc_nodes = 0;
    pr->alloc_root = prof_node(NULL, &pr->alloc_nodes, "(root)", rt, JS_ATOM_NULL, 0, 0, 0);
    if (pr->alloc_root == NULL)
        return false;
    pr->alloc_every = interval ? interval : 32768;
    pr->alloc_depth = depth > 0 ? depth : 128;
    pr->alloc_flags = flags;
    pr->alloc_real_limit = rt->malloc_state.malloc_limit;
    pr->alloc_on = true;
    rt->prof_alloc = true;
    pr->alloc_since = 0;
    rt->malloc_state.malloc_limit = 1;
    return true;
}

static void alloc_write_node(JSRuntime *rt, InspOut *o, const ProfNode *root)
{
    const ProfNode *n = root;

    for (;;) {
        insp_puts(o, "{");
        prof_write_frame(rt, o, n);
        insp_puts(o, ",\"selfSize\":");
        insp_num(o, n->self);
        insp_puts(o, ",\"id\":");
        insp_num(o, n->id);
        insp_puts(o, ",\"children\":[");
        if (n->child != NULL) {
            n = n->child;
            continue;
        }
        for (;;) {
            insp_puts(o, "]}");
            if (n == root)
                return;
            if (n->next != NULL)
                break;
            n = n->parent;
        }
        insp_puts(o, ",");
        n = n->next;
    }
}

char *JS_GetAllocationProfile(JSContext *ctx, size_t *plen)
{
    struct JSProfiler *pr = ctx->rt->prof;
    InspOut o = { 0 };
    size_t i;
    bool any = false;

    if (plen)
        *plen = 0;
    if (pr == NULL || !pr->alloc_on)
        return NULL;
#if QJS_DRC
    /* what nothing refers to any more and only waits to be freed is not in use */
    js_gc_settle(ctx->rt);
#endif
    insp_puts(&o, "{\"head\":");
    alloc_write_node(ctx->rt, &o, pr->alloc_root);
    insp_puts(&o, ",\"samples\":[");
    for (i = 0; i < pr->nallocs; i++) {
        if (pr->allocs[i].node == NULL)
            continue;
        insp_puts(&o, any ? ",{\"size\":" : "{\"size\":");
        any = true;
        insp_num(&o, pr->allocs[i].size);
        insp_puts(&o, ",\"nodeId\":");
        insp_num(&o, pr->allocs[i].node->id);
        insp_puts(&o, ",\"ordinal\":");
        insp_num(&o, pr->allocs[i].ordinal);
        insp_puts(&o, "}");
    }
    insp_puts(&o, "]}");
    insp_put(&o, "", 1);
    if (o.failed) {
        insp_free(o.buf);
        return NULL;
    }
    if (plen)
        *plen = o.len - 1;
    return o.buf;
}

static void alloc_stop(JSRuntime *rt)
{
    struct JSProfiler *pr = rt->prof;

    if (!pr->alloc_on)
        return;
    pr->alloc_on = rt->prof_alloc = false;
    rt->malloc_state.malloc_limit = pr->alloc_real_limit;
    prof_free_nodes(rt, pr->alloc_root);
    pr->alloc_root = NULL;
    insp_free(pr->allocs);
    pr->allocs = NULL;
    insp_free(pr->alloc_buckets);
    pr->alloc_buckets = NULL;
    pr->nallocs = pr->allocs_cap = 0;
    pr->alloc_free = pr->alloc_now = 0;
    rt->prof_block = false;
}

void JS_StopAllocationProfile(JSContext *ctx)
{
    if (ctx->rt->prof != NULL)
        alloc_stop(ctx->rt);
}

/* Before the atoms go. */
static void js_prof_free(JSRuntime *rt)
{
    struct JSProfiler *pr = rt->prof;

    if (pr == NULL)
        return;
    while (pr->cpu != NULL) {
        CPUProfile *c = pr->cpu;

        pr->cpu = c->next;
        prof_free_cpu(rt, c);
    }
    alloc_stop(rt);
    rt->prof_cpu = false;
    rt->prof = NULL;
    insp_free(pr->frames);
    insp_free(pr);
}

/* ---- the heap snapshot ---- */

/*
 * The format is that of V8, which DevTools and other tools read. The number of an object comes from its address, which it keeps for its life:
 * two snapshots show the same object under the same number. (One made in the place of another that died has the other's.)
 *
 * What an object holds is told twice: first with names, by code that knows the layout, then by the collector's own visitor. What only the
 * second finds gets an edge without a name, so nothing that the engine keeps alive is left out.
 */

enum { HN_HIDDEN, HN_ARRAY, HN_STRING, HN_OBJECT, HN_CODE, HN_CLOSURE, HN_REGEXP, HN_NUMBER, HN_NATIVE, HN_SYNTHETIC, HN_CONS, HN_SLICED, HN_SYMBOL,
       HN_BIGINT, HN_SHAPE };
enum { HE_CONTEXT, HE_ELEMENT, HE_PROPERTY, HE_INTERNAL, HE_HIDDEN, HE_SHORTCUT, HE_WEAK };
enum { HT_NONE, HT_GC, HT_STRING, HT_ROPE, HT_BIGINT, HT_NUMBER, HT_WEAK_CELL };  /* what the pointer of a node is */

typedef struct HSNode { uint8_t type, what, detached; uint32_t name, edges; uint64_t id, size; void *ptr; } HSNode;
typedef struct HSEdge { uint32_t from, to, name; uint8_t type; } HSEdge;    /* `name` is an index of a string, or a number */

typedef struct HeapSnap {
    JSRuntime *rt;
    const JSHeapSnapshotOptions *opt;
    HSNode *nodes;
    HSEdge *edges;
    uint32_t nnodes, nodes_cap, nedges, edges_cap;
    uint32_t *by_ptr, by_ptr_mask;
    char **strings;
    uint32_t *str_len, nstrings, strings_cap, *by_str, by_str_mask;
    uint32_t cur;                   /* the node that is looked at */
    uint32_t *seen, seen_cap;       /* seen[n] == cur + 1: it has an edge to n already */
    uint32_t hidden;                /* number of its next nameless edge */
    const char *root_what;
    uint64_t next_extra;            /* the ids of what is no object: even */
    uint64_t counted;
    struct { uint32_t node, script; int line, col; } *loc;
    uint32_t nloc, loc_cap;
    bool failed;
} HeapSnap;

static bool hs_grow(HeapSnap *h, void *plist, uint32_t *pcap, uint32_t n, size_t size)
{
    void **list = plist, *p;
    uint32_t cap = *pcap;

    if (n < cap)
        return true;
    while (cap <= n)
        cap = cap ? cap * 2 : 1024;
    p = insp_realloc(*list, cap * size);
    if (p == NULL) {
        h->failed = true;
        return false;
    }
    *list = p;
    *pcap = cap;
    return true;
}

static uint32_t hs_hash(uint64_t x) { return (uint32_t)((x * 0x9E3779B97F4A7C15u) >> 32); }

static uint32_t hs_str(HeapSnap *h, const char *s, size_t len)
{
    uint32_t x = 2166136261u, i, k;
    char *copy;

    if (h->failed)
        return 0;
    for (i = 0; i < len; i++)
        x = (x ^ (uint8_t)s[i]) * 16777619u;
    if (h->by_str == NULL || h->nstrings * 2 >= h->by_str_mask) {
        uint32_t mask = h->by_str == NULL ? 4095 : h->by_str_mask * 2 + 1;
        uint32_t *t = insp_calloc((size_t)mask + 1, sizeof(*t));

        if (t == NULL) {
            h->failed = true;
            return 0;
        }
        for (i = 0; i < h->nstrings; i++) {
            uint32_t y = 2166136261u, j;

            for (j = 0; j < h->str_len[i]; j++)
                y = (y ^ (uint8_t)h->strings[i][j]) * 16777619u;
            for (k = y & mask; t[k]; k = (k + 1) & mask)
                ;
            t[k] = i + 1;
        }
        insp_free(h->by_str);
        h->by_str = t;
        h->by_str_mask = mask;
    }
    for (k = x & h->by_str_mask; h->by_str[k]; k = (k + 1) & h->by_str_mask) {
        i = h->by_str[k] - 1;
        if (h->str_len[i] == len && memcmp(h->strings[i], s, len) == 0)
            return i;
    }
    i = h->nstrings;
    if (i >= h->strings_cap) {
        uint32_t cap = h->strings_cap;

        if (!hs_grow(h, &h->str_len, &cap, i, sizeof(uint32_t)) || !hs_grow(h, &h->strings, &h->strings_cap, i, sizeof(char *)))
            return 0;
    }
    copy = insp_malloc(len + 1);
    if (copy == NULL) {
        h->failed = true;
        return 0;
    }
    memcpy(copy, s, len);
    h->strings[i] = copy;
    h->str_len[i] = (uint32_t)len;
    h->nstrings++;
    h->by_str[k] = i + 1;
    return i;
}

static uint32_t hs_cstr(HeapSnap *h, const char *s) { return hs_str(h, s, strlen(s)); }

static uint32_t hs_atom(HeapSnap *h, JSAtom atom)
{
    char tmp[1024];

    return hs_str(h, tmp, insp_atom(h->rt, tmp, sizeof(tmp), atom));
}

static uint32_t hs_new_node(HeapSnap *h, int type, uint32_t name, uint64_t id, uint64_t size, int what, void *ptr)
{
    HSNode *n;

    if (!hs_grow(h, &h->nodes, &h->nodes_cap, h->nnodes, sizeof(HSNode)))
        return 0;
    n = &h->nodes[h->nnodes];
    n->type = (uint8_t)type;
    n->what = (uint8_t)what;
    n->detached = 0;
    n->name = name;
    n->edges = 0;
    n->id = id ? id : (h->next_extra += 2);
    n->size = size;
    n->ptr = ptr;
    h->counted += size;
    return h->nnodes++;
}

static uint32_t *hs_slot(HeapSnap *h, const void *ptr)
{
    uint32_t k, i;

    if (h->by_ptr == NULL || h->nnodes * 2 >= h->by_ptr_mask) {
        uint32_t mask = h->by_ptr == NULL ? 65535 : h->by_ptr_mask * 2 + 1;
        uint32_t *t = insp_calloc((size_t)mask + 1, sizeof(*t));

        if (t == NULL) {
            h->failed = true;
            return NULL;
        }
        for (i = 0; i < h->nnodes; i++) {
            if (h->nodes[i].ptr == NULL)
                continue;
            for (k = hs_hash((uintptr_t)h->nodes[i].ptr) & mask; t[k]; k = (k + 1) & mask)
                ;
            t[k] = i + 1;
        }
        insp_free(h->by_ptr);
        h->by_ptr = t;
        h->by_ptr_mask = mask;
    }
    for (k = hs_hash((uintptr_t)ptr) & h->by_ptr_mask; h->by_ptr[k]; k = (k + 1) & h->by_ptr_mask)
        if (h->nodes[h->by_ptr[k] - 1].ptr == ptr)
            break;
    return &h->by_ptr[k];
}

static uint64_t hs_id(const void *p) { return ((uint64_t)(uintptr_t)p >> 3) | 1; }

static uint64_t hs_block(JSRuntime *rt, void *p) { return p != NULL ? js_malloc_usable_size_rt(rt, p) : 0; }

static uint64_t hs_object_size(JSRuntime *rt, JSObject *p)
{
    uint64_t n = sizeof(JSObject);

    if (p->prop_inline_cap != 0)
        n += p->prop_inline_cap * sizeof(JSProperty);
    else if (p->prop != NULL)
        n += p->shape->prop_size * sizeof(JSProperty);
    switch (p->class_id) {
    case JS_CLASS_ARRAY:
    case JS_CLASS_ARGUMENTS:
        if (p->fast_array && !p->values_inline)
            n += p->u.array.count * (JS_ARR_GENERIC(p) ? sizeof(JSValue) : 8);
        break;
    case JS_CLASS_ARRAY_BUFFER:
        if (p->u.array_buffer != NULL)
            n += sizeof(JSArrayBuffer) + (p->u.array_buffer->data ? (uint64_t)p->u.array_buffer->byte_length : 0);
        break;
    case JS_CLASS_BYTECODE_FUNCTION:
        if (p->u.func.function_bytecode != NULL)
            n += p->u.func.function_bytecode->closure_var_count * sizeof(void *);
        break;
    case JS_CLASS_MAP:
    case JS_CLASS_SET:
    case JS_CLASS_WEAKMAP:
    case JS_CLASS_WEAKSET:
        if (p->u.map_state != NULL)
            n += sizeof(JSMapState) + p->u.map_state->record_count * sizeof(JSMapRecord) + hs_block(rt, p->u.map_state->table_mem);
        break;
    default:
        break;
    }
    return n;
}

static uint32_t hs_string_node(HeapSnap *h, JSString *s, uint32_t *slot)
{
    char tmp[1024 + 8];
    size_t len = insp_string(s, tmp, 1024);
    uint32_t n;

    n = hs_new_node(h, HN_STRING, hs_str(h, tmp, len), hs_id(s), sizeof(JSString) + ((uint64_t)s->len << s->is_wide_char) + 1, HT_STRING, s);
    if (!h->failed)
        *slot = h->nnodes;
    return n;
}

static uint32_t hs_gc_node(HeapSnap *h, JSGCObjectHeader *gp, uint32_t *slot)
{
    JSRuntime *rt = h->rt;
    char tmp[1024];
    int type = HN_HIDDEN;
    uint64_t size = 0;
    uint32_t name = 0, n;

    switch (JS_GC_TYPE(gp)) {
    case JS_GC_OBJ_TYPE_JS_OBJECT: {
        JSObject *p = (JSObject *)gp;
        size_t len;

        type = HN_OBJECT;
        size = hs_object_size(rt, p);
        if (js_class_has_bytecode(p->class_id) || p->class_id == JS_CLASS_C_FUNCTION || p->class_id == JS_CLASS_BOUND_FUNCTION ||
            p->class_id == JS_CLASS_C_FUNCTION_DATA || p->class_id == JS_CLASS_C_CLOSURE) {
            type = HN_CLOSURE;
            len = insp_fn_name(rt, p, tmp, sizeof(tmp));
        } else if (p->class_id == JS_CLASS_REGEXP) {
            type = HN_REGEXP;
            len = insp_string(p->u.regexp.pattern, tmp, sizeof(tmp));
        } else {
            len = insp_class_name(rt, p, tmp, sizeof(tmp));
#if QJS_EMBED
            if (p->class_id == JS_CLASS_SCRIPT)
                len = snprintf(tmp, sizeof(tmp), "system / Script");
#endif
            /* a frontend puts all functions into a group of this name, which an object that only inherits from them would take the place of */
            if (len == 8 && memcmp(tmp, "Function", 8) == 0)
                len = snprintf(tmp, sizeof(tmp), "Object");
        }
        name = hs_str(h, tmp, len);
        break;
    }
    case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE: {
        JSFunctionBytecode *b = (JSFunctionBytecode *)gp;
        JSMemoryUsage_helper mem = { 0 };

        type = HN_CODE;
        compute_bytecode_size(b, &mem);
        size = (uint64_t)(mem.js_func_size + mem.js_func_pc2line_size) + (uint64_t)mem.js_func_code_size;
        name = hs_atom(h, b->func_name);
        break;
    }
    case JS_GC_OBJ_TYPE_SHAPE: {
        JSShape *sh = (JSShape *)gp;

        type = HN_SHAPE;
        size = get_shape_size(sh->prop_hash_mask + 1, sh->prop_size);
        name = hs_cstr(h, "system / Map");
        break;
    }
    case JS_GC_OBJ_TYPE_VAR_REF:
        type = HN_OBJECT;
        size = sizeof(JSVarRef);
        name = hs_cstr(h, "system / Context");
        break;
    case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
        type = HN_OBJECT;
        size = hs_block(rt, gp);
        name = hs_cstr(h, "system / AsyncFunction");
        break;
    case JS_GC_OBJ_TYPE_JS_CONTEXT:
        size = sizeof(JSContext) + rt->class_count * sizeof(JSValue);
        name = hs_cstr(h, "system / NativeContext");
        break;
    default:
        type = HN_NATIVE;
        size = hs_block(rt, gp);
        name = hs_cstr(h, "system / WebAssembly");
        break;
    }
    n = hs_new_node(h, type, name, hs_id(gp), size, HT_GC, gp);
    if (!h->failed)
        *slot = h->nnodes;
    return n;
}

static uint32_t hs_gc(HeapSnap *h, JSGCObjectHeader *gp)
{
    uint32_t *slot = h->failed ? NULL : hs_slot(h, gp);

    if (slot == NULL)
        return 0;
    return *slot ? *slot - 1 : hs_gc_node(h, gp, slot);
}

static void hs_edge(HeapSnap *h, int type, uint32_t name, uint32_t to)
{
    HSEdge *e;

    if (h->failed || !hs_grow(h, &h->edges, &h->edges_cap, h->nedges, sizeof(HSEdge)))
        return;
    if (to >= h->seen_cap) {
        uint32_t was = h->seen_cap;

        if (!hs_grow(h, &h->seen, &h->seen_cap, to, sizeof(uint32_t)))
            return;
        memset(h->seen + was, 0, (h->seen_cap - was) * sizeof(uint32_t));
    }
    if (type != HE_WEAK)
        h->seen[to] = h->cur + 1;
    e = &h->edges[h->nedges++];
    e->from = h->cur;
    e->to = to;
    e->name = name;
    e->type = (uint8_t)type;
    h->nodes[h->cur].edges++;
}

/* An edge to a value; none if it is one that is stored in place. */
static void hs_value(HeapSnap *h, int type, uint32_t name, JSValue v)
{
    uint32_t to, *slot;
    void *p;

    if (h->failed)
        return;
    switch (JS_VALUE_GET_NORM_TAG(v)) {
    case JS_TAG_OBJECT:
    case JS_TAG_FUNCTION_BYTECODE:
        to = hs_gc(h, JS_VALUE_GET_PTR(v));
        break;
    case JS_TAG_STRING:
    case JS_TAG_STRING_ROPE:
    case JS_TAG_SYMBOL:
    case JS_TAG_BIG_INT:
        p = JS_VALUE_GET_PTR(v);
        slot = hs_slot(h, p);
        if (slot == NULL)
            return;
        if (*slot) {
            to = *slot - 1;
        } else if (JS_VALUE_GET_NORM_TAG(v) == JS_TAG_STRING) {
            to = hs_string_node(h, p, slot);
        } else if (JS_VALUE_GET_NORM_TAG(v) == JS_TAG_SYMBOL) {
            to = hs_string_node(h, p, slot);
            if (!h->failed)
                h->nodes[to].type = HN_SYMBOL;
        } else {
            bool rope = JS_VALUE_GET_NORM_TAG(v) == JS_TAG_STRING_ROPE;

            to = hs_new_node(h, rope ? HN_CONS : HN_BIGINT, hs_cstr(h, rope ? "(concatenated string)" : "bigint"), hs_id(p), hs_block(h->rt, p),
                             rope ? HT_ROPE : HT_BIGINT, p);
            if (!h->failed)
                *slot = h->nnodes;
        }
        break;
    case JS_TAG_INT:
    case JS_TAG_FLOAT64: {
        char tmp[40];
        const bool whole = JS_VALUE_GET_TAG(v) == JS_TAG_INT;
        double d = whole ? JS_VALUE_GET_INT(v) : JS_VALUE_GET_FLOAT64(v);
        uint32_t cur;

        if (h->opt == NULL || !h->opt->numbers)
            return;
        snprintf(tmp, sizeof(tmp), "%.17g", d);
        /* as in V8 the number itself is a text below it */
        to = hs_new_node(h, HN_NUMBER, hs_cstr(h, whole ? "smi number" : "heap number"), 0, 0, HT_NUMBER, NULL);
        cur = h->cur;
        if (!h->failed) {
            h->cur = to;
            hs_edge(h, HE_INTERNAL, hs_cstr(h, "value"), hs_new_node(h, HN_STRING, hs_cstr(h, tmp), 0, 0, HT_NUMBER, NULL));
            h->cur = cur;
        }
        break;
    }
    default:
        return;
    }
    hs_edge(h, type, name, to);
}

static void hs_named(HeapSnap *h, int type, const char *name, JSValue v) { hs_value(h, type, hs_cstr(h, name), v); }

static void hs_named_gc(HeapSnap *h, int type, const char *name, JSGCObjectHeader *gp)
{
    if (gp != NULL)
        hs_edge(h, type, hs_cstr(h, name), hs_gc(h, gp));
}

/* what the collector's visitor calls back with */
static HeapSnap *hs_of(JSRuntime *rt) { return rt->heap_snap; }
static void hs_mark(JSRuntime *rt, JSGCObjectHeader *gp)
{
    HeapSnap *h = hs_of(rt);
    uint32_t to = hs_gc(h, gp);

    if (h->failed || (to < h->seen_cap && h->seen[to] == h->cur + 1))
        return;
    if (h->root_what != NULL)
        hs_edge(h, HE_INTERNAL, hs_cstr(h, h->root_what), to);
    else
        hs_edge(h, HE_HIDDEN, ++h->hidden, to);
}

static void hs_function(HeapSnap *h, JSObject *p)
{
    JSFunctionBytecode *b = p->u.func.function_bytecode;
    int i;

    if (b == NULL)
        return;
    if (hs_grow(h, &h->loc, &h->loc_cap, h->nloc, sizeof(h->loc[0]))) {
        h->loc[h->nloc].node = h->cur;
        h->loc[h->nloc].script = js_script_id(b);
        h->loc[h->nloc].line = b->line_num > 0 ? b->line_num - 1 : 0;
        h->loc[h->nloc++].col = b->col_num > 0 ? b->col_num - 1 : 0;
    }
    hs_named_gc(h, HE_INTERNAL, "shared", &b->header);
    if (p->u.func.home_object != NULL)
        hs_named_gc(h, HE_INTERNAL, "home_object", &p->u.func.home_object->header);
    /* a captured variable is shown as what the function's context holds */
    for (i = 0; p->u.func.var_refs != NULL && b->closure_var != NULL && i < b->closure_var_count; i++) {
        JSVarRef *vr = p->u.func.var_refs[i];

        if (vr == NULL || !(vr->is_detached || vr->is_coro))
            continue;
        hs_edge(h, HE_CONTEXT, hs_atom(h, b->closure_var[i].var_name), hs_gc(h, &vr->header));
    }
}

static void hs_map(HeapSnap *h, JSObject *p)
{
    JSMapState *s = p->u.map_state;
    struct list_head *el;
    uint32_t i = 0;
    char tmp[40];

    if (s == NULL)
        return;
    list_for_each(el, &s->records) {
        JSMapRecord *mr = list_entry(el, JSMapRecord, link);

        if (mr->empty)
            continue;
        snprintf(tmp, sizeof(tmp), "key %u in %s", i, s->is_weak ? "WeakMap" : "table");
        hs_named(h, s->is_weak ? HE_WEAK : HE_INTERNAL, tmp, mr->key);
        snprintf(tmp, sizeof(tmp), "value %u in %s", i, s->is_weak ? "WeakMap" : "table");
        hs_named(h, HE_INTERNAL, tmp, mr->value);
        i++;
    }
}

static void hs_object(HeapSnap *h, JSObject *p)
{
    JSRuntime *rt = h->rt;
    JSShape *sh = p->shape;
    JSShapeProperty *prs = get_shape_prop(sh);
    uint32_t n;
    int i;

    if (sh->proto != NULL)
        hs_edge(h, HE_PROPERTY, hs_cstr(h, "__proto__"), hs_gc(h, &sh->proto->header));
#if QJS_EMBED
    if ((p->class_id == JS_CLASS_HOST || p->class_id == JS_CLASS_HOST_EXOTIC || p->class_id == JS_CLASS_HOST_DATA) && h->opt != NULL && h->opt->host_object != NULL)
        h->opt->host_object(h->opt->opaque, (JSHeapSnapshotSink *)h, JS_MKPTR(JS_TAG_OBJECT, p), h->cur);
    if (p->class_id == JS_CLASS_SCRIPT && p->u.opaque != NULL && ((JSScript *)p->u.opaque)->text != NULL) {
        const JSSourceText *t = ((JSScript *)p->u.opaque)->text;
        size_t len = t->len;

        if (len > 1024)
            for (len = 1024; len > 0 && ((uint8_t)t->buf[len] & 0xc0) == 0x80;)
                len--;
        hs_edge(h, HE_INTERNAL, hs_cstr(h, "source"), hs_new_node(h, HN_STRING, hs_str(h, t->buf, len), 0, t->len, HT_NONE, NULL));
    }
#endif
    hs_named_gc(h, HE_INTERNAL, "map", &sh->header);
    for (i = 0; i < sh->prop_count; i++, prs++) {
        JSProperty *pr = &p->prop[i];
        uint32_t idx;
        char tmp[1040];

        if (prs->atom == JS_ATOM_NULL)
            continue;
        switch (prs->flags & JS_PROP_TMASK) {
        case JS_PROP_NORMAL:
            if (insp_index(rt, prs->atom, &idx))
                hs_value(h, HE_ELEMENT, idx, pr->u.value);
            else
                hs_value(h, HE_PROPERTY, hs_atom(h, prs->atom), pr->u.value);
            break;
        case JS_PROP_GETSET:
            memcpy(tmp, "get ", 5);
            insp_atom(rt, tmp + 4, sizeof(tmp) - 4, prs->atom);
            if (JS_PR_GS(pr).getter != NULL)
                hs_named_gc(h, HE_PROPERTY, tmp, &JS_PR_GS(pr).getter->header);
            tmp[0] = 's';
            if (JS_PR_GS(pr).setter != NULL)
                hs_named_gc(h, HE_PROPERTY, tmp, &JS_PR_GS(pr).setter->header);
            break;
        case JS_PROP_VARREF:
            if (pr->u.var_ref->pvalue != NULL)
                hs_value(h, HE_PROPERTY, hs_atom(h, prs->atom), *pr->u.var_ref->pvalue);
            break;
        default:
            break;
        }
    }
    if ((is_typed_array(p->class_id) || p->class_id == JS_CLASS_DATAVIEW) && p->u.typed_array != NULL && p->u.typed_array->buffer != NULL)
        hs_named_gc(h, HE_INTERNAL, "buffer", &p->u.typed_array->buffer->header);
    switch (p->class_id) {
    case JS_CLASS_ARRAY:
    case JS_CLASS_ARGUMENTS:
        if (JS_ARR_GENERIC(p) && (p->fast_array || p->class_id == JS_CLASS_ARRAY)) {
            n = js_array_held(p);
            for (i = 0; (uint32_t)i < n; i++) {
                JSValue v = JS_ARR_VALS_RD(p)[i];

                if (JS_VALUE_HAS_REF_COUNT(v))
                    hs_value(h, HE_ELEMENT, (uint32_t)i, v);
            }
        }
        break;
    case JS_CLASS_NUMBER:
    case JS_CLASS_STRING:
    case JS_CLASS_BOOLEAN:
    case JS_CLASS_SYMBOL:
    case JS_CLASS_BIG_INT:
        hs_named(h, HE_INTERNAL, "value", p->u.object_data);
        break;
    case JS_CLASS_BYTECODE_FUNCTION:
    case JS_CLASS_GENERATOR_FUNCTION:
    case JS_CLASS_ASYNC_FUNCTION:
    case JS_CLASS_ASYNC_GENERATOR_FUNCTION:
        hs_function(h, p);
        break;
    case JS_CLASS_BOUND_FUNCTION: {
        JSBoundFunction *bf = p->u.bound_function;

        hs_named(h, HE_INTERNAL, "bound_function", bf->func_obj);
        hs_named(h, HE_INTERNAL, "bound_this", bf->this_val);
        for (i = 0; i < bf->argc; i++) {
            char tmp[32];

            snprintf(tmp, sizeof(tmp), "bound_argument_%d", i);
            hs_named(h, HE_INTERNAL, tmp, bf->argv[i]);
        }
        break;
    }
    case JS_CLASS_REGEXP:
        hs_named(h, HE_INTERNAL, "source", JS_MKPTR(JS_TAG_STRING, p->u.regexp.pattern));
        break;
    case JS_CLASS_MAP:
    case JS_CLASS_SET:
    case JS_CLASS_WEAKMAP:
    case JS_CLASS_WEAKSET:
        hs_map(h, p);
        break;
    case JS_CLASS_PROXY: {
        JSProxyData *s = p->u.opaque;

        if (s != NULL) {
            hs_named(h, HE_INTERNAL, "target", s->target);
            hs_named(h, HE_INTERNAL, "handler", s->handler);
        }
        break;
    }
    case JS_CLASS_WEAK_REF: {
        JSWeakRefData *d = p->u.opaque;

        if (d != NULL && d != &js_weakref_sentinel)
            hs_named(h, HE_WEAK, "target", unsafe_unconst(d->target));
        break;
    }
    case JS_CLASS_FINALIZATION_REGISTRY: {
        JSFinalizationRegistryData *d = p->u.opaque;
        struct list_head *el;

        if (d == NULL)
            break;
        hs_named(h, HE_INTERNAL, "cleanup", d->cb);
        list_for_each(el, &d->entries) {
            JSFinRecEntry *e = list_entry(el, JSFinRecEntry, link);

            hs_edge(h, HE_INTERNAL, hs_cstr(h, "cell"),
                    hs_new_node(h, HN_OBJECT, hs_cstr(h, "system / WeakCell"), 0, sizeof(*e), HT_WEAK_CELL, e));
        }
        break;
    }
    default:
        break;
    }
}

static void hs_look_at(HeapSnap *h, uint32_t i)
{
    HSNode n = h->nodes[i];

    h->cur = i;
    h->hidden = 0;
    if (n.what == HT_ROPE) {
        JSStringRope *r = n.ptr;

        hs_named(h, HE_INTERNAL, "first", r->left);
        hs_named(h, HE_INTERNAL, "second", r->right);
        return;
    }
    if (n.what == HT_WEAK_CELL) {
        JSFinRecEntry *e = n.ptr;

        hs_named(h, HE_WEAK, "target", unsafe_unconst(e->target));
        hs_named(h, HE_WEAK, "unregister_token", e->token);
        hs_value(h, HE_HIDDEN, 1, e->held_val);
        return;
    }
    if (n.what != HT_GC)
        return;
    switch (JS_GC_TYPE((JSGCObjectHeader *)n.ptr)) {
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        hs_object(h, n.ptr);
        break;
    case JS_GC_OBJ_TYPE_VAR_REF: {
        JSVarRef *vr = n.ptr;

        if (vr->is_detached)
            hs_named(h, HE_INTERNAL, "value", *vr->pvalue);
        break;
    }
    case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE: {
        JSFunctionBytecode *b = n.ptr;
        int k;

        for (k = 0; b->cpool != NULL && k < b->cpool_count; k++)
            hs_named(h, HE_INTERNAL, "constant", b->cpool[k]);
        break;
    }
    case JS_GC_OBJ_TYPE_SHAPE: {
        JSShape *sh = n.ptr;

        if (sh->proto != NULL)
            hs_named_gc(h, HE_INTERNAL, "prototype", &sh->proto->header);
        if (sh->parent != NULL)
            hs_named_gc(h, HE_INTERNAL, "back_pointer", &sh->parent->header);
        break;
    }
    default:
        break;
    }
    mark_children(h->rt, n.ptr, hs_mark);
}

/* Follows everything from the nodes that are not looked at yet. */
static uint32_t hs_follow(HeapSnap *h, uint32_t from)
{
    while (from < h->nnodes && !h->failed)
        hs_look_at(h, from++);
    return from;
}

static void hs_held(JSHeapSnapshotSink *sink, JSValueConst v, const char *name)
{
    HeapSnap *h = (HeapSnap *)sink;
    char tmp[256];

    snprintf(tmp, sizeof(tmp), "%u / %s", ++h->hidden, name);
    hs_named(h, HE_INTERNAL, tmp, unsafe_unconst(v));
}
void JS_HeapSnapshotHold(JSHeapSnapshotSink *sink, JSValueConst v, const char *name) { hs_held(sink, v, name); }

/* Number 0 is the root, which nobody outside asks for. */
uint32_t JS_HeapSnapshotNode(JSHeapSnapshotSink *sink, const char *name, size_t size)
{
    HeapSnap *h = (HeapSnap *)sink;

    return h->failed ? 0 : hs_new_node(h, HN_NATIVE, hs_cstr(h, name), 0, size, HT_NONE, NULL);
}

uint32_t JS_HeapSnapshotValue(JSHeapSnapshotSink *sink, JSValueConst v)
{
    HeapSnap *h = (HeapSnap *)sink;

    if (h->failed || (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT && JS_VALUE_GET_TAG(v) != JS_TAG_FUNCTION_BYTECODE))
        return 0;
    return hs_gc(h, JS_VALUE_GET_PTR(v));
}

#if QJS_EMBED
static JSFunctionBytecode *js_code_of(JSValueConst v);
#endif
uint32_t JS_HeapSnapshotScript(JSHeapSnapshotSink *sink, JSValueConst code)
{
#if QJS_EMBED
    HeapSnap *h = (HeapSnap *)sink;
    const JSFunctionBytecode *b = js_code_of(code);

    return h->failed || b == NULL || b->script == NULL ? 0 : hs_gc(h, &b->script->header);
#else
    (void)sink; (void)code;
    return 0;
#endif
}

void JS_HeapSnapshotEdge(JSHeapSnapshotSink *sink, uint32_t from, uint32_t to, const char *name)
{
    HeapSnap *h = (HeapSnap *)sink;
    const uint32_t cur = h->cur;

    if (h->failed || to == 0)
        return;
    if (from != 0)
        h->cur = from;
    if (name != NULL)
        hs_edge(h, HE_INTERNAL, hs_cstr(h, name), to);
    else
        hs_edge(h, HE_ELEMENT, h->nodes[h->cur].edges + 1, to);
    h->cur = cur;
}

void JS_HeapSnapshotDescribe(JSHeapSnapshotSink *sink, uint32_t node, const char *name, size_t size, int detached)
{
    HeapSnap *h = (HeapSnap *)sink;

    if (h->failed || node == 0)
        return;
    if (name != NULL)
        h->nodes[node].name = hs_cstr(h, name);
    h->nodes[node].size += size;
    h->counted += size;
    h->nodes[node].detached = (uint8_t)detached;
}

static void hs_build(HeapSnap *h)
{
    JSRuntime *rt = h->rt;
    struct list_head *el, *lists[2] = { &rt->gc_obj_list, &rt->gc_notrace_list };
    uint32_t root, roots, stack, handles, engine, other, done, i, n;
    uint64_t atoms = 0;
    JSDebugWalk w;
    JSDebugFrame fr;

    h->next_extra = 0;
    root = hs_new_node(h, HN_SYNTHETIC, hs_cstr(h, ""), 1, 0, HT_NONE, NULL);
    roots = hs_new_node(h, HN_SYNTHETIC, hs_cstr(h, "(GC roots)"), 3, 0, HT_NONE, NULL);
    h->cur = root;
    /* the global objects are where a reader starts */
    n = 0;
    hs_edge(h, HE_ELEMENT, ++n, roots);
    list_for_each(el, &rt->context_list) {
        JSContext *ctx = list_entry(el, JSContext, link);

        if (JS_VALUE_GET_TAG(ctx->global_obj) != JS_TAG_OBJECT)
            continue;
        i = hs_gc(h, JS_VALUE_GET_PTR(ctx->global_obj));
        if (h->failed)
            return;
        if (h->opt != NULL && h->opt->context_name != NULL) {
            const char *name = h->opt->context_name(h->opt->opaque, ctx);

            if (name != NULL && *name) {
                char tmp[512];

                snprintf(tmp, sizeof(tmp), "global / %s", name);
                h->nodes[i].name = hs_cstr(h, tmp);
            }
        } else {
            h->nodes[i].name = hs_cstr(h, "global");
        }
        hs_edge(h, HE_SHORTCUT, hs_cstr(h, "global"), i);
    }
    h->cur = roots;
    handles = hs_new_node(h, HN_SYNTHETIC, hs_cstr(h, "(Global handles)"), 0, 0, HT_NONE, NULL);
    stack = hs_new_node(h, HN_SYNTHETIC, hs_cstr(h, "(Stack roots)"), 0, 0, HT_NONE, NULL);
    engine = hs_new_node(h, HN_SYNTHETIC, hs_cstr(h, "(Engine)"), 0, 0, HT_NONE, NULL);
    other = hs_new_node(h, HN_SYNTHETIC, hs_cstr(h, "(Other references)"), 0, 0, HT_NONE, NULL);
    n = 0;
    hs_edge(h, HE_ELEMENT, ++n, handles);
    hs_edge(h, HE_ELEMENT, ++n, stack);
    hs_edge(h, HE_ELEMENT, ++n, engine);
    hs_edge(h, HE_ELEMENT, ++n, other);

    h->cur = handles;
    h->hidden = 0;
    if (h->opt != NULL && h->opt->holds != NULL)
        h->opt->holds(h->opt->opaque, (JSHeapSnapshotSink *)h);
    h->cur = stack;
    h->hidden = 0;
    h->root_what = "function";
    js_debug_walk_init(rt, &w);
    while (js_debug_walk_next(rt, &w, &fr)) {
        if (fr.cb == NULL && fr.at.light == NULL && fr.at.sf != NULL)
            hs_named(h, HE_INTERNAL, "function", fr.at.sf->cur_func);
        else if (js_debug_frame_fn(&fr) != NULL)
            hs_named_gc(h, HE_INTERNAL, "function", &js_debug_frame_fn(&fr)->header);
    }
    h->cur = engine;
    h->root_what = NULL;
    list_for_each(el, &rt->context_list)
        hs_named_gc(h, HE_INTERNAL, "context", &list_entry(el, JSContext, link)->header);
    for (i = 0; i < (uint32_t)rt->atom_size; i++) {
        JSString *s = rt->atom_array[i];

        if (!atom_is_free(s))
            atoms += sizeof(JSString) + ((uint64_t)s->len << s->is_wide_char) + 1;
    }
    atoms += (uint64_t)rt->atom_size * sizeof(rt->atom_array[0]) + (uint64_t)rt->atom_hash_size * sizeof(rt->atom_hash[0]);
    hs_edge(h, HE_INTERNAL, hs_cstr(h, "names"), hs_new_node(h, HN_NATIVE, hs_cstr(h, "system / Names of properties"), 0, atoms, HT_NONE, NULL));
    done = hs_follow(h, roots + 1);     /* (the synthetic ones among them hold nothing more) */

    /* What no context leads to is held by the embedder, by a job that waits, or by a variable of a running function. */
    for (i = 0; i < 2; i++) {
        list_for_each(el, lists[i]) {
            JSGCObjectHeader *gp = list_entry(el, JSGCObjectHeader, link);
            uint32_t *slot;

            if (h->failed)
                return;
            slot = hs_slot(h, gp);
            if (slot == NULL)
                return;
            if (*slot)
                continue;
            h->cur = other;
            hs_edge(h, HE_ELEMENT, ++n, hs_gc(h, gp));
            done = hs_follow(h, done);
        }
    }
    if (rt->malloc_state.malloc_size > h->counted) {
        h->cur = engine;
        hs_edge(h, HE_INTERNAL, hs_cstr(h, "memory"),
                hs_new_node(h, HN_NATIVE, hs_cstr(h, "system / Memory of the engine"), 0, rt->malloc_state.malloc_size - h->counted, HT_NONE, NULL));
    }
}

static void hs_write(HeapSnap *h, InspOut *o)
{
    static const char meta[] =
        "{\"snapshot\":{\"meta\":{\"node_fields\":[\"type\",\"name\",\"id\",\"self_size\",\"edge_count\",\"detachedness\"],"
        "\"node_types\":[[\"hidden\",\"array\",\"string\",\"object\",\"code\",\"closure\",\"regexp\",\"number\",\"native\",\"synthetic\","
        "\"concatenated string\",\"sliced string\",\"symbol\",\"bigint\",\"object shape\"],\"string\",\"number\",\"number\",\"number\",\"number\"],"
        "\"edge_fields\":[\"type\",\"name_or_index\",\"to_node\"],"
        "\"edge_types\":[[\"context\",\"element\",\"property\",\"internal\",\"hidden\",\"shortcut\",\"weak\"],\"string_or_number\",\"node\"],"
        "\"trace_function_info_fields\":[\"function_id\",\"name\",\"script_name\",\"script_id\",\"line\",\"column\"],"
        "\"trace_node_fields\":[\"id\",\"function_info_index\",\"count\",\"size\",\"children\"],"
        "\"sample_fields\":[\"timestamp_us\",\"last_assigned_id\"],"
        "\"location_fields\":[\"object_index\",\"script_id\",\"line\",\"column\"]},\"node_count\":";
    enum { NODE_FIELDS = 6 };
    uint32_t i, *start, *order;

    /* edges stand in the order of the nodes they start at */
    start = insp_calloc((size_t)h->nnodes + 1, sizeof(*start));
    order = insp_malloc(((size_t)h->nedges + 1) * sizeof(*order));
    if (start == NULL || order == NULL) {
        insp_free(start);
        insp_free(order);
        o->failed = true;
        return;
    }
    for (i = 1; i < h->nnodes; i++)
        start[i] = start[i - 1] + h->nodes[i - 1].edges;
    for (i = 0; i < h->nedges; i++)
        order[start[h->edges[i].from]++] = i;

    insp_puts(o, meta);
    insp_num(o, h->nnodes);
    insp_puts(o, ",\"edge_count\":");
    insp_num(o, h->nedges);
    insp_puts(o, ",\"trace_function_count\":0,\"extra_native_bytes\":0},\n\"nodes\":[");
    for (i = 0; i < h->nnodes && !o->failed; i++) {
        const HSNode *n = &h->nodes[i];

        if (i)
            insp_puts(o, ",");
        insp_num(o, n->type);
        insp_puts(o, ",");
        insp_num(o, n->name);
        insp_puts(o, ",");
        insp_num(o, n->id);
        insp_puts(o, ",");
        insp_num(o, n->size);
        insp_puts(o, ",");
        insp_num(o, n->edges);
        insp_puts(o, n->detached == 0 ? ",0\n" : n->detached == 1 ? ",1\n" : ",2\n");
    }
    insp_puts(o, "],\n\"edges\":[");
    for (i = 0; i < h->nedges && !o->failed; i++) {
        const HSEdge *e = &h->edges[order[i]];

        if (i)
            insp_puts(o, ",");
        insp_num(o, e->type);
        insp_puts(o, ",");
        insp_num(o, e->name);
        insp_puts(o, ",");
        insp_num(o, (uint64_t)e->to * NODE_FIELDS);
        insp_puts(o, "\n");
    }
    insp_puts(o, "],\n\"trace_function_infos\":[],\n\"trace_tree\":[],\n\"samples\":[],\n\"locations\":[");
    for (i = 0; i < h->nloc; i++) {
        if (i)
            insp_puts(o, ",");
        insp_num(o, (uint64_t)h->loc[i].node * NODE_FIELDS);
        insp_puts(o, ",");
        insp_num(o, h->loc[i].script);
        insp_puts(o, ",");
        insp_int(o, h->loc[i].line);
        insp_puts(o, ",");
        insp_int(o, h->loc[i].col);
        insp_puts(o, "\n");
    }
    insp_puts(o, "],\n\"strings\":[");
    for (i = 0; i < h->nstrings && !o->failed; i++) {
        if (i)
            insp_puts(o, ",\n");
        insp_quote(o, h->strings[i], h->str_len[i]);
    }
    insp_puts(o, "]}");
    insp_free(start);
    insp_free(order);
}

int JS_WriteHeapSnapshot(JSRuntime *rt, const JSHeapSnapshotOptions *opt, JSInspectWriteFunc *write, void *opaque)
{
    HeapSnap snap = { 0 }, *h = &snap;
    InspOut o = { 0 };
    uint32_t i;

    if (rt->heap_snap != NULL)
        return -1;
    if (opt == NULL || !opt->no_gc)
        JS_RunGC(rt);
    h->rt = rt;
    h->opt = opt;
    rt->heap_snap = h;
    js_gc_settle(rt);       /* values that wait to be freed go first, too: a node of one would be of memory that is gone */
    hs_build(h);
    rt->heap_snap = NULL;
    o.write = write;
    o.opaque = opaque;
    if (!h->failed) {
        hs_write(h, &o);
        if (!o.failed && o.len != 0 && !write(opaque, o.buf, o.len))
            o.failed = true;
    }
    insp_free(o.buf);
    insp_free(h->nodes);
    insp_free(h->edges);
    insp_free(h->by_ptr);
    for (i = 0; i < h->nstrings; i++)
        insp_free(h->strings[i]);
    insp_free(h->strings);
    insp_free(h->str_len);
    insp_free(h->by_str);
    insp_free(h->seen);
    insp_free(h->loc);
    return h->failed || o.failed ? -1 : 0;
}

uint64_t JS_GetHeapObjectId(JSValueConst v)
{
    switch (JS_VALUE_GET_NORM_TAG(v)) {
    case JS_TAG_OBJECT:
    case JS_TAG_STRING:
    case JS_TAG_STRING_ROPE:
    case JS_TAG_SYMBOL:
    case JS_TAG_BIG_INT:
        return hs_id(JS_VALUE_GET_PTR(v));
    default:
        return 0;
    }
}

JSValue JS_GetHeapObjectById(JSContext *ctx, uint64_t id)
{
    struct list_head *el;

    js_gc_settle(ctx->rt);
    list_for_each(el, &ctx->rt->gc_obj_list) {
        JSGCObjectHeader *gp = list_entry(el, JSGCObjectHeader, link);

        if (hs_id(gp) == id && JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_JS_OBJECT && !((JSObject *)gp)->free_mark)
            return js_dup(JS_MKPTR(JS_TAG_OBJECT, gp));
    }
    return JS_UNDEFINED;
}

/* The objects that have `proto` among their prototypes. */
JSValue JS_QueryObjects(JSContext *ctx, JSValueConst proto)
{
    JSRuntime *rt = ctx->rt;
    struct list_head *el;
    JSObject **found = NULL, *want;
    uint32_t n = 0, cap = 0, i;
    JSValue arr;

    if (!JS_IsObject(proto))
        return JS_ThrowTypeError(ctx, "not an object");
    want = JS_VALUE_GET_OBJ(proto);
    JS_RunGC(rt);
    js_gc_settle(rt);
    list_for_each(el, &rt->gc_obj_list) {
        JSGCObjectHeader *gp = list_entry(el, JSGCObjectHeader, link);
        JSObject *p, *o;

        if (JS_GC_TYPE(gp) != JS_GC_OBJ_TYPE_JS_OBJECT)
            continue;
        p = (JSObject *)gp;
        if (p->free_mark)
            continue;
        for (o = p->shape->proto; o != NULL && o != want; o = o->shape->proto)
            ;
        if (o == NULL)
            continue;
        if (n == cap) {
            void *q = insp_realloc(found, (cap = cap ? cap * 2 : 64) * sizeof(*found));

            if (q == NULL) {
                insp_free(found);
                return JS_ThrowOutOfMemory(ctx);
            }
            found = q;
        }
        found[n++] = p;
    }
    /* counted before anything is allocated, which can collect */
    for (i = 0; i < n; i++)
        js_dup(JS_MKPTR(JS_TAG_OBJECT, found[i]));
    arr = JS_NewArray(ctx);
    for (i = 0; i < n; i++) {
        JSValue v = JS_MKPTR(JS_TAG_OBJECT, found[i]);

        if (JS_IsException(arr) || JS_DefinePropertyValueUint32(ctx, arr, i, v, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, arr);
            arr = JS_EXCEPTION;
        }
    }
    insp_free(found);
    return arr;
}

/* ---- what an inspector shows of a value ---- */

/* The functions below read the state of the engine and run no code of the program: no getter, no trap of a proxy. */

JSDebugKind JS_GetDebugKind(JSValueConst v)
{
    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
        return JS_DEBUG_KIND_NONE;
    switch (JS_VALUE_GET_OBJ(v)->class_id) {
    case JS_CLASS_ARGUMENTS:
    case JS_CLASS_MAPPED_ARGUMENTS: return JS_DEBUG_KIND_ARGUMENTS;
    case JS_CLASS_NUMBER:
    case JS_CLASS_BOOLEAN:
    case JS_CLASS_SYMBOL:
    case JS_CLASS_BIG_INT: return JS_DEBUG_KIND_WRAPPER;
    case JS_CLASS_STRING: return JS_DEBUG_KIND_STRING_OBJECT;
    case JS_CLASS_MAP_ITERATOR:
    case JS_CLASS_SET_ITERATOR: return JS_DEBUG_KIND_COLLECTION_ITERATOR;
    case JS_CLASS_GENERATOR:
    case JS_CLASS_ASYNC_GENERATOR: return JS_DEBUG_KIND_GENERATOR;
    case JS_CLASS_GENERATOR_FUNCTION:
    case JS_CLASS_ASYNC_GENERATOR_FUNCTION: return JS_DEBUG_KIND_GENERATOR_FUNCTION;
    case JS_CLASS_MODULE_NS: return JS_DEBUG_KIND_NAMESPACE;
    case JS_CLASS_DATAVIEW: return JS_DEBUG_KIND_DATAVIEW;
    case JS_CLASS_ARRAY_BUFFER:
    case JS_CLASS_SHARED_ARRAY_BUFFER: return JS_DEBUG_KIND_ARRAY_BUFFER;
    default: return JS_DEBUG_KIND_NONE;
    }
}

JSValue JS_GetDebugClassName(JSContext *ctx, JSValueConst v)
{
    char tmp[4096];
    size_t n;

    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
        return JS_UNDEFINED;
    n = insp_class_name(ctx->rt, JS_VALUE_GET_OBJ(v), tmp, sizeof(tmp));
    /* these two are shown under the name of their class and not of their tag */
    if (n == 12 && (memcmp(tmp, "Map Iterator", 12) == 0 || memcmp(tmp, "Set Iterator", 12) == 0) &&
        JS_GetDebugKind(v) == JS_DEBUG_KIND_COLLECTION_ITERATOR)
        return JS_NewString(ctx, tmp[0] == 'M' ? "MapIterator" : "SetIterator");
    if (n == 6 && memcmp(tmp, "Object", 6) == 0 && JS_VALUE_GET_TAG(ctx->global_obj) == JS_TAG_OBJECT &&
        JS_VALUE_GET_OBJ(v) == JS_VALUE_GET_OBJ(ctx->global_obj))
        return JS_NewString(ctx, "global");
    return JS_NewStringLen(ctx, tmp, n);
}

static JSValue js_sub_native_text(JSContext *ctx, const char *s, size_t len)
{
    DynBuf d;
    JSValue v;

    js_dbuf_init(ctx, &d);
    dbuf_put(&d, s, len);
    dbuf_putstr(&d, "{ [native code] }");
    v = dbuf_error(&d) ? JS_ThrowOutOfMemory(ctx) : JS_NewStringLen(ctx, (char *)d.buf, d.size);
    dbuf_free(&d);
    return v;
}

#if !QJS_WASM || QJS_JIT_TPL
JSValue JS_GetDebugWasmType(JSContext *ctx, JSValueConst v) { (void)ctx; (void)v; return JS_UNDEFINED; }
#endif

JSValue JS_GetDebugFunctionText(JSContext *ctx, JSValueConst f)
{
    static const char tail[] = "{\n    [native code]\n}";
    JSValue v, out;
    const char *s;
    size_t len;

    if (JS_IsObject(f) && JS_VALUE_GET_OBJ(f)->class_id == JS_CLASS_BOUND_FUNCTION)
        return JS_NewString(ctx, "function () { [native code] }");
#if QJS_WASM && !QJS_JIT_TPL
    v = js_wasm_debug_text(ctx, f);
    if (!JS_IsUndefined(v))
        return v;
#endif
    v = js_function_toString(ctx, f, 0, NULL);

    if (!JS_IsString(v) || !JS_IsDebugBuiltin(f))
        return v;
    /* on one line */
    s = JS_ToCStringLen(ctx, &len, v);
    if (s == NULL || len < sizeof(tail) - 1 || memcmp(s + len - (sizeof(tail) - 1), tail, sizeof(tail) - 1) != 0) {
        JS_FreeCString(ctx, s);
        return v;
    }
    out = js_sub_native_text(ctx, s, len - (sizeof(tail) - 1));
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, v);
    return out;
}

JSValue JS_ConvertDebugFormat(JSContext *ctx, JSValueConst v, char specifier)
{
    if (JS_IsObject(v)) {
        /* it can run code of the program, whose stacks show the function that converts */
        JSValue f = specifier == 's' ? JS_NewCFunction2(ctx, js_string_constructor, "String", 1, JS_CFUNC_constructor_or_func, 0) :
            specifier == 'f' ? JS_NewCFunction(ctx, js_parseFloat, "parseFloat", 1) : JS_NewCFunction(ctx, js_parseInt, "parseInt", 2);
        JSValueConst args[2] = { v, js_int32(10) };
        JSValue r;

        if (JS_IsException(f))
            return f;
        r = JS_Call(ctx, f, JS_UNDEFINED, specifier == 's' || specifier == 'f' ? 1 : 2, args);
        JS_FreeValue(ctx, f);
        return r;
    }
    if (specifier == 's')
        return js_string_constructor(ctx, JS_UNDEFINED, 1, &v);
    if (JS_IsSymbol(v))
        return JS_NAN;
    if (specifier == 'f')
        return js_parseFloat(ctx, JS_UNDEFINED, 1, &v);
    {
        JSValueConst args[2] = { v, js_int32(10) };

        return js_parseInt(ctx, JS_UNDEFINED, 2, args);
    }
}

JSValue JS_GetDebugDateText(JSContext *ctx, JSValueConst date) { return get_date_string(ctx, date, 0, NULL, 0x13); }
JSValue JS_GetDebugDateISO(JSContext *ctx, JSValueConst date) { return get_date_string(ctx, date, 0, NULL, 0x23); }

JSValue JS_GetDebugRegExpText(JSContext *ctx, JSValueConst re)
{
    JSRegExp *r = js_get_regexp(ctx, re, true);
    JSValue source, out;
    const char *s;
    char flags[countof(js_re_flag_tab) + 1];
    size_t i, k = 0, len;
    DynBuf d;

    if (r == NULL)
        return JS_EXCEPTION;
    for (i = 0; i < countof(js_re_flag_tab); i++)
        if (lre_get_flags(str8(r->bytecode)) & js_re_flag_tab[i].mask)
            flags[k++] = js_re_flag_tab[i].ch;
    flags[k] = '\0';
    source = js_regexp_get_source(ctx, re);
    s = JS_ToCStringLen(ctx, &len, source);
    JS_FreeValue(ctx, source);
    if (s == NULL)
        return JS_EXCEPTION;
    js_dbuf_init(ctx, &d);
    dbuf_putc(&d, '/');
    dbuf_put(&d, s, len);
    dbuf_putc(&d, '/');
    dbuf_putstr(&d, flags);
    JS_FreeCString(ctx, s);
    out = dbuf_error(&d) ? JS_ThrowOutOfMemory(ctx) : JS_NewStringLen(ctx, (char *)d.buf, d.size);
    dbuf_free(&d);
    return out;
}

bool JS_IsDebugBuiltin(JSValueConst f)
{
    const JSObject *p;

    if (JS_VALUE_GET_TAG(f) != JS_TAG_OBJECT)
        return false;
    p = JS_VALUE_GET_OBJ(f);
    if (js_class_has_bytecode(p->class_id))
        return p->u.func.function_bytecode->is_builtin;
    return p->class_id == JS_CLASS_C_FUNCTION || p->class_id == JS_CLASS_C_FUNCTION_DATA || p->class_id == JS_CLASS_C_CLOSURE;
}

static JSFunctionBytecode *insp_code_of(JSObject *p)
{
    if (js_class_has_bytecode(p->class_id) && !p->u.func.function_bytecode->is_builtin)
        return p->u.func.function_bytecode;
    return NULL;
}

/* The suspended body of a generator, or NULL. */
static JSAsyncFunctionState *insp_generator(JSObject *p)
{
    if (p->class_id == JS_CLASS_GENERATOR && p->u.generator_data != NULL && p->u.generator_data->state != JS_GENERATOR_STATE_COMPLETED)
        return &p->u.generator_data->func_state;
    if (p->class_id == JS_CLASS_ASYNC_GENERATOR && p->u.async_generator_data != NULL &&
        p->u.async_generator_data->state != JS_ASYNC_GENERATOR_STATE_COMPLETED && p->u.async_generator_data->state != JS_ASYNC_GENERATOR_STATE_AWAITING_RETURN)
        return &p->u.async_generator_data->func_state;
    return NULL;
}

static bool insp_generator_started(const JSObject *p)
{
    return p->class_id == JS_CLASS_GENERATOR ? p->u.generator_data->state != JS_GENERATOR_STATE_SUSPENDED_START :
        p->u.async_generator_data->state != JS_ASYNC_GENERATOR_STATE_SUSPENDED_START;
}

/* An async one that waits is suspended, though its state says that it executes. */
static bool insp_generator_runs(const JSRuntime *rt, const JSObject *p)
{
    if (p->class_id == JS_CLASS_GENERATOR)
        return p->u.generator_data->state == JS_GENERATOR_STATE_EXECUTING;
    if (p->u.async_generator_data->state == JS_ASYNC_GENERATOR_STATE_EXECUTING)
        for (const JSStackFrame *sf = rt->current_stack_frame; sf != NULL; sf = sf->prev_frame)
            if (sf == &p->u.async_generator_data->func_state.frame)
                return true;
    return false;
}

JSValueConst JS_GetDebugTarget(JSValueConst f)
{
    while (JS_VALUE_GET_TAG(f) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(f)->class_id == JS_CLASS_BOUND_FUNCTION)
        f = JS_VALUE_GET_OBJ(f)->u.bound_function->func_obj;
    return f;
}

bool JS_GetDebugLocation(JSContext *ctx, JSValueConst v, uint32_t *pscript, int *pline, int *pcol)
{
    JSFunctionBytecode *b = NULL;
    JSObject *p;

    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
        return false;
    p = JS_VALUE_GET_OBJ(v);
    b = insp_code_of(p);
#if QJS_WASM && !QJS_JIT_TPL
    if (b == NULL && js_wasm_debug_place(ctx, v, pscript, pline, pcol))
        return true;
#endif
    if (b == NULL) {
        JSAsyncFunctionState *s = insp_generator(p);

        if (s == NULL || JS_VALUE_GET_TAG(s->frame.cur_func) != JS_TAG_OBJECT || (b = insp_code_of(JS_VALUE_GET_OBJ(s->frame.cur_func))) == NULL)
            return false;
        *pscript = b->script_id;
        *pline = b->line_num;
        *pcol = b->col_num;
        js_debug_func_start(ctx->rt, b, pline, pcol);
        if (insp_generator_started(p) && s->frame.cur_pc != NULL)
#if QJS_REGVM
            *pline = find_line_num(ctx, b, (uint32_t)(s->frame.cur_pc - b->regvm_code), pcol);
#else
            *pline = find_line_num(ctx, b, (uint32_t)(s->frame.cur_pc - b->byte_code_buf - 1), pcol);
#endif
        return true;
    }
    *pscript = b->script_id;
    *pline = b->line_num;
    *pcol = b->col_num;
    js_debug_func_start(ctx->rt, b, pline, pcol);
    return true;
}

static int insp_add(JSContext *ctx, JSValue list, uint32_t *pn, JSValue v)
{
    if (JS_IsException(v))
        return -1;
    return JS_DefinePropertyValueUint32(ctx, list, (*pn)++, v, JS_PROP_C_W_E);
}

static int insp_add2(JSContext *ctx, JSValue list, uint32_t *pn, const char *name, JSValue v)
{
    if (insp_add(ctx, list, pn, JS_NewString(ctx, name)) < 0) {
        JS_FreeValue(ctx, v);
        return -1;
    }
    return insp_add(ctx, list, pn, v);
}

static JSValue insp_list_done(JSContext *ctx, JSValue list, int r)
{
    if (r < 0) {
        JS_FreeValue(ctx, list);
        return JS_EXCEPTION;
    }
    return list;
}

/* Whether a collection's iterator has something left, and how many of the present entries it is past. */
static bool insp_iterator_at(JSMapIteratorData *it, uint32_t *pat)
{
    JSMapState *s = JS_IsUndefined(it->obj) ? NULL : JS_VALUE_GET_OBJ(it->obj)->u.map_state;
    struct list_head *el;
    uint32_t n = 0;
    bool found = it->cur_record == NULL, more = false;

    *pat = 0;
    if (s == NULL)
        return false;
    list_for_each(el, &s->records) {
        JSMapRecord *mr = list_entry(el, JSMapRecord, link);

        if (!mr->empty) {
            if (found)
                more = true;
            else
                n++;
        }
        if (mr == it->cur_record)
            found = true;
    }
    *pat = it->cur_record == NULL ? 0 : n;
    return more;
}

JSValue JS_GetDebugInternals(JSContext *ctx, JSValueConst v)
{
    JSValue list = JS_NewArray(ctx);
    uint32_t n = 0;
    JSObject *p;
    int r = 0;

    if (JS_IsException(list) || JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
        return list;
    p = JS_VALUE_GET_OBJ(v);
    if (p->class_id != JS_CLASS_PROXY && p->shape->proto != NULL)
        r |= insp_add2(ctx, list, &n, "[[Prototype]]", js_dup(JS_MKPTR(JS_TAG_OBJECT, p->shape->proto)));
    switch (p->class_id) {
    case JS_CLASS_BOUND_FUNCTION: {
        JSBoundFunction *bf = p->u.bound_function;

        r |= insp_add2(ctx, list, &n, "[[TargetFunction]]", js_dup(bf->func_obj));
        r |= insp_add2(ctx, list, &n, "[[BoundThis]]", js_dup(bf->this_val));
        r |= insp_add2(ctx, list, &n, "[[BoundArgs]]", js_create_array(ctx, bf->argc, vc(bf->argv)));
        break;
    }
    case JS_CLASS_MAP_ITERATOR:
    case JS_CLASS_SET_ITERATOR: {
        JSMapIteratorData *it = p->u.map_iterator_data;
        static const char kinds[3][8] = { "keys", "values", "entries" };
        uint32_t at = 0;

        if (it == NULL)
            break;
        r |= insp_add2(ctx, list, &n, "[[IteratorHasMore]]", js_bool(insp_iterator_at(it, &at)));
        r |= insp_add2(ctx, list, &n, "[[IteratorIndex]]", js_uint32(at));
        r |= insp_add2(ctx, list, &n, "[[IteratorKind]]", JS_NewString(ctx, p->class_id == JS_CLASS_SET_ITERATOR && it->kind == JS_ITERATOR_KIND_KEY ? "values" : kinds[it->kind]));
        break;
    }
    case JS_CLASS_GENERATOR:
    case JS_CLASS_ASYNC_GENERATOR: {
        JSAsyncFunctionState *s = insp_generator(p);

        if (p->class_id == JS_CLASS_GENERATOR ? p->u.generator_data == NULL : p->u.async_generator_data == NULL)
            break;
        r |= insp_add2(ctx, list, &n, "[[GeneratorState]]", JS_NewString(ctx, s == NULL ? "closed" : insp_generator_runs(ctx->rt, p) ? "running" : "suspended"));
        if (s != NULL) {
            /* the function takes the global object for a missing receiver when it asks for it */
            const JSFunctionBytecode *b = insp_code_of(JS_VALUE_GET_OBJ(s->frame.cur_func));
            const bool sloppy = b != NULL && !b->is_strict_mode && b->realm != NULL;

            r |= insp_add2(ctx, list, &n, "[[GeneratorFunction]]", js_dup(s->frame.cur_func));
            r |= insp_add2(ctx, list, &n, "[[GeneratorReceiver]]", js_dup(sloppy && (JS_IsUndefined(s->this_val) || JS_IsNull(s->this_val)) ? b->realm->global_obj : s->this_val));
        }
        break;
    }
    case JS_CLASS_PROMISE: {
        const JSPromiseStateEnum st = JS_PromiseState(ctx, v);

        r |= insp_add2(ctx, list, &n, "[[PromiseState]]", JS_NewString(ctx, st == JS_PROMISE_PENDING ? "pending" : st == JS_PROMISE_FULFILLED ? "fulfilled" : "rejected"));
        r |= insp_add2(ctx, list, &n, "[[PromiseResult]]", JS_PromiseResult(ctx, v));
        break;
    }
    case JS_CLASS_PROXY: {
        JSProxyData *s = p->u.opaque;

        r |= insp_add2(ctx, list, &n, "[[Handler]]", s->is_revoked ? JS_NULL : js_dup(s->handler));
        r |= insp_add2(ctx, list, &n, "[[Target]]", s->is_revoked ? JS_NULL : js_dup(s->target));
        r |= insp_add2(ctx, list, &n, "[[IsRevoked]]", js_bool(s->is_revoked));
        break;
    }
    case JS_CLASS_NUMBER:
    case JS_CLASS_STRING:
    case JS_CLASS_BOOLEAN:
    case JS_CLASS_SYMBOL:
    case JS_CLASS_BIG_INT:
        r |= insp_add2(ctx, list, &n, "[[PrimitiveValue]]", js_dup(p->u.object_data));
        break;
    case JS_CLASS_WEAK_REF: {
        JSWeakRefData *d = p->u.opaque;

        if (d != NULL && d != &js_weakref_sentinel)
            r |= insp_add2(ctx, list, &n, "[[WeakRefTarget]]", js_dup(d->target));
        break;
    }
    case JS_CLASS_ARRAY_BUFFER:
    case JS_CLASS_SHARED_ARRAY_BUFFER: {
        JSValueConst args[3] = { v, JS_UNDEFINED, JS_UNDEFINED };
        static const struct { const char *name; int type; int size; } views[] = {
            { "[[Int8Array]]", JS_CLASS_INT8_ARRAY, 1 }, { "[[Uint8Array]]", JS_CLASS_UINT8_ARRAY, 1 },
            { "[[Int16Array]]", JS_CLASS_INT16_ARRAY, 2 }, { "[[Int32Array]]", JS_CLASS_INT32_ARRAY, 4 }
        };
        JSArrayBuffer *ab = p->u.array_buffer;
        char tmp[32];
        size_t i;

        if (ab == NULL)
            break;
        if (ab->detached) {
            r |= insp_add2(ctx, list, &n, "[[IsDetached]]", JS_TRUE);
            break;
        }
        for (i = 0; i < countof(views); i++) {
            if (ab->byte_length % views[i].size == 0) {
                r |= insp_add2(ctx, list, &n, views[i].name,
                               js_typed_array_constructor(ctx, JS_UNDEFINED, 1, args, views[i].type));
            }
        }
        r |= insp_add2(ctx, list, &n, "[[ArrayBufferByteLength]]", js_int64(ab->byte_length));
        r |= insp_add2(ctx, list, &n, "[[ArrayBufferData]]", js_int64((int64_t)hs_id(p)));
#if QJS_WASM && !QJS_JIT_TPL
        JSValue memory = js_wasm_debug_memory_of(ab);
        if (!JS_IsUndefined(memory))
            r |= insp_add2(ctx, list, &n, "[[WebAssemblyMemory]]", memory);
#endif
        break;
    }
    default:
#if QJS_WASM && !QJS_JIT_TPL
        r |= js_wasm_debug_internals(ctx, list, &n, v);
#endif
        break;
    }
    return insp_list_done(ctx, list, r);
}

JSValue JS_GetDebugEntries(JSContext *ctx, JSValueConst v, bool *ppairs)
{
    JSMapIteratorData *it = NULL;
    JSMapState *s = NULL;
    struct list_head *el;
    JSObject *p;
    JSValue list;
    uint32_t n = 0;
    bool found = true;
    int r = 0;

    *ppairs = false;
    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
        return JS_UNDEFINED;
    p = JS_VALUE_GET_OBJ(v);
    switch (p->class_id) {
    case JS_CLASS_MAP:
    case JS_CLASS_WEAKMAP:
        *ppairs = true;
        /* fall through */
    case JS_CLASS_SET:
    case JS_CLASS_WEAKSET:
        s = p->u.map_state;
        break;
    case JS_CLASS_MAP_ITERATOR:
    case JS_CLASS_SET_ITERATOR:
        it = p->u.map_iterator_data;
        if (it != NULL && !JS_IsUndefined(it->obj)) {
            s = JS_VALUE_GET_OBJ(it->obj)->u.map_state;
            *ppairs = it->kind == JS_ITERATOR_KIND_KEY_AND_VALUE;
            found = it->cur_record == NULL;
        }
        break;
    default:
        return JS_UNDEFINED;
    }
    list = JS_NewArray(ctx);
    if (s == NULL || JS_IsException(list))
        return list;
    list_for_each(el, &s->records) {
        JSMapRecord *mr = list_entry(el, JSMapRecord, link);

        if (!mr->empty && found) {
            const bool set = p->class_id == JS_CLASS_SET || p->class_id == JS_CLASS_WEAKSET || p->class_id == JS_CLASS_SET_ITERATOR;

            if (*ppairs || set || it == NULL || it->kind == JS_ITERATOR_KIND_KEY)
                r |= insp_add(ctx, list, &n, js_dup(mr->key));
            if (*ppairs || (it != NULL && it->kind == JS_ITERATOR_KIND_VALUE && !set))
                r |= insp_add(ctx, list, &n, js_dup(set ? mr->key : mr->value));
        }
        if (it != NULL && mr == it->cur_record)
            found = true;
    }
    return insp_list_done(ctx, list, r);
}

/*
 * The private methods and accessors of a class are variables of its code, and an instance has nothing but the class's brand. Code that is
 * compiled for a debugger therefore keeps a list of them on the object they belong to, the prototype or, if they are static, the class:
 * four of each, as JS_GetDebugPrivates() has them, and then the script and the place of the class. The fields are in it too, with their symbol
 * for the method: two classes can have the same name for different ones.
 */
enum { INSP_PRIVATE_SIZE = 7 };

/* The script of the function that called the native one that runs. */
static uint32_t insp_caller_script(JSContext *ctx)
{
    JSDebugFrameInfo info;
    int level;

    for (level = 0; level < 2 && JS_GetFrameInfoAtLevel(ctx, level, &info) == 0; level++)
        if (!info.is_native)
            return info.script_id;
    return 0;
}

static JSValue js_debug_private_method(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSRuntime *rt = ctx->rt;
    int kind = JS_VALUE_GET_INT(argv[3]);
    uint32_t i, n = 0;
    JSProperty *pr;
    JSValue list;
    JSObject *p;
    int r = 0;

    (void)this_val, (void)argc;
    if (JS_VALUE_GET_TAG(argv[0]) != JS_TAG_OBJECT)
        return JS_UNDEFINED;
    p = JS_VALUE_GET_OBJ(argv[0]);
    if (rt->debug_methods == JS_ATOM_NULL) {
        JSValue name = JS_NewPrivateSymbol(ctx, "methods");

        if (JS_IsException(name))
            return name;
        rt->debug_methods = js_symbol_to_atom(ctx, name);
        JS_DupAtom(ctx, rt->debug_methods);
        JS_FreeValue(ctx, name);
    }
    if (find_own_property(&pr, p, rt->debug_methods) == NULL) {
        pr = add_property(ctx, p, rt->debug_methods, JS_PROP_C_W_E);
        if (pr == NULL)
            return JS_EXCEPTION;
        pr->u.value = JS_UNDEFINED;
        list = JS_NewArray(ctx);
        if (JS_IsException(list) || find_own_property(&pr, p, rt->debug_methods) == NULL)
            return JS_EXCEPTION;
        set_value(ctx, &pr->u.value, js_dup(list));
    } else {
        list = js_dup(pr->u.value);
    }
    if (js_get_length32(ctx, &n, list))
        goto fail;
    if (kind == 1 || kind == 2) {
        for (i = 0; i < n; i += INSP_PRIVATE_SIZE) {
            JSValue name = JS_GetPropertyUint32(ctx, list, i);
            const bool same = js_strict_eq(ctx, name, argv[2]);

            JS_FreeValue(ctx, name);
            if (same) {
                r = JS_DefinePropertyValueUint32(ctx, list, i + 1 + kind, js_dup(argv[1]), JS_PROP_C_W_E);
                goto done;
            }
        }
    }
    r |= insp_add(ctx, list, &n, js_dup(argv[2]));
    r |= insp_add(ctx, list, &n, js_int32(kind == 0 ? 1 : kind == INSP_PRIVATE_FIELD ? kind : 2));
    r |= insp_add(ctx, list, &n, kind == 2 ? JS_UNDEFINED : js_dup(argv[1]));
    r |= insp_add(ctx, list, &n, kind == 2 ? js_dup(argv[1]) : JS_UNDEFINED);
    r |= insp_add(ctx, list, &n, js_int32((int32_t)insp_caller_script(ctx)));
    r |= insp_add(ctx, list, &n, js_dup(argv[4]));
    r |= insp_add(ctx, list, &n, js_dup(argv[5]));
done:
    if (r < 0)
        goto fail;
    JS_FreeValue(ctx, list);
    return JS_UNDEFINED;
fail:
    JS_FreeValue(ctx, list);
    return JS_EXCEPTION;
}

JSValue JS_GetDebugPrivates(JSContext *ctx, JSValueConst v)
{
    JSValue list = JS_NewArray(ctx);
    JSShapeProperty *prs;
    JSProperty *pr;
    JSObject *p, *h, *with[64];         /* the prototypes that have some */
    uint32_t n = 0, k, count;
    int i, r = 0, nwith = 0;

    if (JS_IsException(list) || JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
        return list;
    p = JS_VALUE_GET_OBJ(v);
    for (h = p, i = 0; h != NULL && i < 1000 && nwith < countof(with) && ctx->rt->debug_methods != JS_ATOM_NULL; h = h->shape->proto, i++) {
        JSValue brand;

        if (find_own_property(&pr, h, JS_ATOM_Private_brand) == NULL)
            continue;
        brand = pr->u.value;
        if (JS_VALUE_GET_TAG(brand) == JS_TAG_SYMBOL && find_own_property(&pr, p, js_symbol_to_atom(ctx, brand)) != NULL &&
            find_own_property(&pr, h, ctx->rt->debug_methods) != NULL)
            with[nwith++] = h;
    }
    /* those of the base class are first, as it is initialized first */
    while (nwith > 0) {
        JSValue methods = JS_UNDEFINED;

        if (find_own_property(&pr, with[--nwith], ctx->rt->debug_methods) != NULL)
            methods = js_dup(pr->u.value);
        count = 0;
        if (JS_VALUE_GET_TAG(methods) == JS_TAG_OBJECT)
            r |= js_get_length32(ctx, &count, methods);
        for (k = 0; k < count && r == 0; k += INSP_PRIVATE_SIZE) {
            JSValue kind = JS_GetPropertyUint32(ctx, methods, k + 1);

            if (JS_VALUE_GET_INT(kind) == INSP_PRIVATE_FIELD)
                continue;
            r |= insp_add(ctx, list, &n, JS_GetPropertyUint32(ctx, methods, k));
            r |= insp_add(ctx, list, &n, kind);
            r |= insp_add(ctx, list, &n, JS_GetPropertyUint32(ctx, methods, k + 2));
            r |= insp_add(ctx, list, &n, JS_GetPropertyUint32(ctx, methods, k + 3));
        }
        JS_FreeValue(ctx, methods);
    }
    for (i = 0; i < p->shape->prop_count; i++) {
        JSAtomStruct *a;

        prs = &get_shape_prop(p->shape)[i];
        if (prs->atom == JS_ATOM_NULL || __JS_AtomIsTaggedInt(prs->atom) || (prs->flags & JS_PROP_TMASK) != JS_PROP_NORMAL)
            continue;
        a = ctx->rt->atom_array[prs->atom];
        if (JS_AtomGetKind(ctx, prs->atom) != JS_ATOM_KIND_PRIVATE || a->len == 0 || a->is_wide_char || str8(a)[0] != '#')
            continue;
        r |= insp_add(ctx, list, &n, JS_AtomToString(ctx, prs->atom));
        r |= insp_add(ctx, list, &n, js_int32(0));
        r |= insp_add(ctx, list, &n, js_dup(p->prop[i].u.value));
        r |= insp_add(ctx, list, &n, JS_UNDEFINED);
    }
    return insp_list_done(ctx, list, r);
}

void JS_SetDebugPrivateNames(JSRuntime *rt, bool allowed)
{
    rt->debug_names = allowed;
}

/* An error of the code that called, not of the function here that finds it. */
static JSValue insp_private_error(JSContext *ctx, bool type, const char *fmt, JSValueConst name, JSValueConst v)
{
    JSRuntime *rt = ctx->rt;
    JSStackFrame *sf = rt->current_stack_frame;
    char a[256] = "", b[256] = "";

    if (JS_VALUE_GET_TAG(name) == JS_TAG_STRING)
        insp_string(JS_VALUE_GET_STRING(name), a, sizeof(a));
    if (JS_IsSymbol(v)) {
        char d[200];

        insp_atom(rt, d, sizeof(d), js_symbol_to_atom(ctx, v));
        snprintf(b, sizeof(b), "Symbol(%s)", d);
    } else if (!JS_IsObject(v)) {
        const char *t = JS_ToCString(ctx, v);

        if (t == NULL)
            return JS_EXCEPTION;
        snprintf(b, sizeof(b), "%s", t);
        JS_FreeCString(ctx, t);
    }
    rt->current_stack_frame = sf->prev_frame;
    if (type)
        JS_ThrowTypeError(ctx, fmt, a, b);
    else
        JS_ThrowPlainError(ctx, fmt, a);
    rt->current_stack_frame = sf;
    return JS_EXCEPTION;
}

static bool insp_class_of_private(JSContext *ctx, JSValueConst name, uint32_t *script, int *line, int *col, uint32_t n);

/* More than one class has given `obj` a private member with that name: that of the innermost class around the evaluated code. What
   JS_GetDebugPrivates() has of it, but for a field its symbol. false: there is none, or an exception. */
static bool insp_own_private(JSContext *ctx, JSObject *obj, JSValueConst name, int *kind, JSValue *got, JSValue *setter)
{
    uint32_t script = 0, nth, k, count;
    int line = 0, col = 0, i;

    for (nth = 0; insp_class_of_private(ctx, name, &script, &line, &col, nth); nth++) {
        JSObject *h = obj;

        for (i = 0; h != NULL && i < 1000; h = h->shape->proto, i++) {
            const int64_t want[] = { (int32_t)script, line, col };
            JSProperty *pr;
            JSValue list;

            if (find_own_property(&pr, h, ctx->rt->debug_methods) == NULL)
                continue;
            list = js_dup(pr->u.value);
            count = 0;
            if (JS_VALUE_GET_TAG(list) == JS_TAG_OBJECT && js_get_length32(ctx, &count, list)) {
                JS_FreeValue(ctx, list);
                return false;
            }
            for (k = 0; k < count; k += INSP_PRIVATE_SIZE) {
                JSValue v = JS_GetPropertyUint32(ctx, list, k);
                bool same = js_strict_eq(ctx, v, name);
                int j;

                JS_FreeValue(ctx, v);
                for (j = 0; same && j < countof(want); j++) {
                    v = JS_GetPropertyUint32(ctx, list, k + 4 + j);
                    same = JS_VALUE_GET_TAG(v) == JS_TAG_INT && JS_VALUE_GET_INT(v) == want[j];
                    JS_FreeValue(ctx, v);
                }
                if (!same)
                    continue;
                v = JS_GetPropertyUint32(ctx, list, k + 1);
                *kind = JS_VALUE_GET_INT(v);
                *got = JS_GetPropertyUint32(ctx, list, k + 2);
                *setter = JS_GetPropertyUint32(ctx, list, k + 3);
                JS_FreeValue(ctx, list);
                return true;
            }
            JS_FreeValue(ctx, list);
        }
    }
    return false;
}

/* object.#name, object.#name = value and #name in object where no class declares the name: magic 0, 1 and 2 */
static JSValue js_debug_private(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    JSValueConst name = argv[magic == 1 ? 2 : 1], obj = argv[0];
    JSValue list, got = JS_UNDEFINED, setter = JS_UNDEFINED, ret = JS_EXCEPTION;
    uint32_t i, at = 0, n = 0, found = 0;
    int kind = 0;

    (void)this_val, (void)argc;
    if (magic == 2) {
        name = argv[1];
        obj = argv[0];
    }
    if (JS_VALUE_GET_TAG(obj) != JS_TAG_OBJECT)
        return insp_private_error(ctx, true, magic == 2 ? "Cannot use 'in' operator to search for '%s' in %s" : "Cannot access private name %s from %s", name, obj);
    list = JS_GetDebugPrivates(ctx, obj);
    if (JS_IsException(list) || js_get_length32(ctx, &n, list))
        goto done;
    for (i = 0; i < n; i += 4) {
        JSValue s = JS_GetPropertyUint32(ctx, list, i);

        if (js_strict_eq(ctx, s, name)) {
            found++;
            at = i;
        }
        JS_FreeValue(ctx, s);
    }
    if (found > 1 && insp_own_private(ctx, JS_VALUE_GET_OBJ(obj), name, &kind, &got, &setter)) {
        if (magic == 2) {
            ret = JS_TRUE;
            goto done;
        }
        if (kind == INSP_PRIVATE_FIELD) {
            if (magic == 0)
                ret = JS_GetPrivateField(ctx, obj, got);
            else
                ret = JS_SetPrivateField(ctx, obj, got, js_dup(argv[1])) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
            goto done;
        }
        goto use;
    }
    if (found > 1) {
        ret = insp_private_error(ctx, false, "Operation is ambiguous because there are more than one private name'%s' on the object", name, obj);
        goto done;
    }
    if (magic == 2) {
        ret = js_bool(found != 0);
        goto done;
    }
    if (found == 0) {
        ret = insp_private_error(ctx, true, magic == 1 ? "Cannot write private member %s to an object whose class did not declare it" : "Cannot read private member %s from an object whose class did not declare it", name, obj);
        goto done;
    }
    if (JS_ToInt32Free(ctx, &kind, JS_GetPropertyUint32(ctx, list, at + 1)))
        goto done;
    got = JS_GetPropertyUint32(ctx, list, at + 2);
    setter = JS_GetPropertyUint32(ctx, list, at + 3);
use:
    if (magic == 0) {
        if (kind != 2)
            ret = js_dup(got);
        else if (JS_IsUndefined(got))
            ret = insp_private_error(ctx, false, "'%s' was defined without a getter", name, obj);
        else
            ret = JS_Call(ctx, got, obj, 0, NULL);
    } else if (kind == 1) {
        ret = insp_private_error(ctx, false, "Private method '%s' is not writable", name, obj);
    } else if (kind == 2) {
        ret = JS_IsUndefined(setter) ? insp_private_error(ctx, false, "'%s' was defined without a setter", name, obj) : JS_Call(ctx, setter, obj, 1, argv + 1);
    } else {
        JSObject *p = JS_VALUE_GET_OBJ(obj);
        int k;

        for (k = 0; k < p->shape->prop_count; k++) {
            const JSAtom atom = get_shape_prop(p->shape)[k].atom;
            JSValue s;
            bool same;

            if (atom == JS_ATOM_NULL || __JS_AtomIsTaggedInt(atom) || JS_AtomGetKind(ctx, atom) != JS_ATOM_KIND_PRIVATE)
                continue;
            s = JS_AtomToString(ctx, atom);
            same = js_strict_eq(ctx, s, name);
            JS_FreeValue(ctx, s);
            if (same) {
                JSValue key = JS_AtomToValue(ctx, atom);

                ret = JS_SetPrivateField(ctx, obj, key, js_dup(argv[1])) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
                JS_FreeValue(ctx, key);
                break;
            }
        }
    }
done:
    JS_FreeValue(ctx, got);
    JS_FreeValue(ctx, setter);
    JS_FreeValue(ctx, list);
    return ret;
}

/* ---- where the program can stop, and what names mean there ---- */

/* What the parser knew of a function that was compiled for a debugger. The functions in it hold it too: it says what their closures are. */
typedef struct JSDebugFnInfo {
    int refs;
    const JSFunctionBytecode *b;    /* the key; NULL once the function is gone */
    struct JSDebugFnInfo *parent;
    int parent_scope;               /* the scope of the parent that the function is in */
    uint32_t script_id;
    JSAtom name;
    int line, col, end_line, end_col;
    int start_line, start_col;      /* of the parameters */
    uint8_t kind;                   /* INSP_FN_* */
    bool dynamic;                   /* of the Function constructor */
    bool static_block;
    int body_scope;
    int split;                      /* the first variable that is of the body and not of the parameters, or -1: they are not told apart */
    int nscopes, nvars;
    struct InspScope { int parent, line, col, end_line, end_col; bool is_class; } *scopes;
    struct InspClosure { JSAtom name; int idx; uint8_t type; bool is_const; } *closures; /* as JSClosureVar */
    int nclosures, nargs;
    struct InspVar { JSAtom name; int scope; uint8_t var_kind; bool captured, unmade, is_const, lexical; } *vars; /* the arguments, then the variables */
    /* what a coverage report needs */
    struct JSDebugFnInfo *next_gone;
    int start, end;                 /* in the script's text; both 0 for code that has none */
    int pos;                        /* JSFunctionBytecode.script_pos */
    uint32_t calls;
    bool ran, told;                 /* since the counting started; `told`: a report of 0 and 1 had it */
    struct InspPlace *caught_calls; /* see JSFunctionDef */
    int caught_count;
    int nparts;                     /* -1: they are not counted */
    struct InspPart { int start, end; uint32_t count; bool dropped; } *parts;
} JSDebugFnInfo;

enum { INSP_FN_FUNCTION, INSP_FN_ARROW, INSP_FN_SCRIPT, INSP_FN_EVAL, INSP_FN_MODULE };

static uint32_t insp_info_slot(JSRuntime *rt, const JSFunctionBytecode *b)
{
    uint32_t i = (uint32_t)(((uint64_t)(uintptr_t)b >> 4) * 0x9E3779B97F4A7C15ull >> 32) & (rt->debug_infos.size - 1);

    while (rt->debug_infos.tab[i] != NULL && rt->debug_infos.tab[i]->b != b)
        i = (i + 1) & (rt->debug_infos.size - 1);
    return i;
}

static JSDebugFnInfo *insp_info(JSRuntime *rt, const JSFunctionBytecode *b)
{
    return rt->debug_infos.count ? rt->debug_infos.tab[insp_info_slot(rt, b)] : NULL;
}

/* The places of the classes around the evaluated code that declare the private name, the innermost one first: that of number `n`. */
static bool insp_class_of_private(JSContext *ctx, JSValueConst name, uint32_t *script, int *line, int *col, uint32_t n)
{
    const JSStackFrame *sf = ctx->rt->debug_eval != NULL ? ctx->rt->debug_eval->copy : NULL;
    const JSDebugFnInfo *f = sf != NULL ? insp_info(ctx->rt, JS_GetFunctionBytecode(sf->cur_func)) : NULL;

    for (; f != NULL && f->parent != NULL; f = f->parent) {
        const JSDebugFnInfo *p = f->parent;
        int scope, i;

        for (scope = f->parent_scope; scope > 0 && scope < p->nscopes; scope = p->scopes[scope].parent) {
            for (i = 0; i < p->nvars; i++) {
                bool same;
                JSValue v;

                if (p->vars[i].scope != scope || p->vars[i].var_kind < JS_VAR_PRIVATE_FIELD || p->vars[i].var_kind > JS_VAR_PRIVATE_GETTER_SETTER)
                    continue;
                v = JS_AtomToString(ctx, p->vars[i].name);
                same = js_strict_eq(ctx, v, name);
                JS_FreeValue(ctx, v);
                if (same) {
                    if (n-- == 0) {
                        *script = p->script_id;
                        *line = p->scopes[scope].line;
                        *col = p->scopes[scope].col;
                        return true;
                    }
                    break;
                }
            }
        }
    }
    return false;
}

/* The name of a function of which only the code is known, or JS_ATOM_NULL. */
static JSAtom insp_code_name(JSRuntime *rt, const JSFunctionBytecode *b)
{
    const JSDebugFnInfo *f = b->func_name == JS_ATOM_NULL ? insp_info(rt, b) : NULL;

    return f != NULL ? f->name : b->func_name;
}

/* Where V8 says that a function is, which is at its parameters. Unchanged if that is not known. */
static void insp_code_place(JSRuntime *rt, const JSFunctionBytecode *b, int *line, int *col)
{
    const JSDebugFnInfo *f = insp_info(rt, b);

    if (f != NULL && f->start_line != 0) {
        *line = f->start_line;
        *col = f->start_col;
    }
}

static bool insp_info_add(JSRuntime *rt, JSDebugFnInfo *f)
{
    if ((rt->debug_infos.count + 1) * 4 > rt->debug_infos.size * 3) {
        JSDebugFnInfo **old = rt->debug_infos.tab;
        const uint32_t n = rt->debug_infos.size;
        JSDebugFnInfo **tab = insp_calloc(n ? n * 2 : 64, sizeof(*tab));

        if (tab == NULL)
            return false;
        rt->debug_infos.tab = tab;
        rt->debug_infos.size = n ? n * 2 : 64;
        for (uint32_t i = 0; i < n; i++)
            if (old[i] != NULL)
                tab[insp_info_slot(rt, old[i]->b)] = old[i];
        insp_free(old);
    }
    rt->debug_infos.tab[insp_info_slot(rt, f->b)] = f;
    rt->debug_infos.count++;
    return true;
}

static void insp_info_unref(JSRuntime *rt, JSDebugFnInfo *f)
{
    while (f != NULL && --f->refs == 0) {
        JSDebugFnInfo *up = f->parent;

        for (int i = 0; i < f->nvars; i++)
            JS_FreeAtomRT(rt, f->vars[i].name);
        JS_FreeAtomRT(rt, f->name);
        insp_free(f->vars);
        insp_free(f->scopes);
        insp_free(f->parts);
        insp_free(f->caught_calls);
        for (int i = 0; i < f->nclosures; i++)
            JS_FreeAtomRT(rt, f->closures[i].name);
        insp_free(f->closures);
        insp_free(f);
        f = up;
    }
}

static void js_debug_drop_scopes(JSRuntime *rt, const JSFunctionBytecode *b)
{
    uint32_t i = insp_info_slot(rt, b), j;
    const uint32_t mask = rt->debug_infos.size - 1;
    JSDebugFnInfo *f = rt->debug_infos.tab[i];

    if (f == NULL)
        return;
    /* those behind it move up, if they were pushed past this place */
    for (j = (i + 1) & mask; rt->debug_infos.tab[j] != NULL; j = (j + 1) & mask) {
        const uint32_t home = (uint32_t)(((uint64_t)(uintptr_t)rt->debug_infos.tab[j]->b >> 4) * 0x9E3779B97F4A7C15ull >> 32) & mask;

        if (((j - home) & mask) >= ((j - i) & mask)) {
            rt->debug_infos.tab[i] = rt->debug_infos.tab[j];
            i = j;
        }
    }
    rt->debug_infos.tab[i] = NULL;
    if (--rt->debug_infos.count == 0) {
        insp_free(rt->debug_infos.tab);
        rt->debug_infos.tab = NULL;
        rt->debug_infos.size = 0;
    }
    f->b = NULL;
    if (rt->debug_coverage != 0) {
        f->next_gone = rt->debug_gone;
        rt->debug_gone = f;
        return;
    }
    insp_info_unref(rt, f);
}

/* ---- coverage ---- */

/* Which UTF-16 unit is at a place of the text that is compiled. */
static void js_debug_begin_text(JSRuntime *rt, const char *text, size_t len)
{
    const uint8_t *p = (const uint8_t *)text;
    uint32_t n = 0;
    size_t i;

    rt->debug_text.text = p;
    rt->debug_text.len = len;
    for (i = 0; i < len && p[i] < 0x80; i++)
        continue;
    if (i == len)
        return;
    rt->debug_text.units = insp_malloc((len / 64 + 1) * sizeof(uint32_t));
    if (rt->debug_text.units == NULL)
        return;
    for (i = 0; i < len; i++) {
        if (i % 64 == 0)
            rt->debug_text.units[i / 64] = n;
        n += ((p[i] & 0xC0) != 0x80) + (p[i] >= 0xF0);
    }
    if (len % 64 == 0)
        rt->debug_text.units[len / 64] = n;
}

static int insp_text_unit(const JSRuntime *rt, size_t at)
{
    const uint8_t *p = rt->debug_text.text;
    uint32_t n;

    at = at > rt->debug_text.skip ? at - rt->debug_text.skip : 0;
    if (at > rt->debug_text.len)
        at = rt->debug_text.len;
    if (rt->debug_text.units == NULL)
        return (int)at;
    n = rt->debug_text.units[at / 64];
    for (size_t i = at / 64 * 64; i < at; i++)
        n += ((p[i] & 0xC0) != 0x80) + (p[i] >= 0xF0);
    return (int)n;
}

typedef struct InspRest { int start, order, slot; } InspRest;

static int insp_cmp_rest(const void *a, const void *b)
{
    const InspRest *x = a, *y = b;

    return x->start != y->start ? (x->start < y->start ? -1 : 1) : (x->order > y->order) - (x->order < y->order);
}

/* Takes over what the parser found: where the function is in its text, and its parts. */
static void insp_keep_parts(JSRuntime *rt, const JSFunctionDef *fd, JSDebugFnInfo *f)
{
    InspRest *rest;
    int n = 0;

    f->nparts = -1;
    if (rt->debug_text.text == NULL)
        return;
    if (fd->is_eval) {
        /* the function in a wrapper stands for the whole text, and the code around it for nothing */
        f->end = rt->debug_text.skip ? 0 : insp_text_unit(rt, rt->debug_text.len);
    } else if (fd->no_text) {
        f->end = 0; /* it is not reported */
    } else if (fd->own_text != NULL) {
        f->start = insp_text_unit(rt, fd->own_text - (rt->debug_text.text - rt->debug_text.skip));
        f->end = insp_text_unit(rt, fd->own_end - (rt->debug_text.text - rt->debug_text.skip));
    } else if (fd->source != NULL) {
        f->start = insp_text_unit(rt, (const uint8_t *)fd->source - (rt->debug_text.text - rt->debug_text.skip));
        f->end = insp_text_unit(rt, (const uint8_t *)fd->source - (rt->debug_text.text - rt->debug_text.skip) + fd->source_len);
    }
    if (rt->debug_coverage < 2 || fd->cover_full)
        return;
    f->parts = insp_calloc(fd->cover_count + 1, sizeof(*f->parts));
    rest = insp_calloc(fd->cover_count + 1, sizeof(*rest));
    if (f->parts != NULL && rest != NULL) {
        f->nparts = fd->cover_count;
        for (int i = 0; i < fd->cover_count; i++) {
            const JSCoverSlot *c = &fd->cover[i];

            f->parts[i] = (struct InspPart){ insp_text_unit(rt, c->start), c->end < 0 ? -1 : insp_text_unit(rt, c->end), 0, c->dropped };
            if (c->end < 0) /* also one that is dropped: what is in it goes on nowhere else */
                rest[n++] = (InspRest){ c->start, c->order, i };
        }
        qsort(rest, n, sizeof(*rest), insp_cmp_rest);
        for (int i = 1; i < n; i++)
            if (rest[i].start == rest[i - 1].start)
                f->parts[rest[i].slot].dropped = true;
    }
    insp_free(rest);
}

/* A mark in the code that is no plain stop: counts what it is for and returns -1, or the JS_DEBUG_TRACE_* flags of a stop. */
static int js_debug_mark(JSContext *ctx, const JSFunctionBytecode *b, int kind)
{
    JSRuntime *rt = ctx->rt;
    JSDebugFnInfo *f;
    int n;

    if (kind == JS_MARK_SUSPEND)
        return JS_DEBUG_TRACE_SUSPEND;
    if (kind == JS_MARK_TURN)
        return 0;
    if (kind == JS_DEBUG_TRACE_RETURN || kind == JS_DEBUG_TRACE_CALL)
        return kind;
    if (kind == JS_MARK_FAR)
        rt->debug_far += JS_MARK_COUNTERS;
    if (kind < JS_LOOP_HEAD_KIND || !b->has_stops)
        return -1;
    n = kind - JS_LOOP_HEAD_KIND + rt->debug_far;
    rt->debug_far = 0;
    f = insp_info(rt, b);
    if (f == NULL)
        return -1;
    if (n == 0) {
        f->calls++;
        f->ran = true;
    } else if (n <= f->nparts) {
        f->parts[n - 1].count++;
    }
    return -1;
}

static void js_debug_forget_counts(JSRuntime *rt)
{
    JSDebugFnInfo *f = rt->debug_gone;

    rt->debug_gone = NULL;
    while (f != NULL) {
        JSDebugFnInfo *next = f->next_gone;

        insp_info_unref(rt, f);
        f = next;
    }
    rt->debug_coverage = 0;
}

static void insp_zero_counts(JSDebugFnInfo *f)
{
    f->calls = 0;
    for (int i = 0; i < f->nparts; i++)
        f->parts[i].count = 0;
}

void JS_SetDebugCoverage(JSContext *ctx, int mode)
{
    JSRuntime *rt = ctx->rt;
    const int was = rt->debug_coverage;

    if (mode == 0)
        js_debug_forget_counts(rt);
    for (uint32_t i = 0; i < rt->debug_infos.size; i++) {
        JSDebugFnInfo *f = rt->debug_infos.tab[i];

        if (f == NULL)
            continue;
        if (mode == 0) {
            insp_free(f->parts);
            f->parts = NULL;
            f->nparts = -1;
        } else if (was == 0) {
            insp_zero_counts(f);
            f->ran = f->told = false;
        }
    }
    rt->debug_coverage = mode;
}

/* The passes that make what was counted into what is told, as V8 has them. A list is sorted by the start, longer ranges first, so that a range
   comes after the one it is in. */
typedef struct JSDebugCoverageRange InspRange;

static int insp_cmp_ranges(const void *a, const void *b)
{
    const InspRange *x = a, *y = b;

    if (x->start != y->start)
        return x->start < y->start ? -1 : 1;
    return x->end > y->end ? -1 : x->end < y->end;
}

enum { INSP_CLOSE, INSP_CONSECUTIVE, INSP_NESTED, INSP_UNCOVERED };

/* One pass. `r[0]` is the function; `up` has room for the ranges around the present one. Returns how many are left. */
static int insp_range_pass(InspRange *r, int n, int *up, int pass)
{
    int depth = 1, out = 1;

    up[0] = 0;
    for (int i = 1; i < n; i++) {
        InspRange k = r[i];
        bool drop = false;

        while (depth > 1 && r[up[depth - 1]].end <= k.start)
            depth--;
        const InspRange *in = &r[up[depth - 1]];
        InspRange *next = i + 1 < n && r[i + 1].start < in->end ? &r[i + 1] : NULL;

        switch (pass) {
        case INSP_CLOSE:
            if (k.start >= r[0].end)
                drop = true;
            else if (k.end < 0)
                k.end = next != NULL ? next->start : depth == 1 ? in->end - 1 : in->end; /* a closing brace always looks run */
            break;
        case INSP_CONSECUTIVE:
            if (next != NULL && next->start == k.end && next->count == k.count) {
                next->start = k.start;
                drop = true;
            }
            break;
        case INSP_NESTED:
            drop = in->count == k.count;
            break;
        default:
            drop = in->count == 0 && k.count == 0;
            break;
        }
        if (!drop) {
            r[out] = k;
            up[depth++] = out++;
        }
    }
    return out;
}

static InspRange *insp_ranges(const JSDebugFnInfo *f, uint32_t count, bool binary, int *pn)
{
    InspRange *r = insp_malloc((f->nparts + 1) * sizeof(*r));
    int *up = insp_malloc((f->nparts + 2) * sizeof(*up));
    int n = 1, m;

    if (r == NULL || up == NULL) {
        insp_free(r);
        insp_free(up);
        return NULL;
    }
    r[0] = (InspRange){ f->start, f->end, count };
    for (int i = 0; i < f->nparts; i++)
        if (!f->parts[i].dropped)
            r[n++] = (InspRange){ f->parts[i].start, f->parts[i].end, binary ? f->parts[i].count > 0 : f->parts[i].count };
    qsort(r + 1, n - 1, sizeof(*r), insp_cmp_ranges);
    /* a place where another range starts would grow into what follows that one */
    for (int i = m = 1; i < n; i++)
        if (i == 1 || r[i].end >= 0 || r[i].start != r[m - 1].start)
            r[m++] = r[i];
    n = insp_range_pass(r, m, up, INSP_CLOSE);
    n = insp_range_pass(r, n, up, INSP_CONSECUTIVE);
    qsort(r + 1, n - 1, sizeof(*r), insp_cmp_ranges);
    for (int i = m = 1; i < n; i++) {
        if (i + 1 < n && r[i].start == r[i + 1].start && r[i].end == r[i + 1].end) {
            if (r[i].count > r[i + 1].count)
                r[i + 1].count = r[i].count;
        } else {
            r[m++] = r[i];
        }
    }
    n = insp_range_pass(r, m, up, INSP_NESTED);
    n = insp_range_pass(r, n, up, INSP_CONSECUTIVE);
    n = insp_range_pass(r, n, up, INSP_UNCOVERED);
    for (int i = m = 1; i < n; i++)
        if (r[i].start != r[i].end)
            r[m++] = r[i];
    insp_free(up);
    *pn = m;
    return r;
}

static int insp_cmp_infos(const void *a, const void *b)
{
    const JSDebugFnInfo *x = *(JSDebugFnInfo *const *)a, *y = *(JSDebugFnInfo *const *)b;

    if (x->script_id != y->script_id)
        return x->script_id < y->script_id ? -1 : 1;
    if (x->start != y->start)
        return x->start < y->start ? -1 : 1;
    if (x->end != y->end)
        return x->end > y->end ? -1 : 1;
    if ((x->kind >= INSP_FN_SCRIPT) != (y->kind >= INSP_FN_SCRIPT))
        return x->kind >= INSP_FN_SCRIPT ? -1 : 1;
    return x->calls != y->calls ? (x->calls > y->calls ? -1 : 1) : 0;
}

#if QJS_EMBED
static JSAtom js_inferred_name_in(JSContext *ctx, uint32_t script_id, int pos);
#endif

int JS_GetDebugCoverage(JSContext *ctx, JSDebugCoverage **pfunctions, int flags)
{
    JSRuntime *rt = ctx->rt;
    const bool binary = (flags & JS_DEBUG_COVERAGE_BINARY) != 0;
    JSDebugFnInfo *f, **list;
    JSDebugCoverage *all;
    int n = 0, m = 0, depth = 0, *up;

    *pfunctions = NULL;
    for (f = rt->debug_gone; f != NULL; f = f->next_gone)
        n++;
    n += rt->debug_infos.count;
    list = insp_malloc((n + 1) * sizeof(*list));
    up = insp_malloc((n + 1) * sizeof(*up));
    all = js_mallocz(ctx, (n + 1) * sizeof(*all));
    if (list == NULL || up == NULL || all == NULL)
        goto fail;
    n = 0;
    for (f = rt->debug_gone; f != NULL; f = f->next_gone)
        list[n++] = f;
    for (uint32_t i = 0; i < rt->debug_infos.size; i++)
        if (rt->debug_infos.tab[i] != NULL)
            list[n++] = rt->debug_infos.tab[i];
    qsort(list, n, sizeof(*list), insp_cmp_infos);
    for (int i = 0; i < n; i++) {
        const bool parts = (flags & JS_DEBUG_COVERAGE_PARTS) && list[i]->nparts >= 0 && list[i]->ran;
        JSDebugCoverage *c = &all[m];

        f = list[i];
        if (f->start >= f->end)
            continue;
        while (depth > 0 && (all[up[depth - 1]].script != f->script_id || all[up[depth - 1]].end <= f->start))
            depth--;
        c->script = f->script_id;
        c->start = f->start;
        c->end = f->end;
        c->count = !binary ? f->calls : parts || !f->told ? f->calls > 0 : 0;
        if (parts) {
            c->ranges = insp_ranges(f, c->count, binary, &c->nranges);
            if (c->ranges == NULL)
                goto fail;
        }
        if (binary && (flags & JS_DEBUG_COVERAGE_RESET) && f->calls > 0)
            f->told = true;
        /* what is in a function that did not run did not run either */
        if (c->count == 0 && c->nranges < 2 && (depth == 0 || all[up[depth - 1]].count == 0)) {
            insp_free(c->ranges);
            memset(c, 0, sizeof(*c));
            continue;
        }
        c->name = JS_DupAtom(ctx, f->name);
#if QJS_EMBED
        if ((c->name == JS_ATOM_NULL || c->name == JS_ATOM_empty_string) && f->kind < INSP_FN_SCRIPT && f->pos >= 0)
            c->name = JS_DupAtom(ctx, js_inferred_name_in(ctx, f->script_id, f->pos));
#endif
        up[depth++] = m++;
    }
    if (flags & JS_DEBUG_COVERAGE_RESET) {
        const int mode = rt->debug_coverage;

        for (int i = 0; i < n; i++)
            insp_zero_counts(list[i]);
        js_debug_forget_counts(rt);
        rt->debug_coverage = mode;
    }
    insp_free(list);
    insp_free(up);
    *pfunctions = all;
    return m;
 fail:
    insp_free(list);
    insp_free(up);
    if (all != NULL)
        JS_FreeDebugCoverage(ctx, all, m);
    return -1;
}

void JS_FreeDebugCoverage(JSContext *ctx, JSDebugCoverage *functions, int count)
{
    for (int i = 0; functions != NULL && i < count; i++) {
        JS_FreeAtom(ctx, functions[i].name);
        insp_free(functions[i].ranges);
    }
    js_free(ctx, functions);
}

static bool js_debug_is_static_block(JSRuntime *rt, const JSFunctionBytecode *b)
{
    const JSDebugFnInfo *f = b != NULL ? insp_info(rt, b) : NULL;

    return f != NULL && f->static_block;
}

/* The name of the class that `fd` is the constructor of: the only variable in the scope of the class. */
static JSAtom insp_ctor_class_name(JSRuntime *rt, const JSFunctionDef *fd)
{
    const JSFunctionDef *p = fd->parent;
    int scope = fd->parent_scope_level;

    if (p == NULL || (fd->func_type != JS_PARSE_FUNC_CLASS_CONSTRUCTOR && fd->func_type != JS_PARSE_FUNC_DERIVED_CLASS_CONSTRUCTOR))
        return JS_ATOM_NULL;
    while (scope > 0 && scope < p->scope_count && !p->scopes[scope].is_class)
        scope = p->scopes[scope].parent;
    for (int i = 0; scope > 0 && scope < p->scope_count && i < p->var_count; i++)
        if (p->vars[i].scope_level == scope && !insp_hidden(rt, p->vars[i].var_name))
            return p->vars[i].var_name;
    return JS_ATOM_NULL;
}

static void js_debug_keep_scopes(JSContext *ctx, const JSFunctionDef *fd, JSFunctionBytecode *b)
{
    JSDebugFnInfo *f = insp_calloc(1, sizeof(*f));
    int i;

    if (f == NULL)
        return;
    f->refs = 1;
    f->b = b;
    f->script_id = b->script_id;
    f->line = b->line_num;
    f->col = b->col_num;
    f->start_line = fd->start_line ? fd->start_line : b->line_num;
    f->start_col = fd->start_line ? fd->start_col : b->col_num;
    f->end_line = fd->end_line;
    f->end_col = fd->end_col;
    f->parent_scope = fd->parent_scope_level;
    f->body_scope = fd->body_scope;
    f->split = !fd->is_eval && !fd->has_simple_parameter_list ? b->arg_count + fd->param_var_count : -1;
    f->kind = fd->module ? INSP_FN_MODULE : !fd->is_eval ? (fd->func_type == JS_PARSE_FUNC_ARROW ? INSP_FN_ARROW : INSP_FN_FUNCTION) :
        fd->eval_type == JS_EVAL_TYPE_GLOBAL ? INSP_FN_SCRIPT : INSP_FN_EVAL;
    f->scopes = insp_calloc(fd->scope_count + 1, sizeof(*f->scopes));
    f->vars = insp_calloc(fd->arg_count + fd->var_count + 1, sizeof(*f->vars));
    if (f->scopes == NULL || f->vars == NULL || !insp_info_add(ctx->rt, f)) {
        insp_free(f->scopes);
        insp_free(f->vars);
        insp_free(f);
        return;
    }
    insp_keep_parts(ctx->rt, fd, f);
    if (fd->caught_count > 0 && (f->caught_calls = insp_calloc(fd->caught_count, sizeof(*f->caught_calls))) != NULL) {
        memcpy(f->caught_calls, fd->caught_calls, fd->caught_count * sizeof(*f->caught_calls));
        f->caught_count = fd->caught_count;
    }
    f->name = JS_DupAtom(ctx, b->func_name != JS_ATOM_NULL ? b->func_name : fd->debug_name != JS_ATOM_NULL ? fd->debug_name : insp_ctor_class_name(ctx->rt, fd));
    f->nscopes = fd->scope_count;
    for (i = 0; i < fd->scope_count; i++)
        f->scopes[i] = (struct InspScope){ fd->scopes[i].parent, fd->scopes[i].line, fd->scopes[i].col, fd->scopes[i].end_line,
                                           fd->scopes[i].end_col, fd->scopes[i].is_class };
    f->scopes[0].line = 0; /* everything is in it */
    for (i = 0; i < b->arg_count + b->var_count; i++) {
        const JSVarDef *vd = &b->vardefs[i];

        f->vars[f->nvars++] = (struct InspVar){ JS_DupAtom(ctx, vd->var_name), i < b->arg_count ? 0 : vd->scope_level, vd->var_kind,
                                                vd->is_captured, vd->is_unmade || (vd->scope_level > 0 && !vd->is_captured && fd->scopes[vd->scope_level].is_class), vd->is_const, vd->is_lexical };
    }
    f->nargs = b->arg_count;
    f->dynamic = fd->is_dynamic;
#if QJS_EMBED
    f->pos = fd->source && fd->script_start ? (int)(fd->source - fd->script_start) : -1;
#endif
    f->static_block = fd->func_type == JS_PARSE_FUNC_CLASS_STATIC_INIT;
    if (fd->closure_var_count > 0 && (f->closures = insp_calloc(fd->closure_var_count, sizeof(*f->closures))) != NULL)
        for (i = 0; i < fd->closure_var_count; i++) {
            const JSClosureVar *cv = &fd->closure_var[i];

            f->closures[f->nclosures++] = (struct InspClosure){ JS_DupAtom(ctx, cv->var_name), cv->var_idx, cv->closure_type, cv->is_const };
        }
    if (fd->debug_caller != NULL && (f->parent = insp_info(ctx->rt, fd->debug_caller)) != NULL) {
        f->parent->refs++;
        f->parent_scope = fd->debug_caller_scope;
    }
    for (i = 0; i < b->cpool_count; i++)
        if (JS_VALUE_GET_TAG(b->cpool[i]) == JS_TAG_FUNCTION_BYTECODE) {
            JSDebugFnInfo *child = insp_info(ctx->rt, JS_VALUE_GET_PTR(b->cpool[i]));

            if (child != NULL && child->parent == NULL) {
                child->parent = f;
                f->refs++;
            }
        }
}

/* Does the call that the frame is in get a reject handler, as `f().catch(g)` does? */
static bool js_debug_call_is_caught(JSContext *ctx, const JSDebugFrame *f, const JSFunctionBytecode *b)
{
    const JSDebugFnInfo *info = insp_info(ctx->rt, b);
    int line, col;

    if (info == NULL || info->caught_count == 0)
        return false;
    line = js_debug_frame_line(ctx, f, &col);
    for (int i = 0; i < info->caught_count; i++)
        if (info->caught_calls[i].line == line && info->caught_calls[i].col == col)
            return true;
    return false;
}

/* The next stop in the code from *pat on: its kind, or -1. */
static int insp_next_stop(JSRuntime *rt, const JSFunctionBytecode *b, int *pat, int *ppc)
{
    int at = *pat;

#if QJS_REGVM
    while (at < b->regvm_len) {
        const int op = b->regvm_code[at], n = regvm_rop_wsize(rt->regvm_rop_info, op), pc = at;

        if (n < 0)
            break;
        at += 1 + n;
        if (op == ROP_debug && b->regvm_code[pc + 1] < JS_LOOP_HEAD_KIND && b->regvm_code[pc + 1] != JS_MARK_FAR) {
            *pat = at;
            *ppc = pc;
            return b->regvm_code[pc + 1] == JS_MARK_SUSPEND ? JS_DEBUG_TRACE_SUSPEND : b->regvm_code[pc + 1];
        }
    }
#else
    while (at < b->byte_code_len) {
        const int op = b->byte_code_buf[at], n = short_opcode_info(op).size, pc = at;

        if (n == 0)
            break;
        at += n;
        if (op == OP_esc1 && b->byte_code_buf[pc + 1] != OP_ESC_GET_LOC0_LOC1 && b->byte_code_buf[pc + 1] < JS_LOOP_HEAD_KIND &&
            b->byte_code_buf[pc + 1] != JS_MARK_FAR) {
            *pat = at;
            *ppc = pc;
            return b->byte_code_buf[pc + 1] == JS_MARK_SUSPEND ? JS_DEBUG_TRACE_SUSPEND : b->byte_code_buf[pc + 1];
        }
    }
#endif
    return -1;
}

/* The positions of a function, for growing addresses. */
typedef struct InspLines {
    const uint8_t *p, *end;
    int pc, line, col;              /* what holds up to `pc` */
    int next_line, next_col;
} InspLines;

static void insp_lines_step(InspLines *l)
{
    uint32_t v;
    int32_t d;
    int r, op;

    l->line = l->next_line;
    l->col = l->next_col;
    if (l->p >= l->end)
        goto done;
    op = *l->p++;
    if (op == 0) {
        if ((r = get_leb128(&v, l->p, l->end)) < 0)
            goto done;
        l->p += r;
        l->pc += v;
        if ((r = get_sleb128(&d, l->p, l->end)) < 0)
            goto done;
        l->p += r;
        l->next_line += d;
    } else {
        op -= PC2LINE_OP_FIRST;
        l->pc += op / PC2LINE_RANGE;
        l->next_line += op % PC2LINE_RANGE + PC2LINE_BASE;
    }
    if ((r = get_sleb128(&d, l->p, l->end)) < 0)
        goto done;
    l->p += r;
    l->next_col += d;
    return;
 done:
    l->p = l->end;
    l->pc = INT32_MAX;
}

/* What a `var` of that name would be in code that a debugger evaluates in a frame of `b` */
static int js_debug_look_for_name(JSContext *ctx, const JSFunctionBytecode *b, JSAtom name)
{
    const JSDebugFnInfo *own = insp_info(ctx->rt, b), *f;
    int found = JS_DEBUG_NAME_REFUSED;
    bool shares = false;            /* a function around it has variables that others use */

    if (own == NULL || own->kind == INSP_FN_SCRIPT)
        return JS_DEBUG_NAME_FREE; /* it becomes one of the realm */
    for (f = own; f != NULL; f = f->parent)
        if (f->kind == INSP_FN_MODULE)
            return JS_DEBUG_NAME_REFUSED;
    for (f = own; f != NULL && found == JS_DEBUG_NAME_REFUSED; f = f->parent)
        for (int i = 0; i < f->nvars; i++) {
            const struct InspVar *v = &f->vars[i];

            shares |= v->captured && f->kind != INSP_FN_SCRIPT;
            if (v->name != name)
                continue;
            if (v->lexical ? f == own || v->captured : v->captured && f->split >= 0 && i < f->split)
                return JS_DEBUG_NAME_TAKEN;
            if (v->captured)
                found = name == JS_ATOM_arguments ? JS_DEBUG_NAME_TAKEN : JS_DEBUG_NAME_FREE;
        }
    return found == JS_DEBUG_NAME_REFUSED && !shares ? JS_DEBUG_NAME_FREE : found; /* without one the realm gets it */
}

static bool insp_is_dynamic(JSRuntime *rt, const JSFunctionBytecode *b)
{
    const JSDebugFnInfo *f = insp_info(rt, b);

    return f != NULL && f->dynamic;
}

static bool insp_is_eval(JSRuntime *rt, const JSFunctionBytecode *b)
{
    const JSDebugFnInfo *f = insp_info(rt, b);

    return f != NULL && f->kind == INSP_FN_EVAL;
}

static int insp_cmp_stops(const void *a, const void *b)
{
    const JSDebugStop *x = a, *y = b;

    if (x->line != y->line)
        return x->line < y->line ? -1 : 1;
    if (x->col != y->col)
        return x->col < y->col ? -1 : 1;
    if (x->first != y->first)
        return x->first ? -1 : 1;
    return x->kind - y->kind;
}

void JS_GetDebugLiveScripts(JSRuntime *rt, void (*cb)(uint32_t script, void *opaque), void *opaque)
{
    for (uint32_t k = 0; k < rt->debug_infos.size; k++) {
        const JSDebugFnInfo *f = rt->debug_infos.tab[k];

        if (f != NULL)
            cb(f->script_id, opaque);
    }
}

int JS_GetDebugStops(JSContext *ctx, uint32_t script, JSDebugStop **pstops)
{
    JSRuntime *rt = ctx->rt;
    JSDebugStop *stops = NULL;
    int n = 0, cap = 0;

    *pstops = NULL;
    for (uint32_t k = 0; k < rt->debug_infos.size; k++) {
        const JSDebugFnInfo *f = rt->debug_infos.tab[k];
        const JSFunctionBytecode *b;
        InspLines l;
        int at = 0, pc, kind;
        const int from = n;

        if (f == NULL || f->script_id != script)
            continue;
        b = f->b;
        l = (InspLines){ b->pc2line_buf, b->pc2line_buf ? b->pc2line_buf + b->pc2line_len : NULL, 0, b->line_num, b->col_num, b->line_num,
                         b->col_num };
        insp_lines_step(&l);
        while ((kind = insp_next_stop(rt, b, &at, &pc)) >= 0) {
            if (n == cap) {
                JSDebugStop *p = js_realloc(ctx, stops, (cap ? cap * 2 : 64) * sizeof(*p));

                if (p == NULL) {
                    js_free(ctx, stops);
                    return -1;
                }
                stops = p;
                cap = cap ? cap * 2 : 64;
            }
            while (l.pc <= pc)
                insp_lines_step(&l);
            if (kind == JS_DEBUG_TRACE_SUSPEND)
                continue; /* a step ends there, but no breakpoint can be set */
            stops[n] = (JSDebugStop){ l.line, l.col, kind == JS_MARK_TURN ? 0 : kind, f->start_line, f->start_col, true, f->end_line, f->end_col,
                                      kind == JS_MARK_TURN };
            /* the same place again: a call at the start of its statement, or code that is there twice */
            for (int i = n - 1; i >= from && i >= n - 64; i--)
                if (stops[i].line == l.line && stops[i].col == l.col) {
                    stops[n].first = false;
                    break;
                }
            n++;
        }
    }
    if (n > 1)
        qsort(stops, n, sizeof(*stops), insp_cmp_stops);
    *pstops = stops;
    return n;
}

static bool insp_before(int line, int col, int line2, int col2) { return line < line2 || (line == line2 && col < col2); }

/* The innermost scope that the place is in. */
static int insp_scope_at(const JSDebugFnInfo *f, int line, int col)
{
    int found = 0;

    for (int i = 1; i < f->nscopes; i++) {
        const struct InspScope *s = &f->scopes[i];

        if (insp_before(line, col, s->line, s->col) || (s->end_line != 0 && !insp_before(line, col, s->end_line, s->end_col)))
            continue;
        found = i; /* the inner ones come later */
    }
    return found;
}

static bool insp_hidden(JSRuntime *rt, JSAtom name)
{
    char buf[8];

    return name == JS_ATOM_NULL || name == JS_ATOM_this || name == JS_ATOM_new_target || insp_atom(rt, buf, sizeof(buf), name) == 0 ||
        buf[0] == '<' || buf[0] == '#' || buf[0] == '*';
}

/* What js_debug_scopes() is asked for: all, or to set a variable in one of them. */
typedef struct InspScopes {
    JSContext *ctx;
    JSDebugScope *list;
    int n, cap;
    int want;                       /* the scope to set a variable in, or -1 */
    JSAtom name;
    JSValueConst value;
    int result;
    int at, shown, around;          /* scope number `at` is scope `shown` of the function that is `around` functions out */
    int own;                        /* how many are of the frame's function */
} InspScopes;

static JSDebugScope *insp_new_scope(InspScopes *k, const char *kind, JSAtom name, JSValue object)
{
    JSDebugScope *s;

    if (JS_IsException(object))
        return NULL;
    if (k->n == k->cap) {
        s = js_realloc(k->ctx, k->list, (k->cap + 8) * sizeof(*s));
        if (s == NULL) {
            JS_FreeValue(k->ctx, object);
            return NULL;
        }
        k->list = s;
        k->cap += 8;
    }
    s = &k->list[k->n++];
    *s = (JSDebugScope){ kind, JS_DupAtom(k->ctx, name), object, 0, 0, 0, 0, 0,
                         kind[0] == 'w' || kind[0] == 'g' ? JS_DEBUG_SCOPE_AVAILABLE : JS_DEBUG_SCOPE_EMPTY };
    return s;
}

static JSValue insp_unavailable(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val; (void)argc; (void)argv;
    return JS_ThrowReferenceError(ctx, "Value is unavailable");
}

bool JS_IsDebugUnavailable(JSValueConst getter)
{
    return JS_VALUE_GET_TAG(getter) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(getter)->class_id == JS_CLASS_C_FUNCTION &&
        JS_VALUE_GET_OBJ(getter)->u.cfunc.c_function.generic == insp_unavailable;
}

/* A variable of the scope that was made last. */
static int insp_scope_var(InspScopes *k, JSAtom name, JSValue *slot, bool is_const)
{
    JSContext *ctx = k->ctx;

    if (k->want >= 0) {
        if (k->n - 1 != k->want || name != k->name || k->result != -1)
            return 0;
        k->result = is_const || slot == NULL || JS_IsUninitialized(*slot) ? -2 : 0;
        if (k->result == 0)
            set_value(ctx, slot, js_dup(k->value));
        return 0;
    }
    if (slot != NULL && JS_IsUninitialized(*slot)) {
        JSValue getter = JS_NewCFunction(ctx, insp_unavailable, "", 0);

        if (k->list[k->n - 1].variables == JS_DEBUG_SCOPE_EMPTY)
            k->list[k->n - 1].variables = JS_DEBUG_SCOPE_UNAVAILABLE;
        return JS_IsException(getter) ? -1 : JS_DefinePropertyGetSet(ctx, k->list[k->n - 1].object, name, getter, JS_UNDEFINED, JS_PROP_C_W_E);
    }
    k->list[k->n - 1].variables = JS_DEBUG_SCOPE_AVAILABLE;
    return JS_DefinePropertyValue(ctx, k->list[k->n - 1].object, name, slot == NULL ? JS_UNDEFINED : js_dup(*slot), JS_PROP_C_W_E);
}

/* The scopes are told as V8 has them. What is declared outside of every block of the function is in one scope, number 0, with the arguments.
   A function whose parameters are more than names has the variables of its body in a scope of their own, number `nscopes`. */
static int insp_shown_scope(const JSDebugFnInfo *f, int scope)
{
    if (scope == 0 || scope == f->body_scope)
        return f->split >= 0 ? f->nscopes : 0;
    return scope == ARG_SCOPE_INDEX && f->split >= 0 ? 0 : scope;
}

static int insp_var_scope(const JSDebugFnInfo *f, int i)
{
    const int scope = f->vars[i].scope;

    if ((scope == 0 && i < f->split) || (f->split >= 0 && (f->vars[i].name == JS_ATOM_arguments || f->vars[i].name == JS_ATOM__arg_var_)))
        return 0;
    return insp_shown_scope(f, scope);
}

/* The next one out, or -1. */
static int insp_outer_scope(const JSDebugFnInfo *f, int shown)
{
    return shown == 0 ? -1 : shown == f->nscopes || f->scopes[shown].parent < 0 ? 0 : insp_shown_scope(f, f->scopes[shown].parent);
}

static const char *insp_scope_kind(const JSDebugFnInfo *f, int shown)
{
    if (shown == 0)
        return f->kind == INSP_FN_MODULE ? "module" : f->kind == INSP_FN_EVAL ? "eval" : f->kind == INSP_FN_SCRIPT ? "block" : "closure";
    for (int i = 0; i < f->nvars; i++)
        if (insp_var_scope(f, i) == shown) {
            if (f->vars[i].name == JS_ATOM__with_)
                return "with";
            if (f->vars[i].var_kind == JS_VAR_CATCH)
                return "catch";
        }
    return "block";
}

static void insp_put_place(InspScopes *k, const JSDebugFnInfo *f, int shown)
{
    JSDebugScope *s = &k->list[k->n - 1];

    s->script = f->script_id;
    if (shown == 0) {
        s->line = f->start_line;
        s->col = f->start_col;
        s->end_line = f->end_line;
        s->end_col = f->end_line ? f->end_col + 1 : 0;
    } else {
        const struct InspScope *p = &f->scopes[shown == f->nscopes ? f->body_scope : shown];

        s->line = p->line;
        s->col = p->col;
        s->end_line = p->end_line;
        s->end_col = p->end_col;
    }
}

/* The object that a direct eval declares variables in. */
static bool insp_is_var_object(JSAtom name) { return name == JS_ATOM__var_ || name == JS_ATOM__arg_var_; }

static int insp_put_var_object(InspScopes *k, const JSValue *slot)
{
    JSContext *ctx = k->ctx;
    JSPropertyEnum *names;
    uint32_t n;
    int r = 0;

    if (slot == NULL || !JS_IsObject(*slot))
        return 0;
    if (JS_GetOwnPropertyNames(ctx, &names, &n, *slot, JS_GPN_STRING_MASK) < 0)
        return -1;
    for (uint32_t i = 0; i < n && r >= 0; i++) {
        if (k->want >= 0) {
            if (k->n - 1 == k->want && names[i].atom == k->name && k->result == -1)
                r = k->result = JS_SetProperty(ctx, *slot, k->name, js_dup(k->value)) < 0 ? -1 : 0;
        } else {
            JSValue v = JS_GetProperty(ctx, *slot, names[i].atom);

            k->list[k->n - 1].variables = JS_DEBUG_SCOPE_AVAILABLE;
            r = JS_IsException(v) ? -1 : JS_DefinePropertyValue(ctx, k->list[k->n - 1].object, names[i].atom, v, JS_PROP_C_W_E);
        }
    }
    JS_FreePropertyEnum(ctx, names, n);
    return r < 0 ? -1 : 0;
}

static bool insp_has_vars(const JSValue *slot)
{
    if (slot == NULL || !JS_IsObject(*slot))
        return false;
    for (int i = 0; i < JS_VALUE_GET_OBJ(*slot)->shape->prop_count; i++)
        if (get_shape_prop(JS_VALUE_GET_OBJ(*slot)->shape)[i].atom != JS_ATOM_NULL)
            return true;
    return false;
}

static int insp_module_vars(InspScopes *k, const JSDebugFnInfo *f, JSVarRef **refs, const int *up, const int *var, int n, int level);

/* The scope of a class with a name is there also if nothing uses the name. */
static bool insp_is_class_scope(const JSDebugFnInfo *f, int scope)
{
    return scope > 0 && scope < f->nscopes && f->scopes[scope].is_class;
}

/* The scopes of the frame itself, from `scope` out. */
static int insp_frame_scopes(InspScopes *k, const JSDebugFnInfo *f, const JSFunctionBytecode *b, JSValue *args, int nargs, JSValue *vars, int nvars,
                             int scope, JSVarRef **refs)
{
    JSContext *ctx = k->ctx;

    for (scope = insp_shown_scope(f, scope); scope >= 0; scope = insp_outer_scope(f, scope)) {
        const char *kind = insp_scope_kind(f, scope);
        bool made = insp_is_class_scope(f, scope);

        if (k->n <= k->at)
            k->shown = scope, k->around = 0;
        if (scope == 0 && f->kind <= INSP_FN_ARROW)
            kind = "local";
        if (scope == 0 && f->kind == INSP_FN_MODULE) {
            const int n = refs != NULL ? f->nclosures : 0;
            int *own = insp_calloc(n + 1, 2 * sizeof(int));

            for (int i = 0; own != NULL && i < n; i++)
                own[n + 1 + i] = -1 - i;
            if (own == NULL || insp_new_scope(k, kind, f->name, JS_NewObjectProto(ctx, JS_NULL)) == NULL) {
                insp_free(own);
                return -1;
            }
            insp_put_place(k, f, scope);
            const int r = insp_module_vars(k, f, refs, own, own + n + 1, n, 0);

            insp_free(own);
            if (r < 0)
                return -1;
            continue;
        }
        for (int pass = 0; pass < 2; pass++) {
            if (pass == 0 && kind[0] == 'l')
                continue;
            if (pass == 1 && !made && kind[0] != 'l')
                break;
            if (pass == 1) {
                if (insp_new_scope(k, kind, f->name, JS_NewObjectProto(ctx, JS_NULL)) == NULL)
                    return -1;
                insp_put_place(k, f, scope);
            }
            for (int j = 0; j < 2 * f->nvars; j++) {
                const int i = j % f->nvars;     /* those that code of eval made come last */
                const bool arg = i < b->arg_count;
                const int at = arg ? i : i - b->arg_count;
                JSValue *slot = arg ? (at < nargs ? &args[at] : NULL) : at < nvars ? &vars[at] : NULL;

                if (insp_var_scope(f, i) != scope || insp_is_var_object(f->vars[i].name) != (j >= f->nvars))
                    continue;
                if (kind[0] == 'w') {
                    if (f->vars[i].name != JS_ATOM__with_ || slot == NULL || !JS_IsObject(*slot))
                        continue; /* it is evaluated right now */
                    if (insp_new_scope(k, kind, f->name, js_dup(*slot)) == NULL)
                        return -1;
                    insp_put_place(k, f, scope);
                    break;
                }
                if (insp_is_var_object(f->vars[i].name)) {
                    if (pass == 0)
                        made |= insp_has_vars(slot);
                    else if (insp_put_var_object(k, slot) < 0)
                        return -1;
                    continue;
                }
                if (insp_hidden(ctx->rt, f->vars[i].name) || f->vars[i].unmade)
                    continue;
                made = true;
                if (pass == 1 && insp_scope_var(k, f->vars[i].name, slot, b->vardefs[i].is_const) < 0)
                    return -1;
            }
        }
    }
    return 0;
}

/* Which variable of which function around it number `i` of the closure's variables is: `*up` functions out, `*var` in the list of that one, or a
   variable of the module, as -1 less its number among the module's own. False if that is not known. */
static bool insp_outer_var(const JSDebugFnInfo *f, int i, int *up, int *var)
{
    *up = 0;
    for (;;) {
        if (f == NULL || i >= f->nclosures)
            return false;
        const struct InspClosure *c = &f->closures[i];

        if (c->type == JS_CLOSURE_MODULE_DECL || c->type == JS_CLOSURE_MODULE_IMPORT) {
            *var = -1 - i;
            return true;
        }
        f = f->parent;
        ++*up;
        i = c->idx;
        if (c->type == JS_CLOSURE_REF)
            continue;
        if (f == NULL || (c->type != JS_CLOSURE_ARG && c->type != JS_CLOSURE_LOCAL))
            return false;
        *var = c->type == JS_CLOSURE_ARG ? i : f->nargs + i;
        return true;
    }
}

/* The variables of the module that `f` is, which its functions and it itself have as closure variables. */
static int insp_module_vars(InspScopes *k, const JSDebugFnInfo *f, JSVarRef **refs, const int *up, const int *var, int n, int level)
{
    for (int i = 0; i < f->nclosures; i++) {
        const struct InspClosure *c = &f->closures[i];
        JSValue none = JS_UNINITIALIZED, *slot = &none;

        if ((c->type != JS_CLOSURE_MODULE_DECL && c->type != JS_CLOSURE_MODULE_IMPORT) || insp_hidden(k->ctx->rt, c->name))
            continue;
        for (int j = 0; j < n; j++)
            if (up[j] == level && var[j] == -1 - i && refs[j] != NULL)
                slot = refs[j]->pvalue;
        if (insp_scope_var(k, c->name, slot, c->is_const) < 0)
            return -1;
    }
    return 0;
}

/* The scopes around a function: those of the functions it is in. What no function has captured is not there any more, or cannot be reached. */
static int insp_closure_scopes(InspScopes *k, const JSDebugFnInfo *f, const JSFunctionBytecode *b, JSVarRef **refs)
{
    JSContext *ctx = k->ctx;
    const int n = refs != NULL ? b->closure_var_count : 0;
    int scope = f->parent_scope, level = 1, r = -1;
    int *up = insp_malloc((n + 1) * 2 * sizeof(*up)), *var = up + n + 1;
    JSValue none = JS_UNINITIALIZED;

    if (up == NULL)
        return 0;
    for (int i = 0; i < n; i++)
        if (!insp_outer_var(f, i, &up[i], &var[i]))
            up[i] = -1;
    for (f = f->parent; f != NULL; scope = f->parent_scope, f = f->parent, level++) {
        JSAtom name = JS_ATOM_NULL;

        for (int i = 0; i < f->nvars; i++)
            if (f->vars[i].captured && insp_var_scope(f, i) == 0)
                name = f->name;
        for (scope = insp_shown_scope(f, scope); scope >= 0; scope = insp_outer_scope(f, scope)) {
            const char *kind = scope == 0 && f->kind == INSP_FN_EVAL ? "closure" : insp_scope_kind(f, scope);

            if (k->n <= k->at)
                k->shown = scope, k->around = level;
            bool made = scope == 0 ? f->kind != INSP_FN_SCRIPT && f->kind != INSP_FN_EVAL : insp_is_class_scope(f, scope);

            for (int pass = 0; pass < 2; pass++) {
                if (pass == 1) {
                    if (!made)
                        break;
                    if (insp_new_scope(k, kind, name, JS_NewObjectProto(ctx, JS_NULL)) == NULL)
                        goto done;
                    if (kind[0] == 'w')
                        k->list[k->n - 1].variables = JS_DEBUG_SCOPE_UNAVAILABLE;
                    insp_put_place(k, f, scope);
                }
                for (int at = 0; at < 2 * f->nvars; at++) {
                    const int i = at % f->nvars;
                    JSValue *slot = &none;
                    const JSAtom v = f->vars[i].name;

                    if (insp_var_scope(f, i) != scope || f->vars[i].unmade || insp_is_var_object(v) != (at >= f->nvars))
                        continue;
                    for (int j = 0; j < n && f->vars[i].captured; j++)
                        if (up[j] == level && var[j] == i && refs[j] != NULL) {
                            slot = refs[j]->pvalue;
                            break;
                        }
                    if (kind[0] == 'w') {
                        if (v != JS_ATOM__with_)
                            continue;
                        made = true;
                        if (pass == 1 && JS_IsObject(*slot)) {
                            JS_FreeValue(ctx, k->list[k->n - 1].object);
                            k->list[k->n - 1].object = js_dup(*slot);
                            k->list[k->n - 1].variables = JS_DEBUG_SCOPE_AVAILABLE;
                        }
                    } else if (insp_is_var_object(v)) {
                        made |= insp_has_vars(slot);
                        if (pass == 1 && insp_put_var_object(k, slot) < 0)
                            goto done;
                    } else if (!insp_hidden(ctx->rt, v)) {
                        made = true;
                        if (pass == 1 && insp_scope_var(k, v, slot, f->vars[i].is_const) < 0)
                            goto done;
                    }
                }
            }
            if (scope == 0 && f->kind == INSP_FN_MODULE && insp_module_vars(k, f, refs, up, var, n, level) < 0)
                goto done;
        }
    }
    r = 0;
 done:
    insp_free(up);
    return r;
}

static int insp_global_scopes(InspScopes *k)
{
    JSContext *ctx = k->ctx;
    JSObject *p = JS_VALUE_GET_OBJ(ctx->global_var_obj);
    bool made = false;

    for (int i = 0; i < p->shape->prop_count; i++) {
        const JSShapeProperty *prs = &get_shape_prop(p->shape)[i];

        if (prs->atom == JS_ATOM_NULL || (prs->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || insp_hidden(ctx->rt, prs->atom))
            continue;
        if (!made && insp_new_scope(k, "script", JS_ATOM_NULL, JS_NewObjectProto(ctx, JS_NULL)) == NULL)
            return -1;
        made = true;
        if (insp_scope_var(k, prs->atom, &p->prop[i].u.value, !(prs->flags & JS_PROP_WRITABLE)) < 0)
            return -1;
    }
    return insp_new_scope(k, "global", JS_ATOM_NULL, js_dup(ctx->global_obj)) == NULL ? -1 : 0;
}

static int js_debug_scopes(InspScopes *k, int level, JSValueConst func)
{
    JSContext *ctx = k->ctx;
    JSRuntime *rt = ctx->rt;
    int r = 0;

    if (level < 0) {
        JSObject *p = JS_VALUE_GET_TAG(func) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(func) : NULL;
        JSAsyncFunctionState *gen = p != NULL ? insp_generator(p) : NULL;
        JSFunctionBytecode *b;
        JSDebugFnInfo *f;

        if (gen != NULL && JS_VALUE_GET_TAG(gen->frame.cur_func) == JS_TAG_OBJECT) {
            JSStackFrame *sf = &gen->frame;
            uint32_t script;
            int line, col;

            p = JS_VALUE_GET_OBJ(sf->cur_func);
            b = insp_code_of(p);
            f = b != NULL ? insp_info(rt, b) : NULL;
            if (f != NULL && JS_GetDebugLocation(ctx, func, &script, &line, &col))
                r = insp_frame_scopes(k, f, b, sf->arg_buf, max_int(sf->arg_count, b->arg_count), sf->var_buf, b->var_count,
                                      insp_scope_at(f, line, col), p->u.func.var_refs);
        } else {
            b = p != NULL ? insp_code_of(p) : NULL;
            f = b != NULL ? insp_info(rt, b) : NULL;
        }
        if (b == NULL)
            return 0;
        if (r == 0 && f != NULL)
            r = insp_closure_scopes(k, f, b, p->u.func.var_refs);
    } else {
        JSStackFrame scratch, *sf;
        JSDebugFrame fr;
        JSFunctionBytecode *b;
        JSDebugFnInfo *f;

        sf = js_debug_open_frame(ctx, level, &scratch, &fr);
        if (sf == NULL)
            return 0;
        b = js_debug_frame_fn(&fr);
        f = b != NULL ? insp_info(rt, b) : NULL;
        if (f != NULL) {
            int col, line = js_debug_frame_line(ctx, &fr, &col);

            if (!fr.copies && js_debug_make_arguments(ctx, b, sf, fr.at.light ? regvm_light_var_bound(b) : b->var_count) < 0) {
                js_debug_close_frame(ctx, &fr);
                return -1;
            }

            r = insp_frame_scopes(k, f, b, sf->arg_buf, max_int(sf->arg_count, b->arg_count), sf->var_buf, fr.copies || !fr.at.light ?
                                  b->var_count : regvm_light_var_bound(b), insp_scope_at(f, line, col),
                                  JS_VALUE_GET_TAG(sf->cur_func) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(sf->cur_func)->u.func.var_refs : NULL);
            k->own = k->n;
            if (r == 0 && JS_VALUE_GET_TAG(sf->cur_func) == JS_TAG_OBJECT)
                r = insp_closure_scopes(k, f, b, JS_VALUE_GET_OBJ(sf->cur_func)->u.func.var_refs);
        } else if (b != NULL && k->want < 0) {
            /* nothing is known of its blocks */
            JSDebugLocalVar *vars = NULL;
            int n = 0;

            if (js_debug_locals(ctx, sf, &fr, &vars, &n) < 0 || insp_new_scope(k, "local", b->func_name, JS_NewObjectProto(ctx, JS_NULL)) == NULL)
                r = -1;
            for (int i = 0; i < n && r == 0; i++)
                if (JS_DefinePropertyValueStr(ctx, k->list[k->n - 1].object, vars[i].name, js_dup(vars[i].value), JS_PROP_C_W_E) < 0)
                    r = -1;
            JS_FreeLocalVariables(ctx, vars, n);
        } else if (b != NULL && k->want == 0) {
            const char *name = JS_AtomToCString(ctx, k->name);

            js_debug_close_frame(ctx, &fr);
            k->result = name != NULL ? JS_SetVariableAtLevel(ctx, level, name, js_dup(k->value)) : -3;
            JS_FreeCString(ctx, name);
            return 0;
        }
        js_debug_close_frame(ctx, &fr);
    }
    if (k->n <= k->at)
        k->around = INT_MAX;
    return r == 0 ? insp_global_scopes(k) : r;
}

int JS_GetDebugScopes(JSContext *ctx, int level, JSValueConst func, JSDebugScope **pscopes)
{
    InspScopes k = { ctx, NULL, 0, 0, -1, JS_ATOM_NULL, JS_UNDEFINED, -1, -1, -1, 0, 0 };

    *pscopes = NULL;
#if QJS_WASM && !QJS_JIT_TPL
    JSDebugFrame f;

    if (level >= 0 && js_debug_find_frame(ctx->rt, level, &f) && f.wasm != NULL)
        return js_wasm_debug_scopes(ctx, &f, level, pscopes);
#endif
    if (js_debug_scopes(&k, level, func) < 0) {
        JS_FreeDebugScopes(ctx, k.list, k.n);
        return -1;
    }
    *pscopes = k.list;
    return k.n;
}

void JS_FreeDebugScopes(JSContext *ctx, JSDebugScope *scopes, int count)
{
    for (int i = 0; i < count; i++) {
        JS_FreeAtom(ctx, scopes[i].name);
        JS_FreeValue(ctx, scopes[i].object);
    }
    js_free(ctx, scopes);
}

int JS_SetDebugScopeVariable(JSContext *ctx, int level, JSValueConst func, int scope, const char *name, JSValue value)
{
    InspScopes k = { ctx, NULL, 0, 0, scope, JS_NewAtom(ctx, name), value, -1, -1, -1, 0, 0 };
    int r;

    if (k.name == JS_ATOM_NULL) {
        JS_FreeValue(ctx, value);
        return -3;
    }
    r = js_debug_scopes(&k, level, func);
    JS_FreeDebugScopes(ctx, k.list, k.n);
    JS_FreeAtom(ctx, k.name);
    JS_FreeValue(ctx, value);
    return r < 0 ? -3 : k.result;
}

/* The variable that a direct eval at the frame starts to look from, with scope `number` as the innermost: an index, -1 for none, or
   JS_DEBUG_NO_SCOPES. In `*pown`: the scopes with a smaller number are of the function itself, and the others are around it. */
static int js_debug_frame_scope(JSContext *ctx, const JSFunctionBytecode *b, const JSDebugFrame *fr, int level, int number, int *pown, JSDebugEval *e)
{
    const JSDebugFnInfo *f = insp_info(ctx->rt, b);
    int line, col, scope, shown = -1;

    *pown = INT_MAX;
    if (f == NULL)
        return JS_DEBUG_NO_SCOPES;
    if (number > 0) {
        InspScopes k = { ctx, NULL, 0, 0, -1, JS_ATOM_NULL, JS_UNDEFINED, -1, number, -1, 0, 0 };
        const int r = js_debug_scopes(&k, level, JS_UNDEFINED);

        JS_FreeDebugScopes(ctx, k.list, k.n);
        if (r == 0) {
            *pown = k.own;
            shown = e->shown = k.shown;
            e->around = k.around;
            if (number >= k.own)
                return -1;
        }
    }
    line = js_debug_frame_line(ctx, fr, &col);
    for (scope = insp_scope_at(f, line, col); scope > 0; scope = f->scopes[scope].parent) {
        int found = -1;

        if (shown >= 0 && insp_shown_scope(f, scope) != shown)
            continue;
        shown = -1;
        for (int i = b->arg_count; i < f->nvars; i++)
            if (f->vars[i].scope == scope)
                found = i - b->arg_count;
        if (found >= 0)
            return found;
    }
    return -1;
}

/* Is variable `i` of those that the function has from outside one that can be used in the scope around it that `e` names? */
static bool js_debug_is_reached(JSRuntime *rt, const JSFunctionBytecode *b, int i, const JSDebugEval *e)
{
    const JSDebugFnInfo *f = insp_info(rt, b);
    int up, var, scope;

    if (!insp_outer_var(f, i, &up, &var))
        return true;
    if (up != e->around)
        return up > e->around;
    while (up-- > 0)
        f = f->parent;
    if (var < 0)
        return true;
    for (scope = e->shown; scope >= 0 && scope != insp_var_scope(f, var); )
        scope = insp_outer_scope(f, scope);
    return scope >= 0;
}

/* The names that the scopes of a frame from number `first` to before number `scope` declare */
static int js_debug_inner_names(JSContext *ctx, JSDebugEval *e, int level, int first, int scope)
{
    JSDebugScope *scopes;
    int size = 0, r = 0;
    const int n = JS_GetDebugScopes(ctx, level, JS_UNDEFINED, &scopes);

    if (n < 0)
        return -1;
    for (int i = max_int(first, 0); i < n && i < scope && r == 0; i++) {
        JSPropertyEnum *names;
        uint32_t count;

        if (scopes[i].kind[0] == 'w')
            continue;
        if (JS_GetOwnPropertyNames(ctx, &names, &count, scopes[i].object, JS_GPN_STRING_MASK) < 0) {
            r = -1;
            break;
        }
        if (js_resize_array(ctx, (void **)&e->inner, sizeof(e->inner[0]), &size, e->ninner + count) == 0)
            for (uint32_t j = 0; j < count; j++)
                e->inner[e->ninner++] = JS_DupAtom(ctx, names[j].atom);
        else
            r = -1;
        JS_FreePropertyEnum(ctx, names, count);
    }
    JS_FreeDebugScopes(ctx, scopes, n);
    return r;
}

/* Which variable around the function a name stands for is known of the source: the first one, or that after the `*pskip` that are inside of where
   the code is evaluated. Is that one gone, as no closure captured it? It is not a variable of the same name further out then. In `*pskip`
   afterwards: how many of those inside are not gone. */
static bool js_debug_name_gone(JSRuntime *rt, const JSFunctionBytecode *b, JSAtom name, int *pskip)
{
    const JSDebugFnInfo *f = insp_info(rt, b);
    int skip = *pskip;

    *pskip = 0;
    if (f == NULL)
        return false;
    for (int scope = f->parent_scope; (f = f->parent) != NULL; scope = f->parent_scope)
        for (scope = insp_shown_scope(f, scope); scope >= 0; scope = insp_outer_scope(f, scope))
            for (int i = 0; i < f->nvars; i++)
                if (f->vars[i].name == name && !f->vars[i].unmade && insp_var_scope(f, i) == scope) {
                    if (skip-- <= 0)
                        return !f->vars[i].captured;
                    *pskip += f->vars[i].captured;
                    break;
                }
    return false;
}

/* The same for a name that evaluated code uses and that none of the variables it can reach has. */
static bool js_debug_name_hidden(JSContext *ctx, const JSFunctionDef *fd, JSAtom name)
{
    int skip = js_debug_inner_count(ctx->rt, name);

    return fd->debug_caller != NULL && js_debug_name_gone(ctx->rt, fd->debug_caller, name, &skip);
}

/* Is the `this` of evaluated code, which has none to reach, that of a script around arrow functions? */
static bool js_debug_this_is_global(JSContext *ctx, const JSFunctionDef *fd)
{
    const JSDebugFnInfo *f = fd->debug_caller != NULL ? insp_info(ctx->rt, fd->debug_caller) : NULL;

    while (f != NULL && (f->kind == INSP_FN_ARROW || f->kind == INSP_FN_EVAL))
        f = f->parent;
    return f != NULL && f->kind == INSP_FN_SCRIPT;
}

/* Is `this` undefined only as the function, whose variables are not known, did not keep it? One that is not strict has an object there. */
static bool js_debug_this_is_lost(JSRuntime *rt, const JSFunctionBytecode *b)
{
    return b != NULL && !b->is_strict_mode && insp_info(rt, b) == NULL;
}

static bool js_debug_in_module(JSRuntime *rt, const JSFunctionBytecode *b)
{
    const JSDebugFnInfo *f = insp_info(rt, b);

    while (f != NULL && f->kind != INSP_FN_MODULE)
        f = f->parent;
    return f != NULL;
}

JSValue JS_GetGlobalLexicalNames(JSContext *ctx)
{
    JSObject *p = JS_VALUE_GET_OBJ(ctx->global_var_obj);
    JSValue list = JS_NewArray(ctx);
    uint32_t n = 0;
    int r = 0;

    if (JS_IsException(list))
        return list;
    for (int i = 0; i < p->shape->prop_count && r >= 0; i++) {
        const JSAtom name = get_shape_prop(p->shape)[i].atom;

        if (!insp_hidden(ctx->rt, name))
            r = insp_add(ctx, list, &n, JS_AtomToString(ctx, name));
    }
    return insp_list_done(ctx, list, r);
}

/* Not counted: the function has it. JS_ATOM_NULL if its name is no atom. */
static JSAtom js_debug_native_name(JSRuntime *rt, JSObject *p)
{
    JSValue v = insp_own(rt, p, JS_ATOM_name);

    if (JS_VALUE_GET_TAG(v) != JS_TAG_STRING || JS_VALUE_GET_STRING(v)->atom_type == 0)
        return JS_ATOM_NULL;
    return js_get_atom_index(rt, JS_VALUE_GET_STRING(v));
}

static void js_debug_func_start(JSRuntime *rt, const JSFunctionBytecode *b, int *line, int *col)
{
    const JSDebugFnInfo *f = insp_info(rt, b);

    if (f != NULL) {
        *line = f->start_line;
        *col = f->start_col;
    }
}

static void js_debug_func_end(JSRuntime *rt, const JSFunctionBytecode *b, int *line, int *col)
{
    const JSDebugFnInfo *f = insp_info(rt, b);

    *line = f != NULL ? f->end_line : 0;
    *col = f != NULL ? f->end_col : 0;
}

JSValue JS_GetDebugReturnValue(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;

    if (!JS_IsUninitialized(rt->debug_new_return))
        return js_dup(rt->debug_new_return);
    return rt->debug_return != NULL ? js_dup(*rt->debug_return) : JS_UNINITIALIZED;
}

bool JS_SetDebugReturnValue(JSContext *ctx, JSValue value)
{
    JSRuntime *rt = ctx->rt;
    JSValue old = rt->debug_new_return;

    if (rt->debug_return == NULL) {
        JS_FreeValue(ctx, value);
        return false;
    }
    rt->debug_new_return = value;
    JS_FreeValue(ctx, old);
    return true;
}

static JSValue JS_PRINTF_FORMAT_ATTR(2, 3) insp_throw_eval_error(JSContext *ctx, const char *fmt, ...)
{
    va_list ap;
    JSValue v;

    va_start(ap, fmt);
    v = JS_ThrowError(ctx, JS_EVAL_ERROR, fmt, ap);
    va_end(ap);
    return v;
}

#if QJS_EMBED
static void js_plain_error_stack(JSContext *ctx, JSValueConst error);
#endif

JSValue JS_ThrowSideEffect(JSContext *ctx)
{
    insp_throw_eval_error(ctx, "Possible side-effect in debug-evaluate");
#if QJS_EMBED
    {
        JSValue e = JS_GetException(ctx);

        js_plain_error_stack(ctx, e);
        JS_FreeValue(ctx, JS_GetException(ctx));
        JS_Throw(ctx, e);
    }
#endif
    return JS_EXCEPTION;
}
