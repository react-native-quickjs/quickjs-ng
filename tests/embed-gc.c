/* Weak cells and hooks of a host (quickjs-embed.h) while garbage in cycles is looked for: in one stop and in pieces.
   Every host object is in a cycle, so only a search for cycles frees it. The host reads its cells at every poll, takes objects back through them,
   and gives the memory of a cell away as soon as it is cleared.
   usage: embed-gc-test [PART [PIECES [SEED]]]. Prints each failed check; the result is 0 when there are none. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../quickjs.h"
#include "../quickjs-embed.h"

#define N 24000     /* host objects in each part */
#define HELD 64
#define PARKED 64
#define SLOTS (HELD + PARKED)      /* the first HELD are for what the host reads, the others for what its hooks do */
#define TAKEN 600

enum { NONE, ALIVE, DEAD };

static int bad;
static const char *part;
static int pieces;
static JSRuntime *rt;
static JSContext *ctx;
static QJSHostState hs;
static JSValue slots[SLOTS + 512];

static struct {
    QJSWeakCell *cell;      /* NULL: its memory was given away */
    uint8_t state;          /* of the object */
    uint8_t told;           /* calls of the death hook */
    uint8_t cleared;        /* JS_WeakCellClear was called: the engine must not come back to this cell */
    uint8_t holds;          /* counts and slots of the host */
} objs[N];
static int made, tick, dead_n, oldest;
static uint32_t seed;

#define CHECK(c, id) do { if (!(c)) { if (bad++ < 20) printf("FAIL %s, pieces %d, line %d: %s (object %d)\n", part, pieces, __LINE__, #c, (int)(id)); } } while (0)

static uint32_t rnd(uint32_t n)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed % n;
}

/* Field 0 of a host object, read as the host does it: from the memory. */
static uintptr_t field0(JSValueConst o) { return *(uintptr_t *)((char *)JS_VALUE_GET_PTR(o) + QJS_OBJECT_DATA_OFFSET + 8); }
static uintptr_t mark_of(int id) { return ((uintptr_t)id + 1) << 4; }

/* ---- the memory of cells ---- */

static QJSWeakCell *gone[N];        /* filled with a pattern that nobody may touch */
static int gone_n;

static void cell_away(int id)
{
    QJSWeakCell *c = objs[id].cell;

    objs[id].cell = NULL;
    memset(c, 0xa5, sizeof(*c));
    if (id & 1)
        free(c);                    /* a sanitizer sees who uses it */
    else
        gone[gone_n++] = c;
}

static void cells_untouched(void)
{
    int i;
    size_t k;

    for (i = 0; i < gone_n; i++) {
        for (k = 0; k < sizeof(QJSWeakCell) && ((uint8_t *)gone[i])[k] == 0xa5; k++)
            ;
        CHECK(k == sizeof(QJSWeakCell), i);
        free(gone[i]);
    }
    gone_n = 0;
}

static void on_death(JSRuntime *r, QJSWeakCell *cell)
{
    int id = (int)cell->host_bits;

    if (id < 0 || id >= made || objs[id].cell != cell) {
        CHECK(!"the death hook gets a cell that the host has", id);
        return;
    }
    CHECK(objs[id].told == 0 && !objs[id].cleared, id);
    objs[id].told++;
    CHECK(JS_IsUninitialized(cell->value), id);
    CHECK(cell->fields[0] == (void *)mark_of(id), id);
    CHECK(objs[id].holds == 0, id);
    if (id % 3 == 0)
        cell_away(id);
}

static void on_finalize(JSRuntime *r, JSValueConst obj, int class_id)
{
    int id = (int)(field0(obj) >> 4) - 1;

    if (id < 0 || id >= N) {
        CHECK(!"the finalizer gets an object of the host", id);
        return;
    }
    CHECK(objs[id].state == ALIVE && objs[id].holds == 0, id);
    objs[id].state = DEAD;
    dead_n++;
}
static const QJSHostHooks host_hooks = { .finalize = on_finalize };

