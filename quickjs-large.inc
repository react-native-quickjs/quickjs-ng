/*
 * Large texts in the host's store (JS_SetLargeStore). Included by quickjs.c after quickjs-mem-target.inc.
 *
 * While there is a store, a text of at least `min` bytes is given to the script as a joined string (JSStringRope) that is on a list: its characters are one
 * string on its left, which it alone should have, or still in parts. When memory is tight the characters go to the store, in blocks of one size, and the
 * memory is freed; the joined string stays, so nothing that refers to the text has to be changed. What reads single characters, compares or searches such a
 * text gets one block at a time, from a few that are kept in memory. What needs it in one piece gets it back (js_linearize_string_rope).
 *
 * The pointer to the characters is safe while it is used, for a function that has one also counts the string: only a string with the one count that the
 * joined one has is given up, and without a count of its own it is parked like any other value, so that a register keeps it. Compiled code reads such a text
 * only through its helpers: the depth is never 0. Characters do not change, so a block is written once.
 */

/* While these run, no text may lose its characters. */
static bool js_large_off(JSRuntime *rt)
{
    return rt->in_free || rt->in_out_of_memory || rt->gc_phase != JS_GC_PHASE_NONE
#if QJS_DRC
        || rt->drc_in_reconcile || rt->gcp.ending
#endif
        ;
}

static inline size_t js_large_bytes(const JSStringRope *r) { return (size_t)r->len << r->is_wide_char; }
static inline JSLargeEntry *js_large_entry(const JSStringRope *r)
{
    const JSLargeText *t = (const JSLargeText *)r;

    return &t->rt->large.tab[t->slot];
}
static inline void js_large_used(const JSStringRope *r)
{
    JSRuntime *rt = ((const JSLargeText *)r)->rt;

    js_large_entry(r)->used = ++rt->large.clock;
}
/* Whether the characters are one string, on the left. */
static inline bool js_large_is_flat(const JSStringRope *r)
{
    return JS_VALUE_GET_TAG(r->right) == JS_TAG_STRING && JS_VALUE_GET_STRING(r->right)->len == 0 && JS_VALUE_GET_TAG(r->left) == JS_TAG_STRING;
}

/* ---- blocks ---- */

/* A block that nothing reads, the one that was used longest ago. At most two are read at a time. */
static JSLargeBlock *js_large_block_free(JSRuntime *rt)
{
    JSLargeBlock *b = NULL, *k;

    for (k = rt->large.blk; k < rt->large.blk + JS_LARGE_BLOCKS; k++)
        if (k->pins == 0 && (b == NULL || (b->r != NULL && (k->r == NULL || (int32_t)(k->used - b->used) < 0))))
            b = k;
    if (b == NULL)
        abort();
    b->r = NULL;
    return b;
}

/* The store has not given back what it took. There may be nobody here who can throw: the text reads as zeros, and the script ends at its next request for
   memory, as when there is none. */
static no_inline void js_large_lost(JSRuntime *rt)
{
    if (!rt->mem.stopping)
        js_memory_stop(rt);
}

static size_t js_large_block_size(const JSRuntime *rt, const JSStringRope *r, uint32_t no)
{
    size_t from = (size_t)no << rt->large.shift, n = js_large_bytes(r) - from, most = (size_t)1 << rt->large.shift;

    return n < most ? n : most;
}

static no_inline JSLargeBlock *js_large_block_load(JSRuntime *rt, JSStringRope *r, uint32_t no)
{
    JSLargeBlock *b = js_large_block_free(rt);
    size_t size = js_large_block_size(rt, r, no);

    if (rt->large.store.get(rt->large.store.opaque, js_large_entry(r)->ids[no], 0, b->data, size) == 0) {
        b->r = r;
    } else {
        memset(b->data, 0, size);
        js_large_lost(rt);
    }
    b->no = no;
    b->used = ++rt->large.clock;
    return b;
}

static JSLargeBlock *js_large_block(JSRuntime *rt, JSStringRope *r, uint32_t no)
{
    JSLargeBlock *b;

    for (b = rt->large.blk; b < rt->large.blk + JS_LARGE_BLOCKS; b++) {
        if (b->r == r && b->no == no) {
            b->used = ++rt->large.clock;
            return b;
        }
    }
    return js_large_block_load(rt, r, no);
}

