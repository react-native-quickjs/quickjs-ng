/*
 * Operands of the handlers' template build (QJS_JIT_TPL): a constant the installer fills in.
 *
 * Each operand is a move of a symbol's address plus the operand's place in the instruction. The template tool turns the relocation into a
 * hole of the right kind; no object that is linked contains one. `off` must be a constant expression.
 */
#ifndef QUICKJS_JIT_HOLE_H
#define QUICKJS_JIT_HOLE_H

#if defined(__x86_64__)
#define J_HOLE_16(sym, off) __extension__ ({ uint32_t j_; \
        __asm__("movl $" sym "+%c1, %k0" : "=r"(j_) : "i"(off)); j_; })
#define J_HOLE_32(sym, off) J_HOLE_16(sym, off)
#elif defined(__aarch64__)
#define J_HOLE_16(sym, off) __extension__ ({ uint32_t j_; \
        __asm__("movz %w0, #:abs_g0_nc:" sym "+%c1" : "=r"(j_) : "i"(off)); j_; })
#define J_HOLE_32(sym, off) __extension__ ({ uint32_t j_; \
        __asm__("movz %w0, #:abs_g0_nc:" sym "+%c1\n\tmovk %w0, #:abs_g1_nc:" sym "+%c1" : "=r"(j_) : "i"(off)); j_; })
#endif

/* what the bytecode's own load would tell the compiler about the range */
#define J_RANGED(v, max) __extension__ ({ uint32_t r_ = (v); __builtin_assume(r_ <= (max)); r_; })

#define T_REG(o)  ((int)J_RANGED(J_HOLE_16("J_U16", o), 0xffffu))
#define T_U16(o)  ((int)J_RANGED(J_HOLE_16("J_U16", o), 0xffffu))
#define T_REG8(o) ((int)J_RANGED(J_HOLE_16("J_U8", o), 0xffu))
#define T_U8(o)   ((int)J_RANGED(J_HOLE_16("J_U8", o), 0xffu))
#define T_OFF8(o) ((int)J_HOLE_32("J_S8", o))
#define T_I32(o)  ((int32_t)J_HOLE_32("J_S32", o))
#define T_U32(o)  ((uint32_t)J_HOLE_32("J_S32", o))

#endif /* QUICKJS_JIT_HOLE_H */
