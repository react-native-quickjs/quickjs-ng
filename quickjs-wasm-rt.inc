/*
 * WebAssembly: the engine's side. Included at the end of quickjs.c, so it sees every struct.
 *
 * Compiled code counts no references. Every value it can hold is counted by someone else until the outermost call from JavaScript into it ends:
 * by the table or global it is in, or by the runtime's list of kept values. What enters from JavaScript goes on that list, and what a table or
 * global gives up while code runs.
 *
 * A trap goes straight back to the innermost call from C: the frames in between own nothing. So does an exception that no function in between
 * catches. What compiled code throws goes up the frames of compiled functions, where a call in a block that catches has a mark behind it
 * (jw_pad), up to the run of the interpreter that called them. That one looks through the frames of its functions (jw_catch).
 *
 * A function without machine code is interpreted (quickjs-wasm-interp.inc). It is called like any other: its code is a stub that hands the
 * arguments to the interpreter, which obeys the same rules as compiled code.
 */
#if defined(_WIN32)
#include "quickjs-jit-win.h"
#else
#include <pthread.h>
#include <strings.h>
#include <signal.h>
#endif
#if defined(_WIN32)
#elif defined(__APPLE__)
#include <sys/ucontext.h> /* <ucontext.h> wants _XOPEN_SOURCE there, which hides other things */
#else
#include <ucontext.h>
#endif
#include "quickjs-wasm.h"
#include "quickjs-jit-ir.h"

#define JW_COMPILER         (!QJS_WASM_INTERPRET)
#ifndef JW_TEST_ENV
#define JW_TEST_ENV         QJS_JIT_DEBUG   /* the environment says how functions run and where code is kept */
#endif
#define JW_STACK_MARGIN     (32 * 1024)     /* what C has behind the last function that still got a frame */
#define JW_MEM_CODE         ((size_t)48 << 20)
#define JW_AT_ONCE          (48 * 1024)     /* a module with more bytes of code is compiled function by function */
#define JW_INTERP_CALLS 8               /* a function without loops is compiled for its next call after so many */
#define JW_WAITING          ((size_t)64 << 20)  /* bytes the thread puts aside before it stops */
#define JW_KEEP_MIN         16384
#define JW_MAX_SIGS         (1u << 21)      /* a reference to a type has so many bits for its number */
#define JW_NO_CODE          0xffffffffu     /* instead of the offset of a function's code: it is interpreted */
#define JW_NARG_G           (JJ_X64 ? 6 : 8)    /* registers for arguments that are no floating-point numbers */
#define JW_ARGS             32              /* values of a call that need no memory of their own */

_Static_assert(sizeof(JSValue) == 8, "a reference is one word in compiled code");

enum { JO_MODULE, JO_INSTANCE, JO_MEMORY, JO_TABLE, JO_GLOBAL, JO_TAG, JO_EXCEPTION, JO_FUNC, JO_OBJECT, JO_COMPILE_ERROR, JO_LINK_ERROR, JO_RUNTIME_ERROR, JO_COUNT };

/* Where the code of one module is going to be kept. */
typedef struct JWCacheJob { int dir; JSWasmCache cache; uint8_t key[32]; } JWCacheJob;

#if JS_ENABLE_DEBUGGER
/* One run of the interpreter's machine, for the frames a debugger shows. `in` to `pc`: the innermost function that still runs and has code with
   stops, its frame, and a cell behind the STOP it is at; it is there as long as that frame is. `in` NULL: no function of the run has such code. */
typedef struct JWRun {
    struct JWRun *prev;
    JSStackFrame *sf;               /* the engine's frame that is next further out */
    struct JWInstance *in;
    union JWSlot *fp;
    const union JWCell *pc;
} JWRun;
#endif

/* Where a run of WebAssembly left its code for C: for backtraces and CPU profiles. On the C stack, the innermost one first. */
typedef struct JWOut {
    struct JWOut *prev;
    const void *at;                 /* the frame of the C function it is in; with JW_BRIEF see jw_out_of */
    JSStackFrame *sf;               /* the engine's frame that is next further out */
    void **fp;                      /* of compiled code: the frame of the function, */
    const void *ret;                /* and an address in its code, behind where it is; */
    const void *bare;               /* the same of a function further in that has no frame, or NULL */
    struct JWInstance *in;          /* of the interpreter: as in JWRun, for all code; else NULL */
    union JWSlot *slots;
    const union JWCell *pc;
    JWFunc *over;                   /* a function that has just returned to JavaScript */
    bool host;                      /* it calls JavaScript */
} JWOut;

/* Of a runtime. */
#define JW_GUARD_EVERY 1024         /* calls from C, a power of 2 */
typedef struct JWStore {
    JSClassID cls[JO_COUNT];
    uint32_t depth;                 /* calls from C into compiled code that are running */
    void *sp;                       /* the stack pointer of the innermost one */
    void *csp;                      /* the one where the interpreter has called compiled code since then, or NULL */
    void **from;                    /* the frame of the stub that called the interpreter */
    union JWSlot *ftop;             /* of the frames below */
    struct JWInstance *cin;         /* jw_catch leaves them for its caller */
    union JWSlot *cfp;
#if JS_ENABLE_DEBUGGER
    JWRun *run;                     /* the innermost one */
    bool stops_wait;                /* modules get code with stops as soon as nothing runs */
    JSClassID value_cls, view_cls, names_cls;   /* of what a debugger shows; 0 before it has shown something */
    struct JWEval *eval;            /* the evaluation that is about to start */
#endif
    JWOut *out;
    struct JWFound *found;          /* where addresses are; NULL: not made yet */
    struct JWTag *jstag;            /* of values JavaScript throws */
    uint8_t *top;                   /* where the outermost one is on the stack */
    uint32_t enters;                /* calls so far */
    uint64_t *results;
    union JWSlot *frames, *flim;    /* of interpreted functions: the block for them, and its end; what is used ends at ftop */
    JWGroups groups;                /* the types of all modules. References to types have their numbers here, not those in the module */
    JWType **sigs;
    uint32_t nsigs, capsigs;
    JSValue *keep;
    uint32_t nkeep, capkeep, limkeep;
    size_t fresh;                   /* bytes of the objects made since the stack was searched */
    GCVec dead;                     /* objects nobody has any more, while `freeing` */
    uint8_t freeing, has_objs;
    struct JWWrap **wraps;          /* what JavaScript has for objects of wasm, by their address */
    uint32_t nwraps, capwraps;
    struct list_head owners;
    uint32_t nmems, gc_mems;        /* memories there are, and at how many the collector looks for ones nobody uses */
    JSJitMem *code;
    uint8_t code_failed;
    JSJitHost *host;                /* whose memory the code lies in; NULL: the system's */
    int cache_dir;                  /* the folder for code, or -1 */
    JSWasmCache cache;
} JWStore;


/* ---- blocks, see quickjs-wasm.h ---- */

#if !QJS_JIT
#define js_jit_host(rt) ((JSJitHost *)NULL)    /* only a program with the JIT can give this memory */
#endif

#if QJS_WASM_INTERPRET
typedef union JWBlock { JSRuntime *rt; uint8_t room[16]; } JWBlock;
static _Thread_local JSRuntime *jw_memory_rt;   /* NULL: the C library's */

static inline void jw_memory_of(JSRuntime *rt) { jw_memory_rt = rt; }
static inline void jw_memory_as(const void *block) { jw_memory_rt = ((const JWBlock *)block)[-1].rt; }
JSJitHost *jw_memory_host(void) { return jw_memory_rt != NULL ? js_jit_host(jw_memory_rt) : NULL; }

static void *jw_block(JWBlock *b, JSRuntime *rt)
{
    if (b == NULL)
        return NULL;
    b->rt = rt;
    return b + 1;
}

void *jw_malloc(size_t size)
{
    JSRuntime *rt = jw_memory_rt;

    if (size > SIZE_MAX - sizeof(JWBlock))
        return NULL;
    size += sizeof(JWBlock);
    return jw_block(rt != NULL ? rt->mf.js_malloc(rt->malloc_state.opaque, size) : malloc(size), rt);
}

void *jw_calloc(size_t count, size_t size)
{
    JSRuntime *rt = jw_memory_rt;

    if (size != 0 && count > (SIZE_MAX - sizeof(JWBlock)) / size)
        return NULL;
    size = count * size + sizeof(JWBlock);
    return jw_block(rt != NULL ? rt->mf.js_calloc(rt->malloc_state.opaque, 1, size) : calloc(1, size), rt);
}

void *jw_realloc(void *ptr, size_t size)
{
    JWBlock *b = ptr;
    JSRuntime *rt;

    if (b == NULL)
        return jw_malloc(size);
    if (size > SIZE_MAX - sizeof(JWBlock))
        return NULL;
    rt = b[-1].rt;
    size += sizeof(JWBlock);
    return jw_block(rt != NULL ? rt->mf.js_realloc(rt->malloc_state.opaque, b - 1, size) : realloc(b - 1, size), rt);
}

void jw_free(void *ptr)
{
    JWBlock *b = ptr;

    if (b == NULL)
        return;
    b--;
    if (b->rt != NULL)
        b->rt->mf.js_free(b->rt->malloc_state.opaque, b);
    else
        free(b);
}
#else
static inline void jw_memory_of(JSRuntime *rt) { (void)rt; }
static inline void jw_memory_as(const void *block) { (void)block; }
JSJitHost *jw_memory_host(void) { return NULL; }
#endif

#if QJS_EMBED
static int js_embed_wasm_codegen(JSContext *ctx);
static void js_wasm_module_gone(JWModule *m);
#endif

/* The bytes of a shared memory, which JWMemorys of several runtimes have. They never move, and their number only grows. Whoever makes it grow writes
   the new size into every instance of every thread: code finds it where that of any memory is, and one that reads the old size a last time sees
   fewer bytes than there are, as it would have a moment before. */
typedef struct JWShared {
    uint32_t refs;                  /* under jw_shared_lock, as is the list of all */
    struct JWShared *next;
    js_mutex_t lock;                /* for the size and the users */
    uint8_t *base;
    size_t reserved, size /* atomic */;
    uint32_t max;                   /* pages */
    uint8_t wide;
    JSWasmMemoryFunctions from;     /* who gave the addresses; without functions: the system */
    struct list_head users;         /* JWMemUser.threads */
} JWShared;

typedef struct JWMemory {
    uint32_t refs;                  /* the object, the ArrayBuffer over it, the instances */
    uint8_t *base;
    size_t reserved, size;
    uint32_t max;                   /* pages */
    uint8_t has_max, wide;
    uint8_t host;                   /* the addresses are from the functions of JS_SetWasmMemoryFunctions */
    struct list_head users;         /* JWMemUser */
    JSValue buffer;                 /* of the object */
#if JS_ENABLE_DEBUGGER
    JSObject *object;               /* that has made the buffer, until its finalizer: a debugger shows it with the buffer */
#endif
    JWShared *sh;                   /* who has the addresses and the size of a shared one, or NULL */
#if QJS_EMBED
    QJSStore *map, *view;           /* NULL until the host asks for the buffer's store: who has the addresses then, and that store */
#endif
} JWMemory;

typedef struct JWTable {
    uint32_t refs;                  /* the object, the instances */
    JWVal type;
    uint8_t has_max, wide;
    uint32_t n, cap, max;
    uint64_t *v;
    uint32_t pairs;                 /* so many JWPairs are behind the entries */
    uint32_t *where;                /* per function of the module, plus one: the entry it is at, or ~0 when it is at more than one */
    JSValue *hold;                  /* for functions: the instance each one belongs to. An external reference is counted itself */
    struct list_head users;         /* JWTabUser */
} JWTable;

typedef struct JWGlobal { uint64_t v, high /* of a vector */; JSValue hold; JWVal type; uint8_t mut; } JWGlobal;

/* A tag is known by its address. */
typedef struct JWTag {
    uint32_t refs;                  /* its object, the instances, the exceptions */
    uint32_t np, words;             /* a vector has two */
    uint32_t sig;                   /* its type, as the runtime knows it */
    void *link;                     /* its object, not counted */
    JWVal v[];                      /* the types of its values */
} JWTag;
/* An exception: the words of its values, then for each value what a reference holds on to. It never has the tag of JavaScript's values when it is
   thrown: what is thrown then is the value. */
typedef struct JWExn { JWTag *tag; uint64_t v[]; } JWExn;
static inline JSValue *jw_exn_holds(JWExn *x) { return (JSValue *)(void *)&x->v[x->tag->words]; }

typedef struct JWTabUser { struct list_head link; JWTable *t; JWTabRef *ref; } JWTabUser;
typedef struct JWMemUser { struct list_head link, threads /* in JWShared.users */; JWMemory *m; JWInstance *in; JWMemRef *ref; } JWMemUser;

/* What an instance needs outside of compiled code. */
typedef struct JWOwner {
    uint32_t refs;                  /* the instance object, the objects of its functions */
    struct list_head link;
    JWInstance *in;
    JWModule *m;
    JSContext *ctx;
    JSObject *obj;                  /* the instance object, not counted */
    JSValue exports;
    JSValue *mems, *tabs, *globs, *hold, *imps;     /* Memory, Table and Global objects; what the values of the other globals need; the imported functions */
    JWTabUser *tabu;
    JWMemUser *memu;
    JWTag **tags;
    uint8_t *dropped;               /* per segment: elements, then data */
    union JWSlot *slots;            /* the frame, and what is behind the start of the instruction: see JW_HERE */
    const union JWCell *pc;
    uint64_t *made;                 /* the values of JWModule.made, and */
    JSValue *madeh;                 /* what they need */
#if JS_ENABLE_DEBUGGER
    struct JWDebugNames *names;     /* of its parts, once a debugger has asked */
#endif
} JWOwner;

typedef struct JWFuncObj { JWFunc *f; JWOwner *own; JSValue inst; } JWFuncObj;

typedef struct JWIFn JWIFn;             /* a function the way the interpreter wants it */

/* The code of a module: one block, or function by function. */
typedef struct JWCodes {
    const uint8_t *base;
    const uint32_t *offs;
    void *block;                    /* in code memory */
    uint32_t size;
    uint32_t *offs_own;
    JWComp *comp;                   /* the main thread's */
    JWIFn **ifn, *ifns;             /* of the functions that were interpreted; a list of them */
    uint32_t *names;                /* jw_names */
    char *url;                      /* jw_url */
#if JS_ENABLE_DEBUGGER
    struct JWCodes *older;          /* what the module had before it got code with stops: something may still name an address in it */
#endif
#if JW_COMPILER
    JWPlaces **places;              /* jw_places; &jw_no_places: there are none */
    void **fn;                      /* NULL: nothing here is compiled */
    uint32_t *fnlen;
    uint8_t *ncalls;                /* how often it was interpreted */
    pthread_t thread;
    uint8_t threaded, quit, locks;
    pthread_mutex_t lock;
    pthread_cond_t done;
    uint8_t *state;                 /* JF_*, under the lock */
    uint8_t **wait;                 /* what the thread has made */
    uint32_t *waitlen;
    size_t waiting;
    void *map;                      /* the file the code is in */
    size_t maplen;
    JWCacheJob job;
    uint8_t keeping;                /* the code is going to be kept: until it is, `wait` has that of all functions */
    uint32_t reading;               /* the function whose code in `wait` the main thread is copying, plus one */
#endif
} JWCodes;
enum { JF_NONE, JF_BUSY, JF_READY, JF_TAKEN, JF_FAILED };

typedef struct JWRegs { uint64_t g[8], f[8][2]; } JWRegs;

#if QJS_JIT
extern const JWUnit qjs_wasm_unit __attribute__((weak));
#else
/* compiled modules call helpers that only an engine with the JIT has */
#define qjs_wasm_unit (*(const JWUnit *)NULL)
#endif

static inline JWInstance *jw_home(const JWFunc *f)
{
    return (JWInstance *)(void *)((uint8_t *)(uintptr_t)f - jw_off_func(f->idx & JWF_IDX));
}
static inline JWFunc *jw_func(JWInstance *in, uint32_t i) { return (JWFunc *)(void *)((uint8_t *)in + jw_off_func(i)); }
static inline uint64_t *jw_slot(JWInstance *in, uint32_t i) { return (uint64_t *)(void *)((uint8_t *)in + jw_off_global(in->own->m, i)); }
static inline JWMemRef *jw_memref(JWInstance *in, uint32_t i) { return (JWMemRef *)(void *)((uint8_t *)in + jw_off_mem(in->own->m, i)); }
static inline JWTabRef *jw_tabref(JWInstance *in, uint32_t i) { return (JWTabRef *)(void *)((uint8_t *)in + jw_off_tab(in->own->m, i)); }
static inline const JWType *jw_type_of(const JWFunc *f)
{
    return jw_home(f)->own->ctx->rt->wasm->sigs[f->sig];
}
static inline void jw_out(JSRuntime *rt, JWOut *o, const void *at)
{
    o->at = at;
    o->sf = rt->current_stack_frame;
    o->prev = rt->wasm->out;
    rt->wasm->out = o;
}
/* Compiled code calls JavaScript: `at` is the frame of the stub, which has the two addresses, plus this, and what follows `sf` is not set. */
#define JW_BRIEF 1
/* A record with everything set. */
static inline JWOut jw_out_of(const JWOut *o)
{
    void **stub = (void **)((uintptr_t)o->at & ~(uintptr_t)JW_BRIEF);

    return (uintptr_t)o->at & JW_BRIEF ? (JWOut){ .prev = o->prev, .at = stub, .sf = o->sf, .fp = stub[0], .ret = stub[1], .host = true } : *o;
}
/* The function a reference names: never the copy an importing instance has. */
static inline JWFunc *jw_origin(JWFunc *f) { return f->idx & JWF_COPY ? (JWFunc *)f->link : f; }

/* ---- errors ---- */