/* ---- what the host does with a cell ---- */

/* The memory alone: possible at any time, also in a hook. */
static bool seen(int id)
{
    QJSWeakCell *c = objs[id].cell;

    if (c == NULL)
        return false;
    if (JS_IsUninitialized(c->value)) {         /* the host is done with it at once */
        CHECK(objs[id].holds == 0, id);
        JS_WeakCellClear(rt, c);
        objs[id].cleared = 1;
        cell_away(id);
        return false;
    }
    CHECK(objs[id].state == ALIVE, id);
    CHECK(field0(c->value) == mark_of(id), id);
    return objs[id].state == ALIVE;
}

/* The object with all that belongs to it. */
static void whole(JSValueConst o, int id)
{
    JSValue twin = JS_GetPropertyStr(ctx, o, "twin"), back = JS_GetPropertyStr(ctx, twin, "back"), num = JS_GetPropertyStr(ctx, twin, "id"),
        pad = JS_GetPropertyStr(ctx, twin, "pad"), last = JS_GetPropertyUint32(ctx, pad, 1), n2 = JS_GetPropertyStr(ctx, last, "i");
    int a = -1, b = -1;

    CHECK(objs[id].state == ALIVE && field0(o) == mark_of(id), id);
    CHECK(JS_IsObject(twin) && JS_IsObject(back) && JS_VALUE_GET_PTR(back) == JS_VALUE_GET_PTR(o), id);
    JS_ToInt32(ctx, &a, num);
    JS_ToInt32(ctx, &b, n2);
    CHECK(a == id && b == id, id);
    JS_FreeValue(ctx, n2);
    JS_FreeValue(ctx, last);
    JS_FreeValue(ctx, pad);
    JS_FreeValue(ctx, num);
    JS_FreeValue(ctx, back);
    JS_FreeValue(ctx, twin);
}

static struct { JSValue v; int id, until, slot; } held[HELD];
static struct { JSValue v; int id; } taken[TAKEN];
static int taken_n, taking;

static void let_go(int i)
{
    JSValue v = held[i].v;

    CHECK(objs[held[i].id].state == ALIVE, held[i].id);
    objs[held[i].id].holds--;
    held[i].until = 0;
    if (held[i].slot)
        slots[i] = JS_UNDEFINED;
    else
        JS_FreeValue(ctx, v);
}

static void read_cells(bool may_call)
{
    int k, i, id;

    if (made == 0)
        return;
    tick++;
    for (k = 0; k < 12; k++) {
        id = k & 1 ? (int)rnd(made) : made - 1 - (int)rnd(made < 3000 ? made : 3000);
        if (!seen(id))
            continue;
        if (may_call && (k & 2))
            whole(objs[id].cell->value, id);
        i = (int)rnd(HELD);
        if (k == 3 && held[i].until == 0) {     /* counted, or named by a slot */
            held[i].id = id;
            held[i].until = tick + 1 + (int)rnd(60);
            held[i].slot = i & 1;
            held[i].v = objs[id].cell->value;
            objs[id].holds++;
            if (held[i].slot)
                slots[i] = held[i].v;
            else
                JS_DupValue(ctx, held[i].v);
        }
    }
    if (may_call)
        for (i = 0; i < HELD; i++)
            if (held[i].until != 0 && held[i].until <= tick) {
                whole(held[i].v, held[i].id);
                let_go(i);
            }
}

/* The oldest object that can still be had is most likely garbage that a search is at. */
static void take_back(void)
{
    if (taken_n == TAKEN)
        return;
    while (oldest < made && !seen(oldest))
        oldest++;
    if (oldest >= made - 50)
        return;
    taken[taken_n].id = oldest;
    taken[taken_n].v = JS_DupValue(ctx, objs[oldest].cell->value);
    objs[oldest].holds++;
    taken_n++;
    oldest++;
}