/* The character `idx` of a text whose characters are in the store */
static int js_large_char(JSStringRope *r, uint32_t idx)
{
    JSRuntime *rt = ((JSLargeText *)r)->rt;
    size_t at = (size_t)idx << r->is_wide_char;
    const uint8_t *p = js_large_block(rt, r, (uint32_t)(at >> rt->large.shift))->data + (at & (((size_t)1 << rt->large.shift) - 1));

    return r->is_wide_char ? *(const uint16_t *)p : *p;
}

/* The characters of such a text from `at` to the end of the block they are in, as a string that is in *t and stays there until the next call or
   js_large_piece_end. Nobody may count it. */
static JSString *js_large_piece(JSStringRope *r, uint32_t at, JSLargePiece *t)
{
    JSRuntime *rt = ((JSLargeText *)r)->rt;
    size_t pos = (size_t)at << r->is_wide_char, off = pos & (((size_t)1 << rt->large.shift) - 1);
    uint32_t no = (uint32_t)(pos >> rt->large.shift);

    js_large_piece_end(t);
    t->b = js_large_block(rt, r, no);
    t->b->pins++;
    memset(&t->s, 0, sizeof(t->s));
    t->s.kind = JS_STRING_KIND_INDIRECT;
    t->s.is_wide_char = r->is_wide_char;
    t->s.len = (uint32_t)((js_large_block_size(rt, r, no) - off) >> r->is_wide_char);
    t->a.chars = t->b->data + off;
    t->a.free_func = NULL;
    t->a.opaque = NULL;
    return &t->s;
}

/* `n` characters from `from` on, in the width that the text has. Whole blocks go straight to their place. False: the store failed. */
static bool js_large_copy(JSRuntime *rt, JSStringRope *r, uint32_t from, uint32_t n, uint8_t *to)
{
    size_t pos = (size_t)from << r->is_wide_char, left = (size_t)n << r->is_wide_char, mask = ((size_t)1 << rt->large.shift) - 1;

    while (left != 0) {
        uint32_t no = (uint32_t)(pos >> rt->large.shift);
        size_t off = pos & mask, size = js_large_block_size(rt, r, no), k = size - off < left ? size - off : left;

        if (k == size) {
            if (rt->large.store.get(rt->large.store.opaque, js_large_entry(r)->ids[no], 0, to, size) != 0) {
                js_large_lost(rt);
                return false;
            }
        } else {
            memcpy(to, js_large_block(rt, r, no)->data + off, k);
            if (rt->mem.stopping)
                return false;
        }
        to += k;
        pos += k;
        left -= k;
    }
    return true;
}

/* ---- the list ---- */

/* `r` has room for a JSLargeText. Without memory for the list it is an ordinary joined string, whose characters stay. */
static void js_large_enter(JSRuntime *rt, JSStringRope *r)
{
    JSLargeEntry *e;

    if (rt->large.count == rt->large.size) {
        uint32_t size = rt->large.size == 0 ? 64 : rt->large.size * 2;
        JSLargeEntry *tab = js_table_realloc(rt, rt->large.tab, size * sizeof(*tab));

        if (tab == NULL)
            return;
        rt->large.tab = tab;
        rt->large.size = size;
    }
    ((JSLargeText *)r)->rt = rt;
    ((JSLargeText *)r)->slot = rt->large.count;
    e = &rt->large.tab[rt->large.count++];
    e->r = r;
    e->ids = NULL;
    e->fixed = false;
    e->used = ++rt->large.clock;
    r->listed = 1;
}

static void js_large_drop(JSRuntime *rt, uint64_t *ids, uint32_t n)
{
    while (n-- > 0)
        rt->large.store.drop(rt->large.store.opaque, ids[n]);
    js_table_free(rt, ids);
    rt->large.full = false;
}
static uint32_t js_large_block_count(const JSRuntime *rt, const JSStringRope *r)
{
    return (uint32_t)((js_large_bytes(r) + ((size_t)1 << rt->large.shift) - 1) >> rt->large.shift);
}