static JSValue __attribute__((format(printf, 3, 4))) jw_throw(JSContext *ctx, int cls, const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    JSValue obj, msg;

    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    msg = JS_NewString(ctx, buf);
    if (JS_IsException(msg))
        return msg;
    obj = js_new_error_object(ctx, ctx->class_proto[ctx->rt->wasm->cls[cls]]);
    if (JS_IsException(obj)) {
        JS_FreeValue(ctx, msg);
        return obj;
    }
    if (JS_DefinePropertyValue(ctx, obj, JS_ATOM_message, msg, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    build_backtrace(ctx, obj, JS_UNDEFINED, NULL, 0, 0, 0);
    return JS_Throw(ctx, obj);
}

/* ---- between C and compiled code ---- */

static __attribute__((used, noinline, noreturn)) void JJ_CC jw_trap_at(JWInstance *in, uint32_t kind, const void *at, void **fp, const void *ret);
/* The registers of the code that called a function, as they are behind that call. */
typedef struct JWCaller {
    void **fp, **sp;
} JWCaller;
#if defined(_WIN32)
/* The address of a C function's frame says nothing here about where the frame pointer was saved: the tables of the compiler do. `ret`: where the
   function returns to. */
static __attribute__((noinline)) JWCaller jw_caller_of(const void *ret)
{
    CONTEXT c;

    RtlCaptureContext(&c);
    while ((const void *)(uintptr_t)c.Rip != ret) {
        void *data;
        DWORD64 base, frame;
        RUNTIME_FUNCTION *f = RtlLookupFunctionEntry(c.Rip, &base, NULL);

        if (f == NULL)
            abort();
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &data, &frame, NULL);
    }
    return (JWCaller){ .fp = (void **)(uintptr_t)c.Rbp, .sp = (void **)(uintptr_t)c.Rsp };
}
#define jw_caller() jw_caller_of(__builtin_return_address(0))
#else
#define jw_caller() ((JWCaller){ .fp = ((void **)__builtin_frame_address(0))[0], .sp = (void **)__builtin_frame_address(0) + 2 })
#endif
/* In a function that compiled code has called. */
#define jw_trap(in, kind) jw_trap_at(in, kind, __builtin_return_address(0), jw_caller().fp, NULL)
static __attribute__((used, noinline)) void JJ_CC jw_poll(JWInstance *in);
#if JS_ENABLE_DEBUGGER
static __attribute__((noinline)) void jw_prof_over(JSContext *ctx, JWFunc *f);
#endif
#if JW_TEST_ENV && JS_ENABLE_DEBUGGER
static void jw_test_walk(JSRuntime *rt, const union JWSlot *fp);
#endif
/* What a test asks for: 1: compile each function when it is called, 2: interpret everything, 3: like 1, but every other function is interpreted,
   4: interpret everything by the code for a debugger, 5: and collect garbage at each instruction, 6: by turns
   a module with that code, one that is compiled and one that is interpreted. */
static int jw_test_mode(void)
{
#if JW_TEST_ENV
    /* asked at each instruction by some modes, and the environment is slow to ask on Windows: plus 1, 0 is not known yet */
    static int mode;
    int m = __atomic_load_n(&mode, __ATOMIC_RELAXED);

    if (m == 0) {
        const char *e = js_env("QJS_WASM_LAZY");

        m = e != NULL && *e >= '1' && *e <= '6' ? *e - '0' + 1 : 1;
        __atomic_store_n(&mode, m, __ATOMIC_RELAXED);
    }
    return m - 1;
#else
    return 0;
#endif
}
static __attribute__((used, noinline)) uint64_t JJ_CC jw_host(JWFunc *f, JWRegs *r, const uint64_t *stk);
static __attribute__((used, noinline)) const void *JJ_CC jw_lazy(JWFunc *f);
static __attribute__((used, noinline)) uint64_t JJ_CC jw_interp(JWFunc *f, JWRegs *r, const uint64_t *stk);

#if JJ_X64
/* Call `f` with the registers in `r` and `n` words on the stack. The stack pointer is left in `*psp`; js_wasm_unwind goes back to it. 1, and the
   registers with the result in `r`; 0: the call ended with an exception. */
static __attribute__((naked, noinline)) int JJ_CC js_wasm_enter(JWFunc *f, JWRegs *r, const uint64_t *stk, uint64_t n, void **psp)
{
    __asm__ volatile(
        "pushq %rbp\n\tmovq %rsp, %rbp\n\tpushq %rbx\n\tpushq %r12\n\tpushq %r13\n\tpushq %r14\n\tpushq %r15\n\tpushq %rsi\n\t"
        "movq %rsp, (%r8)\n\tmovq %rdi, %r10\n\tmovq 8(%rdi), %r15\n\t"
        "leaq 1(%rcx), %rax\n\tandq $-2, %rax\n\tshlq $3, %rax\n\tsubq %rax, %rsp\n"
        "1:\n\tdecq %rcx\n\tjs 2f\n\tmovq (%rdx,%rcx,8), %rax\n\tmovq %rax, (%rsp,%rcx,8)\n\tjmp 1b\n"
        "2:\n\tmovups 64(%rsi), %xmm0\n\tmovups 80(%rsi), %xmm1\n\tmovups 96(%rsi), %xmm2\n\tmovups 112(%rsi), %xmm3\n\t"
        "movups 128(%rsi), %xmm4\n\tmovups 144(%rsi), %xmm5\n\tmovups 160(%rsi), %xmm6\n\tmovups 176(%rsi), %xmm7\n\t"
        "movq (%rsi), %rdi\n\tmovq 16(%rsi), %rdx\n\tmovq 24(%rsi), %rcx\n\tmovq 32(%rsi), %r8\n\tmovq 40(%rsi), %r9\n\t"
        "movq 8(%rsi), %rsi\n\tcallq *(%r10)\n\t"
        "leaq -48(%rbp), %rsp\n\tmovq (%rsp), %rcx\n\tmovq %rax, (%rcx)\n\tmovups %xmm0, 64(%rcx)\n\tmovl $1, %eax\n\t"
        "popq %rcx\n\tpopq %r15\n\tpopq %r14\n\tpopq %r13\n\tpopq %r12\n\tpopq %rbx\n\tpopq %rbp\n\tretq");
}
static __attribute__((naked, noinline, noreturn)) void JJ_CC js_wasm_unwind(void *sp)
{
    __asm__ volatile(
        "movq %rdi, %rsp\n\txorl %eax, %eax\n\t"
        "popq %rcx\n\tpopq %r15\n\tpopq %r14\n\tpopq %r13\n\tpopq %r12\n\tpopq %rbx\n\tpopq %rbp\n\tretq");
}
/* Jumped to: the kind is in the first scratch register, and what a call has left on the stack says where the trap was. Behind that is the way back
   of a function without a frame. */
static __attribute__((naked, noinline)) void js_wasm_trap(void)
{
    __asm__ volatile("movq %%r15, %%rdi\n\tmovl %%r11d, %%esi\n\tmovq (%%rsp), %%rdx\n\tmovq %%rbp, %%rcx\n\tmovq 8(%%rsp), %%r8\n\t"
        "andq $-16, %%rsp\n\tcallq %P0\n\tud2" :: "i"(jw_trap_at));
}
/* Changes only the scratch registers. */
static __attribute__((naked, noinline)) void js_wasm_poll(void)
{
    __asm__ volatile(
        "pushq %%rax\n\tpushq %%rcx\n\tpushq %%rdx\n\tpushq %%rsi\n\tpushq %%rdi\n\tpushq %%r8\n\tpushq %%r9\n\tsubq $224, %%rsp\n\t"
        "movups %%xmm0, (%%rsp)\n\tmovups %%xmm1, 16(%%rsp)\n\tmovups %%xmm2, 32(%%rsp)\n\tmovups %%xmm3, 48(%%rsp)\n\tmovups %%xmm4, 64(%%rsp)\n\t"
        "movups %%xmm5, 80(%%rsp)\n\tmovups %%xmm6, 96(%%rsp)\n\tmovups %%xmm7, 112(%%rsp)\n\tmovups %%xmm8, 128(%%rsp)\n\tmovups %%xmm9, 144(%%rsp)\n\t"
        "movups %%xmm10, 160(%%rsp)\n\tmovups %%xmm11, 176(%%rsp)\n\tmovups %%xmm12, 192(%%rsp)\n\tmovups %%xmm13, 208(%%rsp)\n\t"
        "movq %%r15, %%rdi\n\tcallq %P0\n\t"
        "movups (%%rsp), %%xmm0\n\tmovups 16(%%rsp), %%xmm1\n\tmovups 32(%%rsp), %%xmm2\n\tmovups 48(%%rsp), %%xmm3\n\tmovups 64(%%rsp), %%xmm4\n\t"
        "movups 80(%%rsp), %%xmm5\n\tmovups 96(%%rsp), %%xmm6\n\tmovups 112(%%rsp), %%xmm7\n\tmovups 128(%%rsp), %%xmm8\n\tmovups 144(%%rsp), %%xmm9\n\t"
        "movups 160(%%rsp), %%xmm10\n\tmovups 176(%%rsp), %%xmm11\n\tmovups 192(%%rsp), %%xmm12\n\tmovups 208(%%rsp), %%xmm13\n\t"
        "addq $224, %%rsp\n\tpopq %%r9\n\tpopq %%r8\n\tpopq %%rdi\n\tpopq %%rsi\n\tpopq %%rdx\n\tpopq %%rcx\n\tpopq %%rax\n\tretq" :: "i"(jw_poll));
}
/* What a JWPair calls that has no function, */
static __attribute__((naked, noinline)) void js_wasm_null(void)
{
    __asm__ volatile("movl %0, %%r11d\n\tjmp %P1" :: "i"(JWTR_CALL), "i"(js_wasm_trap));
}
/* and one whose function has no code yet, or is interpreted. */
static __attribute__((naked, noinline)) void js_wasm_pair(void)
{
    __asm__ volatile("movq 8(%r10), %r10\n\tjmpq *(%r10)");
}
#define JW_SAVE_ARGS \
    "movq %%rdi, (%%rsp)\n\tmovq %%rsi, 8(%%rsp)\n\tmovq %%rdx, 16(%%rsp)\n\tmovq %%rcx, 24(%%rsp)\n\tmovq %%r8, 32(%%rsp)\n\tmovq %%r9, 40(%%rsp)\n\t" \
    "movups %%xmm0, 64(%%rsp)\n\tmovups %%xmm1, 80(%%rsp)\n\tmovups %%xmm2, 96(%%rsp)\n\tmovups %%xmm3, 112(%%rsp)\n\t" \
    "movups %%xmm4, 128(%%rsp)\n\tmovups %%xmm5, 144(%%rsp)\n\tmovups %%xmm6, 160(%%rsp)\n\tmovups %%xmm7, 176(%%rsp)\n\t"
/* The code of a function of JavaScript. The context register is its JWFunc. Whoever is called takes the arguments off the stack. */
static __attribute__((naked, noinline)) void js_wasm_host(void)
{
    __asm__ volatile(
        "pushq %%rbp\n\tmovq %%rsp, %%rbp\n\tsubq $192, %%rsp\n\t" JW_SAVE_ARGS
        "movq %%r15, %%rdi\n\tmovq %%rsp, %%rsi\n\tleaq 16(%%rbp), %%rdx\n\tcallq %P0\n\t"
        "movq %%rax, %%r11\n\tmovq (%%rsp), %%rax\n\tmovups 64(%%rsp), %%xmm0\n\tleave\n\tpopq %%rcx\n\taddq %%r11, %%rsp\n\tjmpq *%%rcx" :: "i"(jw_host));
}
/* The code of a function that is interpreted. The second scratch register is its JWFunc. */
static __attribute__((naked, noinline)) void js_wasm_interp(void)
{
    __asm__ volatile(
        "pushq %%rbp\n\tmovq %%rsp, %%rbp\n\tsubq $192, %%rsp\n\t" JW_SAVE_ARGS
        "movq %%r10, %%rdi\n\tmovq %%rsp, %%rsi\n\tleaq 16(%%rbp), %%rdx\n\tcallq %P0\n\t"
        "movq %%rax, %%r11\n\tmovq (%%rsp), %%rax\n\tmovups 64(%%rsp), %%xmm0\n\tleave\n\tpopq %%rcx\n\taddq %%r11, %%rsp\n\tjmpq *%%rcx" :: "i"(jw_interp));
}
/* The code of a function that has not been called yet. The second scratch register is its JWFunc. */
static __attribute__((naked, noinline)) void js_wasm_lazy(void)
{
    __asm__ volatile(
        "pushq %%rbp\n\tmovq %%rsp, %%rbp\n\tsubq $192, %%rsp\n\t" JW_SAVE_ARGS
        "movq %%r10, 48(%%rsp)\n\tmovq %%r10, %%rdi\n\tcallq %P0\n\tmovq %%rax, %%r11\n\t"
        "movq (%%rsp), %%rdi\n\tmovq 8(%%rsp), %%rsi\n\tmovq 16(%%rsp), %%rdx\n\tmovq 24(%%rsp), %%rcx\n\tmovq 32(%%rsp), %%r8\n\tmovq 40(%%rsp), %%r9\n\t"
        "movups 64(%%rsp), %%xmm0\n\tmovups 80(%%rsp), %%xmm1\n\tmovups 96(%%rsp), %%xmm2\n\tmovups 112(%%rsp), %%xmm3\n\t"
        "movups 128(%%rsp), %%xmm4\n\tmovups 144(%%rsp), %%xmm5\n\tmovups 160(%%rsp), %%xmm6\n\tmovups 176(%%rsp), %%xmm7\n\t"
        "movq 48(%%rsp), %%r10\n\tleave\n\tjmpq *%%r11" :: "i"(jw_lazy));
}
/* Go on where an exception is caught: in the frame `fp`, which is all that code needs to know. */
static __attribute__((naked, noinline, noreturn)) void JJ_CC js_wasm_land(void *fp, const void *pc)
{
    __asm__ volatile("movq %rdi, %rbp\n\tjmpq *%rsi");
}
#else
static __attribute__((naked, noinline, noreturn)) void JJ_CC js_wasm_land(void *fp, const void *pc)
{
    __asm__ volatile("mov x29, x0\n\tbr x1");
}
static __attribute__((naked, noinline)) int JJ_CC js_wasm_enter(JWFunc *f, JWRegs *r, const uint64_t *stk, uint64_t n, void **psp)
{
    __asm__ volatile(
        "stp x29, x30, [sp, #-176]!\n\tmov x29, sp\n\tstp x19, x20, [sp, #16]\n\tstp x21, x22, [sp, #32]\n\tstp x23, x24, [sp, #48]\n\t"
        "stp x25, x26, [sp, #64]\n\tstp x27, x28, [sp, #80]\n\tstp d8, d9, [sp, #96]\n\tstp d10, d11, [sp, #112]\n\tstp d12, d13, [sp, #128]\n\t"
        "stp d14, d15, [sp, #144]\n\tstr x1, [sp, #160]\n\tmov x9, sp\n\tstr x9, [x4]\n\tmov x17, x0\n\tldr x23, [x0, #8]\n\tldr x28, [x23, #16]\n\t"
        "add x9, x3, #1\n\tand x9, x9, #0xfffffffffffffffe\n\tsub sp, sp, x9, lsl #3\n"
        "1:\n\tcbz x3, 2f\n\tsub x3, x3, #1\n\tldr x10, [x2, x3, lsl #3]\n\tstr x10, [sp, x3, lsl #3]\n\tb 1b\n"
        "2:\n\tmov x9, x1\n\tldp q0, q1, [x9, #64]\n\tldp q2, q3, [x9, #96]\n\tldp q4, q5, [x9, #128]\n\tldp q6, q7, [x9, #160]\n\t"
        "ldp x0, x1, [x9]\n\tldp x2, x3, [x9, #16]\n\tldp x4, x5, [x9, #32]\n\tldp x6, x7, [x9, #48]\n\t"
        "ldr x16, [x17]\n\tblr x16\n\t"
        "mov sp, x29\n\tldr x9, [sp, #160]\n\tstr x0, [x9]\n\tstr q0, [x9, #64]\n\tmov w0, #1\n\t"
        "ldp x19, x20, [sp, #16]\n\tldp x21, x22, [sp, #32]\n\tldp x23, x24, [sp, #48]\n\tldp x25, x26, [sp, #64]\n\tldp x27, x28, [sp, #80]\n\t"
        "ldp d8, d9, [sp, #96]\n\tldp d10, d11, [sp, #112]\n\tldp d12, d13, [sp, #128]\n\tldp d14, d15, [sp, #144]\n\t"
        "ldp x29, x30, [sp], #176\n\tret");
}
static __attribute__((naked, noinline, noreturn)) void JJ_CC js_wasm_unwind(void *sp)
{
    __asm__ volatile(
        "mov sp, x0\n\tmov w0, #0\n\t"
        "ldp x19, x20, [sp, #16]\n\tldp x21, x22, [sp, #32]\n\tldp x23, x24, [sp, #48]\n\tldp x25, x26, [sp, #64]\n\tldp x27, x28, [sp, #80]\n\t"
        "ldp d8, d9, [sp, #96]\n\tldp d10, d11, [sp, #112]\n\tldp d12, d13, [sp, #128]\n\tldp d14, d15, [sp, #144]\n\t"
        "ldp x29, x30, [sp], #176\n\tret");
}
/* The link register says where the trap was; a function without a frame has its own way back in x9. */
static __attribute__((naked, noinline)) void js_wasm_trap(void)
{
    __asm__ volatile("mov x0, x23\n\tmov w1, w16\n\tmov x2, x30\n\tmov x3, x29\n\tmov x4, x9\n\tbl %0\n\tbrk #1" :: "S"(jw_trap_at));
}
static __attribute__((naked, noinline)) void js_wasm_poll(void)
{
    /* also the upper halves of the registers a C function keeps the lower halves of */
    __asm__ volatile(
        "sub sp, sp, #608\n\tstp x29, x30, [sp]\n\tmov x29, sp\n\t"
        "stp x0, x1, [sp, #16]\n\tstp x2, x3, [sp, #32]\n\tstp x4, x5, [sp, #48]\n\tstp x6, x7, [sp, #64]\n\t"
        "stp x8, x9, [sp, #80]\n\tstp x10, x11, [sp, #96]\n\tstp x12, x13, [sp, #112]\n\t"
        "stp q0, q1, [sp, #128]\n\tstp q2, q3, [sp, #160]\n\tstp q4, q5, [sp, #192]\n\tstp q6, q7, [sp, #224]\n\t"
        "stp q8, q9, [sp, #256]\n\tstp q10, q11, [sp, #288]\n\tstp q12, q13, [sp, #320]\n\tstp q14, q15, [sp, #352]\n\t"
        "stp q16, q17, [sp, #384]\n\tstp q18, q19, [sp, #416]\n\tstp q20, q21, [sp, #448]\n\tstp q22, q23, [sp, #480]\n\t"
        "stp q24, q25, [sp, #512]\n\tstp q26, q27, [sp, #544]\n\tstp q28, q29, [sp, #576]\n\t"
        "mov x0, x23\n\tbl %0\n\t"
        "ldp x0, x1, [sp, #16]\n\tldp x2, x3, [sp, #32]\n\tldp x4, x5, [sp, #48]\n\tldp x6, x7, [sp, #64]\n\t"
        "ldp x8, x9, [sp, #80]\n\tldp x10, x11, [sp, #96]\n\tldp x12, x13, [sp, #112]\n\t"
        "ldp q0, q1, [sp, #128]\n\tldp q2, q3, [sp, #160]\n\tldp q4, q5, [sp, #192]\n\tldp q6, q7, [sp, #224]\n\t"
        "ldp q8, q9, [sp, #256]\n\tldp q10, q11, [sp, #288]\n\tldp q12, q13, [sp, #320]\n\tldp q14, q15, [sp, #352]\n\t"
        "ldp q16, q17, [sp, #384]\n\tldp q18, q19, [sp, #416]\n\tldp q20, q21, [sp, #448]\n\tldp q22, q23, [sp, #480]\n\t"
        "ldp q24, q25, [sp, #512]\n\tldp q26, q27, [sp, #544]\n\tldp q28, q29, [sp, #576]\n\t"
        "ldp x29, x30, [sp]\n\tadd sp, sp, #608\n\tret" :: "S"(jw_poll));
}
static __attribute__((naked, noinline)) void js_wasm_null(void)
{
    __asm__ volatile("mov w16, %0\n\tb %1" :: "i"(JWTR_CALL), "S"(js_wasm_trap));
}
static __attribute__((naked, noinline)) void js_wasm_pair(void)
{
    __asm__ volatile("ldr x17, [x17, #8]\n\tldr x16, [x17]\n\tbr x16");
}
#define JW_SAVE_ARGS \
    "stp x0, x1, [sp]\n\tstp x2, x3, [sp, #16]\n\tstp x4, x5, [sp, #32]\n\tstp x6, x7, [sp, #48]\n\t" \
    "stp q0, q1, [sp, #64]\n\tstp q2, q3, [sp, #96]\n\tstp q4, q5, [sp, #128]\n\tstp q6, q7, [sp, #160]\n\t"
static __attribute__((naked, noinline)) void js_wasm_host(void)
{
    __asm__ volatile(
        "stp x29, x30, [sp, #-16]!\n\tmov x29, sp\n\tsub sp, sp, #192\n\t" JW_SAVE_ARGS
        "mov x0, x23\n\tmov x1, sp\n\tadd x2, x29, #16\n\tbl %0\n\t"
        "ldr x28, [x23, #16]\n\tmov x16, x0\n\tldr x0, [sp]\n\tldr q0, [sp, #64]\n\tmov sp, x29\n\tldp x29, x30, [sp], #16\n\tadd sp, sp, x16\n\tret" :: "S"(jw_host));
}
static __attribute__((naked, noinline)) void js_wasm_interp(void)
{
    __asm__ volatile(
        "stp x29, x30, [sp, #-16]!\n\tmov x29, sp\n\tsub sp, sp, #192\n\t" JW_SAVE_ARGS
        "mov x0, x17\n\tmov x1, sp\n\tadd x2, x29, #16\n\tbl %0\n\t"
        "ldr x28, [x23, #16]\n\tmov x16, x0\n\tldr x0, [sp]\n\tldr q0, [sp, #64]\n\tmov sp, x29\n\tldp x29, x30, [sp], #16\n\tadd sp, sp, x16\n\tret" :: "S"(jw_interp));
}
static __attribute__((naked, noinline)) void js_wasm_lazy(void)
{
    __asm__ volatile(
        "stp x29, x30, [sp, #-16]!\n\tmov x29, sp\n\tsub sp, sp, #208\n\t" JW_SAVE_ARGS
        "str x17, [sp, #192]\n\tmov x0, x17\n\tbl %0\n\tmov x16, x0\n\tldr x17, [sp, #192]\n\t"
        "ldp x0, x1, [sp]\n\tldp x2, x3, [sp, #16]\n\tldp x4, x5, [sp, #32]\n\tldp x6, x7, [sp, #48]\n\t"
        "ldp q0, q1, [sp, #64]\n\tldp q2, q3, [sp, #96]\n\tldp q4, q5, [sp, #128]\n\tldp q6, q7, [sp, #160]\n\t"
        "mov sp, x29\n\tldp x29, x30, [sp], #16\n\tbr x16" :: "S"(jw_lazy));
}
#endif

/* An exception is set. Nothing of the C function this is called from is left to be done, and it was called from compiled code. */
static int jw_unit_state(void);
static __attribute__((noreturn)) void jw_unwind(JSRuntime *rt)
{
    js_wasm_unwind(rt->wasm->sp);
}

/* The error of a trap, or of a stack that is full: no code of WebAssembly catches it, also when it comes back through JavaScript. It is marked
   by a flag that only arrays have a use for. */
static void js_wasm_set_trap(JSValueConst err)
{
    if (JS_GetClassID(err) == JS_CLASS_ERROR)
#if QJS_EMBED
        js_error_set_trap(err);
#else
        JO_W(JS_VALUE_GET_OBJ(err))->holey = 1;
#endif
}
static int jw_never_caught(JSValueConst err)
{
#if QJS_EMBED
    return JS_GetClassID(err) == JS_CLASS_ERROR && (JS_IsUncatchableError(err) || js_error_is_trap(err));
#else
    return JS_GetClassID(err) == JS_CLASS_ERROR && (JS_IsUncatchableError(err) || JO_W(JS_VALUE_GET_OBJ(err))->holey);
#endif
}

/* Where an exception goes that a call throws which returns to `ret`: the call has an instruction behind it that says so (ja_wpad), or NULL. */
static const uint8_t *jw_pad(const uint8_t *ret)
{
    uint32_t w;

    memcpy(&w, ret, 4);
#if JJ_X64
    if (w != 0xa9841f0f)
        return NULL;
    memcpy(&w, ret + 4, 4);
    return ret + 8 + (int32_t)w;
#else
    return (w & 0xff80001f) == 0xd280001f ? ret + 4 * (size_t)((w >> 5 & 0xffff) | (w >> 21 & 3) << 16) : NULL;
#endif
}

/* The same for an exception that may be caught. `f` is the frame of what compiled code has called. The frames are linked up to the last call that
   did not come from compiled code. */
static __attribute__((noreturn)) SS_NO_ASAN void jw_raise(JSRuntime *rt, void **f)
{
    JWStore *st = rt->wasm;
    void *end = st->csp != NULL ? st->csp : st->sp;
    const uint8_t *pad;

    if (jw_never_caught(rt->current_exception))
        js_wasm_unwind(st->sp);
    for (; (uintptr_t)f < (uintptr_t)end; f = f[0])
        if ((pad = jw_pad(f[1])) != NULL) {
            while (st->out != NULL && (uintptr_t)st->out->at < (uintptr_t)f[0])
                st->out = st->out->prev;
            js_wasm_land(f[0], pad);
        }
    js_wasm_unwind(end);
}

#if JS_ENABLE_DEBUGGER
static void jw_tell_thrown(JSContext *ctx);
#else
#define jw_tell_thrown(ctx) ((void)0)
#endif

static __attribute__((noreturn)) void jw_trap_now(JWInstance *in, uint32_t kind)
{
    static const char *const text[JWTR_COUNT] = {
        [JWTR_UNREACHABLE] = "unreachable",
        [JWTR_MEMORY] = "memory access out of bounds",
        [JWTR_DIV_ZERO] = "divide by zero",
        [JWTR_REM_ZERO] = "remainder by zero",
        [JWTR_DIV_OVER] = "divide result unrepresentable",
        [JWTR_FLOAT] = "float unrepresentable in integer range",
        [JWTR_TABLE] = "table index is out of bounds",
        [JWTR_CALL] = "null function or function signature mismatch",
        [JWTR_TABLE_ACCESS] = "table access out of bounds",
        [JWTR_NULL] = "dereferencing a null pointer",
        [JWTR_ARRAY] = "array element access out of bounds",
        [JWTR_CAST] = "illegal cast",
        [JWTR_DATA_SEG] = "data segment out of bounds",
        [JWTR_ELEM_SEG] = "element segment out of bounds",
        [JWTR_RETHROW] = "rethrowing null value",
        [JWTR_UNALIGNED] = "unaligned atomic: the address is no multiple of the operation's size",
        [JWTR_UNSHARED] = "expected shared memory: nobody could end an atomic wait here",
        [JWTR_WAIT] = "Atomics.wait cannot be called in this context",
    };
    JSContext *ctx = in->own->ctx;

    if (kind == JWTR_STACK)
        JS_ThrowStackOverflow(ctx);
    else
        jw_throw(ctx, JO_RUNTIME_ERROR, "%s", text[kind]);
    js_wasm_set_trap(ctx->rt->current_exception);
    jw_tell_thrown(ctx);
    jw_unwind(ctx->rt);
}

static const JWModule *jw_code_at(JSRuntime *rt, const void *at, uint32_t *i, uint32_t *off, uint32_t *len);
static int jw_is_bare(JSRuntime *rt, const void *at);
/* `at` is behind the place in the code, `fp` the frame of the function; of one that has none that of its caller, to which it returns at `ret`. */
static void jw_trap_at(JWInstance *in, uint32_t kind, const void *at, void **fp, const void *ret)
{
    JSRuntime *rt = in->own->ctx->rt;
    const int bare = kind & JWTR_FAULT ? jw_is_bare(rt, at) : (kind & JWTR_BARE) != 0;
    JWOut o = { .fp = fp, .ret = at };
    uint32_t i, off, len;

    if (jw_code_at(rt, at, &i, &off, &len) == NULL)
        o = (JWOut){ .in = in, .slots = in->own->slots, .pc = in->own->pc };
    else if (bare != 0) {
        o.bare = at;
        o.ret = ret;
        if (bare < 0)
            o.fp = NULL;                    /* what called it is not known */
    }
    jw_out(rt, &o, __builtin_frame_address(0));
    jw_trap_now(in, kind & 0xff);
}

/* ---- accesses outside a memory ---- */

#if QJS_WASM_GUARD
/*
 * Compiled code reads and writes without looking at the size of the memory (QJS_WASM_GUARD in quickjs-wasm.h). An access behind it stops the
 * thread with a signal. If the instruction is WebAssembly's and the address belongs to the memory of the instance it runs for, the thread goes on
 * at the stub for traps; everything else is for whoever handled the signal before.
 */
typedef struct JWSpan { uintptr_t lo, hi; struct JWSpan *next; } JWSpan;
static JWSpan *jw_spans;            /* where such code is. Entries are used again but never given back, as the handler reads them at any time */
/* Who else handles these signals, the last one that came first. A list never changes: another one takes its place, as the handler reads it at any
   time. Nothing here belongs to a thread, because the first use of such a variable can call malloc on Android. */
#if !defined(_WIN32)
typedef struct JWOld { struct sigaction a; struct JWOld *next; } JWOld;
static JWOld *jw_old[2];
static struct { void *context, *frame; JWOld *next; } jw_asked[16];     /* signals that others are looking at */
static uint32_t jw_nasked;
#endif
static int jw_guarded;

/* Code that cannot trap must not run. So that a lack of memory does not end the process at once, there is room for some more here. */
#define JW_SPANS_SPARE 64
static JWSpan jw_spans_spare[JW_SPANS_SPARE];
static uint32_t jw_spans_spared;

static void jw_span_add(uintptr_t lo, uintptr_t hi)
{
    JWSpan *s;

    for (s = __atomic_load_n(&jw_spans, __ATOMIC_ACQUIRE); s != NULL; s = s->next)
        if (__atomic_load_n(&s->lo, __ATOMIC_ACQUIRE) == lo)
            return;
    for (s = __atomic_load_n(&jw_spans, __ATOMIC_ACQUIRE); s != NULL; s = s->next) {
        uintptr_t none = 0;

        /* taken with an end that has nothing in it, so that no one sees the new start with the old end */
        if (__atomic_load_n(&s->hi, __ATOMIC_ACQUIRE) == 0 && __atomic_compare_exchange_n(&s->lo, &none, lo, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&s->hi, hi, __ATOMIC_RELEASE);
            return;
        }
    }
    s = malloc(sizeof(*s));
    if (s == NULL) {
        uint32_t k = __atomic_fetch_add(&jw_spans_spared, 1, __ATOMIC_RELAXED);

        if (k >= JW_SPANS_SPARE)
            abort();
        s = &jw_spans_spare[k];
    }
    s->lo = lo;
    s->hi = hi;
    s->next = __atomic_load_n(&jw_spans, __ATOMIC_ACQUIRE);
    while (!__atomic_compare_exchange_n(&jw_spans, &s->next, s, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        ;
}

static void jw_span_remove(uintptr_t lo)
{
    JWSpan *s;

    for (s = __atomic_load_n(&jw_spans, __ATOMIC_ACQUIRE); s != NULL; s = s->next)
        if (__atomic_load_n(&s->lo, __ATOMIC_ACQUIRE) == lo) {
            __atomic_store_n(&s->hi, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&s->lo, 0, __ATOMIC_RELEASE);
        }
}

static int jw_in_span(uintptr_t pc)
{
    JWSpan *s;

    for (s = __atomic_load_n(&jw_spans, __ATOMIC_ACQUIRE); s != NULL; s = s->next)
        if (pc >= __atomic_load_n(&s->lo, __ATOMIC_ACQUIRE) && pc < __atomic_load_n(&s->hi, __ATOMIC_ACQUIRE))
            return 1;
    return 0;
}

#if defined(_WIN32)
#elif defined(__APPLE__) && JJ_X64
#define JW_UC_PC(u)     ((u)->uc_mcontext->__ss.__rip)
#define JW_UC_CTX(u)    ((u)->uc_mcontext->__ss.__r15)
#define JW_UC_KIND(u)   ((u)->uc_mcontext->__ss.__r11)
#define JW_UC_SP(u)     ((u)->uc_mcontext->__ss.__rsp)
#elif defined(__APPLE__)
#define JW_UC_PC(u)     ((u)->uc_mcontext->__ss.__pc)
#define JW_UC_CTX(u)    ((u)->uc_mcontext->__ss.__x[23])
#define JW_UC_KIND(u)   ((u)->uc_mcontext->__ss.__x[16])
#define JW_UC_LR(u)     ((u)->uc_mcontext->__ss.__lr)
#define JW_UC_X9(u)     ((u)->uc_mcontext->__ss.__x[9])
#elif JJ_X64
#define JW_UC_PC(u)     ((u)->uc_mcontext.gregs[REG_RIP])
#define JW_UC_CTX(u)    ((u)->uc_mcontext.gregs[REG_R15])
#define JW_UC_KIND(u)   ((u)->uc_mcontext.gregs[REG_R11])
#define JW_UC_SP(u)     ((u)->uc_mcontext.gregs[REG_RSP])
#else
#define JW_UC_PC(u)     ((u)->uc_mcontext.pc)
#define JW_UC_CTX(u)    ((u)->uc_mcontext.regs[23])
#define JW_UC_KIND(u)   ((u)->uc_mcontext.regs[16])
#define JW_UC_LR(u)     ((u)->uc_mcontext.regs[30])
#define JW_UC_X9(u)     ((u)->uc_mcontext.regs[9])
#endif

#if QJS_EMBED
static int jw_keep_handlers;        /* the program has handlers of its own, which call JS_HandleWasmSignal */
#endif

#if defined(_WIN32)
/* The same with the system's exceptions. Its handlers form a list, and one that does not know an exception leaves it to the next: nobody has to be
   remembered. */
static int jw_fault_ours(const EXCEPTION_RECORD *e, CONTEXT *u)
{
    const JWInstance *in;

    if (e->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || e->NumberParameters < 2 || !jw_in_span((uintptr_t)u->Rip))
        return 0;
    in = (const JWInstance *)(uintptr_t)u->R15;
    if ((uintptr_t)e->ExceptionInformation[1] + JW_GUARD_FRONT - (uintptr_t)in->mem_base >= JW_GUARD_SIZE + JW_GUARD_FRONT)
        return 0;
    u->R11 = JWTR_MEMORY | JWTR_FAULT;
    /* as if the instruction were a call */
    u->Rsp -= 8;
    *(uint64_t *)(uintptr_t)u->Rsp = (uint64_t)u->Rip + 1;
    u->Rip = (uintptr_t)js_wasm_trap;
    return 1;
}

static LONG CALLBACK jw_fault(EXCEPTION_POINTERS *x)
{
    return jw_fault_ours(x->ExceptionRecord, x->ContextRecord) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}
#else
/* A trap of WebAssembly: the thread goes on at the stub for traps when the handler returns. */
static int jw_fault_ours(siginfo_t *si, void *context)
{
    ucontext_t *u = context;
    const JWInstance *in;

    if (!jw_in_span((uintptr_t)JW_UC_PC(u)))
        return 0;
    in = (const JWInstance *)(uintptr_t)JW_UC_CTX(u);
    if ((uintptr_t)si->si_addr + JW_GUARD_FRONT - (uintptr_t)in->mem_base >= JW_GUARD_SIZE + JW_GUARD_FRONT)
        return 0;
    JW_UC_KIND(u) = JWTR_MEMORY | JWTR_FAULT;
    /* as if the instruction were a call */
#if JJ_X64
    JW_UC_SP(u) -= 8;
    *(uint64_t *)(uintptr_t)JW_UC_SP(u) = (uint64_t)JW_UC_PC(u) + 1;
#else
    JW_UC_X9(u) = JW_UC_LR(u);
    JW_UC_LR(u) = JW_UC_PC(u) + 1;
#endif
    JW_UC_PC(u) = (uintptr_t)js_wasm_trap;
    return 1;
}

/*
 * What is not ours goes to the others, each of them once. One that came behind us calls us in turn, as we were there before it: with the same
 * context, from a frame further down. Then it is the turn of the next one. One that jumps out of its handler leaves its entry, and the next signal
 * at the same place finds a frame that is not further down.
 */
static void jw_fault(int sig, siginfo_t *si, void *context)
{
    char *frame = __builtin_frame_address(0);
    uint32_t i, n = sizeof(jw_asked) / sizeof(jw_asked[0]);
    uint32_t at = n;
    JWOld *old = __atomic_load_n(&jw_old[sig == SIGBUS], __ATOMIC_ACQUIRE);
    sigset_t m;

    if (jw_fault_ours(si, context))
        return;
    for (i = 0; i < n; i++)
        if (__atomic_load_n(&jw_asked[i].context, __ATOMIC_ACQUIRE) == context) {
            at = i;
            if (frame < (char *)jw_asked[i].frame)
                old = jw_asked[i].next;
            break;
        }
    for (i = 0; i < n && at == n; i++) {
        void *none = NULL;

        if (__atomic_compare_exchange_n(&jw_asked[i].context, &none, context, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            at = i;
    }
    if (at == n) {                  /* all left by jumps */
        at = __atomic_fetch_add(&jw_nasked, 1, __ATOMIC_RELAXED) % n;
        __atomic_store_n(&jw_asked[at].context, context, __ATOMIC_RELEASE);
    }
    if (old == NULL) {
        /* the instruction runs again, and the system does what it does when nobody handles it */
        __atomic_store_n(&jw_asked[at].context, NULL, __ATOMIC_RELEASE);
        signal(sig, SIG_DFL);
        return;
    }
    jw_asked[at].frame = frame;
    jw_asked[at].next = old->next;
    /* the signals it wants to be left alone by; the thread gets its own back when the handler returns */
    pthread_sigmask(SIG_BLOCK, &old->a.sa_mask, NULL);
    if (old->a.sa_flags & SA_NODEFER) {
        sigemptyset(&m);
        sigaddset(&m, sig);
        pthread_sigmask(SIG_UNBLOCK, &m, NULL);
    }
    if (old->a.sa_flags & SA_SIGINFO)
        old->a.sa_sigaction(sig, si, context);
    else
        old->a.sa_handler(sig);
    __atomic_store_n(&jw_asked[at].context, NULL, __ATOMIC_RELEASE);
}

/* An entry for such a list, which is never freed; as with jw_span_add there are some for when memory is out. The caller has the lock of jw_guard. */
static JWOld *jw_old_new(void)
{
    static JWOld spare[8];
    static uint32_t spared;
    JWOld *o = malloc(sizeof(*o));

    if (o == NULL) {
        if (spared == countof(spare))
            abort();
        o = &spare[spared++];
    }
    return o;
}

/* The list with `now` in front. Without a handler nobody is asked any more. */
static JWOld *jw_with(JWOld *list, const struct sigaction *now)
{
    JWOld *r, **end, *o;

    if (!(now->sa_flags & SA_SIGINFO) && (now->sa_handler == SIG_DFL || now->sa_handler == SIG_IGN))
        return NULL;
    if (list != NULL && list->a.sa_flags == now->sa_flags && list->a.sa_sigaction == now->sa_sigaction && memcmp(&list->a.sa_mask, &now->sa_mask, sizeof(now->sa_mask)) == 0)
        return list;
    r = jw_old_new();
    r->a = *now;
    for (o = list, end = &r->next; o != NULL; o = o->next)
        if (o->a.sa_sigaction != now->sa_sigaction) {
            *end = jw_old_new();
            (*end)->a = o->a;
            end = &(*end)->next;
        }
    *end = NULL;
    return r;
}
#endif

/* Called for each new memory: whoever came after us asks for the signals first, and may not pass them on. */
static void jw_guard(void)
{
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
#if defined(_WIN32)
    static void *handler;
    int keep = 0;

    pthread_mutex_lock(&lock);
#if QJS_EMBED
    keep = __atomic_load_n(&jw_keep_handlers, __ATOMIC_ACQUIRE);
#endif
    if (!keep && handler == NULL && (handler = AddVectoredExceptionHandler(1, jw_fault)) == NULL)
        abort();                    /* code that cannot trap must not run */
#else
    static const int sigs[2] = { SIGSEGV, SIGBUS };
    struct sigaction now, ours;
    int i;

    pthread_mutex_lock(&lock);
    for (i = 0; i < 2; i++) {
#if QJS_EMBED
        if (__atomic_load_n(&jw_keep_handlers, __ATOMIC_ACQUIRE))
            break;
#endif
        if (sigaction(sigs[i], NULL, &now) != 0 || ((now.sa_flags & SA_SIGINFO) && now.sa_sigaction == jw_fault))
            continue;
        memset(&ours, 0, sizeof(ours));
        ours.sa_sigaction = jw_fault;
        ours.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&ours.sa_mask);
        __atomic_store_n(&jw_old[i], jw_with(jw_old[i], &now), __ATOMIC_RELEASE);
        sigaction(sigs[i], &ours, NULL);
    }
#endif
    if (!jw_guarded && jw_unit_state() == JS_WASM_UNIT_USED) {
        uint64_t k;

        /* a module without functions has no code, and the next module's starts at the same address */
        for (k = 0; k < qjs_wasm_unit.n; k++)
            if (qjs_wasm_unit.v[k].size != 0)
                jw_span_add((uintptr_t)qjs_wasm_unit.v[k].code, (uintptr_t)qjs_wasm_unit.v[k].code + qjs_wasm_unit.v[k].size);
    }
    __atomic_store_n(&jw_guarded, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&lock);
}
#endif

/* ---- kept values ---- */

/* The list takes the reference. A list that cannot grow leaves the value alive for good: that is memory lost, and nothing worse. */
static int jw_keep(JSRuntime *rt, JSValue v)
{
    JWStore *st = rt->wasm;

    if (!JS_VALUE_HAS_REF_COUNT(v))
        return 0;
    if (st->nkeep == st->capkeep) {
        uint32_t cap = st->capkeep != 0 ? st->capkeep * 2 : 64;
        JSValue *p = js_realloc_rt(rt, st->keep, cap * sizeof(*p));

        if (p == NULL)
            return -1;
        st->keep = p;
        st->capkeep = cap;
    }
    st->keep[st->nkeep++] = v;
    return 0;
}

/* Give up a reference that memory had: compiled code may have read the value before. What a collection of cycles frees is not kept, as it has looked
   at the stack for that; objects it does not look at are. */
static void jw_drop(JSRuntime *rt, JSValue v)
{
#if QJS_WASM_GC
    /* Nothing but this gives up what refers to an object of wasm, so the last one that does it can see to that. */
    if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && JS_GC_TYPE(JS_VALUE_GET_PTR(v)) == JS_GC_OBJ_TYPE_WASM && JS_RC(JS_VALUE_GET_PTR(v)) > 1) {
        (void)js_rc_drop(JS_VALUE_GET_PTR(v));
        return;
    }
#endif
    if (rt->wasm->depth != 0 && (rt->gc_phase != JS_GC_PHASE_REMOVE_CYCLES || JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT ||
                                 (JS_GC_TYPE(JS_VALUE_GET_PTR(v)) == JS_GC_OBJ_TYPE_WASM && JS_GC_NOTRACE(JS_VALUE_GET_PTR(v)))))
        (void)jw_keep(rt, v);
    else
        JS_FreeValueRT(rt, v);
}

/* A call into compiled code begins or ends; the values are released when none is left. */
static void jw_begin(JWStore *st, void *here)
{
    if (st->depth++ == 0)
        st->top = here;
}
static void jw_end(JSRuntime *rt)
{
    JWStore *st = rt->wasm;

    if (--st->depth != 0)
        return;
    while (st->nkeep != 0)
        JS_FreeValueRT(rt, st->keep[--st->nkeep]);
    st->limkeep = JW_KEEP_MIN;
    st->fresh = 0;
    if (st->capkeep > JW_KEEP_MIN) {
        js_free_rt(rt, st->keep);
        st->keep = NULL;
        st->capkeep = 0;
    }
}

/* The words on the stack, and in the frames of interpreted functions, that can be references. `used`, which is small enough for the first cache, has 1
   for each place that is taken, and 2 when it was asked for. */
typedef struct JWWords { uint64_t *v; uint8_t *used; uint32_t size, n; } JWWords;

static inline uint32_t jw_word_at(const JWWords *w, uint64_t v) { return (uint32_t)(v * 0x9e3779b97f4a7c15ull >> 32) & (w->size - 1); }
/* Where `v` is, or the free place for it. */
static uint32_t jw_word(const JWWords *w, uint64_t v)
{
    uint32_t h = jw_word_at(w, v);

    while (w->v[h] != 0 && w->v[h] != v)
        h = (h + 1) & (w->size - 1);
    return h;
}

/* Called where all registers of compiled code are on the stack or still in the registers C saves for its caller. There is room for some others.
   0 without memory; `v` is to be freed. */
static __attribute__((noinline)) SS_NO_ASAN int jw_seen(JSRuntime *rt, JWWords *w)
{
    JWStore *st = rt->wasm;
    uint32_t n = 0, size = 1024;
    uintptr_t lo, at;
    int pass;

    w->v = NULL;
    w->n = 0;
    __builtin_unwind_init();
#if JJ_X64
    __asm__ volatile("mov %%rsp, %0" : "=r"(lo));
#else
    __asm__ volatile("mov %0, sp" : "=r"(lo));
#endif
    for (pass = 0; pass < 2; pass++) {
        /* the stack, then the frames */
        for (at = lo & ~(uintptr_t)7; at != (uintptr_t)st->ftop; at += 8) {
            uint64_t v;
            uint32_t h;

            if (at == (uintptr_t)st->top && (at = (uintptr_t)st->frames) == (uintptr_t)st->ftop)
                break;
            v = *(const uint64_t *)at;
            if (v >> 48 == JW_ANY_OBJ)
                v &= JS_NB64_P_MASK;                /* an object of JavaScript in a reference of type `any` */
            if (!JS_VALUE_HAS_REF_COUNT((JSValue)v) || (v & JS_NB64_P_MASK) < 4096)
                continue;
            if (pass == 0) {
                n++;
                continue;
            }
            h = jw_word(w, v);
            w->n += w->v[h] == 0;
            w->v[h] = v;
            w->used[h] = 1;
        }
        if (pass == 0) {
            while (size < n * 2)
                size *= 2;
            w->size = size;
            w->v = js_mallocz_rt(rt, size * (sizeof(*w->v) + 1));
            if (w->v == NULL)
                return 0;
            w->used = (uint8_t *)(w->v + size);
        }
    }
    return 1;
}

/* A program that does not come back would keep everything it ever saw. So when the list is long, release what no word on the stack is equal to; what
   that frees puts what it had on the list in turn. An instance stays: the word that needs it is the address of one of its functions. */
static void jw_sweep(JSRuntime *rt)
{
    JWStore *st = rt->wasm;
    uint32_t i, left = 0;
    JWWords w;

    if (!jw_seen(rt, &w)) {
        st->limkeep = st->nkeep * 2;
        st->fresh = 0;
        return;
    }
    for (i = 0; i < st->nkeep; i++) {
        JSValue v = st->keep[i];
        uint32_t h;

#if QJS_WASM_GC
        if (i + 8 < st->nkeep)
            __builtin_prefetch((const char *)JS_VALUE_GET_PTR(st->keep[i + 8]) + JW_OBJ_COUNT, 1);
        if (!w.used[jw_word_at(&w, (uint64_t)v)] && JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT) {
            void *p = JS_VALUE_GET_PTR(v);

            if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_WASM) {
                if (js_rc_drop(p))
                    js_wasm_obj_zero(rt, p);
                continue;
            }
        }
#endif
        h = jw_word(&w, (uint64_t)v);
        if (w.v[h] == 0 && JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT) {
            void *p = JS_VALUE_GET_PTR(v);

#if QJS_WASM_GC
            if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_WASM) {
                if (js_rc_drop(p))
                    js_wasm_obj_zero(rt, p);
                continue;
            }
#endif
            if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT && JS_GetClassID(v) == st->cls[JO_INSTANCE]) {
                if (w.n >= w.size / 4 * 3) {
                    st->keep[left++] = v;           /* no room to remember it */
                    continue;
                }
                w.v[h] = (uint64_t)v;
                w.n++;
            }
        }
        /* of several references to the same value one is enough */
        if (w.v[h] == 0 || w.used[h] == 2) {
            JS_FreeValueRT(rt, v);
        } else {
            w.used[h] = 2;
            st->keep[left++] = v;
        }
    }
    st->nkeep = left;
    st->limkeep = left * 2 > JW_KEEP_MIN ? left * 2 : JW_KEEP_MIN;
    st->fresh = 0;
    js_free_rt(rt, w.v);
}

