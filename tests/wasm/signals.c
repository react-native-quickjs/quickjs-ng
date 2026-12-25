/*
 * An access outside a memory may stop the thread with a signal. The program the engine is in can have handlers for these signals too, like a crash
 * reporter. Here is one that is installed before the engine makes a memory, and again behind it. A trap has to be an exception, and a crash that has
 * nothing to do with WebAssembly has to get to the reporter, with its own signal and address. Without guard pages, and in the interpreter, there are
 * no signals, and the same has to hold. Link it with the engine.
 */
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include "../../quickjs.h"

static sigjmp_buf out;
static volatile int reports;
static void *volatile where;
static struct sigaction before[2];
static void reporter(int sig, siginfo_t *si, void *uc)
{
    (void)uc;
    reports++;
    where = si->si_addr;
    siglongjmp(out, sig);
}
static void install(void)
{
    struct sigaction a;

    memset(&a, 0, sizeof(a));
    a.sa_sigaction = reporter;
    a.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &a, &before[0]);
    sigaction(SIGBUS, &a, &before[1]);
}

/* one that hands on what it gets to whoever was there before it, and one that was there first */
static struct sigaction chained;
static volatile int passed, asks, own;
static void first(int sig, siginfo_t *si, void *uc)
{
    reporter(sig, si, uc);
}
static void passing(int sig, siginfo_t *si, void *uc)
{
    passed++;
    if (chained.sa_flags & SA_SIGINFO)
        chained.sa_sigaction(sig, si, uc);
}
static void asking(int sig, siginfo_t *si, void *uc)
{
    asks++;
    if (JS_HandleWasmSignal(sig, si, uc)) {
        own++;
        return;
    }
    reporter(sig, si, uc);
}
static void put(void (*h)(int, siginfo_t *, void *), struct sigaction *old)
{
    struct sigaction a;

    memset(&a, 0, sizeof(a));
    a.sa_sigaction = h;
    a.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &a, old);
    sigaction(SIGBUS, &a, NULL);
}

static int bad;
static void check(int ok, const char *what)
{
    if (!ok) {
        bad = 1;
        printf("signals: %s\n", what);
    }
}
static int run(JSContext *ctx, const char *src)
{
    JSValue v = JS_Eval(ctx, src, strlen(src), "signals.js", JS_EVAL_TYPE_GLOBAL);
    int r = -1;

    if (JS_IsException(v))
        JS_FreeValue(ctx, JS_GetException(ctx));
    else
        JS_ToInt32(ctx, &r, v);
    JS_FreeValue(ctx, v);
    return r;
}
static void crash(char *p, const char *when)
{
    char text[128];
    int n = reports, sig = sigsetjmp(out, 1);

    if (sig == 0) {
        *(volatile char *)p = 1;
        check(0, "the page can be written");
    }
    snprintf(text, sizeof(text), "a crash does not get to the reporter as it is, %s", when);
    check(reports == n + 1 && where == p && (sig == SIGSEGV || sig == SIGBUS), text);
}

int main(void)
{
    /* load(address) of a memory with one page */
    static const char make[] =
        "const e = () => new WebAssembly.Instance(new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0, 1,6,1,96,1,127,1,127, 3,2,1,0, 5,3,1,0,1,"
        "7,8,1,4,108,111,97,100,0,0, 10,9,1,7,0,32,0,40,2,0,11]))).exports.load; var load = e();"
        "var traps = n => { let k = 0; for (let i = 0; i < n; i++) try { load(i & 1 ? 65533 : -4) } catch (x) { k += x instanceof WebAssembly.RuntimeError } return k }; load(8)";
    char *page = mmap(NULL, 65536, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    int n;

    install();
    crash(page, "without the engine");
    check(run(ctx, make) == 0, "the module does not run");
    check(run(ctx, "traps(100)") == 100, "a trap is no exception");
    check(reports == 1, "the reporter hears of a trap");
    crash(page, "with the engine's handler in front");
    check(run(ctx, "traps(100)") == 100, "a trap is no exception after a crash");

    /* a reporter that comes later: after some calls the engine is the first one again */
    install();
    check(run(ctx, "for (let i = 0; i < 5000; i++) load(16); traps(100)") == 100, "a trap is no exception behind a late reporter");
    check(reports == 2, "a late reporter hears of a trap");
    crash(page, "with a late reporter");
    crash(page, "a second time");
    /* and right away with a new memory */
    install();
    check(run(ctx, "load = e(); traps(100)") == 100, "a trap is no exception with a new memory");
    crash(page, "at the end");

    /* the program says that a handler was installed: not one trap gets to it */
    put(first, NULL);
    JS_InstallWasmSignalHandler();
    n = reports;
    check(run(ctx, "traps(1)") == 1 && reports == n, "the first trap gets to a handler the engine was told of");
    /* a late handler that passes on, in front of an earlier one: a crash gets to each of them once */
    put(passing, &chained);
    JS_InstallWasmSignalHandler();
    check(run(ctx, "traps(10)") == 10 && passed == 0, "a trap gets to a handler that passes on");
    crash(page, "through a handler that passes on");
    check(passed == 1, "a handler that passes on is not called once");
    crash(page, "through it again");
    check(passed == 2, "a handler that passes on is not called once more");
    /* the program's own handler in front asks the engine */
    put(asking, NULL);
    check(run(ctx, "traps(10)") == 10 && asks == own && (asks == 10 || asks == 0), "a handler that asks the engine");
    crash(page, "in a handler that asks the engine");
    check(own == asks - 1, "the engine takes a crash that is not its own");

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    if (!bad)
        printf("signals: crashes and traps are told apart\n");
    return bad;
}
