/*
 * JIT for the register VM: the builder's state, shared by quickjs-jit-build.c and quickjs-jit-inline.c.
 */
#ifndef QUICKJS_JIT_BUILD_H
#define QUICKJS_JIT_BUILD_H

#include "quickjs-jit-ir.h"

#define JB_ITERS 8

/* What the pre-scan found out about a function. */
enum {
    SM_START = 1, SM_HEADER = 2, SM_UNSUP = 4,
    SM_LEAVES = 8                   /* a sentinel_drop that takes away the way back out of a finally block: `break`, `continue` or `return` in there */
};

typedef struct JJScanLoop {
    uint32_t header, end;           /* addresses of the first instruction and of the last back edge */
    uint64_t *written;              /* registers, then variables */
    uint8_t *kind;                  /* what the loop writes to each of them, as far as the feedback tells */
} JJScanLoop;

/* What an instruction reads, then what it writes: positions in the environment, from `at` on in JJScan.rwx. */
typedef struct JJScanRW {
    uint32_t at;
    int32_t tgt, handler, hreg;
    uint8_t nr, nw, ok, fall;       /* ok 0: an instruction optimized code never contains */
} JJScanRW;

typedef struct JJScan {
    uint32_t nins, words, nret;
    uint16_t *idx;                  /* instruction number per address, 0xffff inside an instruction */
    uint8_t *mark;                  /* SM_* per address */
    JIns *ins;
    JJScanRW *rw;                   /* per instruction */
    JJ_VEC(uint16_t) rwx;
    uint64_t *live;                 /* live registers and variables before each instruction */
    JJ_VEC(JJScanLoop) loops;
    uint16_t *ord, *pos;            /* the instructions in the order they are translated, and where each stands in it; NULL: by address */
    uint8_t unsup, branches, irreducible;
    uint8_t steps;                  /* has instructions only the interpreter's frame can run */
    uint8_t argout;                 /* arguments[i] past the end was read */
    uint8_t argsteps;               /* has some that need to know what the call passed */
    uint64_t *hlive;                /* what the handlers of the function read, or NULL */
    uint8_t bare;                   /* what needs a frame has a form that does without one: the function may be inlined */
    uint8_t niter;                  /* for-of loops: what is known of each has three places in the environment */
    uint16_t iw[JB_ITERS];          /* the registers each works on; nested ones may use the same */
    uint32_t ipc[JB_ITERS];         /* where it starts */
    uint64_t *cap;                  /* per instruction: the variables and arguments that may live in a cell before it; or NULL */
    uint8_t capbad;                 /* that could not be found out */
    uint8_t *regmem;                /* one byte per register: an iterator's, which stays in the frame, where a throw closes it; or NULL */
} JJScan;

/* The values an int can have, as far as the operations around it tell. */
void jj_range(JGraph *g, uint32_t n, int64_t *lo, int64_t *hi, int depth);

static inline uint32_t jb_pos(const JJScan *sc, uint32_t i) { return sc->pos != NULL ? sc->pos[i] : i; }
static inline uint32_t jb_ord(const JJScan *sc, uint32_t p) { return sc->ord != NULL ? sc->ord[p] : p; }

typedef struct PEdge { uint32_t from; uint32_t *env; } PEdge;
/* The control stack of an inlined function, innermost entry first. Equal stacks are the same list. */
typedef struct JCtl { struct JCtl *up, *all; uint8_t kind; uint16_t reg, n; uint32_t pc; uint32_t at; /* an iterator's place in the environment */ } JCtl;
typedef struct PB { JJ_VEC(PEdge) e; JCtl *ctl; } PB;
typedef struct LPhi { uint32_t idx, node, in; } LPhi;
/* A field of an object without memory that the loop changes. */
typedef struct LVPhi { uint32_t id, field, node, in; } LVPhi;

typedef struct BLoop {
    uint32_t header_pc, end_pc, preheader;
    int loop;                       /* number in the graph, plus one */
    JCtl *ctl;
    JJ_VEC(PEdge) back;
    JJ_VEC(LPhi) phis;
    JJ_VEC(LVPhi) vphis;
    struct JVObj **vs;              /* the objects without memory at its start */
    uint32_t nvs;
} BLoop;