#if QJS_WASM_GC
/* Whether a struct or an array was ever made. Until then all that code of wasm names is counted: by the list of kept values, or by a table or a global of
   the instance that runs. */
static bool js_wasm_has_objs(const JSRuntime *rt) { return rt->wasm != NULL && rt->wasm->has_objs; }

/* Before the engine frees garbage with cycles: a word on the stack may be the only thing outside of it that names an object, as reading it from
   another one counted nothing. */
static void js_wasm_gc_pin(JSRuntime *rt)
{
    JWStore *st = rt->wasm;
    JSGCObjectHeader *p;
    JWWords w;

    if (st == NULL || st->depth == 0 || !st->has_objs || !jw_seen(rt, &w))
        return;
    GC_EACH_USED(rt, p)
        if (!JS_GC_NOTRACE(p) && (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_WASM || JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT) && w.v[jw_word(&w, (uintptr_t)p)] != 0)
            (void)jw_keep(rt, js_dup(JS_MKPTR(JS_TAG_OBJECT, p)));
    js_free_rt(rt, w.v);
}
#endif

static void jw_poll_now(JWInstance *in)
{
    JSContext *ctx = in->own->ctx;
    JSRuntime *rt = ctx->rt;

    in->poll = in->poll_loops = JW_POLL_EVERY;
#if JW_TEST_ENV && JS_ENABLE_DEBUGGER
    if (jw_test_mode() >= 4)
        jw_test_walk(rt, NULL);
#endif
    if (__js_poll_interrupts(ctx))
        jw_unwind(rt);
    if (rt->wasm->nkeep > rt->wasm->limkeep)
        jw_sweep(rt);
}

/* From js_wasm_poll. */
static void jw_poll(JWInstance *in)
{
#if JS_ENABLE_DEBUGGER
    if (unlikely(in->own->ctx->rt->prof_cpu)) {
        const JWCaller stub = jw_caller();
#if JJ_X64
        /* behind the way back to the stub: the registers it saved, and its way back */
        JWOut o = { .fp = stub.fp, .ret = stub.sp[224 / 8 + 7] };
#else
        JWOut o = { .fp = stub.fp[0], .ret = stub.fp[1] };
#endif

        jw_out(in->own->ctx->rt, &o, __builtin_frame_address(0));
        jw_poll_now(in);
        in->own->ctx->rt->wasm->out = o.prev;
        return;
    }
#endif
    jw_poll_now(in);
}

/* ---- values ---- */

static JSValue jw_func_object(JSContext *ctx, JWFunc *f);

/* The function behind a function object of a module; NULL for every other value. */
static JWFunc *jw_exported(JSContext *ctx, JSValueConst v)
{
    JWFuncObj *o = JS_GetOpaque(v, ctx->rt->wasm->cls[JO_FUNC]);

    return o != NULL ? o->f : NULL;
}

/* What has to be counted so that a reference stays good. */
static JSValue jw_held(JWVal type, uint64_t v)
{
    switch (jw_top(type)) {
    case JWT_EXTERNREF: return (JSValue)v;
    case JWT_EXNREF: return v != 0 ? (JSValue)v : JS_UNDEFINED;
    case JWT_FUNCREF: {
        JSObject *o = v != 0 ? jw_home((JWFunc *)(uintptr_t)v)->own->obj : NULL;

        return o != NULL ? JS_MKPTR(JS_TAG_OBJECT, o) : JS_UNDEFINED;
    }
#if QJS_WASM_GC
    case JWT_ANYREF:
        if (v == 0)
            break;
        if (v >> 48 == JW_ANY_OBJ)
            return (JSValue)(v & JS_NB64_P_MASK);
        return v >> 48 == JW_ANY_INT ? JS_MKVAL(JS_TAG_INT, (uint32_t)v) : (JSValue)v;
#endif
    }
    return JS_UNDEFINED;
}
/* A new reference to it. */
static JSValue jw_hold(JWVal type, uint64_t v) { return js_dup(jw_held(type, v)); }

static JSValue jw_no_vector(JSContext *ctx) { return JS_ThrowTypeError(ctx, "a value of type v128 or exnref cannot be passed to or from JavaScript"); }

static uint32_t jw_super(const void *st, uint32_t i) { return ((const JWStore *)st)->sigs[i]->super; }
static int jw_rsub(const JWStore *st, JWVal a, JWVal b) { return jw_subtype(a, b, jw_super, st); }
static inline JWVal jw_sig_ref(uint32_t sig) { return JWT_FUNCREF | JWR_NONNULL | (sig + 1) << JWR_SHIFT; }

static JWVal jw_rtype(const JWModule *m, JWVal t);
static uint64_t jw_item(JWInstance *in, const JWElem *e, uint32_t i);
static void jw_owner_put(JSRuntime *rt, JWOwner *own);
#if QJS_WASM_GC
/* The types an object of type `t` is of, by the number of their supertypes, itself last. */
static inline uint32_t *jw_supers(const JWType *t) { return (uint32_t *)(void *)(uintptr_t)(t + 1); }
#include "quickjs-wasm-obj.inc"
#endif

/* The value as compiled code has it. No reference is taken. */
static int jw_from_js(JSContext *ctx, JWVal type, JSValueConst v, uint64_t *out)
{
    switch (jw_top(type)) {
    case JWT_I32: {
        int32_t i;

        if (JS_ToInt32(ctx, &i, v))
            return -1;
        *out = (uint32_t)i;
        return 0;
    }
    case JWT_I64: {
        int64_t i;

        if (JS_ToBigInt64(ctx, &i, v))
            return -1;
        *out = (uint64_t)i;
        return 0;
    }
    case JWT_F32: case JWT_F64: {
        double d;

        if (JS_ToFloat64(ctx, &d, v))
            return -1;
        *out = 0;
        if (type == JWT_F32) {
            float f = (float)d;

            memcpy(out, &f, 4);
        } else {
            memcpy(out, &d, 8);
        }
        return 0;
    }
    case JWT_FUNCREF: {
        JWFunc *f = NULL;

        if (JS_IsNull(v) ? (type & JWR_NONNULL) != 0 :
            (f = jw_exported(ctx, v)) == NULL || !jw_rsub(ctx->rt->wasm, jw_sig_ref(jw_origin(f)->sig), type)) {
            JS_ThrowTypeError(ctx, "WebAssembly objects are opaque: function-typed object expected");
            return -1;
        }
        *out = (uintptr_t)f;
        return 0;
    }
    case JWT_V128: case JWT_EXNREF:
        jw_no_vector(ctx);
        return -1;
#if QJS_WASM_GC
    case JWT_ANYREF:
        *out = jw_to_any(ctx->rt, v);
        if (jw_is_of(ctx->rt->wasm, type, *out))
            return 0;
        JS_ThrowTypeError(ctx, "type incompatibility when transforming from/to JS");
        return -1;
#endif
    default:
        if (JS_IsNull(v) ? (type & JWR_NONNULL) != 0 : jw_kind(type) == JWT_NOEXTERN) {
            JS_ThrowTypeError(ctx, "type incompatibility when transforming from/to JS");
            return -1;
        }
        *out = (uint64_t)v;
        return 0;
    }
}

static JSValue jw_to_js(JSContext *ctx, JWVal type, uint64_t v)
{
    switch (jw_top(type)) {
    case JWT_I32: return js_int32((int32_t)(uint32_t)v);
    case JWT_I64: return JS_NewBigInt64(ctx, (int64_t)v);
    case JWT_F32: {
        float f;

        memcpy(&f, &v, 4);
        return js_number((double)f);
    }
    case JWT_F64: {
        double d;

        memcpy(&d, &v, 8);
        return js_number(d);
    }
    case JWT_FUNCREF: return v == 0 ? JS_NULL : jw_func_object(ctx, (JWFunc *)(uintptr_t)v);
    case JWT_V128: case JWT_EXNREF: return jw_no_vector(ctx);
#if QJS_WASM_GC
    case JWT_ANYREF: return jw_from_any(ctx, v);
#endif
    default: return js_dup((JSValue)v);
    }
}

/* Values are stored with the size of their type, so that nothing is read that was not written. */
static uint64_t jw_read(const uint64_t *p, JWVal type)
{
    return type == JWT_I32 || type == JWT_F32 ? *(const uint32_t *)(const void *)p : *p;
}

/* ---- calls ---- */

/* Deal arguments out to registers and stack, as compiled code does; a vector has two words. The number of words on the stack. */
static uint32_t jw_deal(const JWType *t, const uint64_t *a, JWRegs *r, uint64_t *stk)
{
    uint32_t i, g = 0, f = 0, n = 0;

    for (i = 0; i < t->np; i++, a++) {
        if (t->v[i] == JWT_V128) {
            memcpy(f < 8 ? r->f[f] : &stk[n], a++, 16);
            n += f++ < 8 ? 0 : 2;
            continue;
        }
        if (jw_is_fp(t->v[i])) {
            if (f < 8)
                r->f[f++][0] = *a;
            else
                stk[n++] = *a;
        } else if (g < JW_NARG_G) {
            r->g[g++] = *a;
        } else {
            stk[n++] = *a;
        }
    }
    return n;
}

/* Call a function with arguments compiled code understands. The frame of the caller for the engine is made. */
static JSValue jw_call(JSContext *ctx, JWFunc *f, const uint64_t *a)
{
    JSRuntime *rt = ctx->rt;
    JWStore *st = rt->wasm;
    const JWType *t = jw_type_of(f);
    uint64_t small[JW_ARGS], *stk = small;
    void *prev = st->sp, *cprev = st->csp, **from = st->from;
    union JWSlot *top = st->ftop;
#if JS_ENABLE_DEBUGGER
    JWRun *run = st->run;
#endif
    JWOut *out = st->out;
    JSValue ret = JS_EXCEPTION, h;
    uint32_t i, n = 0;
    JWRegs r;
    int ok;

    if (js_check_stack_overflow(rt, JW_STACK_MARGIN + 16 * t->np + 1024))
        return JS_ThrowStackOverflow(ctx);
#if JS_ENABLE_DEBUGGER
    if (unlikely(st->stops_wait) && st->depth == 0)
        js_wasm_give_stops(rt);
#endif
    if (t->np > JW_ARGS) {
        stk = js_malloc(ctx, t->np * sizeof(*stk));
        if (stk == NULL)
            return JS_EXCEPTION;
    }
    memset(&r, 0, sizeof(r));
    n = jw_deal(t, a, &r, stk);
    jw_begin(st, __builtin_frame_address(0));
    /* it may lose its last other reference while it runs */
    h = js_dup(JS_MKPTR(JS_TAG_OBJECT, jw_home(f)->own->obj));
    if (jw_keep(rt, h))
        goto oom;
    for (i = 0; i < t->np; i++)
        if (jw_is_ref(t->v[i])) {
            h = jw_hold(t->v[i], a[i]);
            if (jw_keep(rt, h))
                goto oom;
        }
#if QJS_WASM_GUARD
    /* somebody may have asked for the signals after us, like a crash reporter that starts late */
    if ((++st->enters & (JW_GUARD_EVERY - 1)) == 0)
        jw_guard();
#endif
    st->csp = NULL;
#if JS_ENABLE_DEBUGGER
    if (unlikely(rt->prof_cpu))
        js_prof_edge(ctx, NULL, true);
#endif
    ok = js_wasm_enter(f, &r, stk, n, &st->sp);
    st->sp = prev;
    st->csp = cprev;
    st->from = from;
    st->ftop = top != NULL ? top : st->frames;
    st->out = out;
#if JS_ENABLE_DEBUGGER
    st->run = run;
    if (unlikely(rt->prof_cpu))
        jw_prof_over(ctx, f);
#endif
    if (ok) {
        const JWVal *rt_ = t->v + t->np;

        if (t->nr == 0) {
            ret = JS_UNDEFINED;
        } else if (t->nr == 1) {
            ret = jw_to_js(ctx, rt_[0], jw_is_fp(rt_[0]) ? r.f[0][0] : r.g[0]);
        } else {
            /* making the array runs nothing that could call compiled code, which would write over the results */
            ret = JS_NewArray(ctx);
            for (i = 0; i < t->nr && !JS_IsException(ret); i++) {
                JSValue v = jw_to_js(ctx, rt_[i], i != 0 ? jw_read(&st->results[2 * i], rt_[i]) : jw_is_fp(rt_[0]) ? r.f[0][0] : r.g[0]);

                if (JS_IsException(v) || JS_DefinePropertyValueUint32(ctx, ret, i, v, JS_PROP_C_W_E) < 0) {
                    JS_FreeValue(ctx, ret);
                    ret = JS_EXCEPTION;
                }
            }
        }
    }
    goto done;
oom:
    JS_FreeValueRT(rt, h);
    JS_ThrowOutOfMemory(ctx);
done:
    jw_end(rt);
    if (stk != small)
        js_free(ctx, stk);
    return ret;
}

/* A function object is called. */
static JSValue js_wasm_func_call(JSContext *ctx, JSValueConst func_obj, JSValueConst this_val, int argc, JSValueConst *argv, int flags)
{
    JSRuntime *rt = ctx->rt;
    JSStackFrame sf_s, *sf = &sf_s;
    JWFunc *f = jw_exported(ctx, func_obj);
    const JWType *t = jw_type_of(f);
    uint64_t small[JW_ARGS], *a = small;
    JSValue ret = JS_EXCEPTION;
    uint32_t i;

    (void)this_val;
    if (js_check_stack_overflow(rt, JW_STACK_MARGIN))
        return JS_ThrowStackOverflow(ctx);
    if (t->vec)
        return jw_no_vector(ctx);
    ctx = jw_home(f)->own->ctx;
    sf->prev_frame = rt->current_stack_frame;
    regvm_light_seal(rt, rt->regvm_cur);
    sf->rv_light = rt->regvm_cur;
    sf->rv_rec = NULL;
    rt->regvm_cur = NULL;
    REGVM_SET_ROOT(sf, NULL, 0);
    rt->current_stack_frame = sf;
    sf->is_strict_mode = false;
    sf->is_constructor = (flags & JS_CALL_FLAG_CONSTRUCTOR) != 0;
    sf->cur_func = unsafe_unconst(func_obj);
    sf->arg_count = argc;
    if (t->np > JW_ARGS && (a = js_malloc(ctx, t->np * sizeof(*a))) == NULL)
        goto done;
    for (i = 0; i < t->np; i++)
        if (jw_from_js(ctx, t->v[i], i < (uint32_t)argc ? argv[i] : JS_UNDEFINED, &a[i]))
            goto done;
    ret = jw_call(ctx, f, a);
done:
    if (a != small && a != NULL)
        js_free(ctx, a);
    rt->regvm_cur = sf->rv_light;
    rt->current_stack_frame = sf->prev_frame;
    return ret;
}

/* Several results come as a list. They are converted one after the other, which may run anything, so no value is on its way in the meantime. */
static int jw_host_results(JSContext *ctx, const JWType *t, JSValueConst res, uint64_t *w, JSValue *list)
{
    const JWVal *rt_ = t->v + t->np;
    int64_t n;
    uint32_t i;

    *list = iterator_to_array(ctx, res);
    if (JS_IsException(*list) || JS_GetLength(ctx, *list, &n))
        return -1;
    if (n != t->nr) {
        JS_ThrowTypeError(ctx, "multi-return length mismatch");
        return -1;
    }
    for (i = 0; i < t->nr; i++) {
        /* the array holds the value on */
        JSValue v = JS_GetPropertyUint32(ctx, *list, i);
        int bad = JS_IsException(v) || jw_from_js(ctx, rt_[i], v, &w[i]);

        JS_FreeValue(ctx, v);
        if (bad)
            return -1;
    }
    return 0;
}

/* Call a function of JavaScript. In front of `stk` is the frame of the stub. Returns the size of the arguments on the stack, or
   JW_FAILED with an exception. */
#define JW_FAILED UINT64_MAX
static uint64_t jw_host_call(JWFunc *f, JWRegs *r, const uint64_t *stk)
{
    JWInstance *in = jw_home(f);
    JWOwner *own = in->own;
    JSContext *ctx = own->ctx;
    JSRuntime *rt = ctx->rt;
    JWStore *st = rt->wasm;
    const JWType *t = jw_type_of(f);
    const JWVal *rt_ = t->v + t->np;
    JSValue small[JW_ARGS], *a = small, res = JS_EXCEPTION, list = JS_UNDEFINED;
    uint64_t w_small[JW_ARGS], *w = w_small;
    uint32_t i, g = 0, d = 0, n = 0, room = t->np > t->nr ? t->np : t->nr, made = 0;
    int ok = 0;
    JWOut o;

    jw_out(rt, &o, (const char *)(stk - 2) + JW_BRIEF);
#if JW_TEST_ENV && JS_ENABLE_DEBUGGER
    if (jw_test_mode() >= 4)
        jw_test_walk(rt, NULL);
#endif
    if (st->nkeep > st->limkeep)
        jw_sweep(rt);
    if (t->vec) {
        jw_no_vector(ctx);
        goto done;
    }
    if (room > JW_ARGS) {
        a = js_malloc(ctx, room * (sizeof(*a) + sizeof(*w)));
        if (a == NULL)
            goto done;
        w = (uint64_t *)(void *)(a + room);
    }
    for (; made < t->np; made++) {
        uint64_t v;

        if (jw_is_fp(t->v[made]))
            v = d < 8 ? r->f[d++][0] : stk[n++];
        else
            v = g < JW_NARG_G ? r->g[g++] : stk[n++];
        a[made] = jw_to_js(ctx, t->v[made], v);
        if (JS_IsException(a[made]))
            goto done;
    }
    res = JS_Call(ctx, own->imps[f->idx & JWF_IDX], JS_UNDEFINED, (int)t->np, vc(a));
    if (JS_IsException(res))
        goto done;
    if (t->nr == 1) {
        if (jw_from_js(ctx, rt_[0], res, &w[0]))
            goto done;
    } else if (t->nr > 1 && jw_host_results(ctx, t, res, w, &list)) {
        goto done;
    }
    /* nothing runs from here on: the values may be put where the next call would overwrite them */
    for (i = 0; i < t->nr; i++) {
        if (jw_is_ref(rt_[i])) {
            JSValue h = jw_hold(rt_[i], w[i]);

            if (jw_keep(rt, h)) {
                JS_FreeValueRT(rt, h);
                JS_ThrowOutOfMemory(ctx);
                goto done;
            }
        }
        if (i != 0)
            st->results[2 * i] = w[i];
        else if (jw_is_fp(rt_[0]))
            r->f[0][0] = w[0];
        else
            r->g[0] = w[0];
    }
    ok = 1;
done:
    for (i = 0; i < made; i++)
        JS_FreeValue(ctx, a[i]);
    JS_FreeValue(ctx, res);
    JS_FreeValue(ctx, list);
    if (a != small)
        js_free(ctx, a);
    st->out = o.prev;
    return ok ? 8 * (uint64_t)((n + 1) & ~1u) : JW_FAILED;
}
#if JS_ENABLE_DEBUGGER
static __attribute__((noinline)) uint64_t jw_prof_host(JWFunc *f, JWRegs *r, const uint64_t *stk, JWOut *o);
#endif
/* The same from compiled code. */
static uint64_t jw_host(JWFunc *f, JWRegs *r, const uint64_t *stk)
{
    void **stub = (void **)(uintptr_t)stk - 2;
    uint64_t n;

#if JS_ENABLE_DEBUGGER
    if (unlikely(jw_home(f)->own->ctx->rt->prof_cpu)) {
        JWOut o = { .fp = stub[0], .ret = stub[1] };

        jw_out(jw_home(f)->own->ctx->rt, &o, stub);
        n = jw_prof_host(f, r, stk, &o);
        jw_home(f)->own->ctx->rt->wasm->out = o.prev;
    } else
#endif
        n = jw_host_call(f, r, stk);
    if (n == JW_FAILED)
        jw_raise(jw_home(f)->own->ctx->rt, stub);
    return n;
}

/* ---- the code of a module ---- */

static int jw_has_loop(JWInstance *in, uint32_t i);

static int jw_cpu(void)
{
#if JJ_X64
    return __builtin_cpu_supports("sse4.2") && __builtin_cpu_supports("popcnt");
#else
    return 1;
#endif
}

static int jw_unit_state(void)
{
    const JWUnit *u = &qjs_wasm_unit;

    if (u == NULL || u->magic != JW_UNIT_MAGIC)
        return JS_WASM_UNIT_NONE;
    if (u->version != JW_LAYOUT_VERSION || (u->arch != JW_ARCH && u->arch != JW_ARCH_CPU))     /* code that checks for itself runs in every build */
        return JS_WASM_UNIT_OTHER;
    return JS_WASM_UNIT_USED;
}

int JS_HandleWasmSignal(int sig, void *info, void *context)
{
#if QJS_WASM_GUARD && defined(_WIN32)
    return sig == (int)EXCEPTION_ACCESS_VIOLATION && info != NULL && context != NULL && jw_fault_ours(info, context);
#elif QJS_WASM_GUARD
    return (sig == SIGSEGV || sig == SIGBUS) && info != NULL && context != NULL && jw_fault_ours(info, context);
#else
    return 0;
#endif
}

void JS_InstallWasmSignalHandler(void)
{
#if QJS_WASM_GUARD
    if (__atomic_load_n(&jw_guarded, __ATOMIC_ACQUIRE))
        jw_guard();
#endif
}

int JS_GetWasmUnitState(JSRuntime *rt)
{
    (void)rt;
    return jw_unit_state();
}

/* The code that was compiled for exactly these bytes. */
static const JWSaved *jw_saved(const JWModule *m)
{
    uint8_t sum[32];
    int have = 0;
    uint64_t i;

    if (jw_unit_state() != JS_WASM_UNIT_USED)
        return NULL;
    for (i = 0; i < qjs_wasm_unit.n; i++) {
        const JWSaved *s = &qjs_wasm_unit.v[i];

        if (s->len != m->len || s->nfuncs != m->nfuncs - m->nimpf)
            continue;
        if (!have)
            jw_blake2b(sum, m->bytes, m->len);
        have = 1;
        if (memcmp(sum, s->sum, sizeof(sum)) == 0)
            return s;
    }
    return NULL;
}

#if JW_COMPILER
static JSJitMem *jw_code_memory(JWStore *st)
{
    if (st->code == NULL && !st->code_failed) {
        st->code = js_jit_mem_new(JW_MEM_CODE, (const void *)(uintptr_t)jw_trap_at, st->host);
        st->code_failed = st->code == NULL;
#if QJS_WASM_GUARD
        if (st->code != NULL) {
            uintptr_t lo, hi;

            js_jit_mem_span(st->code, &lo, &hi);
            jw_span_add(lo, hi);
        }
#endif
    }
    return st->code;
}

static void *jw_install(JWStore *st, const uint8_t *code, uint32_t len)
{
    JSJitMem *m = jw_code_memory(st);
    void *p = m != NULL ? js_jit_mem_alloc(m, len, 1) : NULL;

    if (p == NULL)
        return NULL;
    if (js_jit_mem_begin(m, p, len) < 0) {
        js_jit_mem_free(m, p, len);
        return NULL;
    }
    memcpy(p, code, len);
    js_jit_mem_end(m);
    return p;
}

#include "quickjs-wasm-cache.inc"

/* All functions were compiled: keep the code. Called by the thread. */
static void jw_keep_code(JWModule *m, JWComp *k)
{
    JWCodes *c = m->code;
    uint32_t n = m->nfuncs - m->nimpf, i;
    size_t size = 0, at = 0;
    uint8_t *p, s;

    /* what the main thread is compiling right now is compiled once more: else it would be missing for good */
    for (i = 0; i < n; i++) {
        char err[160];
        JWCode o;

        pthread_mutex_lock(&c->lock);
        s = c->wait[i] == NULL && c->state[i] == JF_TAKEN;
        pthread_mutex_unlock(&c->lock);
        if (!s || !jw_compile(k, i, 0, &o, err, sizeof(err)) || (p = jw_malloc(o.len)) == NULL)
            continue;
        memcpy(p, o.code, o.len);
        pthread_mutex_lock(&c->lock);
        if (c->wait[i] == NULL) {
            c->wait[i] = p;
            c->waitlen[i] = o.len;
            p = NULL;
        }
        pthread_mutex_unlock(&c->lock);
        jw_free(p);
    }
    /* what is in `wait` stays there as long as `keeping` is set */
    pthread_mutex_lock(&c->lock);
    for (i = 0; i < n; i++)
        size += ((size_t)c->waitlen[i] + 15) & ~(size_t)15;
    pthread_mutex_unlock(&c->lock);
    p = size != 0 ? jw_cache_image(n, size) : NULL;
    if (p != NULL) {
        uint32_t *offs = (uint32_t *)(void *)(p + sizeof(JWCacheHead));
        uint8_t *code = p + jw_cache_code_at(n);

        for (i = 0; i < n; i++) {
            const uint8_t *q;
            size_t len;

            pthread_mutex_lock(&c->lock);
            q = c->wait[i];
            len = c->waitlen[i];
            pthread_mutex_unlock(&c->lock);
            if (q == NULL || len > size - at) {
                offs[i] = JW_NO_CODE;
                continue;
            }
            offs[i] = (uint32_t)at;
            memcpy(code + at, q, len);
            at += (len + 15) & ~(size_t)15;
        }
        jw_cache_store(&c->job, p, n, at);
        jw_free(p);
    }
}

/* Nothing more is kept: free what was only there for that. */
static void jw_keep_end(JWModule *m)
{
    JWCodes *c = m->code;
    uint32_t n = m->nfuncs - m->nimpf, i;

    pthread_mutex_lock(&c->lock);
    c->keeping = 0;
    for (i = 0; i < n; i++)
        if (c->state[i] == JF_TAKEN && i + 1 != c->reading) {
            jw_free(c->wait[i]);
            c->wait[i] = NULL;
        }
    pthread_mutex_unlock(&c->lock);
}

/* Compiles the functions of a large module that nobody has called yet. It touches the module's reading only, and memory from malloc. */
static void *jw_thread(void *arg)
{
    JWModule *m = arg;
    JWCodes *c = m->code;
    uint32_t n = m->nfuncs - m->nimpf, i;
    JWComp *k = jw_comp_new(m);
    char err[160];

    for (i = 0; k != NULL && i < n; i++) {
        uint8_t *p = NULL;
        JWCode o;
        int go;

        pthread_mutex_lock(&c->lock);
        go = !c->quit && c->waiting < JW_WAITING;
        if (go && c->state[i] == JF_NONE)
            c->state[i] = JF_BUSY;
        else
            p = (uint8_t *)err;             /* somebody else's */
        pthread_mutex_unlock(&c->lock);
        if (!go)
            break;
        if (p != NULL)
            continue;
        if (jw_compile(k, i, 0, &o, err, sizeof(err)) && (p = jw_malloc(o.len)) != NULL)
            memcpy(p, o.code, o.len);
        pthread_mutex_lock(&c->lock);
        if (p != NULL) {
            c->wait[i] = p;
            c->waitlen[i] = o.len;
            c->waiting += o.len;
        }
        c->state[i] = p != NULL ? JF_READY : JF_FAILED;
        pthread_cond_broadcast(&c->done);
        pthread_mutex_unlock(&c->lock);
    }
    if (c->keeping) {
        if (k != NULL && i == n)
            jw_keep_code(m, k);
        jw_keep_end(m);
    }
    jw_comp_free(k);
    return NULL;
}

/* Function `i` of a module that is compiled one by one; NULL: it is interpreted, with `*later` only for this call. */
static const void *jw_code_of(JWInstance *in, uint32_t i, int *later)
{
    JWStore *st = in->own->ctx->rt->wasm;
    JWModule *m = in->own->m;
    JWCodes *c = m->code;
    uint8_t *made = NULL, s, mine = 1;
    char err[160];
    JWCode o;

    if (c->fn == NULL || (jw_test_mode() == 3 && (i & 1)))
        return NULL;
    if (c->fn[i] != NULL)
        return c->fn[i];
    memset(&o, 0, sizeof(o));
    pthread_mutex_lock(&c->lock);
    s = c->state[i];
    if ((s == JF_NONE || s == JF_BUSY) && c->ncalls[i] < JW_INTERP_CALLS && jw_test_mode() == 0) {
        /* what is called only once or twice runs sooner this way; but a loop may go on for as long as it likes */
        pthread_mutex_unlock(&c->lock);
        if (!jw_has_loop(in, i)) {
            c->ncalls[i]++;
            *later = 1;
            return NULL;
        }
        pthread_mutex_lock(&c->lock);
    }
    while ((s = c->state[i]) == JF_BUSY)
        pthread_cond_wait(&c->done, &c->lock);
    if (s == JF_READY) {
        made = c->wait[i];
        o.code = made;
        o.len = c->waitlen[i];
        if (c->keeping) {
            mine = 0;               /* the thread still needs it */
            c->reading = i + 1;
        } else {
            c->wait[i] = NULL;
            c->waiting -= o.len;
        }
    }
    if (s != JF_FAILED)
        c->state[i] = JF_TAKEN;
    pthread_mutex_unlock(&c->lock);
    if (s == JF_FAILED)
        return NULL;
    if (made == NULL) {
        if (c->comp == NULL)
            c->comp = jw_comp_new(m);
        if (c->comp == NULL || !jw_compile(c->comp, i, 0, &o, err, sizeof(err)))
            return NULL;            /* too large, or there is no memory */
    }
    c->fnlen[i] = o.len;
    c->fn[i] = jw_install(st, o.code, o.len);
    if (made == NULL) {
        /* compiled here: a copy for what is kept */
        pthread_mutex_lock(&c->lock);
        if (c->keeping && c->wait[i] == NULL && (c->wait[i] = jw_malloc(o.len)) != NULL) {
            memcpy(c->wait[i], o.code, o.len);
            c->waitlen[i] = o.len;
        }
        pthread_mutex_unlock(&c->lock);
    } else if (mine) {
        jw_free(made);
    }
    return c->fn[i];
}

/* 1: the functions are compiled one by one, 0: at once */
static int jw_one_by_one(const JWModule *m)
{
    uint32_t n = m->nfuncs - m->nimpf, i, sum = 0;

    if (jw_test_mode() != 0)
        return 1;
    for (i = 0; i < n; i++)
        if ((sum += m->body[i].len) > JW_AT_ONCE)
            return 1;
    return 0;
}

/* All functions of a small module, or 0. With `key` the code is kept. */
static int jw_compile_at_once(JWStore *st, JWModule *m, JWComp *k, const uint8_t *key)
{
    JWCodes *c = m->code;
    uint32_t n = m->nfuncs - m->nimpf;
    char err[160];
    uint8_t *code, *p;

    c->offs_own = jw_malloc((m->nfuncs - m->nimpf + 1) * sizeof(*c->offs_own));
    code = c->offs_own != NULL ? jw_compile_all(k, c->offs_own, &c->size, err, sizeof(err)) : NULL;
    if (code == NULL)
        return 0;
    c->block = jw_install(st, code, c->size);
    c->base = c->block;
    c->offs = c->offs_own;
    if (key != NULL && jw_cache_job(st, &c->job, key)) {
        p = jw_cache_image(n, c->size);
        if (p != NULL) {
            memcpy(p + sizeof(JWCacheHead), c->offs, (size_t)n * 4);
            memcpy(p + jw_cache_code_at(n), code, c->size);
            jw_cache_store(&c->job, p, n, c->size);
            jw_free(p);
        }
        jw_cache_job_end(&c->job);
    }
    jw_free(code);
    return c->block != NULL;
}

