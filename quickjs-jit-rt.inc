/*
 * JIT for the register VM: the engine's side.
 *
 * Included at the end of quickjs.c, so it sees every struct. The optimizer does not: it is given a snapshot of what it needs
 * (quickjs-jit-snap.inc) and may run on another thread.
 *
 * A function moves through these states. Its first ticks (a loop's back edge or a call that was due for a poll) start the profiler, a
 * handler table that records operand kinds before each instruction runs. When nothing new is seen for a while the function is compiled,
 * from its start or from the loop it is in. A failed assumption leaves the code for the interpreter at the same instruction; when that
 * happens too often the code is thrown away, and the function is profiled and compiled again.
 *
 *   state, frames, exits, entries      this file
 *   what compiled code calls           quickjs-jit-help.inc
 *   the profiler                       quickjs-jit-prof.inc
 *   snapshots, compiling, installing   quickjs-jit-snap.inc
 *   machine code without optimization  quickjs-jit-base.inc
 */
#if defined(_WIN32)
#include "quickjs-jit-win.h"
#else
#include <pthread.h>
#endif
/* Messages for the developer: a program that ships has none. */
#define JIT_SAY(...) do { if (QJS_ENV_VARS) fprintf(stderr, __VA_ARGS__); } while (0)
#include "quickjs-jit-ir.h"
#include "quickjs-jit-rx.h"
#if QJS_JIT_AHEAD
/* there is no memory for code: what would be written into it is not used */
#define js_jit_mem_new(limit, at, host) NULL
#define js_jit_mem_free_all(m) ((void)0)
#define js_jit_mem_alloc(m, size, region) NULL
#define js_jit_mem_free(m, p, size) ((void)0)
#define js_jit_mem_used(m) ((size_t)0)
#define js_jit_mem_set_limit(m, limit) ((void)0)
#define js_jit_mem_begin(m, p, size) (-1)
#define js_jit_mem_end(m) ((void)0)
#define js_jit_link_call(m, at, to) (-1)
#define js_jit_link_jump(m, at, to) (-1)
#define js_jit_link_helper(m, at, to, tail) (-1)
#define jj_compile(in, out) 0
#define jj_shared(a, lay, key, plen) NULL    /* code of a program has its shared routines beside it */
#define jj_rx_compile(a, bc, len, width, link, out) 0
#endif

/* Polls come this often, in back edges and calls; the embedder's interrupt handler is asked at every fifth. */
#define JIT_TICK            2000
#define JIT_WATCH           5000    /* instructions of the interpreter after compiled code was left that look for a loop with code */
#define JIT_LEARN_SHAPES 4       /* so often a function is compiled anew for shapes it had not met */
#define JIT_BACKS           8       /* so many turns of a loop without code there: it gets some */
#define JIT_POLLS           5
#define JIT_SITE_EXITS      10      /* exits at one place, and in all, after which code is thrown away */
#define JIT_CODE_EXITS      50
#define JIT_LOOP_EXITS      10      /* what an exit counts more when a loop goes on without that code */
#ifndef JIT_EXIT_BYTES
#define JIT_EXIT_BYTES 100
#endif
#define JIT_COLDS 4                 /* code thrown away at places never seen that count like one assumption that did not hold */
#define JIT_BASE_WORK       150000  /* bytes of register code begun by calls, after which a function in baseline code is hot whether or not a poll met it */
#define JIT_EARLY_POLLS     24      /* polls after which code made too early is made again, */
#define JIT_MAX_EARLY       3       /* and how often */
#define JIT_OLD_POLLS       200     /* so long a frame may stay in it when there is better code */
#define JIT_LITS            64      /* regexp literals whose object is shared */
#define JIT_SELF_ASYNC      13      /* SELF_ASYNC in JSJit.selfs */
#define JIT_SELF_EXITS      40      /* exits in them before a function calls the builtins instead */
#define JIT_MAX_SELFS       8       /* times the JS versions of array builtins are made, each time for another realm */
#define JIT_WARY            7       /* after so many times nothing is left out because it never ran */
#define JIT_FORCE           6       /* and after so many every exit that counts ends the assumption it stands for, whatever is known */
#define JIT_MAX_INVAL       60      /* times a function's code may be thrown away for its own exits */
#define JIT_MAX_BREAK       40      /* ... and because something it relied on changed */
#define JIT_MAX_FAILED      8       /* loops of one function that were not compiled */
#define JIT_WAIT_BYTES      3000    /* so many bytes of code take about as long to make as a poll is apart from the next, */
#define JIT_WAIT_MAX        64      /* polls a function waits for its code at most, */
#define JIT_WAIT_FREE       8       /* and those of its form that do not wait after one that was still hot then */
#define JIT_JOBS            12      /* compiles waiting or running: with a profile, */
#define JIT_JOBS_ALONE      8       /* and without one */
#define JIT_CPUS            4       /* with so many processors a second thread compiles too */
#define JIT_IDLE_POLLS      2000    /* polls without a compile after which the memory for compiling is given back */
#define JIT_SPEED_TICK      250     /* the distance of polls while functions a profile knows are being compiled, or recorded */
#define JIT_LEVELS          (JJ_INL_DEPTH + 2)
#define JIT_MEM_LIMIT       ((size_t)48 << 20)

/* Values and shapes something keeps alive. */
typedef struct JSJitRefs {
    JSValue *v;
    JSShape **sh;
    uint32_t nv, cv, nsh, csh;
    JSAtom *ga;                     /* names of the globals it uses; no counts: a global that goes away ends the code first */
    uint32_t nga, cga;
    JSAtom *gk;                     /* ... and of those whose values are in the code */
    uint32_t ngk, cgk;
    uint8_t *made;                  /* a bit for each of the first `nmade` of `sh`: the code makes objects with it */
    uint32_t nmade;
} JSJitRefs;

/* Compiled code. The arrays are the compiler's output, in one block. */
typedef struct JSJitCode {
    struct list_head link;          /* in JSJit.codes while it may be entered, in JSJit.dead until it is freed */
    struct JSJitCode *next;         /* of the same function */
    JSFunctionBytecode *b;
    uint8_t *code;                  /* NULL until it is installed */
    uint32_t len, pc;               /* the bytecode address it is entered at */
    uint8_t framed;                 /* runs on an interpreter's frame */
    uint8_t dead, uses;
    uint8_t late;                   /* it is from a file, and some of what it knows did not exist yet when it was put in place */
    uint16_t pins;                  /* C frames that will return into it */
    uint32_t nexit;                 /* weighted exits taken */
    uint32_t log_no;                /* its number in the log */
    uint32_t died;                  /* JSJit.ncollect when it was killed */
    uint32_t born;                  /* JSJit.ntaught when its compile started */
    uint8_t early;                  /* JIT_EARLY: made while a function it could have built in was still being watched for the first time; what became of it: */
    uint8_t polls;                  /* that came while it ran, if so */
    uint8_t args;                   /* what jit_reads_args says of `b`: 1 yes, 2 no, 0 when it was not asked yet */
    uint8_t mapped;                 /* the code, its table and most of what follows are in a mapped file */
    uint64_t *table;                /* its link table, if it has one */
    uint32_t ninstr;                /* bytes of code without the table, so the same however it came here */
    void *block;
    JSJitExit *exits;
    JSJitSite *sites;
    uint32_t *maps, *words;
    uint8_t *snaps;                 /* packed: jit_snap */
    uint32_t *snap_at;              /* where every JIT_SNAP_RUN-th of them starts */
    JSJitVObj *vobjs;
    uint64_t *consts;
    JSJitPatch *patches;
    uint32_t nexits, nsites, npatches, nvobjs, exits_at, frame_size;
    int32_t save_at;                /* the frame's save area, from the frame pointer */
    JSFunctionBytecode **fns;       /* the functions snapshots name by number */
    uint32_t nfns;
    JSJitRefs refs;                 /* `sh` is indexed like the snapshot's shapes */
    struct JSJitJob *job;           /* being compiled */
} JSJitCode;

/* What a call, or the read of a property that is not a plain value, was seen to do. */
typedef struct JSJitTarget { JSFunctionBytecode *bc, *extra; JSObject *fobj; uint8_t many, own; } JSJitTarget;
typedef struct JSJitCall { uint32_t pc; uint8_t n, list; JSJitTarget t[JC_WAYS]; } JSJitCall;     /* n: JC_MANY when there were more */
/* The pc of the function that `call`, `apply` or Reflect.apply was given at `pc`: noted like the target of a call of its own. JSJitCall.list: one more than
   the elements of the array its arguments came in; 0: none was seen, 255: not always so many. */
#define JIT_GIVEN_AT(pc) ((uint32_t)(pc) | 0x80000000u)
/* A read the inline cache cannot hold; a site has one for each shape. No holder: absent; no shape: of a string; `value` 1: `getter` is what is
   found, a method so far up the prototype chain that the cache does not reach it, or of a shape more than it holds; 2: such a shape has the
   property itself. */
/* value: 0 a getter, 1 a method far up the chain, 2 an own value, 3 a function of the engine that one object, `holder`, has itself, 4 a getter that
   it has itself, where its shape is its own and may change in place */
/* put: a store, and `getter` is the setter it calls */
typedef struct JSJitGet { uint32_t site; uint8_t many, value, own, put; JSAtom atom; JSShape *shape; JSObject *holder, *getter; } JSJitGet;
#define JIT_GET_WAYS 4
#define JIT_GETTER_WAYS 12          /* as many when all of them lead to one getter */
#define JIT_CHAIN 16                /* prototypes looked at */

/* An access without an inline cache: a private member, or the definition of a property. n: 0 when there were too many shapes. */
typedef struct JSJitAcc {
    uint32_t pc;
    uint8_t kind, n, many;
    JSValue key;                    /* the private name; the function, of a brand check or `instanceof`; or undefined */
    struct { JSShape *sh, *to; uint32_t off; uint16_t epoch; } w[4];    /* epoch: ic_put_epoch when `to` was right */
} JSJitAcc;
/* The last is a store with an inline cache, which holds one shape only; its place is JIT_STORE_AT(site). */
enum { ACC_GET, ACC_PUT, ACC_DEFINE, ACC_BRAND, ACC_MARK, ACC_STORE, ACC_INSTOF, ACC_COPY, ACC_ASSIGN };
#define JIT_STORE_AT(site) ((uint32_t)(site) | 0x80000000u)
#define JIT_SUPER_AT(pc) ((uint32_t)(pc) | 0x80000000u)     /* in JSJitGet.site: `super.name`, which has no cache */
#define JIT_KEY_AT(pc) ((uint32_t)(pc) | 0xc0000000u)       /* the same: `o[key]` with the key of the JSJitAcc at `pc`, for what `o` inherits or has no value for */

enum { JIT_COLD, JIT_PROF, JIT_READY, JIT_REFUSED };
/* JSJitCode.early. AGAIN: it runs until the code that is being made for the same place is there. OLD: that is there, and who is still in this one may finish. */
enum { JIT_EARLY = 1, JIT_AGAIN, JIT_OLD };
#define JIT_IS_PROF(state) (!QJS_JIT_AHEAD && (state) == JIT_PROF)    /* nothing is watched when nothing will be compiled */
enum { JIT_LATE = 8, JIT_TEACH = 300, JIT_TEACHERS = 6, JIT_ONLY_EXITS = 2000 };

typedef struct JSJitFn {
    struct list_head link;
    JSFunctionBytecode *b;
    uint8_t state, sup;             /* sup: what jj_supported said, 3 before it was asked */
    uint8_t bare;                   /* sup is 2, but code from the function's start needs no frame */
    uint8_t wants_nt;               /* it asks for new.target */
    uint8_t ctor;                   /* a class constructor */
    uint8_t in_loop;                /* the last tick came from a back edge */
    uint8_t njobs;
    uint8_t ninval, nbreak, nfailed;
    uint8_t selfbits;               /* what does not hold in the JS versions of builtins compiled into it: 1 a check moved out of the loop, 2 the
                                       range test before it, 4 the loop's other tests (JX_LOOP, JX_LOOP2), 8 what they are used on at all */
    uint8_t nselfs;                 /* exits in them for another reason */
    uint8_t cold_ran;               /* for the file: a run came to places that the training has no count of */
    uint32_t ways;                  /* the shapes and functions its instructions met in the run the profile is from */
    uint8_t made, nloop;            /* it was compiled in this run: 1 from its start; loops entered on their own: */
    uint32_t loop[8];
    uint16_t *ltypes[8];            /* what the frame held then */
    uint8_t nlate;                  /* times it was watched once more for a loop it had not come to before */
    uint8_t nearly;                 /* code made again because it was early */
    uint8_t met_loop;               /* calls met in a loop that had code while the start had none (it wraps around) */
    uint8_t watched;                /* its runs were recorded; else `fb`, if there is one, only holds what code it was built into ran into */
    uint8_t ncold;                  /* code thrown away because it reached a place for the first time */
    uint8_t seeded;                 /* its feedback came from a profile, which says: */
    uint8_t own_loop;               /* a loop of it was entered on its own */
    uint8_t mixed;                  /* it met several shapes or functions at one place */
    uint8_t waits;                  /* it is in JSJit.want */
    uint16_t ta_len;                /* the typed array classes, from the first one, whose length it reads */
    uint8_t stars;                  /* a generator: 1, it has no `yield*`; 2, it has */
    struct list_head wlink;
    uint8_t no_entry;               /* the optimizer gave up on the whole function */
    uint8_t base_tried;
    uint8_t nback;                  /* loops gone round in the interpreter after compiled code was left */
    uint32_t failed[JIT_MAX_FAILED];/* loops it gave up on */
    uint32_t ticks;
    uint32_t taught;                /* JSJit.ntaught when fb2 last grew */
    uint32_t widened;               /* ... when a site's arrays of ints last became arrays of doubles */
    uint32_t seen, quiet, budget;   /* instructions profiled, since the last news, and at most */
    uint32_t nins;
    uint32_t *cnt;                  /* for a file: how often each block ran, by its first instruction; ~0 elsewhere (JJFn.cnt) */
    double weight, inside;          /* of all of them; of those in the copies built into other functions */
    uint8_t wait;                   /* polls that see it before it is compiled (jit_wait) */
    uint32_t code_made;             /* bytes, with those thrown away */
    uint8_t dropped;                /* its code was not used by an earlier run and is left out: 1, 2 for the one with a frame */
    uint8_t *fb, *fb2;              /* the feedback; reasons that led to an exit in code already thrown away */
    JSJitCall *calls;
    uint32_t ncalls, ccalls;
    JSJitGet *gets;
    uint32_t ngets, cgets;
    JSJitAcc *accs;
    uint32_t naccs, caccs;
#if QJS_FIELD4
    uint32_t wide_at;               /* wide_epoch when the shapes noted here and in the inline cache were looked at last */
#endif
    JSJitCode *code;
    JSJitCode *gen[16];             /* the code a generator was last resumed in, by its place */
    struct JSJitBase *base;
} JSJitFn;

/* What a function looks like, the bytes of code made for the last one like it, and how many more need not wait. */
typedef struct JSJitForm { uint32_t key, made, free; } JSJitForm;

/* An entry from C into compiled code. */
typedef struct JSJitAct {
    uint8_t js;                     /* the interpreter ran a call instruction for it, not C code */
    struct JSJitAct *prev;
    JSContext *ctx;
    void **prev_fp;                 /* the outer entry's innermost frame when this one was made */
    void *saved;                    /* the context's jit_fp before */
    JSRegRun *cur;                  /* the interpreter's innermost frame then */
    JSStackFrame *sf;
    JSRegRun *f;                    /* the interpreter frame the code runs on, or NULL */
    uint32_t pc;                    /* where that frame goes on, or was when something was thrown */
    uint8_t how;
    uint8_t gen;                    /* 1: a generator is resumed, and may park its frame itself; 2: it did, `val` is what it yields */
    JSValue val;
    int argc;                       /* what the call passed, of a function that looks at that (jit_reads_args) */
    JSValue *argv;
} JSJitAct;
enum { ACT_RETURN, ACT_CONT, ACT_THROW };

/* Values in C arrays that have to be found by the collector. */
typedef struct JSJitVals { struct JSJitVals *prev; JSValue *v; uint32_t n; } JSJitVals;

#define JIT_RX_SLOTS 256

/* The registers of an instruction that JH_LOOSE runs. Not valid when a function went away since: another may have got its address. */
typedef struct JSJitStep { const uint8_t *ip; uint32_t gen; int nregs, nr, no; uint16_t r[JJ_STEP_REGS], o[JJ_STEP_REGS]; } JSJitStep;
#define JIT_STEPS 128

/* A name that was made of two: `"visit" + node.type`. The names are atoms' strings, so that the addresses tell them apart. The pair holds a count of
   all three; one that was seen once has no `r` and holds nothing. */
#define JIT_PAIRS 128
typedef struct JSJitPair {
    JSString *a, *b, *r;
    uint32_t hits;
} JSJitPair;

typedef const void *JSJitHelper;
#define JIT_HELD 64
#define JIT_GSEEN 1024
#define JIT_FLIP(p, atom) (((uint32_t)((uintptr_t)(p) >> 5) ^ (uint32_t)(atom) * 0x9e3779b1u >> 20) & 255)
#define JIT_FLIPS_MAX 3
typedef struct JSJit {
    JSRuntime *rt;
    JSString *cut;                  /* stands for a part of a string that is only appended to another (jh_substr_here), or NULL */
    uint32_t ncollect;              /* counts the runs of the engine's collector */
    uint32_t gv_gen;                /* counts the times every place of a global was given up */
    /* Globals, by their atoms: the value when a snapshot named it last, and the number of that snapshot; and whether it is known to be written. The
       last is for all atoms of the place, and stays. */
    struct { JSAtom atom; uint32_t turn; uint64_t v; } gseen[JIT_GSEEN];
    uint8_t gvar[JIT_GSEEN];
    uint32_t turn;                  /* counts snapshots */
    uint8_t flips[256];             /* how often a watched value changed, by JIT_FLIP */
    int32_t teach_left;             /* instructions still watched after an exit, in whatever frame */
    uint32_t ntaught;               /* counts what exits taught, to tell code made before from code made after */
    JSContext *ctx;                 /* the first context; the engine's own JS functions live in it */
    int mode;
    JSJitMem *mem;
    size_t mem_limit;
    bool tight, drop;               /* js_jit_memory_tight; and all optimized code is to go at the next poll */
    JSValue (JJ_CC *thunk)(JSContext *ctx, JSValue callee, JSValue this_obj, JSValue *argv, uint64_t count, const void *entry);
    const void *call_stub, *ctor_stub;
    JSJitHelper helper[JH_COUNT];
    JSString *own;                  /* a string that only a variable has, which a running loop may make longer: jh_own_var; not counted, compared only */
    JJLayout lay;
    JJDec dec[256];
    uintptr_t stack_limit;          /* no compiled code is entered with the stack pointer below this */
    struct list_head fns, codes, dead;
    uint32_t ndead;
    uint8_t lone_lost;              /* a function has a second function object, while code holds the first as the only one */
    uint32_t nold;                  /* codes that are JIT_OLD */
    JSJitVals *vals;
    JSRegRun none;                  /* stands for the caller of a light frame that has no light caller */
    JSStackFrame none_sf;
    uint32_t polls, rnd;
    JSJitForm forms[1024];          /* of the functions polls saw */
    uint8_t selfs_tried, selfs_made;
    /* the profiler's last conditional branch: which way it goes is seen at the next instruction */
    JSRegRun *br_f;
    JSJitFn *br_fn;
    uint32_t br_pc, br_next;
    JSValue selfs[15], selfb[15];   /* ... and the builtins they stand for, which a backtrace names */
    /* one object for each regexp literal whose own objects nobody sees; it keeps its bytecode, so `bc` names it. `lits_busy`: one is in use */
    struct { const void *bc; JSContext *ctx; JSValue re; } lits[JIT_LITS];
    uint8_t lits_busy;
    JSValue mapit_spare[2];         /* the iterator of a for-of over a Map and over a Set that has ended, or undefined: it holds nothing */
    uint16_t objsite[512];          /* nursery records of the places that make an empty object, by a hash of the place */
    JSValue step_out[JJ_STEP_REGS]; /* results of a helper that has more than one; read at once */
    JSValue forin_spare[JIT_FORIN_SPARES]; /* iterators of for-in loops that have ended, for the next ones, or undefined: loops inside each other
                                       take one each. Behind step_out, by whose address compiled code finds the first. One keeps its last object until
                                       it is used again or the next reconcile */
    void *map_next;                 /* js_map_iterator_next, right behind them for the same reason */
    void *has_own;                  /* and js_object_hasOwnProperty */
    struct JSJitCo *co_spare[16];   /* records of generators that are gone */
    uint32_t nco_spare;
    struct JSJitTpls *tpls;
    /* the compiler's thread */
    struct JSJitJob *jobs, *todo, *done, *free;
    uint32_t jobs_out;              /* given to the thread and not installed */
    uint8_t prof_op[256];           /* PROF_*, by instruction */
    uint32_t njobs;                 /* how many of `jobs` are in use */
    struct list_head want;          /* functions of a profile that found no free job */
    struct JSJitSpeed *speed;       /* what an earlier run learned (quickjs-jit-speed.inc) */
    struct JSImSave *save;          /* code compiled for later runs, and from an earlier one (quickjs-jit-image.inc); NULL: none */
    struct JSJitImage *image;
    uint8_t ahead;                  /* the host wants saved code only, and no compiler */
    uint8_t count;                  /* JJInput.count */
    double hot, copies, small, few, some;
    int inl;                        /* how much code for a file may take in from other functions; 0: as much as other code */
    const char *record;             /* the file this run's profile goes to; then functions that are freed leave their part behind: */
    uint8_t *gone;
    uint32_t ngone, cgone, ngonefn;
    uint64_t st_seed;
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t wake;
    pthread_t thread2;              /* the second one, which starts when a job waits for the first */
    uint8_t threaded2, one_thread;
    int idle;                       /* polls since anything was compiled; -1: the memory for it is gone */
    uint8_t threaded, quit, sync;
    int ndone;                  /* written with the lock held, and read without it to see whether a look is worth it */
    JJArena rx_arena;               /* regexps are compiled on the engine's thread */
    struct JSJitRx *rx_tab[JIT_RX_SLOTS], *rx_dead;
    JSShape *held[JIT_HELD];        /* shapes given to nursery objects, which do not count them, at the time held_at: see jit_hold_shape */
    uint32_t held_at;
    JSJitStep steps[JIT_STEPS];
    uint32_t step_gen;              /* never 0 */
    int hurry_left;
    uint8_t hurry;                  /* the counter was cut to look at a loop soon: the poll is not one of the embedder's */
    const JSRegRun *watch_f;        /* the frame regvm_t_watch saw last, and where */
    const uint8_t *watch_ip;
    int watch_left;
    JSJitCode *left;                /* the code for a whole function that was left last, and at which exit; NULL once that was looked at */
    JSJitExit *left_at;
    uint32_t nrx;
    int rx_busy;
    uint8_t rx_arena_ok;
    uint64_t st_rx, st_opt, st_base, st_fail, st_exit, st_inval, st_bytes, st_ns;
    int shown;                      /* debug builds: code is made as if a debugger listened */
    int stats, verify, dump, exit_every, in_nat;
    int tick, where;
    FILE *perf;
    FILE *log;                      /* debug builds: a line per event, in log_dir; code number n is described in log_dir/n.txt and n.bin */
    const char *log_dir;
    uint32_t nlog;
    const char *log_why;            /* what is throwing code away */
    const char *only;               /* debug builds: compile only this function, and at most `max` */
    int max;
    pthread_t owner;                /* the thread that runs it */
    struct JSJit *next_all;
    JSJitPair pair[JIT_PAIRS];      /* names made of two others, by a hash of the two */
#if JS_ENABLE_DEBUGGER
    struct JSJitWrite *writes;
#endif
} JSJit;

#if JS_ENABLE_DEBUGGER
/* A variable that a debugger wrote while compiled code ran its function. That code is thrown away, so the function goes on in the interpreter when
   the call it is at returns, and gets the value then. `level`: how deep in the frame the function is, 0 the one that has the frame. */
typedef struct JSJitWrite {
    struct JSJitWrite *next;
    void **fp;
    uint32_t level, i;
    int is_arg;
    JSValue v;
} JSJitWrite;
#endif