static int on_poll(JSContext *c, void *opaque)
{
    if (taking)
        take_back();
    else
        read_cells(false);
    return 0;
}

/* ---- hooks ---- */

static int begins, ends, inside, hook_does, collected, in_collected;
static int parked[PARKED], parked_n;    /* objects that only a slot names */
static JSValue *const parks = slots + HELD;

static void on_begin(JSRuntime *r, void *opaque)
{
    int i;

    CHECK(inside == 0 && begins == ends, begins);
    begins++;
    inside = 1;
    if (hook_does == 1) {               /* the last slot of each cycle goes */
        for (i = 0; i < parked_n; i++) {
            parks[i] = JS_UNDEFINED;
            objs[parked[i]].holds--;
        }
        parked_n = 0;
    } else if (hook_does == 2) {        /* objects that nothing names are taken */
        for (i = 0; i < made && parked_n < PARKED; i++) {
            int id = (int)rnd(made);

            if (objs[id].holds == 0 && seen(id)) {
                parks[parked_n] = objs[id].cell->value;
                parked[parked_n++] = id;
                objs[id].holds++;
            }
        }
    }
}

static void on_end(JSRuntime *r, void *opaque)
{
    int i;

    CHECK(inside == 1, ends);
    inside = 0;
    ends++;
    for (i = 0; i < parked_n; i++)
        CHECK(objs[parked[i]].state == ALIVE && objs[parked[i]].cell != NULL && !JS_IsUninitialized(objs[parked[i]].cell->value), parked[i]);
}

/* Collections in pieces have ended: it may run JS. */
static void on_collected(JSRuntime *r, const QJSCollected *c, void *opaque)
{
    static const char src[] = "(() => { let n = 0; for (let i = 0; i < 2000; i++) n += [i].map(x => ({ x })).length; return n; })()";
    JSValue v;

    CHECK(inside == 0 && !in_collected && pieces != 0, collected);
    CHECK(c->count > 0 && c->began != 0 && c->took > 0 && c->took < 60000000000, collected);
    collected += (int)c->count;
    in_collected = 1;
    v = JS_Eval(ctx, src, sizeof(src) - 1, "<collected>", 0);
    CHECK(JS_VALUE_GET_TAG(v) == JS_TAG_INT && JS_VALUE_GET_INT(v) == 2000, collected);
    in_collected = 0;
}

/* ---- the program ---- */

static JSValue make(JSContext *c, JSValueConst this_val, int argc, JSValueConst *argv)
{
    static QJSHostTemplate t = { .n_fields = 2 };
    static const QJSHostTemplate *chain[] = { &t };
    int id = made;
    JSValue o;

    t.chain = chain;
    o = JS_NewHostObject(c, &t, JS_NULL);
    if (JS_IsException(o))
        return o;
    JS_SetHostFieldPointer(c, o, 0, (void *)mark_of(id));
    objs[id].cell = calloc(1, sizeof(QJSWeakCell));
    objs[id].cell->host_bits = id;
    objs[id].state = ALIVE;
    JS_WeakCellInit(c, objs[id].cell, o);
    made++;
    return o;
}

static JSValue look(JSContext *c, JSValueConst this_val, int argc, JSValueConst *argv)
{
    int i, id;

    if (taking) {
        if (rnd(50) == 0)           /* so that there are some to the end */
            take_back();
    }
    else if (hook_does == 0)
        read_cells(true);
    else if (hook_does == 1 && parked_n < PARKED && made > 10) {
        id = made - 1;
        if (objs[id].holds == 0 && seen(id)) {
            parks[parked_n] = objs[id].cell->value;
            parked[parked_n++] = id;
            objs[id].holds++;
        }
    } else if (hook_does == 2 && parked_n != 0) {
        for (i = 0; i < parked_n; i++) {
            whole(parks[i], parked[i]);
            parks[i] = JS_UNDEFINED;
            objs[parked[i]].holds--;
        }
        parked_n = 0;
    }
    return JS_UNDEFINED;
}

