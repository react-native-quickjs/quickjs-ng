/*
 * JIT for the register VM: the small assembler interface behind which the two processors differ.
 *
 * quickjs-jit-lower.c and quickjs-jit-ra.c are written against it; quickjs-jit-x64.c and quickjs-jit-arm64.c implement it. Registers are
 * given by their hardware numbers. An operation with a destination allows it to be equal to any operand. The scratch registers belong to
 * the implementation and to lowering: S0 may be overwritten by any operation that takes an immediate or an offset that does not fit; S1
 * only by the ones that say so.
 */
#ifndef QUICKJS_JIT_ASM_H
#define QUICKJS_JIT_ASM_H

#include "quickjs-jit-ir.h"

#if JJ_X64
#define JR_CTX   15
#define JR_FP    5
#define JR_SP    4
#define JR_SLOT  JR_FP              /* slots are addressed from here */
#define JR_S0    11
#define JR_S1    10
#define JR_RET   0
#define JF_S0    15
#define JF_S1    14
#define JJ_GPR_CALLER   ((1u << 0) | (1u << 1) | (1u << 2) | (1u << 6) | (1u << 7) | (1u << 8) | (1u << 9))
#define JJ_GPR_CALLEE   ((1u << 3) | (1u << 12) | (1u << 13) | (1u << 14))
#define JJ_FPR_CALLER   0x3fffu
#define JJ_FPR_CALLEE   0u
_Static_assert(JJ_GPR_CALLER == 0x3c7 && JJ_GPR_CALLEE == 0x7008 && JJ_FPR_CALLER == 0x3fff, "JIT_KEEP_STUB knows the places these have in the save area");
#define JJ_PATCH_BYTES  5
#define JJ_ARG_REGS     { 7, 6, 2, 1, 8, 9 }
#define JJ_NARG_REGS    6
#else
#define JR_CTX   23
#define JR_FP    29
#define JR_SP    31
#define JR_SLOT  JR_SP              /* negative offsets reach only 256 bytes */
#define JR_S0    16
#define JR_S1    17
#define JR_S2    15                 /* these two belong to the functions below, for what x86-64 does without a register: nobody else may hold */
#define JR_S3    14                 /* a value in them, and that they change is said nowhere */
#define JR_RET   0
#define JF_S0    31
#define JF_S1    30
#define JJ_GPR_CALLER   0x3fffu
#define JJ_GPR_CALLEE   ((1u << 19) | (1u << 20) | (1u << 21) | (1u << 22) | (1u << 24) | (1u << 25) | (1u << 26) | (1u << 27) | (1u << 28))
#define JJ_FPR_CALLER   0x3fff00ffu
#define JJ_FPR_CALLEE   0xff00u
_Static_assert(JJ_GPR_CALLER == 0x3fff && JJ_GPR_CALLEE == 0x1f780000 && (JJ_FPR_CALLER | JJ_FPR_CALLEE) == 0x3fffffff, "JIT_KEEP_STUB knows the places these have in the save area");
#define JJ_PATCH_BYTES  4
#define JJ_ARG_REGS     { 0, 1, 2, 3, 4, 5, 6, 7 }
#define JJ_NARG_REGS    8
#endif

/* Label numbers index `pos`; a use before the label is bound is kept in `fix`. */
typedef struct JAFix { uint32_t at, label, end, via; uint8_t kind, cmp, fill; } JAFix;      /* cmp: bytes of the comparison that runs as one with the jump; fill: what ja_fixup put before it; end: where it ends then; via: the jump it goes to instead, plus one */

typedef struct JAMove { uint32_t at, by; } JAMove;