static void js_jit_set_tab(JSRuntime *rt, JSFunctionBytecode *b);
static const void *js_jit_plain_tab(const JSFunctionBytecode *b);
static const void *jit_watch_tab(JSJit *J, const JSFunctionBytecode *b);
static uint32_t sp_ways(const JSJitFn *jf);
static void js_jit_request(JSContext *ctx, JSFunctionBytecode *b, uint32_t pc, int framed, JSRegRun *f);
static void js_jit_job_poll(JSJit *J);
static void js_jit_install(JSJit *J);
static void js_jit_speed_fn(JSFunctionBytecode *b);
static void js_jit_speed_seed(JSJit *J, JSJitFn *jf);
static void js_jit_speed_open(JSRuntime *rt);
static void js_jit_speed_close(JSRuntime *rt);
static void js_jit_image_open(JSRuntime *rt);
static void js_jit_image_fn(JSJit *J, JSFunctionBytecode *b);
static int im_only(const JSJit *J);
static void im_lesson(struct JSJitImage *M, JSFunctionBytecode *b, uint32_t pc, uint32_t reason);
static void im_drop_nobody(JSJit *J);
static void im_want(JSContext *ctx, JSFunctionBytecode *b);
static int im_wants(const struct JSJitImage *M, const JSFunctionBytecode *b);
static int im_try(JSContext *ctx, JSFunctionBytecode *b);
static void im_here(struct JSJitImage *M, const JSFunctionBytecode *b, uint32_t pc);
static void im_look_for(struct JSJitImage *M, JSFunctionBytecode *b, int may);
static void im_give_up(JSJit *J, const JSFunctionBytecode *b);
static const regvm_handler regvm_image_table[256];
static void js_jit_speed_free(JSJit *J);
static void js_jit_speed_keep(JSRuntime *rt, const JSJitFn *jf);
static void js_jit_start(JSJit *J);
static void js_jit_base_make(JSJit *J, JSFunctionBytecode *b);
static void js_jit_base_free(JSJit *J, struct JSJitBase *base);
static void js_jit_prof_start(JSRuntime *rt, JSFunctionBytecode *b, int again);
static void jit_target_free(JSRuntime *rt, JSJitTarget *t);
static int jit_fb_make(JSRuntime *rt, JSFunctionBytecode *b);
static JSJitFn *jit_fn(JSRuntime *rt, JSFunctionBytecode *b);
#if QJS_FIELD4
static void prof_drop_retired(JSRuntime *rt, JSJitFn *jf);
#endif
static void js_jit_cancel(struct JSJitJob *job);
static void js_jit_drop_job(JSJit *J, struct JSJitJob *job);
static int js_jit_prof_op(JSContext *ctx, JSRegRun *f, JSValue *fr, const uint8_t *ip, JIns *s);
static uint8_t *REGVM_CC regvm_t_prof(REGVM_ARGS);
static uint8_t *REGVM_CC regvm_t_speed(REGVM_ARGS);
static uint8_t *REGVM_CC regvm_t_to_base(REGVM_ARGS);
static void jit_base_hot(JSContext *ctx, JSFunctionBytecode *b);
static uint8_t *REGVM_CC regvm_t_to_opt(REGVM_ARGS);
static uint8_t *REGVM_CC regvm_t_watch(REGVM_ARGS);

#define JT4(h)  h, h, h, h
#define JT16(h) JT4(h), JT4(h), JT4(h), JT4(h)
#define JT64(h) JT16(h), JT16(h), JT16(h), JT16(h)
static const regvm_handler regvm_prof_table[256] = { JT64(regvm_t_prof), JT64(regvm_t_prof), JT64(regvm_t_prof), JT64(regvm_t_prof) };
static const regvm_handler regvm_base_table[256] = { JT64(regvm_t_to_base), JT64(regvm_t_to_base), JT64(regvm_t_to_base), JT64(regvm_t_to_base) };
static const regvm_handler regvm_watch_table[256] = { JT64(regvm_t_watch), JT64(regvm_t_watch), JT64(regvm_t_watch), JT64(regvm_t_watch) };
static const regvm_handler regvm_opt_table[256] = { JT64(regvm_t_to_opt), JT64(regvm_t_to_opt), JT64(regvm_t_to_opt), JT64(regvm_t_to_opt) };

/* ---- kept values ---- */

static int jit_room(JSRuntime *rt, void *vec, size_t elem, uint32_t *cap, uint32_t need)
{
    void **v = vec, *p;
    uint32_t c = *cap ? *cap : 8;

    if (need <= *cap)
        return 1;
    while (c < need)
        c *= 2;
    p = js_realloc_rt(rt, *v, c * elem);
    if (p == NULL)
        return 0;
    *v = p;
    *cap = c;
    return 1;
}

/* A counted reference to a value from outside the registers. A nursery cell's count says nothing, so it is made an ordinary object first. */
static JSValue jit_keep(JSRuntime *rt, JSValue v)
{
    if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && Y_IS(JS_VALUE_GET_OBJ(v)))
        y_promote_now(JS_VALUE_GET_OBJ(v));
    return js_dup(v);
}

static int jit_ref(JSRuntime *rt, JSJitRefs *r, JSValue v)
{
    if (!JS_VALUE_HAS_REF_COUNT(v))
        return 1;
    if (!jit_room(rt, &r->v, sizeof(r->v[0]), &r->cv, r->nv + 1))
        return 0;
    r->v[r->nv++] = jit_keep(rt, v);
    return 1;
}
#define JIT_BCVAL(b)  JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, (b))
#define JIT_OBJVAL(p) JS_MKPTR(JS_TAG_OBJECT, (p))

static void jit_refs_free(JSRuntime *rt, JSJitRefs *r)
{
    uint32_t i;

    for (i = 0; i < r->nv; i++)
        JS_FreeValueRT(rt, r->v[i]);
    for (i = 0; i < r->nsh; i++)
        js_free_shape(rt, r->sh[i]);
    js_free_rt(rt, r->ga);
    js_free_rt(rt, r->gk);
    js_free_rt(rt, r->made);
    js_free_rt(rt, r->v);
    js_free_rt(rt, r->sh);
    memset(r, 0, sizeof(*r));
}

static void jit_refs_mark(JSRuntime *rt, const JSJitRefs *r, JS_MarkFunc *mark_func)
{
    uint32_t i;

    for (i = 0; i < r->nv; i++)
        JS_MarkValue(rt, r->v[i], mark_func);
    for (i = 0; i < r->nsh; i++)
        mark_func(rt, GC_HDR(r->sh[i]));
}

/* ---- frames of compiled code ---- */

/*
 * fp[1] is the return address, fp[0] the caller's frame, fp[2 + i] argument i. fp[-1] names the code: 1 is the frame of the thunk C entered
 * through, 0 one whose state went to the interpreter. fp[-2] is the number of the call it is at, or the argument count of a frame that was
 * left. Slots follow from fp[-3] down: the callee, `this`, then what the register allocator put there.
 */
#define JIT_SLOT(fp, i)  (((JSValue *)(fp))[-3 - (int32_t)(i)])
#define JIT_ARGS(fp)     ((JSValue *)(fp) + 2)

/* The frame an entry's walk starts at: what it published last, or, when C went on from it into compiled code again, what it had
   published then. */
static inline void **jit_act_top(const JSJitAct *a, const JSJitAct *inner) { return inner ? inner->prev_fp : (void **)a->ctx->jit_fp; }
static inline int jit_frame_ok(void **fp) { return fp != NULL && (uintptr_t)fp[-1] != 1; }

static void js_jit_roots(JSRuntime *rt, JSRegRootFn fn, void *opaque)
{
    JSJitAct *a, *inner = NULL;
    JSJitVals *x;

    for (a = rt->jit_act; a != NULL; inner = a, a = a->prev) {
        void **fp;

        for (fp = jit_act_top(a, inner); jit_frame_ok(fp); fp = (void **)fp[0]) {
            const JSJitCode *co = (const JSJitCode *)fp[-1];
            uint32_t nargs = co ? co->b->arg_count : (uint32_t)(uintptr_t)fp[-2], i;

            if (nargs)
                fn(opaque, JIT_ARGS(fp), nargs);
            fn(opaque, &JIT_SLOT(fp, JJ_SLOT_THIS), 2);         /* and the callee, the word above */
            if (co != NULL) {
                const JSJitSite *s = &co->sites[(uint32_t)(uintptr_t)fp[-2]];

                for (i = 0; i < s->nmap; i++) {
                    const uint32_t at = co->maps[s->map + i];

#if QJS_FIELD4
                    if (at & JJ_MAP_WORD) {
                        JSValue v = js_word_value((uint32_t)(uint64_t)JIT_SLOT(fp, at & ~JJ_MAP_WORD));

                        fn(opaque, &v, 1);
                        continue;
                    }
#endif
                    fn(opaque, &JIT_SLOT(fp, at), 1);
                }
            }
        }
    }
    for (x = rt->jit ? rt->jit->vals : NULL; x != NULL; x = x->prev)
        if (x->n)
            fn(opaque, x->v, x->n);
#if JS_ENABLE_DEBUGGER
    for (JSJitWrite *d = rt->jit ? rt->jit->writes : NULL; d != NULL; d = d->next)
        fn(opaque, &d->v, 1);
#endif
}

static void jit_cell_seen(void *opaque, JSValue *v, uint32_t n)
{
    uint32_t i;

    (void)opaque;
    for (i = 0; i < n; i++)
        if (JS_VALUE_GET_TAG(v[i]) == JS_TAG_OBJECT && JS_VALUE_GET_PTR(v[i]) != NULL &&
            JS_GC_TYPE(JS_VALUE_GET_PTR(v[i])) == JS_GC_OBJ_TYPE_VAR_REF)
            ((JSVarRef *)JS_VALUE_GET_PTR(v[i]))->is_lexical = 1;
}

/* The nursery is empty: its objects are gone, or count their shapes themselves. */
static void jit_drop_held(JSRuntime *rt)
{
    JSShape *t[JIT_HELD];
    uint32_t i;

    memcpy(t, rt->jit->held, sizeof(t));
    memset(rt->jit->held, 0, sizeof(t));
    for (i = 0; i < JIT_HELD; i++)
        if (t[i] != NULL)
            js_free_shape(rt, t[i]);
}

static void jit_drop_lone(JSRuntime *rt);

/* The engine is about to free what nobody names. The cells compiled frames still name go to the front of the list. */
static void js_jit_cells_look(JSRuntime *rt)
{
    uint32_t i, n = 0;

    if (rt->jit == NULL)
        return;
    rt->jit->ncollect++;
    if (unlikely(rt->jit->lone_lost))
        jit_drop_lone(rt);
    if (rt->cells.n == 0)
        return;
    js_jit_roots(rt, jit_cell_seen, NULL);
    for (i = 0; i < rt->cells.n; i++) {
        JSVarRef *c = rt->cells.v[i];

        if (c->is_lexical) {
            c->is_lexical = 0;
            rt->cells.v[i] = rt->cells.v[n];
            rt->cells.v[n++] = c;
        }
    }
    rt->cells.seen = n;
}

/* A cell for the list, besides those that count it. */
static void js_jit_cell_kept(JSRuntime *rt, JSVarRef *c)
{
    int n = JS_REF_COUNT(c);

    js_cell_listed(rt, c);
    JS_REF_COUNT(c) = n;
    js_rc_up(c);
}

/* The collector's byte in the header of a cell. */
static inline unsigned long long jit_cell_gcbyte(void)
{
    JSMallocBlockHeader h;

    memset(&h, 0, sizeof(h));
    h.gc_obj_type = JS_GC_OBJ_TYPE_VAR_REF;
    return ((uint8_t *)&h)[3];
}

/* A new cell, held for the compiled code that asked for it. NULL: an exception. `v` is borrowed. */
static JSVarRef *jit_cell_new(JSContext *ctx, JSValue v)
{
    YNursery *yn = ctx->rt->nursery;
    YCls *yk;
    JSVarRef *c;

    /* A nursery cell counts neither its value nor the compiled code that names it. */
    if (likely(JS_RELAXED_LOAD(y_interp_on)) && y_mine(ctx) && likely(!y_gate_want)) {
        yk = &yn->cls[Y_CLS_CELL];
        if (likely((uintptr_t)yk->bump + yk->stride <= (uintptr_t)yk->end) ||
            qjs_y_refill(ctx, Y_CLS_CELL, (unsigned)arena_get_size_index(sizeof(JSMallocBlockHeader) + sizeof(JSVarRef)), jit_cell_gcbyte())) {
            uint64_t *cell = (uint64_t *)yk->bump;

            yk->bump += yk->stride;
            cell[0] = yk->hdrw - ((uint64_t)1 << 32);
            c = (JSVarRef *)(cell + 1);
            cell[1] = QJS_SMALL_HEAD ? (uint64_t)1 << 32 | (uint64_t)0x80 << 8 | yn->ep48 >> 32 : (uint64_t)1 | (uint64_t)0x80 << 40 | yn->ep48;        /* is_detached, in the nursery, since when */
            c->pvalue = &c->value;
            c->value = v;
            return c;
        }
    }
    if (!js_cells_room(ctx->rt, 1)) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    c = js_create_var_ref(ctx, true);
    if (c == NULL)
        return NULL;
    c->is_lexical = c->is_live = 0;         /* the first is the sweep's mark */
    c->value = js_dup(v);
    ctx->rt->cells.v[ctx->rt->cells.n++] = c;
    return c;
}

/* Which of the maker's own variables, in the order they first appear, does captured variable `i` name? */
static int jit_own_index(const JSFunctionBytecode *c, int i)
{
    const JSClosureVar *v = c->closure_var;
    int j, k, n = 0;

    for (j = 0; j <= i; j++) {
        if (v[j].closure_type != JS_CLOSURE_LOCAL && v[j].closure_type != JS_CLOSURE_ARG)
            continue;
        for (k = 0; k < j && (v[k].closure_type != v[j].closure_type || v[k].var_idx != v[j].var_idx); k++)
            ;
        if (k == j) {
            if (j == i)
                return n;
            n++;
        } else if (j == i) {
            return jit_own_index(c, k);
        }
    }
    return -1;
}

/* The frequent case of jit_make_closure: a function that was made in the nursery before, whose class still has room. `cells` are the `n` variables of
   the maker it captures, one each. Nothing here can fail or start a collection. The object is a register's, which owns nothing. NULL: not such a case. */
static inline __attribute__((always_inline)) JSObject *jit_quick_closure(JSContext *ctx, const JSObject *m, JSFunctionBytecode *c, const JSValue *cells, uint32_t n)
{
    uint32_t si = c->y_site, nref = (uint32_t)c->closure_var_count, room, i, k = 0;
    JSContext *realm = m->u.func.function_bytecode->realm;
    JSShape *sh = realm->closure_shape[JS_FUNC_NORMAL * 2 + c->has_prototype];
    const JSClosureVar *v = c->closure_var;
    JSVarRef **from = m->u.func.var_refs, **to;
    YNursery *yn = ctx->rt->nursery;
    YCls *yk;
    uint8_t *cell;

    /* it has a number once js_young_fn_class said yes, for reasons that stay, apart from these */
    if (unlikely(si == 0 || yn == NULL || yn->site[si].pre || JS_SHAPE_OUTGROWN(sh) || !JS_RELAXED_LOAD(y_interp_on) ||
                 sh->proto != object_or_null(realm->class_proto[JS_CLASS_BYTECODE_FUNCTION]) || ctx->rt->class_array[JS_CLASS_BYTECODE_FUNCTION].exotic))
        return NULL;
    room = (uint32_t)sh->room + nref;
    if (unlikely(nref > JS_CLOSURE_INLINE_REFS || room > JS_FN_ROOM_MAX))
        return NULL;
    yk = &yn->cls[js_fn_room_class(room)];
    cell = yk->bump;
    if (unlikely((uintptr_t)cell + yk->stride > (uintptr_t)yk->end))
        return NULL;
    to = (JSVarRef **)((JSObject *)(cell + 8) + 1) + sh->room;
    for (i = 0; i < nref; i++, v++) {
        if (v->closure_type != JS_CLOSURE_LOCAL && v->closure_type != JS_CLOSURE_ARG)
            to[i] = from[v->var_idx];
        else if (likely(k < n))
            to[i] = (JSVarRef *)JS_VALUE_GET_PTR(cells[k++]);
        else
            return NULL;                        /* it names one of them twice; nothing was taken yet */
    }
    if (unlikely(k != n))
        return NULL;
    yn->site[si].made++;
    yk->bump = cell + yk->stride;
    return js_young_fn_fill(realm, c, sh, cell, yk->hdrw - ((uint64_t)1 << 32), si);
}

/* Make the function `c` of `maker`, whose variables that `c` captures are in `cells`. Owned, or an exception. */
static JSValue jit_make_closure(JSContext *ctx, JSValue maker, JSFunctionBytecode *c, const JSValue *cells)
{
    JSObject *m = JS_VALUE_GET_OBJ(maker);
    JSFunctionBytecode *b = m->u.func.function_bytecode;
    JSVarRef **refs;
    JSStackFrame sf;
    int i, pass, n = 0;
    JSContext *realm = b->realm;
    JSShape *sh = realm->closure_shape[JS_FUNC_NORMAL * 2 + c->has_prototype];

    if (likely(c->func_kind == JS_FUNC_NORMAL && (uint32_t)c->closure_var_count <= JS_CLOSURE_INLINE_REFS && sh != NULL &&
               sh->proto == object_or_null(realm->class_proto[JS_CLASS_BYTECODE_FUNCTION]))) {
        /* what js_closure would do, without a frame to find the cells in */
        uint32_t nref = c->closure_var_count;
        JSProperty props[3];
        JSVarRef **to;
        JSObject *p;
        JSValue r;
        int j;

        p = js_young_fn(realm, c, sh);
        if (p != NULL) {
            to = p->u.func.var_refs;
            for (i = 0; i < (int)nref; i++) {
                const JSClosureVar *v = &c->closure_var[i];

                if (v->closure_type != JS_CLOSURE_LOCAL && v->closure_type != JS_CLOSURE_ARG) {
                    to[i] = m->u.func.var_refs[v->var_idx];
                } else {
                    for (j = 0; j < i && (c->closure_var[j].closure_type != v->closure_type || c->closure_var[j].var_idx != v->var_idx); j++)
                        ;
                    to[i] = j < i ? to[j] : (JSVarRef *)JS_VALUE_GET_PTR(cells[n++]);
                }
            }
            return JIT_OBJVAL(p);
        }
        props[0].u.value = js_int32(c->defined_arg_count);
        props[1].u.value = JS_AtomToString(realm, c->func_name == JS_ATOM_NULL ? JS_ATOM_empty_string : c->func_name);
        if (JS_IsException(props[1].u.value))
            return JS_EXCEPTION;
        if (c->has_prototype)
            js_autoinit_set(realm, &props[2], JS_AUTOINIT_ID_PROTOTYPE, NULL);
        j = (int)((nref * sizeof(JSVarRef *) + sizeof(JSValue) - 1) / sizeof(JSValue));
        if (likely(!JS_SHAPE_OUTGROWN(sh) && !realm->rt->class_array[JS_CLASS_BYTECODE_FUNCTION].exotic &&
                   (p = js_new_function_object(realm, sh, (uint32_t)j)) != NULL)) {
            memcpy(JS_PROPS(p), props, (c->has_prototype ? 3 : 2) * sizeof(props[0]));
            r = JIT_OBJVAL(p);
        } else {
            r = JS_NewObjectFromShapeCapExtra(realm, js_dup_shape(sh), JS_CLASS_BYTECODE_FUNCTION, props, 0, (uint32_t)j);
            if (JS_IsException(r))
                return r;
            p = JS_VALUE_GET_OBJ(r);
        }
        JS_SET_CTOR_NEW(p, c->has_prototype);
        to = js_object_record(p);
        for (i = 0; i < (int)nref; i++) {
            const JSClosureVar *v = &c->closure_var[i];

            if (v->closure_type != JS_CLOSURE_LOCAL && v->closure_type != JS_CLOSURE_ARG) {
                to[i] = m->u.func.var_refs[v->var_idx];
            } else {
                /* one cell for each variable, in the order they first appear */
                for (j = 0; j < i && (c->closure_var[j].closure_type != v->closure_type || c->closure_var[j].var_idx != v->var_idx); j++)
                    ;
                to[i] = j < i ? to[j] : (JSVarRef *)JS_VALUE_GET_PTR(cells[n++]);
            }
            JS_VAR_REF_DUP(to[i]);
        }
        JS_SET_REFS_INSIDE(p, nref != 0);
        p->u.func.function_bytecode = JS_VALUE_GET_PTR(js_dup(JIT_BCVAL(c)));
        js_jit_closure_made(c, p);
        p->u.func.home_object = NULL;
        p->u.func.var_refs = nref != 0 ? to : NULL;
        return r;
    }

    refs = alloca((b->var_ref_count + 1) * sizeof(*refs));
    /* the engine finds the cells where it would find those of a running function. It looks at those of this closure only, and the function
       around it, such as a whole bundle, may have thousands. */
    memset(&sf, 0, sizeof(sf));
    sf.cur_func = maker;
    sf.var_refs = refs;
    sf.arg_buf = sf.var_buf = (JSValue *)cells;     /* never read: every variable has its cell */
    for (pass = 0; pass < 2; pass++)
        for (i = 0; i < c->closure_var_count; i++) {
            const JSClosureVar *v = &c->closure_var[i];
            JSVarRef **q;

            if (v->closure_type != JS_CLOSURE_LOCAL && v->closure_type != JS_CLOSURE_ARG)
                continue;
            q = &refs[b->vardefs[(v->closure_type == JS_CLOSURE_LOCAL ? b->arg_count : 0) + v->var_idx].var_ref_idx];
            if (pass == 0)
                *q = NULL;
            else if (*q == NULL)
                *q = (JSVarRef *)JS_VALUE_GET_PTR(cells[n++]);      /* one cell each, in the order they first appear */
        }
    return js_closure(b->realm, js_dup(JIT_BCVAL(c)), m->u.func.var_refs, &sf);
}

/* The snapshots of a program are most of what it needs besides its code, and are read when it is left or somebody asks where it is. Each is a fixed count of
   numbers of 7 bits to a byte, whose last byte has its top bit clear, so that one is found by passing over those before it. */
enum { JIT_SNAP_RUN = 8, JIT_SNAP_NUMS = 13 };

static inline uint32_t jit_num(const uint8_t **p)
{
    const uint8_t *q = *p;
    uint32_t v = *q & 127, sh = 7;

    for (; unlikely(*q >= 128); sh += 7)
        v |= (uint32_t)(*++q & 127) << sh;
    *p = q + 1;
    return v;
}

static JSJitSnap jit_snap(const JSJitCode *co, uint32_t i)
{
    const uint8_t *p = co->snaps + co->snap_at[i / JIT_SNAP_RUN];
    uint32_t k = i % JIT_SNAP_RUN * JIT_SNAP_NUMS, v;
    JSJitSnap s;

    while (k != 0)
        k -= *p++ < 128;
    v = jit_num(&p);
    s.parent = v == 0 ? JN_NONE : i - v;
    s.fn = jit_num(&p);
    s.pc = jit_num(&p);
    v = jit_num(&p);
    s.cur_pc = s.pc + (v >> 1 ^ -(v & 1));
    s.first = jit_num(&p);
    s.n = jit_num(&p);
    s.vfirst = jit_num(&p);
    s.nv = jit_num(&p);
    v = jit_num(&p);
    s.callee = v >> 8 | v << 24;
    v = jit_num(&p);
    s.thisv = v >> 8 | v << 24;
    s.argc = (uint16_t)jit_num(&p);
    s.dst = (uint16_t)(jit_num(&p) - 1);
    s.flags = jit_num(&p);
    return s;
}

/* Pack them: `to` is NULL to learn how many bytes it takes. `at` gets the places jit_snap starts from. */
static uint32_t jit_pack_snaps(const JSJitSnap *s, uint32_t n, uint8_t *to, uint32_t *at)
{
    uint32_t i, k, len = 0;

    for (i = 0; i < n; i++, s++) {
        uint32_t d = s->cur_pc - s->pc;
        const uint32_t v[JIT_SNAP_NUMS] = {
            s->parent == JN_NONE ? 0 : i - s->parent, s->fn, s->pc, d << 1 ^ -(d >> 31), s->first, s->n, s->nv != 0 ? s->vfirst : 0, s->nv,
            s->callee << 8 | s->callee >> 24, s->thisv << 8 | s->thisv >> 24, s->argc, (uint16_t)(s->dst + 1), s->flags,
        };

        if (to != NULL && i % JIT_SNAP_RUN == 0)
            at[i / JIT_SNAP_RUN] = len;
        for (k = 0; k < JIT_SNAP_NUMS; k++) {
            uint32_t w = v[k];

            for (; w >= 128; w >>= 7, len++)
                if (to != NULL)
                    to[len] = (uint8_t)(w | 128);
            if (to != NULL)
                to[len] = (uint8_t)w;
            len++;
        }
    }
    return len;
}

/* The value at a location of a snapshot. `regs` is NULL for a snapshot made for a call, which names no register. */
static JSValue jit_loc(const JSJitCode *co, uint32_t l, void **fp, const JSJitRegs *regs, const uint32_t *vid, const JSValue *vv, uint32_t nv)
{
    uint32_t i = JLOC_IDX(l);
    uint64_t w = 0;

    switch (JLOC_KIND(l)) {
    case JL_CONST: w = co->consts[i]; break;
    case JL_GPR: w = regs->g[i]; break;
    case JL_FPR: return JLOC_REP(l) == R_VEC ? js_int32((int32_t)regs->f[i]) : __JS_NewFloat64(regs->f[i]);
    case JL_SLOT: w = (uint64_t)JIT_SLOT(fp, i); break;
    case JL_PARAM: w = (uint64_t)JIT_ARGS(fp)[i]; break;
    case JL_THIS: w = (uint64_t)JIT_SLOT(fp, JJ_SLOT_THIS); break;
    case JL_CALLEE: w = (uint64_t)JIT_SLOT(fp, JJ_SLOT_CALLEE); break;
    case JL_VOBJ:
        for (i = 0; i < nv; i++)
            if (vid[i] == JLOC_IDX(l))
                return vv[i];
        return JS_UNDEFINED;
    }
    switch (JLOC_REP(l)) {
    case R_I32: return js_int32((int32_t)w);
    case R_BOOL: return js_bool((uint32_t)w & 1);
#if QJS_FIELD4
    case R_WORD: return js_word_value((uint32_t)w);
#endif
    case R_F64: case R_VEC: {
        double d;

        memcpy(&d, &w, 8);
        return JLOC_REP(l) == R_VEC ? js_int32((int32_t)d) : __JS_NewFloat64(d);
    }
    default: return (JSValue)w;
    }
}

