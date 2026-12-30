// Runs the frame programs of this folder: a small host with a tree of nodes of its own, as a browser has. usage: gc-run programs.js PROGRAM MB [FRAMES] [fast]
// With SAVED in the environment the program is compiled, saved, read again and run from that.
// A node holds its children and its listeners, and marks them. What a document holds by hold() is a plain count that no mark function mentions.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../quickjs-libc.h"

typedef struct Node { JSValue *v; uint32_t n, cap; } Node; // children and listeners

static JSClassID node_class;
static int n_nodes, n_live;     // nodes that were made and not finalized; children that a finalizer found alive

static void node_finalizer(JSRuntime *rt, JSValueConst val)
{
    Node *d = JS_GetOpaque(val, node_class);
    uint32_t i;

    for (i = 0; i < d->n; i++) {
        n_live += JS_IsLiveObject(rt, d->v[i]);     // a host may ask that: they are still in place
        JS_FreeValueRT(rt, d->v[i]);
    }
    n_nodes--;
    free(d->v);
    free(d);
}

static void node_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark)
{
    Node *d = JS_GetOpaque(val, node_class);
    uint32_t i;

    for (i = 0; i < d->n; i++)
        JS_MarkValue(rt, d->v[i], mark);
}

static JSClassDef node_def = { "Node", .finalizer = node_finalizer, .gc_mark = node_mark };

static JSValue dom_create(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSValue o = JS_NewObjectClass(ctx, node_class);

    if (!JS_IsException(o))
        JS_SetOpaque(o, calloc(1, sizeof(Node))), n_nodes++;
    return o;
}

static JSValue dom_add(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    Node *d = JS_GetOpaque2(ctx, argv[0], node_class);

    if (d == NULL)
        return JS_EXCEPTION;
    if (d->n == d->cap)
        d->v = realloc(d->v, (d->cap = d->cap ? d->cap * 2 : 4) * sizeof(*d->v));
    d->v[d->n++] = JS_DupValue(ctx, argv[1]);
    return JS_UNDEFINED;
}

// The i-th child or listener is replaced.
static JSValue dom_set(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    Node *d = JS_GetOpaque2(ctx, argv[0], node_class);
    uint32_t i;
    JSValue old;

    if (d == NULL || JS_ToUint32(ctx, &i, argv[1]) || i >= d->n)
        return JS_EXCEPTION;
    old = d->v[i];
    d->v[i] = JS_DupValue(ctx, argv[2]);
    JS_FreeValue(ctx, old);
    return JS_UNDEFINED;
}

static JSValue dom_at(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    Node *d = JS_GetOpaque2(ctx, argv[0], node_class);
    uint32_t i;

    if (d == NULL || JS_ToUint32(ctx, &i, argv[1]))
        return JS_EXCEPTION;
    return i < d->n ? JS_DupValue(ctx, d->v[i]) : JS_UNDEFINED;
}

static JSValue dom_nodes(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    return JS_NewInt32(ctx, n_nodes);
}

static JSValue held = JS_UNDEFINED;

static JSValue dom_hold(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JS_FreeValue(ctx, held);
    held = JS_DupValue(ctx, argv[0]);
    return JS_UNDEFINED;
}

static JSValue peak_kb(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    char line[256];
    long kb = 0;
    FILE *f = fopen("/proc/self/status", "r");

    while (f != NULL && fgets(line, sizeof(line), f))
        sscanf(line, "VmHWM: %ld", &kb);
    if (f != NULL)
        fclose(f);
    return JS_NewInt64(ctx, kb);
}

static JSValue heap_bytes(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    return JS_NewInt64(ctx, JS_GetMallocSize(JS_GetRuntime(ctx)));
}

// limit(bytes): how much the runtime may have in use
static JSValue memory_limit(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    int64_t n;

    if (JS_ToInt64(ctx, &n, argv[0]))
        return JS_EXCEPTION;
    JS_SetMemoryLimit(JS_GetRuntime(ctx), (size_t)n);
    return JS_UNDEFINED;
}

// bound(on): JS_SetGCBound
static JSValue gc_bound(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JS_SetGCBound(JS_GetRuntime(ctx), JS_ToBool(ctx, argv[0]));
    return JS_UNDEFINED;
}

// mode(us): collections in pieces of so many microseconds, 0 for none
static JSValue gc_mode(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    int32_t us;

    if (JS_ToInt32(ctx, &us, argv[0]))
        return JS_EXCEPTION;
    return JS_NewInt32(ctx, JS_SetGCPieces(JS_GetRuntime(ctx), us));
}

