/* A shell that runs test programs written for V8's d8 (tests/v8/run.py). The programs come from elsewhere, so they get no way to write a file,
   start a process or open a connection.
       shell ROOT D8.JS FILE...
   SHELL_MODULES names a folder that gets the bytes of the WebAssembly modules of the program (tests/v8/wasm.py compiles them ahead of time); the
   program chooses neither the folder nor the names, 0.wasm and so on.
   SHELL_REJECTIONS: a promise that is rejected and that nobody handles is no error.
   FILEs are run in order in one realm; a path in a program that is not there as it is written is looked for in ROOT, too. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdint.h>
#include <stdatomic.h>
#include <pthread.h>
#include <unistd.h>
#include "quickjs.h"

#ifndef countof
#define countof(x) (sizeof(x) / sizeof((x)[0]))
#endif
#define MAX_REALMS 256

static const char *root, *prelude;
/* of each thread: the main one, and one for each Worker */
static _Thread_local JSContext *realms[MAX_REALMS];
static _Thread_local int nrealms;
static _Thread_local JSValue rejected[256];
static _Thread_local int nrejected, failed;

/* A message between threads: what JS_WriteObject2 made, with a reference to each shared memory in it. */
typedef struct Msg { struct Msg *next; uint8_t *data; size_t len; JSSABTab sab; } Msg;
typedef struct Queue { Msg *first, **last; } Queue;
/* A Worker. It is never freed: the program may name it at any time. */
typedef struct Thread {
    pthread_mutex_t lock;
    pthread_cond_t change;
    Queue in, out;
    atomic_int quit;
    int over;
    char *source;
} Thread;
static Thread *threads[1024];           /* of the main thread's Workers */
static int nthreads;
static _Thread_local Thread *self;      /* NULL in the main thread */

static char *load(const char *name, size_t *plen)
{
    char path[4096];
    FILE *f = fopen(name, "rb");
    char *buf;
    size_t n = 0, cap = 65536, k;

    if (f == NULL) {
        snprintf(path, sizeof(path), "%s/%s", root, name);
        f = fopen(path, "rb");
    }
    if (f == NULL)
        return NULL;
    buf = malloc(cap + 1);
    while ((k = fread(buf + n, 1, cap - n, f)) > 0) {
        n += k;
        if (n == cap)
            buf = realloc(buf, (cap *= 2) + 1);
    }
    fclose(f);
    buf[n] = 0;
    *plen = n;
    return buf;
}