/* Is a function running in compiled code the innermost one? Its bytecode and, if asked, its function object. */
static JSFunctionBytecode *js_jit_innermost(JSRuntime *rt, JSValue *pfunc)
{
    const JSJitAct *a = rt->jit_act;
    void **fp = a->ctx->jit_fp;
    const JSJitCode *co;
    JSJitSnap s;

    /* anything the interpreter or a C function entered since then is further in */
    if (!jit_frame_ok(fp) || fp[-1] == NULL || rt->regvm_cur != a->cur || rt->current_stack_frame != a->sf)
        return NULL;
    co = (const JSJitCode *)fp[-1];
    s = jit_snap(co, co->sites[(uint32_t)(uintptr_t)fp[-2]].bt);
    if (pfunc)
        *pfunc = jit_loc(co, s.callee, fp, NULL, NULL, NULL, 0);
    return co->fns[s.fn];
}

_Static_assert(OP_SPECIAL_OBJECT_THIS_FUNC == JJ_THIS_FUNC && OP_SPECIAL_OBJECT_MAPPED_ARGUMENTS == JJ_MAPPED_ARGUMENTS &&
               OP_SPECIAL_OBJECT_NULL_PROTO == JJ_NULL_PROTO, "operand of special_object");

static inline int js_same_value_bits(JSValue a, JSValue b) { return memcmp(&a, &b, sizeof(a)) == 0; }

/* The bytecode of a function value, or NULL. */
static inline JSFunctionBytecode *jit_bc_of(JSValue v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && JS_CLASS(JS_VALUE_GET_OBJ(v)) == JS_CLASS_BYTECODE_FUNCTION ?
           JS_VALUE_GET_OBJ(v)->u.func.function_bytecode : NULL;
}

_Static_assert(offsetof(JSJit, map_next) == offsetof(JSJit, step_out) + 8 * (JJ_STEP_REGS + JIT_FORIN_SPARES), "map_step looks for it there");
_Static_assert(offsetof(JSJit, has_own) == offsetof(JSJit, map_next) + 8, "and emit_call");

/* Is `t` an iterator over the pairs of a Map or Set, and `f` the engine's `next` of it? */
static int jit_map_pairs(const JSObject *t, const JSObject *f)
{
    return (JS_CLASS(t) == JS_CLASS_MAP_ITERATOR || JS_CLASS(t) == JS_CLASS_SET_ITERATOR) && JS_CLASS(f) == JS_CLASS_C_FUNCTION &&
           f->u.cfunc.cproto == JS_CFUNC_iterator_next && f->u.cfunc.c_function.iterator_next == js_map_iterator_next &&
           JS_CLASS(t) == JS_CLASS_MAP_ITERATOR + f->u.cfunc.magic && t->u.map_iterator_data->kind == JS_ITERATOR_KIND_KEY_AND_VALUE;
}

/* Is `t` an iterator over an array, and `f` the engine's `next` of it? 2: it gives pairs. */
static int jit_array_steps(const JSObject *t, const JSObject *f)
{
    if (JS_CLASS(t) != JS_CLASS_ARRAY_ITERATOR || JS_CLASS(f) != JS_CLASS_C_FUNCTION || f->u.cfunc.cproto != JS_CFUNC_iterator_next ||
        f->u.cfunc.c_function.iterator_next != js_array_iterator_next)
        return 0;
    return t->u.array_iterator_data.kind == JS_ITERATOR_KIND_KEY_AND_VALUE ? 2 : 1;
}

/* Does a for-of over `v` go by the index alone? */
static int jit_iter_cursor(JSContext *ctx, JSValue v)
{
    JSObject *p = JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(v) : NULL;

    return p != NULL && JS_CLASS(p) == JS_CLASS_ARRAY && JO_W(p)->fast_array && p != ctx->delegate_result && js_array_iteration_pristine(ctx, p) &&
           !js_array_iter_return_possible(ctx);
}

/* Does walking an array, all of it or a part, run nothing but the engine's own iterator? If so, code may rely on it till a change is reported: of
   the two prototypes, or that an object of the iterator's chain gets a `return`. */
static int jit_iter_plain(JSContext *ctx)
{
    JSObject *ap = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY]), *ip = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY_ITERATOR]), *q;

    if (ctx->iter_same[0] != NULL)
        return 1;
    if (!js_array_iter_protos_pristine(ctx) || js_array_iter_return_possible(ctx))
        return 0;
    /* the engine's chain has two objects behind the prototype of the iterators */
    q = JS_SHAPE(ip)->proto;
    if (q == NULL || JS_SHAPE(q)->proto == NULL || JS_SHAPE(JS_SHAPE(q)->proto)->proto != NULL)
        return 0;
    JO_W(ap)->gv_watched = JO_W(ip)->gv_watched = JO_W(q)->gv_watched = JO_W(JS_SHAPE(q)->proto)->gv_watched = 1;
    ctx->iter_same[0] = ap;
    ctx->iter_same[1] = ip;
    ctx->iter_same[2] = q;
    ctx->iter_same[3] = JS_SHAPE(q)->proto;
    return 1;
}

/* `v` is an array made like a literal, with all its elements in place, whose `slice` and `concat` give arrays like that: NULL, or the array. */
static JSObject *jit_plain_array(JSContext *ctx, JSValue v)
{
    JSRuntime *rt = ctx->rt;
    JSObject *p, *ap = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY]);

    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
        return NULL;
    p = JS_VALUE_GET_OBJ(v);
    if (JS_CLASS(p) != JS_CLASS_ARRAY || JS_SHAPE(p) != ctx->array_shape || !JO_W(p)->fast_array || JS_HOLEY(p) || !JS_ARR_GENERIC(p) || p == ap ||
        JS_VALUE_GET_TAG(JS_PROPS(p)[0].u.value) != JS_TAG_INT || (uint32_t)JS_VALUE_GET_INT(JS_PROPS(p)[0].u.value) != p->u.array.count)
        return NULL;
    if (unlikely(rt->arr_same[0] != ap)) {
        JSObject *op = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_OBJECT]), *ac;

        JSPlace pr;

        if (!js_array_species_is_default(ctx, v) || JS_SHAPE(ap)->proto != op || JS_SHAPE(op)->proto != NULL ||
            find_own_property(&pr, ap, JS_ATOM_Symbol_isConcatSpreadable) != NULL || find_own_property(&pr, op, JS_ATOM_Symbol_isConcatSpreadable) != NULL)
            return NULL;
        ac = JS_VALUE_GET_OBJ(ctx->array_ctor);
        JO_W(ap)->gv_watched = JO_W(op)->gv_watched = JO_W(ac)->gv_watched = 1;   /* every way of changing them is reported from now on */
        rt->arr_same[0] = ap;
        rt->arr_same[1] = ac;
        rt->arr_same[2] = op;
    }
    return p;
}

/* ---- backtraces ---- */

static bool js_jit_act_at(JSJitAct *act, JSRegRun *light, JSStackFrame *sf)
{
    JSRegRun *h = regvm_light_head(act->cur);

    return h != NULL ? light == h : light == NULL && sf == act->sf;
}

static JSJitAct *js_jit_act_prev(JSJitAct *act) { return act->prev; }

/* A frame that returned: the interpreter's own `return` finishes it with the value in its first register. */
static const uint8_t jit_return_code[8] = { ROP_return, 0, 0 };
static bool js_jit_is_return(const uint8_t *ip) { return ip == jit_return_code; }

/* The functions running in the compiled frames of `act`, innermost first; inlined ones have a line of their own. */
static int js_jit_bt_frames(JSRuntime *rt, JSJitAct *act, JSRegBtFrame *bt, int nb, int max)
{
    const JSJitAct *a, *inner = NULL;
    void **fp;

    for (a = rt->jit_act; a != act; inner = a, a = a->prev)
        ;
    for (fp = jit_act_top(act, inner); jit_frame_ok(fp); fp = (void **)fp[0]) {
        const JSJitCode *co = (const JSJitCode *)fp[-1];
        JSJitSnap level;
        uint32_t sn;

        if (co == NULL)
            continue;                       /* its functions have interpreter frames by now */
        for (sn = co->sites[(uint32_t)(uintptr_t)fp[-2]].bt; sn != JN_NONE; sn = level.parent) {
            const JSJitSnap *s = &level;
            JSFunctionBytecode *b;

            level = jit_snap(co, sn);
            b = co->fns[s->fn];
            if (s->parent == JN_NONE && co->framed) {
                act->f->cap_ip = b->regvm_code + regvm_loop_place(b, s->cur_pc);     /* the interpreter's frame is the entry for this one */
                break;
            }
            if (nb >= max)
                return nb;
            /* `return f()` gives its frame up when both its caller and `f` are JS functions */
            if ((b->regvm_code[s->cur_pc] == ROP_tail_call || b->regvm_code[s->cur_pc] == ROP_tail_call_method) && nb != 0 &&
                (s->parent != JN_NONE || jit_frame_ok((void **)fp[0]) || act->js) && jit_bc_of(bt[nb - 1].func) != NULL)
                continue;
            memset(&bt[nb], 0, sizeof(bt[nb]));
            bt[nb].func = jit_loc(co, s->callee, fp, NULL, NULL, NULL, 0);
            if (JS_VALUE_GET_TAG(bt[nb].func) != JS_TAG_OBJECT)
                bt[nb].bc = b;              /* a closure that is not in memory has no value here */
            bt[nb].is_constructor = (s->flags & JSF_CTOR) != 0;
#if QJS_EMBED
            /* an object that has not been made: one of the same class stands for it. Of a poll all such objects are listed, in any order */
            if (JLOC_KIND(s->thisv) == JL_VOBJ) {
                uint32_t i;

                for (i = 0; i < s->nv; i++) {
                    const JSJitVObj *o = &co->vobjs[s->vfirst + i];

                    if (o->id == JLOC_IDX(s->thisv) && JV_PLAIN(o->shape))
                        bt[nb].receiver_shape = co->refs.sh[o->shape];
                }
            }
            bt[nb].receiver = JLOC_KIND(s->thisv) == JL_VOBJ ? JS_UNINITIALIZED : jit_loc(co, s->thisv, fp, NULL, NULL, NULL, 0);
#endif
            bt[nb].rpc = b->jit != NULL && b->jit->state == JIT_REFUSED && b->jit->sup == 4 ? -1 : regvm_loop_place(b, s->cur_pc);
            nb++;
        }
    }
    return nb;
}

/* The JS version of a builtin shows as the builtin, and that of a call not at all. Returns how many frames are left. */
static int js_jit_bt_builtins(JSRuntime *rt, JSRegBtFrame *bt, int nb)
{
    const JSJit *J = rt->jit;
    int i, k;

    for (i = 0; i < nb; i++) {
        const JSFunctionBytecode *b = bt[i].bc != NULL ? bt[i].bc : jit_bc_of(bt[i].func);

        if (b == NULL || b->jit == NULL || b->jit->state != JIT_REFUSED || b->jit->sup != 4)
            continue;
        for (k = 0; k < (int)countof(J->selfs) && jit_bc_of(J->selfs[k]) != b; k++)
            ;
        if (k == JIT_SELF_ASYNC) {
            memmove(&bt[i], &bt[i + 1], sizeof(bt[0]) * (size_t)(nb - i - 1));
            nb--;
            i--;
            continue;
        }
        if (k == countof(J->selfs) || JS_VALUE_GET_TAG(J->selfb[k]) != JS_TAG_OBJECT)
            continue;
        bt[i].func = J->selfb[k];
        /* the one of a constructor is for `new` alone */
        if (JS_IS_CTOR(JS_VALUE_GET_OBJ(J->selfb[k])))
            bt[i].is_constructor = true;
        bt[i].bc = NULL;
        bt[i].program = NULL;
        bt[i].cur_pc = NULL;
        bt[i].rpc = -1;
    }
    return nb;
}

#if JS_ENABLE_DEBUGGER
/* The debugger's walk (js_debug_walk_next): the next function that runs in compiled code and is further in than the interpreter's frame the walk
   comes to next. */
static bool js_jit_debug_step(JSRuntime *rt, JSDebugWalk *w, JSDebugFrame *out)
{
    const JSJitCode *co;
    const JSJitSnap *s;
    JSJitSnap level;
    uint32_t pos, vals;
    int op;

    (void)rt;
    for (;;) {
        if (!w->in_act) {
            if (w->act == NULL || ((w->it.light != NULL || w->it.sf != NULL) && !js_jit_act_at(w->act, w->it.light, w->it.light ? NULL : w->it.sf)))
                return false;
            w->fp = jit_act_top(w->act, w->inner);
            w->in_act = true;
            w->in_frame = false;
        }
        if (!w->in_frame) {
            if (!jit_frame_ok(w->fp)) {
                w->inner = w->act;
                w->act = w->act->prev;
                w->in_act = false;
                continue;
            }
            co = (const JSJitCode *)w->fp[-1];
            if (co == NULL) {
                w->fp = (void **)w->fp[0];      /* its functions have interpreter frames by now */
                continue;
            }
            w->pos = co->sites[(uint32_t)(uintptr_t)w->fp[-2]].bt;
            w->vals = co->sites[(uint32_t)(uintptr_t)w->fp[-2]].snap;
            w->in_frame = true;
        }
        if (w->pos == JN_NONE) {
            w->fp = (void **)w->fp[0];
            w->in_frame = false;
            continue;
        }
        co = (const JSJitCode *)w->fp[-1];
        pos = w->pos;
        vals = w->vals;
        level = jit_snap(co, pos);
        s = &level;
        w->pos = s->parent;
        if (vals != JN_NONE) {
            JSJitSnap shown = jit_snap(co, vals);

            w->vals = shown.parent;
            if (shown.fn != s->fn)
                vals = JN_NONE;
        }
        memset(out, 0, sizeof(*out));
        out->co = co;
        out->fp = w->fp;
        out->pos = pos;
        out->vals = vals;
        if (s->parent == JN_NONE && co->framed) {
            w->act->f->cap_ip = co->fns[s->fn]->regvm_code + regvm_loop_place(co->fns[s->fn], s->cur_pc);     /* the interpreter's frame is the entry for this one */
            w->under = *out;
            continue;
        }
        out->cb = co->fns[s->fn];
        op = out->cb->regvm_code[s->cur_pc];
        /* `return f()` gives its frame up when both its caller and `f` are JS functions */
        if ((op == ROP_tail_call || op == ROP_tail_call_method) && w->after_js && (s->parent != JN_NONE || jit_frame_ok((void **)w->fp[0]) || w->act->js))
            continue;
        w->after_js = true;
        return true;
    }
}

/* Is it the JS version of a builtin? */
static bool js_jit_debug_builtin(const JSFunctionBytecode *b)
{
    return b->jit != NULL && b->jit->state == JIT_REFUSED && b->jit->sup == 4;
}

static int js_jit_debug_pc(const JSDebugFrame *f) { return regvm_loop_place(f->cb, jit_snap((const JSJitCode *)f->co, f->pos).cur_pc); }

static JSValue js_jit_debug_callee(const JSDebugFrame *f)
{
    const JSJitCode *co = (const JSJitCode *)f->co;
    JSValue v = jit_loc(co, jit_snap(co, f->pos).callee, f->fp, NULL, NULL, NULL, 0);

    return jit_bc_of(v) == f->cb ? v : JS_UNDEFINED;
}

static void js_jit_invalidate(JSRuntime *rt, void *code);

static uint32_t jit_debug_level(const JSJitCode *co, uint32_t sn)
{
    uint32_t n = 0;

    while ((sn = jit_snap(co, sn).parent) != JN_NONE)
        n++;
    return n;
}

/* Does the function assign to its argument `i`? */
static bool jit_debug_sets_arg(JSRuntime *rt, const JSFunctionBytecode *b, uint32_t i)
{
    int pc, n;

    for (pc = 0; pc < b->regvm_len; pc += 1 + n) {
        int op = b->regvm_code[pc];

        if ((op == ROP_put_arg || op == ROP_put_arg_xfer) && get_u16(b->regvm_code + pc + 1) == i)
            return true;
        n = regvm_rop_wsize(rt->regvm_rop_info, op);
        if (n < 0)
            return true;
    }
    return false;
}

/* The arguments and variables that can be told while the function runs in compiled code, into `out`; the others stay as they are. `args` and `vars`: what
   the interpreter's frame under it has, whose captured variables are the real ones. */
static void js_jit_debug_values(JSRuntime *rt, const JSDebugFrame *f, const JSFunctionBytecode *b, const JSValue *args, const JSValue *vars, int nvars, JSValue *out)
{
    const JSJitCode *co = (const JSJitCode *)f->co;
    const uint32_t *w;
    uint32_t i, na = b->arg_count;
    JSJitSnap s;

    if (jit_snap(co, f->pos).parent == JN_NONE) {
        for (i = 0; i < na; i++)
            if (b->vardefs[i].is_captured ? f->cb == NULL : !jit_debug_sets_arg(rt, b, i))
                out[i] = (f->cb == NULL ? args : JIT_ARGS(f->fp))[i];
        for (i = 0; f->cb == NULL && (int)i < nvars; i++)
            if (b->vardefs[na + i].is_captured)
                out[na + i] = vars[i];
    }
    if (f->vals == JN_NONE)
        return;
    s = jit_snap(co, f->vals);
    w = &co->words[s.first];
    for (i = 0; i < s.n; i++, w += 2) {
        uint32_t d = JD_IDX(w[0]);
        int kind = JLOC_KIND(w[1]);
        JSValue v;

        /* what is not in memory cannot be told */
        if (kind == JL_GPR || kind == JL_FPR || kind == JL_VOBJ || JD_KIND(w[0]) == JD_REG)
            continue;
        v = jit_loc(co, w[1], f->fp, NULL, NULL, NULL, 0);
        if (JD_KIND(w[0]) == JD_MORE) {
            d = JD_IDX2(w[0]);
            if (JD_KIND2(w[0]) == JD_CELLV && d < b->var_count)
                out[na + d] = *((JSVarRef *)JS_VALUE_GET_PTR(v))->pvalue;
            else if (JD_KIND2(w[0]) == JD_CELLA && d < na)
                out[d] = *((JSVarRef *)JS_VALUE_GET_PTR(v))->pvalue;
        } else if (JD_KIND(w[0]) == JD_VAR) {
            if (d < b->var_count)
                out[na + d] = v;
        } else if (d < na) {
            out[d] = v;
        }
    }
    for (const JSJitWrite *d = rt->jit->writes; d != NULL; d = d->next)
        if (d->fp == f->fp && d->level == jit_debug_level(co, f->pos))
            out[d->is_arg ? d->i : na + d->i] = d->v;
}

/* A debugger writes argument or variable `i` of a function that runs in compiled code. `var`: its place in the interpreter's frame under that, or NULL.
   False: the code keeps no such variable any more. */
static bool js_jit_debug_write(JSContext *ctx, const JSDebugFrame *f, const JSFunctionBytecode *b, int is_arg, uint32_t i, JSValue *var, JSValueConst value)
{
    JSRuntime *rt = ctx->rt;
    JSJitCode *co = (JSJitCode *)f->co;
    uint32_t k, level = jit_debug_level(co, f->pos);
    bool outer = jit_snap(co, f->pos).parent == JN_NONE, known = false;
    JSJitWrite *d;

    if (f->vals != JN_NONE) {
        const JSJitSnap s = jit_snap(co, f->vals);
        const uint32_t *w = &co->words[s.first];

        for (k = 0; k < s.n; k++, w += 2) {
            if (JD_KIND(w[0]) == JD_MORE) {
                if (JD_IDX2(w[0]) == i && JD_KIND2(w[0]) == (is_arg ? JD_CELLA : JD_CELLV) && JLOC_KIND(w[1]) != JL_GPR && JLOC_KIND(w[1]) != JL_VOBJ) {
                    set_value(ctx, ((JSVarRef *)JS_VALUE_GET_PTR(jit_loc(co, w[1], f->fp, NULL, NULL, NULL, 0)))->pvalue, js_dup(value));
                    return true;
                }
            } else if (JD_KIND(w[0]) == (is_arg ? JD_ARG : JD_VAR) && JD_IDX(w[0]) == i) {
                known = true;
            }
        }
    }
    if (outer && f->cb == NULL && var != NULL) {
        set_value(ctx, var, js_dup(value));
        known = true;
    } else if (outer && f->cb != NULL && is_arg) {
        known = true;
    }
    if (b->vardefs[is_arg ? i : b->arg_count + i].is_captured)
        return known;
    if (!known)
        return false;
    for (d = rt->jit->writes; d != NULL && !(d->fp == f->fp && d->level == level && d->is_arg == is_arg && d->i == i); d = d->next)
        ;
    if (d == NULL) {
        d = js_malloc_rt(rt, sizeof(*d));
        if (d == NULL)
            return false;
        d->fp = f->fp;
        d->level = level;
        d->i = i;
        d->is_arg = is_arg;
        d->v = JS_UNDEFINED;
        d->next = rt->jit->writes;
        rt->jit->writes = d;
    }
    if (outer && f->cb != NULL && is_arg)
        JIT_ARGS(f->fp)[i] = value;     /* the write keeps it alive as long as the frame is there */
    set_frame_value(ctx, &d->v, js_dup(value));
    js_jit_invalidate(rt, co);
    return true;
}

static bool js_debug_cleans_up(JSRuntime *rt, const JSFunctionBytecode *b, int pc);
/* Is a `catch` open where the function is, in what compiled code says about its control stack? */
static bool js_jit_debug_catches(const JSDebugFrame *f, const JSFunctionBytecode *b)
{
    const JSJitCode *co = (const JSJitCode *)f->co;
    const JSJitSnap s = jit_snap(co, f->vals);
    const uint32_t *w = &co->words[s.first];
    uint32_t i;

    for (i = 0; i < s.n; i++, w += 2)
        if (JD_KIND2(w[0]) == JD_CTL && (JD_IDX2(w[0]) & 3) == JDC_WHAT && JLOC_KIND(w[1]) == JL_CONST) {
            int32_t c = JS_VALUE_GET_INT(jit_loc(co, w[1], f->fp, NULL, NULL, NULL, 0));

            if (JJ_CTL_KIND(c) == JCK_CATCH && !js_debug_cleans_up(b->realm->rt, b, (int)JJ_CTL_PC(c)))
                return true;
        }
    return false;
}
#endif

/* ---- entering ---- */

/* Is there too little of the C stack left for compiled code? The interpreter runs the call then. The entry tests the limit again, with the
   size of its frame; the distance kept here makes that fail only for the largest. */
static inline int js_jit_deep(JSRuntime *rt)
{
    uintptr_t lim = rt->jit->stack_limit;

    return unlikely(lim != 0 && (uintptr_t)js_get_stack_pointer() < lim + 4096);
}

static bool js_jit_room(JSRuntime *rt) { return !js_jit_deep(rt); }

static inline __attribute__((always_inline)) JSValue jit_enter_as(JSContext *ctx, JSJitCode *co, JSObject *fn, JSValue this_obj, JSValue *argv,
                                                                  JSRegRun *f, JSJitAct *a, int js, int gen)
{
    JSRuntime *rt = ctx->rt;
    JSValue rv;

    a->prev = rt->jit_act;
    a->prev_fp = a->prev ? (void **)a->prev->ctx->jit_fp : NULL;
    a->ctx = ctx;
    a->saved = ctx->jit_fp;
    a->cur = rt->regvm_cur;
    a->sf = rt->current_stack_frame;
    a->f = f;
    a->how = ACT_RETURN;
    a->js = (uint8_t)js;
    a->gen = (uint8_t)gen;
    a->pc = 0;
    ctx->jit_fp = NULL;
    ctx->jit_osr = f;
    rt->jit_act = a;
    rv = rt->jit->thunk(ctx, JIT_OBJVAL(fn), this_obj, argv, co->b->arg_count, co->code);
    rt->jit_act = a->prev;
    ctx->jit_fp = a->saved;
    return rv;
}

static JSValue jit_enter(JSContext *ctx, JSJitCode *co, JSObject *fn, JSValue this_obj, JSValue *argv, JSRegRun *f, JSJitAct *a, int js)
{
    return jit_enter_as(ctx, co, fn, this_obj, argv, f, a, js, 0);
}

static inline uint8_t *jit_code_at(const JSFunctionBytecode *b, uint32_t pc);

/*
 * The code a parked coroutine goes on in: behind its `yield` or `await`, or at the start of a function that has not run yet. NULL: the
 * interpreter takes it.
 */
static inline __attribute__((always_inline)) JSJitCode *jit_co_code(JSContext *ctx, const JSStackFrame *sf, int start)
{
    JSRuntime *rt = ctx->rt;
    JSFunctionBytecode *b = JS_VALUE_GET_OBJ(sf->cur_func)->u.func.function_bytecode;
    const uint8_t *ip = sf->cur_pc;
    JSJitCode *co, **last;
    uint32_t pc;

    if (b->jit == NULL || b->jit->code == NULL || ctx->interrupt_counter <= 1 ||
        (b->regvm_pic == NULL && b->regvm_pic_count != 0))
        return NULL;
    if (start)
        pc = (uint32_t)(ip - b->regvm_code);        /* a generator that has not run yet stands behind its `initial_yield` */
    else if (sf->cur_sp == sf->var_buf + b->var_count)
        pc = 0;
    else if (ip != NULL && (*ip == ROP_yield || *ip == ROP_await))
        pc = (uint32_t)(ip - b->regvm_code) + (*ip == ROP_yield ? 7 : 5);
    else
        return NULL;
    last = &b->jit->gen[pc * 0x9e3779b1u >> 28];
    co = *last;
    if (co == NULL || co->pc != pc || co->dead) {
        for (co = b->jit->code; co != NULL; co = co->next)
            if (co->framed && !co->dead && co->code != NULL && co->pc == pc)
                break;
        if (co == NULL)
            return NULL;
        *last = co;
    }
    return js_check_stack_overflow(rt, 0) || js_jit_deep(rt) ? NULL : co;
}