// idle(ms): the program has nothing to do for so long, and the collector may use it; as an embedder does between two frames. In how many ms to call it again
static JSValue gc_idle(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    double ms;

    if (JS_ToFloat64(ctx, &ms, argv[0]))
        return JS_EXCEPTION;
    return JS_NewInt32(ctx, ms > 0 ? JS_RunGCPieces(JS_GetRuntime(ctx), (int)(ms * 1000)) : 0);
}

/* What the memory of the process holds now, in bytes: [in use, of it live, resident, then live by kind: objects, properties outside of
   them, shapes, strings, functions, all blocks]. Runs a full collection, so it comes after everything that is measured. */
static JSValue heap_split(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    JSValue a = JS_NewArray(ctx);
    JSMemoryUsage u;
    char line[256];
    long kb = 0;
    int64_t v[9];
    FILE *f = fopen("/proc/self/status", "r");

    while (f != NULL && fgets(line, sizeof(line), f))
        sscanf(line, "VmRSS: %ld", &kb);
    if (f != NULL)
        fclose(f);
    v[0] = JS_GetMallocSize(rt);
    v[2] = (int64_t)kb * 1024;
    JS_RunGC(rt);
    JS_RunGC(rt);
    v[1] = JS_GetMallocSize(rt);
    JS_ComputeMemoryUsage(rt, &u);
    v[3] = u.obj_size;
    v[4] = u.prop_size;
    v[5] = u.shape_size;
    v[6] = u.str_size + u.atom_size;
    v[7] = u.js_func_size + u.js_func_code_size + u.js_func_pc2line_size;
    v[8] = u.malloc_count;
    for (int i = 0; i < 9; i++)
        JS_SetPropertyUint32(ctx, a, i, JS_NewInt64(ctx, v[i]));
    return a;
}

// state(what): js_gc_test_state in quickjs.c; -1 in a build without QJS_GC_TRACE
extern int64_t js_gc_test_state(JSRuntime *rt, int what) __attribute__((weak));
static JSValue gc_state(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    int32_t what;

    if (js_gc_test_state == NULL || JS_ToInt32(ctx, &what, argv[0]))
        return JS_NewInt32(ctx, -1);
    return JS_NewInt64(ctx, js_gc_test_state(JS_GetRuntime(ctx), what));
}

typedef struct Text { char *s; size_t n, cap; } Text;

static bool text_add(void *opaque, const char *s, size_t len)
{
    Text *t = opaque;

    if (t->n + len > t->cap)
        t->s = realloc(t->s, t->cap = (t->n + len) * 2);
    memcpy(t->s + t->n, s, len);
    t->n += len;
    return true;
}

// look(kind, v): as a debugger looks at the heap. 0: the text of a snapshot, without a collection before it; 1: the objects with `v` among their prototypes;
// 2: the object with the number that `v` has; 3: `v` is called and stopped at the first side effect. Whether it was stopped
static JSValue heap_look(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    JSHeapSnapshotOptions opt = { .no_gc = true };
    Text t = { 0 };
    JSValue v;
    int32_t kind;

    if (JS_ToInt32(ctx, &kind, argv[0]))
        return JS_EXCEPTION;
    switch (kind) {
    case 0:
        v = JS_WriteHeapSnapshot(rt, &opt, text_add, &t) ? JS_UNDEFINED : JS_NewStringLen(ctx, t.s, t.n);
        free(t.s);
        return v;
    case 1:
        return JS_QueryObjects(ctx, argv[1]);
    case 2:
        return JS_GetHeapObjectById(ctx, JS_GetHeapObjectId(argv[1]));
    default:
        JS_SetDebugSideEffects(rt, false);
        v = JS_Call(ctx, argv[1], JS_UNDEFINED, 0, NULL);
        kind = JS_SetDebugSideEffects(rt, true);
        JS_FreeValue(ctx, JS_IsException(v) ? JS_GetException(ctx) : v);
        return JS_NewBool(ctx, kind);
    }
}

static const JSCFunctionListEntry dom_funcs[] = {
    JS_CFUNC_DEF("state", 1, gc_state), JS_CFUNC_DEF("look", 2, heap_look),
    JS_CFUNC_DEF("create", 0, dom_create), JS_CFUNC_DEF("add", 2, dom_add), JS_CFUNC_DEF("set", 3, dom_set), JS_CFUNC_DEF("at", 2, dom_at),
    JS_CFUNC_DEF("nodes", 0, dom_nodes), JS_CFUNC_DEF("hold", 1, dom_hold), JS_CFUNC_DEF("peakKB", 0, peak_kb), JS_CFUNC_DEF("heap", 0, heap_bytes), JS_CFUNC_DEF("limit", 1, memory_limit), JS_CFUNC_DEF("bound", 1, gc_bound),
    JS_CFUNC_DEF("split", 0, heap_split),
    JS_CFUNC_DEF("mode", 1, gc_mode),
    JS_CFUNC_DEF("idle", 1, gc_idle),
};