/* A finally block being translated for one of the places that enter it. */
typedef struct JFin { struct JFin *up; uint32_t ret, at; PB *pb; int depth; } JFin;      /* at, ret: the place that enters it, and the one behind that */
/* An edge back to a loop that starts before the place the code is entered at. */
typedef struct JLate { uint32_t pc; PEdge e; } JLate;

typedef struct RetEdge { uint32_t from, val; int dirty; } RetEdge;

/* One function being built: the compiled one, or an inlined callee. */
/* The call of an async function that never waits, while the JS version of it (JJInput.asyncfn) is built in: what its body is given. */
typedef struct JBody {
    uint32_t thisv, args[JJ_MAX_CALL_ARGS];
    int argc, fn, done;             /* the function's number in fns; the body was built */
} JBody;

typedef struct Inst {
    JBody *body;                    /* of that JS version; else NULL */
    JJFn *fn;
    uint32_t fni;
    struct Inst *parent;
    uint32_t *env;                  /* the node each register, then each variable, then each argument holds */
    uint32_t nargs, argc;           /* declared; passed by the call */
    uint32_t *xargs;                /* what the call passed, when an instruction of the function counts it; else NULL */
    uint32_t callee, thisv;
    uint32_t psnap, psnap_ver;      /* the caller's state */
    uint32_t call_pc, ret_pc;       /* in the caller */
    int dst;                        /* the caller's register for the result */
    int ctor, depth;
    double share;                   /* the part of all runs of the function that happen here, when they were counted */
    uint32_t newt;                  /* new.target, if it was entered by `new` or super() */
    const JJCallee *ntc;            /* what is known of that: the object super() makes; or NULL */
    uint32_t key;                   /* names this inlining position in every try */
    PB *pb;
    BLoop loops[JJ_MAX_LOOP_DEPTH];
    int nloops;
    uint8_t saw;                    /* the engine's own function for a method of arrays: the storage the arrays had that are `this` (JJ_STORE_SAW); else 0 */
    uint32_t made;                  /* such a function: the call that makes the array it fills (JH_ARR_PRISTINE, JH_ARR_LIKE), when that is to hold numbers; else JN_NONE */
    uint8_t bare;                   /* it has no frame while its code runs: one is made when that is left */
    JCtl *ctl, *ctls;               /* what is open now; every list made */
    JFin *fin;
    JJ_VEC(JLate) late;
    JJ_VEC(RetEdge) rets;
} Inst;

/* What is known on one path about an object that need not be in memory. The J_VOBJ node stands for it in registers and fields, always. */
typedef struct JVObj {
    uint32_t node;
    uint32_t real;                  /* what it became in memory, or JN_NONE */
    uint32_t shape, n;              /* JV_ARRAY: an array */
    uint32_t f[JJ_MAX_VFIELDS];
    const JJClos *clos;
    uint32_t key, pc, seq;          /* where it was made, by the same name in every try */
    uint32_t epoch;                 /* a record from before the last fork of the state is shared: it is copied before a change */
    uint8_t cap;                    /* fields to make room for */
} JVObj;
typedef struct VSet { uint8_t in[JJ_MAX_VIDS + 1]; uint8_t todo[JJ_MAX_VIDS + 1]; uint32_t n; } VSet;
/* The state of them at the end of a block. */
typedef struct JVState { JVObj **vs; uint32_t n, ver; } JVState;

typedef struct JKnow { uint32_t node, shape, ver, block; } JKnow;
typedef struct JSlotFact { uint32_t obj, off, val, ver, block; } JSlotFact;
typedef struct JKnowFn { uint32_t node; const void *bc; } JKnowFn;
typedef struct JFix { uint32_t holder, slot, target; } JFix;
#define FIX_CELL 0xffffffffu        /* in place of a slot: the holder is a cell */