/* The text is freed. */
static no_inline void js_large_gone(JSRuntime *rt, JSStringRope *r)
{
    uint32_t slot = ((JSLargeText *)r)->slot;
    JSLargeEntry *e = &rt->large.tab[slot];
    JSLargeBlock *b;

    if (e->ids != NULL) {
        for (b = rt->large.blk; b < rt->large.blk + JS_LARGE_BLOCKS; b++)
            if (b->r == r)
                b->r = NULL;
        js_large_drop(rt, e->ids, js_large_block_count(rt, r));
    }
    *e = rt->large.tab[--rt->large.count];
    if (slot != rt->large.count)
        ((JSLargeText *)e->r)->slot = slot;
    r->listed = 0;
}

/* `v` becomes a part of another text. If it is in parts itself, these go with that one, and are no text of their own any more; if something else does have it
   still, it gets on the list again when it is made one string. */
static void js_large_inner(JSRuntime *rt, JSValueConst v)
{
    if (js_large_listed(v) && JS_RC(JS_VALUE_GET_PTR(v)) == 1) {
        JSStringRope *r = JS_VALUE_GET_STRING_ROPE(v);

        if (!r->away && !js_large_is_flat(r))
            js_large_gone(rt, r);
    }
}

/* ---- to the store and back ---- */

/* The bytes of characters that only the text has which `v` is a part of. What is on the list itself goes by itself. */
static size_t js_large_own(JSValueConst v)
{
    const JSStringRope *r;

    if (JS_RC(JS_VALUE_GET_PTR(v)) != 1)
        return 0;
    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING)
        return (size_t)JS_VALUE_GET_STRING(v)->len << JS_VALUE_GET_STRING(v)->is_wide_char;
    r = JS_VALUE_GET_STRING_ROPE(v);
    return r->listed ? 0 : js_large_own(r->left) + js_large_own(r->right);
}

/* The bytes that leave with the characters of `e`, 0: they stay. `parts`: also those of a text in parts, when it has at least a quarter of them itself. */
static size_t js_large_frees(JSRuntime *rt, const JSLargeEntry *e, bool parts)
{
    JSStringRope *r = e->r;
    size_t own;

    if (r->away || e->fixed || (rt->large.full && e->ids == NULL))
        return 0;
    if (js_large_is_flat(r)) {
        JSString *p = JS_VALUE_GET_STRING(r->left);

        return JS_REF_COUNT(p) == 1 && p->atom_type == 0 ? js_large_bytes(r) : 0;
    }
    if (!parts)
        return 0;
    own = js_large_own(r->left) + js_large_own(r->right);
    return own >= js_large_bytes(r) / 4 ? own : 0;
}

/* Writes the characters, unless they are in the store already. */
static bool js_large_put(JSRuntime *rt, JSLargeEntry *e)
{
    JSStringRope *r = e->r;
    uint32_t n = js_large_block_count(rt, r), no, at = 0;
    const uint8_t *flat = js_large_is_flat(r) ? strv(JS_VALUE_GET_STRING(r->left)) : NULL;
    JSStringRopeIter it;
    JSString *p = NULL;
    JSLargeBlock *out = NULL;
    uint64_t *ids;

    if (e->ids != NULL)
        return true;
    ids = js_table_malloc(rt, n * sizeof(*ids));
    if (ids == NULL)
        return false;
    if (flat == NULL) {
        out = js_large_block_free(rt);
        out->pins++;
        string_rope_iter_init(&it, JS_MKPTR(JS_TAG_STRING_ROPE, r));
        p = string_rope_iter_next(&it);
    }
    for (no = 0; no < n; no++) {
        size_t size = js_large_block_size(rt, r, no);
        const uint8_t *from = flat != NULL ? flat + ((size_t)no << rt->large.shift) : out->data;

        if (out != NULL) {
            uint32_t chars = (uint32_t)(size >> r->is_wide_char), k = 0, m;

            while (k < chars) {
                while (at == p->len) {
                    p = string_rope_iter_next(&it);
                    at = 0;
                }
                m = min_uint32(chars - k, p->len - at);
                if (r->is_wide_char)
                    copy_str16((uint16_t *)out->data + k, p, at, m);
                else
                    memcpy(out->data + k, str8(p) + at, m);
                k += m;
                at += m;
            }
        }
        if (rt->large.store.put(rt->large.store.opaque, from, size, &ids[no]) != 0)
            break;
    }
    if (out != NULL) {
        string_rope_iter_end(&it);
        out->pins--;
    }
    if (no < n) {
        js_large_drop(rt, ids, no);
        rt->large.full = true;          /* it is asked again when something was dropped */
        return false;
    }
    e->ids = ids;
    return true;
}