static JSContext *new_context(JSRuntime *rt)
{
    JSContext *ctx = JS_NewContext(rt);

    js_init_module_std(ctx, "qjs:std");
    js_init_module_os(ctx, "qjs:os");
    return ctx;
}

static int eval(JSContext *ctx, const char *src, size_t len, const char *name, int flags)
{
    JSValue v = JS_Eval(ctx, src, len, name, flags);
    int bad = JS_IsException(v);

    if (bad)
        js_std_dump_error(ctx);
    JS_FreeValue(ctx, v);
    return bad;
}

// Compiles the program, saves it, and runs what it reads back: its functions wait in the file until they are called, as those of an app do.
static int run_saved(JSContext *ctx, const char *src, size_t len, const char *name)
{
    JSValue v = JS_Eval(ctx, src, len, name, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    size_t n;
    uint8_t *file;
    int bad;

    if (JS_IsException(v)) {
        js_std_dump_error(ctx);
        return 1;
    }
    file = JS_WriteObject(ctx, &n, v, JS_WRITE_OBJ_BYTECODE);
    JS_FreeValue(ctx, v);
    v = file != NULL ? JS_ReadObject(ctx, file, n, JS_READ_OBJ_BYTECODE | JS_READ_OBJ_LAZY) : JS_EXCEPTION;
    js_free(ctx, file);
    if (!JS_IsException(v))
        v = JS_EvalFunction(ctx, v);
    bad = JS_IsException(v);
    if (bad)
        js_std_dump_error(ctx);
    JS_FreeValue(ctx, v);
    return bad;
}

int main(int argc, char **argv)
{
    static const char imports[] = "import * as std from 'qjs:std'; import * as os from 'qjs:os'; globalThis.std = std; globalThis.os = os;";
    JSRuntime *rt = JS_NewRuntime();
#if defined(QJS_JIT) && QJS_JIT
    /* the engine reads this only in a build with the JIT's checks, and hooks.sh needs it in every one */
    if (getenv("QJS_JIT_MODE") != NULL && !strcmp(getenv("QJS_JIT_MODE"), "off"))
        JS_SetJITMode(rt, JS_JIT_OFF);
#endif
    JSContext *ctx;
    JSValue dom, global;
    size_t len;
    uint8_t *src;
    int r;

    if (argc < 4)
        return 2;
    js_std_set_worker_new_context_func(new_context);
    js_std_init_handlers(rt);
    JS_SetHostPromiseRejectionTracker(rt, js_std_promise_rejection_tracker, NULL);     // a test that is an async function fails, too
    ctx = new_context(rt);
    js_std_add_helpers(ctx, argc - 1, argv + 1);
    JS_NewClassID(rt, &node_class);
    JS_NewClass(rt, node_class, &node_def);
    JS_SetClassProto(ctx, node_class, JS_NewObject(ctx));
    global = JS_GetGlobalObject(ctx);
    dom = JS_NewObject(ctx);
    JS_SetPropertyFunctionList(ctx, dom, dom_funcs, sizeof(dom_funcs) / sizeof(dom_funcs[0]));
#if defined(QJS_JIT) && QJS_JIT
    JS_SetPropertyStr(ctx, dom, "jit", JS_NewBool(ctx, JS_GetJITMode(rt) == JS_JIT_FULL));
#endif
    JS_SetPropertyStr(ctx, global, "dom", dom);
    JS_FreeValue(ctx, global);
    src = js_load_file(ctx, &len, argv[1]);
    if (src == NULL)
        return 2;
    r = eval(ctx, imports, sizeof(imports) - 1, "<imports>", JS_EVAL_TYPE_MODULE) ||
        (getenv("SAVED") ? run_saved(ctx, (char *)src, len, argv[1]) : eval(ctx, (char *)src, len, argv[1], JS_EVAL_TYPE_GLOBAL));
    js_free(ctx, src);
    if (!r && (r = js_std_loop(ctx)) != 0)
        js_std_dump_error(ctx);     // of a timer or a job
    // the process ends: taking the heap apart is no stop that anybody waits for
    fflush(stdout);
    if (getenv("QJS_GC_STATS")) {      // they are printed when the runtime ends
        js_std_free_handlers(rt);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
    }
    exit(r != 0);
}