#define JB_HASH  4096
#define JB_KNOW  64                 /* a power of two */
#define JB_WIDEN 256
#define JB_RAW   0x80000000u        /* marks a helper operand that is not a JS value */

typedef struct JBWiden { uint32_t key, pc, idx; int rep; } JBWiden;
/* Kept from one try to the next. */
struct JBWidenTab { JBWiden w[JB_WIDEN]; int n; int again; };

#define JB_FRESH 8
typedef struct JB {
    JGraph *g;
    Inst *inst;
    const JIns *ins;
    uint32_t cur;                   /* block being filled, or JN_NONE */
    uint32_t pc;
    uint8_t saw;                    /* of the next Inst */
    uint32_t made;                  /* the same */
    uint8_t small;                  /* the instruction being built seldom runs */
    uint32_t snap_pre, snap_pos;    /* of the current instruction, once made */
    int effect;                     /* the current instruction did something that shows */
    int awaits;                     /* those behind which the code goes on */
    int dirty;                      /* an assumption may have broken since the last PATCH */
    int dead;                       /* the current block ended in an exit */
    int loop, depth;
    uint32_t ver[E_NCLASS], vernext;
    struct { uint32_t node, ver, room; } fresh[JB_FRESH];  /* objects this code made: nothing has changed what CHECK_PLAIN looks at while the version is the same */
    uint32_t nfresh;
    uint32_t hash[JB_HASH];
    uint16_t chash[512];            /* constants by value: the last one with this hash, plus one */
    uint32_t *hnext, *nver;
    JKnow know[JB_KNOW];
    uint32_t nknow;
    JSlotFact slot[JB_KNOW];
    uint32_t nslot;
    JKnowFn kfn[JB_KNOW];
    uint32_t nkfn;
    JVObj **vs;                     /* by the number in the J_VOBJ node; NULL: not made on this path, or nothing names it any more */
    uint32_t nvs, vscap, nvid;      /* length of that, room in it; numbers given out */
    VSet vset;                      /* the ones that matter where the paths being joined meet */
    uint32_t epoch;
    int vshared;                    /* `vs` belongs to a block's end, too */
    JVState *bvs;                   /* by block */
    uint32_t vver, vvernext;        /* changes with every change of a virtual object */
    uint8_t vbusy[JJ_MAX_VIDS + 1];
    JFix fix[JJ_MAX_VOBJ];
    int nfix, matdepth;
    uint32_t *extra[JJ_MAX_CALL_ARGS + 8];  /* nodes held in local variables of the builder */
    int nextra;
    JBody *body;                    /* for the next function built in */
    uint32_t after;                 /* what follows the join being made, for what is read there; JN_NONE: everything */
    uint8_t selfk;                  /* the function object was found to be JJInput.self_obj */
    struct { uint32_t fn, slot, val, ver, block; } cellfact;    /* the last store to a closure's variable; fn JN_NONE: none */
    const JJSite *acc;              /* stands for the inline cache in the current access, which has none; or NULL */
    uint32_t akey;                  /* the private name it uses, or JN_NONE */
    uint8_t aelem;                  /* it is `o[key]`: akey is a string or a symbol. JF_SHAPE says nothing there, as every plain object has it: a check
                                       that fails leaves JF_TYPE */
    int budget;
    int ncalls;                     /* calls of functions left in the code */
    int again;
    JBWiden widen[JB_WIDEN];
    int nwiden;
    uint32_t run, runfr, runvars, runargs;   /* the interpreter's frame, its registers and its variables; JN_NONE without one */
    uint32_t *infr;                 /* the node each register of that frame holds the value of, while the block is `infr_blk` */
    uint32_t infr_blk;
} JB;

