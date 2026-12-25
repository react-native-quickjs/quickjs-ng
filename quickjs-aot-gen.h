/* AOT generator API. The engine is built with -DQJS_AOT_GEN to expose these
   enumeration and decode helpers; tools/aot/qjsaot.c links the engine and
   emits aot_unit.c. Not compiled into the shipping engine. */
#ifndef QUICKJS_AOT_GEN_H
#define QUICKJS_AOT_GEN_H

#include <stdint.h>
#include "quickjs.h"
#include "quickjs-aot-rt.h"

/* Why a function did not make it into the unit. Only AOT_GEN_ELIGIBLE has
   meaningful `code`/`len`; the others carry a stack-bytecode length for the
   census. */
enum {
    AOT_GEN_ELIGIBLE = 0,
    AOT_GEN_REF_LAZY,    /* body still in the source blob */
    AOT_GEN_REF_REGVM,   /* register backend refused it (with/eval/complex) */
    AOT_GEN_REF_EMPTY,   /* compiled, but an empty program */
    AOT_GEN_REF_TOO_BIG, /* register program over AOT_GEN_MAX_LEN bytes */
    AOT_GEN_REF_REASON_COUNT
};

/* Refuse very large bodies: one emitted step body per instruction would
   balloon the unit. */
#define AOT_GEN_MAX_LEN (1 << 18)

/* One function flattened out of the engine's bytecode (eligible or refused). */
typedef struct JSAotGenFunc {
    uint8_t digest[16];        /* the binding key */
    uint32_t code_crc;         /* IRVERIFY hash of the register program */
    uint32_t head;             /* js_aot_head: known before a lazy body is read */
    int len;                   /* register program length in bytes */
    int reg_count;
    int ctl_count;
    int pic_count;
    int arg_count;
    int var_count;
    int defined_arg_count;
    int func_kind;
    int eligible;              /* AOT_GEN_ELIGIBLE or an AOT_GEN_REF_* reason */
    int stack_len;             /* stack bytecode length when refused, else 0 */
    const uint8_t *code;       /* the register program; owned by the runtime */
    /* The numeric constant-pool entries, so the generator can fold a
       `binary_cpool` on one into a C literal instead of an out-of-line call.
       `cpool_numeric[i]` is 0 when entry i is not a foldable number, and
       otherwise the entry's tag -- JS_TAG_INT or JS_TAG_FLOAT64 -- so the fold
       can emit an int literal for an int and a double for a double. A bool
       would lose that distinction and make `i + 100000` an int-plus-float,
       which misses both inline paths and yields a float where the interpreter
       yields an int. */
    int cpool_count;
    const double *cpool_num;
    const uint8_t *cpool_numeric;
    /* For every constant-pool entry, the text of a short plain string (8-bit characters 1..127, at most 15 bytes) and
       "" for every other entry, so the generator can tell `typeof x === "number"` from any other comparison. Entry i
       is `cpool_str[i]`, NUL terminated; an empty string and an entry that is not a short plain string both read "". */
    const char (*cpool_str)[16];
    /* For every constant-pool entry that is a function, that function's digest (all zero for any
       other entry), so the generator can follow a `make_closure` to the function it creates. */
    const uint8_t (*cpool_fn)[16];
    /* The object-literal templates: `objlit_atoms[i]` lists the `objlit_nprops[i]` property names of template i, in
       the order `object_fill` stores its window, so the generator can follow which value a literal puts under which name. */
    int objlit_count;
    const JSAtom *const *objlit_atoms;
    const uint16_t *objlit_nprops;
    /* The light-frame size a direct call needs, when this function is one a
       compiled caller may enter on the C stack (`light_ok`), i.e. it is light
       eligible. */
    int light_ok;
    int light_need;
    int class_ctor;            /* a class constructor: a call without `new` has to throw and never enters the compiled body */
    /* How many variable slots a light frame fills and releases: the highest
       slot the promotion map leaves in the variable area, plus one, which the
       engine holds as `regvm_var_count`. It is not `var_count` when promotion
       moved slots into registers, and `light_need` bakes it in without saying
       which of the two it used, so the generator cannot recover it. A native
       entry needs it to size the variable area and to release exactly what the
       engine would. */
    int light_var_count;
    char name[128];
    char file[256];
    int line, col;             /* the definition's source position, or 0 */
    /* The closure-variable table: entry i is the variable behind get_var_ref / put_var_ref i. `closure_type[i]` is the engine's closure type (0 = a local of the
       creating function, 1 = an argument of it, 2 = a closure variable of it, others = global / module forms) and `closure_idx[i]` the variable's index in that
       function (locals and arguments are indexed apart). The generator follows a variable to its declaring function with these and the creators' `cpool_fn`. */
    int closure_count;
    const uint8_t *closure_type;
    const uint16_t *closure_idx;
    /* Entry i's variable name (truncated to 39 bytes) and whether it is a const binding: a class's own name inside its body is one, holding the class
       from its definition on. */
    const char (*closure_name)[40];
    const uint8_t *closure_const;
    /* Source line number at each byte offset of the register program, or 0 when unavailable (length len). */
    const int32_t *pc_line;
} JSAotGenFunc;

/* Collect every function bytecode in `rt`, eligible or not. Returns the count
   and a malloc'd array in *pout (release with js_aot_gen_free); zero with
   *pout NULL on allocation failure. */
int js_aot_gen_collect(JSRuntime *rt, JSAotGenFunc **pout);
/* Release the array returned by js_aot_gen_collect; `n` is the count it
   returned. */
void js_aot_gen_free(JSRuntime *rt, JSAotGenFunc *arr, int n);

/*
 * Decode one instruction: returns its size in bytes (opcode included) and the
 * opcode via *p_op, or -1 past the end or on a malformed program.
 */
int js_aot_gen_insn_size(const uint8_t *code, int len, int off, int *p_op);

/* The offset of the first iterator_next of a `yield*` whose operand is the result, in register byte offset `d`, of the call that ends at `off`;
   -1 when the code there is not that of a `yield*`. */
int js_aot_gen_yield_star_next(const uint8_t *code, int off, int d);

/* One decoded register instruction for the template registry. `arg[i].kind`
   is the format character, `val` the raw operand and `off` its byte offset in
   the instruction (so a remapped atom can be re-read from live code). A
   register's `val` is its byte offset in the register file; a branch target's
   is relative to the END of the instruction. */
typedef struct JSAotGenInsn {
    int op;                 /* the ROP_* opcode */
    int size;               /* total size in bytes, opcode included */
    int nargs;              /* operands (<= 8 in the current ISA) */
    struct { char kind; int64_t val; int off; } arg[8];
} JSAotGenInsn;

/* Decode one instruction into *out. Returns 0, or -1 under the conditions
   js_aot_gen_insn_size refuses. */
int js_aot_gen_decode_insn(const uint8_t *code, int len, int off, JSAotGenInsn *out);

/* The engine's object layouts the generated code reads at constant offsets.
   The struct and the hash live in quickjs-aot-rt.h, which the unit includes as
   well, so the two sides cannot drift. The generator fills it with
   js_aot_gen_layout and writes it plus the hash into quickjs-aot-layout.h. */
void js_aot_gen_layout(JSAotGenLayout *out);

/* The engine build's BC_VERSION, which the profile header carries as `bc=`. */
unsigned js_aot_gen_bc_version(void);

#endif /* QUICKJS_AOT_GEN_H */