typedef struct JAsm {
    JJArena *a;
    uint8_t *buf;
    uint32_t len, cap;
    uint32_t zat, zr;               /* the flags at this position are those of a comparison of this register with 0 */
    uint32_t sat, sr;               /* at this position a general register was just written to a slot: */
    int32_t sslot;
    uint32_t stop;                  /* behind the last jump that is always taken: if this is where the code is, and no label has been put here, nothing runs into what comes next */
    uint32_t guard;                 /* no label may be bound before this position: a patch may be written there */
    int failed;
    int sse41;
    int lines;                      /* no jump may cross or touch the end of 32 bytes: see even_jumps */
    uint32_t ends;                  /* where the ends that the code comes to at most once begin */
    uint32_t hot;                   /* where the part begins that seldom runs */
    uint32_t cmp0, cmp1;            /* the last comparison a jump may be joined with */
    int link;                       /* addresses come from the link table */
    int far;                        /* so do the helpers, and nothing is ever written into the code: it can run where a file is mapped */
    JJ_VEC(JLink) links;
    JJ_VEC(JReloc) lrel;
    JJ_VEC(JReloc) shared;          /* calls of the routines a file has once for all its code: position of the displacement, key (jj_shared) */
    JJ_VEC(uint32_t) pos;           /* position per label, JN_NONE: not bound */
    JJ_VEC(JAFix) fix;
    JJ_VEC(JReloc) rel;
    JJ_VEC(JAMove) pads;            /* where filling was put in: position and bytes */
    JJ_VEC(uint32_t) keep;          /* JJ_PATCH_BYTES from each of these positions on are written over some time, and must stay as long as they are */
    JJ_VEC(JAMove) moves;           /* what ja_fixup moved: whatever is at `at` or behind it went down by `by` bytes in all */
    uint32_t *movedix, nmovedix;    /* where to look for a position in there: per 64 bytes of code the moves in front of them; or NULL */
#if QJS_WASM
    int scale;                      /* the index of the next access of a WebAssembly memory is shifted left by this */
    int cross;                      /* of a store: read its last byte first */
    int single;                     /* comparisons of floating-point values are of 32-bit ones */
    int wide;                       /* the function is so large that a conditional jump of arm64 may not reach */
#endif
} JAsm;

enum { JA_ADD, JA_SUB, JA_AND, JA_OR, JA_XOR, JA_SHL, JA_SHR, JA_SAR, JA_MUL, JA_ROR };
enum { JFO_ADD, JFO_SUB, JFO_MUL, JFO_DIV };
enum { JSZ_8, JSZ_8S, JSZ_16, JSZ_16S, JSZ_32, JSZ_64 };
enum { JM_F64 = 16 };               /* the memory kinds of a core module are the sizes above and this */

/* labels and positions (quickjs-jit-lower.c) */
uint32_t ja_label(JAsm *A);
void ja_bind(JAsm *A, uint32_t label);
void ja_ldlink(JAsm *A, int d, uint32_t slot);       /* load an entry of the link table */
uint32_t ja_link_slot(JAsm *A, uint64_t v, int kind);       /* the entry for it */
void ja_bytes(JAsm *A, const void *p, uint32_t n);
void ja_need_fix(JAsm *A, uint32_t at, uint32_t label, int kind);