typedef struct RW { int nr, nw; int r[JJ_MAX_CALL_ARGS + 12]; int w[8]; int32_t tgt; int fall, step; /* 1: needs the frame, 2: or an inlined call */ int32_t handler; int hreg; } RW;
int jf_rw(const JIns *s, RW *q);
int jj_rw(const JIns *s, RW *q);
void jj_args_kind(JIns *s, uint32_t nargs);
int jf_bare(int op);
uint32_t jb_arg(JB *jb, const Inst *in, int32_t i);
int jb_add_brand(JB *jb, uint32_t o, uint32_t home);
uint32_t jf_cell_get(JB *jb, uint32_t c);
void jf_cell_set(JB *jb, uint32_t c, uint32_t v);
uint32_t jf_own_cell(JB *jb, uint32_t *callee, uint32_t *slot);
void jf_cells_for(JB *jb, Inst *in, uint32_t pc);
const JJClos *jb_clos(const JJFn *fn, int32_t idx);
uint32_t jb_vcell(JB *jb, uint32_t value);
uint32_t jb_vfunc(JB *jb, const JJClos *c, uint32_t maker, const uint32_t *cells);
JVObj *jb_vfunc_of(JB *jb, uint32_t n);
void jb_enter(JB *jb, uint32_t b);
JVObj *jb_vset(JB *jb, uint32_t n);
void jb_vchanged(JB *jb);
/* The object without memory that `n` stands for here, or NULL. Only to look at. */
static inline JVObj *jb_virt(JB *jb, uint32_t n)
{
    const JNode *x = jj_at(jb->g, n);
    JVObj *v;

    if (x->op != J_VOBJ || x->aux >= jb->nvs || (v = jb->vs[x->aux]) == NULL || v->real != JN_NONE)
        return NULL;
    return v;
}
/* `n`, or the object in memory it stands for by now. */
static inline uint32_t jb_res(JB *jb, uint32_t n)
{
    const JNode *x = jj_at(jb->g, n);

    if (x->op == J_VOBJ && x->aux < jb->nvs && jb->vs[x->aux] != NULL && jb->vs[x->aux]->real != JN_NONE)
        return jb->vs[x->aux]->real;
    return n;
}
int jb_cap_scan(JGraph *g, JJFn *fn);
static inline int is_cell(JB *jb, uint32_t n) { return (jj_at(jb->g, n)->type & JT_CELL) != 0; }
int jb_copy_props(JB *jb, const uint32_t *v, int n, int rest);
int jb_iter_plain(JB *jb);
void jb_iterable(JB *jb, uint32_t o);
int jb_define_known(JB *jb, uint32_t o, uint32_t key, uint32_t v);
void jf_translate(JB *jb, Inst *in, const JIns *s);
void jf_hand_over(JB *jb);
void jf_frame_arg(JB *jb, Inst *in, const JIns *s);
uint32_t jf_load_reg(JB *jb, Inst *in, uint32_t x);
void jf_store_reg(JB *jb, Inst *in, uint32_t x, uint32_t v);
void jb_bump_cells(JB *jb);
void jb_edge(JB *jb, uint32_t pc, int32_t from_pc);
int jb_walk(JB *jb, Inst *in, uint32_t start_pc);
void jb_call_state(JB *jb, uint32_t id);
uint32_t jf_load_var(JB *jb, Inst *in, uint32_t slot);
void jf_store_var(JB *jb, Inst *in, uint32_t slot, uint32_t v);
uint32_t jb_vregexp(JB *jb, uint32_t pattern, uint32_t bc);
JVObj *jb_vregexp_of(JB *jb, uint32_t n);
uint32_t jb_varray(JB *jb, uint32_t n, const uint32_t *v);
uint32_t jb_getter(JB *jb, const JJPicWay *w, uint32_t thisv);
void jb_setter(JB *jb, const JJPicWay *w, uint32_t o, uint32_t v);
uint32_t jb_get_element(JB *jb, uint32_t o, uint32_t k);
int jb_saw_numbers(const JB *jb);
uint32_t jb_pop_number(JB *jb, uint32_t o, int store);
uint32_t jb_pop_value(JB *jb, uint32_t o);
uint32_t jb_any_element(JB *jb, uint32_t o, uint32_t i, int store);
uint32_t jb_push_number(JB *jb, uint32_t o, uint32_t v, int store);
JJScan *jb_scan(JGraph *g, JJFn *fn);
int jb_fail(JB *jb, const char *why);
uint32_t jb_block(JB *jb);
uint32_t jb_raw(JB *jb, int op, int rep, int type, uint32_t a, uint32_t b, uint32_t c, uint32_t aux);
uint32_t jb_node(JB *jb, int op, int rep, int type, uint32_t a, uint32_t b, uint32_t c, uint32_t aux);
const JJFobj *jb_fobj_of(JB *jb, uint32_t node);
uint32_t jb_check(JB *jb, int op, int rep, int type, uint32_t a, uint32_t b, uint32_t aux, int reason);
uint32_t jb_check3(JB *jb, int op, int rep, int type, uint32_t a, uint32_t b, uint32_t c, uint32_t aux, int reason);
uint32_t jb_const_index(JB *jb, uint64_t v);
uint32_t jb_const(JB *jb, uint64_t v);
uint32_t jb_i32(JB *jb, int32_t v);
uint32_t jb_bool(JB *jb, int v);
uint32_t jb_f64(JB *jb, double d);
uint32_t jb_undef(JB *jb);
uint32_t jb_ptr(JB *jb, const void *p);
uint32_t jb_num(JB *jb, uint32_t v);
uint32_t jb_atom(JB *jb, uint32_t atom);
uint32_t jb_tag(JB *jb, uint32_t n);
uint32_t jb_obj(JB *jb, uint32_t n);
uint32_t props_of(JB *jb, uint32_t obj, uint32_t off);
uint32_t jb_int(JB *jb, uint32_t n);
uint32_t jb_dbl(JB *jb, uint32_t n);
uint32_t jb_to_int32(JB *jb, uint32_t n, int fb);
uint32_t jb_not(JB *jb, uint32_t n);
uint32_t jb_truth(JB *jb, uint32_t n);
uint32_t jb_call(JB *jb, int op, int helper, int rep, int type, int n, const uint32_t *args);
uint32_t jb_round(JB *jb, int mode, uint32_t a);
uint32_t jb_fcall2(JB *jb, int helper, uint32_t a, uint32_t b);
void jb_exit(JB *jb, int reason);
uint32_t jb_parent_snap(JB *jb, Inst *in);
uint32_t jb_snap_at(JB *jb, uint32_t pc);
uint32_t jb_snap_pre(JB *jb);
uint32_t jb_snap_pos(JB *jb);
uint32_t jb_vobj(JB *jb, uint32_t shape, uint32_t nfields);
uint32_t jb_materialise(JB *jb, uint32_t n);
void jb_know_shape(JB *jb, uint32_t obj, uint32_t shape);
void jb_know_fn(JB *jb, uint32_t node, const void *bc);
uint32_t jb_get_field(JB *jb, uint32_t o, uint32_t atom, int site);
void jb_put_field(JB *jb, uint32_t o, uint32_t atom, int site, uint32_t v);
uint32_t jb_get_private(JB *jb, uint32_t o, uint32_t key);
void jb_put_private(JB *jb, uint32_t o, uint32_t key, uint32_t v, int define);
void jb_check_brand(JB *jb, uint32_t o, uint32_t func);
uint32_t jb_new_object(JB *jb, Inst *in, const JIns *s, int bare);
void jb_init_fields(JB *jb, uint32_t func, uint32_t o);
int jb_body(JB *jb, Inst *in, uint32_t start_pc);
uint32_t jb_split(JB *jb, uint32_t cond, uint32_t *taken);
void jb_end_block(JB *jb);
void jb_resume(JB *jb, uint32_t block);
uint32_t jb_join(JB *jb, uint32_t dom, const PEdge *e, uint32_t n, const uint32_t *vals);
const JJCall *jb_call_feedback(JB *jb);
const JJCall *jb_call_feedback_at(JB *jb, uint32_t pc);
uint32_t jb_do_call(JB *jb, uint32_t callee, uint32_t thisv, uint32_t *args, int argc, int dst, int ctor);

void jb_self_check(JB *jb, Inst *in);

#endif /* QUICKJS_JIT_BUILD_H */