/* Get ready to compile function by function. Without memory for that, all of them are interpreted. */
static void jw_compile_later(const JWStore *st, JWModule *m, const uint8_t *key)
{
    uint32_t n = m->nfuncs - m->nimpf;
    JWCodes *c = m->code;

    c->fn = jw_calloc(n + 1, sizeof(*c->fn));
    c->fnlen = jw_calloc(n + 1, sizeof(*c->fnlen));
    c->state = jw_calloc(n + 1, 1);
    c->ncalls = jw_calloc(n + 1, 1);
    c->wait = jw_calloc(n + 1, sizeof(*c->wait));
    c->waitlen = jw_calloc(n + 1, sizeof(*c->waitlen));
    if (c->fn == NULL || c->fnlen == NULL || c->state == NULL || c->ncalls == NULL || c->wait == NULL || c->waitlen == NULL) {
        jw_free(c->fn);
        c->fn = NULL;
        return;
    }
    pthread_mutex_init(&c->lock, NULL);
    pthread_cond_init(&c->done, NULL);
    c->locks = 1;
    c->job.dir = -1;
    c->keeping = key != NULL && jw_cache_job(st, &c->job, key);
#if defined(_SC_NPROCESSORS_ONLN)
    if (sysconf(_SC_NPROCESSORS_ONLN) > 1)
#endif
    {
        pthread_attr_t a;

        pthread_attr_init(&a);
        pthread_attr_setstacksize(&a, (size_t)4 << 20);
        c->threaded = pthread_create(&c->thread, &a, jw_thread, m) == 0;
        pthread_attr_destroy(&a);
    }
    if (!c->threaded)
        c->keeping = 0;             /* nobody would ever have all of it */
}
#endif

/* Check a module and get what runs it. 0: it is not valid, `err` of the module says why. With `only_check` it is not going to run. */
static int jw_prepare(JSRuntime *rt, JWModule *m, int only_check)
{
    uint32_t n = m->nfuncs - m->nimpf, i, how = 0;
    const JWSaved *s;
    JWCodes *c;

    if (m->err[0] != 0)
        return 0;
    c = m->code = jw_calloc(1, sizeof(*c));
    if (c == NULL)
        goto oom;
#if JS_ENABLE_DEBUGGER
    m->stops = rt->debug_wasm || jw_test_mode() == 4 || jw_test_mode() == 5;
#if JW_TEST_ENV
    if (jw_test_mode() == 6) {
        static uint32_t count;

        how = count++ % 3;          /* one with stops, one compiled, one interpreted */
        m->stops = how == 0;
    }
#endif
#endif
    s = jw_cpu() && !m->stops ? jw_saved(m) : NULL;
    if (s != NULL) {
        c->base = s->code;
        c->offs = s->offs;
        c->size = (uint32_t)s->size;
        return 1;
    }
    c->comp = jw_comp_new(m);
    if (c->comp == NULL)
        goto oom;
    if (n == 0)
        return 1;
#if JW_COMPILER
    if (!only_check && jw_cpu() && jw_test_mode() != 2 && how != 2 && !m->stops && jw_code_memory(rt->wasm) != NULL) {
        int later = jw_one_by_one(m);
        uint8_t sum[32], *key = NULL;
        size_t size = 0;

        for (i = 0; i < n; i++)
            size += m->body[i].len;
        if (jw_test_mode() == 0 && size >= JW_CACHE_LEAST && jw_cache_on(rt->wasm)) {
            key = sum;
            jw_cache_key(m, key);
            if (jw_cache_load(rt->wasm, m, key))
                return 1;           /* it was valid when it was compiled */
        }
        if (!later && jw_compile_at_once(rt->wasm, m, c->comp, key))
            return 1;
        /* not valid, or not to be compiled as a whole; the first shows here */
        for (i = 0; i < n; i++)
            if (!jw_validate(c->comp, i, m->err, sizeof(m->err)))
                return 0;
        m->seen = 1;
        jw_compile_later(rt->wasm, m, key);
        return 1;
    }
#endif
    (void)rt;
    (void)only_check;
    (void)how;
    for (i = 0; i < n; i++)
        if (!jw_validate(c->comp, i, m->err, sizeof(m->err)))
            return 0;
#if !JW_COMPILER
    /* there is nothing to compile later, for which it would be kept */
    jw_comp_free(c->comp);
    c->comp = NULL;
#endif
    return 1;
oom:
    snprintf(m->err, sizeof(m->err), "out of memory");
    return 0;
}

static void jw_ifn_free(JWIFn *f);
static JWPlaces jw_no_places;
#if JW_COMPILER
/* Nobody compiles for the module any more in the background. */
static void jw_thread_end(JWCodes *c)
{
    if (!c->threaded)
        return;
    pthread_mutex_lock(&c->lock);
    c->quit = 1;
    pthread_mutex_unlock(&c->lock);
    pthread_join(c->thread, NULL);
    c->threaded = 0;
}
#endif

static void jw_codes_free(JSRuntime *rt, const JWModule *m, JWCodes *c)
{
    uint32_t n = m->nfuncs - m->nimpf, i;
#if JW_COMPILER
    JWStore *st = rt->wasm;

    jw_thread_end(c);
    if (c->locks) {
        pthread_mutex_destroy(&c->lock);
        pthread_cond_destroy(&c->done);
        jw_cache_job_end(&c->job);
    }
    if (c->map != NULL)
        munmap(c->map, c->maplen);
    if (c->block != NULL)
        js_jit_mem_free(st->code, c->block, c->size);
    for (i = 0; c->locks && i < n; i++) {
        if (c->fn[i] != NULL)
            js_jit_mem_free(st->code, c->fn[i], c->fnlen[i]);
        jw_free(c->wait[i]);
    }
    jw_free(c->fn);
    jw_free(c->fnlen);
    for (i = 0; c->places != NULL && i < n; i++)
        if (c->places[i] != &jw_no_places)
            jw_free(c->places[i]);
    jw_free(c->places);
    jw_free(c->state);
    jw_free(c->ncalls);
    jw_free(c->wait);
    jw_free(c->waitlen);
#else
    (void)rt;
#endif
    jw_free(c->names);
    jw_free(c->url);
    for (i = 0; c->ifn != NULL && i < n; i++)
        jw_ifn_free(c->ifn[i]);
    jw_free(c->ifn);
    jw_comp_free(c->comp);
    jw_free(c->offs_own);
    jw_free(c);
}

static void jw_module_put(JSRuntime *rt, JWModule *m)
{
    if (m->refs == 1 && m->code != NULL) {
#if JS_ENABLE_DEBUGGER
        JWCodes *older = ((JWCodes *)m->code)->older;

        if (older != NULL)
            jw_codes_free(rt, m, older);
#endif
        /* other code may come to where this was */
        if (rt->wasm != NULL && rt->wasm->found != NULL) {
            jw_free(rt->wasm->found);
            rt->wasm->found = NULL;
        }
        jw_codes_free(rt, m, m->code);
        m->code = NULL;
    }
#if QJS_EMBED
    if (m->refs == 1 && m->shared != NULL)
        js_wasm_module_gone(m);
#endif
    jw_module_free(m);
}

static JWPair *jw_pairs(JWTable *t) { return (JWPair *)(void *)((uint8_t *)t->v + jw_off_pairs(t->pairs)); }

/* What a call finds at a pair. Code that wants its JWFunc in a register is not there: something is in front of it that gets it. */
static void jw_set_pair(JWTable *t, uint32_t i, JWFunc *f)
{
    JWPair *p = &jw_pairs(t)[i];

    p->f = f;
    p->code = f == NULL ? (const void *)js_wasm_null :
              f->code == (const void *)js_wasm_lazy || f->code == (const void *)js_wasm_interp ? (const void *)js_wasm_pair : f->code;
}

/* A function is called for which nobody has looked for code yet: what runs it. */
static const void *jw_lazy(JWFunc *f)
{
    JWFunc *o = jw_origin(f);
    const void *p = NULL;
    int later = 0;

#if JW_COMPILER
    p = jw_code_of(jw_home(o), (o->idx & JWF_IDX) - jw_home(o)->own->m->nimpf, &later);
#endif
    if (p == NULL)
        p = (const void *)js_wasm_interp;
    if (!later) {
        JWOwner *own = jw_home(o)->own;
        uint32_t i, k;

        o->code = f->code = p;
        for (i = own->m->nimpt; i < own->m->ntables; i++) {
            JWTable *t = own->tabu[i].t;

            if (t != NULL && t->pairs != 0 && (k = t->where[o->idx & JWF_IDX]) != 0 && k != ~0u && jw_pairs(t)[k - 1].f == o)
                jw_set_pair(t, k - 1, o);
        }
    }
    return p;
}

/* Whether the host lets bytes become code; if not there is an exception. */
static int jw_may_compile(JSContext *ctx, const char *what)
{
#if QJS_EMBED
    int r = ctx->rt->embed.wasm_codegen_hook != NULL ? js_embed_wasm_codegen(ctx) : 1;

    if (r == 0)
        jw_throw(ctx, JO_COMPILE_ERROR, "%s: Wasm code generation disallowed by embedder", what);
    return r > 0;
#else
    (void)ctx;
    (void)what;
    return 1;
#endif
}

#if JS_ENABLE_DEBUGGER
/* Tells the debugger of a new module. */
static void jw_tell_module(JSContext *ctx, JWModule *m)
{
    JSRuntime *rt = ctx->rt;
    uint32_t known = 0;
    /* a debugger that comes later can be told once more */
    const JSDebugScript info = { .id = m->script != 0 ? m->script : ++rt->next_script, .ctx = ctx, .filename = "", .line = 1, .col = 1, .wasm = m->bytes, .wasm_len = m->len, .wasm_stops = true, .known_as = &known };

    rt->debug_script(&info, rt->debug_script_opaque);
    m->script = known != 0 ? known : info.id;
}
#endif

#if JS_ENABLE_DEBUGGER
/* Tells of the modules with an instance. */
static void js_wasm_list_older(JSContext *ctx, JSDebugScriptFunc *cb, void *opaque)
{
    JWStore *st = ctx->rt->wasm;
    struct list_head *el;

    if (st == NULL || ctx->rt->debug_script != cb || ctx->rt->debug_script_opaque != opaque)
        return;
    list_for_each(el, &st->owners) {
        const JWOwner *own = list_entry(el, JWOwner, link);

        if (own->ctx == ctx)
            jw_tell_module(ctx, own->m);
    }
}
#endif

/* What is wrong with the module is that there was no memory to look at it: it may be a good one. */
static int jw_no_memory(const JWModule *m) { return strstr(m->err, "out of memory") != NULL; }

/* The bytes become the module's. NULL with an exception, or a module that can run. `what` names the function of the interface for the message. */
static JWModule *jw_module_new(JSContext *ctx, uint8_t *bytes, uint32_t len, const char *what)
{
    JWModule *m;

    jw_memory_of(ctx->rt);
    m = jw_parse(bytes, len);
    if (m == NULL) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    if (!jw_prepare(ctx->rt, m, 0)) {
        if (jw_no_memory(m))
            JS_ThrowOutOfMemory(ctx);
        else
            jw_throw(ctx, JO_COMPILE_ERROR, "%s: %s", what, m->err);
        jw_module_put(ctx->rt, m);
        return NULL;
    }
#if JS_ENABLE_DEBUGGER
    if (unlikely(ctx->rt->debug_script != NULL))
        jw_tell_module(ctx, m);
#endif
    return m;
}

/* A copy of what a buffer or a view has, from jw_malloc. -1 with an exception. */
static int jw_bytes(JSContext *ctx, JSValueConst v, uint8_t **out, uint32_t *plen, const char *what)
{
    JSValue buf = JS_UNDEFINED;
    size_t n = 0, off = 0, len = 0;
    int cls = JS_GetClassID(v), whole = 0;
    const JSObject *under = cls == JS_CLASS_ARRAY_BUFFER ? JS_VALUE_GET_OBJ(v) :
                            cls == JS_CLASS_DATAVIEW || JS_GetTypedArrayType(v) >= 0 ? JS_VALUE_GET_OBJ(v)->u.typed_array->buffer : NULL;
    uint8_t *p;

    if (under != NULL && under->u.array_buffer->detached) {
        p = NULL;                   /* it has no bytes, which is not an error yet */
        goto copy;
    }
    if (cls == JS_CLASS_ARRAY_BUFFER || cls == JS_CLASS_SHARED_ARRAY_BUFFER) {
        buf = js_dup(v);
        whole = 1;
    } else if (cls == JS_CLASS_DATAVIEW) {
        JSValue l = js_dataview_get_byteLength(ctx, v);
        double d;

        if (JS_IsException(l) || JS_ToFloat64(ctx, &d, l))
            return -1;
        len = (size_t)d;
        off = JS_VALUE_GET_OBJ(v)->u.typed_array->offset;
        buf = js_dup(JS_MKPTR(JS_TAG_OBJECT, JS_VALUE_GET_OBJ(v)->u.typed_array->buffer));
    } else if (JS_GetTypedArrayType(v) >= 0) {
        buf = JS_GetTypedArrayBuffer(ctx, v, &off, &len, NULL);
        if (JS_IsException(buf))
            return -1;
        len = (size_t)JS_VALUE_GET_OBJ(v)->u.array.count * ((size_t)1 << typed_array_size_log2(cls));
    } else {
        JS_ThrowTypeError(ctx, "%s: Argument 0 must be a buffer source", what);
        return -1;
    }
    p = JS_GetArrayBuffer(ctx, &n, buf);
    if (p == NULL) {
        JS_FreeValue(ctx, buf);
        if (JS_HasException(ctx))
            return -1;
        buf = JS_UNDEFINED;
        n = 0;
    }
    if (whole)
        len = n;
    if (off > n || len > n - off)
        len = 0;
copy:
    jw_memory_of(ctx->rt);
    *out = jw_malloc(len != 0 ? len : 1);
    if (*out != NULL && len != 0)
        memcpy(*out, p + off, len);
    JS_FreeValue(ctx, buf);
    if (*out == NULL) {
        JS_ThrowOutOfMemory(ctx);
        return -1;
    }
    *plen = (uint32_t)len;
    return 0;
}

/* ---- memories ---- */

#if QJS_WASM_GUARD
#define JW_FRONT JW_GUARD_FRONT
#else
#define JW_FRONT 0
#endif

/* ---- shared ones ---- */

#if QJS_EMBED
static JWShared *js_store_wasm(const QJSStore *s);
#endif

static js_once_t jw_shared_once = JS_ONCE_INIT;
static js_mutex_t jw_shared_lock;   /* it is there once there was a shared memory */
static JWShared *jw_shared_all;     /* read without the lock only to see that there is none */

static void jw_shared_init(void) { js_mutex_init(&jw_shared_lock); }

/* The shared memory that starts at `base`, with one more reference, or NULL. An address from anywhere will do. */
static JWShared *jw_shared_find(const void *base)
{
    JWShared *s;

    if (__atomic_load_n(&jw_shared_all, __ATOMIC_ACQUIRE) == NULL)
        return NULL;
    js_mutex_lock(&jw_shared_lock);
    for (s = jw_shared_all; s != NULL && s->base != base; s = s->next)
        ;
    if (s != NULL)
        s->refs++;
    js_mutex_unlock(&jw_shared_lock);
    return s;
}

static void jw_shared_put(JWShared *s)
{
    JWShared **p;
    int last;

    js_mutex_lock(&jw_shared_lock);
    last = --s->refs == 0;
    for (p = &jw_shared_all; last && *p != s; p = &(*p)->next)
        ;
    if (last)
        __atomic_store_n(p, s->next, __ATOMIC_RELEASE);
    js_mutex_unlock(&jw_shared_lock);
    if (!last)
        return;
    if (s->from.release != NULL)
        s->from.release(s->from.opaque, s->base, s->size);
    else
        munmap(s->base - JW_FRONT, s->reserved + JW_FRONT);
    js_mutex_destroy(&s->lock);
    free(s);
}

static inline size_t jw_memory_size(const JWMemory *m) { return m->sh != NULL ? __atomic_load_n(&m->sh->size, __ATOMIC_ACQUIRE) : m->size; }

/* The size is read by the code of other threads at the same time. */
static void jw_user_size(JWMemUser *u, size_t size)
{
    __atomic_store_n(&u->ref->size, size, __ATOMIC_RELEASE);
    if (u->ref == (void *)u->in)
        __atomic_store_n(&u->in->mem_near, jw_near_end(size), __ATOMIC_RELEASE);
}

static void jw_user_add(JWMemUser *u, JWMemory *m)
{
    list_add_tail(&u->link, &m->users);
    if (m->sh != NULL) {
        js_mutex_lock(&m->sh->lock);
        list_add_tail(&u->threads, &m->sh->users);
        jw_user_size(u, m->sh->size);
        js_mutex_unlock(&m->sh->lock);
    } else {
        jw_user_size(u, m->size);
    }
}

static void jw_user_remove(JWMemUser *u)
{
    list_del(&u->link);
    if (u->m->sh != NULL) {
        js_mutex_lock(&u->m->sh->lock);
        list_del(&u->threads);
        js_mutex_unlock(&u->m->sh->lock);
    }
}

static void jw_memory_put(JSRuntime *rt, JWMemory *m)
{
    if (--m->refs != 0)
        return;
    rt->wasm->nmems--;
    rt->mem.wasm -= m->size;
    if (m->sh != NULL) {
        jw_shared_put(m->sh);
        js_free_rt(rt, m);
        return;
    }
#if QJS_EMBED
    JS_StoreUnref(m->view);
    if (m->map != NULL)
        JS_StoreUnref(m->map);
    else
#endif
    if (m->host)
        rt->wasm_memory.release(rt->wasm_memory.opaque, m->base, m->size);
    else
        munmap(m->base - JW_FRONT, m->reserved + JW_FRONT);
    js_free_rt(rt, m);
}

/* What manages the block of an ArrayBuffer over a memory: it only gives it back. */
static void *jw_buffer_release(JSRuntime *rt, void *opaque, void *ptr, size_t size)
{
    (void)ptr;
    if (size == 0)
        jw_memory_put(rt, opaque);
    return NULL;
}

/* The same for a SharedArrayBuffer over a shared memory; `opaque` is the JWShared. */
static void *jw_shared_release(JSRuntime *rt, void *opaque, void *ptr, size_t size)
{
    (void)rt;
    (void)ptr;
    if (size == 0)
        jw_shared_put(opaque);
    return NULL;
}

/* A runtime's own part of a shared memory, whose reference it takes. NULL with an exception. */
static JWMemory *jw_memory_over(JSContext *ctx, JWShared *s)
{
    JWMemory *m = js_mallocz(ctx, sizeof(*m));

    if (m == NULL) {
        jw_shared_put(s);
        return NULL;
    }
#if QJS_WASM_GUARD
    jw_guard();
#endif
    m->refs = 1;
    m->sh = s;
    m->base = s->base;
    m->reserved = s->reserved;
    m->max = s->max;
    m->has_max = 1;
    m->wide = s->wide;
    m->buffer = JS_UNDEFINED;
    init_list_head(&m->users);
    ctx->rt->wasm->nmems++;
    return m;
}

/* The addresses it can ever have are taken now, so that it never moves. NULL with an exception. */
static JWMemory *jw_memory_new(JSContext *ctx, uint32_t min, uint32_t max, int has_max)
{
    JSRuntime *rt = ctx->rt;
    JWStore *st = rt->wasm;
    size_t size = (size_t)min * JW_PAGE, want = (size_t)(has_max && max < JW_MAX_PAGES ? max : JW_MAX_PAGES) * JW_PAGE;
    int flags = MAP_PRIVATE | MAP_ANONYMOUS, again = 1;
    JWMemory *m;
    void *p;

    if (min > JW_MAX_PAGES) {
        JS_ThrowRangeError(ctx, "WebAssembly.Memory(): could not allocate memory");
        return NULL;
    }
#if defined(MAP_NORESERVE)
    flags |= MAP_NORESERVE;
#endif
    if (st->nmems >= st->gc_mems) {
        JS_RunGC(rt);
        st->gc_mems = st->nmems * 2 > 32 ? st->nmems * 2 : 32;
    }
    m = js_mallocz(ctx, sizeof(*m));
    if (m == NULL)
        return NULL;
    if (want == 0)
        want = JW_PAGE;
#if QJS_WASM_GUARD
    want = JW_GUARD_SIZE;
    jw_guard();
#endif
    if (rt->wasm_memory.reserve != NULL) {
        p = rt->wasm_memory.reserve(rt->wasm_memory.opaque, size, want);
        if (p == NULL) {
            JS_RunGC(rt);
            p = rt->wasm_memory.reserve(rt->wasm_memory.opaque, size, want);
        }
        if (p == NULL)
            goto fail;
        m->host = 1;
        goto got;
    }
    for (;;) {
        p = mmap(NULL, want + JW_FRONT, PROT_NONE, flags, -1, 0);
        if (p != MAP_FAILED)
            break;
        if (again) {
            again = 0;
            JS_RunGC(rt);
        } else if (!QJS_WASM_GUARD && want / 2 >= size && want / 2 >= JW_PAGE) {
            want = want / 2 & ~(size_t)(JW_PAGE - 1);
        } else if (!QJS_WASM_GUARD && want > size && size != 0) {
            want = size;
        } else {
            break;
        }
    }
    if (p == MAP_FAILED || (size != 0 && mprotect((char *)p + JW_FRONT, size, PROT_READ | PROT_WRITE) != 0)) {
        if (p != MAP_FAILED)
            munmap(p, want + JW_FRONT);
    fail:
        js_free(ctx, m);
        JS_ThrowRangeError(ctx, "WebAssembly.Memory(): could not allocate memory");
        return NULL;
    }
got:
    m->refs = 1;
    m->base = (uint8_t *)p + JW_FRONT;
    m->reserved = want;
    m->size = size;
    m->max = max;
    m->has_max = has_max != 0;
    m->buffer = JS_UNDEFINED;
    init_list_head(&m->users);
    st->nmems++;
    rt->mem.wasm += size;
    return m;
}