/* implemented per processor */
void ja_nops(JAsm *A, uint32_t bytes);
void ja_align(JAsm *A, uint32_t to);                 /* filled with as few instructions as possible */
int ja_fixup(JAsm *A);              /* resolve every label use, and shorten jumps; 0 when one is out of range */
uint32_t ja_moved(const JAsm *A, uint32_t at);     /* where that is afterwards; labels and relocations are moved already */
void ja_mov(JAsm *A, int d, int s);
void ja_mov32(JAsm *A, int d, int s);               /* clears the upper half */
void ja_movi(JAsm *A, int d, uint64_t v);
uint32_t ja_movi_patch(JAsm *A, int d);             /* a 64-bit constant filled in at install; returns the position of its 8 bytes */
void ja_ld(JAsm *A, int sz, int d, int base, int32_t off);
void ja_st(JAsm *A, int sz, int s, int base, int32_t off);
void ja_ldx(JAsm *A, int sz, int d, int base, int idx);     /* idx: a 32-bit value with a clear upper half, scaled by the size */
void ja_stx(JAsm *A, int sz, int s, int base, int idx);
void ja_op(JAsm *A, int op, int w, int d, int a, int b);     /* w: 64 bits. Shifts take the amount modulo the width. May use S1 */
#if JJ_X64
void ja_sti(JAsm *A, int base, int32_t off, int32_t v);     /* 64 bits */
#endif
void ja_opi(JAsm *A, int op, int w, int d, int a, int32_t v);
enum { JB_CLZ, JB_SWAP };
void ja_bits(JAsm *A, int op, int w, int d, int a);         /* the zero bits at the top (32 bits only), the bytes in the other order; may use both scratch registers, S1 not for the order */
void ja_single(JAsm *A, int to, int g, int f);              /* the bits of a float in a general register to a double, or back (1); may use JF_S0 */
void ja_sxt(JAsm *A, int d, int a);                  /* 32 bits to 64 with their sign */
void ja_twice1(JAsm *A, int d, int a);               /* 32 bits: d = 2 * a + 1 */
void ja_cmov(JAsm *A, int cc, int d, int s);        /* 64 bits */
void ja_lea(JAsm *A, int d, int base, int idx, int sh, int32_t off);    /* idx: 64 bits, sh: 0 to 3 */
/* A load, or with `st` a store, at base + (idx << sh) + off; sz may be JM_F64. 0 when the processor has no instruction for it. */
int ja_mema(JAsm *A, int st, int sz, int r, int base, int idx, int sh, int32_t off);
/* d = a < b ? a : b, and the same with >: exactly that, so b when they are equal or one is a NaN. */
void ja_fpick(JAsm *A, int gt, int d, int a, int b);
void ja_fminmax(JAsm *A, int max, int d, int a, int b);     /* as Math.min and Math.max have it */
/* Vectors, in the registers of doubles. MIN, MAX and the reduction use both scratch registers. */
void ja_vop(JAsm *A, int op, int d, int a, int b);              /* VO_* */
void ja_vshift(JAsm *A, int op, int d, int a, int n);           /* JA_SHL, JA_SHR, JA_SAR of ints */
void ja_vsplat(JAsm *A, int f64, int d, int s);                 /* s: a general register, or one of a double */
void ja_vmem(JAsm *A, int st, int r, int base, int idx, int sh, int32_t off);   /* no alignment is needed; may use S0; idx -1: none */
void ja_vway(JAsm *A, int st, int way, int r, int base, int idx, int sh, int32_t off);  /* the same with elements of another size, VK_*; may use F_S0 */
void ja_vcvt(JAsm *A, int to_int, int d, int a);
void ja_vbad(JAsm *A, int d, int a);                            /* d: a general register, not 0: a double that is no int when it is cut off */
void ja_vred(JAsm *A, int op, int d, int a);                    /* d: a general register; VO_* of ints */
void ja_neg(JAsm *A, int d, int a);                  /* 32 bits */
void ja_ovf(JAsm *A, int op, int d, int a, int b, uint32_t label);      /* 32-bit ADD, SUB, MUL; jumps on overflow, with d changed */
void ja_ovfi(JAsm *A, int op, int d, int a, int32_t v, uint32_t label);
void ja_cmp(JAsm *A, int w, int a, int b);
void ja_cmpi(JAsm *A, int w, int a, int32_t v);
void ja_addx(JAsm *A, int d, int base, int idx, int32_t off);       /* d += the 64 bits at base + 8 * idx + off; `idx` is lost */
void ja_cmpm32(JAsm *A, int a, int base, int32_t off);       /* compare a register with a 32-bit word in memory */
void ja_cmpm64(JAsm *A, int a, int base, int32_t off);
#if JJ_X64
void ja_andm64(JAsm *A, int d, int base, int32_t off);
void ja_stepm32(JAsm *A, int base, int32_t off, int down);  /* memory + 1 or - 1 */
void ja_stepm16(JAsm *A, int base, int32_t off, int down);
#else
void ja_addm16(JAsm *A, int base, int32_t off, int32_t v);  /* a word of 16 bits */
#endif
void ja_cmpmi32(JAsm *A, int base, int32_t off, int32_t v);  /* compare a 32-bit word in memory */
void ja_cmpmi16(JAsm *A, int base, int32_t off, int32_t v);  /* the same for a signed word of 16 bits */
/* Load the word at base + 8 * idx (idx -1: base + off) when the 16 bits at its top are `tag`, else jump; of an int only the low half is
   loaded. Then the same for a double: `bad` for any other tag, `odd` for the few that are not stored as they are. Both may use S0 and S1 */
