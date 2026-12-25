/* The tables of the collector (roots, work lists, the scan of the native stack) come from realloc, not from the runtime's allocator. Here realloc
   fails: once, at each of its calls in turn, and for good from that call on. A program that keeps some of what it makes and drops the rest must give
   the same text, and freeing the runtime must leave nothing. Needs glibc (__libc_realloc) and a build without a sanitizer. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "quickjs.h"

extern void *__libc_realloc(void *, size_t);
static long calls, fail_at, blocks;
static int for_good, refused;

void *realloc(void *p, size_t n)
{
    calls++;
    if (fail_at && (calls == fail_at || (for_good && calls > fail_at))) {
        refused++;
        return NULL;
    }
    return __libc_realloc(p, n);
}

/* the runtime's own memory never fails, and is counted */
static void *t_calloc(void *o, size_t n, size_t z) { void *p = calloc(n, z); blocks += p != NULL; return p; }
static void *t_malloc(void *o, size_t z) { void *p = malloc(z); blocks += p != NULL; return p; }
static void t_free(void *o, void *p) { blocks -= p != NULL; free(p); }
static void *t_realloc(void *o, void *p, size_t z) { blocks += p == NULL; return __libc_realloc(p, z); }
static size_t t_size(const void *p) { return 0; }

static const char program[] =
    "(() => {\n"
    "  const kept = [], byName = {}; let last = null, sum = 0;\n"
    "  class Point { constructor(x) { this.x = x; this.near = { of: this, y: [x, { z: x + 1 }] }; } }\n"
    "  for (let round = 0; round < 12; round++) {\n"
    "    for (let i = 0; i < 6000; i++) {\n"
    "      const o = { i, prev: last, list: [i, { i }], text: 'n' + i };\n"
    "      last = i % 500 ? o : null;\n"                                 /* chains of young objects */
    "      const p = new Point(i); sum += p.near.y[1].z;\n"              /* garbage in cycles */
    "      if (i % 7 === 0) kept[(i / 7) % 400] = [o, p, () => o.i + p.x];\n"
    "      if (i % 11 === 0) byName['k' + i % 300] = { p, again: kept[i % 400] };\n"
    "    }\n"
    "    if (round % 4 === 3) gc();\n"
    "  }\n"
    "  for (const k of kept) sum += k[0].list[1].i + k[1].near.y[1].z + k[2]() + (k[0].prev ? k[0].prev.i : 0) + k[0].text.length;\n"
    "  for (const n in byName) sum += byName[n].p.x + byName[n].p.near.of.x + (byName[n].again ? byName[n].again[2]() : 0);\n"
    "  return sum + ',' + Object.keys(byName).length;\n"
    "})()";

static JSValue js_gc(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JS_RunGC(JS_GetRuntime(ctx));
    return JS_UNDEFINED;
}

/* 0: the wanted text and nothing left */
static int run(char *text, size_t size)
{
    static const JSMallocFunctions mf = { t_calloc, t_malloc, t_free, t_realloc, t_size };
    JSRuntime *rt = JS_NewRuntime2(&mf, NULL);
    JSContext *ctx = JS_NewContext(rt);
    JSValue g = JS_GetGlobalObject(ctx), r;
    const char *s;

    JS_SetPropertyStr(ctx, g, "gc", JS_NewCFunction(ctx, js_gc, "gc", 0));
    JS_FreeValue(ctx, g);
    r = JS_Eval(ctx, program, sizeof(program) - 1, "tables.js", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(r)) {
        JS_FreeValue(ctx, r);
        r = JS_GetException(ctx);
    }
    s = JS_ToCString(ctx, r);
    snprintf(text, size, "%s", s ? s : "no text");
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, r);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return blocks != 0;
}

int main(void)
{
    char want[200], got[200];
    long n, total;
    int bad = 0, status, points = 0;
    pid_t pid;
    int fd[2];

    /* in a child of its own as well, so that each run starts without tables */
    if (pipe(fd) || (pid = fork()) < 0)
        return 2;
    if (!pid) {
        int e = run(want, sizeof(want));
        if (write(fd[1], &calls, sizeof(calls)) < 0 || write(fd[1], want, sizeof(want)) < 0)
            e = 2;
        _exit(e);
    }
    if (read(fd[0], &total, sizeof(total)) != sizeof(total) || read(fd[0], want, sizeof(want)) != sizeof(want))
        return 2;
    waitpid(pid, &status, 0);
    if (status || !total) {
        printf("without a failure: status %d, %ld calls, %s\n", status, total, want);
        return 1;
    }
    for (for_good = 0; for_good < 2; for_good++) {
        for (n = 1; n <= total; n++) {
            fflush(stdout);
            if ((pid = fork()) < 0)
                return 2;
            if (!pid) {
                int e;
                fail_at = n;
                e = run(got, sizeof(got));
                if (strcmp(got, want)) {
                    printf("call %ld%s: %s, not %s\n", n, for_good ? " and later" : "", got, want);
                    e = 1;
                } else if (e) {
                    printf("call %ld%s: %ld blocks left\n", n, for_good ? " and later" : "", blocks);
                }
                fflush(stdout);
                _exit(e || !refused);
            }
            waitpid(pid, &status, 0);
            points++;
            if (status) {
                bad++;
                printf("call %ld%s: status %x\n", n, for_good ? " and later" : "", status);
            }
        }
    }
    printf("%d points of %ld calls, %d bad\n", points, total, bad);
    return bad != 0;
}