/* A new memory as `l` says. NULL with an exception. */
static JWMemory *jw_memory_make(JSContext *ctx, const JWLimits *l)
{
    JWMemory *m = jw_memory_new(ctx, l->min, l->max, l->has_max);
    JWShared *s;

    if (m == NULL)
        return NULL;
    m->wide = l->wide;
    if (!l->threads)
        return m;
    js_once(&jw_shared_once, jw_shared_init);
    s = calloc(1, sizeof(*s));
    if (s == NULL) {
        jw_memory_put(ctx->rt, m);
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    js_mutex_init(&s->lock);
    s->refs = 1;
    s->base = m->base;
    s->reserved = m->reserved;
    s->size = m->size;
    s->max = m->max;
    s->wide = m->wide;
    if (m->host)
        s->from = ctx->rt->wasm_memory;
    init_list_head(&s->users);
    js_mutex_lock(&jw_shared_lock);
    s->next = jw_shared_all;
    __atomic_store_n(&jw_shared_all, s, __ATOMIC_RELEASE);
    js_mutex_unlock(&jw_shared_lock);
    m->sh = s;
    ctx->rt->mem.wasm -= m->size;
    m->size = 0;                    /* that of `s` counts */
    return m;
}

/* The next `more` bytes can be used from now on. False: they can't. */
static int jw_more(const JSWasmMemoryFunctions *from, uint8_t *base, size_t size, size_t more)
{
    if (more == 0)
        return 1;
    return from != NULL ? from->grow(from->opaque, base, size, size + more) == 0 : mprotect(base + size, more, PROT_READ | PROT_WRITE) == 0;
}

static int64_t jw_shared_grow(JSContext *ctx, JWMemory *m, uint32_t pages)
{
    JWShared *s = m->sh;
    uint32_t old, most = s->max < JW_MAX_PAGES ? s->max : JW_MAX_PAGES;
    size_t more = (size_t)pages * JW_PAGE;
    struct list_head *el;

    (void)ctx;
    js_mutex_lock(&s->lock);
    old = (uint32_t)(s->size / JW_PAGE);
    if (pages > most - old || more > s->reserved - s->size || !jw_more(s->from.grow != NULL ? &s->from : NULL, s->base, s->size, more)) {
        js_mutex_unlock(&s->lock);
        return -1;
    }
    __atomic_store_n(&s->size, s->size + more, __ATOMIC_RELEASE);
    list_for_each(el, &s->users)
        jw_user_size(list_entry(el, JWMemUser, threads), s->size);
    js_mutex_unlock(&s->lock);
    return old;                     /* the buffer keeps its length, and the next who asks for it gets another one */
}

/* The ArrayBuffer over the memory's old size has no memory from now on. */
static void jw_memory_detach(JSContext *ctx, JWMemory *m)
{
    JSValue b = m->buffer;

    m->buffer = JS_UNDEFINED;
#if QJS_EMBED
    JS_StoreUnref(m->view);         /* it has the old length */
    m->view = NULL;
#endif
    if (!JS_IsUndefined(b)) {
        JS_DetachArrayBuffer(ctx, b);
        JS_FreeValue(ctx, b);
    }
}

/* The size it had, in pages, or -1. */
static int64_t jw_memory_grow(JSContext *ctx, JWMemory *m, uint32_t pages)
{
    uint32_t old = (uint32_t)(m->size / JW_PAGE), most = m->has_max && m->max < JW_MAX_PAGES ? m->max : JW_MAX_PAGES;
    size_t more = (size_t)pages * JW_PAGE;
    struct list_head *el;

    if (m->sh != NULL)
        return jw_shared_grow(ctx, m, pages);
    if (pages > most - old || more > m->reserved - m->size)
        return -1;
    if (!jw_more(m->host ? &ctx->rt->wasm_memory : NULL, m->base, m->size, more))
        return -1;
    jw_memory_detach(ctx, m);
    m->size += more;
    ctx->rt->mem.wasm += more;
    if (unlikely(ctx->rt->mem.target != 0))
        js_memory_marks(ctx->rt);
    list_for_each(el, &m->users)
        jw_user_size(list_entry(el, JWMemUser, link), m->size);
    return old;
}

/* The same where garbage can be collected: when the host refuses, that makes room. */
static int64_t jw_memory_grow_or_collect(JSContext *ctx, JWMemory *m, uint32_t pages)
{
    const uint32_t most = m->has_max && m->max < JW_MAX_PAGES ? m->max : JW_MAX_PAGES;
    int64_t old = jw_memory_grow(ctx, m, pages);

    if (old >= 0 || !m->host || m->sh != NULL || pages > most - (uint32_t)(m->size / JW_PAGE) || (size_t)pages * JW_PAGE > m->reserved - m->size)
        return old;
    JS_RunGC(ctx->rt);
    return jw_memory_grow(ctx, m, pages);
}

/* ---- tables ---- */

static void jw_table_put(JSRuntime *rt, JWTable *t)
{
    if (--t->refs != 0)
        return;
    js_free_rt(rt, t->v);
    js_free_rt(rt, t->hold);
    js_free_rt(rt, t->where);
    js_free_rt(rt, t);
}

/* A table that only the code of its instance sees, right after it was made: with pairs. 0: no memory. */
static int jw_table_pairs(JSContext *ctx, JWTable *t, uint32_t nfuncs)
{
    uint32_t n = t->n, i;
    uint64_t *v;

    if (n == 0 || n > JW_MAX_PAIRS)
        return 1;
    v = js_realloc(ctx, t->v, jw_off_pairs(n) + n * sizeof(JWPair));
    if (v == NULL)
        return 0;
    t->v = v;
    t->where = js_mallocz(ctx, (nfuncs + 1) * sizeof(*t->where));
    if (t->where == NULL)
        return 0;
    t->cap = t->pairs = n;
    for (i = 0; i < n; i++)
        jw_set_pair(t, i, NULL);
    return 1;
}

static void jw_table_set(JSRuntime *rt, JWTable *t, uint32_t i, uint64_t v)
{
    JSValue h = jw_hold(t->type, v), old;

    if (jw_top(t->type) == JWT_EXTERNREF) {
        old = (JSValue)t->v[i];
    } else {
        old = t->hold[i];
        t->hold[i] = h;
    }
    t->v[i] = v;
    if (i < t->pairs) {
        JWFunc *f = (JWFunc *)(uintptr_t)v;

        jw_set_pair(t, i, f);
        if (f != NULL && !(f->idx & (JWF_HOST | JWF_COPY)))
            t->where[f->idx] = t->where[f->idx] == 0 ? i + 1 : ~0u;
    }
    jw_drop(rt, old);
}

/* The size it had, or -1. */
static int64_t jw_table_grow(JSRuntime *rt, JWTable *t, uint32_t n, uint64_t v)
{
    uint32_t old = t->n, most = t->has_max && t->max < JW_MAX_TABLE ? t->max : JW_MAX_TABLE, i;
    struct list_head *el;

    if (n > most - old)
        return -1;
    if (n != 0)
        t->pairs = 0;               /* no code looks at them: it changes the table */
    if (n > t->cap - old) {
        uint32_t cap = old + n + old / 2;
        void *p;

        if (cap > most)
            cap = most;
        /* the values last: their address is in the instances, which are told of it below */
        if (jw_top(t->type) != JWT_EXTERNREF) {
            p = js_realloc_rt(rt, t->hold, cap * sizeof(*t->hold));
            if (p == NULL)
                return -1;
            t->hold = p;
        }
        p = js_realloc_rt(rt, t->v, cap * sizeof(*t->v));
        if (p == NULL)
            return -1;
        t->v = p;
        t->cap = cap;
    }
    for (i = old; i < old + n; i++) {
        JSValue h = jw_hold(t->type, v);

        t->v[i] = v;
        if (jw_top(t->type) != JWT_EXTERNREF)
            t->hold[i] = h;
    }
    t->n = old + n;
    list_for_each(el, &t->users) {
        JWTabUser *u = list_entry(el, JWTabUser, link);

        u->ref->v = t->v;
        u->ref->n = t->n;
    }
    return old;
}

static JWTable *jw_table_new(JSContext *ctx, JWVal type, uint32_t min, uint32_t max, int has_max, uint64_t fill)
{
    JWTable *t = js_mallocz(ctx, sizeof(*t));

    if (t == NULL)
        return NULL;
    t->refs = 1;
    t->type = type;
    t->max = max;
    t->has_max = has_max != 0;
    init_list_head(&t->users);
    if (jw_table_grow(ctx->rt, t, min, fill) < 0) {
        jw_table_put(ctx->rt, t);
        if (min < JS_LARGE_REQUEST / sizeof(*t->v))
            JS_ThrowOutOfMemory(ctx);
        else
            JS_ThrowRangeError(ctx, "WebAssembly.Table(): could not allocate table");
        return NULL;
    }
    return t;
}

/* ---- what compiled code calls; what fails goes back to the call from C ---- */

static uint32_t JJ_CC jwh_MEM_GROW(JWInstance *in, uint32_t pages, uint32_t mem) { return (uint32_t)jw_memory_grow_or_collect(in->own->ctx, in->own->memu[mem].m, pages); }

static void JJ_CC jwh_MEM_FILL(JWInstance *in, uint32_t d, uint32_t v, uint32_t n, uint32_t mem)
{
    const JWMemRef *to = jw_memref(in, mem);

    if ((uint64_t)d + n > JW_SIZE(to->size))
        jw_trap(in, JWTR_MEMORY);
    memset(to->base + d, (int)(v & 0xff), n);
}

/* `mems`: the memory it goes to, << 16, and the one it comes from */
static void JJ_CC jwh_MEM_COPY(JWInstance *in, uint32_t d, uint32_t s, uint32_t n, uint32_t mems)
{
    const JWMemRef *to = jw_memref(in, mems >> 16), *from = jw_memref(in, mems & 0xffff);

    if ((uint64_t)d + n > JW_SIZE(to->size) || (uint64_t)s + n > JW_SIZE(from->size))
        jw_trap(in, JWTR_MEMORY);
    memmove(to->base + d, from->base + s, n);
}

/* `what`: the memory, << 32, and the segment */
static void JJ_CC jwh_MEM_INIT(JWInstance *in, uint64_t what, uint32_t d, uint32_t s, uint32_t n)
{
    const JWModule *m = in->own->m;
    const JWMemRef *to = jw_memref(in, (uint32_t)(what >> 32));
    uint32_t seg = (uint32_t)what;
    uint32_t len = in->own->dropped[m->nelems + seg] ? 0 : m->datas[seg].len;

    if ((uint64_t)d + n > JW_SIZE(to->size) || (uint64_t)s + n > len)
        jw_trap(in, JWTR_MEMORY);
    memcpy(to->base + d, m->bytes + m->datas[seg].off + s, n);
}

/* The `size` bytes at `ea` of memory `mem`, for an atomic operation. */
/* A part of its callers, whose way back a trap needs. */
static inline __attribute__((always_inline)) void *jw_atomic_at(JWInstance *in, uint32_t mem, uint64_t ea, uint32_t size)
{
    const JWMemRef *to = jw_memref(in, mem);
    uint64_t have = __atomic_load_n(&to->size, __ATOMIC_ACQUIRE);

    if (ea > have || size > have - ea)
        jw_trap(in, JWTR_MEMORY);
    if ((ea & (size - 1)) != 0)
        jw_trap(in, JWTR_UNALIGNED);
    return to->base + ea;
}

/* An atomic operation that does not wait. `what`: its number behind the prefix 0xfe, and the memory << 8. */
static uint64_t JJ_CC jwh_ATOMIC(JWInstance *in, uint32_t what, uint64_t ea, uint64_t a, uint64_t b)
{
    uint32_t op = what & 0xff, mem = what >> 8, group;
    int log;
    void *p;

    if (op == JWA_FENCE) {
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return 0;
    }
    log = jw_atomic_log(op);
    p = jw_atomic_at(in, mem, ea, 1u << log);
    if (op == JWA_NOTIFY)
        return in->own->memu[mem].m->sh != NULL ? js_atomics_notify_at(p, (uint32_t)a) : 0;
    group = (op - JWA_LOAD) / 7;
#define JW_ATOMIC(T) \
    do { \
        T *q = p, x = (T)a; \
        switch (group) { \
        case 0: return __atomic_load_n(q, __ATOMIC_SEQ_CST); \
        case 1: __atomic_store_n(q, x, __ATOMIC_SEQ_CST); return 0; \
        case 2: return __atomic_fetch_add(q, x, __ATOMIC_SEQ_CST); \
        case 3: return __atomic_fetch_sub(q, x, __ATOMIC_SEQ_CST); \
        case 4: return __atomic_fetch_and(q, x, __ATOMIC_SEQ_CST); \
        case 5: return __atomic_fetch_or(q, x, __ATOMIC_SEQ_CST); \
        case 6: return __atomic_fetch_xor(q, x, __ATOMIC_SEQ_CST); \
        case 7: return __atomic_exchange_n(q, x, __ATOMIC_SEQ_CST); \
        default: \
            __atomic_compare_exchange_n(q, &x, (T)b, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); \
            return x; \
        } \
    } while (0)
    switch (log) {
    case 0: JW_ATOMIC(uint8_t);
    case 1: JW_ATOMIC(uint16_t);
    case 2: JW_ATOMIC(uint32_t);
    default: JW_ATOMIC(uint64_t);
    }
#undef JW_ATOMIC
}

/* memory.atomic.wait32 and wait64: 0 woken, 1 another value is there, 2 the time is over. The memory stays: the instance that runs has it. */
static uint32_t JJ_CC jwh_WAIT(JWInstance *in, uint32_t what, uint64_t ea, uint64_t value, uint64_t timeout)
{
    JSContext *ctx = in->own->ctx;
    uint32_t mem = what >> 8;
    int log = jw_atomic_log(what & 0xff), r;
    void *p = jw_atomic_at(in, mem, ea, 1u << log);

    if (in->own->memu[mem].m->sh == NULL)
        jw_trap(in, JWTR_UNSHARED);
    if (!ctx->rt->can_block)
        jw_trap(in, JWTR_WAIT);
    r = js_atomics_wait_at(ctx, p, log, (int64_t)value, (int64_t)timeout < 0 ? -1 : (int64_t)timeout);
    if (r < 0)
        jw_unwind(ctx->rt);
    return (uint32_t)r;
}

static void JJ_CC jwh_DATA_DROP(JWInstance *in, uint32_t seg) { in->own->dropped[in->own->m->nelems + seg] = 1; }

static void JJ_CC jwh_TAB_SET(JWInstance *in, uint32_t tab, uint32_t i, uint64_t v)
{
    JWTable *t = in->own->tabu[tab].t;

    if (i >= t->n)
        jw_trap(in, JWTR_TABLE);
    jw_table_set(in->own->ctx->rt, t, i, v);
}

static uint32_t JJ_CC jwh_TAB_GROW(JWInstance *in, uint32_t tab, uint64_t v, uint32_t n)
{
    return (uint32_t)jw_table_grow(in->own->ctx->rt, in->own->tabu[tab].t, n, v);
}

static void JJ_CC jwh_TAB_FILL(JWInstance *in, uint32_t tab, uint32_t i, uint64_t v, uint32_t n)
{
    JWTable *t = in->own->tabu[tab].t;
    uint32_t k;

    if ((uint64_t)i + n > t->n)
        jw_trap(in, JWTR_TABLE_ACCESS);
    for (k = 0; k < n; k++)
        jw_table_set(in->own->ctx->rt, t, i + k, v);
}

/* `tabs`: the source in the upper half, the destination in the lower one. */
static void JJ_CC jwh_TAB_COPY(JWInstance *in, uint64_t tabs, uint32_t d, uint32_t s, uint32_t n)
{
    JWTable *a = in->own->tabu[(uint32_t)tabs].t, *b = in->own->tabu[tabs >> 32].t;
    JSRuntime *rt = in->own->ctx->rt;
    uint32_t k;

    if ((uint64_t)d + n > a->n || (uint64_t)s + n > b->n)
        jw_trap(in, JWTR_TABLE_ACCESS);
    if (d <= s)
        for (k = 0; k < n; k++)
            jw_table_set(rt, a, d + k, b->v[s + k]);
    else
        for (k = n; k-- != 0;)
            jw_table_set(rt, a, d + k, b->v[s + k]);
}

/* Where the value of a global is. */
static uint64_t *jw_global_at(JWInstance *in, uint32_t i)
{
    uint64_t *p = jw_slot(in, i);

    return in->own->m->globals[i].shared ? (uint64_t *)(uintptr_t)*p : p;
}
static uint64_t jw_global_read(JWInstance *in, uint32_t i) { return jw_read(jw_global_at(in, i), in->own->m->globals[i].type); }

static uint64_t jw_item(JWInstance *in, const JWElem *e, uint32_t i)
{
    const JWItem *it = &e->v[i];

    switch (it->kind) {
    case JWI_FUNC: return (uintptr_t)jw_origin(jw_func(in, it->idx));
    case JWI_GLOBAL: return jw_global_read(in, it->idx);
    case JWI_MADE: return in->own->made[it->idx];
    default: return jw_top(e->type) == JWT_EXTERNREF ? (uint64_t)JS_NULL : 0;
    }
}

/* 0: out of bounds */
static int jw_table_init(JWInstance *in, uint32_t seg, uint32_t tab, uint32_t d, uint32_t s, uint32_t n)
{
    const JWElem *e = &in->own->m->elems[seg];
    JWTable *t = in->own->tabu[tab].t;
    uint32_t len = in->own->dropped[seg] ? 0 : e->n, k;

    if ((uint64_t)d + n > t->n || (uint64_t)s + n > len)
        return 0;
    for (k = 0; k < n; k++)
        jw_table_set(in->own->ctx->rt, t, d + k, jw_item(in, e, s + k));
    return 1;
}

/* `what`: the segment in the upper half, the table in the lower one. */
static void JJ_CC jwh_TAB_INIT(JWInstance *in, uint64_t what, uint32_t d, uint32_t s, uint32_t n)
{
    if (!jw_table_init(in, (uint32_t)(what >> 32), (uint32_t)what, d, s, n))
        jw_trap(in, JWTR_TABLE_ACCESS);
}

static void JJ_CC jwh_ELEM_DROP(JWInstance *in, uint32_t seg) { in->own->dropped[seg] = 1; }

static uint64_t JJ_CC jwh_REF_FUNC(JWInstance *in, uint32_t i) { return (uintptr_t)jw_origin(jw_func(in, i)); }

/* Of a global that has a reference. */
static void JJ_CC jwh_GLOBAL_SET(JWInstance *in, uint32_t i, uint64_t v)
{
    JWOwner *own = in->own;
    const JWGlobalT *g = &own->m->globals[i];
    JSRuntime *rt = own->ctx->rt;
    uint64_t *p = jw_slot(in, i);
    JSValue *hold = &own->hold[i], old;

    if (g->shared) {
        JWGlobal *c = JS_GetOpaque(own->globs[i], rt->wasm->cls[JO_GLOBAL]);

        p = &c->v;
        hold = &c->hold;
    }
    old = *hold;
    *hold = jw_hold(g->type, v);
    *p = v;
    jw_drop(rt, old);
}

/* ---- exceptions ---- */

static JWTag *jw_tag_new(JSContext *ctx, const JWVal *v, uint32_t n, uint32_t sig)
{
    JWTag *t = js_malloc(ctx, sizeof(*t) + n * sizeof(*v));
    uint32_t i;

    if (t == NULL)
        return NULL;
    t->refs = 1;
    t->np = t->words = n;
    t->sig = sig;
    t->link = NULL;
    for (i = 0; i < n; i++) {
        t->v[i] = v[i];
        t->words += v[i] == JWT_V128;
    }
    return t;
}
static void jw_tag_put(JSRuntime *rt, JWTag *t)
{
    if (t != NULL && --t->refs == 0)
        js_free_rt(rt, t);
}

static JSValue jw_object(JSContext *ctx, JSValueConst new_target, int cls, void *opaque);

/* An exception with the values at `v`: each takes `step` words there, but a vector two. */
static JSValue jw_exn_new(JSContext *ctx, JWTag *tag, const uint64_t *v, uint32_t step, JSValueConst new_target)
{
    JWExn *x = js_malloc(ctx, sizeof(*x) + tag->words * sizeof(*x->v) + tag->np * sizeof(JSValue));
    uint64_t *to;
    uint32_t i;
    JSValue o;

    if (x == NULL)
        return JS_EXCEPTION;
    o = jw_object(ctx, new_target, JO_EXCEPTION, NULL);
    if (JS_IsException(o)) {
        js_free(ctx, x);
        return o;
    }
    x->tag = tag;
    tag->refs++;
    for (i = 0, to = x->v; i < tag->np; i++) {
        int two = tag->v[i] == JWT_V128;

        if (two)
            memcpy(to, v, 16);
        else
            *to = jw_read(v, tag->v[i]);
        jw_exn_holds(x)[i] = jw_hold(tag->v[i], *to);
        to += 1 + two;
        v += two ? 2 : step;
    }
    JS_SetOpaque(o, x);
    return o;
}

/* The values go where jw_exn_new has them from, and stay good while compiled code runs. -1: there is no memory. */
static int jw_exn_read(JSRuntime *rt, const JWExn *x, uint64_t *to, uint32_t step)
{
    const uint64_t *v = x->v;
    uint32_t i;

    for (i = 0; i < x->tag->np; i++) {
        JWVal type = x->tag->v[i];
        int two = type == JWT_V128;

        memcpy(to, v, two ? 16 : 8);
        if (jw_is_ref(type)) {
            JSValue h = jw_hold(type, *v);

            if (jw_keep(rt, h)) {
                JS_FreeValueRT(rt, h);
                return -1;
            }
        }
        v += 1 + two;
        to += two ? 2 : step;
    }
    return 0;
}

/* The exception that is set is caught. Its values go to `to`, as for jw_exn_read, unless that is NULL; returns the reference to it if it is
   wanted, else some number that is not 0. Without memory it does not come back. */
static uint64_t jw_take_exn(JWInstance *in, int want, uint64_t *to, uint32_t step)
{
    JSRuntime *rt = in->own->ctx->rt;
    JSValue v = rt->current_exception, e = v;
    JWExn *x = JS_GetOpaque(v, rt->wasm->cls[JO_EXCEPTION]);

    if (want && x == NULL) {
        e = jw_exn_new(in->own->ctx, rt->wasm->jstag, &(uint64_t){ (uint64_t)v }, 1, JS_UNDEFINED);
        if (JS_IsException(e))
            jw_unwind(rt);
        if (jw_keep(rt, e)) {
            JS_FreeValueRT(rt, e);
            goto oom;
        }
    }
    rt->current_exception = JS_UNINITIALIZED;
    if (jw_keep(rt, v)) {
        JS_FreeValueRT(rt, v);
        goto oom;
    }
    if (to != NULL && x == NULL)
        *to = (uint64_t)v;
    else if (to != NULL && jw_exn_read(rt, x, to, step))
        goto oom;
    return want ? (uint64_t)e : 1;
oom:
    JS_ThrowOutOfMemory(in->own->ctx);
    jw_unwind(rt);
}

/* Compiled code got an exception: 0 if it does not have tag `tag` - 1, else jw_take_exn for it. */
static uint64_t JJ_CC jwh_CAUGHT(JWInstance *in, uint32_t tag, uint32_t want)
{
    JWStore *st = in->own->ctx->rt->wasm;

    if (tag != 0) {
        const JWExn *x = JS_GetOpaque(in->own->ctx->rt->current_exception, st->cls[JO_EXCEPTION]);

        if (in->own->tags[tag - 1] != (x != NULL ? x->tag : st->jstag))
            return 0;
    }
    return jw_take_exn(in, (int)want, tag != 0 ? in->results : NULL, 2);
}

/* A helper that throws: `jwh_NAME` does what `at_NAME` does with `f`, the frame that is linked to the one of compiled code. That is the helper's own
   frame. On Windows the frames of C functions are not linked, so one is made in front of it. */
#if JJ_HOST_STUB
#define JW_THROWS(name) \
static __attribute__((naked, noinline)) void JJ_CC jwh_##name(JWInstance *in, uint64_t v) \
{ \
    __asm__ volatile("pushq %%rbp\n\tmovq %%rsp, %%rbp\n\tmovq %%rsp, %%rdx\n\tcallq %P0\n\tud2" :: "i"(at_##name)); \
}
#else
#define JW_THROWS(name) static void JJ_CC jwh_##name(JWInstance *in, uint64_t v) { at_##name(in, v, __builtin_frame_address(0)); }
#endif

static void JJ_CC at_RAISE(JWInstance *in, uint64_t v, void **f) { jw_raise(in->own->ctx->rt, f); }
JW_THROWS(RAISE)

/* Set the exception of an exnref that is not null. */
static void jw_throw_exn(JSContext *ctx, uint64_t v)
{
    const JWExn *x = JS_GetOpaque((JSValue)v, ctx->rt->wasm->cls[JO_EXCEPTION]);

    JS_Throw(ctx, js_dup(x->tag == ctx->rt->wasm->jstag ? (JSValue)x->v[0] : (JSValue)v));
}
/* Set a new exception with the instance's tag `i`, or the one of having no memory for it. */
static void jw_throw_new(JWInstance *in, uint32_t i, const uint64_t *v, uint32_t step)
{
    JSContext *ctx = in->own->ctx;
    JWTag *tag = in->own->tags[i];

    if (tag == ctx->rt->wasm->jstag) {
        JS_Throw(ctx, js_dup((JSValue)v[0]));
    } else {
        JSValue o = jw_exn_new(ctx, tag, v, step, JS_UNDEFINED);

        if (!JS_IsException(o))
            JS_Throw(ctx, o);
    }
}

/* The values are where results are. */
static void JJ_CC at_THROW(JWInstance *in, uint64_t tag, void **f)
{
    jw_throw_new(in, (uint32_t)tag, in->results, 2);
    jw_raise(in->own->ctx->rt, f);
}
JW_THROWS(THROW)
static void JJ_CC at_THROW_REF(JWInstance *in, uint64_t v, void **f)
{
    if (v == 0)
        jw_trap_at(in, JWTR_RETHROW, f[1], f[0], NULL);     /* what returns to compiled code is jwh_THROW_REF, not this function */
    jw_throw_exn(in->own->ctx, v);
    jw_raise(in->own->ctx->rt, f);
}
JW_THROWS(THROW_REF)

/* A call through a table finds a function with another type than `type` of the module, which may have subtypes. */
static void JJ_CC jwh_CHECK_SIG(JWInstance *in, JWFunc *f, uint32_t type)
{
    if (!jw_rsub(in->own->ctx->rt->wasm, jw_sig_ref(f->sig), jw_sig_ref(in->own->m->sigs[type])))
        jw_trap(in, JWTR_CALL);
}

static const void *const jw_helpers[JWH_COUNT] = {
#define X(n) [JWH_##n] = JJ_CALLED(jwh_##n),
    JW_HELPERS(X)
#undef X
};

#include "quickjs-wasm-interp.inc"
#include "quickjs-wasm-stack.inc"
#if JS_ENABLE_DEBUGGER
static void js_wasm_debug_names_free(JSRuntime *rt, JWOwner *own);
#include "quickjs-wasm-prof.inc"
#endif

/* ---- instances ---- */

/* The type as the whole runtime knows it. */
static JWVal jw_rtype(const JWModule *m, JWVal t)
{
    uint32_t i = t >> JWR_SHIFT;

    return i == 0 ? t : (t & ((1u << JWR_SHIFT) - 1)) | (m->sigs[i - 1] + 1) << JWR_SHIFT;
}

/* Give the types of a module their numbers in this runtime; equal types of all modules have the same. -1 without memory. */
static int jw_sigs(JSRuntime *rt, JWModule *m)
{
    JWStore *st = rt->wasm;
    uint32_t g, i, k, n;

    if (m->sigs != NULL)
        return 0;
    jw_memory_of(rt);
    m->sigs = jw_malloc((m->ntypes + 1) * sizeof(*m->sigs));
    if (m->sigs == NULL)
        return -1;
    for (g = 0; g < m->ntypes; g += n) {
        int64_t first = m->types[g].canon;

        n = m->types[g].ngroup;
        if (first != g) {
            memcpy(&m->sigs[g], &m->sigs[first], n * sizeof(*m->sigs));
            continue;
        }
        if (st->nsigs + n > st->capsigs) {
            uint32_t cap = st->capsigs * 2 + n + 32;
            void *p = jw_realloc(st->sigs, cap * sizeof(*st->sigs));

            if (p == NULL)
                goto fail;
            st->sigs = p;
            st->capsigs = cap;
        }
        /* as if they were new */
        for (i = 0; i < n; i++)
            m->sigs[g + i] = st->nsigs + i;
        for (i = 0; i < n; i++) {
            const JWType *t = &m->types[g + i];
            uint32_t up = t->depth < JW_SUPERS ? JW_SUPERS : t->depth + 1;
            JWType *u = jw_malloc(sizeof(*u) + (up + 3 * (t->np + t->nr) + 1) * sizeof(*u->v));

            if (u == NULL)
                break;
            *u = *t;
            u->v = (JWVal *)(void *)(u + 1) + up;
            u->off = u->v + t->np + t->nr;
            if (t->off != NULL)
                memcpy(u->off, t->off, (t->np + 1) * sizeof(*u->off));
            u->super = t->super != 0 ? m->sigs[t->super - 1] + 1 : 0;
            {
                uint32_t *sup = (uint32_t *)(void *)(u + 1), s = t->super;

                memset(sup, 0xff, up * sizeof(*sup));
                sup[t->depth] = m->sigs[g + i];
                for (k = t->depth; k-- > 0; s = m->types[s - 1].super)
                    sup[k] = m->sigs[s - 1];
            }
            u->at = u->off + t->np + 1;
            u->nat = 0;
            u->simple = 1;
            for (k = 0; k < t->np + t->nr; k++) {
                u->v[k] = jw_rtype(m, t->v[k]);
                if (jw_is_ref(u->v[k])) {
                    u->simple &= jw_top(u->v[k]) == JWT_ANYREF;
                    if (t->kind == JWT_STRUCT)
                        u->at[u->nat++] = t->off[k];
                }
            }
            st->sigs[st->nsigs + i] = u;
        }
        first = i < n || st->nsigs + n > JW_MAX_SIGS ? -1 : jw_group(&st->groups, m, g, m->sigs, st->nsigs);
        if (first == st->nsigs) {
            st->nsigs += n;
            continue;
        }
        while (i-- > 0)
            jw_free(st->sigs[st->nsigs + i]);
        if (first < 0)
            goto fail;
        for (i = 0; i < n; i++)
            m->sigs[g + i] = (uint32_t)first + i;
    }
    return 0;
fail:
    jw_free(m->sigs);
    m->sigs = NULL;
    return -1;
}

/* The tag that JavaScript makes: its type is a function type that was defined on its own. */
static JWTag *jw_tag_of(JSContext *ctx, JWVal *v, uint32_t n)
{
    JWType type = { .np = n, .v = v, .ngroup = 1, .kind = JWT_FUNCREF };
    JWModule m;
    JWTag *t;

    memset(&m, 0, sizeof(m));
    m.types = &type;
    m.ntypes = 1;
    if (jw_sigs(ctx->rt, &m)) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    t = jw_tag_new(ctx, v, n, m.sigs[0]);
    jw_free(m.sigs);
    return t;
}

static void jw_owner_put(JSRuntime *rt, JWOwner *own)
{
    if (--own->refs != 0)
        return;
    js_free_rt(rt, own->in);
    js_free_rt(rt, own);
}

static void js_wasm_instance_finalizer(JSRuntime *rt, JSValueConst val)
{
    JWOwner *own = JS_GetOpaque(val, rt->wasm->cls[JO_INSTANCE]);
    JWModule *m;
    uint32_t i;

    if (own == NULL)
        return;
    m = own->m;
    list_del(&own->link);
    for (i = 0; own->memu != NULL && i < m->nmems; i++)
        if (own->memu[i].m != NULL) {
            jw_user_remove(&own->memu[i]);
            jw_memory_put(rt, own->memu[i].m);
        }
    for (i = 0; own->tabu != NULL && i < m->ntables; i++)
        if (own->tabu[i].t != NULL) {
            list_del(&own->tabu[i].link);
            jw_table_put(rt, own->tabu[i].t);
        }
    JS_FreeValueRT(rt, own->exports);
    for (i = 0; own->mems != NULL && i < m->nmems; i++)
        JS_FreeValueRT(rt, own->mems[i]);
    for (i = 0; own->tabs != NULL && i < m->ntables; i++)
        JS_FreeValueRT(rt, own->tabs[i]);
    for (i = 0; own->globs != NULL && i < m->nglobals; i++)
        JS_FreeValueRT(rt, own->globs[i]);
    for (i = 0; own->hold != NULL && i < m->nglobals; i++)
        jw_drop(rt, own->hold[i]);
    for (i = 0; own->madeh != NULL && i < m->nmade; i++)
        jw_drop(rt, own->madeh[i]);
    js_free_rt(rt, own->made);
    js_free_rt(rt, own->madeh);
    for (i = 0; own->imps != NULL && i < m->nimpf; i++)
        JS_FreeValueRT(rt, own->imps[i]);
    js_free_rt(rt, own->tabs);
    js_free_rt(rt, own->globs);
    js_free_rt(rt, own->hold);
    js_free_rt(rt, own->imps);
    js_free_rt(rt, own->tabu);
    js_free_rt(rt, own->mems);
    js_free_rt(rt, own->memu);
    for (i = 0; own->tags != NULL && i < m->ntags; i++)
        jw_tag_put(rt, own->tags[i]);
    js_free_rt(rt, own->tags);
    js_free_rt(rt, own->dropped);
#if JS_ENABLE_DEBUGGER
    js_wasm_debug_names_free(rt, own);
#endif
    jw_module_put(rt, m);
    js_release_context(own->ctx);
    own->obj = NULL;
    jw_owner_put(rt, own);
}

static void js_wasm_instance_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JWOwner *own = JS_GetOpaque(val, rt->wasm->cls[JO_INSTANCE]);
    uint32_t i;

    if (own == NULL)
        return;
    mark_func(rt, GC_HDR(own->ctx));
    JS_MarkValue(rt, own->exports, mark_func);
    for (i = 0; own->mems != NULL && i < own->m->nmems; i++)
        JS_MarkValue(rt, own->mems[i], mark_func);
    for (i = 0; own->tabs != NULL && i < own->m->ntables; i++)
        JS_MarkValue(rt, own->tabs[i], mark_func);
    for (i = 0; own->globs != NULL && i < own->m->nglobals; i++)
        JS_MarkValue(rt, own->globs[i], mark_func);
    for (i = 0; own->hold != NULL && i < own->m->nglobals; i++)
        JS_MarkValue(rt, own->hold[i], mark_func);
    for (i = 0; own->madeh != NULL && i < own->m->nmade; i++)
        JS_MarkValue(rt, own->madeh[i], mark_func);
    for (i = 0; own->imps != NULL && i < own->m->nimpf; i++)
        JS_MarkValue(rt, own->imps[i], mark_func);
}

static void js_wasm_func_finalizer(JSRuntime *rt, JSValueConst val)
{
    JWFuncObj *o = JS_GetOpaque(val, rt->wasm->cls[JO_FUNC]);

    if (o == NULL)
        return;
    if (o->f->link == JS_VALUE_GET_PTR(val))
        o->f->link = NULL;
    JS_FreeValueRT(rt, o->inst);
    jw_owner_put(rt, o->own);
    js_free_rt(rt, o);
}

static void js_wasm_func_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JWFuncObj *o = JS_GetOpaque(val, rt->wasm->cls[JO_FUNC]);

    if (o != NULL)
        JS_MarkValue(rt, o->inst, mark_func);
}

static void js_wasm_memory_finalizer(JSRuntime *rt, JSValueConst val)
{
    JWMemory *m = JS_GetOpaque(val, rt->wasm->cls[JO_MEMORY]);
    JSValue b;

    if (m == NULL)
        return;
    b = m->buffer;
    m->buffer = JS_UNDEFINED;
#if JS_ENABLE_DEBUGGER
    m->object = NULL;
#endif
    JS_FreeValueRT(rt, b);
    jw_memory_put(rt, m);
}

static void js_wasm_memory_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JWMemory *m = JS_GetOpaque(val, rt->wasm->cls[JO_MEMORY]);

    if (m != NULL)
        JS_MarkValue(rt, m->buffer, mark_func);
}

static void js_wasm_table_finalizer(JSRuntime *rt, JSValueConst val)
{
    JWTable *t = JS_GetOpaque(val, rt->wasm->cls[JO_TABLE]);
    uint32_t i;

    if (t == NULL)
        return;
    for (i = 0; i < t->n; i++)
        jw_drop(rt, jw_top(t->type) == JWT_EXTERNREF ? (JSValue)t->v[i] : t->hold[i]);
    t->n = 0;
    jw_table_put(rt, t);
}

static void js_wasm_table_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JWTable *t = JS_GetOpaque(val, rt->wasm->cls[JO_TABLE]);
    uint32_t i;

    if (t != NULL)
        for (i = 0; i < t->n; i++)
            JS_MarkValue(rt, jw_top(t->type) == JWT_EXTERNREF ? (JSValue)t->v[i] : t->hold[i], mark_func);
}

static void js_wasm_global_finalizer(JSRuntime *rt, JSValueConst val)
{
    JWGlobal *g = JS_GetOpaque(val, rt->wasm->cls[JO_GLOBAL]);

    if (g != NULL) {
        jw_drop(rt, g->hold);
        js_free_rt(rt, g);
    }
}

static void js_wasm_global_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JWGlobal *g = JS_GetOpaque(val, rt->wasm->cls[JO_GLOBAL]);

    if (g != NULL)
        JS_MarkValue(rt, g->hold, mark_func);
}

static void js_wasm_tag_finalizer(JSRuntime *rt, JSValueConst val)
{
    JWTag *t = JS_GetOpaque(val, rt->wasm->cls[JO_TAG]);

    if (t != NULL)
        t->link = NULL;
    jw_tag_put(rt, t);
}

static void js_wasm_exception_finalizer(JSRuntime *rt, JSValueConst val)
{
    JWExn *x = JS_GetOpaque(val, rt->wasm->cls[JO_EXCEPTION]);
    uint32_t i;

    if (x == NULL)
        return;
    for (i = 0; i < x->tag->np; i++)
        jw_drop(rt, jw_exn_holds(x)[i]);
    jw_tag_put(rt, x->tag);
    js_free_rt(rt, x);
}

static void js_wasm_exception_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func)
{
    JWExn *x = JS_GetOpaque(val, rt->wasm->cls[JO_EXCEPTION]);
    uint32_t i;

    for (i = 0; x != NULL && i < x->tag->np; i++)
        JS_MarkValue(rt, jw_exn_holds(x)[i], mark_func);
}

static void js_wasm_module_finalizer(JSRuntime *rt, JSValueConst val)
{
    JWModule *m = JS_GetOpaque(val, rt->wasm->cls[JO_MODULE]);

    if (m != NULL)
        jw_module_put(rt, m);
}

/* The object of a function: there is one, as long as somebody has it. */
static JSValue jw_func_object(JSContext *ctx, JWFunc *f)
{
    JSRuntime *rt = ctx->rt;
    JWFuncObj *o;
    JSValue v;
    JSAtom name;
    char buf[16];

    f = jw_origin(f);
    if (f->link != NULL)
        return js_dup(JS_MKPTR(JS_TAG_OBJECT, (JSObject *)f->link));
    ctx = jw_home(f)->own->ctx;
    o = js_malloc(ctx, sizeof(*o));
    if (o == NULL)
        return JS_EXCEPTION;
    v = JS_NewObjectProtoClass(ctx, ctx->function_proto, rt->wasm->cls[JO_FUNC]);
    if (JS_IsException(v)) {
        js_free(ctx, o);
        return v;
    }
    o->f = f;
    o->own = jw_home(f)->own;
    o->own->refs++;
    o->inst = js_dup(JS_MKPTR(JS_TAG_OBJECT, o->own->obj));
    JS_SetOpaque(v, o);
    f->link = JS_VALUE_GET_PTR(v);
#if JS_ENABLE_DEBUGGER
    if (unlikely(rt->debug_quiet != NULL))
        js_quiet_late(rt, o->own->obj, v);
#endif
    snprintf(buf, sizeof(buf), "%u", f->idx & JWF_IDX);
    name = JS_NewAtom(ctx, buf);
    if (name == JS_ATOM_NULL || js_function_set_properties(ctx, v, name, (int)jw_type_of(f)->np)) {
        JS_FreeValue(ctx, v);
        v = JS_EXCEPTION;
    }
    JS_FreeAtom(ctx, name);
    return v;
}

/* An object of the interface; `new_target` is undefined when a module makes it. Takes nothing of `opaque` when it fails. */
static JSValue jw_object(JSContext *ctx, JSValueConst new_target, int cls, void *opaque)
{
    JSClassID id = ctx->rt->wasm->cls[cls];
    JSValue v = JS_IsUndefined(new_target) ? JS_NewObjectClass(ctx, id) : js_create_from_ctor(ctx, new_target, id);

    if (!JS_IsException(v))
        JS_VALUE_GET_OBJ(v)->u.opaque = opaque;
    return v;
}

/* The object of a tag: there is one, as long as somebody has it. */
static JSValue jw_tag_object(JSContext *ctx, JWTag *t)
{
    JSValue o;

    if (t->link != NULL)
        return js_dup(JS_MKPTR(JS_TAG_OBJECT, (JSObject *)t->link));
    o = jw_object(ctx, JS_UNDEFINED, JO_TAG, t);
    if (!JS_IsException(o)) {
        t->refs++;
        t->link = JS_VALUE_GET_PTR(o);
    }
    return o;
}

static JSValue jw_global_object(JSContext *ctx, JSValueConst new_target, JWVal type, int mut, uint64_t v)
{
    JWGlobal *g = js_mallocz(ctx, sizeof(*g));
    JSValue o;

    if (g == NULL)
        return JS_EXCEPTION;
    g->type = type;
    g->mut = mut != 0;
    g->v = v;
    g->hold = jw_hold(type, v);
    o = jw_object(ctx, new_target, JO_GLOBAL, g);
    if (JS_IsException(o)) {
        JS_FreeValue(ctx, g->hold);
        js_free(ctx, g);
    }
    return o;
}