static size_t js_large_move(JSRuntime *rt, uint32_t slot, size_t size)
{
    JSLargeEntry *e = &rt->large.tab[slot];
    JSStringRope *r = e->r;
    JSValue left = r->left, right = r->right;

    if (!js_large_put(rt, e))
        return 0;
    r->left = r->right = JS_UNDEFINED;
    r->away = 1;
    r->depth = 1;
    JS_FreeValueRT(rt, left);
    JS_FreeValueRT(rt, right);
    return size;
}

/* Frees the characters of texts until that is `want` bytes, those that were not used for longest first: by the size of their age, for the exact order is not
   worth a sort. Returns how many bytes went. */
static size_t js_large_make(JSRuntime *rt, size_t want, bool parts, const JSStringRope *except)
{
    size_t of_age[33] = { 0 }, sum = 0, done = 0;
    uint32_t i;
    int age;

    if (!rt->large.on || js_large_off(rt))
        return 0;
    for (i = 0; i < rt->large.count; i++) {
        const JSLargeEntry *e = &rt->large.tab[i];

        if (e->r != except)
            of_age[32 - clz32((rt->large.clock - e->used) | 1)] += js_large_frees(rt, e, parts);
    }
    for (age = 32; age > 1 && sum + of_age[age] < want; age--)
        sum += of_age[age];
    /* What is freed can be on the list as well: the last one takes its place, so from the end no entry is missed. */
    for (i = rt->large.count; i-- > 0 && done < want;) {
        const JSLargeEntry *e;
        size_t size;

        if (i >= rt->large.count)
            continue;
        e = &rt->large.tab[i];
        if (e->r == except || (int)(32 - clz32((rt->large.clock - e->used) | 1)) < age)
            continue;
        size = js_large_frees(rt, e, parts);
        if (size != 0)
            done += js_large_move(rt, i, size);
    }
    rt->large.leaving += done;
    return done;
}

/* `size` bytes are wanted: so much goes that they do not bring memory near the target. What goes is freed at the next reconcile, and is not counted again. */
static no_inline void js_large_room(JSRuntime *rt, size_t size, const JSStringRope *except)
{
    size_t used, limit = rt->mem.target / 100 * js_mem_stage_at[2];

    if (rt->large.all) {
        js_large_make(rt, SIZE_MAX, true, except);
        return;
    }
    if (rt->mem.target == 0 || rt->large.count == 0)
        return;
    used = js_memory_used(rt);
    used = (used > rt->large.leaving ? used - rt->large.leaving : 0) + size;
    if (used > limit)
        js_large_make(rt, used - limit, rt->mem.stage >= 2, except);
}

/* The collector was asked (js_memory_look), and `used` bytes are in use: back to the middle of the first stage. */
static size_t js_large_tight(JSRuntime *rt, size_t used, int stage)
{
    size_t limit = rt->mem.target / 100 * (js_mem_stage_at[1] - JS_MEM_STAGE_BACK);

    rt->large.leaving = 0;
    return stage == 0 || rt->large.count == 0 || used <= limit ? 0 : js_large_make(rt, used - limit, stage >= 2, NULL);
}

/* The characters of `rope`, which is on the list, as one string: from the store, or the ones it has. UNINITIALIZED: they are here in parts. */
static no_inline JSValue js_large_flat(JSContext *ctx, JSStringRope *r)
{
    JSRuntime *rt = ctx->rt;
    JSString *p;

    js_large_used(r);
    if (!r->away && js_large_is_flat(r))
        return js_dup(r->left);
    js_large_room(rt, js_large_bytes(r), r);
    if (!r->away)
        return JS_UNINITIALIZED;
    p = js_alloc_string(ctx, r->len, r->is_wide_char);
    if (p == NULL)
        return JS_EXCEPTION;
    if (!js_large_copy(rt, r, 0, r->len, (uint8_t *)&p[1])) {
        js_free_string(rt, p);
        JS_ThrowOutOfMemory(ctx);
        return JS_EXCEPTION;
    }
    if (!r->is_wide_char)
        str8(p)[r->len] = '\0';
    r->left = js_dup(JS_MKPTR(JS_TAG_STRING, p));
    r->right = js_empty_string(rt);
    r->away = 0;
    return JS_MKPTR(JS_TAG_STRING, p);
}