void ja_ldt(JAsm *A, int d, int base, int idx, int32_t off, int tag, uint32_t bad);
void ja_fldt(JAsm *A, int d, int base, int idx, int32_t off, uint32_t bad, uint32_t odd);
void ja_tsti(JAsm *A, int a, uint32_t mask);                           /* the same for the low half of a register */
void ja_testi(JAsm *A, int sz, int base, int32_t off, uint32_t mask);   /* NE when a bit of the word in memory is set */
void ja_jcc(JAsm *A, int cc, uint32_t label);
void ja_setcc(JAsm *A, int cc, int d);
void ja_jmp(JAsm *A, uint32_t label);
void ja_addm32(JAsm *A, int base, int32_t off, int32_t v);   /* memory += v, flags as after a subtraction to zero for v < 0; may use S1 */
void ja_fmov(JAsm *A, int d, int s);
void ja_fld(JAsm *A, int d, int base, int32_t off);
int ja_fstored(JAsm *A, int d, int s);                      /* the register that has `s` as a typed array keeps it, both lanes: a NaN has no sign. d is not s */
void ja_fst(JAsm *A, int s, int base, int32_t off);
void ja_fldx(JAsm *A, int single, int d, int base, int idx);     /* a single is widened */
void ja_fstx(JAsm *A, int single, int s, int base, int idx);     /* may use JF_S0 */
void ja_fop(JAsm *A, int op, int d, int a, int b);
void ja_fneg(JAsm *A, int d, int a);
void ja_fabs(JAsm *A, int d, int a);
void ja_fsqrt(JAsm *A, int d, int a);
int ja_fround(JAsm *A, int mode, int d, int a);              /* 0 when the processor has no instruction for it */
void ja_fjcc(JAsm *A, int cc, int a, int b, uint32_t label);     /* JCC_EQ .. JCC_GE, JCC_NLT .. JCC_NGE */
void ja_fsetcc(JAsm *A, int cc, int d, int a, int b);        /* may use S0 */
void ja_i2f(JAsm *A, int w, int d, int a);                   /* w: from 64 bits */
void ja_f2i(JAsm *A, int w, int d, int a);                   /* towards zero */
void ja_f2wrap(JAsm *A, int d, int a, uint32_t cold);        /* ToInt32; jumps when the value does not fit 64 bits; uses S0 */
void ja_g2f(JAsm *A, int d, int s);
void ja_f2g(JAsm *A, int d, int s);
void ja_call_helper(JAsm *A, int helper);
void ja_call_mem(JAsm *A, int base, int32_t off);
void ja_jmp_reg(JAsm *A, int r);
void ja_call_reg(JAsm *A, int r);
void ja_jmp_mem(JAsm *A, int base, int32_t off);              /* a call in the last place of a routine */
void ja_ret_link(JAsm *A);                                   /* return from a routine without a frame */
void ja_call_label(JAsm *A, uint32_t label);
void ja_call_shared(JAsm *A, uint32_t key);                  /* the displacement is a relocation */
void ja_prologue(JAsm *A, uint32_t size);                    /* links the frame and makes room */
void ja_epilogue(JAsm *A);
void ja_exit_jump(JAsm *A, uint32_t common, int32_t at, uint32_t end);   /* the stub of an exit (JJ_EXIT_GROUP): arm64 calls `common`, x86-64 what the context has `at`; `end`: 0, or for the last of a group the number of the exit
                                                                 that would follow it */
#if JJ_X64
void ja_twice(JAsm *A, int r);              /* r += r, 32 bits; sets the flags for zero and, as "below", for the bit that went */
#endif
void ja_testlink(JAsm *A, uint32_t slot);   /* compare entry `slot` of the table, 0 or ~0, with 0; may use JR_S0 */
void ja_cmplink(JAsm *A, int a, uint32_t slot);     /* compare with it; may use JR_S1 */
void ja_call_keep(JAsm *A, int helper);     /* call a helper that keeps every register but the scratch ones: JR_S0 is its operand, JR_S1 another and the result, and the result is compared with 0 */
void ja_tail_helper(JAsm *A, int helper);   /* go on in a helper that returns for this function, with all registers as they are */
void ja_sti32(JAsm *A, uint32_t v, int base, int32_t off);  /* store 32 bits; may use JR_S0 */