static int word(int c)
{
    return c == '_' || c == '$' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

/* %Name( calls a function of V8's runtime: it becomes $Name(, which is as long, so that lines and columns stay. */
static void natives(char *s, size_t n)
{
    size_t i, j;

    for (i = 0; i + 1 < n; i++) {
        if (s[i] != '%' || !((s[i + 1] >= 'A' && s[i + 1] <= 'Z') || (s[i + 1] == '_' && s[i + 2] >= 'A' && s[i + 2] <= 'Z')) || (i > 0 && (word(s[i - 1]) || s[i - 1] == ')' || s[i - 1] == ']')))
            continue;
        for (j = i + 1; j < n && word(s[j]); j++)
            ;
        if (s[j] == '(')
            s[i] = '$';
    }
}

static void report(JSContext *ctx, JSValue e)
{
    const char *s = JS_ToCString(ctx, e), *t;

    failed = 1;
    printf("%s %s\n", self != NULL ? "In a Worker:" : "Uncaught", s ? s : "(no text)");
    if (s == NULL)
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeCString(ctx, s);
    if (JS_IsError(e)) {
        JSValue v = JS_GetPropertyStr(ctx, e, "stack");

        if (JS_IsString(v) && (t = JS_ToCString(ctx, v)) != NULL) {
            printf("%s\n", t);
            JS_FreeCString(ctx, t);
        }
        JS_FreeValue(ctx, v);
    }
    JS_FreeValue(ctx, e);
}

static JSValue run_file(JSContext *ctx, const char *name)
{
    size_t n;
    char *s = load(name, &n);
    JSValue v;
    int module;

    if (s == NULL)
        return JS_ThrowReferenceError(ctx, "no file %s", name);
    natives(s, n);
    module = strstr(name, ".mjs") != NULL || strncmp(s, "// MODULE", 9) == 0 || strstr(s, "\n// MODULE") != NULL;
    v = JS_Eval(ctx, s, n, name, module ? JS_EVAL_TYPE_MODULE : JS_EVAL_TYPE_GLOBAL);
    free(s);
    return v;
}

static JSValue sh_print(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    int i;

    for (i = 0; i < argc; i++) {
        const char *s = JS_ToCString(ctx, argv[i]);

        if (s == NULL)
            return JS_EXCEPTION;
        printf("%s%s", i ? " " : "", s);
        JS_FreeCString(ctx, s);
    }
    printf("\n");
    return JS_UNDEFINED;
}

static JSValue sh_gc(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JS_RunGC(JS_GetRuntime(ctx));
    return JS_UNDEFINED;
}

static JSValue sh_quit(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    int rc = 0;

    if (argc > 0)
        JS_ToInt32(ctx, &rc, argv[0]);
    fflush(stdout);
    _Exit(rc);
}

static JSValue sh_hot(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    int what = 0;

    JS_ToInt32(ctx, &what, argv[1]);
    return JS_NewInt32(ctx, JS_JITTestFunction(ctx, argv[0], what));
}

static JSValue sh_detach(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JS_DetachArrayBuffer(ctx, argv[0]);
    return JS_UNDEFINED;
}

static JSValue sh_jobs(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSContext *c;
    int r;

    while ((r = JS_ExecutePendingJob(JS_GetRuntime(ctx), &c)) != 0)
        if (r < 0)
            report(c, JS_GetException(c));
    return JS_UNDEFINED;
}

/* read(name, 1): the bytes, and not the text */
static JSValue sh_read(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const char *name = JS_ToCString(ctx, argv[0]);
    size_t n;
    char *s;
    JSValue v;

    if (name == NULL)
        return JS_EXCEPTION;
    s = load(name, &n);
    if (s == NULL)
        v = JS_ThrowReferenceError(ctx, "no file %s", name);
    else if (argc > 1 && JS_ToBool(ctx, argv[1]))
        v = JS_NewArrayBufferCopy(ctx, (uint8_t *)s, n), free(s);
    else
        v = JS_NewStringLen(ctx, s, n), free(s);
    JS_FreeCString(ctx, name);
    return v;
}

static JSValue sh_run(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const char *name = JS_ToCString(ctx, argv[0]);
    JSValue v;

    if (name == NULL)
        return JS_EXCEPTION;
    v = run_file(ctx, name);
    JS_FreeCString(ctx, name);
    return v;
}

static JSContext *new_realm(JSRuntime *rt);

static JSValue sh_realm_new(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    if (nrealms == MAX_REALMS || new_realm(JS_GetRuntime(ctx)) == NULL)
        return JS_ThrowRangeError(ctx, "too many realms");
    return JS_NewInt32(ctx, nrealms - 1);
}

static JSContext *realm_of(JSContext *ctx, JSValueConst v)
{
    int i = -1;

    if (JS_ToInt32(ctx, &i, v) == 0 && i >= 0 && i < nrealms)
        return realms[i];
    JS_ThrowTypeError(ctx, "Invalid realm index");
    return NULL;
}

static JSValue sh_realm_eval(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSContext *c = realm_of(ctx, argv[0]);
    size_t n;
    const char *s = c ? JS_ToCStringLen(ctx, &n, argv[1]) : NULL;
    JSValue v;
    char *t;

    if (s == NULL)
        return JS_EXCEPTION;
    t = malloc(n + 1);
    memcpy(t, s, n + 1);
    JS_FreeCString(ctx, s);
    natives(t, n);
    v = JS_Eval(c, t, n, "(d8)", JS_EVAL_TYPE_GLOBAL);
    free(t);
    return v;
}

static JSValue sh_realm_global(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSContext *c = realm_of(ctx, argv[0]);

    return c ? JS_GetGlobalObject(c) : JS_EXCEPTION;
}

static JSValue sh_realm_current(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    int i;

    for (i = 0; i < nrealms && realms[i] != ctx; i++)
        ;
    return JS_NewInt32(ctx, i);
}

/* the bytes of a module, for SHELL_MODULES */
static JSValue sh_module(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static int n;
    static size_t total;
    size_t size;
    uint8_t *p = JS_GetArrayBuffer(ctx, &size, argv[0]);
    char name[4096];
    FILE *f;

    if (p == NULL)
        return JS_EXCEPTION;
    pthread_mutex_lock(&lock);
    if (n < 400 && total + size <= (size_t)64 << 20) {
        snprintf(name, sizeof(name), "%s/%d.wasm", getenv("SHELL_MODULES"), n);
        if ((f = fopen(name, "wb")) != NULL) {
            fwrite(p, 1, size, f);
            fclose(f);
            n++;
            total += size;
        }
    }
    pthread_mutex_unlock(&lock);
    return JS_UNDEFINED;
}

/* waiters(typed array of 4 or 8 bytes each, index) */
static JSValue sh_waiters(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    size_t off, len, each;
    JSValue b = JS_GetTypedArrayBuffer(ctx, argv[0], &off, &len, &each);
    uint32_t i;
    uint8_t *p;

    if (JS_IsException(b) || JS_ToUint32(ctx, &i, argv[1]))
        return JS_EXCEPTION;
    p = JS_GetArrayBuffer(ctx, &len, b);
    JS_FreeValue(ctx, b);
    return p == NULL ? JS_EXCEPTION : JS_NewInt32(ctx, JS_AtomicsTestWaiters(p + off + i * each));
}

static JSValue sh_can_block(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JS_SetCanBlock(JS_GetRuntime(ctx), JS_ToBool(ctx, argv[0]));
    return JS_UNDEFINED;
}

/* Memory of buffers that are shared: the number of its holders is in front of it. */
static void *shared_alloc(void *opaque, size_t size)
{
    atomic_size_t *p = calloc(1, size + 16);

    if (p != NULL)
        *p = 1;
    return p != NULL ? (char *)p + 16 : NULL;
}
static void shared_free(void *opaque, void *ptr)
{
    atomic_size_t *p = (atomic_size_t *)(void *)((char *)ptr - 16);

    if (!JS_FreeWasmMemory(ptr) && atomic_fetch_sub(p, 1) == 1)
        free(p);
}
static void shared_dup(void *opaque, void *ptr)
{
    if (!JS_DupWasmMemory(ptr))
        atomic_fetch_add((atomic_size_t *)(void *)((char *)ptr - 16), 1);
}

static Thread *thread_of(JSContext *ctx, JSValueConst v)
{
    int32_t i = -1;

    if (JS_IsUndefined(v) && self != NULL)
        return self;
    if (JS_ToInt32(ctx, &i, v) || self != NULL || i < 0 || i >= nthreads) {
        JS_ThrowTypeError(ctx, "no such Worker");
        return NULL;
    }
    return threads[i];
}

static void msg_free(Msg *m)
{
    size_t i;

    for (i = 0; i < m->sab.len; i++)
        shared_free(NULL, m->sab.tab[i]);
    free(m->sab.tab);
    free(m->data);
    free(m);
}

/* workerPost(worker, value): undefined is the one who started this Worker. */
static JSValue sh_worker_post(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    Thread *t = thread_of(ctx, argv[0]);
    Queue *q;
    JSSABTab sab;
    uint8_t *data;
    size_t len, i;
    Msg *m;

    if (t == NULL)
        return JS_EXCEPTION;
    data = JS_WriteObject2(ctx, &len, argv[1], JS_WRITE_OBJ_SAB | JS_WRITE_OBJ_REFERENCE, &sab);
    if (data == NULL)
        return JS_EXCEPTION;
    m = calloc(1, sizeof(*m));
    m->data = malloc(len);
    memcpy(m->data, data, len);
    m->len = len;
    m->sab.tab = malloc((sab.len + 1) * sizeof(*sab.tab));
    for (i = 0; i < sab.len; i++)
        shared_dup(NULL, m->sab.tab[i] = sab.tab[i]);
    m->sab.len = sab.len;
    js_free(ctx, sab.tab);
    js_free(ctx, data);
    q = t == self ? &t->out : &t->in;
    pthread_mutex_lock(&t->lock);
    *q->last = m;
    q->last = &m->next;
    pthread_cond_broadcast(&t->change);
    pthread_mutex_unlock(&t->lock);
    return JS_UNDEFINED;
}

/* workerGet(worker, wait): the next message as [value]; without one null, or undefined when the Worker is over. */
static JSValue sh_worker_get(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    Thread *t = thread_of(ctx, argv[0]);
    int wait = JS_ToBool(ctx, argv[1]), over;
    Queue *q;
    JSValue v, a;
    Msg *m;

    if (t == NULL)
        return JS_EXCEPTION;
    q = t == self ? &t->in : &t->out;
    pthread_mutex_lock(&t->lock);
    while ((m = q->first) == NULL && !(over = t->over || (t == self && t->quit)) && wait)
        pthread_cond_wait(&t->change, &t->lock);
    if (m != NULL && (q->first = m->next) == NULL)
        q->last = &q->first;
    pthread_mutex_unlock(&t->lock);
    if (m == NULL)
        return over ? JS_UNDEFINED : JS_NULL;
    v = JS_ReadObject(ctx, m->data, m->len, JS_READ_OBJ_SAB | JS_READ_OBJ_REFERENCE);
    msg_free(m);
    if (JS_IsException(v))
        return v;
    a = JS_NewArray(ctx);
    JS_SetPropertyUint32(ctx, a, 0, v);
    return a;
}

static JSContext *new_realm(JSRuntime *rt);
static JSRuntime *new_runtime(void);
static void run_timers(JSContext *ctx, const char *name);
static void turn(JSContext *ctx);

static int stop_thread(JSContext *ctx, void *opaque) { return ((Thread *)opaque)->quit; }

static void *thread_main(void *opaque)
{
    Thread *t = opaque;
    JSRuntime *rt;
    JSContext *ctx;
    JSValue v;
    int i;

    self = t;
    rt = new_runtime();
    JS_SetInterruptHandler(rt, stop_thread, t);
    ctx = new_realm(rt);
    v = JS_Eval(ctx, t->source, strlen(t->source), "Worker", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(v)) {
        v = JS_GetException(ctx);
        if (!t->quit)
            report(ctx, JS_DupValue(ctx, v));
    }
    JS_FreeValue(ctx, v);
    turn(ctx);
    run_timers(ctx, "serve");
    while (nrejected > 0)
        JS_FreeValue(ctx, rejected[--nrejected]);
    for (i = 0; i < nrealms; i++)
        JS_FreeContext(realms[i]);
    JS_FreeRuntime(rt);
    pthread_mutex_lock(&t->lock);
    t->over = 1;
    pthread_cond_broadcast(&t->change);
    pthread_mutex_unlock(&t->lock);
    return NULL;
}

/* workerNew(source): its number */
static JSValue sh_worker_new(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const char *s;
    Thread *t;
    pthread_attr_t attr;
    pthread_t id;

    if (self != NULL || nthreads == (int)countof(threads))
        return JS_ThrowRangeError(ctx, "too many Workers, or one in another");
    s = JS_ToCString(ctx, argv[0]);
    if (s == NULL)
        return JS_EXCEPTION;
    t = calloc(1, sizeof(*t));
    pthread_mutex_init(&t->lock, NULL);
    pthread_cond_init(&t->change, NULL);
    t->in.last = &t->in.first;
    t->out.last = &t->out.first;
    t->source = strdup(s);
    JS_FreeCString(ctx, s);
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 8 << 20);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&id, &attr, thread_main, t) != 0)
        return JS_ThrowInternalError(ctx, "no thread");
    threads[nthreads] = t;
    return JS_NewInt32(ctx, nthreads++);
}