/* The value of a constant expression; it was checked when the module was read. `high`: the upper half of a vector. With an exception it is 0. */
static uint64_t jw_const(JWInstance *in, JWExpr x, uint64_t *high)
{
    const JWModule *m = in->own->m;
    uint64_t some[JW_MAX_EXPR][2], (*st)[2] = some, (*more)[2] = NULL, v, h;
    uint32_t n = 0, cap = JW_MAX_EXPR;
    JWRd r;

    memset(&r, 0, sizeof(r));
    r.start = m->bytes;
    r.p = m->bytes + x.off;
    r.end = m->bytes + x.end;
    for (;;) {
        uint32_t op = jw_u8(&r);

        h = 0;
        switch (op) {
        case JWO_I32_CONST: v = (uint32_t)jw_s32(&r); break;
        case JWO_I64_CONST: v = (uint64_t)jw_s64(&r); break;
        case JWO_F32_CONST: v = 0; memcpy(&v, jw_take(&r, 4), 4); break;
        case JWO_F64_CONST: memcpy(&v, jw_take(&r, 8), 8); break;
        case JWO_SIMD: jw_u32(&r); memcpy(&v, jw_take(&r, 8), 8); memcpy(&h, jw_take(&r, 8), 8); break;
        case JWO_GLOBAL_GET: {
            uint32_t g = jw_u32(&r);

            v = jw_global_read(in, g);
            if (m->globals[g].type == JWT_V128)
                h = jw_global_at(in, g)[1];
            break;
        }
        case JWO_REF_NULL: v = (uint64_t)jw_s33(&r); v = (int64_t)v < 0 && jw_top(v & 0x7f) == JWT_EXTERNREF ? (uint64_t)JS_NULL : 0; break;
        case JWO_REF_FUNC: v = (uintptr_t)jw_origin(jw_func(in, jw_u32(&r))); break;
        case JWO_I32_ADD: n -= 2; v = (uint32_t)(st[n][0] + st[n + 1][0]); break;
        case JWO_I32_SUB: n -= 2; v = (uint32_t)(st[n][0] - st[n + 1][0]); break;
        case JWO_I32_MUL: n -= 2; v = (uint32_t)(st[n][0] * st[n + 1][0]); break;
        case JWO_I64_ADD: n -= 2; v = st[n][0] + st[n + 1][0]; break;
        case JWO_I64_SUB: n -= 2; v = st[n][0] - st[n + 1][0]; break;
        case JWO_I64_MUL: n -= 2; v = st[n][0] * st[n + 1][0]; break;
#if QJS_WASM_GC
        case JWO_GC: {
            JSContext *ctx = in->own->ctx;
            uint32_t sub = jw_u32(&r), i = sub <= JWG_ARRAY_FIXED ? jw_u32(&r) : 0, k = 0, c, len = 0;
            const JWType *t = &m->types[i];
            JWObj *o;

            if (sub > JWG_ARRAY_FIXED) {
                v = st[--n][0];
                if (sub == JWG_I31) {
                    v = jw_i31((uint32_t)v);
                } else if (sub == JWG_TO_ANY) {
                    v = jw_to_any(ctx->rt, (JSValue)v);
                } else {
                    JSValue e = jw_from_any(ctx, v);

                    if (JS_IsException(e))
                        goto fail;
                    (void)jw_keep(ctx->rt, e);
                    v = (uint64_t)e;
                }
                break;
            }
            if (sub == JWG_STRUCT_NEW)
                k = t->np;
            else if (sub == JWG_ARRAY_FIXED)
                k = len = jw_u32(&r);
            else if (sub != JWG_STRUCT_DEFAULT)
                len = (uint32_t)st[--n][0];
            o = jw_obj_new(ctx, m->sigs[i], len);
            if (o == NULL)
                goto fail;
            if (sub == JWG_ARRAY_NEW)
                k = len;
            n -= sub == JWG_ARRAY_NEW ? 1 : k;
            for (c = 0; c < k; c++) {
                JWVal f = o->type->v[t->kind == JWT_ARRAY ? 0 : c];
                uint8_t *p = t->kind == JWT_ARRAY ? jw_elem_at(o, c) : (uint8_t *)o + t->off[c];
                const uint64_t *from = st[n + (sub == JWG_ARRAY_NEW ? 0 : c)];

                if (jw_is_ref(f))
                    jw_put_ref(ctx->rt, f, (uint64_t *)(void *)p, *from);
                else
                    memcpy(p, from, jw_size_of(f));
            }
            v = (uintptr_t)o;
            break;
        }
#endif
        default:
            if (high != NULL)
                *high = st[0][1];
            v = st[0][0];
            jw_free(more);
            return v;
        }
        if (n == cap) {
            void *p;

            jw_memory_of(in->own->ctx->rt);
            p = jw_realloc(more, 2 * cap * sizeof(*more));

            if (p == NULL) {
                JS_ThrowOutOfMemory(in->own->ctx);
                goto fail;
            }
            if (more == NULL)
                memcpy(p, some, sizeof(some));
            st = more = p;
            cap *= 2;
        }
        st[n][0] = v;
        st[n++][1] = h;
    }
fail:
    jw_free(more);
    return 0;
}

/* What an import may be. 0, or -1 with an exception. */
static int jw_check_import(JSContext *ctx, const JWModule *m, uint32_t i, JSValueConst v)
{
    const JWImport *im = &m->imports[i];
    JWStore *st = ctx->rt->wasm;
    const char *bad = NULL;

    switch (im->kind) {
    case JWK_FUNC: {
        JWFunc *f = jw_exported(ctx, v);

        if (!JS_IsFunction(ctx, v)) {
            bad = "function import requires a callable";
        } else if (f != NULL && !jw_rsub(st, jw_sig_ref(jw_origin(f)->sig), jw_sig_ref(m->sigs[m->ftype[im->idx]]))) {
            bad = "imported function does not match the expected type";
        }
        break;
    }
    case JWK_TABLE: {
        JWTable *t = JS_GetOpaque(v, st->cls[JO_TABLE]);
        const JWTableT *w = &m->tables[im->idx];

        if (t == NULL)
            bad = "table import requires a WebAssembly.Table";
        else if (t->wide != w->lim.wide)
            bad = "imported table has another type of index";
        else if (t->type != jw_rtype(m, w->type))
            bad = "imported table does not match the expected type";
        else if (t->n < w->lim.min)
            bad = "table import has fewer elements than the initial size";
        else if (w->lim.has_max && (!t->has_max || t->max > w->lim.max))
            bad = "table import has no maximum or a larger one than declared";
        break;
    }
    case JWK_MEMORY: {
        JWMemory *t = JS_GetOpaque(v, st->cls[JO_MEMORY]);
        const JWLimits *w = &m->mems[im->idx];

        if (t == NULL)
            bad = "memory import must be a WebAssembly.Memory object";
        else if (t->wide != w->wide)
            bad = "memory import has another type of address";
        else if ((t->sh != NULL) != w->threads)
            bad = w->threads ? "memory import must be shared" : "memory import must not be shared";
        else if (jw_memory_size(t) / JW_PAGE < w->min)
            bad = "memory import has fewer pages than the initial size";
        else if (w->has_max && (!t->has_max || t->max > w->max))
            bad = "memory import has no maximum or a larger one than declared";
        break;
    }
    case JWK_TAG: {
        const JWTag *g = JS_GetOpaque(v, st->cls[JO_TAG]);

        if (g == NULL)
            bad = "tag import requires a WebAssembly.Tag";
        else if (g->sig != m->sigs[m->tags[im->idx]])
            bad = "imported tag does not match the expected type";
        break;
    }
    default: {
        JWGlobal *g = JS_GetOpaque(v, st->cls[JO_GLOBAL]);
        const JWGlobalT *w = &m->globals[im->idx];
        JWVal type;
        uint64_t x;

        if (g != NULL) {
            type = jw_rtype(m, w->type);
            if (g->mut != w->mut || (g->mut ? g->type != type : !jw_rsub(st, g->type, type)))
                bad = "imported global does not match the expected type";
        } else if (w->type == JWT_V128 || jw_top(w->type) == JWT_EXNREF) {
            bad = "imported v128 or exnref global must be a WebAssembly.Global object";
        } else if (w->mut) {
            bad = "imported mutable global must be a WebAssembly.Global object";
        } else if (w->type == JWT_I64) {
            if (!JS_IsBigInt(v))
                bad = "global import must be a BigInt";
        } else if (jw_is_ref(w->type)) {
            if (jw_from_js(ctx, jw_rtype(m, w->type), v, &x)) {
                JS_FreeValue(ctx, JS_GetException(ctx));
                bad = "imported global of a reference type needs null or a reference of that type";
            }
        } else if (!JS_IsNumber(v)) {
            bad = "global import must be a number, valid Wasm reference, or WebAssembly.Global object";
        }
        break;
    }
    }
    if (bad == NULL)
        return 0;
    jw_throw(ctx, JO_LINK_ERROR, "WebAssembly.Instance(): Import #%u \"%.*s\" \"%.*s\": %s", i, im->mod.len < 40 ? (int)im->mod.len : 40,
             (const char *)m->bytes + im->mod.off, im->name.len < 40 ? (int)im->name.len : 40, (const char *)m->bytes + im->name.off, bad);
    return -1;
}

/* An attached table's address and size are in the instance. */
static void jw_attach_table(JWInstance *in, uint32_t i, JWTable *t)
{
    JWTabUser *u = &in->own->tabu[i];

    t->refs++;
    u->t = t;
    u->ref = jw_tabref(in, i);
    u->ref->v = t->v;
    u->ref->n = t->n;
    list_add_tail(&u->link, &t->users);
}

static uint64_t jw_stack_limit(JSRuntime *rt) { return rt->stack_limit != 0 ? (uint64_t)rt->stack_limit + JW_STACK_MARGIN : 0; }

/* The stack of the runtime is another one, or has another size. */
static void js_wasm_set_limit(JSRuntime *rt)
{
    struct list_head *el;

    if (rt->wasm != NULL)
        list_for_each(el, &rt->wasm->owners)
            list_entry(el, JWOwner, link)->in->stack_limit = jw_stack_limit(rt);
}

/* The compiled code of the module's own function `i`, or NULL if there is none yet */
static const void *jw_there(const JWModule *m, uint32_t i)
{
    const JWCodes *c = m->code;

    if (c->base != NULL && c->offs[i] != JW_NO_CODE)
        return c->base + c->offs[i];
#if JW_COMPILER
    if (c->fn != NULL)
        return c->fn[i];
#endif
    return NULL;
}

#if JS_ENABLE_DEBUGGER
static void js_wasm_poll_soon(JSRuntime *rt)
{
    struct list_head *el;

    if (rt->wasm != NULL)
        list_for_each(el, &rt->wasm->owners) {
            JWInstance *in = list_entry(el, JWOwner, link)->in;

            in->poll = in->poll_loops = 1;
        }
}
#endif

JS_RARE_BEGIN
/* The head of an instance, its functions and the numbers of its types. */
static int jw_fill(JSContext *ctx, JWInstance *in)
{
    JSRuntime *rt = ctx->rt;
    JWModule *m = in->own->m;
    uint32_t i;

    in->stack_limit = jw_stack_limit(rt);
    in->poll = in->poll_loops = JW_POLL_EVERY;
    in->stub_trap = (const void *)js_wasm_trap;
    in->stub_poll = (const void *)js_wasm_poll;
    in->results = rt->wasm->results;
    memcpy(in->helper, jw_helpers, sizeof(jw_helpers));
    if (m->ntypes != 0)
        memcpy((uint8_t *)in + jw_off_sig(m, 0), m->sigs, m->ntypes * sizeof(*m->sigs));
    for (i = 0; i < m->nfuncs; i++) {
        JWFunc *f = jw_func(in, i), *o;

        f->idx = i;
        f->sig = m->sigs[m->ftype[i]];
        f->inst = in;
        if (i >= m->nimpf) {
            const void *p = jw_there(m, i - m->nimpf);

            f->code = p != NULL ? p : (const void *)js_wasm_lazy;
        } else if ((o = jw_exported(ctx, in->own->imps[i])) != NULL) {
            f->code = o->code;
            f->inst = o->inst;
            f->idx |= JWF_COPY;
            f->link = o;
        } else {
            f->code = (const void *)js_wasm_host;
            f->inst = f;
            f->idx |= JWF_HOST;
        }
    }
    return 0;
}

#if JS_ENABLE_DEBUGGER
/* The module gets code that can stop as long as a debugger is there (rt->debug_wasm), else the other kind. None of its functions runs. */
static void jw_stops_for(JSRuntime *rt, JWModule *m)
{
    const bool had = m->stops;
    JWCodes *old = m->code;

    if (had == rt->debug_wasm || old == NULL || m->script == 0)
        return;
#if JW_COMPILER
    jw_thread_end(old);
#endif
    if (old->older != NULL) {
        /* it had such code before */
        JWCodes *c = old->older;

        old->older = NULL;
        c->older = old;
        m->code = c;
        m->stops = !had;
        return;
    }
    if (jw_prepare(rt, m, 0)) {
        ((JWCodes *)m->code)->older = old;
        return;
    }
    /* there is no memory: it goes on as it was */
    if (m->code != NULL)
        jw_codes_free(rt, m, m->code);
    m->code = old;
    m->stops = had;
    m->err[0] = 0;
}

/* A debugger is there from now on: the modules that were made before it can stop too, but not while something runs in one of them, as that would
   come back to code that says nothing of its frames. Or it has gone: they are compiled again. */
static void js_wasm_give_stops(JSRuntime *rt)
{
    JWStore *st = rt->wasm;
    struct list_head *el;
    uint32_t i;

    if (st == NULL)
        return;
    st->stops_wait = st->depth != 0;
    if (st->stops_wait)
        return;
    list_for_each(el, &st->owners)
        jw_stops_for(rt, list_entry(el, JWOwner, link)->m);
    list_for_each(el, &st->owners) {
        JWOwner *own = list_entry(el, JWOwner, link);

        for (i = 0; i < own->m->nfuncs; i++) {
            JWFunc *f = jw_func(own->in, i);

            if (f->inst != NULL && !(f->idx & JWF_HOST) && jw_home(jw_origin(f))->own->m->script != 0) {
                const JWFunc *o = jw_origin(f);
                const JWModule *of = jw_home(o)->own->m;
                const void *p = jw_there(of, (o->idx & JWF_IDX) - of->nimpf);

                f->code = p != NULL ? p : (const void *)js_wasm_lazy;
            }
        }
    }
    /* now that each function has its new address */
    list_for_each(el, &st->owners) {
        JWOwner *own = list_entry(el, JWOwner, link);

        for (i = own->m->nimpt; i < own->m->ntables; i++) {
            JWTable *t = own->tabu[i].t;

            for (uint32_t k = 0; t != NULL && k < t->pairs; k++)
                jw_set_pair(t, k, (JWFunc *)(uintptr_t)t->v[k]);
        }
    }
}
#endif

/* The memory, the tables and the globals; the imported ones are in place already. */
static int jw_make_parts(JSContext *ctx, JWInstance *in)
{
    JWOwner *own = in->own;
    JWModule *m = own->m;
    JWStore *st = ctx->rt->wasm;
    uint32_t i;

    for (i = 0; i < m->nmems; i++) {
        JWMemUser *u = &own->memu[i];
        JWMemory *mem;

        if (i >= m->nimpmem) {
            mem = jw_memory_make(ctx, &m->mems[i]);
            if (mem == NULL)
                return -1;
            own->mems[i] = jw_object(ctx, JS_UNDEFINED, JO_MEMORY, mem);
            if (JS_IsException(own->mems[i])) {
                own->mems[i] = JS_UNDEFINED;
                jw_memory_put(ctx->rt, mem);
                return -1;
            }
        }
        mem = JS_GetOpaque(own->mems[i], st->cls[JO_MEMORY]);
        mem->refs++;
        u->m = mem;
        u->in = in;
        u->ref = jw_memref(in, i);
        u->ref->base = mem->base;
        jw_user_add(u, mem);
    }
    for (i = 0; i < m->ntables; i++) {
        JWTable *t;

        if (i >= m->nimpt) {
            const JWTableT *w = &m->tables[i];

            t = jw_table_new(ctx, jw_rtype(m, w->type), w->lim.min, w->lim.max, w->lim.has_max, jw_top(w->type) == JWT_EXTERNREF ? (uint64_t)JS_NULL : 0);
            if (t == NULL)
                return -1;
            t->wide = w->lim.wide;
            if (jw_top(w->type) == JWT_FUNCREF && !w->shared && !jw_table_pairs(ctx, t, m->nfuncs)) {
                jw_table_put(ctx->rt, t);
                return -1;
            }
            own->tabs[i] = jw_object(ctx, JS_UNDEFINED, JO_TABLE, t);
            if (JS_IsException(own->tabs[i])) {
                own->tabs[i] = JS_UNDEFINED;
                t->n = 0;                   /* it is full of nulls */
                jw_table_put(ctx->rt, t);
                return -1;
            }
        }
        t = JS_GetOpaque(own->tabs[i], st->cls[JO_TABLE]);
        jw_attach_table(in, i, t);
    }
    for (i = 0; i < m->nglobals; i++) {
        const JWGlobalT *w = &m->globals[i];
        JWGlobal *g = JS_GetOpaque(own->globs[i], st->cls[JO_GLOBAL]);
        uint64_t v, high = 0;

        /* own->hold[i] has an imported value that is no object of its own */
        if (g != NULL)
            v = g->v, high = g->high;
        else if (i < m->nimpg)
            v = *jw_slot(in, i);
        else
            v = jw_const(in, w->init, &high);
        if (w->shared) {
            if (g == NULL) {
                own->globs[i] = jw_global_object(ctx, JS_UNDEFINED, jw_rtype(m, w->type), w->mut, v);
                if (JS_IsException(own->globs[i])) {
                    own->globs[i] = JS_UNDEFINED;
                    return -1;
                }
                g = JS_GetOpaque(own->globs[i], st->cls[JO_GLOBAL]);
                g->high = high;
            }
            *jw_slot(in, i) = (uintptr_t)&g->v;
        } else {
            jw_slot(in, i)[0] = v;
            jw_slot(in, i)[1] = high;
            if (g == NULL && jw_is_ref(w->type) && i >= m->nimpg)
                own->hold[i] = jw_hold(w->type, v);
        }
    }
    for (i = m->nimpt; i < m->ntables; i++)
        if (m->tables[i].filled) {
            JWTable *t = own->tabu[i].t;
            uint64_t v = jw_const(in, m->tables[i].init, NULL);
            uint32_t k;

            for (k = 0; k < t->n; k++)
                jw_table_set(ctx->rt, t, k, v);
        }
    for (i = 0; i < m->nmade; i++) {
        own->made[i] = jw_const(in, m->made[i].x, NULL);
        own->madeh[i] = jw_hold(m->made[i].type, own->made[i]);
    }
    return JS_HasException(ctx) ? -1 : 0;
}

static JSValue jw_export_value(JSContext *ctx, JWInstance *in, const JWExport *e)
{
    JWOwner *own = in->own;

    switch (e->kind) {
    case JWK_FUNC: return jw_func_object(ctx, jw_func(in, e->idx));
    case JWK_TABLE: return js_dup(own->tabs[e->idx]);
    case JWK_MEMORY: return js_dup(own->mems[e->idx]);
    case JWK_TAG: return jw_tag_object(ctx, own->tags[e->idx]);
    default:
        if (JS_IsUndefined(own->globs[e->idx])) {
            const JWGlobalT *w = &own->m->globals[e->idx];
            JSValue g = jw_global_object(ctx, JS_UNDEFINED, jw_rtype(own->m, w->type), w->mut, jw_global_read(in, e->idx));

            if (JS_IsException(g))
                return g;
            ((JWGlobal *)JS_GetOpaque(g, ctx->rt->wasm->cls[JO_GLOBAL]))->high = jw_global_at(in, e->idx)[1];
            own->globs[e->idx] = g;
        }
        return js_dup(own->globs[e->idx]);
    }
}

static int jw_make_exports(JSContext *ctx, JWInstance *in)
{
    JWOwner *own = in->own;
    const JWModule *m = own->m;
    uint32_t i;

    own->exports = JS_NewObjectProto(ctx, JS_NULL);
    if (JS_IsException(own->exports)) {
        own->exports = JS_UNDEFINED;
        return -1;
    }
    for (i = 0; i < m->nexports; i++) {
        JSAtom a = JS_NewAtomLen(ctx, (const char *)m->bytes + m->exports[i].name.off, m->exports[i].name.len);
        JSValue v;
        int r;

        if (a == JS_ATOM_NULL)
            return -1;
        v = jw_export_value(ctx, in, &m->exports[i]);
        r = JS_IsException(v) ? -1 : JS_DefinePropertyValue(ctx, own->exports, a, v, JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, a);
        if (r < 0)
            return -1;
    }
    return JS_PreventExtensions(ctx, own->exports) < 0 ? -1 : 0;
}

/* Where a segment goes. */
static uint32_t jw_offset(JWInstance *in, JWExpr x, int wide)
{
    uint64_t v = jw_const(in, x, NULL);

    return wide ? jw_clamp(v) : (uint32_t)v;
}

/* Fill tables and memory, and run the start function. */
static int jw_start(JSContext *ctx, JWInstance *in)
{
    JWOwner *own = in->own;
    const JWModule *m = own->m;
    uint32_t i, at;

    for (i = 0; i < m->nelems; i++) {
        const JWElem *e = &m->elems[i];

        if (e->mode == JWS_ACTIVE) {
            at = jw_offset(in, e->at, m->tables[e->table].lim.wide);
            if (!jw_table_init(in, i, e->table, at, 0, e->n)) {
                jw_throw(ctx, JO_RUNTIME_ERROR, "WebAssembly.Instance(): table initializer %u is out of bounds", i);
                return -1;
            }
        }
        own->dropped[i] = e->mode != JWS_PASSIVE;
    }
    for (i = 0; i < m->ndatas; i++) {
        const JWData *d = &m->datas[i];
        const JWMemRef *to;

        if (d->mode == JWS_ACTIVE) {
            at = jw_offset(in, d->at, m->mems[d->mem].wide);
            to = jw_memref(in, d->mem);
            if ((uint64_t)at + d->len > JW_SIZE(to->size)) {
                jw_throw(ctx, JO_RUNTIME_ERROR, "WebAssembly.Instance(): data segment %u is out of bounds", i);
                return -1;
            }
            memcpy(to->base + at, m->bytes + d->off, d->len);
        }
        own->dropped[m->nelems + i] = d->mode != JWS_PASSIVE;
    }
    if (m->has_start) {
        JSValue v = jw_call(ctx, jw_func(in, m->start), NULL);

        if (JS_IsException(v))
            return -1;
        JS_FreeValue(ctx, v);
    }
    return 0;
}

static JSValue *jw_values(JSContext *ctx, uint32_t n)
{
    JSValue *v = js_malloc(ctx, (n + 1) * sizeof(*v));
    uint32_t i;

    for (i = 0; v != NULL && i < n; i++)
        v[i] = JS_UNDEFINED;
    return v;
}

/* Put a checked import in its place. Takes `v`. */
static int jw_take_import(JSContext *ctx, JWInstance *in, const JWImport *im, JSValue v)
{
    JWOwner *own = in->own;

    switch (im->kind) {
    case JWK_FUNC: own->imps[im->idx] = v; return 0;
    case JWK_TABLE: own->tabs[im->idx] = v; return 0;
    case JWK_MEMORY: own->mems[im->idx] = v; return 0;
    case JWK_TAG:
        own->tags[im->idx] = JS_GetOpaque(v, ctx->rt->wasm->cls[JO_TAG]);
        own->tags[im->idx]->refs++;
        JS_FreeValue(ctx, v);
        return 0;
    default:
        if (JS_GetOpaque(v, ctx->rt->wasm->cls[JO_GLOBAL]) != NULL) {
            own->globs[im->idx] = v;
        } else {
            JWVal type = jw_rtype(own->m, own->m->globals[im->idx].type);
            uint64_t *p = jw_slot(in, im->idx);
            /* numbers only: this runs nothing */
            int r = jw_from_js(ctx, type, v, p);

            if (r == 0)
                own->hold[im->idx] = jw_is_ref(type) ? jw_hold(type, *p) : JS_UNDEFINED;
            JS_FreeValue(ctx, v);
            return r;
        }
        return 0;
    }
}

/* ---- the functions of wasm:js-string ---- */

static const char *const jw_string_names[] = { "cast", "test", "fromCharCode", "fromCodePoint", "charCodeAt", "codePointAt", "length", "concat",
                                               "substring", "equals", "compare" };
enum { JWX_CAST, JWX_TEST, JWX_FROM_CHAR, JWX_FROM_POINT, JWX_CHAR_AT, JWX_POINT_AT, JWX_LENGTH, JWX_CONCAT, JWX_SUBSTRING, JWX_EQUALS, JWX_COMPARE };

/* 0: the program has to give it; -1: a string constant; else a function of jw_string_names, from 1 */
static int jw_builtin_import(const JWModule *m, uint32_t i)
{
    const JWImport *im = &m->imports[i];
    const char *mod = (const char *)m->bytes + im->mod.off, *name = (const char *)m->bytes + im->name.off;
    uint32_t k;

    if (m->consts != NULL && im->kind == JWK_GLOBAL && im->mod.len == m->nconsts && !memcmp(mod, m->consts, m->nconsts))
        return -1;
    if (!m->js_string || im->kind != JWK_FUNC || im->mod.len != 14 || memcmp(mod, "wasm:js-string", 14))
        return 0;
    for (k = 0; k < countof(jw_string_names); k++) {
        if (im->name.len == strlen(jw_string_names[k]) && !memcmp(name, jw_string_names[k], im->name.len))
            return (int)k + 1;
    }
    return 0;
}

static JSValue jw_flat(JSContext *ctx, JSValueConst v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_STRING_ROPE ? js_linearize_string_rope(ctx, v) : js_dup(v);
}

static JSValue jw_string_function(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    const bool is_string = JS_IsString(argv[0]);
    uint32_t c, len, from, to;
    JSValue s, r;
    JSString *p;

    (void)this_val;
    (void)argc;
    switch (magic) {
    case JWX_TEST:
        return js_int32(is_string);
    case JWX_FROM_CHAR:
    case JWX_FROM_POINT: {
        uint16_t u[2];

        if (JS_ToUint32(ctx, &c, argv[0]))
            return JS_EXCEPTION;
        if (magic == JWX_FROM_CHAR || c < 0x10000) {
            u[0] = (uint16_t)c;
            return js_new_string16_len(ctx, u, 1);
        }
        if (c > 0x10FFFF)
            return jw_throw(ctx, JO_RUNTIME_ERROR, "Invalid code point %d", (int)c), JS_EXCEPTION;
        u[0] = get_hi_surrogate(c);
        u[1] = get_lo_surrogate(c);
        return js_new_string16_len(ctx, u, 2);
    }
    case JWX_EQUALS:
        if (JS_IsNull(argv[0]) || JS_IsNull(argv[1])) {
            if ((JS_IsNull(argv[0]) || is_string) && (JS_IsNull(argv[1]) || JS_IsString(argv[1])))
                return js_int32(JS_IsNull(argv[0]) && JS_IsNull(argv[1]));
        }
        /* fall through */
    case JWX_COMPARE:
    case JWX_CONCAT:
        if (!JS_IsString(argv[1]))
            goto no_string;
        break;
    default:
        break;
    }
    if (!is_string) {
no_string:
        jw_throw(ctx, JO_RUNTIME_ERROR, "illegal cast");
        return JS_EXCEPTION;
    }
    switch (magic) {
    case JWX_CAST:
        return js_dup(argv[0]);
    case JWX_CONCAT:
        return JS_ConcatString(ctx, js_dup(argv[0]), js_dup(argv[1]));
    case JWX_EQUALS:
        return js_int32(JS_IsStrictEqual(ctx, argv[0], argv[1]));
    }
    s = jw_flat(ctx, argv[0]);
    if (JS_IsException(s))
        return s;
    p = JS_VALUE_GET_STRING(s);
    len = p->len;
    r = JS_EXCEPTION;
    switch (magic) {
    case JWX_LENGTH:
        r = js_int32((int)len);
        break;
    case JWX_CHAR_AT:
    case JWX_POINT_AT:
        if (JS_ToUint32(ctx, &from, argv[1]))
            break;
        if (from >= len) {
            r = js_int32(-1);
            break;
        }
        c = string_get(p, from);
        if (magic == JWX_POINT_AT && is_hi_surrogate(c) && from + 1 < len && is_lo_surrogate(string_get(p, from + 1)))
            c = from_surrogate(c, string_get(p, from + 1));
        r = js_int32((int)c);
        break;
    case JWX_SUBSTRING:
        if (JS_ToUint32(ctx, &from, argv[1]) || JS_ToUint32(ctx, &to, argv[2]))
            break;
        to = to > len ? len : to;
        r = from >= to ? js_empty_string(ctx->rt) : js_sub_string(ctx, p, (int)from, (int)to);
        break;
    default: {
        JSValue o = jw_flat(ctx, argv[1]);

        if (JS_IsException(o))
            break;
        const int d = js_string_compare(p, JS_VALUE_GET_STRING(o));

        JS_FreeValue(ctx, o);
        r = js_int32(d < 0 ? -1 : d > 0);
        break;
    }
    }
    JS_FreeValue(ctx, s);
    return r;
}

/* Make an instance. */
static JSValue jw_instantiate(JSContext *ctx, JWModule *m, JSValueConst imports, JSValueConst new_target)
{
    JSRuntime *rt = ctx->rt;
    JSValue *vals, obj = JS_EXCEPTION;
    JWInstance *in = NULL;
    JWOwner *own = NULL;
    uint32_t n = 0, i;

    if (!JS_IsUndefined(imports) && !JS_IsObject(imports))
        return JS_ThrowTypeError(ctx, "WebAssembly.Instance(): Argument 1 must be an object");
    for (i = 0; i < m->nimports && jw_builtin_import(m, i); i++)
        ;
    if (i < m->nimports && JS_IsUndefined(imports))
        return JS_ThrowTypeError(ctx, "WebAssembly.Instance(): Imports argument must be present and must be an object");
    if (jw_sigs(rt, m))
        return JS_ThrowOutOfMemory(ctx);
    m->refs++;                      /* the getters below may let go of everything else that has it */
#if JS_ENABLE_DEBUGGER
    /* one that is older than the debugger */
    if (unlikely(rt->debug_script != NULL) && (m->script == 0 || rt->kept_scripts != NULL))
        jw_tell_module(ctx, m);
    /* a module that had no instance when the others got other code */
    if (unlikely(m->stops != rt->debug_wasm) && m->script != 0) {
        struct list_head *el;
        bool has = false;

        list_for_each(el, &rt->wasm->owners)
            has |= list_entry(el, JWOwner, link)->m == m;
        if (!has)
            jw_stops_for(rt, m);
    }
#endif
    vals = jw_values(ctx, m->nimports);
    if (vals == NULL)
        goto done;
    /* reading runs anything: all of it is done before something is made that is not complete yet */
    for (; n < m->nimports; n++) {
        const JWImport *im = &m->imports[n];
        const int own = jw_builtin_import(m, n);

        if (own) {
            vals[n] = own < 0 ? JS_NewStringLen(ctx, (const char *)m->bytes + im->name.off, im->name.len) :
                JS_NewCFunctionMagic(ctx, jw_string_function, jw_string_names[own - 1], 3, JS_CFUNC_generic_magic, own - 1);
            if (JS_IsException(vals[n])) {
                vals[n] = JS_UNDEFINED;
                goto done;
            }
            if (jw_check_import(ctx, m, n, vals[n])) {
                n++;
                goto done;
            }
            continue;
        }
        JSAtom a = JS_NewAtomLen(ctx, (const char *)m->bytes + im->mod.off, im->mod.len);
        JSValue o;

        if (a == JS_ATOM_NULL)
            goto done;
        o = JS_GetProperty(ctx, imports, a);
        JS_FreeAtom(ctx, a);
        if (JS_IsException(o))
            goto done;
        if (!JS_IsObject(o)) {
            JS_FreeValue(ctx, o);
            JS_ThrowTypeError(ctx, "WebAssembly.Instance(): Import #%u \"%.*s\": module is not an object or function", n,
                              im->mod.len < 40 ? (int)im->mod.len : 40, (const char *)m->bytes + im->mod.off);
            goto done;
        }
        a = JS_NewAtomLen(ctx, (const char *)m->bytes + im->name.off, im->name.len);
        vals[n] = a == JS_ATOM_NULL ? JS_EXCEPTION : JS_GetProperty(ctx, o, a);
        JS_FreeAtom(ctx, a);
        JS_FreeValue(ctx, o);
        if (JS_IsException(vals[n])) {
            vals[n] = JS_UNDEFINED;
            goto done;
        }
        if (jw_check_import(ctx, m, n, vals[n])) {
            n++;
            goto done;
        }
    }
    obj = jw_object(ctx, new_target, JO_INSTANCE, NULL);
    if (JS_IsException(obj))
        goto done;
    in = js_mallocz(ctx, m->inst_size);
    own = js_mallocz(ctx, sizeof(*own));
    if (in == NULL || own == NULL) {
        js_free(ctx, in);
        js_free(ctx, own);
        goto fail;
    }
    in->own = own;
    own->in = in;
    own->refs = 1;
    own->m = m;
    m->refs++;
    own->ctx = JS_DupContext(ctx);
    own->obj = JS_VALUE_GET_OBJ(obj);
    own->exports = JS_UNDEFINED;
    list_add_tail(&own->link, &rt->wasm->owners);
    /* the object cleans up from here on */
    JS_SetOpaque(obj, own);
    own->mems = jw_values(ctx, m->nmems);
    own->memu = js_mallocz(ctx, (m->nmems + 1) * sizeof(*own->memu));
    own->tabs = jw_values(ctx, m->ntables);
    own->globs = jw_values(ctx, m->nglobals);
    own->hold = jw_values(ctx, m->nglobals);
    own->imps = jw_values(ctx, m->nimpf);
    own->tabu = js_mallocz(ctx, (m->ntables + 1) * sizeof(*own->tabu));
    own->tags = js_mallocz(ctx, (m->ntags + 1) * sizeof(*own->tags));
    own->dropped = js_mallocz(ctx, m->nelems + (size_t)m->ndatas + 1);
    own->made = js_mallocz(ctx, (m->nmade + 1) * sizeof(*own->made));
    own->madeh = jw_values(ctx, m->nmade);
    if (own->made == NULL || own->madeh == NULL || own->tabs == NULL || own->globs == NULL || own->hold == NULL || own->imps == NULL || own->tabu == NULL || own->tags == NULL ||
        own->dropped == NULL || own->mems == NULL || own->memu == NULL)
        goto fail;
    for (i = 0; i < m->nimports; i++) {
        JSValue v = vals[i];

        vals[i] = JS_UNDEFINED;
        if (jw_take_import(ctx, in, &m->imports[i], v))
            goto fail;
    }
    for (i = m->nimptags; i < m->ntags; i++) {
        uint32_t sig = m->sigs[m->tags[i]];
        const JWType *t = rt->wasm->sigs[sig];

        if ((own->tags[i] = jw_tag_new(ctx, t->v, t->np, sig)) == NULL)
            goto fail;
    }
    /* what constant expressions make is kept until the end, as in a call */
    jw_begin(rt->wasm, __builtin_frame_address(0));
    i = jw_fill(ctx, in) || jw_make_parts(ctx, in) || jw_make_exports(ctx, in) || jw_start(ctx, in);
    jw_end(rt);
    if (i)
        goto fail;
    goto done;
fail:
    JS_FreeValue(ctx, obj);
    obj = JS_EXCEPTION;
done:
    if (vals != NULL) {
        for (i = 0; i < n; i++)
            JS_FreeValue(ctx, vals[i]);
        js_free(ctx, vals);
    }
    jw_module_put(rt, m);
    return obj;
}
JS_RARE_END

