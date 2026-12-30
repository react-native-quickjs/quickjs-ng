/* The program that Fuzzilli (github.com/googleprojectzero/fuzzilli) starts: it gets one test program after the other over file descriptors 100 to
   103, runs each in a runtime of its own and answers with how it ended. tests/fuzzilli/build.sh builds it; the engine's files count the edges they
   take (-fsanitize-coverage=trace-pc-guard), this one does not.
       reprl --reprl        as Fuzzilli starts it
       reprl FILE...        to see what a program it has found does */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "quickjs.h"
#if QJS_EMBED
#include "quickjs-embed.h"
#endif

enum { CTRL_IN = 100, CTRL_OUT = 101, DATA_IN = 102, DATA_OUT = 103 };

/* the size libcoverage maps */
#define SHM_SIZE 0x200000
#define MAX_EDGES ((SHM_SIZE - 4) * 8)

struct coverage {
    uint32_t num_edges;
    unsigned char edges[];
};
static struct coverage *cov;
static uint32_t *guards, *guards_end;

static void reset_edges(void)
{
    uint32_t n = 0, *g;

    for (g = guards; g < guards_end && n < MAX_EDGES - 1; g++)
        *g = ++n;
}

void __sanitizer_cov_trace_pc_guard_init(uint32_t *start, uint32_t *stop)
{
    const char *key = getenv("SHM_ID");
    int fd;

    if (start == stop || guards == start)
        return;
    if (guards != NULL) {
        fprintf(stderr, "coverage of more than one module\n");
        _exit(1);
    }
    guards = start;
    guards_end = stop;
    if (key == NULL) {
        cov = calloc(1, SHM_SIZE);
    } else {
        fd = shm_open(key, O_RDWR, 0600);
        cov = fd < 0 ? MAP_FAILED : mmap(NULL, SHM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (cov == MAP_FAILED) {
            fprintf(stderr, "no shared memory %s: %s\n", key, strerror(errno));
            _exit(1);
        }
    }
    reset_edges();
    cov->num_edges = stop - start;
}

/* an edge counts once for each program */
void __sanitizer_cov_trace_pc_guard(uint32_t *guard)
{
    uint32_t i = *guard;

    if (i == 0)
        return;
    cov->edges[i / 8] |= 1 << (i % 8);
    *guard = 0;
}

static void read_all(int fd, void *buf, size_t n)
{
    char *p = buf;

    while (n > 0) {
        ssize_t k = read(fd, p, n);

        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0)
            _exit(0);           /* the fuzzer is gone */
        p += k;
        n -= k;
    }
}

static void write_all(int fd, const void *buf, size_t n)
{
    const char *p = buf;

    while (n > 0) {
        ssize_t k = write(fd, p, n);

        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0)
            _exit(1);
        p += k;
        n -= k;
    }
}

static int out_fd = 1;

/* fuzzilli("FUZZILLI_PRINT", text) and fuzzilli("FUZZILLI_CRASH", kind): with the second it makes sure that it sees crashes */
static JSValue f_fuzzilli(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const char *what = JS_ToCString(ctx, argv[0]), *s;
    int kind = 0;

    if (what == NULL)
        return JS_EXCEPTION;
    if (!strcmp(what, "FUZZILLI_CRASH")) {
        if (JS_ToInt32(ctx, &kind, argv[1])) {
            JS_FreeCString(ctx, what);
            return JS_EXCEPTION;
        }
        if (kind == 0)
            *(volatile int *)0x41414141 = 0x1337;
        fprintf(stderr, "asked to stop\n");
        abort();
    }
    if (!strcmp(what, "FUZZILLI_PRINT")) {
        s = JS_ToCString(ctx, argv[1]);
        if (s == NULL) {
            JS_FreeCString(ctx, what);
            return JS_EXCEPTION;
        }
        write_all(out_fd, s, strlen(s));
        write_all(out_fd, "\n", 1);
        JS_FreeCString(ctx, s);
    }
    JS_FreeCString(ctx, what);
    return JS_UNDEFINED;
}

static JSValue f_gc(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JS_RunGC(JS_GetRuntime(ctx));
    return JS_UNDEFINED;
}

/* jitWatch(f): what f sees is noted from now on */
static JSValue f_watch(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JS_JITTestFunction(ctx, argv[0], 1);
    return JS_UNDEFINED;
}

/* jitCompile(f, n): f is compiled with what was seen, however little that is. With n its code goes back to the interpreter at every nth check, as if
   that had failed. */