/* workerEnd(worker, wait). One that sleeps in Atomics.wait stays there. */
static JSValue sh_worker_end(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    Thread *t = thread_of(ctx, argv[0]);
    struct timespec until;

    if (t == NULL)
        return JS_EXCEPTION;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += 5;
    pthread_mutex_lock(&t->lock);
    t->quit = 1;
    pthread_cond_broadcast(&t->change);
    while (t != self && JS_ToBool(ctx, argv[1]) && !t->over && pthread_cond_timedwait(&t->change, &t->lock, &until) == 0)
        ;
    pthread_mutex_unlock(&t->lock);
    return JS_UNDEFINED;
}

static const JSCFunctionListEntry funcs[] = {
    JS_CFUNC_DEF("print", 1, sh_print),
    JS_CFUNC_DEF("gc", 0, sh_gc),
    JS_CFUNC_DEF("quit", 1, sh_quit),
    JS_CFUNC_DEF("hot", 2, sh_hot),
    JS_CFUNC_DEF("detach", 1, sh_detach),
    JS_CFUNC_DEF("jobs", 0, sh_jobs),
    JS_CFUNC_DEF("read", 2, sh_read),
    JS_CFUNC_DEF("run", 1, sh_run),
    JS_CFUNC_DEF("realmNew", 0, sh_realm_new),
    JS_CFUNC_DEF("realmEval", 2, sh_realm_eval),
    JS_CFUNC_DEF("realmGlobal", 1, sh_realm_global),
    JS_CFUNC_DEF("realmCurrent", 0, sh_realm_current),
    JS_CFUNC_DEF("canBlock", 1, sh_can_block),
    JS_CFUNC_DEF("waiters", 2, sh_waiters),
    JS_CFUNC_DEF("workerNew", 1, sh_worker_new),
    JS_CFUNC_DEF("workerPost", 2, sh_worker_post),
    JS_CFUNC_DEF("workerGet", 2, sh_worker_get),
    JS_CFUNC_DEF("workerEnd", 2, sh_worker_end),
};