/* What a generator that stands at a `yield` of compiled code is resumed with: the same record each time, and where to go on. */
typedef struct JSJitCo {
    JSRegRun run;               /* first: jh_park finds the rest by it */
    const uint8_t *ip;          /* the `yield` the rest belongs to; NULL: none of it is valid */
    JSValue *hs;
    uint64_t held;              /* the registers that can hold something else than undefined */
    uint32_t pc;                /* the place behind it */
    uint16_t sent_at, magic_at; /* byte offsets of the registers it sets */
    uint8_t k;                  /* the place's entry in JSJitFn.gen */
} JSJitCo;

/* Most generators run a few steps only, so the records go from one to the next. */
static JSJitCo *jit_co_take(JSRuntime *rt)
{
    JSJit *J = rt->jit;

    return likely(J->nco_spare != 0) ? J->co_spare[--J->nco_spare] : js_malloc_rt(rt, sizeof(JSJitCo));
}

static void js_jit_co_free(JSRuntime *rt, JSJitCo *r)
{
    JSJit *J = rt->jit;

    if (J != NULL && J->mode != JS_JIT_OFF && J->nco_spare < countof(J->co_spare))
        J->co_spare[J->nco_spare++] = r;
    else
        js_free_rt(rt, r);
}

static void jit_co_note(JSAsyncFunctionState *s, const uint8_t *ip)
{
    JSJitCo *r = s->jit_co;

    r->ip = NULL;
    if (*ip != ROP_yield && *ip != ROP_await)
        return;
    r->pc = (uint32_t)(ip - r->run.b->regvm_code) + (*ip == ROP_yield ? 7 : 5);
    r->k = (uint8_t)(r->pc * 0x9e3779b1u >> 28);
    r->sent_at = regvm_ld_u16(ip + 3);
    r->magic_at = *ip == ROP_yield ? regvm_ld_u16(ip + 5) : r->sent_at;     /* an `await` has none: the value is written behind it */
    r->held = s->frame.rv_live & ~((uint64_t)1 << 63);
    r->ip = ip;
}

/* Compiled code gave up a coroutine it was in, or came to its end or to an exception: the interpreter goes on. */
static __attribute__((noinline)) JSValue jit_co_end(JSContext *ctx, JSAsyncFunctionState *s, JSRegRun *f, const JSJitAct *a, JSValue rv)
{
    JSFunctionBytecode *b = f->b;
    uint8_t *ip;

    f->jk = JIT_IS_PROF(b->jit->state) ? (const void *)regvm_prof_table : js_jit_plain_tab(b);
    if (a->how == ACT_THROW) {
        f->cap_ip = b->regvm_code + a->pc;
        ip = NULL;
    } else {
        if (a->how == ACT_CONT) {
            ip = jit_code_at(b, a->pc);
        } else {
            f->fr[0] = rv;
            ip = (uint8_t *)jit_return_code;
        }
        if (regvm_is_threaded[*ip])
            ip = REGVM_GO(ip, f->fr, f, b->realm, f->jk);
    }
    return js_regvm_generator_end(ctx, s, &s->frame, b, ip, f);
}

/*
 * Run a coroutine in that code, without the interpreter; `sent` is what it was resumed with. 1: it is parked again, with only the registers
 * kept that the code behind that place needs, and *pv is the value it handed over, which is borrowed. 0: *pv is what the interpreter's resume
 * returns.
 */
static inline __attribute__((always_inline)) int jit_co_run(JSContext *ctx, JSAsyncFunctionState *s, JSJitCode *co, JSValue sent, JSValue *pv, int start)
{
    JSRuntime *rt = ctx->rt;
    JSStackFrame *sf = &s->frame;
    JSObject *p = JS_VALUE_GET_OBJ(sf->cur_func);
    JSFunctionBytecode *b = p->u.func.function_bytecode;
    uint8_t *ip = sf->cur_pc;
    JSValue *regs, *hs, rv;
    uint32_t i, n;
    uint64_t live;
    JSRegRun own, *r = &own;
    JSJitCo *c = NULL;
    JSJitAct a;

    ctx->interrupt_counter--;
    if (b->func_kind != JS_FUNC_NORMAL && (s->jit_co != NULL || (s->jit_co = jit_co_take(rt)) != NULL)) {
        c = s->jit_co;
        c->ip = NULL;
        r = &c->run;
    }
    n = (uint32_t)regvm_frame_regs(b);
    regs = sf->var_buf + b->var_count;
    hs = regs + n;
    s->throw_flag = false;
    gcp_runs(rt, sf->cur_gc_obj);
    sf->cur_sp = NULL;
    sf->cur_pc = NULL;
    sf->prev_frame = rt->current_stack_frame;
    regvm_light_seal(rt, rt->regvm_cur);
    sf->rv_light = rt->regvm_cur;
    rt->regvm_cur = NULL;
    rt->current_stack_frame = sf;
    sf->rv_rec = r;
    live = sf->rv_live;
    sf->rv_live = 0;
    if (co->pc == 0) {
        for (i = 0; i < n + REGVM_HS; i++)
            regs[i] = JS_UNDEFINED;
        hs[0] = js_int32(0);
        sf->rv_owns_regs = 0;
    } else {
        /* what the frame owned while it was parked it only borrows now */
        if (sf->rv_owns_regs) {
            sf->rv_owns_regs = 0;
            if (live != 0)
                for (live &= ~((uint64_t)1 << 63); live != 0; live &= live - 1)
                    REG_ADOPT(rt, regs[ctz64(live)]);
            else
                for (i = 0; i <= n; i++)
                    REG_ADOPT(rt, regs[i]);
        }
        if (!start) {
            *(JSValue *)((uint8_t *)regs + regvm_ld_u16(ip + 3)) = sent;
            if (*ip == ROP_yield)
                *(JSValue *)((uint8_t *)regs + regvm_ld_u16(ip + 5)) = js_int32(0);     /* GEN_MAGIC_NEXT */
        }
    }
    r->cap_ip = NULL;
    r->caller = NULL;
    r->top = NULL;
    r->ret_ip = NULL;
    r->ret_dst = 0;
    r->local_count = 0;
    r->resume_marker = NULL;
    r->caller_ctx = ctx;
    r->ctx = b->realm;
    r->b = b;
    r->pic = b->regvm_pic;
    r->sf = sf;
    r->func = p;
    r->var_refs = p->u.func.var_refs;
    r->this_obj = s->this_val;
    r->new_target = r->ret = r->set_v = JS_UNDEFINED;
    r->argc = s->argc;
    r->argv = r->arg_buf = r->local_buf = sf->arg_buf;
    r->var_buf = sf->var_buf;
    r->ctl = (JSRegCtl *)(sf->var_refs + b->var_ref_count);
    r->nctl = JS_VALUE_GET_INT(hs[0]);
    r->flags = JS_CALL_FLAG_GENERATOR;
    r->fr = regs;
    r->arg_owned = 1;
    co->pins++;
    rv = jit_enter_as(b->realm, co, p, r->this_obj, r->arg_buf, r, &a, 0, 1);
    co->pins--;
    if (likely(a.gen == 2)) {
        sf->cur_pc = b->regvm_code + a.pc;
        sf->cur_sp = hs + REGVM_HS - 1;
        hs[0] = js_int32(r->nctl);
        rt->regvm_cur = sf->rv_light;
        rt->current_stack_frame = sf->prev_frame;
        *pv = a.val;
        if (c != NULL) {
            c->hs = hs;
            jit_co_note(s, sf->cur_pc);
        }
        return 1;
    }
    *pv = jit_co_end(ctx, s, r, &a, rv);
    return 0;
}

/* A step of a coroutine whose last one parked it in compiled code: what jit_co_run would set up is there from then. 0: something is
   different this time, and nothing was done. Else what js_jit_gen_step gives back. */
static inline __attribute__((always_inline)) int jit_co_again(JSContext *ctx, JSAsyncFunctionState *s, JSValue sent, JSValue *pv)
{
    JSJitCo *r = s->jit_co;
    JSRuntime *rt = ctx->rt;
    JSStackFrame *sf = &s->frame;
    JSFunctionBytecode *b;
    JSRegRun *f;
    JSJitCode *co;
    JSValue *regs, rv;
    uint64_t live;
    JSJitAct a;

    if (r == NULL || r->ip != sf->cur_pc)
        return 0;
    f = &r->run;
    b = f->b;
    co = b->jit->gen[r->k];
    /* without rv_live the interpreter parked it, at the same `yield`: the frame owns every register then, and any can hold something */
    if (unlikely(co == NULL || co->pc != r->pc || co->dead || ctx->interrupt_counter <= 1 || b->regvm_pic != f->pic || !sf->rv_owns_regs || sf->rv_live == 0 ||
                 s->throw_flag || js_check_stack_overflow(rt, 0) || js_jit_deep(rt)))
        return 0;
    ctx->interrupt_counter--;
    regs = f->fr;
    gcp_runs(rt, sf->cur_gc_obj);
    sf->cur_sp = NULL;
    sf->cur_pc = NULL;
    sf->prev_frame = rt->current_stack_frame;
    regvm_light_seal(rt, rt->regvm_cur);
    sf->rv_light = rt->regvm_cur;
    rt->regvm_cur = NULL;
    rt->current_stack_frame = sf;
    sf->rv_rec = f;
    live = sf->rv_live & ~((uint64_t)1 << 63);
    sf->rv_live = 0;
    sf->rv_owns_regs = 0;
    for (; live != 0; live &= live - 1)
        REG_ADOPT(rt, regs[ctz64(live)]);
    *(JSValue *)((uint8_t *)regs + r->magic_at) = js_int32(0);      /* GEN_MAGIC_NEXT */
    *(JSValue *)((uint8_t *)regs + r->sent_at) = sent;
    f->cap_ip = NULL;
    f->caller_ctx = ctx;
    f->set_v = JS_UNDEFINED;
    co->pins++;
    r->held |= (uint64_t)1 << (r->sent_at / sizeof(JSValue)) | (uint64_t)1 << (r->magic_at / sizeof(JSValue));
    rv = jit_enter_as(b->realm, co, f->func, f->this_obj, f->arg_buf, f, &a, 0, 3);
    co->pins--;
    if (likely(a.gen == 2)) {
        uint8_t *ip = b->regvm_code + a.pc;

        sf->cur_pc = ip;
        sf->cur_sp = r->hs + REGVM_HS - 1;
        r->hs[0] = js_int32(f->nctl);
        rt->regvm_cur = sf->rv_light;
        rt->current_stack_frame = sf->prev_frame;
        if (ip != r->ip)
            jit_co_note(s, ip);
        else
            r->held = sf->rv_live & ~((uint64_t)1 << 63);
        *pv = a.val;
        return 1;
    }
    r->ip = NULL;                       /* the interpreter changes the record */
    *pv = jit_co_end(ctx, s, f, &a, rv);
    return 2;
}

/* Resume a generator that waits at a `yield`. 0: it has no code, and nothing was done. Else what js_generator_ran says about the end, plus
   one, and the value, which is borrowed. */
static int js_jit_gen_step(JSContext *ctx, JSGeneratorData *s, JSValueConst sent, JSValue *pv)
{
    int start = s->state == JS_GENERATOR_STATE_SUSPENDED_START, k;
    JSJitCode *co;
    JSValue rv;
    int done;

    if (!start) {
        s->state = JS_GENERATOR_STATE_EXECUTING;
        k = jit_co_again(ctx, &s->func_state, (JSValue)sent, pv);
        s->state = JS_GENERATOR_STATE_SUSPENDED_YIELD;
        if (likely(k == 1))
            return 1;
        if (k == 2)
            goto ended;
    }
    co = s->func_state.frame.cur_pc != NULL && (start || *s->func_state.frame.cur_pc == ROP_yield) ? jit_co_code(ctx, &s->func_state.frame, start) : NULL;
    if (co == NULL || co->pc == 0)
        return 0;
    s->state = JS_GENERATOR_STATE_EXECUTING;
    if (likely(jit_co_run(ctx, &s->func_state, co, (JSValue)sent, pv, start))) {
        s->state = JS_GENERATOR_STATE_SUSPENDED_YIELD;
        return 1;
    }
ended:
    rv = js_generator_ran(ctx, s, *pv, &done);
    REG_ADOPT(ctx->rt, rv);
    *pv = rv;
    return 1 + done;
}

/* Start an async function, or go on behind its `await`. 0: it has no code, and nothing was done. 1: it waits again, for *pv, which is
   borrowed. 2: *pv is what the interpreter's resume returns. */
static int js_jit_async_step(JSContext *ctx, JSAsyncFunctionState *s, JSValue *pv)
{
    JSStackFrame *sf = &s->frame;
    JSValue sent = JS_UNDEFINED;
    JSJitCode *co;

    if (s->jit_co != NULL && s->jit_co->ip != NULL && s->jit_co->ip == sf->cur_pc) {
        JSValue *at = &sf->cur_sp[-1];
        int k;

        sent = *at;
        *at = JS_UNDEFINED;
        k = jit_co_again(ctx, s, sent, pv);
        if (likely(k != 0)) {
            REG_ADOPT(ctx->rt, sent);
            return k;
        }
        *at = sent;
        sent = JS_UNDEFINED;
    }
    co = jit_co_code(ctx, sf, 0);
    if (co == NULL || (co->pc != 0 && *sf->cur_pc != ROP_await))
        return 0;
    if (co->pc != 0) {
        sent = sf->cur_sp[-1];
        sf->cur_sp[-1] = JS_UNDEFINED;
        REG_ADOPT(ctx->rt, sent);
    }
    return jit_co_run(ctx, s, co, sent, pv, 0) ? 1 : 2;
}

/* The same for an async generator, which stands at a `yield` or an `await`, or with `start` where its body begins. */
static int js_jit_async_gen_step(JSContext *ctx, JSAsyncFunctionState *s, bool start, JSValue *pv)
{
    JSStackFrame *sf = &s->frame;
    const uint8_t *ip = sf->cur_pc;
    const int yields = !start && ip != NULL && *ip == ROP_yield;
    JSValue sent = JS_UNDEFINED;
    JSJitCode *co;

    if (ip == NULL || (!start && !yields && *ip != ROP_await) || (yields && JS_VALUE_GET_INT(sf->cur_sp[-1]) != GEN_MAGIC_NEXT))
        return 0;
    if (!start && s->jit_co != NULL && s->jit_co->ip != NULL) {
        /* where js_await_then_yield went on to the `yield` the record is for the `await` before it, with the same registers */
        if (yields && ip == s->jit_co->ip + 5 && sf->rv_live != 0)
            jit_co_note(s, ip);
        if (s->jit_co->ip == ip) {
            JSValue *at = &sf->cur_sp[-1 - yields], magic = sf->cur_sp[-1];
            int k;

            if (yields)
                sf->cur_sp[-1] = JS_UNDEFINED;
            sent = *at;
            *at = JS_UNDEFINED;
            k = jit_co_again(ctx, s, sent, pv);
            if (likely(k != 0)) {
                REG_ADOPT(ctx->rt, sent);
                return k;
            }
            *at = sent;
            if (yields)
                sf->cur_sp[-1] = magic;
            sent = JS_UNDEFINED;
        }
    }
    co = jit_co_code(ctx, sf, start);
    if (co == NULL || co->pc == 0)
        return 0;
    if (!start) {
        if (yields)
            sf->cur_sp[-1] = JS_UNDEFINED;
        sent = sf->cur_sp[-1 - yields];
        sf->cur_sp[-1 - yields] = JS_UNDEFINED;
        REG_ADOPT(ctx->rt, sent);
    }
    return jit_co_run(ctx, s, co, sent, pv, start) ? 1 : 2;
}

/* Call a function that has code of its own for any caller, with all of its parameters given; `js`: a JS function makes the call. The result is
   borrowed. */
static inline __attribute__((always_inline)) JSValue jit_call_full(JSContext *ctx, JSObject *fn, JSValue this_obj, JSValue *argv, JSValue *given, int argc,
                                                                   int js)
{
    JSFunctionBytecode *b = fn->u.func.function_bytecode;
    JSJitAct a;

    a.argc = argc;
    a.argv = given;
    regvm_light_seal(ctx->rt, ctx->rt->regvm_cur);
    return jit_enter_as(b->realm, b->jit_opt, fn, this_obj, argv, NULL, &a, js, 0);
}

/* The same with fewer arguments than it has parameters. */
static __attribute__((noinline)) JSValue jit_call_padded(JSContext *ctx, JSObject *fn, JSValue this_obj, JSValue *argv, int argc, int js)
{
    JSFunctionBytecode *b = fn->u.func.function_bytecode;
    JSValue pad[JJ_MAX_CALL_ARGS];
    int i;

    for (i = 0; i < argc; i++)
        pad[i] = argv[i];
    for (; i < b->arg_count; i++)
        pad[i] = JS_UNDEFINED;
    return jit_call_full(ctx, fn, this_obj, pad, argv, argc, js);
}

static JSValue js_jit_call(JSContext *ctx, JSObject *fn, JSValue this_obj, JSValue *argv, int argc, int js)
{
    if (unlikely(argc < fn->u.func.function_bytecode->arg_count))
        return jit_call_padded(ctx, fn, this_obj, argv, argc, js);
    return jit_call_full(ctx, fn, this_obj, argv, argv, argc, js);
}

/* The same for the engine's general call: JS_UNINITIALIZED when it has to be made another way. */
static JSValue js_jit_call_entry(JSContext *ctx, JSObject *co, JSValue this_obj, JSValue *argv, int argc, int js)
{
    JSFunctionBytecode *b = co->u.func.function_bytecode;

    if (b->jit->ctor)
        return JS_UNINITIALIZED;            /* only `new` may call it: the general call throws */
    if (unlikely(js_poll_interrupts(ctx)))
        return JS_EXCEPTION;
    if (unlikely(b->jit_opt == NULL) || js_jit_deep(ctx->rt))
        return JS_UNINITIALIZED;
    if (unlikely(argc < b->arg_count))
        return jit_call_padded(ctx, co, this_obj, argv, argc, js);
    return jit_call_full(ctx, co, this_obj, argv, argv, argc, js);
}

/* The calls of a builtin (JSCallbackSite): what an entry notes about where it comes from is the same each time. */
static bool js_jit_site_open(JSContext *ctx, JSCallbackSite *s)
{
    JSRuntime *rt = ctx->rt;
    JSFunctionBytecode *b = s->b;
    JSJitAct *a = (JSJitAct *)(void *)s->act;

    _Static_assert(sizeof(JSJitAct) <= sizeof(s->act), "");
    if (b->jit->ctor)
        return false;
    regvm_light_seal(rt, rt->regvm_cur);
    a->prev = rt->jit_act;
    a->prev_fp = a->prev ? (void **)a->prev->ctx->jit_fp : NULL;
    a->ctx = b->realm;
    a->saved = b->realm->jit_fp;
    a->cur = rt->regvm_cur;
    a->sf = rt->current_stack_frame;
    a->f = NULL;
    a->js = 0;
    a->gen = 0;
    a->argc = s->argc;
    return true;
}

/* JS_UNINITIALIZED: it has to be made another way. The result is owned. */
static JSValue js_jit_site_call(JSContext *ctx, JSCallbackSite *s, JSValueConst *argv)
{
    JSRuntime *rt = ctx->rt;
    JSJitAct *a = (JSJitAct *)(void *)s->act;
    JSFunctionBytecode *b = s->b;
    JSContext *realm = b->realm;
    JSJitCode *co = b->jit_opt;
    JSValue *av = (JSValue *)argv, rv;

    if (unlikely(co == NULL) || unlikely(rt->jit_act != a->prev) || unlikely(rt->regvm_cur != a->cur) || unlikely(ctx->interrupt_counter <= 1) ||
        JS_QUIET(rt) || js_jit_deep(rt))
        return JS_UNINITIALIZED;
    ctx->interrupt_counter--;
    a->argv = av;
    if (unlikely(s->argc < b->arg_count)) {
        int i;

        av = s->pad;
        for (i = 0; i < s->argc; i++)
            av[i] = unsafe_unconst(argv[i]);
    }
    a->how = ACT_RETURN;
    a->pc = 0;
    realm->jit_fp = NULL;
    realm->jit_osr = NULL;
    rt->jit_act = a;
    rv = rt->jit->thunk(realm, s->func, s->this_obj, av, b->arg_count, co->code);
    rt->jit_act = a->prev;
    realm->jit_fp = a->saved;
    return js_dup(rv);
}

/* The same for the calls of different functions one after the other while nothing else runs. JS_UNINITIALIZED: it has to be made another way. The result is owned. */
static void js_jit_alone_open(JSRuntime *rt, uint64_t *act)
{
    JSJitAct *a = (JSJitAct *)(void *)act;

    _Static_assert(sizeof(JSJitAct) <= JS_JIT_ACT_WORDS * sizeof(uint64_t), "");
    assert(rt->jit_act == NULL && rt->current_stack_frame == NULL);
    a->prev = NULL;
    a->prev_fp = NULL;
    a->cur = rt->regvm_cur;
    a->sf = NULL;
    a->f = NULL;
    a->js = 0;
    a->gen = 0;
    a->argc = 1;
}

static JSValue js_jit_alone_call(JSContext *ctx, JSObject *fn, JSValue *argv, uint64_t *act)
{
    JSFunctionBytecode *b = fn->u.func.function_bytecode;
    JSJitAct *a = (JSJitAct *)(void *)act;
    JSContext *realm = b->realm;
    JSJitCode *co = b->jit_opt;
    JSRuntime *rt = ctx->rt;
    JSValue pad[8], *av = argv, rv;

    if (unlikely(co == NULL || b->jit_first || b->jit->ctor || b->arg_count > (int)countof(pad) || ctx->interrupt_counter <= 1) || js_jit_deep(rt))
        return JS_UNINITIALIZED;
#if QJS_EMBED
    if (unlikely(JS_RELAXED_LOAD(rt->embed.attention) != 0))
        return JS_UNINITIALIZED;
#endif
    ctx->interrupt_counter--;
    if (unlikely(b->arg_count > 1)) {
        int i;

        pad[0] = argv[0];
        for (i = 1; i < b->arg_count; i++)
            pad[i] = JS_UNDEFINED;
        av = pad;
    }
    a->argv = argv;
    a->ctx = realm;
    a->saved = realm->jit_fp;
    a->how = ACT_RETURN;
    a->pc = 0;
    realm->jit_fp = NULL;
    realm->jit_osr = NULL;
    rt->jit_act = a;
    rv = rt->jit->thunk(realm, JIT_OBJVAL(fn), JS_UNDEFINED, av, b->arg_count, co->code);
    rt->jit_act = NULL;
    realm->jit_fp = a->saved;
    return js_dup(rv);
}

/* The interpreter's own small frame for a function that has code, for when the code cannot be entered. NULL: it needs the other kind. */
static JSRegRun *jit_open_light(JSContext *ctx, JSRegRun *f, JSObject *co, int d, uint8_t *ret, JSValue *argv, int argc, JSValue this_obj)
{
    JSFunctionBytecode *b = co->u.func.function_bytecode;
    JSRegRun *nf;
    JSValue *regs;
    uint8_t *entry;

    if (!b->regvm_light || (b->regvm_pic == NULL && b->regvm_pic_count != 0))
        return NULL;
    nf = regvm_light_open(ctx, f, co, b, d, ret, argv, argc, this_obj, 0, 0, &entry, &regs, false);
    if (nf != NULL)
        nf->ret_ip = ret;
    return nf;
}

/* `return f(...)` in a small frame. It is not given up for f's, as a frame of the other kind is: the call returns to a `return`. */
static uint8_t *tail_from_light(JSContext *ctx, JSRegRun *f, JSValue callee, JSValue this_obj, JSValue *argv, int argc)
{
    JSFunctionBytecode *b = jit_bc_of(callee);
    JSValue rv;

    if (b != NULL && b->jit_opt == NULL && b->jit != NULL && !b->jit->ctor) {
        JSRegRun *nf = jit_open_light(ctx, f, JS_VALUE_GET_OBJ(callee), 0, (uint8_t *)jit_return_code, argv, argc, this_obj);

        if (nf != NULL)
            return nf->b->regvm_code;
    }
    rv = JS_CallInternal(ctx, callee, this_obj, JS_UNDEFINED, argc, vc(argv), 0);
    if (JS_IsException(rv))
        return NULL;
    f->fr[0] = rv;
    REG_ADOPT(ctx->rt, rv);
    return (uint8_t *)jit_return_code;
}