static void run(const char *src)
{
    JSValue v = JS_Eval(ctx, src, strlen(src), "<embed-gc>", 0);

    if (JS_IsException(v)) {
        JSValue e = JS_GetException(ctx);
        const char *s = JS_ToCString(ctx, e);

        printf("FAIL %s: %s\n", part, s ? s : "?");
        bad++;
        JS_FreeCString(ctx, s);
        JS_FreeValue(ctx, e);
    }
    JS_FreeValue(ctx, v);
}

static void open_runtime(bool with_hooks)
{
    static const QJSGCHooks gc = { .begin = on_begin, .end = on_end, .collected = on_collected };
    JSValue g;
    int i;

    memset(objs, 0, sizeof(objs));
    memset(held, 0, sizeof(held));
    collected = made = tick = dead_n = oldest = taken_n = taking = begins = ends = inside = hook_does = parked_n = 0;
    for (i = 0; i < SLOTS; i++)
        slots[i] = JS_UNDEFINED;
    rt = JS_NewRuntime();
    memset(&hs, 0, sizeof(hs));
    hs.base = slots;
    hs.top = slots + SLOTS;
    JS_SetHostState(rt, &hs);
    JS_SetHostHooks(rt, &host_hooks);
    JS_SetDeathHook(rt, on_death);
    if (with_hooks)
        JS_SetGCHooks(rt, &gc);
    JS_SetGCBound(rt, true);            /* garbage is looked for often */
    JS_SetGCPieces(rt, pieces);
    ctx = JS_NewContext(rt);
    JS_SetInterruptHandler(rt, on_poll, NULL);
    g = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, g, "make", JS_NewCFunction(ctx, make, "make", 0));
    JS_SetPropertyStr(ctx, g, "look", JS_NewCFunction(ctx, look, "look", 0));
    JS_FreeValue(ctx, g);
    run("var ring = [], old = [];"
        "for (let i = 0; i < 20000; i++) { const x = { i }; x.me = { x }; old.push(x); }"
        "function pair(h, i) { h.twin = { id: i, back: h, pad: [i, { i }] }; return h.twin; }"
        "function turn(from, to) {"
        "  let s = 0;"
        "  for (let i = from; i < to; i++) {"
        "    const t = pair(make(), i);"
        "    if (i % 5 === 0) ring[i % 997] = t;"
        "    for (let k = 0; k < 80; k++) { const x = { k }; x.me = { x }; old[(i * 80 + k) % 20000] = x; s += k; }"
        "    look();"
        "  }"
        "  return s;"
        "}");
}

/* Objects are made and dropped; between two parts of the program the engine gets the time that a host has after a frame. When a collection comes by itself
   is the engine's choice, so the last one is asked for; searches in pieces have to find garbage before it. */
static void go(void)
{
    char src[64];
    int i;

    for (i = 0; i < N; i += 500) {
        snprintf(src, sizeof(src), "turn(%d, %d)", i, i + 500);
        run(src);
        on_poll(ctx, NULL);
        JS_RunGCPieces(rt, pieces ? pieces : 1000);
    }
    if (getenv("QJS_EMBED_TEST_SHOW"))
        printf("%s, pieces %d: %d of %d objects died and begin was called %d times before the collection asked for\n", part, pieces, dead_n,
               made, begins);
    if (pieces)
        CHECK(dead_n > N / 10, dead_n);     /* how many depends on how much else the machine does */
    JS_RunGC(rt);
}