static JSContext *new_realm(JSRuntime *rt)
{
    JSContext *ctx = JS_NewContext(rt);
    JSValue g, o, v;

    if (ctx == NULL)
        return NULL;
    realms[nrealms++] = ctx;
    g = JS_GetGlobalObject(ctx);
    o = JS_NewObject(ctx);
    JS_SetPropertyFunctionList(ctx, o, funcs, countof(funcs));
    if (getenv("SHELL_MODULES") != NULL)
        JS_SetPropertyStr(ctx, o, "module", JS_NewCFunction(ctx, sh_module, "module", 1));
    JS_SetPropertyStr(ctx, o, "isWorker", JS_NewBool(ctx, self != NULL));
    JS_SetPropertyStr(ctx, g, "$sh", o);
    JS_FreeValue(ctx, g);
    v = run_file(ctx, prelude);
    if (JS_IsException(v))
        report(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, v);
    return ctx;
}

/* Every name is a path from the folder of the importing file, as in d8, except those of data. */
static char *module_name(JSContext *ctx, const char *base, const char *name, void *opaque)
{
    char path[4096], *s = path, *t = path;
    const char *slash = strrchr(base, '/');

    if (name[0] == '/' || strncmp(name, "data:", 5) == 0)
        return js_strdup(ctx, name);
    if (slash != NULL)
        snprintf(path, sizeof(path), "%.*s/%s", (int)(slash - base), base, name);
    else
        snprintf(path, sizeof(path), "%s/%s", root, name);
    while (*s) {        /* without . and .. */
        if (strncmp(s, "/./", 3) == 0) {
            s += 2;
        } else if (strncmp(s, "/../", 4) == 0 && t > path) {
            s += 3;
            while (t > path && *--t != '/')
                ;
        } else {
            *t++ = *s++;
        }
    }
    *t = 0;
    return js_strdup(ctx, path);
}

