/*
 * Regexp matchers compiled at run time (quickjs-jit-regexp.c).
 */
#ifndef QUICKJS_JIT_RX_H
#define QUICKJS_JIT_RX_H
#include "quickjs-jit-ir.h"

typedef struct JJRxOut {
    uint8_t *code, *data;           /* in the arena */
    uint32_t len, data_len;
    JReloc *relocs;                 /* calls of helpers */
    uint32_t nrelocs;
    uint32_t *bases;                /* places in the code that take the address of the data */
    uint32_t nbases;
    uint32_t *labels;               /* the data starts with the addresses of these places in the code */
    uint32_t nlabels;
    /* with `link`: addresses come from a table, whose entries are these; nothing is to be written into the code */
    const JLink *links;
    const JReloc *lrelocs;
    uint32_t nlinks, nlrelocs;
    uint32_t bytecode_at, bytecode_len;     /* in the data: a copy of the program, which follows JJ_RX_HEAD bytes in the pattern's bytecode */
} JJRxOut;
#define JJ_RX_HEAD 8

/* A matcher (LreAotFn) for subjects of `width` (8 or 16) bits from the regexp's bytecode. 0: the interpreter stays in charge. */
int jj_rx_compile(JJArena *a, const uint8_t *bc, size_t len, int width, int link, JJRxOut *out);
void jj_rx_helpers(const void **helper);
/* in the engine: the poll of a long match; not 0: stop */
int js_jit_rx_poll(void *opaque);

#endif