/* ---- the interface ---- */

static JSValue jw_not_a(JSContext *ctx, const char *what) { return JS_ThrowTypeError(ctx, "Receiver is not a WebAssembly.%s", what); }

/* The options of a compilation: { builtins: ["js-string"], importedStringConstants: "name" } */
static int jw_get_options(JSContext *ctx, JSValueConst options, int *js_string, JSValue *consts)
{
    JSValue v, e;
    int64_t len, i;

    *js_string = 0;
    *consts = JS_UNDEFINED;
    if (!JS_IsObject(options))
        return 0;
    v = JS_GetPropertyStr(ctx, options, "builtins");
    if (JS_IsException(v))
        return -1;
    if (JS_IsObject(v)) {
        if (JS_GetLength(ctx, v, &len)) {
            JS_FreeValue(ctx, v);
            return -1;
        }
        for (i = 0; i < len; i++) {
            const char *str;

            e = JS_GetPropertyInt64(ctx, v, i);
            str = JS_IsException(e) ? NULL : JS_ToCString(ctx, e);
            JS_FreeValue(ctx, e);
            if (str == NULL) {
                JS_FreeValue(ctx, v);
                return -1;
            }
            *js_string |= !strcmp(str, "js-string");
            JS_FreeCString(ctx, str);
        }
    }
    JS_FreeValue(ctx, v);
    v = JS_GetPropertyStr(ctx, options, "importedStringConstants");
    if (JS_IsException(v))
        return -1;
    if (JS_IsString(v))
        *consts = v;
    else
        JS_FreeValue(ctx, v);
    return 0;
}

static int jw_set_options(JSContext *ctx, JWModule *m, int js_string, JSValueConst consts)
{
    m->js_string = js_string;
    jw_memory_of(ctx->rt);
    if (JS_IsString(consts)) {
        size_t n;
        const char *str = JS_ToCStringLen(ctx, &n, consts);

        if (str == NULL)
            return -1;
        m->consts = jw_malloc(n + 1);
        if (m->consts != NULL)
            memcpy(m->consts, str, n + 1);
        m->nconsts = n;
        JS_FreeCString(ctx, str);
        if (m->consts == NULL) {
            JS_ThrowOutOfMemory(ctx);
            return -1;
        }
    }
    return 0;
}

static JSValue js_wasm_module_ctor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    JSValue consts;
    int js_string;

    uint8_t *p;
    uint32_t n;
    JWModule *m;
    JSValue v;

    if (!jw_may_compile(ctx, "WebAssembly.Module()") || jw_get_options(ctx, argc > 1 ? argv[1] : JS_UNDEFINED, &js_string, &consts))
        return JS_EXCEPTION;
    if (jw_bytes(ctx, argv[0], &p, &n, "WebAssembly.Module()") || (m = jw_module_new(ctx, p, n, "WebAssembly.Module()")) == NULL) {
        JS_FreeValue(ctx, consts);
        return JS_EXCEPTION;
    }
    v = jw_set_options(ctx, m, js_string, consts) ? JS_EXCEPTION : jw_object(ctx, new_target, JO_MODULE, m);
    JS_FreeValue(ctx, consts);
    if (JS_IsException(v))
        jw_module_put(ctx->rt, m);
    return v;
}

/* Another object of the same module; undefined if `v` is none. */
static JSValue js_wasm_clone_module(JSContext *ctx, JSValueConst v)
{
    JWModule *m = ctx->rt->wasm != NULL ? JS_GetOpaque(v, ctx->rt->wasm->cls[JO_MODULE]) : NULL;
    JSValue to;

    if (m == NULL)
        return JS_UNDEFINED;
    to = jw_object(ctx, JS_UNDEFINED, JO_MODULE, m);
    if (!JS_IsException(to))
        m->refs++;
    return to;
}

static JSValue jw_name(JSContext *ctx, const JWModule *m, JWName n) { return JS_NewStringLen(ctx, (const char *)m->bytes + n.off, n.len); }

/* Takes the value, also one that could not be made. */
static int jw_put(JSContext *ctx, JSValueConst obj, const char *name, JSValue v)
{
    return JS_IsException(v) ? -1 : JS_DefinePropertyValueStr(ctx, obj, name, v, JS_PROP_C_W_E);
}

enum { JWL_EXPORTS, JWL_IMPORTS, JWL_CUSTOM };

/* { module, name, kind } */
static JSValue jw_describe(JSContext *ctx, const JWModule *m, const JWName *mod, JWName name, int kind)
{
    static const char *const kinds[5] = { "function", "table", "memory", "global", "tag" };
    JSValue o = JS_NewObject(ctx);

    if (JS_IsException(o))
        return o;
    if ((mod != NULL && jw_put(ctx, o, "module", jw_name(ctx, m, *mod)) < 0) || jw_put(ctx, o, "name", jw_name(ctx, m, name)) < 0 ||
        jw_put(ctx, o, "kind", JS_NewString(ctx, kinds[kind])) < 0) {
        JS_FreeValue(ctx, o);
        return JS_EXCEPTION;
    }
    return o;
}

/* Copies of the sections with the name; the reader has gone over all of them once. */
static int jw_custom(JSContext *ctx, const JWModule *m, JSValue list, const char *name, size_t len)
{
    uint32_t k = 0;
    JWRd r;

    memset(&r, 0, sizeof(r));
    r.start = m->bytes;
    r.p = m->bytes + 8;
    r.end = m->bytes + m->len;
    while (r.p < r.end && r.err == NULL) {
        uint32_t id = jw_u8(&r), size = jw_u32(&r), n;
        const uint8_t *p = jw_take(&r, size), *q;
        JWRd s = r;
        JSValue v;

        if (r.err != NULL || id != 0)
            continue;
        s.p = p;
        s.end = p + size;
        n = jw_u32(&s);
        q = jw_take(&s, n);
        if (s.err != NULL || n != len || memcmp(q, name, len) != 0)
            continue;
        v = JS_NewArrayBufferCopy(ctx, s.p, (size_t)(s.end - s.p));
        if (JS_IsException(v) || JS_DefinePropertyValueUint32(ctx, list, k++, v, JS_PROP_C_W_E) < 0)
            return -1;
    }
    return 0;
}

static JSValue js_wasm_module_list(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    JWModule *m = JS_GetOpaque(argv[0], ctx->rt->wasm->cls[JO_MODULE]);
    const char *name = NULL;
    size_t len = 0;
    JSValue list;
    uint32_t i, n, k;
    int r = 0;

    (void)this_val;
    if (m == NULL)
        return JS_ThrowTypeError(ctx, "Argument 0 must be a WebAssembly.Module");
    if (magic == JWL_CUSTOM) {
        if (argc < 2 || JS_IsUndefined(argv[1]))
            return JS_ThrowTypeError(ctx, "WebAssembly.Module.customSections(): Argument 1 is required");
        name = JS_ToCStringLen(ctx, &len, argv[1]);
        if (name == NULL)
            return JS_EXCEPTION;
    }
    list = JS_NewArray(ctx);
    if (JS_IsException(list)) {
        r = -1;
    } else if (magic == JWL_CUSTOM) {
        r = jw_custom(ctx, m, list, name, len);
    } else {
        n = magic == JWL_EXPORTS ? m->nexports : m->nimports;
        for (i = k = 0; i < n && r == 0; i++) {
            if (magic == JWL_IMPORTS && jw_builtin_import(m, i))
                continue;
            JSValue v = magic == JWL_EXPORTS ? jw_describe(ctx, m, NULL, m->exports[i].name, m->exports[i].kind)
                                             : jw_describe(ctx, m, &m->imports[i].mod, m->imports[i].name, m->imports[i].kind);

            r = JS_IsException(v) || JS_DefinePropertyValueUint32(ctx, list, k++, v, JS_PROP_C_W_E) < 0 ? -1 : 0;
        }
    }
    if (name != NULL)
        JS_FreeCString(ctx, name);
    if (r != 0) {
        JS_FreeValue(ctx, list);
        return JS_EXCEPTION;
    }
    return list;
}

static JSValue js_wasm_instance_ctor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    JWModule *m = JS_GetOpaque(argv[0], ctx->rt->wasm->cls[JO_MODULE]);

    if (m == NULL)
        return JS_ThrowTypeError(ctx, "WebAssembly.Instance(): Argument 0 must be a WebAssembly.Module");
    return jw_instantiate(ctx, m, argc > 1 ? argv[1] : JS_UNDEFINED, new_target);
}

static JSValue js_wasm_instance_exports(JSContext *ctx, JSValueConst this_val)
{
    JWOwner *own = JS_GetOpaque(this_val, ctx->rt->wasm->cls[JO_INSTANCE]);

    return own != NULL ? js_dup(own->exports) : jw_not_a(ctx, "Instance");
}

/* A size or an index as JavaScript has it: a BigInt where the type is i64. */
static JSValue jw_size(JSContext *ctx, int wide, uint32_t n) { return wide ? JS_NewBigInt64(ctx, n) : js_uint32(n); }

/* A number that has to be a whole one of 32 bits, or with `wide` a BigInt that is not negative. */
static int jw_to_u32(JSContext *ctx, JSValueConst v, const char *what, int wide, uint32_t *out)
{
    double d;

    if (wide) {
        JSValue b = JS_ToBigInt(ctx, v), u;
        uint64_t i;
        int same;

        if (JS_IsException(b))
            return -1;
        /* it is taken modulo 2 ** 64: is it still the same number? */
        if (JS_ToBigUint64(ctx, &i, b) || JS_IsException(u = JS_NewBigUint64(ctx, i))) {
            JS_FreeValue(ctx, b);
            return -1;
        }
        same = js_strict_eq(ctx, b, u);
        JS_FreeValue(ctx, b);
        JS_FreeValue(ctx, u);
        if (!same) {
            JS_ThrowTypeError(ctx, "%s must be between 0 and 2 ** 64 - 1", what);
            return -1;
        }
        *out = jw_clamp(i);
        return 0;
    }
    if (JS_ToFloat64(ctx, &d, v))
        return -1;
    d = isfinite(d) ? trunc(d) : -1;
    if (d < 0 || d > UINT32_MAX) {
        JS_ThrowTypeError(ctx, "%s must be a whole number between 0 and 4294967295", what);
        return -1;
    }
    *out = (uint32_t)d;
    return 0;
}

/* `address`, `initial` and `maximum` of a descriptor. */
static int jw_limits(JSContext *ctx, JSValueConst desc, const char *what, uint32_t top, JWLimits *l)
{
    static const char *const names[2] = { "initial", "maximum" };
    int i;
    JSValue a = JS_GetPropertyStr(ctx, desc, "address");

    memset(l, 0, sizeof(*l));
    if (JS_IsException(a))
        return -1;
    if (!JS_IsUndefined(a)) {
        const char *s = JS_ToCString(ctx, a);

        JS_FreeValue(ctx, a);
        if (s == NULL)
            return -1;
        l->wide = !strcmp(s, "i64");
        i = l->wide || !strcmp(s, "i32");
        JS_FreeCString(ctx, s);
        if (!i) {
            JS_ThrowTypeError(ctx, "%s: Property 'address' must be 'i32' or 'i64'", what);
            return -1;
        }
    }
    for (i = 0; i < 2; i++) {
        JSValue v = JS_GetPropertyStr(ctx, desc, names[i]);
        char buf[64];
        int r;

        if (JS_IsException(v))
            return -1;
        if (JS_IsUndefined(v)) {
            if (i == 0) {
                JS_ThrowTypeError(ctx, "%s: Property 'initial' is required", what);
                return -1;
            }
            continue;
        }
        snprintf(buf, sizeof(buf), "%s: Property '%s'", what, names[i]);
        r = jw_to_u32(ctx, v, buf, l->wide, i == 0 ? &l->min : &l->max);
        JS_FreeValue(ctx, v);
        if (r)
            return -1;
        if (i == 1)
            l->has_max = 1;
    }
    if (l->min > top || (l->has_max && (l->min > l->max || (top == JW_MAX_PAGES_DECL && !l->wide && l->max > top)))) {
        JS_ThrowRangeError(ctx, "%s: Property 'initial' or 'maximum' is out of range", what);
        return -1;
    }
    return 0;
}

static JSValue js_wasm_memory_ctor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    JWMemory *m;
    JWLimits l;
    JSValue v;

    (void)argc;
    if (!JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "WebAssembly.Memory(): Argument 0 must be a memory descriptor");
    if (jw_limits(ctx, argv[0], "WebAssembly.Memory()", JW_MAX_PAGES_DECL, &l))
        return JS_EXCEPTION;
    v = JS_GetPropertyStr(ctx, argv[0], "shared");
    if (JS_IsException(v))
        return v;
    l.threads = JS_ToBool(ctx, v) != 0;
    JS_FreeValue(ctx, v);
    if (l.threads && !l.has_max)
        return JS_ThrowTypeError(ctx, "WebAssembly.Memory(): If shared is true, maximum property should be specified.");
    m = jw_memory_make(ctx, &l);
    if (m == NULL)
        return JS_EXCEPTION;
    v = jw_object(ctx, new_target, JO_MEMORY, m);
    if (JS_IsException(v))
        jw_memory_put(ctx->rt, m);
    return v;
}

static JSValue js_wasm_memory_grow(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JWMemory *m = JS_GetOpaque(this_val, ctx->rt->wasm->cls[JO_MEMORY]);
    uint32_t n;
    int64_t r;

    (void)argc;
    if (m == NULL)
        return jw_not_a(ctx, "Memory");
    if (jw_to_u32(ctx, argv[0], "WebAssembly.Memory.grow(): Argument 0", m->wide, &n))
        return JS_EXCEPTION;
    r = jw_memory_grow_or_collect(ctx, m, n);
    if (r < 0)
        return JS_ThrowRangeError(ctx, "WebAssembly.Memory.grow(): Maximum memory size exceeded");
    return jw_size(ctx, m->wide, (uint32_t)r);
}

/* A frozen SharedArrayBuffer over the first `size` bytes. */
static JSValue jw_shared_buffer(JSContext *ctx, JWShared *s, size_t size)
{
    JSValue b;

    jw_shared_find(s->base);        /* one more reference, for the buffer */
    b = JS_NewArrayBuffer(ctx, s->base, size, 0, jw_shared_release, s, true);
    if (JS_IsException(b))
        jw_shared_put(s);
    else
        JS_PreventExtensions(ctx, b);
    return b;
}

/* The shared memory that a SharedArrayBuffer is over, or NULL. */
static JWShared *jw_shared_of(const JSArrayBuffer *b)
{
#if QJS_EMBED
    if (js_buffer_store(b) != NULL)
        return js_store_wasm(b->opaque);
#endif
    return b->realloc_func == jw_shared_release ? b->opaque : NULL;
}

/* For another thread of the process: 1 when `p` is no shared memory, no buffer over one and no module. */
static int jw_write_shared(BCWriterState *s, JSObject *p)
{
    JSRuntime *rt = s->ctx->rt;
    JWShared *sh = NULL;
    JWMemory *m;
    JWModule *mod;

    if (rt->wasm != NULL && (mod = JS_GetOpaque(JS_MKPTR(JS_TAG_OBJECT, p), rt->wasm->cls[JO_MODULE])) != NULL) {
        bc_put_u8(s, BC_TAG_WASM_MODULE);
        bc_put_leb128(s, mod->len);
        dbuf_put(&s->dbuf, mod->bytes, mod->len);
        return 0;
    }
    if (JS_CLASS(p) == JS_CLASS_SHARED_ARRAY_BUFFER)
        sh = jw_shared_of(p->u.array_buffer);
    else if (rt->wasm != NULL && (m = JS_GetOpaque(JS_MKPTR(JS_TAG_OBJECT, p), rt->wasm->cls[JO_MEMORY])) != NULL)
        sh = m->sh;
    if (sh == NULL)
        return 1;
    if (js_resize_array(s->ctx, (void **)&s->sab_tab, sizeof(s->sab_tab[0]), &s->sab_tab_size, s->sab_tab_len + 1))
        return -1;
    s->sab_tab[s->sab_tab_len++] = sh->base;
    bc_put_u8(s, JS_CLASS(p) == JS_CLASS_SHARED_ARRAY_BUFFER ? BC_TAG_WASM_BUFFER : BC_TAG_WASM_MEMORY);
    bc_put_u64(s, (uintptr_t)sh->base);
    if (JS_CLASS(p) == JS_CLASS_SHARED_ARRAY_BUFFER)
        bc_put_leb128(s, p->u.array_buffer->byte_length);
    return 0;
}

static JSValue jw_read_module(BCReaderState *s)
{
    JSContext *ctx = s->ctx;
    uint32_t len;
    JWModule *m;
    uint8_t *p;
    JSValue v;

    if (bc_get_leb128(s, &len))
        return JS_EXCEPTION;
    if (ctx->rt->wasm == NULL || len > (size_t)(s->buf_end - s->ptr))
        return JS_ThrowTypeError(ctx, "invalid WebAssembly.Module");
    jw_memory_of(ctx->rt);
    p = jw_malloc(len != 0 ? len : 1);
    if (p == NULL)
        return JS_ThrowOutOfMemory(ctx);
    memcpy(p, s->ptr, len);
    s->ptr += len;
    m = jw_module_new(ctx, p, len, "WebAssembly.Module()");     /* `p` is its own now, also when this fails */
    if (m == NULL)
        return JS_EXCEPTION;
    v = jw_object(ctx, JS_UNDEFINED, JO_MODULE, m);
    if (JS_IsException(v)) {
        jw_module_put(ctx->rt, m);
        return v;
    }
    if (BC_add_object_ref(s, v)) {
        JS_FreeValue(ctx, v);
        return JS_EXCEPTION;
    }
    return v;
}

/* The address is that of a shared memory which is still there, or this throws. */
static JSValue jw_read_shared(BCReaderState *s, uint8_t tag)
{
    JSContext *ctx = s->ctx;
    uint32_t len = 0;
    JWShared *sh;
    JWMemory *m;
    JSValue v;
    uint64_t at;

    if (tag == BC_TAG_WASM_MODULE)
        return jw_read_module(s);
    if (bc_get_u64(s, &at) || (tag == BC_TAG_WASM_BUFFER && bc_get_leb128(s, &len)))
        return JS_EXCEPTION;
    if (js_resize_array(ctx, (void **)&s->sab_tab, sizeof(s->sab_tab[0]), &s->sab_tab_size, s->sab_tab_len + 1))
        return JS_EXCEPTION;
    sh = ctx->rt->wasm != NULL ? jw_shared_find((void *)(uintptr_t)at) : NULL;
    if (sh == NULL)
        return JS_ThrowTypeError(ctx, "no shared WebAssembly.Memory is there");
    if (tag == BC_TAG_WASM_BUFFER) {
        v = len % JW_PAGE != 0 || len > __atomic_load_n(&sh->size, __ATOMIC_ACQUIRE) ? JS_ThrowTypeError(ctx, "invalid array buffer") :
            jw_shared_buffer(ctx, sh, len);
        jw_shared_put(sh);
    } else {
        m = jw_memory_over(ctx, sh);
        if (m == NULL)
            return JS_EXCEPTION;
        v = jw_object(ctx, JS_UNDEFINED, JO_MEMORY, m);
        if (JS_IsException(v))
            jw_memory_put(ctx->rt, m);
    }
    if (JS_IsException(v))
        return v;
    s->sab_tab[s->sab_tab_len++] = (void *)(uintptr_t)at;
    if (BC_add_object_ref(s, v)) {
        JS_FreeValue(ctx, v);
        return JS_EXCEPTION;
    }
    return v;
}

static JSValue js_wasm_memory_buffer(JSContext *ctx, JSValueConst this_val)
{
    JWMemory *m = JS_GetOpaque(this_val, ctx->rt->wasm->cls[JO_MEMORY]);

    if (m == NULL)
        return jw_not_a(ctx, "Memory");
    if (m->sh != NULL) {
        size_t size = jw_memory_size(m);
        JSValue b = m->buffer;

        if (!JS_IsUndefined(b) && (size_t)JS_VALUE_GET_OBJ(b)->u.array_buffer->byte_length == size)
            return js_dup(b);
        m->buffer = JS_UNDEFINED;   /* another thread made the memory larger */
        JS_FreeValue(ctx, b);
        b = jw_shared_buffer(ctx, m->sh, size);
        if (JS_IsException(b))
            return b;
        m->buffer = b;
        return js_dup(b);
    }
    if (JS_IsUndefined(m->buffer)) {
        JSValue b = JS_NewArrayBuffer(ctx, m->base, m->size, 0, jw_buffer_release, m, false);

        if (JS_IsException(b))
            return b;
        m->refs++;
        m->buffer = b;
#if JS_ENABLE_DEBUGGER
        m->object = JS_VALUE_GET_OBJ(this_val);
        if (unlikely(ctx->rt->debug_quiet != NULL))
            js_quiet_late(ctx->rt, JS_VALUE_GET_OBJ(this_val), b);
#endif
    }
    return js_dup(m->buffer);
}

/* A value of `type` from an argument that may be missing. */
static int jw_arg(JSContext *ctx, JWVal type, int argc, JSValueConst *argv, int i, uint64_t *out)
{
    if (i >= argc) {
        if (jw_is_ref(type) && (type & JWR_NONNULL)) {
            JS_ThrowTypeError(ctx, "Argument %d must be specified for a type without null", i);
            return -1;
        }
        *out = jw_top(type) != JWT_EXTERNREF ? 0 : jw_kind(type) == JWT_NOEXTERN ? (uint64_t)JS_NULL : (uint64_t)JS_UNDEFINED;
        return 0;
    }
    return jw_from_js(ctx, type, argv[i], out);
}

static int jw_type_named(JSContext *ctx, JSValueConst v);

static JSValue js_wasm_table_ctor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    JWTable *t;
    JWLimits l;
    uint64_t fill;
    JSValue v;
    int type;

    if (!JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "WebAssembly.Table(): Argument 0 must be a table descriptor");
    v = JS_GetPropertyStr(ctx, argv[0], "element");
    if (JS_IsException(v))
        return v;
    type = jw_type_named(ctx, v);
    JS_FreeValue(ctx, v);
    if (type < 0)
        return JS_EXCEPTION;
    if (type == 0 || !jw_is_ref((JWVal)type))
        return JS_ThrowTypeError(ctx, "WebAssembly.Table(): Descriptor property 'element' must be a WebAssembly reference type");
    if (jw_limits(ctx, argv[0], "WebAssembly.Table()", JW_MAX_TABLE, &l) || jw_arg(ctx, type, argc, argv, 1, &fill))
        return JS_EXCEPTION;
    t = jw_table_new(ctx, type, l.min, l.max, l.has_max, fill);
    if (t == NULL)
        return JS_EXCEPTION;
    t->wide = l.wide;
    v = jw_object(ctx, new_target, JO_TABLE, t);
    if (JS_IsException(v)) {
        uint32_t i;

        for (i = 0; i < t->n; i++)
            JS_FreeValue(ctx, jw_top(t->type) == JWT_EXTERNREF ? (JSValue)t->v[i] : t->hold[i]);
        jw_table_put(ctx->rt, t);
    }
    return v;
}

static JSValue js_wasm_table_length(JSContext *ctx, JSValueConst this_val)
{
    JWTable *t = JS_GetOpaque(this_val, ctx->rt->wasm->cls[JO_TABLE]);

    return t != NULL ? jw_size(ctx, t->wide, t->n) : jw_not_a(ctx, "Table");
}

enum { JWA_GET, JWA_SET, JWA_GROW };

static JSValue js_wasm_table_op(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    JWTable *t = JS_GetOpaque(this_val, ctx->rt->wasm->cls[JO_TABLE]);
    uint32_t i;
    uint64_t v;
    int64_t r;

    if (t == NULL)
        return jw_not_a(ctx, "Table");
    if (jw_to_u32(ctx, argv[0], "WebAssembly.Table: Argument 0", t->wide, &i))
        return JS_EXCEPTION;
    if (magic != JWA_GET && jw_arg(ctx, t->type, argc, argv, 1, &v))
        return JS_EXCEPTION;
    if (magic == JWA_GROW) {
        r = jw_table_grow(ctx->rt, t, i, v);
        if (r < 0)
            return JS_ThrowRangeError(ctx, "WebAssembly.Table.grow(): failed to grow table by %u", i);
        return jw_size(ctx, t->wide, (uint32_t)r);
    }
    if (i >= t->n)
        return JS_ThrowRangeError(ctx, "WebAssembly.Table.%s(): invalid address %u in a table of size %u", magic == JWA_GET ? "get" : "set", i, t->n);
    if (magic == JWA_GET)
        return jw_to_js(ctx, t->type, t->v[i]);
    jw_table_set(ctx->rt, t, i, v);
    return JS_UNDEFINED;
}

/* The type a string names, 0 for any other string, or -1 with an exception. */
static int jw_type_named(JSContext *ctx, JSValueConst v)
{
    static const struct { const char *name; int type; } types[] = {
        { "i32", JWT_I32 }, { "i64", JWT_I64 }, { "f32", JWT_F32 }, { "f64", JWT_F64 },
#if QJS_WASM_SIMD
        { "v128", JWT_V128 },
#endif
        { "externref", JWT_EXTERNREF }, { "anyfunc", JWT_FUNCREF },
#if QJS_WASM_GC
        { "anyref", JWT_ANYREF }, { "eqref", JWT_EQREF }, { "i31ref", JWT_I31REF }, { "structref", JWT_STRUCT }, { "arrayref", JWT_ARRAY },
#endif
    };
    size_t len, i;
    const char *s = JS_ToCStringLen(ctx, &len, v);
    int type = 0;

    if (s == NULL)
        return -1;
    for (i = 0; i < countof(types); i++)
        if (len == strlen(types[i].name) && !memcmp(s, types[i].name, len))
            type = types[i].type;
    JS_FreeCString(ctx, s);
    return type;
}

static JSValue js_wasm_global_ctor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    JSValue v;
    uint64_t x;
    int mut, type;

    if (!JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "WebAssembly.Global(): Argument 0 must be a global descriptor");
    v = JS_GetPropertyStr(ctx, argv[0], "mutable");
    if (JS_IsException(v))
        return v;
    mut = JS_ToBool(ctx, v);
    JS_FreeValue(ctx, v);
    v = JS_GetPropertyStr(ctx, argv[0], "value");
    if (JS_IsException(v))
        return v;
    type = jw_type_named(ctx, v);
    JS_FreeValue(ctx, v);
    if (type < 0)
        return JS_EXCEPTION;
    if (type == 0)
        return JS_ThrowTypeError(ctx, "WebAssembly.Global(): Descriptor property 'value' must be a WebAssembly type");
    if (type == JWT_V128)
        return JS_ThrowTypeError(ctx, "WebAssembly.Global(): JavaScript has no value for a global of type v128");
    /* undefined stands for the default as well, but as an external reference it is a value */
    if (argc > 1 && jw_top(type) != JWT_EXTERNREF && JS_IsUndefined(argv[1]))
        argc = 1;
    if (jw_arg(ctx, type, argc, argv, 1, &x))
        return JS_EXCEPTION;
    return jw_global_object(ctx, new_target, type, mut, x);
}

static JSValue js_wasm_global_get(JSContext *ctx, JSValueConst this_val)
{
    JWGlobal *g = JS_GetOpaque(this_val, ctx->rt->wasm->cls[JO_GLOBAL]);

    return g != NULL ? jw_to_js(ctx, g->type, jw_read(&g->v, g->type)) : jw_not_a(ctx, "Global");
}

static JSValue js_wasm_global_value_of(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc;
    (void)argv;
    return js_wasm_global_get(ctx, this_val);
}

static JSValue js_wasm_global_set(JSContext *ctx, JSValueConst this_val, JSValueConst val)
{
    JWGlobal *g = JS_GetOpaque(this_val, ctx->rt->wasm->cls[JO_GLOBAL]);
    uint64_t v;
    JSValue old;

    if (g == NULL)
        return jw_not_a(ctx, "Global");
    if (!g->mut)
        return JS_ThrowTypeError(ctx, "set WebAssembly.Global.value: Can't set the value of an immutable global.");
    if (jw_from_js(ctx, g->type, val, &v))
        return JS_EXCEPTION;
    old = g->hold;
    g->hold = jw_hold(g->type, v);
    g->v = v;
    jw_drop(ctx->rt, old);
    return JS_UNDEFINED;
}

static JSValue js_wasm_validate(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    uint8_t *p;
    uint32_t n;
    JWModule *m;
    int ok;

    (void)this_val;
    (void)argc;
    if (jw_bytes(ctx, argv[0], &p, &n, "WebAssembly.validate()"))
        return JS_EXCEPTION;
    m = jw_parse(p, n);
    if (m == NULL)
        return JS_ThrowOutOfMemory(ctx);
    ok = jw_prepare(ctx->rt, m, 1);
    if (!ok && jw_no_memory(m))
        ok = -1;
    jw_module_put(ctx->rt, m);
    return ok < 0 ? JS_ThrowOutOfMemory(ctx) : js_bool(ok);
}

enum { JWJ_COMPILE, JWJ_INSTANTIATE, JWJ_STREAMING = 2 /* with one of these */ };

static const char *jw_what(int kind)
{
    static const char *const names[] = { "WebAssembly.compile()", "WebAssembly.instantiate()", "WebAssembly.compileStreaming()",
                                         "WebAssembly.instantiateStreaming()" };
    return names[kind & 3];
}

JS_RARE_BEGIN
/* The result of a promise: a module, { module, instance }, or an instance of the module that was given. */
static JSValue jw_job_result(JSContext *ctx, int kind, JSValueConst src, JSValueConst imports, int js_string, JSValueConst consts)
{
    const char *what = jw_what(kind);
    JWModule *m;
    JSValue mod, inst, o;
    uint8_t *p;
    uint32_t n;

    if (!jw_may_compile(ctx, what) || jw_bytes(ctx, src, &p, &n, what) || (m = jw_module_new(ctx, p, n, what)) == NULL)
        return JS_EXCEPTION;
    kind &= 1;
    mod = jw_set_options(ctx, m, js_string, consts) ? JS_EXCEPTION : jw_object(ctx, JS_UNDEFINED, JO_MODULE, m);
    if (JS_IsException(mod)) {
        jw_module_put(ctx->rt, m);
        return mod;
    }
    if (kind == JWJ_COMPILE)
        return mod;
    inst = jw_instantiate(ctx, m, imports, JS_UNDEFINED);
    if (JS_IsException(inst)) {
        JS_FreeValue(ctx, mod);
        return inst;
    }
    o = JS_NewObject(ctx);
    if (JS_IsException(o)) {
        JS_FreeValue(ctx, mod);
        JS_FreeValue(ctx, inst);
        return o;
    }
    if (jw_put(ctx, o, "module", mod) < 0)
        JS_FreeValue(ctx, inst);
    else if (jw_put(ctx, o, "instance", inst) >= 0)
        return o;
    JS_FreeValue(ctx, o);
    return JS_EXCEPTION;
}