#if QJS_WASM
/* WebAssembly (quickjs-wasm-x64.inc, quickjs-wasm-arm64.inc). `s`: 32-bit floats. `w`: 64-bit integers. */
void ja_wfm(JAsm *A, int op, int s, int d, int base, int idx, int32_t off);      /* d = d op the number in memory */
void ja_wim(JAsm *A, int op, int w, int d, int base, int idx, int32_t off);
void ja_wmem(JAsm *A, int st, int kind, int r, int base, int idx, int32_t off);     /* JWM_*; idx: 64 bits, or -1; with one, `off` is not negative */
void ja_wbits(JAsm *A, int op, int w, int d, int a);        /* JWU_CLZ to JWU_SX16; `a` is not S1; uses both scratch registers */
void ja_wrot(JAsm *A, int left, int w, int d, int a, int b);        /* `b` is not S0; may use S0 */
/* `keep`: the registers with values that are needed afterwards, without `d`. `a` is not S1, `b` is not S0; uses both. */
void ja_wdiv(JAsm *A, int op, int d, int a, int b, uint32_t keep, int maybe_m1);
void ja_wf1(JAsm *A, int op, int s, int d, int a);          /* JWU_ABS to JWU_SQRT; `a` is not JF_S0, which it may use */
void ja_wf2(JAsm *A, int op, int s, int d, int a, int b);   /* JWB_ADD to JWB_MAX; `b` is not JF_S0; may use both scratch registers of floats */
void ja_wcvt(JAsm *A, int from_s, int d, int a);
void ja_wbitcast32(JAsm *A, int to_f, int d, int a);
void ja_wi2f(JAsm *A, int k, int s, int d, int a);          /* k: 1 unsigned, 2 64 bits; `a` is not S1; uses both scratch registers */
void ja_wf2i(JAsm *A, int k, int sat, int s, int d, int a);         /* `a` is not JF_S1; uses both scratch registers of both classes */
void ja_wpad(JAsm *A, uint32_t label);                     /* behind a call: an instruction that does nothing, and says where exceptions go (jw_pad reads it) */
void ja_wret(JAsm *A, uint32_t bytes);                      /* leave the frame and return, without `bytes` of arguments */
void ja_wret_bare(JAsm *A, uint32_t bytes);                 /* the same without a frame */
#if !JJ_X64
void ja_cmp_shl(JAsm *A, int a, int b, int shift);
#endif
void ja_wlea(JAsm *A, int w, int d, int base, int idx, int scale, int32_t off);     /* base or -1, + idx << scale + off; one of base and off */
#if JJ_X64
void ja_wrm(JAsm *A, int op, int w, int base, int idx, int32_t off, int r, int32_t v);     /* number in memory op r, or v when r is -1 */
#endif
/* Atomic: `op` is JWAT_*, the address is in S0, `v` is the operand and `v2` what to put there instead of it; `v2`, and without one `v`, may be S1.
   The number from memory gets a clear upper half. On x86-64, for JWAT_CMPXCHG, `v` is register 0, which is lost. */
void ja_wat(JAsm *A, int op, int log, int d, int v, int v2);
#if JJ_X64
void ja_wkeep(JAsm *A, int r, int back);                    /* put a register on the stack, or take it back */
#endif
void ja_wtest(JAsm *A, int w, int a, int b, int32_t v);     /* flags of a & b, or of a & v when b is -1 */
int ja_wsti_fits(int64_t v);
void ja_wsti(JAsm *A, int kind, int32_t v, int base, int idx, int32_t off);         /* store a constant; idx may be -1 */
void ja_add3(JAsm *A, int d, int a, int b);                 /* 32 bits, as one instruction that leaves the flags alone; x86-64 only */
void ja_wpop(JAsm *A);                                      /* the caller's frame pointer and the return address are at the stack pointer: as at the start of a function */
void ja_wjump(JAsm *A, int helper);                         /* as ja_call_helper, without coming back */
void ja_wtable(JAsm *A, int idx, uint32_t *at);             /* jump to the target `idx` of the table that has to follow at once; uses S0 and S1 */
void ja_wtable_set(JAsm *A, uint32_t table, uint32_t i, uint32_t target);
#if QJS_WASM_SIMD
int ja_wvnative(int op);                                    /* does the function below know this operation? */
/* `d`, `a`, `b`: a general register where the value is no vector and no floating-point number. `lane`: of extracting and replacing. A shift
   by a constant n has b = ~n. `a` may be JF_S0 or S0, `b` JF_S1 or S1; uses these scratch registers. */
void ja_wvec(JAsm *A, int op, int lane, int d, int a, int b);
void ja_wvconst(JAsm *A, int d, uint64_t lo, uint64_t hi);
#endif
/* The bounds of the values a conversion to integer `k` takes, as bits: above lo, below hi. */
void ja_wrange(int k, int s, uint64_t *lo, uint64_t *hi);
#endif

#endif /* QUICKJS_JIT_ASM_H */