static __attribute__((noinline)) uint8_t *REGVM_CC regvm_t_tail_call_light(REGVM_ARGS)
{
    int m = *ip == ROP_tail_call_method;

    REGVM_CAPTURE_IP();
    ip = tail_from_light(ctx, f, FR(get_u16(ip + 1)), m ? FR(get_u16(ip + 3)) : JS_UNDEFINED, FRP(get_u16(ip + 3 + 2 * m)), ip[5 + 2 * m]);
    if (unlikely(ip == NULL)) {
        ip = (uint8_t *)f->cap_ip;
        T_FAIL();
    }
    if (ip != jit_return_code)
        f = ctx->rt->regvm_cur;             /* the callee's frame */
    __attribute__((musttail)) return REGVM_GO(ip, f->fr, f, ctx, f->jk);
}

/* A function that may have code made beforehand is called, by one of three instructions: what it needs is there now if it ever is. */
static __attribute__((noinline)) uint8_t *REGVM_CC regvm_t_call_first(REGVM_ARGS)
{
    JSFunctionBytecode *b = JS_VALUE_GET_OBJ(FR(T_REG(3)))->u.func.function_bytecode;
    int op = *ip;
    JSValue rv;

    REGVM_CAPTURE_IP();
    js_jit_first(ctx, b);
    if (!b->jit_first || b->jit_opt != NULL)
        __attribute__((musttail)) return regvm_threaded[op](REGVM_PASS);        /* the question is settled */
    if (op == ROP_construct) {
        if (regvm_record_eligible(b) && !b->is_derived_class_constructor)
            __attribute__((musttail)) return regvm_t_construct_record(REGVM_PASS);
        rv = JS_CallConstructorInternal(ctx, FR(T_REG(3)), FR(T_REG(5)), T_U8(9), vc(FRP(T_REG(7))), 0);
        if (JS_IsException(rv))
            T_FAIL();
        T_SET_NEXT_P(T_REG(1), rv, 10);
    }
    if (op == ROP_call_method || op == ROP_init_fields) {      /* the second has the operands of the first */
        if (regvm_record_eligible(b))
            __attribute__((musttail)) return regvm_t_call_method_record(REGVM_PASS);
        __attribute__((musttail)) return regvm_t_call_method_lazy(REGVM_PASS);
    }
    if (regvm_record_eligible(b))
        __attribute__((musttail)) return regvm_t_call_record(REGVM_PASS);
    __attribute__((musttail)) return regvm_t_call_lazy(REGVM_PASS);
}

static __attribute__((noinline)) uint8_t *REGVM_CC regvm_t_call_jit(REGVM_ARGS)
{
    JSObject *co = JS_VALUE_GET_OBJ(FR(T_REG(3)));
    JSValue rv;

    REGVM_CAPTURE_IP();
    if (unlikely(co->u.func.function_bytecode->jit->ctor))
        __attribute__((musttail)) return regvm_t_call_slow(REGVM_PASS);
    if (js_jit_deep(ctx->rt)) {
        JSRegRun *nf = jit_open_light(ctx, f, co, T_REG(1), ip + 8, FRP(T_REG(5)), T_U8(7), JS_UNDEFINED);

        if (nf != NULL)
            __attribute__((musttail)) return REGVM_GO(nf->b->regvm_code, nf->fr, nf, ctx, nf->jk);
        if (regvm_record_eligible(co->u.func.function_bytecode))
            __attribute__((musttail)) return regvm_t_call_record(REGVM_PASS);
        __attribute__((musttail)) return regvm_t_call_slow(REGVM_PASS);
    }
    rv = js_jit_call(ctx, co, JS_UNDEFINED, FRP(T_REG(5)), T_U8(7), 1);
    if (unlikely(JS_IsException(rv)))
        T_FAIL();
    T_SET_NEXT_B(T_REG(1), rv, 8);
}

static __attribute__((noinline)) uint8_t *REGVM_CC regvm_t_call_method_jit(REGVM_ARGS)
{
    JSObject *co = JS_VALUE_GET_OBJ(FR(T_REG(3)));
    JSValue rv;

    REGVM_CAPTURE_IP();
    if (unlikely(co->u.func.function_bytecode->jit->ctor))
        __attribute__((musttail)) return regvm_t_call_method_slow(REGVM_PASS);
    if (js_jit_deep(ctx->rt)) {
        JSRegRun *nf = jit_open_light(ctx, f, co, T_REG(1), ip + 10, FRP(T_REG(7)), T_U8(9), FR(T_REG(5)));

        if (nf != NULL)
            __attribute__((musttail)) return REGVM_GO(nf->b->regvm_code, nf->fr, nf, ctx, nf->jk);
        if (regvm_record_eligible(co->u.func.function_bytecode))
            __attribute__((musttail)) return regvm_t_call_method_record(REGVM_PASS);
        __attribute__((musttail)) return regvm_t_call_method_slow(REGVM_PASS);
    }
    rv = js_jit_call(ctx, co, FR(T_REG(5)), FRP(T_REG(7)), T_U8(9), 1);
    if (unlikely(JS_IsException(rv)))
        T_FAIL();
    T_SET_NEXT_B(T_REG(1), rv, 10);
}

/* `new` of a function with code, or super() to one; nt: new.target, a function with bytecode. The object, the call, and `this` unless the body returned an object. Owned, or an exception. */
/* The constructor of a derived class makes no object, super() does: its code gets new.target in the place of `this`. The result is not owned. */
static JSValue js_jit_construct_derived(JSContext *ctx, JSObject *co, JSValue nt, JSValue *argv, int argc)
{
    JSValue r = js_jit_call(ctx, co, nt, argv, argc, 1);

    if (nt == JIT_OBJVAL(co))
        js_learn_instance_cap(co->u.func.function_bytecode, r);     /* its own fields came after those super() saw */
    return r;
}

static JSValue js_jit_construct(JSContext *ctx, JSObject *co, JSValue nt, JSValue *argv, int argc)
{
    JSFunctionBytecode *b = JS_VALUE_GET_OBJ(nt)->u.func.function_bytecode;
    JSValue obj = js_create_from_ctor_cap_y(ctx, nt, JS_CLASS_OBJECT, JS_INST_ROOM(b), 1), rv;

    if (unlikely(JS_IsException(obj)))
        return obj;
    rv = js_jit_call(ctx, co, obj, argv, argc, 1);
    if (unlikely(JS_IsException(rv))) {
        REG_ADOPT(ctx->rt, obj);
        return rv;
    }
    if (JS_VALUE_GET_TAG(rv) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(rv) != JS_VALUE_GET_OBJ(obj)) {
        rv = js_dup(rv);
        REG_ADOPT(ctx->rt, obj);
        obj = rv;
    }
    if (nt == JIT_OBJVAL(co))
        js_learn_instance_cap(b, obj);
    return obj;
}

/* Reflect.construct of a function that has code, with a few arguments out of an array or an `arguments`: how the super call of a class compiled to
   functions is made. JS_UNINITIALIZED: not such a case. */
static JSValue js_jit_reflect_construct(JSContext *ctx, JSValueConst func, JSValueConst new_target, JSValueConst args)
{
    JSObject *co, *p;
    JSFunctionBytecode *b;
    JSValue v[JJ_MAX_CALL_ARGS], r;
    uint32_t i, n;

    if (JS_VALUE_GET_TAG(func) != JS_TAG_OBJECT || JS_VALUE_GET_TAG(args) != JS_TAG_OBJECT || jit_bc_of((JSValue)new_target) == NULL ||
        JS_CLASS(co = JS_VALUE_GET_OBJ(func)) != JS_CLASS_BYTECODE_FUNCTION || !JS_IS_CTOR(co))
        return JS_UNINITIALIZED;
    b = co->u.func.function_bytecode;
    p = JS_VALUE_GET_OBJ(args);
    if (b->is_derived_class_constructor || !js_jit_new_enters(b) || b->realm != ctx || b->jit_opt == NULL || js_jit_deep(ctx->rt) ||
        !(JS_CLASS(p) == JS_CLASS_ARRAY || JS_CLASS(p) == JS_CLASS_ARGUMENTS) || !JO_W(p)->fast_array || JS_HOLEY(p) || !JS_ARR_GENERIC(p) ||
        (n = p->u.array.count) > countof(v) || JS_SHAPE(p)->prop_count == 0 || get_shape_prop(JS_SHAPE(p))[0].atom != JS_ATOM_length ||
        (get_shape_prop(JS_SHAPE(p))[0].flags & JS_PROP_TMASK) != 0 || JS_VALUE_GET_TAG(JS_PROPS(p)[0].u.value) != JS_TAG_INT ||
        (uint32_t)JS_VALUE_GET_INT(JS_PROPS(p)[0].u.value) != n || ctx->interrupt_counter <= 1)
        return JS_UNINITIALIZED;
    ctx->interrupt_counter--;
    for (i = 0; i < n; i++)
        v[i] = js_dup(JS_ARR_VALS_RD(p)[i]);
    r = js_jit_construct(ctx, co, (JSValue)new_target, v, (int)n);
    while (n != 0)
        JS_FreeValue(ctx, v[--n]);
    return r;
}

static __attribute__((noinline)) uint8_t *REGVM_CC regvm_t_construct_jit(REGVM_ARGS)
{
    JSValue v;

    REGVM_CAPTURE_IP();
    if (js_jit_deep(ctx->rt)) {
        if (regvm_record_eligible(JS_VALUE_GET_OBJ(FR(T_REG(3)))->u.func.function_bytecode))
            __attribute__((musttail)) return regvm_t_construct_record(REGVM_PASS);
        v = JS_CallConstructorInternal(ctx, FR(T_REG(3)), FR(T_REG(5)), T_U8(9), vc(FRP(T_REG(7))), 0);
        if (unlikely(JS_IsException(v)))
            T_FAIL();
        T_SET_NEXT_P(T_REG(1), v, 10);
    }
    v = js_jit_construct(ctx, JS_VALUE_GET_OBJ(FR(T_REG(3))), FR(T_REG(3)), FRP(T_REG(7)), T_U8(9));
    if (unlikely(JS_IsException(v)))
        T_FAIL();
    T_SET_NEXT_P(T_REG(1), v, 10);
}

/* ---- leaving compiled code ---- */

/* The state being moved: the levels of the snapshot, innermost first, and the objects made for it. */
#define JIT_VOBJS (JJ_MAX_VOBJ * 2)
typedef struct JitState {
    JSJitCode *co;
    void **fp;
    const JSJitRegs *regs;
    JSJitSnap lv[JIT_LEVELS];
    int n;
    int argc;                       /* what the outermost level was passed, when its arguments are not in `args` */
    uint8_t held;                   /* collections are held off for it */
    uint8_t thrown;                 /* an exception is on its way out of the innermost level */
    uint32_t vid[JIT_VOBJS], nv;
    uint8_t cell[JIT_VOBJS];        /* it is a cell: gone when a frame has taken its value and no closure has it */
    JSValue vv[JIT_VOBJS];
} JitState;

/* Where in the frame of the caller `b` a result goes. One that nobody wants goes where the interpreter keeps what it works with for the length
   of one instruction. */
static inline uint32_t jit_dst(const JSFunctionBytecode *b, uint32_t dst)
{
    return dst != JJ_DST_NONE ? dst : (regvm_frame_regs(b) + 1) * (uint32_t)sizeof(JSValue);
}

#define JIT_LIT_AT(bc) (((uintptr_t)(bc) >> 5 ^ (uintptr_t)(bc) >> 11) % JIT_LITS)
#define ST_VAL(x, l) jit_loc((x)->co, (l), (x)->fp, (x)->regs, (x)->vid, (x)->vv, (x)->nv)

/* Make closure `i` of the state, and before it the function that makes it, if that is one of them. */
static int jit_state_func(JSContext *ctx, JitState *x, const JSJitVObj **vo, uint32_t i)
{
    const uint32_t *w = &x->co->words[vo[i]->first];
    JSValue cells[JJ_MAX_VFIELDS];
    uint32_t k, j;

    if (vo[i]->shape != JV_FUNC || !JS_IsUndefined(x->vv[i]))
        return 0;
    if (JLOC_KIND(w[0]) == JL_VOBJ)
        for (j = 0; j < x->nv; j++)
            if (x->vid[j] == JLOC_IDX(w[0]) && jit_state_func(ctx, x, vo, j) < 0)
                return -1;
    for (k = 2; k < vo[i]->n; k++)
        cells[k - 2] = ST_VAL(x, w[k]);
    x->vv[i] = jit_make_closure(ctx, ST_VAL(x, w[0]), JS_VALUE_GET_PTR(ST_VAL(x, w[1])), cells);
    return JS_IsException(x->vv[i]) ? -1 : 0;
}

/* The objects made for a state are in frames, or not needed: their counts go. Those of cells belong to the list. */
static void jit_state_done(JSRuntime *rt, JitState *x)
{
    uint32_t i;

    for (i = 0; i < x->nv; i++)
        if (!x->cell[i])
            REG_ADOPT(rt, x->vv[i]);
    x->nv = 0;
}

/* Allocate the objects the code kept as values, then fill them in: they may name each other. */
static int jit_state_objects(JSContext *ctx, JitState *x)
{
    const JSJitVObj *vo[JIT_VOBJS];
    uint32_t i, j;
    int k;

    x->nv = 0;
    for (k = 0; k < x->n; k++) {
        const JSJitSnap *s = &x->lv[k];

        for (i = 0; i < s->nv; i++) {
            const JSJitVObj *o = &x->co->vobjs[s->vfirst + i];

            for (j = 0; j < x->nv && x->vid[j] != o->id; j++)
                ;
            if (j < x->nv)
                continue;
            if (x->nv == JIT_VOBJS) {
                JS_ThrowInternalError(ctx, "too many objects in a compiled frame");
                return -1;
            }
            vo[x->nv] = o;
            x->vid[x->nv] = o->id;
            x->cell[x->nv] = o->shape == JV_CELL;
            if (o->shape == JV_FUNC) {
                x->vv[x->nv++] = JS_UNDEFINED;          /* made below, when its cells exist */
                continue;
            }
            if (o->shape == JV_CELL) {
                JSVarRef *c = jit_cell_new(ctx, JS_UNDEFINED);

                x->vv[x->nv] = c != NULL ? JS_MKPTR(JS_TAG_OBJECT, c) : JS_EXCEPTION;
            } else if (o->shape == JV_REGEXP) {
                const uint32_t *w = &x->co->words[o->first];

                x->vv[x->nv] = js_regexp_constructor_internal(ctx, JS_UNDEFINED, js_dup(ST_VAL(x, w[0])), js_dup(ST_VAL(x, w[1])));
            } else if (o->shape == JV_CHAR) {
                x->vv[x->nv] = js_new_string_char(ctx, (uint16_t)JS_VALUE_GET_INT(ST_VAL(x, x->co->words[o->first])));
            } else if (o->shape == JV_ARRAY) {
                JSValue u[JJ_MAX_VFIELDS];

                for (j = 0; j < o->n; j++)
                    u[j] = JS_UNDEFINED;
                x->vv[x->nv] = regvm_array_from_regs_old(ctx, u, (int)o->n);
            } else {
                x->vv[x->nv] = qjs_aot_new_from_shape(ctx, x->co->refs.sh[o->shape]);
            }
            if (JS_IsException(x->vv[x->nv]))
                return -1;
            x->nv++;
        }
    }
    for (i = 0; i < x->nv; i++)
        if (jit_state_func(ctx, x, vo, i) < 0)
            return -1;
    for (i = 0; i < x->nv; i++) {
        JSObject *p;

        if (vo[i]->shape == JV_FUNC || vo[i]->shape == JV_REGEXP || vo[i]->shape == JV_CHAR)
            continue;
        p = JS_VALUE_GET_OBJ(x->vv[i]);
        if (vo[i]->shape == JV_CELL) {
            JSValue v = ST_VAL(x, x->co->words[vo[i]->first]);

            /* a cell in the nursery does not count its value: that is counted when the cell leaves it */
            ((JSVarRef *)p)->value = Y_IS(p) ? v : js_dup(v);
            continue;
        }

        {
            JSValue u[JJ_MAX_VFIELDS];

            for (j = 0; j < vo[i]->n; j++)
                u[j] = js_dup(ST_VAL(x, x->co->words[vo[i]->first + j]));
            if (vo[i]->shape == JV_ARRAY && js_array_ensure_generic(ctx, p) == 0) {
                if (vo[i]->n != 0)
                    memcpy(JS_ARR_VALS(p), u, vo[i]->n * sizeof(u[0]));
            } else if (vo[i]->shape == JV_ARRAY || js_fields_init(ctx, p, u, vo[i]->n)) {
                while (j > 0)
                    JS_FreeValue(ctx, u[--j]);
                return -1;
            }
        }
    }
    return 0;
}

static inline uint8_t *jit_code_at(const JSFunctionBytecode *b, uint32_t pc)
{
    return pc == JJ_PC_RETURN ? (uint8_t *)jit_return_code : b->regvm_code + pc;
}

#define JIT_ARGS_DONE ((JSValue *)-1)       /* the caller has put them where they belong */

/* A captured variable of a function that gets a frame lives in that frame from now on, where its closures look for it. */
static void jit_attach_cell(JSRuntime *rt, JSRegRun *f, int idx, int arg, JSVarRef *c)
{
    JSFunctionBytecode *b = f->b;
    JSValue *home = arg ? &f->arg_buf[idx] : &f->var_buf[idx], old = *home;
    int k = b->vardefs[arg ? idx : b->arg_count + idx].var_ref_idx;

    if (Y_IS(c)) {
        JS_RC16(c)++;
        y_promote_now((JSObject *)c);
        JS_RC16(c)--;
        js_jit_cell_kept(rt, c);
    }
    /* It stays on the list of cells, which holds it for the nursery's function objects: whether one has it is not known until a collection. */
    gcp_leave(rt, c);
    *home = c->value;
    c->is_detached = false;
    c->is_coro = false;
    c->gc_age = 0;
    c->pvalue = home;
    c->var_ref_idx = (uint16_t)k;
    c->stack_frame = f->sf;
    f->sf->var_refs[k] = c;
    JS_FreeValueRT(rt, old);
}

/* One value of an entry of a frame's control stack. */
static void jit_state_ctl(JSRegRun *f, uint32_t d, JSValue v)
{
    JSRegCtl *e = &f->ctl[d >> 2];

    switch (d & 3) {
    case JDC_ITER: e->iter = js_dup(v); break;
    case JDC_NEXT: e->next = js_dup(v); break;
    case JDC_INDEX: e->pc = (uint32_t)JS_VALUE_GET_INT(v); break;
    default: {
        int32_t w = JS_VALUE_GET_INT(v);

        e->kind = JJ_CTL_KIND(w);
        e->reg = JJ_CTL_REG(w);
        if (e->kind != REG_CTL_ITER) {
            e->pc = JJ_CTL_PC(w);
            e->iter = e->next = JS_UNDEFINED;
        }
        f->nctl = (uint16_t)((d >> 2) + 1);
        break;
    }
    }
}

/* `v`, or what a debugger wrote to the variable in place of it. */
static inline JSValue jit_written(JSContext *ctx, const JitState *x, const JSJitSnap *s, int is_arg, uint32_t i, JSValue v)
{
#if JS_ENABLE_DEBUGGER
    const JSJitWrite *d = ctx->rt->jit->writes;

    if (unlikely(d != NULL)) {
        uint32_t level = 0;

        while (&x->lv[x->n - 1 - (int)level] != s)
            level++;
        for (; d != NULL; d = d->next)
            if (d->fp == x->fp && d->level == level && d->is_arg == is_arg && d->i == i)
                return d->v;
    }
#else
    (void)ctx, (void)x, (void)s, (void)is_arg, (void)i;
#endif
    return v;
}

/* The function whose frame is `fp` has left it. */
static inline void jit_written_done(JSRuntime *rt, void **fp)
{
#if JS_ENABLE_DEBUGGER
    JSJitWrite **p = &rt->jit->writes, *d;

    while (unlikely((d = *p) != NULL)) {
        if (d->fp != fp) {
            p = &d->next;
            continue;
        }
        *p = d->next;
        JS_FreeValueRT(rt, d->v);
        js_free_rt(rt, d);
        p = &rt->jit->writes;
    }
#else
    (void)rt, (void)fp;
#endif
}

/* Write what a level's registers, variables and arguments hold into an interpreter frame. `args`: where the arguments of a frame are that
   does not own them; NULL: the frame knows. */
static void jit_state_regs(JSContext *ctx, const JitState *x, const JSJitSnap *s, JSRegRun *f, uint32_t nvars, JSValue *args)
{
    const uint32_t *w = &x->co->words[s->first];
    uint32_t i;

    for (i = 0; i < s->n; i++, w += 2) {
        uint32_t d = JD_IDX(w[0]);
        JSValue v = ST_VAL(x, w[1]);

        if (JD_KIND(w[0]) == JD_MORE) {
            d = JD_IDX2(w[0]);
            if (JD_KIND2(w[0]) == JD_CTL)
                jit_state_ctl(f, d, v);
            else if (JD_KIND2(w[0]) == JD_NT)
                f->new_target = v;          /* only functions that run on a whole frame have this entry */
            else
                jit_attach_cell(ctx->rt, f, (int)d, JD_KIND2(w[0]) == JD_CELLA, (JSVarRef *)JS_VALUE_GET_PTR(v));
            continue;
        }
        switch (JD_KIND(w[0])) {
        case JD_REG: f->fr[d] = v; break;
        case JD_VAR:
            if (d < nvars)
                set_value(ctx, &f->var_buf[d], js_dup(jit_written(ctx, x, s, 0, d, v)));
            break;
        default:
            v = jit_written(ctx, x, s, 1, d, v);
            if (args == JIT_ARGS_DONE)
                ;
            else if (args)
                args[d] = v;
            else
                regvm_put_arg(ctx, f->arg_buf, f->sf != NULL && f->arg_owned, (int)d, v);
            break;
        }
    }
}

static uint32_t jit_frame_vars(const JSFunctionBytecode *b) { return b->var_count <= 255 ? b->regvm_var_count : b->var_count; }

/*
 * Can the function run on a small frame that compiled code builds? More can than the interpreter calls on one: such a frame owns its copy of
 * the arguments, so they may be assigned to, and a `return f()` in it is an ordinary call.
 */
static int js_jit_light(JSFunctionBytecode *b)
{
    if (b->jit_light == 0) {
        b->jit_light = 1 + (b->regvm_light ||
                            (b->regvm_code != NULL && b->regvm_compiled && !b->is_lazy && b->regvm_all_threaded && b->func_kind == JS_FUNC_NORMAL &&
                             b->var_ref_count == 0 && !b->args_captured && b->regvm_ctl_count == 0 && b->realm != NULL &&
                             regvm_frame_regs(b) < 0xffff / (int)sizeof(JSValue) &&
                             regvm_code_light_safe(b->realm->rt->regvm_rop_info, b->regvm_code, b->regvm_len, 1) &&
                             !(b->arg_count != 0 && regvm_code_has_op(b->realm->rt->regvm_rop_info, b->regvm_code, b->regvm_len, ROP_apply_arguments))));
        /* compiled code calls a function with exactly the arguments it declares, which one that counts them must not be */
        if (b->jit_light == 2 && (regvm_code_has_op(b->realm->rt->regvm_rop_info, b->regvm_code, b->regvm_len, ROP_apply_arguments) ||
                                  regvm_code_has_op(b->realm->rt->regvm_rop_info, b->regvm_code, b->regvm_len, ROP_rest)))
            b->jit_light = 3;
    }
    return b->jit_light > 1;
}

/* A generator without a yield, or an async function without an `await`, whose body compiled code may run like that of an ordinary function: see
   regvm_delegate_call and js_async_function_call_plain. */
static int jit_gen_plain(const JSFunctionBytecode *b)
{
#ifdef REGVM_DELEGATE_CALL
    return (b->func_kind == JS_FUNC_GENERATOR || b->func_kind == JS_FUNC_ASYNC) && regvm_gen_kind((JSFunctionBytecode *)b) == 3;
#else
    return 0;
#endif
}

/* Can an inlined call of the function be turned into one on a frame of the other kind, with a control stack and captured variables? */
static int jit_framable(const JSFunctionBytecode *b)
{
    if (b->regvm_code == NULL || !b->regvm_compiled || b->is_lazy || (!b->regvm_all_threaded && !jit_gen_plain(b)) ||
        (b->func_kind != JS_FUNC_NORMAL && !jit_gen_plain(b)) || b->realm == NULL || b->regvm_ctl_count > 255 ||
        b->var_count > 0xfff || b->arg_count > JJ_MAX_CALL_ARGS || b->regvm_len > JJ_OPT_MAX_LEN)
        return 0;
    return 1;
}

/* Every value is in a frame, or named by one of the arrays the collector knows: it may run again. */
static void jit_unhold(JSRuntime *rt, JitState *x)
{
    if (x->held) {
        x->held = 0;
        rt->aot_gc_hold--;
    }
}

static JSValue jit_run_record(JSContext *ctx, JitState *x, int n, JSValue *args, JSValue *arg0);
static int jit_reads_args(const JSFunctionBytecode *b);

/* That looks at the whole program, which is too much for each exit. */
static inline int jit_code_reads_args(JSJitCode *co)
{
    if (unlikely(co->args == 0))
        co->args = jit_reads_args(co->b) ? 1 : 2;
    return co->args == 1;
}

/* There is no room for the frames. An error that no script may catch is kept when one is on its way, or a script that was stopped goes on. */
static void jit_state_no_room(JSContext *ctx)
{
    if (!JS_IsUncatchableError(ctx->rt->current_exception))
        JS_ThrowStackOverflow(ctx);
}