/* argv: resolve, reject, the bytes, the imports, the kind, and what jw_get_options gave */
static JSValue jw_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    JSValue v = jw_job_result(ctx, JS_VALUE_GET_INT(argv[4]), argv[2], argv[3], JS_VALUE_GET_INT(argv[5]), argv[6]), r;
    int bad = JS_IsException(v);

    (void)argc;
    if (bad && JS_IsUncatchableError(ctx->rt->current_exception))
        return v;                   /* the embedder's interrupt: no program handles it */
    if (bad)
        v = JS_GetException(ctx);
    r = JS_Call(ctx, argv[bad], JS_UNDEFINED, 1, vc(&v));
    JS_FreeValue(ctx, v);
    return r;
}

static JSValue js_wasm_async(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    const bool compiles = (magic & 1) == JWJ_COMPILE;
    JSValue funcs[2], promise, src = JS_UNDEFINED, r, consts = JS_UNDEFINED;
    JSValueConst imports = argc > 1 && !compiles ? argv[1] : JS_UNDEFINED, options = argc > 2 - compiles ? argv[2 - compiles] : JS_UNDEFINED, args[7];
    const char *what = jw_what(magic);
    int ok = 0, js_string = 0;

    (void)this_val;
    promise = JS_NewPromiseCapability(ctx, funcs);
    if (JS_IsException(promise))
        return promise;
    if (!compiles && !JS_IsUndefined(imports) && !JS_IsObject(imports)) {
        JS_ThrowTypeError(ctx, "%s: Argument 1 must be an object", what);
    } else if (magic == JWJ_INSTANTIATE && JS_GetOpaque(argv[0], ctx->rt->wasm->cls[JO_MODULE]) != NULL) {
        /* the imports are read before the call returns, and there is nothing to wait for behind that */
        JSValue in = jw_instantiate(ctx, JS_GetOpaque(argv[0], ctx->rt->wasm->cls[JO_MODULE]), imports, JS_UNDEFINED);

        if (JS_IsException(in) && JS_IsUncatchableError(ctx->rt->current_exception)) {
            /* the embedder's interrupt: no program handles it */
            JS_FreeValue(ctx, funcs[0]);
            JS_FreeValue(ctx, funcs[1]);
            JS_FreeValue(ctx, promise);
            return in;
        }
        if (!JS_IsException(in)) {
            r = JS_Call(ctx, funcs[0], JS_UNDEFINED, 1, vc(&in));
            JS_FreeValue(ctx, in);
            JS_FreeValue(ctx, r);
            JS_FreeValue(ctx, funcs[0]);
            JS_FreeValue(ctx, funcs[1]);
            return promise;
        }
    } else {
        uint8_t *p;
        uint32_t n;

        /* what the caller does with the bytes from now on is not seen */
        if (jw_get_options(ctx, options, &js_string, &consts) == 0 && jw_bytes(ctx, argv[0], &p, &n, what) == 0) {
            src = JS_NewArrayBufferCopy(ctx, p, n);
            jw_free(p);
            ok = !JS_IsException(src);
        }
    }
    if (ok) {
        args[0] = funcs[0];
        args[1] = funcs[1];
        args[2] = src;
        args[3] = imports;
        args[4] = js_int32(magic);
        args[5] = js_int32(js_string);
        args[6] = consts;
        ok = JS_EnqueueJob(ctx, jw_job, 7, args) == 0;
    }
    if (!ok) {
        JSValue e = JS_GetException(ctx);

        r = JS_Call(ctx, funcs[1], JS_UNDEFINED, 1, vc(&e));
        JS_FreeValue(ctx, e);
        JS_FreeValue(ctx, r);
    }
    JS_FreeValue(ctx, src);
    JS_FreeValue(ctx, consts);
    JS_FreeValue(ctx, funcs[0]);
    JS_FreeValue(ctx, funcs[1]);
    return promise;
}

#if QJS_EMBED
JSValue JS_WasmFromStream(JSContext *ctx, bool instantiate, JSValueConst bytes, JSValueConst imports, JSValueConst options)
{
    JSValueConst argv[3] = { bytes, instantiate ? imports : options, options };

    if (ctx->rt->wasm == NULL)
        return JS_ThrowTypeError(ctx, "the context has no WebAssembly");
    return js_wasm_async(ctx, JS_UNDEFINED, instantiate ? 3 : 2, argv, JWJ_STREAMING | (instantiate ? JWJ_INSTANTIATE : JWJ_COMPILE));
}
#endif

/* The bytes of a response are there. data: the imports */
static JSValue jw_on_bytes(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    (void)this_val;
    (void)argc;
    return jw_job_result(ctx, magic | JWJ_STREAMING, argv[0], data[0], 0, JS_UNDEFINED);
}

/* Is the type the response came with application/wasm? 1 also when it has no headers to ask. */
static int jw_right_type(JSContext *ctx, JSValueConst response)
{
    JSValue h = JS_GetPropertyStr(ctx, response, "headers"), get, name, v;
    const char *s;
    int ok = 1;

    if (JS_IsException(h) || !JS_IsObject(h)) {
        ok = JS_IsException(h) ? -1 : 1;
        JS_FreeValue(ctx, h);
        return ok;
    }
    get = JS_GetPropertyStr(ctx, h, "get");
    if (JS_IsException(get)) {
        ok = -1;
    } else if (JS_IsFunction(ctx, get)) {
        name = JS_NewString(ctx, "content-type");
        v = JS_IsException(name) ? JS_EXCEPTION : JS_Call(ctx, get, h, 1, vc(&name));
        JS_FreeValue(ctx, name);
        s = JS_IsException(v) ? NULL : JS_ToCString(ctx, v);
        JS_FreeValue(ctx, v);
        if (s == NULL) {
            ok = -1;
        } else {
            static const char type[] = "application/wasm";
            const char *p = s + strspn(s, " \t");
            int i;

            /* without regard to case: Windows has no strncasecmp */
            for (i = 0; type[i] != 0 && (p[i] >= 'A' && p[i] <= 'Z' ? p[i] + 32 : p[i]) == type[i]; i++)
                ;
            ok = type[i] == 0 && p[i + strspn(p + i, " \t")] == 0;
            JS_FreeCString(ctx, s);
        }
    }
    JS_FreeValue(ctx, get);
    JS_FreeValue(ctx, h);
    return ok;
}

/* The response is there. data: the imports */
static JSValue jw_on_response(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    JSValue f, buf, p, then, r;
    int ok;

    (void)this_val;
    (void)argc;
    if (!JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "WebAssembly: Argument 0 must be a Response or a Promise resolving to one");
    ok = jw_right_type(ctx, argv[0]);
    if (ok < 0)
        return JS_EXCEPTION;
    if (!ok)
        return JS_ThrowTypeError(ctx, "WebAssembly: Incorrect response MIME type. Expected 'application/wasm'.");
    f = JS_GetPropertyStr(ctx, argv[0], "ok");
    if (JS_IsException(f))
        return f;
    ok = JS_IsUndefined(f) || JS_ToBool(ctx, f);
    JS_FreeValue(ctx, f);
    if (!ok)
        return JS_ThrowTypeError(ctx, "WebAssembly: HTTP status code is not ok");
    f = JS_GetPropertyStr(ctx, argv[0], "arrayBuffer");
    if (JS_IsException(f))
        return f;
    buf = JS_Call(ctx, f, argv[0], 0, NULL);
    JS_FreeValue(ctx, f);
    if (JS_IsException(buf))
        return buf;
    p = JS_NewSettledPromise(ctx, false, buf);
    JS_FreeValue(ctx, buf);
    if (JS_IsException(p))
        return p;
    then = JS_NewCFunctionData(ctx, jw_on_bytes, 1, magic, 1, data);
    r = JS_IsException(then) ? JS_EXCEPTION : JS_PromiseThen(ctx, p, then, JS_UNDEFINED);
    JS_FreeValue(ctx, then);
    JS_FreeValue(ctx, p);
    return r;
}

static JSValue js_wasm_streaming(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    JSValueConst imports = argc > 1 ? argv[1] : JS_UNDEFINED;
    JSValue p, then, r;

    (void)this_val;
    if (magic == JWJ_INSTANTIATE && !JS_IsUndefined(imports) && !JS_IsObject(imports)) {
        JS_ThrowTypeError(ctx, "WebAssembly.instantiateStreaming(): Argument 1 must be an object");
        then = JS_GetException(ctx);
        p = JS_NewSettledPromise(ctx, true, then);
        JS_FreeValue(ctx, then);
        return p;
    }
    p = JS_NewSettledPromise(ctx, false, argv[0]);
    if (JS_IsException(p))
        return p;
    then = JS_NewCFunctionData(ctx, jw_on_response, 1, magic, 1, &imports);
    r = JS_IsException(then) ? JS_EXCEPTION : JS_PromiseThen(ctx, p, then, JS_UNDEFINED);
    JS_FreeValue(ctx, then);
    JS_FreeValue(ctx, p);
    return r;
}

/* compileStreaming and instantiateStreaming are there as soon as the host has responses. Then the accessor makes place for the function. */
static JSValue js_wasm_get_streaming(JSContext *ctx, JSValueConst this_val, int magic)
{
    static const char *const names[2] = { "compileStreaming", "instantiateStreaming" };
    JSValue v = JS_GetPropertyStr(ctx, ctx->global_obj, "Response");
    int there = JS_IsFunction(ctx, v);

    if (JS_IsException(v))
        return v;
    JS_FreeValue(ctx, v);
    if (!there || !JS_IsObject(this_val))
        return JS_UNDEFINED;
    v = JS_NewCFunctionMagic(ctx, js_wasm_streaming, names[magic], 1, JS_CFUNC_generic_magic, magic);
    if (JS_IsException(v))
        return v;
    if (JS_DefinePropertyValueStr(ctx, this_val, names[magic], js_dup(v), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, v);
        return JS_EXCEPTION;
    }
    return v;
}
JS_RARE_END

/* A list of values from an iterable argument, as an array nobody else has; `n` is its length. */
static JSValue jw_list(JSContext *ctx, JSValueConst v, uint32_t *n)
{
    JSValue a = iterator_to_array(ctx, v);
    int64_t len;

    if (JS_IsException(a))
        return a;
    if (JS_GetLength(ctx, a, &len)) {
        JS_FreeValue(ctx, a);
        return JS_EXCEPTION;
    }
    *n = len > UINT32_MAX ? UINT32_MAX : (uint32_t)len;
    return a;
}

static JSValue js_wasm_tag_ctor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    JSValue v, a;
    JWVal *types;
    uint32_t n, i;
    JWTag *t = NULL;

    (void)argc;
    if (!JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "WebAssembly.Tag(): Argument 0 must be a tag type");
    v = JS_GetPropertyStr(ctx, argv[0], "parameters");
    if (JS_IsException(v))
        return v;
    if (!JS_IsObject(v)) {
        JS_FreeValue(ctx, v);
        return JS_ThrowTypeError(ctx, "WebAssembly.Tag(): Argument 0 must be a tag type with 'parameters'");
    }
    a = jw_list(ctx, v, &n);
    JS_FreeValue(ctx, v);
    if (JS_IsException(a))
        return a;
    if (n > JW_MAX_PARAMS) {
        JS_FreeValue(ctx, a);
        return JS_ThrowTypeError(ctx, "WebAssembly.Tag(): Argument 0 contains too many parameters");
    }
    types = js_malloc(ctx, (n + 1) * sizeof(*types));
    for (i = 0; types != NULL && i < n; i++) {
        int type;

        v = JS_GetPropertyUint32(ctx, a, i);
        type = JS_IsException(v) ? -1 : jw_type_named(ctx, v);
        JS_FreeValue(ctx, v);
        if (type <= 0) {
            if (type == 0)
                JS_ThrowTypeError(ctx, "WebAssembly.Tag(): Argument 0 parameter type at index #%u must be a value type", i);
            break;
        }
        types[i] = (JWVal)type;
    }
    if (types != NULL && i == n)
        t = jw_tag_of(ctx, types, n);
    js_free(ctx, types);
    JS_FreeValue(ctx, a);
    if (t == NULL)
        return JS_EXCEPTION;
    v = jw_object(ctx, new_target, JO_TAG, t);
    if (JS_IsException(v))
        jw_tag_put(ctx->rt, t);
    else
        t->link = JS_VALUE_GET_PTR(v);
    return v;
}

static JSValue js_wasm_exception_ctor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    JWTag *t = JS_GetOpaque(argv[0], ctx->rt->wasm->cls[JO_TAG]);
    JSValue a, v, ret = JS_EXCEPTION;
    uint32_t n, i;
    uint64_t *w;
    int trace = 0;

    if (t == NULL)
        return JS_ThrowTypeError(ctx, "WebAssembly.Exception(): Argument 0 must be a WebAssembly tag");
    if (t == ctx->rt->wasm->jstag)
        return JS_ThrowTypeError(ctx, "WebAssembly.Exception(): Argument 0 cannot be WebAssembly.JSTag");
    if (argc < 2 || !JS_IsObject(argv[1]))
        return JS_ThrowTypeError(ctx, "WebAssembly.Exception(): Argument 1 must be iterable");
    if (argc > 2 && JS_IsObject(argv[2])) {
        v = JS_GetPropertyStr(ctx, argv[2], "traceStack");
        if (JS_IsException(v))
            return v;
        trace = JS_ToBool(ctx, v);
        JS_FreeValue(ctx, v);
    }
    a = jw_list(ctx, argv[1], &n);
    if (JS_IsException(a))
        return a;
    if (n != t->np) {
        JS_FreeValue(ctx, a);
        return JS_ThrowTypeError(ctx, "WebAssembly.Exception(): Number of exception values does not match signature length");
    }
    /* converting may run anything, which has the tag's object */
    t->refs++;
    w = js_malloc(ctx, (n + 1) * sizeof(*w));
    for (i = 0; w != NULL && i < n; i++) {
        int bad;

        v = JS_GetPropertyUint32(ctx, a, i);
        bad = JS_IsException(v) || jw_from_js(ctx, t->v[i], v, &w[i]);
        JS_FreeValue(ctx, v);       /* the list has it */
        if (bad)
            break;
    }
    if (w != NULL && i == n)
        ret = jw_exn_new(ctx, t, w, 1, new_target);
    if (trace && !JS_IsException(ret))
        build_backtrace(ctx, ret, JS_UNDEFINED, NULL, 0, 0, 0);
    js_free(ctx, w);
    jw_tag_put(ctx->rt, t);
    JS_FreeValue(ctx, a);
    return ret;
}

static JSValue js_wasm_exception_is(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JWExn *x = JS_GetOpaque(this_val, ctx->rt->wasm->cls[JO_EXCEPTION]);
    JWTag *t = JS_GetOpaque(argv[0], ctx->rt->wasm->cls[JO_TAG]);

    (void)argc;
    if (x == NULL)
        return jw_not_a(ctx, "Exception");
    if (t == NULL)
        return JS_ThrowTypeError(ctx, "WebAssembly.Exception.is(): Argument 0 must be a WebAssembly tag");
    return js_bool(x->tag == t);
}

static JSValue js_wasm_exception_get_arg(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JWExn *x = JS_GetOpaque(this_val, ctx->rt->wasm->cls[JO_EXCEPTION]);
    JWTag *t = JS_GetOpaque(argv[0], ctx->rt->wasm->cls[JO_TAG]);
    uint32_t i, k, at;

    (void)argc;
    if (x == NULL)
        return jw_not_a(ctx, "Exception");
    if (t == NULL)
        return JS_ThrowTypeError(ctx, "WebAssembly.Exception.getArg(): Argument 0 must be a WebAssembly tag");
    if (jw_to_u32(ctx, argv[1], "WebAssembly.Exception.getArg(): Argument 1", 0, &i))
        return JS_EXCEPTION;
    if (x->tag != t)
        return JS_ThrowTypeError(ctx, "WebAssembly.Exception.getArg(): First argument does not match the exception tag");
    if (i >= t->np)
        return JS_ThrowRangeError(ctx, "WebAssembly.Exception.getArg(): Index must be convertible to a valid number");
    for (k = at = 0; k < i; k++)
        at += 1 + (t->v[k] == JWT_V128);
    return jw_to_js(ctx, t->v[i], x->v[at]);
}

static const JSCFunctionListEntry js_wasm_funcs[] = {
    JS_CFUNC_DEF2("validate", 1, js_wasm_validate, JS_PROP_C_W_E),
    { "compile", JS_PROP_C_W_E, JS_DEF_CFUNC, JWJ_COMPILE, { .func = { 1, JS_CFUNC_generic_magic, { .generic_magic = js_wasm_async } } } },
    { "instantiate", JS_PROP_C_W_E, JS_DEF_CFUNC, JWJ_INSTANTIATE, { .func = { 1, JS_CFUNC_generic_magic, { .generic_magic = js_wasm_async } } } },
    JS_CGETSET_MAGIC_DEF("compileStreaming", js_wasm_get_streaming, NULL, JWJ_COMPILE),
    JS_CGETSET_MAGIC_DEF("instantiateStreaming", js_wasm_get_streaming, NULL, JWJ_INSTANTIATE),
    JS_PROP_STRING_DEF("[Symbol.toStringTag]", "WebAssembly", JS_PROP_CONFIGURABLE),
};
static const JSCFunctionListEntry js_wasm_module_funcs[] = {
    { "exports", JS_PROP_C_W_E, JS_DEF_CFUNC, JWL_EXPORTS, { .func = { 1, JS_CFUNC_generic_magic, { .generic_magic = js_wasm_module_list } } } },
    { "imports", JS_PROP_C_W_E, JS_DEF_CFUNC, JWL_IMPORTS, { .func = { 1, JS_CFUNC_generic_magic, { .generic_magic = js_wasm_module_list } } } },
    { "customSections", JS_PROP_C_W_E, JS_DEF_CFUNC, JWL_CUSTOM, { .func = { 2, JS_CFUNC_generic_magic, { .generic_magic = js_wasm_module_list } } } },
};
static const JSCFunctionListEntry js_wasm_module_proto[] = {
    JS_PROP_STRING_DEF("[Symbol.toStringTag]", "WebAssembly.Module", JS_PROP_CONFIGURABLE),
};
static const JSCFunctionListEntry js_wasm_instance_proto[] = {
    JS_CGETSET_DEF2("exports", js_wasm_instance_exports, NULL, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
    JS_PROP_STRING_DEF("[Symbol.toStringTag]", "WebAssembly.Instance", JS_PROP_CONFIGURABLE),
};
static const JSCFunctionListEntry js_wasm_memory_proto[] = {
    JS_CFUNC_DEF2("grow", 1, js_wasm_memory_grow, JS_PROP_C_W_E),
    JS_CGETSET_DEF2("buffer", js_wasm_memory_buffer, NULL, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
    JS_PROP_STRING_DEF("[Symbol.toStringTag]", "WebAssembly.Memory", JS_PROP_CONFIGURABLE),
};
static const JSCFunctionListEntry js_wasm_table_proto[] = {
    { "get", JS_PROP_C_W_E, JS_DEF_CFUNC, JWA_GET, { .func = { 1, JS_CFUNC_generic_magic, { .generic_magic = js_wasm_table_op } } } },
    { "set", JS_PROP_C_W_E, JS_DEF_CFUNC, JWA_SET, { .func = { 1, JS_CFUNC_generic_magic, { .generic_magic = js_wasm_table_op } } } },
    { "grow", JS_PROP_C_W_E, JS_DEF_CFUNC, JWA_GROW, { .func = { 1, JS_CFUNC_generic_magic, { .generic_magic = js_wasm_table_op } } } },
    JS_CGETSET_DEF2("length", js_wasm_table_length, NULL, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
    JS_PROP_STRING_DEF("[Symbol.toStringTag]", "WebAssembly.Table", JS_PROP_CONFIGURABLE),
};
static const JSCFunctionListEntry js_wasm_global_proto[] = {
    JS_CGETSET_DEF2("value", js_wasm_global_get, js_wasm_global_set, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
    JS_CFUNC_DEF2("valueOf", 0, js_wasm_global_value_of, JS_PROP_C_W_E),
    JS_PROP_STRING_DEF("[Symbol.toStringTag]", "WebAssembly.Global", JS_PROP_CONFIGURABLE),
};

static const JSCFunctionListEntry js_wasm_tag_proto[] = {
    JS_PROP_STRING_DEF("[Symbol.toStringTag]", "WebAssembly.Tag", JS_PROP_CONFIGURABLE),
};
static const JSCFunctionListEntry js_wasm_exception_proto[] = {
    JS_CFUNC_DEF2("is", 1, js_wasm_exception_is, JS_PROP_C_W_E),
    JS_CFUNC_DEF2("getArg", 2, js_wasm_exception_get_arg, JS_PROP_C_W_E),
    JS_PROP_STRING_DEF("[Symbol.toStringTag]", "WebAssembly.Exception", JS_PROP_CONFIGURABLE),
};

/* The runtime's part, made with its first context. */
/* Make the store and register its classes, or those that are missing because memory ran out the last time. */
static int jw_store_new(JSRuntime *rt)
{
    static const JSClassDef defs[JO_COUNT] = {
        [JO_MODULE] = { "WebAssembly.Module", .finalizer = js_wasm_module_finalizer },
        [JO_INSTANCE] = { "WebAssembly.Instance", .finalizer = js_wasm_instance_finalizer, .gc_mark = js_wasm_instance_mark },
        [JO_MEMORY] = { "WebAssembly.Memory", .finalizer = js_wasm_memory_finalizer, .gc_mark = js_wasm_memory_mark },
        [JO_TABLE] = { "WebAssembly.Table", .finalizer = js_wasm_table_finalizer, .gc_mark = js_wasm_table_mark },
        [JO_GLOBAL] = { "WebAssembly.Global", .finalizer = js_wasm_global_finalizer, .gc_mark = js_wasm_global_mark },
        [JO_TAG] = { "WebAssembly.Tag", .finalizer = js_wasm_tag_finalizer },
        [JO_EXCEPTION] = { "WebAssembly.Exception", .finalizer = js_wasm_exception_finalizer, .gc_mark = js_wasm_exception_mark },
#if QJS_WASM_GC
        [JO_OBJECT] = { "Object", .finalizer = js_wasm_object_finalizer, .gc_mark = js_wasm_object_mark, .exotic = &js_wasm_object_methods },
#else
        [JO_OBJECT] = { "Object" },
#endif
        [JO_FUNC] = { "Function", .finalizer = js_wasm_func_finalizer, .gc_mark = js_wasm_func_mark, .call = js_wasm_func_call },
        /* no object has these: they are the places of the prototypes of the errors in each context */
        [JO_COMPILE_ERROR] = { "CompileError" },
        [JO_LINK_ERROR] = { "LinkError" },
        [JO_RUNTIME_ERROR] = { "RuntimeError" },
    };
    JWStore *st = rt->wasm;
    int i;

    if (st != NULL)
        goto classes;
    st = js_mallocz_rt(rt, sizeof(*st));
    if (st == NULL)
        return -1;
    st->results = js_mallocz_rt(rt, 2 * JW_MAX_RESULTS * sizeof(*st->results));
    if (st->results == NULL) {
        js_free_rt(rt, st);
        return -1;
    }
    st->limkeep = JW_KEEP_MIN;
    st->gc_mems = 32;
    st->host = js_jit_host(rt);
    st->cache_dir = -1;
#if QJS_EMBED
    st->cls[JO_MEMORY] = JS_CLASS_WASM_MEMORY;
#endif
    init_list_head(&st->owners);
    rt->wasm = st;                  /* js_wasm_free takes it away, also when a class is missing */
#if JW_TEST_ENV && JW_COMPILER
    if (js_env("QJS_WASM_CACHE") != NULL)
        JS_SetWasmCacheDir(rt, js_env("QJS_WASM_CACHE"));
#endif
classes:
    for (i = 0; i < JO_COUNT; i++) {
        JS_NewClassID(rt, &st->cls[i]);
        if (!JS_IsRegisteredClass(rt, st->cls[i]) && JS_NewClass(rt, st->cls[i], &defs[i]) < 0)
            return -1;
    }
    return 0;
}

#if QJS_EMBED
/* What JS_GetKind says of an object of one of these classes */
static QJSKind js_wasm_kind(JSRuntime *rt, unsigned class_id)
{
    const JWStore *st = rt->wasm;

    if (st == NULL)
        return QJS_KIND_OBJECT;
    return class_id == st->cls[JO_MODULE] ? QJS_KIND_WASM_MODULE : class_id == st->cls[JO_INSTANCE] ? QJS_KIND_WASM_INSTANCE :
        class_id == st->cls[JO_MEMORY] ? QJS_KIND_WASM_MEMORY : QJS_KIND_OBJECT;
}
#endif

/* The runtime goes away; it has no objects any more. */
static void js_wasm_free(JSRuntime *rt)
{
    JWStore *st = rt->wasm;
    uint32_t i;

    if (st == NULL)
        return;
    rt->wasm = NULL;
#if JW_COMPILER
    if (st->code != NULL) {
#if QJS_WASM_GUARD
        uintptr_t lo, hi;

        js_jit_mem_span(st->code, &lo, &hi);
        jw_span_remove(lo);
#endif
        js_jit_mem_free_all(st->code);
    }
#if !defined(_WIN32)
    if (st->cache_dir >= 0)
        close(st->cache_dir);
#endif
#endif
    for (i = 0; i < st->nsigs; i++)
        jw_free(st->sigs[i]);
    jw_free(st->sigs);
#if JS_ENABLE_DEBUGGER
    jw_free(st->found);
#endif
    jw_groups_free(&st->groups);
    js_free_rt(rt, st->wraps);
    js_free_rt(rt, st->keep);
    js_free_rt(rt, st->results);
    js_free_rt(rt, st->jstag);
    jw_free(st->frames);
    js_free_rt(rt, st);
    jw_memory_of(NULL);
}

int JS_SetWasmMemoryFunctions(JSRuntime *rt, const JSWasmMemoryFunctions *f)
{
    if (QJS_WASM_GUARD || (rt->wasm != NULL && rt->wasm->nmems != 0))
        return -1;
    rt->wasm_memory = f != NULL ? *f : (JSWasmMemoryFunctions){ 0 };
    return 0;
}

#if !JW_COMPILER
/* Nothing is compiled here, so there is nothing to keep. */
int JS_SetWasmCacheDir(JSRuntime *rt, const char *dir) { (void)rt; (void)dir; return -1; }
int JS_SetWasmCache(JSRuntime *rt, const JSWasmCache *cache) { (void)rt; (void)cache; return -1; }
#endif

JS_RARE_BEGIN
/* %AbstractModuleSource%, which WebAssembly.Module extends */
static JSValue js_wasm_module_source(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    (void)argc;
    (void)argv;
    return JS_ThrowTypeError(ctx, "AbstractModuleSource is not a constructor");
}

static JSValue js_wasm_module_source_tag(JSContext *ctx, JSValueConst this_val)
{
    return JS_GetOpaque(this_val, ctx->rt->wasm->cls[JO_MODULE]) != NULL ? JS_NewString(ctx, "WebAssembly.Module") : JS_UNDEFINED;
}

static const JSCFunctionListEntry js_wasm_module_source_proto[] = {
    JS_CGETSET_DEF("[Symbol.toStringTag]", js_wasm_module_source_tag, NULL),
};

static JSValue jw_module_source(JSContext *ctx)
{
    JSValue f = JS_NewCFunction2(ctx, js_wasm_module_source, "AbstractModuleSource", 0, JS_CFUNC_constructor_or_func, 0), proto = JS_NewObject(ctx);

    if (JS_IsException(f) || JS_IsException(proto) || JS_SetPropertyFunctionList(ctx, proto, js_wasm_module_source_proto, 1) ||
        JS_DefinePropertyValueStr(ctx, proto, "constructor", js_dup(f), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, proto);
        JS_FreeValue(ctx, f);
        return JS_EXCEPTION;
    }
    if (JS_DefinePropertyValueStr(ctx, f, "prototype", proto, 0) < 0) {
        JS_FreeValue(ctx, f);
        return JS_EXCEPTION;
    }
    return f;
}

int JS_AddIntrinsicWebAssembly(JSContext *ctx)
{
    static const struct {
        const char *name;
        JSCFunction *ctor;
        const JSCFunctionListEntry *stat, *proto;
        int nstat, nproto;
    } classes[JO_FUNC] = {
        [JO_MODULE] = { "Module", js_wasm_module_ctor, js_wasm_module_funcs, js_wasm_module_proto,
                        countof(js_wasm_module_funcs), countof(js_wasm_module_proto) },
        [JO_INSTANCE] = { "Instance", js_wasm_instance_ctor, NULL, js_wasm_instance_proto, 0, countof(js_wasm_instance_proto) },
        [JO_MEMORY] = { "Memory", js_wasm_memory_ctor, NULL, js_wasm_memory_proto, 0, countof(js_wasm_memory_proto) },
        [JO_TABLE] = { "Table", js_wasm_table_ctor, NULL, js_wasm_table_proto, 0, countof(js_wasm_table_proto) },
        [JO_GLOBAL] = { "Global", js_wasm_global_ctor, NULL, js_wasm_global_proto, 0, countof(js_wasm_global_proto) },
        [JO_TAG] = { "Tag", js_wasm_tag_ctor, NULL, js_wasm_tag_proto, 0, countof(js_wasm_tag_proto) },
        [JO_EXCEPTION] = { "Exception", js_wasm_exception_ctor, NULL, js_wasm_exception_proto, 0, countof(js_wasm_exception_proto) },
    };
    static const struct { const char *name; JSCFunctionListEntry proto[2]; } errors[3] = {
#define E(n) { n, { JS_PROP_STRING_DEF("name", n, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE), \
                    JS_PROP_STRING_DEF("message", "", JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) } }
        E("CompileError"), E("LinkError"), E("RuntimeError"),
#undef E
    };
    JSCFunctionType ft = { .constructor_magic = js_error_constructor };
    JSRuntime *rt = ctx->rt;
    JSValue ns, v;
    int i;

    if ((rt->wasm == NULL || !JS_IsRegisteredClass(rt, rt->wasm->cls[JO_COUNT - 1])) && jw_store_new(rt))
        return -1;
    js_once(&js_atomics_once, js__atomics_init);        /* a context without typed arrays can wait, too */
    ns = JS_NewObject(ctx);
    if (JS_IsException(ns))
        return -1;
    if (JS_SetPropertyFunctionList(ctx, ns, js_wasm_funcs, countof(js_wasm_funcs)))
        goto fail;
    for (i = 0; i < JO_FUNC; i++) {
        JSValue parent = i == JO_MODULE ? jw_module_source(ctx) : JS_UNDEFINED;

        if (JS_IsException(parent))
            goto fail;
        v = JS_NewCConstructor(ctx, (int)rt->wasm->cls[i], classes[i].name, classes[i].ctor, 1 + (i == JO_EXCEPTION), JS_CFUNC_constructor, 0, parent,
                               classes[i].stat, classes[i].nstat, classes[i].proto, classes[i].nproto, JS_NEW_CTOR_NO_GLOBAL);
        JS_FreeValue(ctx, parent);
        if (JS_IsException(v) ||
            JS_DefinePropertyValueStr(ctx, ns, classes[i].name, v, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
            goto fail;
    }
    for (i = 0; i < 3; i++) {
        v = JS_NewCConstructor(ctx, (int)rt->wasm->cls[JO_COMPILE_ERROR + i], errors[i].name, ft.constructor, 1,
                               JS_CFUNC_constructor_or_func_magic, -1, ctx->error_ctor, NULL, 0, errors[i].proto, 2, JS_NEW_CTOR_NO_GLOBAL);
        if (JS_IsException(v) ||
            JS_DefinePropertyValueStr(ctx, ns, errors[i].name, v, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
            goto fail;
    }
    if (rt->wasm->jstag == NULL && (rt->wasm->jstag = jw_tag_of(ctx, &(JWVal){ JWT_EXTERNREF }, 1)) == NULL)
        goto fail;
    v = jw_tag_object(ctx, rt->wasm->jstag);
    if (JS_IsException(v) || JS_DefinePropertyValueStr(ctx, ns, "JSTag", v, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
        goto fail;
    return JS_DefinePropertyValueStr(ctx, ctx->global_obj, "WebAssembly", ns, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0 ? -1 : 0;
fail:
    JS_FreeValue(ctx, ns);
    return -1;
}
JS_RARE_END

#include "quickjs-wasm-debug.inc"
