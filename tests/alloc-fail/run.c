/* alloc-fail [-j JOBS] [-s STEP] [-t SECONDS] [-v] [-m once|on] [-at N] SCRIPT...
 *
 * Runs each script again and again, and lets another request for memory fail each time: only that one (once), or it and all that follow (on). The script
 * leaves a string in the global variable `out`. Afterwards
 * - the process is alive, and nothing hangs;
 * - the script has ended with the error for a lack of memory, or `out` is what it is without a failure;
 * - the same context runs the script again, with the right `out` (a module: another context);
 * - nothing is left when the runtime is freed.
 * A script whose name starts with "module" is a module. With "store" the runtime has a store for large strings (JS_SetLargeStore), and all of them are moved
 * there whenever another one is made or read; needs QJS_ENV_VARS=ON. -s: only every STEP-th request; -at: only request N, in this process, for a debugger: break at
 * alloc_failed_here. -v: where the request was made. Needs a build with QJS_FAIL_ALLOC=ON.
 */
#include <errno.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#if defined(__GLIBC__) || defined(__APPLE__)
#include <execinfo.h>
#define HAVE_BACKTRACE 1
#endif
#include "../../quickjs.h"

#if defined(__APPLE__)
#include <malloc/malloc.h>
#define usable(p) malloc_size(p)
#else
#include <malloc.h>
#define usable(p) malloc_usable_size((void *)(p))
#endif

enum { MAX_JOBS = 64, FRAMES = 24 };

typedef struct Shared {
    _Atomic uint64_t at[MAX_JOBS];      /* the request that each process is trying */
    _Atomic uint64_t runs, bad;
    void *where[MAX_JOBS][FRAMES];      /* who made it */
    int nwhere[MAX_JOBS];
} Shared;

static Shared *sh;
static int job, verbose, seconds = 20;
static int64_t held;                    /* blocks of the runtime in use */
static const char *name;

static void *m_calloc(void *o, size_t n, size_t size) { void *p = calloc(n, size); held += p != NULL; return p; }
static void *m_malloc(void *o, size_t size) { void *p = malloc(size); held += p != NULL; return p; }
static void m_free(void *o, void *p) { held -= p != NULL; free(p); }
static void *m_realloc(void *o, void *p, size_t size)
{
    void *q = realloc(p, size);

    held += p == NULL && q != NULL;
    return q;
}
static size_t m_usable(const void *p) { return usable(p); }
static const JSMallocFunctions funcs = { m_calloc, m_malloc, m_free, m_realloc, m_usable };

__attribute__((noinline)) void alloc_failed_here(void)
{
#if HAVE_BACKTRACE
    if (sh != NULL && sh->nwhere[job] == 0)
        sh->nwhere[job] = backtrace(sh->where[job], FRAMES);
#endif
    __asm__ volatile("" ::: "memory");
}

static char *load(const char *file, size_t *len)
{
    FILE *f = fopen(file, "rb");
    char *s = malloc(1 << 20);

    if (f == NULL || s == NULL) {
        perror(file);
        exit(2);
    }
    *len = fread(s, 1, (1 << 20) - 1, f);
    s[*len] = 0;
    fclose(f);
    return s;
}

/* What a run ended with: 0 done, 1 out of memory, 2 another error, whose text is in `err`. */
static int take_error(JSContext *ctx, char *err, size_t size)
{
    JSValue e = JS_GetException(ctx);
    int lost = JS_IsUncatchableError(e);
    const char *s = JS_ToCString(ctx, e);

    snprintf(err, size, "%s", s != NULL ? s : "(no text)");
    if (s != NULL)
        JS_FreeCString(ctx, s);
    else
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, e);
    return lost && strstr(err, "out of memory") != NULL ? 1 : 2;
}

static int run(JSContext *ctx, const char *src, size_t len, int module, char *err, size_t size)
{
    JSValue v = JS_Eval(ctx, src, len, name, module ? JS_EVAL_TYPE_MODULE : JS_EVAL_TYPE_GLOBAL);
    JSContext *c;
    int r = 0, k, i;

    if (JS_IsException(v))
        r = take_error(ctx, err, size);
    for (i = 0; i < 100000; i++) {
        k = JS_ExecutePendingJob(JS_GetRuntime(ctx), &c);
        if (k == 0)
            break;
        if (k < 0 && (k = take_error(ctx, err, size)) > r)
            r = k;
    }
    if (!JS_IsException(v) && module && JS_PromiseState(ctx, v) == JS_PROMISE_REJECTED && r == 0) {
        JSValue e = JS_PromiseResult(ctx, v);

        JS_Throw(ctx, e);
        r = take_error(ctx, err, size);
    }
    JS_FreeValue(ctx, v);
    return r;
}