/* A new text for the script: a string of many bytes gets on the list. Anything else is as it was. */
static no_inline JSValue js_large_text_new(JSContext *ctx, JSValue v)
{
    JSRuntime *rt = ctx->rt;
    JSString *p;
    JSStringRope *r;

    if (JS_VALUE_GET_TAG(v) != JS_TAG_STRING)
        return v;
    p = JS_VALUE_GET_STRING(v);
    if (((size_t)p->len << p->is_wide_char) < rt->large.min || p->atom_type != 0)
        return v;
    r = js_malloc_rt(rt, sizeof(JSLargeText));
    if (r == NULL)
        return v;
    JS_REF_COUNT(r) = 1;
    r->len = p->len;
    r->is_wide_char = p->is_wide_char;
    r->large = 1;
    r->listed = r->away = 0;
    r->depth = 1;
    r->reads = 0;
    js_large_enter(rt, r);
    if (!r->listed) {
        js_free_rt(rt, r);
        return v;
    }
    r->left = v;
    r->right = js_empty_string(rt);
    js_large_room(rt, 0, r);
    return JS_MKPTR(JS_TAG_STRING_ROPE, r);
}

/* ---- parts of a text ---- */

/* The characters from `start` to before `end` of a text that is on the list. */
static no_inline JSValue js_large_sub(JSContext *ctx, JSValueConst str, uint32_t start, uint32_t end)
{
    JSStringRope *r = JS_VALUE_GET_STRING_ROPE(str);
    uint32_t n = end - start;
    JSString *p;

    if (start == 0 && end == r->len)
        return js_dup(str);
    if (n == 0)
        return js_empty_string(ctx->rt);
    if (n == 1)
        return js_new_string_char(ctx, js_rope_char(ctx, str, start));
    if (!r->away) {
        JSValue flat = js_linearize_string_rope(ctx, str), v;

        if (JS_IsException(flat))
            return flat;
        v = js_sub_string(ctx, JS_VALUE_GET_STRING(flat), start, end);
        JS_FreeValue(ctx, flat);
        return js_large_text(ctx, v);
    }
    js_large_used(r);
    js_large_room(ctx->rt, (size_t)n << r->is_wide_char, r);
    p = js_alloc_string(ctx, n, r->is_wide_char);
    if (p == NULL)
        return JS_EXCEPTION;
    if (!js_large_copy(ctx->rt, r, start, n, (uint8_t *)&p[1])) {
        js_free_string(ctx->rt, p);
        JS_ThrowOutOfMemory(ctx);
        return JS_EXCEPTION;
    }
    if (!r->is_wide_char)
        str8(p)[n] = '\0';
    return js_large_text(ctx, JS_MKPTR(JS_TAG_STRING, p));
}

/* Where `what` is in the text from `from` on; -1: nowhere, -2: there was an exception. A short one is looked for block by block, and in the few characters
   around the end of each. */