/*
 * Finish the functions of levels lv[0 .. n-1] in the interpreter; the result of the outermost, lv[n-1], is owned. `args` has room for the
 * arguments of all of them; arg0: where those of the outermost are already, or NULL.
 *
 * Functions of small frames that call each other run in one entry of the interpreter. One that needs a full frame is entered from C on its
 * own, because only an entry's own C code sees an exception before it leaves the frame: jit_run_record then looks for the handler.
 */
static JSValue jit_run_levels(JSContext *ctx, JitState *x, int n, JSValue *args, JSValue *arg0)
{
    JSRuntime *rt = ctx->rt;
    JSJit *J = rt->jit;
    JSRegRun *f = NULL, *root = NULL, *prev = rt->regvm_cur;
    JSRegRun *up = regvm_light_head(prev);
    size_t need = 64;
    JSValue ret = JS_UNDEFINED, *regs;
    const uint8_t *ip;
    int k, m;

    if (!js_jit_light(x->co->fns[x->lv[n - 1].fn]))
        return jit_run_record(ctx, x, n, args, arg0);
    for (m = n; m > 0; m--) {
        JSFunctionBytecode *b = x->co->fns[x->lv[m - 1].fn];

        if (!js_jit_light(b))
            break;
        need += b->regvm_light_need + 16 + 3 * sizeof(JSValue);
        if (b->regvm_pic == NULL && b->regvm_pic_count != 0 && regvm_pic_ensure(rt, b) == NULL)
            goto oom;
    }
    regvm_light_seal(rt, prev);
    if (!regvm_light_room(rt, need))
        goto oom;
    if (up == NULL)
        up = &J->none;
    for (k = n - 1; k >= m; k--) {
        const JSJitSnap *s = &x->lv[k];
        JSFunctionBytecode *b = x->co->fns[s->fn];
        JSObject *fn = JS_VALUE_GET_OBJ(ST_VAL(x, s->callee));
        JSValue thisv = ST_VAL(x, s->thisv), *av;
        uint32_t argc = k == n - 1 && arg0 != NULL ? (uint32_t)x->argc : s->argc, na = argc > b->arg_count ? argc : b->arg_count, i;
        JSRegRun *nf = regvm_light_alloc(rt, f ? f : &J->none, b, 0, 3 * sizeof(JSValue), false);

        if (nf == NULL)
            goto oom;           /* not reached: the room was asked for */
        if (k == n - 1 && arg0 != NULL && b->argv_safe) {
            av = arg0;
        } else {
            /* the collector reads a light frame's registers only, and no register need name these any more */
            *args++ = JIT_OBJVAL(fn);
            *args++ = thisv;
            av = args;
            for (i = 0; i < na; i++)
                av[i] = k == n - 1 && arg0 != NULL ? arg0[i] : JS_UNDEFINED;
            args += na;
        }
        if (f == NULL) {
            regvm_light_fill(b->realm, nf, fn, b, up, 0, NULL, av, (int)argc, thisv, &regs);
            nf->flags |= REGVM_FLAG_C_ENTRY;
            root = nf;
        } else {
            regvm_light_fill(b->realm, nf, fn, b, f, jit_dst(f->b, s->dst), jit_code_at(f->b, x->lv[k + 1].pc), av, (int)argc, thisv, &regs);
        }
        if (s->flags & JSF_CTOR) {
            nf->flags = (nf->flags & ~REGVM_FLAG_TRIVIAL_RET) | REGVM_FLAG_LIGHT_CTOR;
            nf->this_obj = js_dup(thisv);               /* a frame entered by `new` owns it */
        }
        jit_state_regs(ctx, x, s, nf, jit_frame_vars(b), av);
        nf->cap_ip = b->regvm_code + s->cur_pc;
        nf->jk = jit_watch_tab(J, b);
        f = nf;
    }
    rt->regvm_cur = f;
    if (m > 0) {
        ret = jit_run_record(ctx, x, m, args, NULL);
        rt->regvm_cur = f;
        if (!JS_IsException(ret)) {
            *(JSValue *)((uint8_t *)f->fr + jit_dst(f->b, x->lv[m - 1].dst)) = ret;
            REG_ADOPT(rt, ret);
        }
    }
    jit_unhold(rt, x);
    if (JS_IsException(ret)) {
        /* thrown in there: the interpreter does not get to unwind the frames between, as it does for what it runs itself */
        for (; f != root; f = f->caller)
            regvm_light_free(rt, f);
    } else {
        ip = jit_code_at(f->b, x->lv[m].pc);
        REGVM_GO((uint8_t *)ip, f->fr, f, f->b->realm, f->jk);
        ret = root->ret;
    }
    if (root->flags & REGVM_FLAG_LIGHT_CTOR) {
        if (!JS_IsException(ret) && JS_VALUE_GET_TAG(ret) != JS_TAG_OBJECT) {
            JS_FreeValueRT(rt, ret);
            ret = js_dup(root->this_obj);
        }
        if (!JS_IsException(ret))
            js_learn_instance_cap(root->b, ret);
    }
    regvm_light_drop(rt, root, prev);
    return ret;
oom:
    jit_unhold(rt, x);
    rt->regvm_cur = prev;
    jit_state_no_room(ctx);
    return JS_EXCEPTION;
}

/* The same when the outermost of the levels needs a frame with a JSStackFrame. With x->thrown, the innermost level is where an exception
   is being unwound. */
static JSValue jit_run_record(JSContext *ctx, JitState *x, int n, JSValue *args, JSValue *arg0)
{
    JSRuntime *rt = ctx->rt;
    const JSJitSnap *s = &x->lv[n - 1];
    JSFunctionBytecode *b = x->co->fns[s->fn];
    JSObject *fn = JS_VALUE_GET_OBJ(ST_VAL(x, s->callee));
    JSValue thisv = ST_VAL(x, s->thisv), ret = JS_UNDEFINED, *av = arg0;
    JSRegRun *prev = rt->regvm_cur;
    JSRegRecordLayout lay;
    JSRegRun *rec;
    JSStackFrame *sf;
    uint32_t pc = s->pc;
    int na = max_int(x->argc, b->arg_count), slots, thrown = n == 1 && x->thrown;

    if (arg0 == NULL) {
        const uint32_t *w = &x->co->words[s->first];
        int i;

        na = s->argc > b->arg_count ? s->argc : b->arg_count;
        *args++ = JIT_OBJVAL(fn);
        *args++ = thisv;
        av = args;
        args += na;
        for (i = 0; i < (int)s->n; i++, w += 2)
            if (JD_KIND(w[0]) == JD_ARG)
                av[JD_IDX(w[0])] = jit_written(ctx, x, s, 1, JD_IDX(w[0]), ST_VAL(x, w[1]));
    }
    slots = regvm_args_borrowable(b, na) ? 0 : na;
    if ((b->regvm_pic == NULL && b->regvm_pic_count != 0 && regvm_pic_ensure(rt, b) == NULL) ||
        (regvm_light_seal(rt, prev), regvm_record_alloc(rt, b, slots, &lay) != 0)) {
        jit_unhold(rt, x);
        jit_state_no_room(ctx);
        return JS_EXCEPTION;
    }
    regvm_record_fill(rt, &lay, JIT_OBJVAL(fn), fn, b, NULL, 0, NULL, thisv, av, na, slots);
    rec = lay.rec;
    sf = lay.sf;
    rec->argc = (uint16_t)(arg0 != NULL ? x->argc : s->argc);
    rec->caller_ctx = ctx;
    rec->ctx = b->realm;
    rec->flags = (rec->flags & ~REGVM_FLAG_TRIVIAL_RET) | REGVM_FLAG_AOT_REC;
    if (s->flags & JSF_CTOR) {
        rec->flags |= JS_CALL_FLAG_CONSTRUCTOR;
        rec->new_target = JIT_OBJVAL(fn);
    }
    rec->resume_marker = NULL;
    jit_state_regs(ctx, x, s, rec, b->var_count, arg0 == NULL ? JIT_ARGS_DONE : NULL);
    rec->cap_ip = b->regvm_code + s->cur_pc;
    if (n > 1) {
        ret = jit_run_levels(ctx, x, n - 1, args, NULL);
        rt->regvm_cur = rec;
        rt->current_stack_frame = sf;
        if (JS_IsException(ret)) {
            thrown = 1;
        } else {
            *(JSValue *)((uint8_t *)rec->fr + jit_dst(b, x->lv[n - 2].dst)) = ret;
            REG_ADOPT(rt, ret);
        }
    }
    jit_unhold(rt, x);
    for (;;) {
        const void *k;

        if (thrown) {
            ret = qjs_aot_unwind(b->realm, rec, rec->fr, &pc);
            if (JS_IsException(ret))
                break;
        }
        k = jit_watch_tab(rt->jit, b);
        rec->jk = k;
        rec->ret = JS_UNDEFINED;
        REGVM_GO(jit_code_at(b, pc), rec->fr, rec, b->realm, k);
        ret = rec->ret;
        if (!JS_IsException(ret))
            break;
        thrown = 1;
        rt->regvm_cur = rec;
        rt->current_stack_frame = sf;
    }
    if ((s->flags & JSF_CTOR) && !JS_IsException(ret) && JS_VALUE_GET_TAG(ret) != JS_TAG_OBJECT) {
        JS_FreeValueRT(rt, ret);
        ret = js_dup(thisv);
    }
    rt->regvm_cur = sf->rv_light;
    rt->current_stack_frame = sf->prev_frame;
    regvm_record_release(rt, rec);
    return ret;
}

static void jit_note_exit(JSContext *ctx, JitState *x, JSJitExit *e);

/* The levels of snapshot `sn`, innermost first. Returns the room their arguments take. */
static uint32_t jit_state_levels(JitState *x, uint32_t sn)
{
    uint32_t n = 0;

    x->n = 0;
    x->nv = 0;
    x->held = x->thrown = 0;
    for (; sn != JN_NONE; sn = x->lv[x->n - 1].parent) {
        const JSJitSnap *s;
        uint32_t ac;

        if (x->n == JIT_LEVELS)
            abort();
        s = &x->lv[x->n++];
        x->lv[x->n - 1] = jit_snap(x->co, sn);
        ac = x->co->fns[s->fn]->arg_count;
        n += 2 + (s->argc > ac ? s->argc : ac);
    }
    return n;
}

/* Finish in the interpreter what the levels of `x` say. What this returns, the compiled function returns. */
static JSValue jit_state_run(JSContext *ctx, JitState *x, uint32_t nargs, JSJitExit *q)
{
    JSRuntime *rt = ctx->rt;
    JSJit *J = rt->jit;
    JSJitCode *co = x->co;
    void **fp = x->fp;
    JSJitVals vals;
    JSValue ret, *args, *arg0 = JIT_ARGS(fp);
    uint32_t i, nd = co->b->arg_count, extra = 0;

    x->argc = (int)nd;
    if (!co->framed && jit_code_reads_args(co)) {
        x->argc = rt->jit_act->argc;
        nargs += extra = 2 * (uint32_t)max_int(x->argc, (int)nd);      /* the whole list, and a copy that a frame may own */
    }
    co->pins++;                             /* this function returns into it, whatever happens to it meanwhile */
    rt->aot_gc_hold++;
    x->held = 1;
    if (jit_state_objects(ctx, x) < 0) {
        jit_state_done(rt, x);
        jit_unhold(rt, x);
        co->pins--;
        if (co->framed) {
            rt->jit_act->how = ACT_THROW;
            rt->jit_act->pc = x->lv[x->n - 1].cur_pc;
        }
        return JS_EXCEPTION;
    }
    args = alloca((nargs + 1) * sizeof(JSValue));
    for (i = 0; i < nargs; i++)
        args[i] = JS_UNDEFINED;
    if (extra != 0) {
        /* the interpreter finds the declared ones and the others side by side */
        arg0 = args + nargs - extra / 2;
        for (i = 0; i < extra / 2; i++)
            arg0[i] = i < nd ? JIT_ARGS(fp)[i] : rt->jit_act->argv[i];
    }
    vals.prev = J->vals;
    vals.v = args;
    vals.n = nargs;
    J->vals = &vals;
    if (q != NULL)
        jit_note_exit(ctx, x, q);
    /* from here on the frame only keeps its arguments, its function and `this` alive; the objects are held by their count until they are
       in a frame */
    fp[-1] = NULL;
    fp[-2] = (void *)(uintptr_t)co->b->arg_count;
    ctx->jit_fp = fp;

    if (co->framed) {
        JSJitAct *a = rt->jit_act;
        const JSJitSnap *s = &x->lv[x->n - 1];
        JSRegRun *f = a->f;

        jit_state_regs(ctx, x, s, f, co->b->var_count, NULL);
        f->cap_ip = co->b->regvm_code + s->cur_pc;
        a->how = ACT_CONT;
        a->pc = s->pc;
        if (x->n > 1) {
            uint32_t dst = jit_dst(co->b, x->lv[x->n - 2].dst);

            ret = jit_run_levels(ctx, x, x->n - 1, args, NULL);
            if (JS_IsException(ret)) {
                a->how = ACT_THROW;
                a->pc = s->cur_pc;
            } else {
                *(JSValue *)((uint8_t *)f->fr + dst) = ret;
                REG_ADOPT(rt, ret);
            }
        } else if (x->thrown) {
            a->how = ACT_THROW;
            a->pc = s->cur_pc;
        }
        ret = JS_UNDEFINED;
    } else {
        ret = jit_run_levels(ctx, x, x->n, args, arg0);
        REG_ADOPT(rt, ret);
    }
    jit_unhold(rt, x);
    jit_state_done(rt, x);
    J->vals = vals.prev;
    co->pins--;
    return ret;
}

/* Which exit the code left by. `from` is behind the call of its stub or group (JJ_EXIT_GROUP); `sp` is what the stack pointer was then. */
static uint32_t jit_exit_no(const JSJitCode *co, void **fp, const uint8_t *from, void **sp)
{
#if JJ_X64
    uint16_t end;

    memcpy(&end, from, 2);
    return end - (uint32_t)((void **)((uint8_t *)fp - co->frame_size) - sp);
#else
    (void)fp;
    (void)sp;
    return (uint32_t)(from - co->code - co->exits_at) / JJ_EXIT_BYTES - 1;
#endif
}

/* Compiled code cannot go on. `regs` is what the registers held. */
static JSValue JJ_CC js_jit_exit(JSContext *ctx, JSJitRegs *regs, void **fp, const uint8_t *from, void **sp)
{
    JSJitCode *co = (JSJitCode *)fp[-1];
    JSJitExit *q = &co->exits[jit_exit_no(co, fp, from, sp)];
    JitState x;
    JSValue ret;
    uint32_t nargs;

    x.co = co;
    x.fp = fp;
    x.regs = regs;
    nargs = jit_state_levels(&x, q->snap);
    ctx->rt->jit->st_exit++;
    ret = jit_state_run(ctx, &x, nargs, q);
    jit_written_done(ctx->rt, fp);
    return ret;
}

/* Has the level anything open that an exception does not simply pass? */
static int jit_level_catches(const JSJitCode *co, const JSJitSnap *s)
{
    const uint32_t *w = &co->words[s->first];
    uint32_t i;

    for (i = 0; i < s->n; i++, w += 2)
        if (JD_KIND2(w[0]) == JD_CTL)
            return 1;
    return 0;
}

/* A helper returned an exception. Where a handler or an open iterator may be concerned, the state was saved at the call: the function that
   has it gets its frame, and the interpreter's unwinding does the rest. */
static JSValue JJ_CC js_jit_throw(JSContext *ctx, void **fp)
{
    JSRuntime *rt = ctx->rt;
    JSJitCode *co = (JSJitCode *)fp[-1];
    const JSJitSite *t = &co->sites[(uint32_t)(uintptr_t)fp[-2]];
    JitState x;
    JSValue ret;
    uint32_t nargs = 0;
    int k;

    ctx->jit_fp = fp;
    if (JS_THROW_SEEN(rt))
        build_backtrace(ctx, rt->current_exception, JS_UNDEFINED, NULL, 0, 0, 0);
    js_debug_throw(ctx);
    if (t->snap == JN_NONE || (jit_snap(co, t->snap).flags & JSF_SHOWN)) {
        jit_written_done(rt, fp);
        if (co->framed) {
            JSJitSnap s = jit_snap(co, t->bt);

            while (s.parent != JN_NONE)
                s = jit_snap(co, s.parent);
            rt->jit_act->how = ACT_THROW;
            rt->jit_act->pc = s.cur_pc;
        }
        return JS_EXCEPTION;
    }
    x.co = co;
    x.fp = fp;
    x.regs = NULL;
    nargs = jit_state_levels(&x, t->snap);
    for (k = 0; k < x.n - 1 && !jit_level_catches(co, &x.lv[k]); k++)
        ;
    if (!co->framed && !jit_level_catches(co, &x.lv[k])) {
        jit_written_done(rt, fp);
        return JS_EXCEPTION;
    }
    x.n -= k;
    memmove(x.lv, x.lv + k, (size_t)x.n * sizeof(x.lv[0]));
    x.thrown = 1;
    ret = jit_state_run(ctx, &x, nargs, NULL);
    jit_written_done(rt, fp);
    return ret;
}

/* ---- optimized code on an interpreter's frame ---- */

/* Compiled code was left: the table to go on with. It looks for a way back in at every loop. */
static const void *jit_watch_tab(JSJit *J, const JSFunctionBytecode *b)
{
    if (!QJS_JIT_AHEAD && J->teach_left > 0 && b->jit != NULL && b->jit->fb != NULL)
        return regvm_prof_table;
    if (b->jit == NULL || b->jit->state != JIT_READY)
        return b->jit != NULL && JIT_IS_PROF(b->jit->state) ? (const void *)regvm_prof_table : js_jit_plain_tab(b);
    J->watch_f = NULL;
    J->watch_left = JIT_WATCH;
    return regvm_watch_table;
}

/* The code for going on at `pc` in this frame, or NULL. */
static JSJitCode *jit_frame_code(const JSRegRun *f, uint32_t pc)
{
    const JSFunctionBytecode *b = f->b;
    JSJitCode *co;

    if (b->jit == NULL || (f->ctl == NULL && b->regvm_ctl_count != 0 && f->sf != NULL))
        return NULL;                /* the control stack is in the local variables of the interpreter that began it */
    if (js_jit_deep(b->realm->rt))
        return NULL;
    for (co = b->jit->code; co != NULL; co = co->next)
        if (co->framed && !co->dead && co->code != NULL && co->pc == pc)
            break;
    if (co != NULL && pc == 0 && b->jit->ctor && !(f->flags & (JS_CALL_FLAG_CONSTRUCTOR | REGVM_FLAG_LIGHT_CTOR)))
        return NULL;                /* a class called without `new`: the interpreter throws */
    return co;
}

/* Run the frame's function from the code's entry on. Where the interpreter goes on, or NULL when an exception is to be unwound from
   f->cap_ip. */
static uint8_t *js_jit_run_frame(JSContext *ctx, JSRegRun *f, JSJitCode *co)
{
    JSFunctionBytecode *b = f->b;
    JSValue rv, thisv = f->this_obj;
    JSJitAct a;

    co->pins++;
    regvm_light_seal(ctx->rt, ctx->rt->regvm_cur);
    rv = jit_enter(ctx, co, f->sf ? JS_VALUE_GET_OBJ(f->sf->cur_func) : f->func, thisv, f->arg_buf, f, &a, 0);
    co->pins--;
    switch (a.how) {
    case ACT_CONT:
        return jit_code_at(b, a.pc);
    case ACT_THROW:
        f->cap_ip = b->regvm_code + a.pc;
        return NULL;
    default:
        f->fr[0] = rv;
        return (uint8_t *)jit_return_code;
    }
}

/* Frames of functions with such code start here, and generators come back here when they are resumed. */
static __attribute__((noinline)) uint8_t *REGVM_CC regvm_t_to_opt(REGVM_ARGS)
{
    JSFunctionBytecode *b = f->b;
    uint32_t pc = (uint32_t)(ip - b->regvm_code);
    JSJitCode *co;

    if (*ip == ROP_yield || *ip == ROP_yield_star || *ip == ROP_await || *ip == ROP_initial_yield)       /* resumed: this instruction takes the value sent */
        __attribute__((musttail)) return regvm_threaded[*ip](REGVM_PASS);
    if (pc != 0 && pc == b->regvm_pro_skip && f->sf == NULL)
        pc = 0;                     /* the call made the first copies already; making them again changes nothing */
    co = jit_frame_code(f, pc);
    f->jk = regvm_k = js_jit_plain_tab(b);
    if (co != NULL) {
        ip = js_jit_run_frame(ctx, f, co);
        if (ip == NULL) {
            ip = (uint8_t *)f->cap_ip;
            T_FAIL();
        }
        if (ip != (uint8_t *)jit_return_code)
            f->jk = regvm_k = jit_watch_tab(ctx->rt->jit, b);
    } else if (pc != 0 && pc < (uint32_t)b->regvm_len && b->jit->state == JIT_READY && (++b->jit->ticks & 63) == 0) {
        js_jit_request(ctx, b, pc, 1, f);       /* a coroutine that is resumed here often */
    }
    __attribute__((musttail)) return REGVM_GO(ip, fr, f, ctx, regvm_k);
}

/* ---- ticks ---- */

static int jit_wants_new_target(const JSRegRopInfo *ri, const uint8_t *p, const uint8_t *end)
{
    int sz;

    for (; p < end; p += 1 + sz) {
        if (*p >= ROP_COUNT || regvm_rop_fmt[*p] == NULL || (sz = regvm_rop_wsize(ri, *p)) < 0)
            return 1;
        if (*p == ROP_special_object && p[3] == OP_SPECIAL_OBJECT_NEW_TARGET)
            return 1;
    }
    return 0;
}

/* May `new` enter the code the function has of its own? Its entry does not say what new.target is. */
static bool js_jit_new_enters(const JSFunctionBytecode *b)
{
    return b->regvm_light || (b->jit != NULL && b->jit->bare && !b->jit->wants_nt);
}

static int jit_unframed(const JSFunctionBytecode *b);

/* Which kind of code can the function have? */
static void jit_ask(JSRuntime *rt, JSJitFn *jf)
{
    const JSFunctionBytecode *b = jf->b;

    int i, argset = 0;

    /* a closure's store to a parameter changes the `arguments` of a sloppy function */
    for (i = 0; i < b->arg_count && !b->is_strict_mode; i++)
        argset |= b->vardefs[i].is_captured;
    jf->sup = (uint8_t)jj_supported(&rt->jit->lay, b->regvm_code, (uint32_t)b->regvm_len);
    jf->wants_nt = (uint8_t)jit_wants_new_target(rt->regvm_rop_info, b->regvm_code, b->regvm_code + b->regvm_len);
    jf->bare = jf->sup == 2 && jit_framable(b) && 
               jj_bare(&rt->jit->lay, b->regvm_code, (uint32_t)b->regvm_len, b->arg_count, argset, jf->ctor);
#if QJS_JIT_DEBUG
    if (js_env("QJS_JIT_BARE") != NULL && !jit_unframed(b)) {
        char name[64];

        JIT_SAY("jit: %s runs on a frame: sup %d, bare %d, framable %d, light %d, threaded %d\n", JS_AtomGetStrRT(rt, name, sizeof(name), b->func_name),
                jf->sup, jf->bare, jit_framable(b), b->regvm_light, b->regvm_all_threaded);
    }
#endif
}

/* Only `new` may enter a class constructor. The check for that comes behind the loads of the arguments and of `this`. */
static int jit_class_ctor(JSRuntime *rt, const JSFunctionBytecode *b)
{
    const uint8_t *p = b->regvm_code, *end = p + b->regvm_len, *size = rt->jit->lay.opsize;
    int n;

    if (b->is_derived_class_constructor)
        return 1;
    for (n = 0; p != NULL && n < 40 && p < end; n++) {
        if (*p == ROP_check_ctor || *p == ROP_init_ctor)
            return 1;
        if (size[*p] == 0)
            break;
        p += size[*p];
    }
    return 0;
}

#if QJS_JIT_DEBUG
static void js_jit_perf_note(JSJit *J, const void *code, uint32_t len, const char *kind, JSFunctionBytecode *b, uint32_t pc);
#endif

static JSJitFn *jit_fn(JSRuntime *rt, JSFunctionBytecode *b)
{
    JSJitFn *jf = b->jit;

    if (jf == NULL) {
        jf = js_mallocz_rt(rt, sizeof(*jf));
        if (jf == NULL)
            return NULL;
        jf->b = b;
        jf->sup = 3;
        jf->ctor = (uint8_t)jit_class_ctor(rt, b);
        list_add_tail(&jf->link, &rt->jit->fns);
        b->jit = jf;
#if QJS_JIT_DEBUG
        if (b->regvm_code != NULL)
            js_jit_perf_note(rt->jit, b->regvm_code, (uint32_t)b->regvm_len, "bytecode", b, 0);
#endif
    }
    return jf;
}

/* Has a debugger to stop in the function? Then the interpreter runs it. A `debugger` statement counts as long as somebody hears of it. */
static bool jit_has_stops(JSFunctionBytecode *b)
{
#if JS_ENABLE_DEBUGGER
    if (unlikely(!b->has_stops && b->realm != NULL && b->realm->debug_trace != NULL && b->regvm_code != NULL && b->regvm_len <= JJ_OPT_MAX_LEN)) {
        const JSRegRopInfo *ri = b->realm->rt->regvm_rop_info;
        int pc, n;

        for (pc = 0; pc < b->regvm_len && (n = regvm_rop_wsize(ri, b->regvm_code[pc])) >= 0; pc += 1 + n)
            if (b->regvm_code[pc] == ROP_debug && b->regvm_code[pc + 1] == JS_DEBUG_TRACE_DEBUGGER_STMT)
                b->has_stops = 1;
    }
#endif
    return b->has_stops;
}