/* Nothing names them any more: all objects go, and each cell was cleared once, by the engine or by the host. */
static void close_runtime(void)
{
    int i;

    JS_SetInterruptHandler(rt, NULL, NULL);
    for (i = 0; i < HELD; i++)
        if (held[i].until != 0)
            let_go(i);
    for (i = 0; i < parked_n; i++) {
        parks[i] = JS_UNDEFINED;
        objs[parked[i]].holds--;
    }
    parked_n = 0;
    hook_does = 0;
    run("ring = old = null");
    for (i = 0; i < 3; i++)
        JS_RunGC(rt);
    for (i = 0; i < made; i++) {
        CHECK(objs[i].state == DEAD, i);
        CHECK(objs[i].cell == NULL || JS_IsUninitialized(objs[i].cell->value), i);
        CHECK(objs[i].told + objs[i].cleared >= 1 && objs[i].told <= 1, i);
    }
    CHECK(begins == ends, begins);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    for (i = 0; i < made; i++)
        if (objs[i].cell != NULL)
            cell_away(i);
    cells_untouched();
}

/* ---- the parts ---- */

static void reads(void)
{
    open_runtime(false);
    go();
    CHECK(dead_n > N / 40, dead_n);      /* garbage was found while the host read */
    close_runtime();
}

static void reads_with_hooks(void)
{
    open_runtime(true);
    go();
    CHECK(dead_n > N / 40 && begins > 0, dead_n);
    CHECK((collected > 0) == (pieces != 0), collected);
    close_runtime();
}

static void takes_back(void)
{
    JSValue list;
    int i;

    open_runtime(false);
    list = JS_NewArray(ctx);
    taking = 1;
    go();
    taking = 0;
    CHECK(taken_n > 10, taken_n);
    for (i = 0; i < taken_n; i++) {     /* the program's again: only the list names it */
        whole(taken[i].v, taken[i].id);
        objs[taken[i].id].holds--;
        JS_SetPropertyUint32(ctx, list, i, taken[i].v);
    }
    JS_RunGC(rt);
    for (i = 0; i < taken_n; i++) {
        JSValue v = JS_GetPropertyUint32(ctx, list, i);

        whole(v, taken[i].id);
        JS_FreeValue(ctx, v);
    }
    JS_FreeValue(ctx, list);
    close_runtime();
}

static void hook_drops(void)
{
    open_runtime(true);
    hook_does = 1;
    go();
    CHECK(begins > 0, begins);
    close_runtime();
}

static void hook_takes(void)
{
    open_runtime(true);
    hook_does = 2;
    go();
    CHECK(begins > 0, begins);
    close_runtime();
}

/* The heap grows, all of it lives: the searches find nothing. */
static void nothing_found(void)
{
    open_runtime(true);
    begins = ends = 0;
    run("for (let i = 0; i < 300000; i++) { const x = { i }; x.me = { x }; old.push(x); }");
    CHECK(begins == ends, begins);
    if (pieces)
        CHECK(begins == 0, begins);         /* they are called for a collection in one stop */
    close_runtime();
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*run)(void); } parts[] = {
        { "reads", reads }, { "reads with hooks", reads_with_hooks }, { "takes back", takes_back }, { "hook drops", hook_drops },
        { "hook takes", hook_takes }, { "nothing found", nothing_found },
    };
#if QJS_REGVM
    static const int ways[] = { 0, 1000, 100, 20 };
#else
    static const int ways[] = { 0 };    /* the stack VM has no pieces */
#endif
    size_t i, w;

    setvbuf(stdout, NULL, _IOLBF, 0);   /* what was found is printed before a crash */
    setenv("QJS_GC_SMALL", "1", 0);     /* small heaps are searched too, and often */
    for (w = 0; w < sizeof(ways) / sizeof(ways[0]); w++) {
        pieces = argc > 2 ? atoi(argv[2]) : ways[w];
        for (i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
            if (argc > 1 && strcmp(argv[1], "all") && strcmp(argv[1], parts[i].name))
                continue;
            part = parts[i].name;
            seed = argc > 3 ? (uint32_t)atoi(argv[3]) * 2654435761u | 1 : 12345;
            parts[i].run();
        }
        if (argc > 2)
            break;
    }
    if (bad)
        printf("%d checks failed\n", bad);
    return bad != 0;
}