static int value_module_init(JSContext *ctx, JSModuleDef *m)
{
    return JS_SetModuleExport(ctx, m, "default", JS_GetModulePrivateValue(ctx, m));
}

/* The module whose default export is the value of a JSON file, or a text. */
static JSModuleDef *value_module(JSContext *ctx, const char *name, JSValue v)
{
    JSModuleDef *m;

    if (JS_IsException(v))
        return NULL;
    m = JS_NewCModule(ctx, name, value_module_init);
    if (m == NULL) {
        JS_FreeValue(ctx, v);
        return NULL;
    }
    JS_AddModuleExport(ctx, m, "default");
    JS_SetModulePrivateValue(ctx, m, v);
    return m;
}

/* the text of data:text/javascript,TEXT */
static char *data_text(const char *name, size_t *plen)
{
    const char *s = strchr(name, ',');
    char *r, *t;
    unsigned c;

    if (s == NULL || strncmp(name, "data:text/javascript", 20) != 0)
        return NULL;
    r = t = malloc(strlen(s));
    for (s++; *s; s++) {
        if (*s == '%' && sscanf(s + 1, "%2x", &c) == 1 && s[2])
            *t++ = c, s += 2;
        else
            *t++ = *s;
    }
    *t = 0;
    *plen = t - r;
    return r;
}

