/*
 * What the template tool writes and the installer reads: the machine code of one bytecode handler and the places to fill in.
 */
#ifndef QUICKJS_JIT_TPL_DEF_H
#define QUICKJS_JIT_TPL_DEF_H
#include <stdint.h>

/* what a place refers to */
enum {
    TK_NEXT,        /* the code of the next instruction */
    TK_TARGET,      /* the code of the branch target */
    TK_SYM,         /* a function or variable of the engine: `sym` in the table of symbols */
    TK_CONST,       /* a constant: `sym` is its place in the table of constants */
    TK_U8, TK_S8, TK_U16, TK_S32,   /* an operand, `add` bytes into the instruction */
};
/* how it is encoded */
enum {
    TR_REL32,       /* x64: distance from the end of the field, plus `add` */
    TR_JUMP32,      /* x64: the same in a call or jump, which may go through the table of far jumps */
    TR_ABS32,       /* x64: the value */
    TR_JUMP26, TR_CALL26, TR_PAGE21, TR_LO12, TR_LO12_2, TR_LO12_4, TR_LO12_8, TR_LO12_16,  /* arm64 */
    TR_GOT12,       /* arm64: a load from the GOT, which becomes an addition */
    TR_G0, TR_G1,   /* arm64: 16 bits of the value */
};
/* small, as there are thousands: a handler with a value that does not fit gets no template */
typedef struct JitTplRel { uint16_t at, sym; uint8_t kind_how; int8_t add; } JitTplRel;
#define TPL_KIND(r) ((r)->kind_how & 15)
#define TPL_HOW(r) ((r)->kind_how >> 4)
/* code == ~0: no template, the handler is jumped to */
typedef struct JitTpl { const void *handler; uint32_t code; uint16_t len, rel, nrel; uint8_t falls; } JitTpl;

#endif /* QUICKJS_JIT_TPL_DEF_H */