static JSValue f_compile(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    int n = 0;

    if (JS_ToInt32(ctx, &n, argv[1]))
        return JS_EXCEPTION;
    JS_JITTestFunction(ctx, argv[0], 2 | (n & 1023) << 2);
    return JS_UNDEFINED;
}

static JSValue f_print(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const char *s = JS_ToCString(ctx, argv[0]);

    if (s == NULL)
        return JS_EXCEPTION;
    puts(s);
    JS_FreeCString(ctx, s);
    return JS_UNDEFINED;
}

static const JSCFunctionListEntry funcs[] = {
    JS_CFUNC_DEF("fuzzilli", 2, f_fuzzilli),
    JS_CFUNC_DEF("gc", 0, f_gc),
    JS_CFUNC_DEF("jitWatch", 1, f_watch),
    JS_CFUNC_DEF("jitCompile", 2, f_compile),
    JS_CFUNC_DEF("print", 1, f_print),
};

static void report(JSContext *ctx)
{
    JSValue e = JS_GetException(ctx);
    const char *s = JS_ToCString(ctx, e);

    printf("Uncaught %s\n", s ? s : "(no text)");
    if (s == NULL)
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, e);
}

/* 1 when the program ends with an error */
static int run(const char *src, size_t n)
{
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx, *c;
    JSValue g, v;
    int failed = 0, r, jobs = 0;

    if (rt == NULL)
        return 1;
    JS_SetMemoryLimit(rt, (size_t)512 << 20);
    ctx = JS_NewContext(rt);
    if (ctx == NULL) {
        JS_FreeRuntime(rt);
        return 1;
    }
    g = JS_GetGlobalObject(ctx);
    JS_SetPropertyFunctionList(ctx, g, funcs, sizeof(funcs) / sizeof(funcs[0]));
    JS_FreeValue(ctx, g);
#if QJS_EMBED
    /* a script of the host: only then do errors read its text for the names in their messages */
    QJSSource source = { .text = src, .len = n, .name = JS_UNDEFINED, .source_map_url = JS_UNDEFINED, .host_data = JS_UNDEFINED };
    v = JS_CompileScript(ctx, &source, NULL, 0);
    if (!JS_IsException(v)) {
        JSValue script = v;

        v = JS_RunScript(ctx, script);
        JS_FreeValue(ctx, script);
    }
#else
    v = JS_Eval(ctx, src, n, "program", JS_EVAL_TYPE_GLOBAL);
#endif
    if (JS_IsException(v)) {
        report(ctx);
        failed = 1;
    }
    JS_FreeValue(ctx, v);
    while (jobs++ < 10000 && (r = JS_ExecutePendingJob(rt, &c)) != 0) {
        if (r < 0) {
            report(c);
            failed = 1;
        }
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);         /* stops the program when an object is left over */
    return failed;
}

static int reprl(void)
{
    char helo[4];

    write_all(CTRL_OUT, "HELO", 4);
    read_all(CTRL_IN, helo, 4);
    if (memcmp(helo, "HELO", 4) != 0) {
        fprintf(stderr, "not started by Fuzzilli\n");
        return 1;
    }
    out_fd = DATA_OUT;
    for (;;) {
        char action[4], *src;
        uint64_t n;
        int status;

        read_all(CTRL_IN, action, 4);
        if (memcmp(action, "exec", 4) != 0) {
            fprintf(stderr, "unknown action\n");
            return 1;
        }
        read_all(CTRL_IN, &n, 8);
        src = malloc(n + 1);
        if (src == NULL)
            return 1;
        read_all(DATA_IN, src, n);
        src[n] = 0;
        reset_edges();
        status = run(src, n) << 8;      /* as waitpid gives an exit code */
        free(src);
        fflush(stdout);
        fflush(stderr);
        write_all(CTRL_OUT, &status, 4);
    }
}

int main(int argc, char **argv)
{
    int i, failed = 0;

    if (argc == 2 && !strcmp(argv[1], "--reprl"))
        return reprl();
    for (i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb");
        char *s = malloc(1 << 20);
        size_t n;

        if (f == NULL || s == NULL) {
            fprintf(stderr, "cannot read %s\n", argv[i]);
            return 2;
        }
        n = fread(s, 1, (1 << 20) - 1, f);
        s[n] = 0;
        fclose(f);
        failed |= run(s, n);
        free(s);
    }
    return failed;
}