static JSModuleDef *load_module(JSContext *ctx, const char *name, void *opaque, JSValueConst attributes)
{
    size_t n;
    char *s = strncmp(name, "data:", 5) == 0 ? data_text(name, &n) : load(name, &n);
    JSModuleDef *m;
    JSValue v;
    const char *type = NULL;

    if (s == NULL) {
        JS_ThrowReferenceError(ctx, "could not load module '%s'", name);
        return NULL;
    }
    if (JS_IsObject(attributes)) {
        v = JS_GetPropertyStr(ctx, attributes, "type");
        if (!JS_IsUndefined(v))
            type = JS_ToCString(ctx, v);
        JS_FreeValue(ctx, v);
    }
    if (type != NULL) {
        int json = strcmp(type, "json") == 0, text = strcmp(type, "text") == 0;

        JS_FreeCString(ctx, type);
        m = json ? value_module(ctx, name, JS_ParseJSON(ctx, s, n, name)) : text ? value_module(ctx, name, JS_NewStringLen(ctx, s, n)) : NULL;
        free(s);
        if (!json && !text)
            JS_ThrowTypeError(ctx, "invalid module type");
        return m;
    }
    natives(s, n);
    v = JS_Eval(ctx, s, n, name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    free(s);
    if (JS_IsException(v))
        return NULL;
    m = JS_VALUE_GET_PTR(v);
    JS_FreeValue(ctx, v);
    return m;
}

static void on_reject(JSContext *ctx, JSValueConst promise, JSValueConst reason, bool handled, void *opaque)
{
    int i;

    if (!handled && nrejected < (int)countof(rejected)) {
        rejected[nrejected++] = JS_DupValue(ctx, promise);
        return;
    }
    for (i = 0; i < nrejected; i++) {
        if (JS_VALUE_GET_PTR(rejected[i]) == JS_VALUE_GET_PTR(promise)) {
            JS_FreeValue(ctx, rejected[i]);
            rejected[i] = rejected[--nrejected];
            return;
        }
    }
}

static void turn(JSContext *ctx)
{
    JS_FreeValue(ctx, sh_jobs(ctx, JS_UNDEFINED, 0, NULL));
    while (nrejected > 0) {
        JSValue p = rejected[--nrejected];

        if (getenv("SHELL_REJECTIONS") == NULL)
            report(ctx, JS_PromiseResult(ctx, p));
        JS_FreeValue(ctx, p);
    }
}

static JSRuntime *new_runtime(void)
{
    static const JSSharedArrayBufferFunctions shared = { .sab_alloc = shared_alloc, .sab_free = shared_free, .sab_dup = shared_dup };
    JSRuntime *rt = JS_NewRuntime();

    JS_SetMemoryLimit(rt, (size_t)1200 << 20);
    JS_SetMaxStackSize(rt, 6 << 20);
    JS_SetCanBlock(rt, true);
    JS_SetSharedArrayBufferFunctions(rt, &shared);
    JS_SetModuleLoaderFunc2(rt, module_name, load_module, NULL, NULL);
    JS_SetHostPromiseRejectionTracker(rt, on_reject, NULL);
    return rt;
}

/* Settles the promises of Atomics.waitAsync that are due, or if `wait` the next ones that have a timeout. False: there is none of these. */
static int settle_waits(JSContext *ctx, int wait)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    int64_t left;

    for (;;) {
        if (JS_SettleAsyncWaits(rt) > 0) {
            turn(ctx);
            return 1;
        }
        left = JS_NextAsyncWait(rt);
        if (!wait || left < 0 || left == INT64_MAX || (self != NULL && self->quit))
            return 0;
        /* another thread may notify it before */
        usleep(left < 5000000 ? left / 1000 + 1 : 5000);
    }
}

