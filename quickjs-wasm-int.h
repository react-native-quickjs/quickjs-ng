/*
 * WebAssembly: what the parts of the compiler share (the builder, the optimizer, and the driver).
 */
#ifndef QUICKJS_WASM_INT_H
#define QUICKJS_WASM_INT_H

#include "quickjs-wasm.h"

#if QJS_WASM
#include "quickjs-jit-asm.h"

struct JWComp {
    const JWModule *m;
    JJArena a;
    size_t cap;
    JJInput *in;                    /* only its empty fields are looked at */
    JJLayout lay;
    JWCall *calls;                  /* of the last function */
    uint32_t callcap;
    uint8_t *known;                 /* per type: what calls through the first table can rely on, plus one */
    int guard;                      /* accesses are not compared with the size of the memory */
    int notes;                      /* the next function is compiled for jw_places_of */
    JGraph *g;                      /* of it, */
    JJOutput *o;
};

/* A function with a longer body keeps its locals in the frame, and gets no optimization that looks past a block. */
#define JW_PLAIN_BODY   300000
#define JW_MAX_COPIES   (2u << 20)  /* the same when this many copies of locals were made for branches, */
#define JW_MAX_LOOPS    500         /* or with this many loops */
#define JW_MAX_BLOCKS   65000
#define JW_MAX_NODES    1500000
#define JW_INL_BODY     80
#define JW_INL_DEPTH    2           /* a third level makes much more code of large programs, and none faster */
#define JW_INL_TOTAL    4000
#define JW_INL_AGAIN    2           /* how often a function is taken into itself, */
#define JW_INL_SELF     60          /* if it is no larger than this, */
#define JW_INL_SELF_TOTAL 300       /* and as long as no more than this was taken in */

enum { JWB_OK, JWB_INVALID, JWB_LARGE, JWB_MEMORY, JWB_AGAIN, JWB_SAME };
/* Check the body of function `i`; with `g` build its graph. INVALID: `r` has the error. AGAIN: try with `plain`. SAME: start again, as a
   function that catches exceptions is known to do so only now. */
int jw_build(JWComp *c, uint32_t i, int plain, int direct, JGraph *g, JWRd *r);
int jw_optimize(JWComp *c, JGraph *g);
/* Put loops with vectors in front of loops over single numbers: how many, or -1 when there is no memory. */
int jw_vectorize(JWComp *c, JGraph *g);

#endif /* QJS_WASM */
#endif /* QUICKJS_WASM_INT_H */