/* May this function have code of its own at all? */
static int jit_eligible(JSFunctionBytecode *b)
{
    return !jit_has_stops(b) && b->regvm_code != NULL && b->regvm_compiled && !b->is_lazy && b->realm != NULL &&
           b->regvm_len <= JJ_OPT_MAX_LEN && b->arg_count <= JJ_MAX_CALL_ARGS;
}

/* A program that is loaded again and again brings the same functions each time, as new ones that may live too short for their code to pay. So the
   first function of a form is compiled as soon as it is hot, and one that comes after it has to be hot for about as long as making the code of
   the one before took. A wrong match only delays code. */
static JSJitForm *jit_form(JSRuntime *rt, const JSFunctionBytecode *b)
{
    uint32_t h = (uint32_t)b->regvm_len * 31 + (uint32_t)b->line_num;
    JSJitForm *q;

    h = h * 31 + (uint32_t)b->col_num;
    h = h * 31 + b->arg_count;
    h = h * 31 + b->var_count;
    h = (h * 31 + (uint32_t)b->cpool_count) * 2654435761u;
    q = &rt->jit->forms[h >> 22];
    if (q->key != h) {
        q->key = h;
        q->made = q->free = 0;
    }
    return q;
}

/* The polls that have to see a function before it is compiled. */
static uint8_t jit_wait(JSRuntime *rt, const JSFunctionBytecode *b)
{
    JSJitForm *q = jit_form(rt, b);
    uint32_t n = q->made / JIT_WAIT_BYTES;

    if (q->free != 0) {
        q->free--;
        return 0;
    }
    return n < JIT_WAIT_MAX ? (uint8_t)n : JIT_WAIT_MAX;
}

/* The function was seen running: in a loop at `f`, or by a call. */
#if QJS_JIT_DEBUG
static void jit_log_name(JSJit *J, FILE *f, const JSFunctionBytecode *b);
#endif

static void jit_heat(JSContext *ctx, JSFunctionBytecode *b, JSRegRun *f)
{
    JSRuntime *rt = ctx->rt;
    JSJitFn *jf;

#if QJS_JIT_DEBUG
    if (rt->jit->log != NULL && b->jit_opt == NULL) {
        jf = b->jit;
        fprintf(rt->jit->log, "slow %d %d %d ", b->is_lazy ? 5 : jf == NULL ? 0 : jf->state == JIT_READY && jf->code != NULL && jf->code->framed && jf->code->code != NULL ? 6 : (int)jf->state, f != NULL,
                jf == NULL ? 0 : jf->no_entry | (jf->nfailed != 0) << 1);
        jit_log_name(rt->jit, rt->jit->log, b);
        fputc('\n', rt->jit->log);
    }
#endif

    if (b->is_lazy)
        return;                             /* its first program, which is run once: the lasting one is not made yet */
    if (rt->jit->mode == JS_JIT_OFF)
        return;                     /* compiled ahead of time, which beats starting over */
    if (rt->jit->image != NULL) {
        if (b->jit_no != 0 && b->jit_opt == NULL && im_try(ctx, b))
            return;
        if (im_only(rt->jit)) {
            if (b->jit_opt == NULL && (jf = jit_fn(rt, b)) != NULL && ++jf->ticks == 2)
                im_want(ctx, b);
            return;
        }
    }
    jf = jit_fn(rt, b);
    if (jf == NULL || jf->state == JIT_REFUSED)
        return;
    if (jf->ticks++ == 0 && rt->jit->record == NULL && rt->jit->speed == NULL)
        jf->wait = jit_wait(rt, b);
    if (jf->state == JIT_COLD && jf->ticks <= jf->wait)
        return;
    if (jf->state == JIT_COLD && jf->wait != 0)
        jit_form(rt, b)->free = JIT_WAIT_FREE;      /* it stayed hot: those of its form are worth their code */
    jf->in_loop = f != NULL;
    if (jf->state == JIT_COLD) {
        if (jit_has_stops(b)) {
            jf->state = JIT_REFUSED;
            js_jit_set_tab(rt, b);
            return;
        }
        if (!jf->base_tried && !rt->jit->tight) {
            jf->base_tried = 1;
            js_jit_base_make(rt->jit, b);
        }
        if (rt->jit->mode < JS_JIT_FULL || !jit_eligible(b)) {
            jf->state = JIT_REFUSED;
            js_jit_set_tab(rt, b);
            return;
        }
        if (jf->sup == 3)
            jit_ask(rt, jf);
        if (jf->sup == 0) {
            jf->state = JIT_REFUSED;
            js_jit_set_tab(rt, b);
            return;
        }
        js_jit_prof_start(rt, b, 0);
    }
}

/* Does the function run without an interpreter's frame when it is compiled from its start? */
static int jit_unframed(const JSFunctionBytecode *b)
{
    if (b->func_kind != JS_FUNC_NORMAL)
        return b->jit->bare && jit_gen_plain(b);
    return (b->jit->sup == 1 || b->jit->bare) && (b->regvm_light || b->regvm_all_threaded);
}

static void js_jit_credit(JSContext *ctx, JSFunctionBytecode *b)
{
    jit_heat(ctx, b, NULL);
    if (b->jit != NULL && b->jit->state == JIT_READY && !b->jit->no_entry)
        js_jit_request(ctx, b, 0, !jit_unframed(b), NULL);
}

#ifdef REGVM_DELEGATE_CALL
/* The body of such a generator is about to run: can js_jit_call run it? Counts the run, as a call does. -1: interrupted. */
static int js_jit_gen_ready(JSContext *ctx, JSFunctionBytecode *b)
{
    if (unlikely(--ctx->interrupt_counter <= 0)) {
        if (unlikely(__js_poll_interrupts(ctx)))
            return -1;
        if (b->jit_opt == NULL)
            js_jit_credit(ctx, b);
    }
    return b->jit_opt != NULL && !js_jit_deep(ctx->rt);
}
#endif

#define JIT_FLAG_TICKED (1 << 7)        /* JSRegRun.flags: a poll found this call in a loop, with nothing to go on in */

/* The frame is at the start of a loop in the function's code. Code to go on in, or NULL; f->jk is the table to go on with. */
static JSJitCode *js_jit_tick(JSContext *ctx, JSRegRun *f, const uint8_t *ip)
{
    JSFunctionBytecode *b = f->b;
    JSJitFn *jf;
    JSJitCode *co;
    uint32_t pc = (uint32_t)(ip - b->regvm_code), i;

    if (ctx->rt->jit->image != NULL)
        im_here(ctx->rt->jit->image, b, pc);
    jit_heat(ctx, b, f);
    jf = b->jit;
    if (jf == NULL)
        return NULL;
    if (JIT_IS_PROF(jf->state)) {
        f->jk = regvm_prof_table;
        return NULL;
    }
    f->jk = js_jit_plain_tab(b);
    if (jf->state != JIT_READY)
        return NULL;
    co = jit_frame_code(f, pc);
    if (co != NULL) {
        /* Each call gets into it only at a poll, and polls come from the loop, not from the calls: a second call met here asks for code for the
           function's start itself. */
        if (!(f->flags & JIT_FLAG_TICKED)) {
            f->flags |= JIT_FLAG_TICKED;
            if (b->jit_opt == NULL && !jf->no_entry && ++jf->met_loop >= 2)
                js_jit_request(ctx, b, 0, !jit_unframed(b), NULL);
        }
        return co;
    }
    if (!jf->seeded && jf->sup != 4 && jf->fb != NULL && jf->nlate < JIT_LATE && !(jf->fb[(uint32_t)b->regvm_len + 2 + pc] & 8)) {
        /* nothing is known about this loop: it was not reached while the function was watched */
        jf->nlate++;
        js_jit_prof_start(ctx->rt, b, 1);
        if (JIT_IS_PROF(jf->state))
            f->jk = regvm_prof_table;
        return NULL;
    }
    for (i = 0; i < jf->nfailed; i++)
        if (jf->failed[i] == pc)
            return NULL;
    if (!(f->flags & JIT_FLAG_TICKED) && ctx->rt->jit->save == NULL) {
        /* Calls that end soon need no code for the middle of the function when there is some for its start, or will be: only one that is still
           in a loop at a later poll gets that. A file has room for both. */
        f->flags |= JIT_FLAG_TICKED;
        for (co = jf->code; co != NULL; co = co->next)
            if (co->pc == 0 && !co->dead)
                return NULL;
    }
    if (f->ctl != NULL || b->regvm_ctl_count == 0 || f->sf == NULL)
        js_jit_request(ctx, b, pc, 1, f);
    return jit_frame_code(f, pc);           /* made at once when there is no thread */
}

static __attribute__((noinline)) uint8_t *REGVM_CC regvm_t_tick(REGVM_ARGS)
{
    JSJitCode *co = js_jit_tick(ctx, f, ip);

    regvm_k = f->jk;
    if (co != NULL) {
        ip = js_jit_run_frame(ctx, f, co);
        if (ip == NULL) {
            ip = (uint8_t *)f->cap_ip;
            T_FAIL();
        }
        if (ip != (uint8_t *)jit_return_code)
            f->jk = regvm_k = jit_watch_tab(ctx->rt->jit, f->b);
    }
    __attribute__((musttail)) return REGVM_GO(ip, fr, f, ctx, regvm_k);
}

/* The interpreter goes on for compiled code. An instruction behind which the frame goes back is the start of a loop: the code for it, if there
   is some, takes over there, and else it is asked for after a few turns. */
static uint8_t *REGVM_CC regvm_t_watch(REGVM_ARGS)
{
    JSJit *J = ctx->rt->jit;
    JSFunctionBytecode *b = f->b;
    const uint8_t *last = J->watch_f == f ? J->watch_ip : NULL;
    uint32_t pc = (uint32_t)(ip - b->regvm_code);

    J->watch_f = f;
    J->watch_ip = ip;
    if (unlikely(ip < last) && pc != 0 && pc < (uint32_t)b->regvm_len && b->jit != NULL && b->jit->state == JIT_READY) {
        JSJitCode *co = jit_frame_code(f, pc);

        if (J->left != NULL && J->left->b == b) {
            /* The code for the whole function left this loop, and the rest of its turns run here or in code that keeps the frame: such an exit costs far more
               than one at the end of a call. */
            J->left_at->count += JIT_LOOP_EXITS;
            J->left->nexit += JIT_LOOP_EXITS;
            J->left = NULL;
        }
        if (co != NULL) {
            ip = js_jit_run_frame(ctx, f, co);
            if (ip == NULL) {
                f->jk = regvm_k = js_jit_plain_tab(b);
                ip = (uint8_t *)f->cap_ip;
                T_FAIL();
            }
            f->jk = regvm_k = ip != (uint8_t *)jit_return_code ? jit_watch_tab(J, b) : js_jit_plain_tab(b);
            __attribute__((musttail)) return REGVM_GO(ip, fr, f, ctx, regvm_k);
        }
        if (++b->jit->nback >= JIT_BACKS) {
            b->jit->nback = 0;
            f->jk = js_jit_plain_tab(b);
            (void)js_jit_tick(ctx, f, ip);
            J = ctx->rt->jit;
            if (f->jk == (const void *)regvm_threaded)
                f->jk = regvm_watch_table;
            regvm_k = f->jk;
        }
    }
    if (--J->watch_left <= 0 && f->jk == (const void *)regvm_watch_table)
        f->jk = regvm_k = js_jit_plain_tab(b);
    __attribute__((musttail)) return regvm_threaded[*ip](REGVM_PASS);
}

/* A poll of the engine's, with the counter just reset. 1: only the compiler wanted it. */
#if QJS_JIT_DEBUG
void js_jit_where(JSRuntime *rt, JSRegRun *f);
#endif

static int js_jit_on_poll(JSContext *ctx)
{
    JSJit *J = ctx->rt->jit;
    unsigned tick;

    if (J->hurry) {
        J->hurry = 0;
        if (J->hurry_left > 1) {
            ctx->interrupt_counter = J->hurry_left;
            return 1;
        }
    }
    /* never the same distance twice, or a loop of that length would only ever be seen at one place */
    J->rnd = J->rnd * 1103515245u + 12345u;
    tick = J->record != NULL || (J->speed != NULL && (J->jobs_out != 0 || !list_empty(&J->want))) ? JIT_SPEED_TICK : JIT_TICK;
#if QJS_JIT_DEBUG
    if (J->tick != 0)
        tick = J->tick;
    if (J->where != 0 && J->polls % J->where == 0) {
        JIT_SAY("-- where\n");
        js_jit_where(ctx->rt, ctx->rt->regvm_cur);
    }
#endif
    ctx->interrupt_counter = tick - tick / 8 + (int)((J->rnd >> 16) % (tick / 4));
    if (unlikely(J->drop)) {
        J->drop = false;
        js_jit_invalidate_kind(ctx->rt, JIT_USES_ALL);
    }
    if (QJS_JIT_AHEAD ? J->ndead : JS_RELAXED_LOAD(J->ndone) != 0 || J->ndead || J->nold)
        js_jit_job_poll(J);
#ifdef QJS_GC_STRESS
    return 0;
#else
    return ++J->polls % JIT_POLLS != 0;
#endif
}

/* ---- which table a function's frames start with ---- */

/* The table for going on in the interpreter, or in the code made from its handlers. */
static const void *js_jit_plain_tab(const JSFunctionBytecode *b)
{
    return b->jit != NULL && b->jit->base != NULL ? (const void *)regvm_base_table : (const void *)regvm_threaded;
}

static void js_jit_set_tab(JSRuntime *rt, JSFunctionBytecode *b)
{
    const JSJitFn *jf = b->jit;
    const JSJitCode *co;

    (void)rt;
    b->jit_tab = js_jit_plain_tab(b);
    if (b->jit_no != 0)
        im_look_for(rt->jit->image, b, (jf == NULL || !JIT_IS_PROF(jf->state)) && b->jit_opt == NULL);
    if (jf == NULL)
        return;
    if (JIT_IS_PROF(jf->state)) {
        b->jit_tab = regvm_prof_table;
        return;
    }
    if (jf->state != JIT_READY)
        return;
    for (co = jf->code; co != NULL; co = co->next)
        if (co->framed && !co->dead && co->code != NULL && (co->pc == 0 || b->func_kind != JS_FUNC_NORMAL))
            b->jit_tab = regvm_opt_table;
    if (b->func_kind != JS_FUNC_NORMAL && jf->sup == 2 && !(jf->bare && jit_gen_plain(b)) && jf->nfailed < JIT_MAX_FAILED)
        b->jit_tab = regvm_opt_table;       /* its resumptions are counted there */
}

/* Every function gets its fields once its register code is there. */
static void js_jit_fn_init(JSFunctionBytecode *b)
{
    if (b->jit_tab == NULL) {
        b->jit_tab = regvm_threaded;
        if (!QJS_JIT_AHEAD)
            js_jit_speed_fn(b);
        if (b->realm != NULL && b->realm->rt->jit != NULL && (b->realm->rt->jit->save != NULL || b->realm->rt->jit->image != NULL))
            js_jit_image_fn(b->realm->rt->jit, b);
    }
}

/* ---- throwing code away ---- */

static int jit_live(JSRuntime *rt, const JSJitCode *co)
{
    const JSJitAct *a, *inner = NULL;

    if (co->pins)
        return 1;
    for (a = rt->jit_act; a != NULL; inner = a, a = a->prev) {
        void **fp;

        for (fp = jit_act_top(a, inner); jit_frame_ok(fp); fp = (void **)fp[0])
            if (fp[-1] == co)
                return 1;
    }
    return 0;
}

static void jit_undepend(JSRuntime *rt, const JSJitCode *co)
{
    JSAotFacts *F = rt->aot_facts;
    int i, j, k;

    if (F == NULL)
        return;
    for (i = 0; i < F->n; i++) {
        JSAotFact *g = F->g[i];

        for (j = k = 0; j < g->ndep; j++)
            if (g->dep[j] != co)
                g->dep[k++] = g->dep[j];
        if (k == 0 && g->ndep != 0) {
            g->state = QJS_AOT_FACT_BROKEN;     /* nobody asks any more; the next sweep releases the object */
            F->sweep_pending = 1;
        }
        g->ndep = k;
    }
}

/* Free the code's memory and what it kept. The function's list still names it unless the caller took it out. */
static void jit_code_free(JSRuntime *rt, JSJitCode *co)
{
    JSJitFn *jf = co->b != NULL ? co->b->jit : NULL;
    int i;

    for (i = 0; jf != NULL && i < (int)countof(jf->gen); i++)
        if (jf->gen[i] == co)
            jf->gen[i] = NULL;
    jit_undepend(rt, co);
    if (rt->jit->left == co)
        rt->jit->left = NULL;
    if (co->dead && co->code != NULL)
        rt->jit->ndead--;
    list_del(&co->link);
    if (co->mapped)
        co->table[JJ_LINK_SELF] = 0;        /* the place is free */
    else if (co->code != NULL)
        js_jit_mem_free(rt->jit->mem, co->code, co->len);
    jit_refs_free(rt, &co->refs);
    js_free_rt(rt, co->fns);
    js_free_rt(rt, co->block);
    js_free_rt(rt, co);
}

/* Free the dead code nothing returns into any more. */
static void jit_sweep(JSRuntime *rt)
{
    struct list_head *el, *el1;

    list_for_each_safe(el, el1, &rt->jit->dead) {
        JSJitCode *co = list_entry(el, JSJitCode, link), **p;

        /* objects of the nursery may still have shapes that only this code holds */
        if (co->job != NULL || (co->died == rt->jit->ncollect && rt->nursery != NULL) || jit_live(rt, co))
            continue;
        for (p = &co->b->jit->code; *p != NULL && *p != co; p = &(*p)->next)
            ;
        if (*p == co)
            *p = co->next;
        jit_code_free(rt, co);
    }
}

/*
 * The code is wrong from now on: nothing enters it, and a frame inside it leaves at its next instruction, because a jump to an exit is
 * written over the place after each of its calls. This runs in the middle of a store, so it frees nothing and allocates nothing.
 */
static void jit_kill(JSRuntime *rt, JSJitCode *co)
{
    JSJit *J = rt->jit;
    JSFunctionBytecode *b = co->b;
    uint32_t i;

    if (co->dead)
        return;
#if QJS_JIT_DEBUG
    if (J->log != NULL)
        fprintf(J->log, "kill %u %s\n", co->log_no, J->log_why != NULL ? J->log_why : "exits");
#endif
    co->dead = 1;
    list_del(&co->link);
    list_add_tail(&co->link, &J->dead);
    co->died = J->ncollect;
    if (co->job != NULL)
        js_jit_cancel(co->job);
    if (co->code == NULL)
        return;
    J->ndead++;
    J->st_inval++;
    if (b->jit_opt == co) {
        b->jit_opt = NULL;
        b->jit_nat = b->jit->ctor ? J->ctor_stub : J->call_stub;
        b->jit_any = NULL;
        b->regvm_light_fast = b->regvm_light && (b->regvm_pic != NULL || b->regvm_pic_count == 0);
    }
    if (co->mapped) {
        co->table[JJ_LINK_DEAD] = ~(uint64_t)0;
    } else if (co->npatches != 0 || co->table != NULL) {
        if (js_jit_mem_begin(J->mem, co->code, co->len) != 0)
            abort();                /* code that must not run could not be stopped */
        if (co->table != NULL)
            co->table[JJ_LINK_DEAD] = ~(uint64_t)0;
        for (i = 0; i < co->npatches; i++) {
            uint8_t *at = co->code + co->patches[i].at;

#if defined(__x86_64__)
            *at++ = 0xe9;
#endif
            js_jit_link_jump(J->mem, at, co->code + co->patches[i].stub);
        }
        js_jit_mem_end(J->mem);
    }
}

#if QJS_JIT_DEBUG
static void js_jit_why(JSRuntime *rt, const char *why) { rt->jit->log_why = why; }
#endif

/* A value of `p` that code relied on changed. */
static void js_jit_flipped(JSRuntime *rt, JSObject *p, JSAtom atom)
{
    uint8_t *n = &rt->jit->flips[JIT_FLIP(p, atom)];

    if (*n < JIT_FLIPS_MAX)
        ++*n;
}

/* Something the code relied on changed. */
static void js_jit_invalidate(JSRuntime *rt, void *code)
{
    JSJitCode *co = code;
    JSJitFn *jf = co->b->jit;

    if (co->dead)
        return;
    jit_kill(rt, co);
    if (co->code == NULL)
        return;                     /* found out when its compile ends */
    if (++jf->nbreak >= JIT_MAX_BREAK)
        jf->state = JIT_REFUSED;
    else if (jf->state == JIT_READY)
        js_jit_prof_start(rt, co->b, 1);
    js_jit_set_tab(rt, co->b);
}

/* `b` has a second function object. Seen to at the next collection: this one is just being made. */
static void js_jit_lone_lost(JSFunctionBytecode *b)
{
    if (b->realm != NULL && b->realm->rt->jit != NULL)
        b->realm->rt->jit->lone_lost = 1;
}

/* Does the code hold a function object as the only one of a function that has more by now? */
static int jit_holds_lone(const JSJitCode *co)
{
    uint32_t i;

    for (i = 0; i < co->refs.nv; i++) {
        const JSObject *p = JS_VALUE_GET_TAG(co->refs.v[i]) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(co->refs.v[i]) : NULL;
        const JSFunctionBytecode *b = p != NULL && JS_CLASS(p) == JS_CLASS_BYTECODE_FUNCTION ? p->u.func.function_bytecode : NULL;

        /* saved code has a function object without code in the place of one that is not there */
        if (b != NULL && b->jit_lone && b->jit_clos > 1)
            return 1;
    }
    return 0;
}

/* Code made for the first function object of a function, when there was no other, is of no use for the next ones, and would keep the first and all
   it captured for as long as the code lives. It is compiled again for what is true now. */
static void jit_drop_lone(JSRuntime *rt)
{
    struct list_head *el, *el1;

    rt->jit->lone_lost = 0;
    list_for_each_safe(el, el1, &rt->jit->codes) {
        JSJitCode *co = list_entry(el, JSJitCode, link);
        JSJitFn *jf = co->b->jit;

        if (co->code == NULL || !jit_holds_lone(co)) {
            if (co->code == NULL)
                rt->jit->lone_lost = 1;         /* being compiled: looked at when it is in place */
            continue;
        }
#if QJS_JIT_DEBUG
        rt->jit->log_why = "several";
#endif
        jit_kill(rt, co);
#if QJS_JIT_DEBUG
        rt->jit->log_why = NULL;
#endif
        if (jf->state == JIT_READY)
            js_jit_prof_start(rt, co->b, 1);
        js_jit_set_tab(rt, co->b);
    }
}

static void js_jit_invalidate_kind(JSRuntime *rt, int uses)
{
    struct list_head *el, *el1;

    rt->jit->log_why = uses == JIT_USES_ALL ? "all" : uses == JIT_USES_GLOBALS ? "globals" : uses == JIT_USES_ITER ? "array iterators" : "prototypes";
    list_for_each_safe(el, el1, &rt->jit->codes) {
        JSJitCode *co = list_entry(el, JSJitCode, link);

        if (uses == JIT_USES_ALL || (co->uses & uses))
            js_jit_invalidate(rt, co);
    }
    rt->jit->log_why = NULL;
}

/* Objects made with `sh` get more room from now on: code that makes some is made again. That is not held against its functions, it happens a few times at most. */
/* The interpreter's `{}`: with as much room as the objects compiled code made at the same place needed (jh_new_object). */
static JSValue js_jit_new_object(JSContext *ctx, const JSFunctionBytecode *b, const uint8_t *ip)
{
    const JSJit *J = ctx->rt->jit;
    const YNursery *yn = ctx->rt->nursery;
    uint32_t no;

    if (J == NULL || yn == NULL || (no = J->objsite[JJ_PLACE(ip - b->regvm_code, b->regvm_len)]) == 0 || yn->site[no].pad == 0)
        return JS_NewObject(ctx);
    return JS_NewObjectFromShapeCap(ctx, js_dup_shape(ctx->object_shape), JS_CLASS_OBJECT, NULL, yn->site[no].pad);
}

static no_inline void js_jit_shape_wants(JSRuntime *rt, JSShape *sh)
{
    struct list_head *el, *el1;
    uint32_t i;

    if (rt->jit == NULL)
        return;
    rt->jit->log_why = "room";
    list_for_each_safe(el, el1, &rt->jit->codes) {
        JSJitCode *co = list_entry(el, JSJitCode, link);

        for (i = 0; i < co->refs.nmade; i++) {
            if (co->refs.made[i / 8] >> (i & 7) & 1 && (co->refs.sh[i] == sh || js_shape_root(co->refs.sh[i]) == sh)) {
                if (co->b->jit->nbreak != 0)
                    co->b->jit->nbreak--;
                js_jit_invalidate(rt, co);
                break;
            }
        }
    }
    rt->jit->log_why = NULL;
}