/* Calls $sh[name] until it says that there is no more to do. */
static void run_timers(JSContext *ctx, const char *name)
{
    JSValue g = JS_GetGlobalObject(ctx), sh = JS_GetPropertyStr(ctx, g, "$sh"), f, v;
    int more;

    do {
        f = JS_GetPropertyStr(ctx, sh, name);
        v = JS_Call(ctx, f, JS_UNDEFINED, 0, NULL);
        JS_FreeValue(ctx, f);
        more = JS_IsException(v) ? !failed++ : JS_ToBool(ctx, v); /* a second error ends it */
        if (JS_IsException(v)) {
            v = JS_GetException(ctx);
            if (self == NULL || !self->quit)
                report(ctx, JS_DupValue(ctx, v));
        }
        JS_FreeValue(ctx, v);
        turn(ctx);
        more |= settle_waits(ctx, !more);
    } while (more && (self == NULL || !self->quit));
    JS_FreeValue(ctx, sh);
    JS_FreeValue(ctx, g);
}

int main(int argc, char **argv)
{
    JSRuntime *rt;
    JSContext *ctx;
    JSValue v;
    int i;

    if (argc < 4)
        return 2;
    root = argv[1];
    prelude = argv[2];
    setvbuf(stdout, NULL, _IOLBF, 1 << 16);
    rt = new_runtime();
    ctx = new_realm(rt);
    for (i = 3; i < argc && !failed; i++) {
        v = run_file(ctx, argv[i]);
        if (JS_IsException(v))
            report(ctx, JS_GetException(ctx));
        JS_FreeValue(ctx, v);
        turn(ctx);
    }
    /* timers: one at a time, in the order of their times, without waiting; and messages of Workers that have an `onmessage` */
    run_timers(ctx, "timer");
    JS_RunGC(rt);
    fflush(stdout);
#if defined(QJS_WASM) && QJS_WASM
    if (getenv("SHELL_UNIT") != NULL)
        fprintf(stderr, "wasm unit %d\n", JS_GetWasmUnitState(rt));
#endif
    if (getenv("SHELL_LEAKS") == NULL)
        _Exit(failed);
    for (i = 0; i < nrealms; i++)
        JS_FreeContext(realms[i]);
    JS_FreeRuntime(rt);
    return failed;
}