#define JS_LARGE_WHAT_MAX 256
static int js_large_find(JSContext *ctx, JSValueConst str, JSString *what, uint32_t from)
{
    JSStringRope *r = JS_VALUE_GET_STRING_ROPE(str);
    uint32_t n = what->len, len = r->len, i, lo, hi, end;
    JSLargePiece t, edge;
    uint16_t chars[2 * JS_LARGE_WHAT_MAX];
    int k = -1;

    if (n > len || from > len - n)
        return -1;
    if (n == 0)
        return (int)from;
    if (!r->away || n > JS_LARGE_WHAT_MAX) {
        JSValue flat = js_linearize_string_rope(ctx, str);

        if (JS_IsException(flat))
            return -2;
        k = string_indexof(ctx, JS_VALUE_GET_STRING(flat), what, (int)from);
        JS_FreeValue(ctx, flat);
        return k;
    }
    js_large_used(r);
    t.b = NULL;
    for (; from + n <= len; from = end) {
        JSString *p = js_large_piece(r, from, &t);

        end = from + p->len;
        k = js_work(ctx, p->len >> 3) ? -2 : n <= p->len ? string_indexof(ctx, p, what, 0) : -1;
        if (k < -1)
            break;
        if (k >= 0) {
            k += (int)from;
            break;
        }
        if (end >= len || n == 1)
            continue;
        lo = max_uint32(from, end > n - 1 ? end - (n - 1) : 0);
        hi = min_uint32(len, end + n - 1);
        for (i = lo; i < hi; i++)
            chars[i - lo] = (uint16_t)js_large_char(r, i);
        edge.s = t.s;
        edge.s.is_wide_char = 1;
        edge.s.len = hi - lo;
        edge.a.chars = chars;
        k = n <= hi - lo ? string_indexof(ctx, &edge.s, what, 0) : -1;
        if (k < -1)
            break;
        if (k >= 0) {
            k += (int)lo;
            break;
        }
    }
    js_large_piece_end(&t);
    return k;
}

/* str.indexOf(what, from), and with `includes` str.includes(what, from), of a text whose characters are in the store. */
static JSValue js_large_index_of(JSContext *ctx, JSValueConst str, int argc, JSValueConst *argv, bool includes)
{
    JSValue what = JS_ToString(ctx, argv[0]);
    int from = 0, k;

    if (JS_IsException(what))
        return what;
    if (argc > 1 && !JS_IsUndefined(argv[1]) && JS_ToInt32Clamp(ctx, &from, argv[1], 0, (int)string_rope_get_len(str), 0)) {
        JS_FreeValue(ctx, what);
        return JS_EXCEPTION;
    }
    k = js_large_find(ctx, str, JS_VALUE_GET_STRING(what), (uint32_t)from);
    JS_FreeValue(ctx, what);
    if (k < -1)
        return JS_EXCEPTION;
    return includes ? js_bool(k >= 0) : js_int32(k);
}

/* ---- for the host ---- */

static void js_large_blocks_free(JSRuntime *rt)
{
    int i;

    for (i = 0; i < JS_LARGE_BLOCKS; i++) {
        js_free_rt(rt, rt->large.blk[i].data);
        memset(&rt->large.blk[i], 0, sizeof(rt->large.blk[i]));
    }
}

/* The runtime ends. Values that leaked may be on the list still. */
static void js_large_end(JSRuntime *rt)
{
    uint32_t i;

    for (i = 0; i < rt->large.count; i++)
        if (rt->large.tab[i].ids != NULL)
            js_large_drop(rt, rt->large.tab[i].ids, js_large_block_count(rt, rt->large.tab[i].r));
    js_table_free(rt, rt->large.tab);
    js_large_blocks_free(rt);
    memset(&rt->large, 0, sizeof(rt->large));
}

int JS_SetLargeStore(JSRuntime *rt, const JSLargeStore *store, size_t min_size)
{
    uint32_t i;

    for (i = 0; i < rt->large.count; i++)
        if (rt->large.tab[i].ids != NULL)
            return -1;
    js_large_blocks_free(rt);
    rt->large.on = rt->large.full = false;
    if (store == NULL)
        return 0;
    rt->large.shift = rt->mem.target != 0 && rt->mem.target < JS_LARGE_BLOCK_SMALL_BELOW ? 14 : 16;
    for (i = 0; i < JS_LARGE_BLOCKS; i++) {
        rt->large.blk[i].data = js_malloc_rt(rt, (size_t)1 << rt->large.shift);
        if (rt->large.blk[i].data == NULL) {
            js_large_blocks_free(rt);
            return -1;
        }
    }
    rt->large.store = *store;
    rt->large.min = max_int64((int64_t)min_int64(min_size, INT32_MAX), JS_LARGE_LEAST);
#if QJS_ENV_VARS
    /* for tests: all texts from `min_size` on, and each goes to the store whenever another one is made or read */
    if (js_env("QJS_LARGE_ALL") != NULL) {
        rt->large.min = max_int64((int64_t)min_int64(min_size, INT32_MAX), 16);
        rt->large.all = true;
    }
#endif
    rt->large.on = true;
    return 0;
}