#if JS_ENABLE_DEBUGGER
/* The first debugger of the context comes. Code made before does not stop at `debugger`, and its calls do not say where the variables are. */
static void js_jit_debugger(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    struct list_head *el, *el1;

    if (rt->jit == NULL)
        return;
    rt->jit->log_why = "debugger";
    list_for_each_safe(el, el1, &rt->jit->codes) {
        JSJitCode *co = list_entry(el, JSJitCode, link);

        if (co->b->realm == ctx)        /* what is built into it is of the same context */
            js_jit_invalidate(rt, co);
    }
    rt->jit->log_why = NULL;
}
#endif

/* See js_gv_obj_changes. p: NULL for all global objects. */
static void js_jit_global_changed(JSRuntime *rt, JSObject *p, JSAtom atom)
{
    struct list_head *el, *el1;

    if (rt->jit == NULL)
        return;
    if (p != NULL) {
        int global = 0;

        list_for_each(el, &rt->context_list) {
            const JSContext *c = list_entry(el, JSContext, link);

            global |= (JS_VALUE_GET_TAG(c->global_obj) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(c->global_obj) == p) ||
                      (JS_VALUE_GET_TAG(c->global_var_obj) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(c->global_var_obj) == p);
        }
        if (!global)
            return;
    }
    if (atom == JS_ATOM_NULL) {
        rt->jit->gv_gen++;
        js_jit_invalidate_kind(rt, JIT_USES_GLOBALS);
        return;
    }
    rt->jit->log_why = "a global of that name";
    list_for_each_safe(el, el1, &rt->jit->codes) {
        JSJitCode *co = list_entry(el, JSJitCode, link);
        uint32_t i;

        for (i = 0; i < co->refs.nga && co->refs.ga[i] != atom; i++)
            ;
        if (i < co->refs.nga)
            js_jit_invalidate(rt, co);
    }
    rt->jit->log_why = NULL;
}

/* The global `atom`, whose value is in compiled code, is about to be written. It happens once for a global: from then on it is a variable. */
static void js_jit_const_lost(JSRuntime *rt, JSAtom atom)
{
    struct list_head *el, *el1;

    if (rt->jit == NULL)
        return;
    rt->jit->gvar[atom % JIT_GSEEN] = 1;
    rt->jit->log_why = "a constant global";
    list_for_each_safe(el, el1, &rt->jit->codes) {
        JSJitCode *co = list_entry(el, JSJitCode, link);
        uint32_t i;

        for (i = 0; i < co->refs.ngk && co->refs.gk[i] != atom; i++)
            ;
        if (i < co->refs.ngk) {
            int n = co->b->jit->nbreak;

            co->b->jit->nbreak = 0;         /* no sign that its code does not last */
            js_jit_invalidate(rt, co);
            co->b->jit->nbreak = n;
        }
    }
    rt->jit->log_why = NULL;
}

/* What an exit teaches, and whether the code is worth keeping. */
#if QJS_JIT_DEBUG
/* The kind of a value, for the log: what a failed check met. */
static void jit_log_val(JSRuntime *rt, FILE *f, JSValue v)
{
    int tag = JS_VALUE_GET_TAG(v);

    if (tag == JS_TAG_OBJECT) {
        JSObject *p = JS_VALUE_GET_OBJ(v);

        if (JS_CLASS(p) == JS_CLASS_ARRAY)
        {
            uint32_t n = JO_W(p)->fast_array ? p->u.array.count : 0, i;

            fprintf(f, "array(%" PRIx64 "):%s%s:%u:", *(uint64_t *)((char *)p + 16), JO_W(p)->fast_array ? "fast" : "slow", JS_HOLEY(p) ? "+holes" : "", n);
            for (i = 0; i < n && i < 4 && JS_ARR_GENERIC(p); i++)
                fprintf(f, "%s%d", i ? "," : "", JS_VALUE_GET_TAG(JS_ARR_VALS_RD(p)[i]));
        }
        else
            fprintf(f, "object:%d:%p:%d%s%s/%d/%d/b%d", JS_CLASS(p), (void *)JS_SHAPE(p), JS_SHAPE(p)->prop_count, JS_SHAPE(p)->is_hashed ? "" : "own",
                    JS_OUTGROWN(p) ? "out" : "", JS_SHAPE(p)->prop_size, JS_ROOM(p), container_of(p, JSMallocBlockHeader, user_data)->block_size_idx);
            if (JS_SHAPE(p)->prop_count != 0) {
                char nm[64];

                fprintf(f, "/%s", JS_AtomGetStrRT(rt, nm, sizeof(nm), get_shape_prop(JS_SHAPE(p))[0].atom));
            }
    } else if (tag == JS_TAG_INT) {
        fprintf(f, "%d", JS_VALUE_GET_INT(v));
    } else if (JS_TAG_IS_FLOAT64(tag)) {
        fprintf(f, "%.17g", JS_VALUE_GET_FLOAT64(v));
    } else if (tag == JS_TAG_BOOL) {
        fprintf(f, JS_VALUE_GET_BOOL(v) ? "true" : "false");
    } else {
        fprintf(f, tag == JS_TAG_UNDEFINED ? "undefined" : tag == JS_TAG_NULL ? "null" : tag == JS_TAG_UNINITIALIZED ? "unset" :
                   tag == JS_TAG_STRING ? "string" : tag == JS_TAG_STRING_ROPE ? "rope" : tag == JS_TAG_SYMBOL ? "symbol" : "tag%d", tag);
    }
}
#endif

/* A bit operation, which has a form for undefined, null and booleans? */
static int jit_is_bits(const uint8_t *ip)
{
    switch (regvm_rop_canonical(*ip)) {
    case ROP_bitand: case ROP_bitor: case ROP_bitxor: case ROP_shl: case ROP_sar: case ROP_not: case ROP_binary: case ROP_binary_imm:
    case ROP_binary_cpool: case ROP_binary_loc_reg: case ROP_binary_reg_loc: case ROP_binary_loc_loc:
        return 1;
    default:
        return 0;
    }
}

/* Code of this function failed at `pc` for this reason, and there are no values to look at: do without the assumption. */
static void jit_learn(JSJitFn *jf, uint32_t pc, uint32_t reason)
{
    JSFunctionBytecode *b = jf->b;
    uint8_t *fb = &jf->fb[pc], *loop = &jf->fb[(uint32_t)b->regvm_len + 2 + pc];
    JIns ins;

    switch (reason) {
    case JX_HOIST: *fb |= JF_HOIST; break;
    case JX_HOIST2: *loop |= 4; break;
    case JX_LOOP: *loop |= 1; break;
    case JX_LOOP2: *loop |= 2; break;
    case JX_WIDE: *loop |= 8; break;
    case JX_SHAPE: case JX_TARGET: *fb |= JF_SHAPE; break;
    case JX_BOUNDS: *fb |= JF_BOUNDS; break;
    case JX_OVERFLOW: *fb |= JF_OVERFLOW; break;
    case JX_TYPE:
        *fb |= strchr(regvm_rop_fmt[b->regvm_code[pc]], 'a') != NULL ? JF_TYPE : !(*fb & (JF_FLOAT | JF_NONNUM)) ? JF_FLOAT :
               !(*fb & JF_NONNUM) && jit_is_bits(b->regvm_code + pc) ? JF_NONNUM : JF_TYPE;
        break;
    case JX_COLD:
        *fb |= JF_RAN;
        if (jj_decode(&b->realm->rt->jit->lay, b->regvm_code, (uint32_t)b->regvm_len, pc, &ins) >= 0 && jj_cond_branch(&ins))
            jf->fb[pc + 1] = 1;
        break;
    }
}

static void jit_note_exit(JSContext *ctx, JitState *x, JSJitExit *e)
{
    static const uint8_t bit[JX_NREASONS] = { [JX_TYPE] = JF_TYPE, [JX_SHAPE] = JF_SHAPE, [JX_BOUNDS] = JF_BOUNDS,
                                              [JX_OVERFLOW] = JF_OVERFLOW, [JX_TARGET] = JF_SHAPE, [JX_HOIST] = JF_HOIST };
    JSRuntime *rt = ctx->rt;
    JSJitCode *co = x->co;
    JSFunctionBytecode *b = co->fns[e->blame >> 16];    /* NULL: saved code knows of a function this run has not made yet */
    JSJitFn *jf = b != NULL ? b->jit : NULL, *own = co->b->jit;
    uint32_t pc = e->blame & 0xffff, w = 1;

#if QJS_JIT_DEBUG
    if (rt->jit->log != NULL)
        fprintf(rt->jit->log, "exit %u %u %u %u %u\n", co->log_no, (uint32_t)(e - co->exits), e->reason, e->blame >> 16, pc);
#endif
    if (e->reason >= JX_NREASONS || e->reason == JX_POLL || e->reason == JX_LEAVE || e->reason == JX_INVALID || co->dead || co->early == JIT_OLD)
        return;
    if (rt->jit->image != NULL && !co->late && b != NULL)
        im_lesson(rt->jit->image, b, pc, e->reason);
    if (!QJS_JIT_AHEAD && b != NULL && !b->is_lazy && b->regvm_code != NULL && pc < (uint32_t)b->regvm_len && e->reason != JX_SELF) {
        /* a function that has only run as a part of others was never watched: what goes wrong in it is learned all the same, or the next code
           would fail at the same place */
        jf = jit_fn(rt, b);
        if (jf != NULL && jf->fb == NULL)
            (void)jit_fb_make(rt, b);
    }
    if (e->reason == JX_SELF) {
        if (b != NULL) {
            b->jit_clos = 2;                /* counted, unless its first function object was made by code that does not count */
            b->jit_self = NULL;
        }
        jit_kill(rt, co);
        if (own->state == JIT_READY)
            js_jit_prof_start(rt, co->b, 1);
        js_jit_set_tab(rt, co->b);
        return;
    }
    /* what broke the code here often goes on to break it further down: the frames made of it are watched for a while, so that the next code
       knows about all those places at once */
    rt->jit->teach_left = e->count < JIT_TEACHERS && e->reason < JX_HOIST ? JIT_TEACH : 0;
    if (jf != NULL && jf->sup == 4) {
        /* many functions share it, so what was learned is remembered for this one */
        own->selfbits |= e->reason == JX_HOIST ? 1 : e->reason == JX_HOIST2 ? 2 : e->reason == JX_LOOP || e->reason == JX_LOOP2 ? 4 :
                         ++own->nselfs == JIT_SELF_EXITS ? 8 : 0;
        if (own->nselfs == JIT_SELF_EXITS)
            own->nselfs--;
    } else if (!QJS_JIT_AHEAD && jf != NULL && jf->fb != NULL && pc < (uint32_t)b->regvm_len) {
        const JSJitSnap *s = &x->lv[0];
        int news = 0;

        if (e->reason == JX_COLD)
            w = 4;
        if (e->reason != JX_HOIST && e->reason != JX_HOIST2 && e->reason != JX_LOOP && e->reason != JX_LOOP2 && co->fns[s->fn] == b && s->pc == pc && x->n > 0) {
            /* the values that broke it are here: record them the way the profiler does, on a frame made up for it */
            JSRegRun t;
            uint32_t nr = regvm_frame_regs(b), argc = x->n == 1 && !co->framed ? (uint32_t)x->argc : s->argc, na = argc > b->arg_count ? argc : b->arg_count, i;
            JSValue *r = alloca((nr + b->var_count + na + 1) * sizeof(JSValue));
            JIns ins;

            for (i = 0; i < nr + b->var_count + na; i++)
                r[i] = JS_UNDEFINED;
            memset(&t, 0, sizeof(t));
            t.b = b;
            t.fr = r;
            t.var_buf = r + nr;
            t.arg_buf = r + nr + b->var_count;
            t.this_obj = ST_VAL(x, s->thisv);
            if (JS_VALUE_GET_TAG(ST_VAL(x, s->callee)) == JS_TAG_OBJECT)
                t.func = JS_VALUE_GET_OBJ(ST_VAL(x, s->callee));
            t.argc = argc;
            if (x->n == 1 && co->framed) {
                /* captured variables are only in the real one */
                for (i = 0; i < b->var_count; i++)
                    t.var_buf[i] = rt->jit_act->f->var_buf != NULL && i < jit_frame_vars(b) ? rt->jit_act->f->var_buf[i] : JS_UNDEFINED;
            }
            if (x->n == 1)
                for (i = 0; i < b->arg_count; i++)
                    t.arg_buf[i] = JIT_ARGS(x->fp)[i];
            if (x->n == 1 && !co->framed)
                for (i = b->arg_count; i < argc; i++)
                    t.arg_buf[i] = rt->jit_act->argv[i];
            for (i = 0; i < s->n; i++) {
                const uint32_t *q = &co->words[s->first + 2 * i];
                JSValue v = ST_VAL(x, q[1]);
                uint32_t d = JD_IDX(q[0]);

                if (JD_KIND(q[0]) == JD_MORE) {
                    /* a captured variable: what is in its cell */
                    d = JD_IDX2(q[0]);
                    if (JD_KIND2(q[0]) == JD_CELLV && d < b->var_count)
                        t.var_buf[d] = *((JSVarRef *)JS_VALUE_GET_PTR(v))->pvalue;
                    else if (JD_KIND2(q[0]) == JD_CELLA && d < na)
                        t.arg_buf[d] = *((JSVarRef *)JS_VALUE_GET_PTR(v))->pvalue;
                    continue;
                }
                switch (JD_KIND(q[0])) {
                case JD_REG: if (d < nr) r[d] = v; break;
                case JD_VAR: if (d < b->var_count) t.var_buf[d] = v; break;
                default: if (d < na) t.arg_buf[d] = v; break;
                }
            }
#if QJS_JIT_DEBUG
            if (rt->jit->log != NULL && e->count < 2) {
                fprintf(rt->jit->log, "met %u %u", co->log_no, (uint32_t)(e - co->exits));
                for (i = 0; i < nr; i++)
                    if (!JS_IsUndefined(r[i])) {
                        fprintf(rt->jit->log, " r%u=", i);
                        jit_log_val(rt, rt->jit->log, r[i]);
                    }
                for (i = 0; i < b->arg_count && i < 6; i++) {
                    fprintf(rt->jit->log, " a%u=", i);
                    jit_log_val(rt, rt->jit->log, t.arg_buf[i]);
                }
                fprintf(rt->jit->log, "\n");
            }
#endif
            news = js_jit_prof_op(ctx, &t, r, b->regvm_code + pc, &ins);
            if (e->reason == JX_COLD && jj_cond_branch(&ins)) {
                jf->fb[pc] |= JF_RAN;
                jf->fb[pc + 1] = 1;
                news = 1;
            }
        }
        if (e->reason == JX_HOIST) {
            /* code from before the arrays here got another storage says nothing about the next */
            if (co->born >= jf->widened)
                jf->fb[pc] |= JF_HOIST;
        } else if (e->reason == JX_HOIST2) {
            jf->fb[(uint32_t)b->regvm_len + 2 + pc] |= 4;
        } else if (e->reason == JX_LOOP || e->reason == JX_LOOP2) {
            jf->fb[(uint32_t)b->regvm_len + 2 + pc] |= e->reason == JX_LOOP ? 1 : 2;
        } else if (e->reason == JX_WIDE) {
            jf->fb[(uint32_t)b->regvm_len + 2 + pc] |= 8;
        } else if (!news && bit[e->reason]) {
            /* nothing new in the feedback, and code made from it failed here before: do without the assumption */
            if ((own->ninval >= JIT_FORCE || ((jf->fb2[pc] & bit[e->reason]) && co->born >= jf->taught)) &&     /* and it knew. One step for all exits here: the next code */
                (e->reason != JX_TYPE || e->count == 0))                        /* may already do */
                /* of an int that was none, a double is the likely reason */
                jf->fb[pc] |= e->reason != JX_TYPE || strchr(regvm_rop_fmt[b->regvm_code[pc]], 'a') != NULL ? bit[e->reason] : !(jf->fb[pc] & (JF_FLOAT | JF_NONNUM)) ? JF_FLOAT :
                              !(jf->fb[pc] & JF_NONNUM) && jit_is_bits(b->regvm_code + pc) ? JF_NONNUM : JF_TYPE;
        }
    }
    e->count = (uint16_t)(e->count + w);
    co->nexit += w;
    rt->jit->left = co->framed ? NULL : co;
    rt->jit->left_at = e;
    /* an exit costs about what compiling a few bytes does: the larger the code, the more of them a new one has to save */
    w = co->ninstr / JIT_EXIT_BYTES;
    if (im_only(rt->jit) && !co->late)
        w += JIT_ONLY_EXITS;                /* there will be no other */
    if (e->count < JIT_SITE_EXITS + w && co->nexit < JIT_CODE_EXITS + 2 * w)
        return;
    /* what its other exits say is learned too, else a function with many such places loses its code once for each of them */
    for (uint32_t k = 0; k < co->nexits; k++) {
        const JSJitExit *q = &co->exits[k];
        JSFunctionBytecode *qb = co->fns[q->blame >> 16];
        JSJitFn *qf = qb != NULL ? qb->jit : NULL;
        uint32_t at = q->blame & 0xffff;

        if ((q != e && q->count < 2) || q->reason >= JX_NREASONS || qf == NULL || qf->fb2 == NULL || at >= (uint32_t)qb->regvm_len)
            continue;
        if (q->reason == JX_SHAPE && own->ninval >= JIT_LEARN_SHAPES)
            /* this function meets new shapes again and again: from now on those known are compiled and the engine is asked about others */
            qf->fb[at] |= JF_SHAPE;
        if (bit[q->reason] & ~qf->fb2[at])
            qf->taught = ++rt->jit->ntaught;
        else if (q->reason == JX_SHAPE)
            /* the second time its shapes were not all: a place many of them reach, where asking the engine is cheaper than learning each */
            qf->fb[at] |= JF_SHAPE;
        qf->fb2[at] |= bit[q->reason];
    }
    if (e->reason == JX_COLD && co->pc == 0 && own->state == JIT_READY && !QJS_JIT_AHEAD && !im_only(rt->jit) && !co->late &&
        (co->early == JIT_AGAIN || (own->ncold + 1) % JIT_COLDS != 0)) {
        /* What it came to is known by now, and so is what followed (teach_left). The next poll has it made again, and until that is done this code is better than none. */
        if (co->early != JIT_AGAIN) {
            own->ncold++;
            own->nearly = min_int(own->nearly, JIT_MAX_EARLY - 1);
            co->early = JIT_EARLY;
            co->polls = JIT_EARLY_POLLS;
        }
        co->nexit = 0;
        for (uint32_t k = 0; k < co->nexits; k++)
            co->exits[k].count = 0;
        return;
    }
    jit_kill(rt, co);
    if (!co->late)                          /* else it is put in place again, with what exists by now */
        im_give_up(rt->jit, co->b);
    /* a place never seen before says nothing against the rest of what is known: only several of them count */
    if (e->reason == JX_COLD && ++own->ncold % JIT_COLDS != 0) {
        if (own->state == JIT_READY)
            js_jit_prof_start(rt, co->b, 1);
    } else if (++own->ninval >= JIT_MAX_INVAL)
        own->state = JIT_REFUSED;
    else if (own->state == JIT_READY)
        js_jit_prof_start(rt, co->b, 1);
    js_jit_set_tab(rt, co->b);
}

/* ---- with the function's bytecode ---- */

/* Free the code of the function and all that was recorded about it. */
static void jit_fn_clear(JSRuntime *rt, JSFunctionBytecode *b, JSJitFn *jf)
{
    JSJitCode *co, *next;
    uint32_t i;
    int k;

    if (rt->jit->record != NULL)
        js_jit_speed_keep(rt, jf);
    b->jit_opt = NULL;
    if (jf->waits)
        list_del(&jf->wlink);
    if (++rt->jit->step_gen == 0)
        rt->jit->step_gen = 1;
    for (co = jf->code; co != NULL; co = next) {
        next = co->next;
        if (co->job != NULL)
            js_jit_drop_job(rt->jit, co->job);
        jit_code_free(rt, co);
    }
    for (i = 0; i < jf->ncalls; i++)
        for (k = 0; k < JC_WAYS; k++) {
            JSJitTarget *t = &jf->calls[i].t[k];

            if (t->bc) JS_FreeValueRT(rt, JIT_BCVAL(t->bc));
            if (t->extra) JS_FreeValueRT(rt, JIT_BCVAL(t->extra));
            if (t->fobj) JS_FreeValueRT(rt, JIT_OBJVAL(t->fobj));
        }
    for (i = 0; i < jf->ngets; i++) {
        if (jf->gets[i].shape) js_free_shape(rt, jf->gets[i].shape);
        if (jf->gets[i].holder) JS_FreeValueRT(rt, JIT_OBJVAL(jf->gets[i].holder));
        if (jf->gets[i].getter) JS_FreeValueRT(rt, JIT_OBJVAL(jf->gets[i].getter));
    }
    for (i = 0; i < jf->naccs; i++) {
        JS_FreeValueRT(rt, jf->accs[i].key);
        for (k = 0; k < jf->accs[i].n; k++) {
            js_free_shape(rt, jf->accs[i].w[k].sh);
            if (jf->accs[i].w[k].to) js_free_shape(rt, jf->accs[i].w[k].to);
        }
    }
    if (jf->base)
        js_jit_base_free(rt->jit, jf->base);
    if (rt->jit->br_fn == jf)
        rt->jit->br_f = NULL;
    js_free_rt(rt, jf->calls);
    js_free_rt(rt, jf->gets);
    js_free_rt(rt, jf->accs);
    js_free_rt(rt, jf->fb);
    js_free_rt(rt, jf->fb2);
    js_free_rt(rt, jf->cnt);
    for (k = 0; k < jf->nloop; k++)
        js_free_rt(rt, jf->ltypes[k]);
}

static void js_jit_free_fn(JSRuntime *rt, JSFunctionBytecode *b)
{
    JSJitFn *jf = b->jit;

    b->jit = NULL;
    jit_fn_clear(rt, b, jf);
    list_del(&jf->link);
    js_free_rt(rt, jf);
}

/* The function forgets the objects it met, and the code made for them: see JS_RunGCWithoutSiteCaches. That says nothing against it, so it is watched again
   at once. Code that a frame is still in, and its references, go later (jit_sweep). */
static void js_jit_forget_met(JSRuntime *rt, JSFunctionBytecode *b)
{
    JSJitFn *jf = b->jit;
    JSJitCode *co;
    uint32_t i, n;
    int k, killed = 0;

    for (co = jf->code; co != NULL; co = co->next)
        if (!co->dead && (co->refs.nv != 0 || co->refs.nsh != 0)) {
            jit_kill(rt, co);
            killed = 1;
        }
    for (i = 0; i < jf->ncalls; i++)
        if (jf->calls[i].n != JC_MANY) {
            for (k = 0; k < jf->calls[i].n; k++)
                jit_target_free(rt, &jf->calls[i].t[k]);
            jf->calls[i].n = 0;
        }
    n = jf->ngets;
    jf->ngets = 0;
    for (i = 0; i < n; i++) {
        if (jf->gets[i].shape) js_free_shape(rt, jf->gets[i].shape);
        if (jf->gets[i].holder) JS_FreeValueRT(rt, JIT_OBJVAL(jf->gets[i].holder));
        if (jf->gets[i].getter) JS_FreeValueRT(rt, JIT_OBJVAL(jf->gets[i].getter));
    }
    n = jf->naccs;
    jf->naccs = 0;
    for (i = 0; i < n; i++) {
        JS_FreeValueRT(rt, jf->accs[i].key);
        for (k = 0; k < jf->accs[i].n; k++) {
            js_free_shape(rt, jf->accs[i].w[k].sh);
            if (jf->accs[i].w[k].to) js_free_shape(rt, jf->accs[i].w[k].to);
        }
    }
    if (killed && jf->state == JIT_READY)
        js_jit_prof_start(rt, b, 1);
    js_jit_set_tab(rt, b);
}

static void js_jit_mark_fn(JSRuntime *rt, JSFunctionBytecode *b, JS_MarkFunc *mark_func)
{
    const JSJitFn *jf = b->jit;
    const JSJitCode *co;
    uint32_t i;
    int k;

    for (co = jf->code; co != NULL; co = co->next)
        jit_refs_mark(rt, &co->refs, mark_func);
    for (i = 0; i < jf->ncalls; i++)
        for (k = 0; k < JC_WAYS; k++) {
            const JSJitTarget *t = &jf->calls[i].t[k];

            if (t->bc) mark_func(rt, GC_HDR(t->bc));
            if (t->extra) mark_func(rt, GC_HDR(t->extra));
            if (t->fobj) mark_func(rt, GC_HDR(t->fobj));
        }
    for (i = 0; i < jf->ngets; i++) {
        if (jf->gets[i].shape) mark_func(rt, GC_HDR(jf->gets[i].shape));
        if (jf->gets[i].holder) mark_func(rt, GC_HDR(jf->gets[i].holder));
        if (jf->gets[i].getter) mark_func(rt, GC_HDR(jf->gets[i].getter));
    }
    for (i = 0; i < jf->naccs; i++) {
        JS_MarkValue(rt, jf->accs[i].key, mark_func);
        for (k = 0; k < jf->accs[i].n; k++) {
            mark_func(rt, GC_HDR(jf->accs[i].w[k].sh));
            if (jf->accs[i].w[k].to) mark_func(rt, GC_HDR(jf->accs[i].w[k].to));
        }
    }
}

#include "quickjs-jit-help.inc"
#include "quickjs-jit-prof.inc"
#include "quickjs-jit-snap.inc"
#include "quickjs-jit-base.inc"
#include "quickjs-jit-speed.inc"
#include "quickjs-jit-image.inc"
#include "quickjs-jit-api.inc"
