/*
 * The compiler's back end by itself: a builder for low-level functions, and an object-file writer.
 *
 * The graph, the passes, the register allocator and the assemblers know nothing about JS that a front end does not tell them. This is the
 * entry for front ends that are not the JIT: an ahead-of-time compiler describes a function in machine terms, gets machine code for this
 * processor, and writes an object file the linker takes. No C compiler is involved.
 *
 * Values are SSA. A block takes parameters instead of having PHIs, and blocks are emitted in the order they were made; a loop is a jump to
 * an earlier block, and the blocks of a loop have to follow each other.
 */
#ifndef QUICKJS_JIT_CORE_H
#define QUICKJS_JIT_CORE_H

#include "quickjs-jit-ir.h"

typedef struct QCModule QCModule;
typedef struct QCFunc QCFunc;
typedef uint32_t QCVal;

enum { QC_VOID, QC_I32, QC_I64, QC_F64, QC_BOOL };                              /* types */
enum { QC_LD8U, QC_LD8S, QC_LD16U, QC_LD16S, QC_LD32, QC_LD64, QC_LDF64 = 16 }; /* memory */
enum { QC_ADD, QC_SUB, QC_AND, QC_OR, QC_XOR, QC_SHL, QC_SHR, QC_SAR, QC_MUL, QC_DIV /* doubles only */ };

QCModule *qc_module_new(void);
void qc_module_free(QCModule *m);
/* A function or variable of another file, or a function of this one that is not compiled yet. */
uint32_t qc_symbol(QCModule *m, const char *name);

QCFunc *qc_func_begin(QCModule *m, const char *name, int nparams, const uint8_t *types);
QCVal qc_param(QCFunc *f, int i);
uint32_t qc_block(QCFunc *f, int nparams, const uint8_t *types);        /* block 0 exists and is current */
QCVal qc_block_param(QCFunc *f, uint32_t block, int i);
void qc_switch_to(QCFunc *f, uint32_t block);
void qc_block_cold(QCFunc *f, uint32_t block);
QCVal qc_iconst(QCFunc *f, int type, int64_t v);
QCVal qc_fconst(QCFunc *f, double d);
QCVal qc_bin(QCFunc *f, int op, QCVal a, QCVal b);
QCVal qc_cmp(QCFunc *f, int cc, QCVal a, QCVal b);                      /* JCC_* */
QCVal qc_ext(QCFunc *f, int is_signed, QCVal a);                        /* 32 to 64 bits */
QCVal qc_trunc(QCFunc *f, QCVal a);                                     /* 64 to 32 bits */
QCVal qc_i2f(QCFunc *f, QCVal a);
QCVal qc_load(QCFunc *f, int mem, QCVal base, int32_t off);
void qc_store(QCFunc *f, int mem, QCVal base, int32_t off, QCVal v);
QCVal qc_select(QCFunc *f, QCVal cond, QCVal a, QCVal b);               /* integers */
QCVal qc_call(QCFunc *f, uint32_t sym, int type, int n, const QCVal *args);
void qc_jump(QCFunc *f, uint32_t block, int n, const QCVal *args);
/* An edge of a branch carries no arguments: a front end puts a block with a jump there. */
void qc_branch(QCFunc *f, QCVal cond, uint32_t yes, uint32_t no);
void qc_ret(QCFunc *f, QCVal v);                                        /* JN_NONE: nothing */
int qc_func_end(QCFunc *f);                                             /* 0: not supported; the function is left out */

/* A function the JS optimizer compiled with JJInput.link set. Its link table goes into the module's data; `table` names it. All of its
   entries, the helpers' as well, are for the loader to fill, as JJOutput.links says. */
int qc_add_js(QCModule *m, const char *name, const char *table, const JJOutput *out);

/* The module as a relocatable object for this system (ELF or Mach-O), in memory from malloc. */
uint8_t *qc_module_object(QCModule *m, size_t *size);

#endif /* QUICKJS_JIT_CORE_H */