static int get_out(JSContext *ctx, char *buf, size_t size)
{
    JSValue g = JS_GetGlobalObject(ctx), v = JS_GetPropertyStr(ctx, g, "out");
    const char *s = JS_ToCString(ctx, v);

    snprintf(buf, size, "%s", s != NULL ? s : "(none)");
    if (s != NULL)
        JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, v);
    JS_FreeValue(ctx, g);
    return s != NULL;
}

static JSModuleDef *load_module(JSContext *ctx, const char *file, void *opaque)
{
    static const char src[] = "export let a = [1, 2, 3].map((x) => x * 2); export default class B { get c() { return a.length; } } export * as self from 'dep';";
    JSValue f = JS_Eval(ctx, src, sizeof(src) - 1, file, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    JSModuleDef *m;

    if (JS_IsException(f))
        return NULL;
    m = JS_VALUE_GET_PTR(f);
    JS_FreeValue(ctx, f);
    return m;
}

static JSMemoryAction no_more(JSRuntime *rt, size_t used, size_t *limit, void *opaque) { return JS_MEMORY_STOP; }

static int store_put(void *o, const void *data, size_t size, uint64_t *id)
{
    void *p = malloc(size);

    memcpy(p, data, size);
    *id = (uintptr_t)p;
    held++;
    return 0;
}
static int store_get(void *o, uint64_t id, size_t offset, void *data, size_t size) { memcpy(data, (char *)(uintptr_t)id + offset, size); return 0; }
static void store_drop(void *o, uint64_t id) { free((void *)(uintptr_t)id); held--; }

/* One run with request `at` failing. The count of requests, or 0 and the text of what is wrong. */
static uint64_t attempt(const char *src, size_t len, int module, uint64_t at, int all, char *want, size_t size, char *bad)
{
    JSRuntime *rt;
    JSContext *ctx;
    char err[400] = "", out[4096];
    uint64_t n;
    int r;

    held = 0;
    *bad = 0;
    rt = JS_NewRuntime2(&funcs, NULL);
    JS_SetModuleLoaderFunc(rt, NULL, load_module, NULL);
    ctx = JS_NewContext(rt);
    JS_SetMemoryHandler(rt, no_more, NULL);         /* so there is a reserve, which goes when the first request fails */
    if (strncmp(name, "store", 5) == 0) {
        static const JSLargeStore store = { store_put, store_get, store_drop, NULL };

        setenv("QJS_LARGE_ALL", "1", 1);
        JS_SetMemoryTarget(rt, 3 << 20);
        JS_SetLargeStore(rt, &store, 4096);
    }
    JS_FailAlloc(rt, at, all);
    r = run(ctx, src, len, module, err, sizeof(err));
    n = JS_CountAllocs(rt);
    JS_FailAlloc(rt, 0, 0);
    if (at == 0) {
        get_out(ctx, want, size);
        if (r != 0)
            snprintf(bad, 600, "fails by itself: %s", err);
    } else if (r == 2) {
        snprintf(bad, 600, "another error: %s", err);
    } else if (r == 0 && (get_out(ctx, out, sizeof(out)), strcmp(out, want) != 0)) {
        snprintf(bad, 600, "ends without an error, and out is %.200s", out);
    }
    if (*bad == 0) {
        if (module) {       /* a context keeps a module that has failed: that is how it fails again */
            JS_FreeContext(ctx);
            ctx = JS_NewContext(rt);
        }
        r = run(ctx, src, len, module, err, sizeof(err));
        get_out(ctx, out, sizeof(out));
        if (r != 0)
            snprintf(bad, 600, "the next run fails: %s", err);
        else if (strcmp(out, want) != 0)
            snprintf(bad, 600, "the next run's out is %.200s", out);
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    if (*bad == 0 && held != 0)
        snprintf(bad, 600, "%lld blocks are left", (long long)held);
    return n;
}

static void report(int k, const char *mode, uint64_t at, const char *what)
{
    int i;

    atomic_fetch_add(&sh->bad, 1);
    flockfile(stdout);
    printf("FAIL %s %s %llu: %s\n", name, mode, (unsigned long long)at, what);
#if HAVE_BACKTRACE
    if (verbose) {
        fflush(stdout);
        for (i = 0; i < 1; i++)
            backtrace_symbols_fd(sh->where[k], sh->nwhere[k], 1);
    }
#endif
    fflush(stdout);
    funlockfile(stdout);
}

int main(int argc, char **argv)
{
    int jobs = 4, step = 1, i, k, m, modes = 3, left;
    uint64_t only = 0;
    struct timespec t0, t1;

    sh = mmap(NULL, sizeof(*sh), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    js_alloc_failed = alloc_failed_here;
    for (i = 1; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-v"))
            verbose = 1;
        else if (i + 1 >= argc)
            break;
        else if (!strcmp(argv[i], "-j"))
            jobs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-s"))
            step = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-t"))
            seconds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-at"))
            only = strtoull(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "-m"))
            modes = strcmp(argv[++i], "once") == 0 ? 1 : 2;
    }
    if (jobs < 1 || jobs > MAX_JOBS || step < 1)
        return 2;
    for (; i < argc; i++) {
        size_t len;
        char *src = load(argv[i], &len), want[4096], bad[600];
        int module;
        uint64_t n, runs0 = sh->runs, bad0 = sh->bad;

        name = strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i];
        module = strncmp(name, "module", 6) == 0;
        /* in a process of its own, as the others are: what a process does once is done in each */
        n = attempt(src, len, module, 0, 0, want, sizeof(want), bad);
        if (*bad) {
            report(0, "-", 0, bad);
            continue;
        }
        if (only != 0) {
            for (m = 0; m < 2; m++)
                if (modes >> m & 1) {
                    sh->nwhere[0] = 0;
                    attempt(src, len, module, only, m, want, sizeof(want), bad);
                    printf("%s %s %llu of %llu: %s\n", name, m ? "on" : "once", (unsigned long long)only, (unsigned long long)n, *bad ? bad : "ok");
                }
            continue;
        }
        clock_gettime(CLOCK_MONOTONIC, &t0);
        for (m = 0; m < 2; m++) {
            pid_t pid[MAX_JOBS];

            if (!(modes >> m & 1))
                continue;
            for (k = 0; k < jobs; k++) {
                sh->at[k] = 1 + (uint64_t)k * step;
                pid[k] = 0;
            }
            left = jobs;
            while (left > 0) {
                int st;
                pid_t p;

                for (k = 0; k < jobs; k++) {
                    if (pid[k] != 0)
                        continue;
                    if (sh->at[k] > n + 3) {    /* it may ask a few times more after a failure */
                        pid[k] = -1;
                        left--;
                        continue;
                    }
                    fflush(stdout);
                    if ((pid[k] = fork()) == 0) {
                        job = k;
                        for (; sh->at[k] <= n + 3; sh->at[k] += (uint64_t)jobs * step) {
                            sh->nwhere[k] = 0;
                            alarm(seconds);
                            attempt(src, len, module, sh->at[k], m, want, sizeof(want), bad);
                            atomic_fetch_add(&sh->runs, 1);
                            if (*bad)
                                report(k, m ? "on" : "once", sh->at[k], bad);
                        }
                        fflush(stdout);
                        _exit(0);
                    }
                }
                if (left == 0 || (p = wait(&st)) < 0)
                    break;
                for (k = 0; k < jobs && pid[k] != p; k++)
                    ;
                if (k == jobs)
                    continue;
                pid[k] = 0;
                if (WIFSIGNALED(st) || WEXITSTATUS(st) != 0) {
                    if (WIFSIGNALED(st))
                        snprintf(bad, sizeof(bad), WTERMSIG(st) == SIGALRM ? "takes too long" : "ends with signal %d", WTERMSIG(st));
                    else
                        snprintf(bad, sizeof(bad), "ends with exit code %d", WEXITSTATUS(st));
                    report(k, m ? "on" : "once", sh->at[k], bad);
                    sh->at[k] += (uint64_t)jobs * step;
                }
            }
        }
        clock_gettime(CLOCK_MONOTONIC, &t1);
        printf("%s: %llu requests, %llu runs, %llu bad, %.1f s\n", name, (unsigned long long)n, (unsigned long long)(sh->runs - runs0),
               (unsigned long long)(sh->bad - bad0), (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9);
        fflush(stdout);
        free(src);
    }
    return sh->bad != 0;
}
