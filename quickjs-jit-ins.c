/*
 * JIT for the register VM: what the bytecode's instructions are and which registers they read and write.
 *
 * The compiler asks this, and so does the engine when it runs code that is compiled already: to go on in the interpreter from the middle of
 * a function, and to decide which functions can run without a frame of the interpreter.
 */
#include "quickjs-jit.h"
#if QJS_JIT_DEBUG
#include <stdlib.h>
#endif

#if QJS_JIT
#include "quickjs-jit-build.h"

/* ---- decoding ---- */

static inline uint32_t rd16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static inline uint32_t rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* How an operand is taken from the four bytes at its place: which bits, the sign, how far down, and whether the address of the next
   instruction is added. */
enum { OK_WORD, OK_REG, OK_REG8, OK_U16, OK_S8, OK_U8, OK_TGT, OK_TGT8 };
static const struct { uint32_t mask, sign, next; uint32_t down; } opnd_kind[] = {
    [OK_WORD] = { 0xffffffff, 0, 0, 0 }, [OK_REG] = { 0xffff, 0, 0, 3 }, [OK_REG8] = { 0xff, 0, 0, 3 }, [OK_U16] = { 0xffff, 0, 0, 0 },
    [OK_S8] = { 0xff, 0x80, 0, 0 }, [OK_U8] = { 0xff, 0, 0, 0 }, [OK_TGT] = { 0xffffffff, 0, 0xffffffff, 0 }, [OK_TGT8] = { 0xff, 0x80, 0xffffffff, 0 },
};

/* The places and kinds of the operands of each opcode, from the formats. `n` stays 0xff where there is no format. */
void jj_decode_init(JJLayout *lay, JJDec *d)
{
    static const uint8_t bytes[] = { [OK_WORD] = 4, [OK_REG] = 2, [OK_REG8] = 1, [OK_U16] = 2, [OK_S8] = 1, [OK_U8] = 1, [OK_TGT] = 4, [OK_TGT8] = 1 };
    int op;

    for (op = 0; op < 256; op++, d++) {
        const char *f = (uint32_t)op < lay->nfmt ? lay->fmt[op] : NULL;
        int n = 0, at = 1, w = lay->narrow[op];

        d->n = 0xff;
        for (; f != NULL && *f != 0 && n < JJ_MAX_OPERANDS; f++, n++) {
            int k = *f == 'r' ? (w ? OK_REG8 : OK_REG) : *f == 'u' || *f == 's' ? OK_U16 : *f == 'i' ? OK_S8 : *f == 'b' ? OK_U8 :
                    *f == 't' ? (w ? OK_TGT8 : OK_TGT) : OK_WORD;

            d->kind[n] = (uint8_t)k;
            d->at[n] = (uint8_t)at;
            at += bytes[k];
        }
        if (f != NULL && *f == 0) {
            d->n = (uint8_t)n;
            d->size = (uint8_t)at;
        }
    }
}

/* The same one by one, without a look at what lies behind the last operand. */
static int decode_last(const JJLayout *lay, const uint8_t *code, uint32_t len, uint32_t pc, JIns *ins);

int jj_decode(const JJLayout *lay, const uint8_t *code, uint32_t len, uint32_t pc, JIns *ins)
{
    const JJDec *d;
    uint32_t w, next;
    int k, n;

    if (pc >= len)
        return -1;
    d = &lay->dec[code[pc]];
    n = d->n;
    next = pc + d->size;
    if (unlikely(n == 0xff || next + 4 > len))
        return decode_last(lay, code, len, pc, ins);
    for (k = 0; k < n; k++) {
        memcpy(&w, code + pc + d->at[k], 4);
        w = (((w & opnd_kind[d->kind[k]].mask) ^ opnd_kind[d->kind[k]].sign) - opnd_kind[d->kind[k]].sign) >> opnd_kind[d->kind[k]].down;
        ins->v[k] = (int32_t)(w + (next & opnd_kind[d->kind[k]].next));
    }
    ins->op = code[pc];
    ins->nv = (uint8_t)n;
    ins->pc = pc;
    ins->next = next;
    return 0;
}

static int decode_last(const JJLayout *lay, const uint8_t *code, uint32_t len, uint32_t pc, JIns *ins)
{
    uint8_t op;
    const char *f;
    int narrow, n = 0, k;
    uint32_t p = pc + 1;
    uint32_t tmask = 0;

    if (pc >= len)
        return -1;
    op = code[pc];
    f = (uint32_t)op < lay->nfmt ? lay->fmt[op] : NULL;
    narrow = lay->narrow[op];
    if (f == NULL || pc + lay->opsize[op] > len)
        return -1;
    for (; *f; f++, n++) {
        if (n >= (int)(sizeof(ins->v) / sizeof(ins->v[0])))
            return -1;
        switch (*f) {
        case 'r':
            if (narrow) { ins->v[n] = code[p] / 8; p += 1; }
            else { ins->v[n] = (int32_t)(rd16(code + p) / 8); p += 2; }
            break;
        case 'u': case 's': ins->v[n] = (int32_t)rd16(code + p); p += 2; break;
        case 'i': ins->v[n] = (int8_t)code[p]; p += 1; break;
        case 'b': ins->v[n] = code[p]; p += 1; break;
        case 't':
            tmask |= 1u << n;
            if (narrow) { ins->v[n] = (int8_t)code[p]; p += 1; }
            else { ins->v[n] = (int32_t)rd32(code + p); p += 4; }
            break;
        default: ins->v[n] = (int32_t)rd32(code + p); p += 4; break;
        }
    }
    ins->op = op;
    ins->nv = (uint8_t)n;
    ins->pc = pc;
    ins->next = p;
    for (k = 0; k < n; k++)
        if (tmask >> k & 1)
            ins->v[k] += (int32_t)p;
    return 0;
}

/* Registers and variables an instruction reads and writes; a variable is numbered VARB + slot. Returns 0 for an instruction the optimizer has
   no translation for. `tgt` is the branch target or -1, `fall` whether the next instruction can follow. */

int jj_rw(const JIns *s, RW *q)
{
    const int32_t *v = s->v;
    int k;

    q->nr = q->nw = 0;
    q->tgt = q->handler = -1;
    q->fall = 1;
    q->step = 0;
#define RD(x) (q->r[q->nr++] = (x))
#define WR(x) (q->w[q->nw++] = (x))
#define WIN(b, n) do { if ((n) > JJ_MAX_CALL_ARGS) return 0; for (k = 0; k < (n); k++) RD((b) + k); } while (0)
    switch (s->op) {
    case ROP_load_const: case ROP_load_i8: case ROP_load_i8_s: case ROP_load_i32: case ROP_load_undefined: case ROP_load_null:
    case ROP_load_true: case ROP_load_false: case ROP_new_object: case ROP_object_template: case ROP_get_var_ref:
    case ROP_get_var_ref_check: case ROP_get_global: case ROP_array_const:
        WR(v[0]); break;
    case ROP_move: case ROP_move_s: case ROP_move_xfer: case ROP_neg: case ROP_inc: case ROP_dec: case ROP_not: case ROP_to_numeric:
    case ROP_to_number: case ROP_typeof: case ROP_to_object: case ROP_to_propkey: case ROP_get_length: case ROP_add_imm_s:
    case ROP_sub_imm_s: case ROP_get_field: case ROP_get_field_own: case ROP_get_field2: case ROP_get_field2_own:
        RD(v[1]); WR(v[0]); break;
    case ROP_move2: RD(v[1]); RD(v[3]); WR(v[0]); WR(v[2]); break;
    case ROP_get_local: case ROP_get_local_check: RD(VARB + v[1]); WR(v[0]); break;
    case ROP_get_local_s0: case ROP_get_local_s1: case ROP_get_local_s2: case ROP_get_local_s3:
        RD(VARB + s->op - ROP_get_local_s0); WR(v[0]); break;
    case ROP_put_local: case ROP_put_local_xfer: case ROP_put_local_check: RD(v[1]); WR(VARB + v[0]);
        if (s->op == ROP_put_local_check) RD(VARB + v[0]);
        break;
    case ROP_put_local_s0: case ROP_put_local_s1: case ROP_put_local_s2: case ROP_put_local_s3:
        RD(v[0]); WR(VARB + s->op - ROP_put_local_s0); break;
    case ROP_put_local_xfer_s0: case ROP_put_local_xfer_s1: case ROP_put_local_xfer_s2: case ROP_put_local_xfer_s3:
        RD(v[0]); WR(VARB + s->op - ROP_put_local_xfer_s0); break;
    case ROP_local_uninit: WR(VARB + v[0]); break;
    case ROP_local_check: case ROP_local_check_init: RD(VARB + v[0]); break;
    case ROP_get_arg: RD(ARGB + v[1]); WR(v[0]); break;
    case ROP_get_arg2: RD(ARGB + v[1]); RD(ARGB + v[3]); WR(v[0]); WR(v[2]); break;
    case ROP_put_arg: case ROP_put_arg_xfer: RD(v[1]); WR(ARGB + v[0]); break;
    case ROP_put_var_ref: case ROP_put_var_ref_check: RD(v[1]); break;
    case ROP_var_ref_check: case ROP_var_ref_check_init: case ROP_check_ctor: case ROP_debug: break;
    case ROP_put_global: RD(v[1]); break;
    case ROP_unary: RD(v[2]); WR(v[0]); break;
    case ROP_binary: case ROP_compare: RD(v[2]); RD(v[3]); WR(v[0]); break;
    case ROP_binary_loc_reg: RD(VARB + v[2]); RD(v[3]); WR(v[0]); break;
    case ROP_binary_reg_loc: RD(v[2]); RD(VARB + v[3]); WR(v[0]); break;
    case ROP_binary_loc_loc: RD(VARB + v[2]); RD(VARB + v[3]); WR(v[0]); break;
    case ROP_binary_imm: case ROP_binary_imm_s: case ROP_binary_cpool: RD(v[2]); WR(v[0]); break;
    case ROP_mul: case ROP_add: case ROP_sub: case ROP_div: case ROP_mod: case ROP_pow: case ROP_bitand: case ROP_bitor: case ROP_bitxor:
    case ROP_shl: case ROP_sar: case ROP_shr: case ROP_lt: case ROP_lte: case ROP_gt: case ROP_gte: case ROP_eq: case ROP_neq:
    case ROP_strict_eq: case ROP_strict_neq: case ROP_instanceof: case ROP_in: case ROP_delete: case ROP_get_element:
        RD(v[1]); RD(v[2]); WR(v[0]); break;
    case ROP_add_imm_self_s: case ROP_sub_imm_self_s: RD(v[0]); WR(v[0]); break;
    case ROP_post_inc: case ROP_post_dec: RD(v[1]); WR(v[0]); WR(v[2]); break;
    case ROP_mul_add: case ROP_mul_sub: case ROP_add_mul: case ROP_sub_mul:
        RD(v[1]); RD(v[2]); RD(v[4]); WR(v[0]); WR(v[3]); break;
    case ROP_imm_imm: RD(v[1]); WR(v[0]); break;
    case ROP_reg_imm: RD(v[1]); RD(v[2]); WR(v[0]); break;
    case ROP_shift_bit: RD(v[1]); RD(v[4]); WR(v[0]); break;
    case ROP_local_rmw_imm: RD(VARB + v[1]); WR(VARB + v[1]); break;
    case ROP_load_this: RD(THISB); WR(v[0]); break;
    case ROP_get_this_field: case ROP_get_this_field2: RD(THISB); WR(v[0]); WR(v[1]); break;
    case ROP_get_field_chain: case ROP_get_field_chain_own: RD(v[1]); WR(v[0]); WR(v[4]); break;
    case ROP_get_local_field: RD(VARB + v[1]); WR(v[0]); break;
    case ROP_get_local_field_0: case ROP_get_local_field_1: case ROP_get_local_field_2: case ROP_get_local_field_3:
        RD(VARB + s->op - ROP_get_local_field_0); WR(v[0]); break;
    case ROP_get_arg_field: RD(ARGB + v[1]); WR(v[0]); break;
    case ROP_put_field: case ROP_put_field_xfer: RD(v[0]); RD(v[3]); break;
    case ROP_put_field_cn: RD(v[0]); break;
    case ROP_put_field2: RD(v[0]); RD(v[3]); RD(v[6]); break;
    case ROP_put_field3: RD(v[0]); RD(v[3]); RD(v[6]); RD(v[9]); break;
    case ROP_define_field: RD(v[0]); RD(v[2]); break;
    case ROP_object_fill: RD(v[0]); WIN(v[1], v[2]); break;
    case ROP_init_fields: RD(v[1]); RD(v[2]); WR(v[0]); break;
    case ROP_put_element: case ROP_put_element_xfer: RD(v[0]); RD(v[1]); RD(v[2]); break;
    case ROP_array_from: WIN(v[1], v[2]); WR(v[0]); break;
    case ROP_call: RD(v[1]); WIN(v[2], v[3]); WR(v[0]); break;
    case ROP_apply: WIN(v[1], 3); WR(v[0]); break;
    case ROP_append: WIN(v[0], 3); WR(v[0] + 1); break;
    case ROP_call_method: case ROP_construct: RD(v[1]); RD(v[2]); WIN(v[3], v[4]); WR(v[0]); break;
    case ROP_tail_call: RD(v[0]); WIN(v[1], v[2]); q->fall = 0; break;
    case ROP_tail_call_method: RD(v[0]); RD(v[1]); WIN(v[2], v[3]); q->fall = 0; break;
    case ROP_return: RD(v[0]); q->fall = 0; break;
    case ROP_return_undefined: q->fall = 0; break;
    case ROP_throw: RD(v[0]); q->fall = 0; break;
    case ROP_branch: case ROP_branch_s: q->tgt = v[0]; q->fall = 0; break;
    case ROP_branch_if: case ROP_branch_if_not: case ROP_branch_null: case ROP_branch_not_null: case ROP_branch_nullish:
    case ROP_branch_not_nullish: RD(v[0]); q->tgt = v[1]; break;
    case ROP_branch_cmp_reg_reg: case ROP_branch_cmp_reg_reg_s: RD(v[1]); RD(v[2]); q->tgt = v[3]; break;
    case ROP_branch_cmp_imm: case ROP_branch_cmp_imm_s: RD(v[1]); q->tgt = v[3]; break;
    case ROP_branch_cmp_loc_loc: RD(VARB + v[1]); RD(VARB + v[2]); q->tgt = v[3]; break;
    case ROP_branch_cmp_loc_reg: RD(VARB + v[1]); RD(v[2]); q->tgt = v[3]; break;
    case ROP_branch_cmp_reg_loc: RD(v[1]); RD(VARB + v[2]); q->tgt = v[3]; break;
    case ROP_branch_lt_s: case ROP_branch_nlt_s: case ROP_branch_lte_s: case ROP_branch_nlte_s: case ROP_branch_gt_s: case ROP_branch_ngt_s:
    case ROP_branch_gte_s: case ROP_branch_ngte_s: case ROP_branch_eq_s: case ROP_branch_neq_s:
        RD(v[0]); RD(v[1]); q->tgt = v[2]; break;
    case ROP_inc_branch_lt: case ROP_inc_branch_lt_s: RD(v[0]); RD(v[1]); WR(v[0]); q->tgt = v[2]; break;
    case ROP_add_imm_self_branch: case ROP_add_imm_self_branch_s: RD(v[0]); WR(v[0]); q->tgt = v[2]; q->fall = 0; break;
    case ROP_with_get:                                  /* writes only where it jumps */
        if (v[3] != 0)
            return 0;
        RD(v[0]); RD(v[1]); WR(v[0]); q->tgt = v[4]; break;
    case ROP_with_get_ref: case ROP_with_get_ref_undef:
        if (v[4] != 0)
            return 0;
        RD(v[0]); RD(v[1]); RD(v[2]); WR(v[0]); WR(v[1]); q->tgt = v[5]; break;
    case ROP_local_rmw_branch: RD(VARB + v[1]); WR(VARB + v[1]); q->tgt = v[3]; q->fall = 0; break;
    default:
        return jf_rw(s, q);
    }
#undef RD
#undef WR
#undef WIN
    return 1;
}

/* Does the instruction go one of two ways? */
int jj_cond_branch(const JIns *s)
{
    RW q;

    return jj_rw(s, &q) && q.tgt >= 0 && q.fall && s->op != ROP_finally_enter;
}

/* Where it may go besides the next instruction, and where when it throws, each -1 for nowhere. Can the next one follow? */
int jj_flow(const JIns *s, int32_t *tgt, int32_t *handler)
{
    RW q;

    *tgt = *handler = -1;
    if (!jj_rw(s, &q))
        return 1;
    *tgt = q.tgt;
    *handler = q.handler;
    return q.fall;
}

int jj_supported(const JJLayout *lay, const uint8_t *code, uint32_t len)
{
    JIns s;
    RW q;
    uint32_t pc;
    int r = 1;

    for (pc = 0; pc < len; pc = s.next) {
        if (jj_decode(lay, code, len, pc, &s) < 0)
            return 0;
        /* evaluated code may keep hold of the frame's variables; anything else that has no form here is the interpreter's to run, which
           takes the frame over in front of it */
        if (s.op == ROP_eval || s.op == ROP_apply_eval)
            return 0;
        if (!jj_rw(&s, &q) || q.step)
            r = 2;
    }
    return r;
}

/* The `arguments` of a sloppy function shares its elements with the parameters. Without any it is like that of a strict one. */
void jj_args_kind(JIns *s, uint32_t nargs)
{
    if (s->op == ROP_special_object && s->v[1] == JJ_MAPPED_ARGUMENTS && nargs == 0)
        s->v[1] = JJ_OWN_ARGUMENTS;
}

/* Can the function run without the interpreter's frame? What the call passed is with the entry (JSJitAct), except that a parameter it assigns to
   is not: a read of `arguments[k]` wants the new value. `argset`: a closure may assign to one, too. Nothing with the entry says whether it was
   `new` that called; `ctor`: nothing else can. */
int jj_bare(const JJLayout *lay, const uint8_t *code, uint32_t len, uint32_t nargs, int argset, int ctor)
{
    JIns s;
    RW q;
    uint32_t pc;
    int set = argset, el = 0;

    for (pc = 0; pc < len; pc = s.next) {
        if (jj_decode(lay, code, len, pc, &s) < 0)
            return 0;
        jj_args_kind(&s, nargs);
        if (!jj_rw(&s, &q) || (q.step == 1 && !jf_bare(s.op)) || (s.op == ROP_special_object && s.v[1] == JJ_NEW_TARGET && !ctor)) {
#if QJS_JIT_DEBUG
            if (getenv("QJS_JIT_BARE") != NULL)
                fprintf(stderr, "jit: a frame for op %d at %u, step %d, v1 %d\n", s.op, pc, q.step, s.v[1]);
#endif
            return 0;
        }
        set |= s.op == ROP_put_arg || s.op == ROP_put_arg_xfer;
        el |= s.op == ROP_get_arg_el || s.op == ROP_apply_arguments || s.op == ROP_init_ctor;
    }
    return !(set && el);
}

/* ---- what the instructions read and write ---- */

/*
 * A letter per operand: r read and written, w written only, i read only, - not a register. Then the registers a window holds behind an
 * operand, as groups of three characters: the operand's digit, r or w or b (both), the distance. Every register an instruction may write
 * counts as read as well unless it surely writes it.
 */
typedef struct StepOp { const char *regs, *win; } StepOp;
static const StepOp step_ops[256] = {
    [ROP_private_symbol] = { "w-", "" }, [ROP_load_bigint_i32] = { "w-", "" },
    [ROP_check_define] = { "--", "" }, [ROP_define_global] = { "--", "" },
    [ROP_define_global_func] = { "-i-", "" }, [ROP_close_local] = { "-", "" }, [ROP_make_closure] = { "w-", "" }, [ROP_rest] = { "w-", "" },
    [ROP_add_brand] = { "ii", "" }, [ROP_delete_var] = { "w-", "" }, [ROP_define_element] = { "rrr", "" },
    [ROP_super_get] = { "rrrr", "" }, [ROP_super_put] = { "rrrr", "" }, [ROP_define_class] = { "rr--", "0b11b1" },
    [ROP_define_class_computed] = { "rrr-", "0b10b2" }, [ROP_define_method_computed] = { "rrr-", "" }, [ROP_put_super_value] = { "iiii", "" },
    [ROP_for_await_of_start] = { "r", "0w1" }, [ROP_dynamic_import] = { "wii", "" }, [ROP_put_ref_value] = { "iii", "" },
    [ROP_get_ref_value] = { "wii", "" }, [ROP_make_var_ref] = { "ww-", "" },
    [ROP_define_method] = { "r-i-", "" }, [ROP_set_proto] = { "ii", "" }, [ROP_set_home_object] = { "ii", "" }, [ROP_get_super] = { "wi", "" },
    [ROP_check_ctor_return] = { "wi", "" }, [ROP_init_ctor] = { "w", "" }, [ROP_apply] = { "w--", "1r01r11r2" },
    [ROP_apply_arguments] = { "rr-", "0r10r2" }, [ROP_append] = { "r", "0b10b2" }, [ROP_catch_enter] = { "--", "" }, [ROP_nip_catch] = { "wi", "" },
    [ROP_for_in_start] = { "r", "" }, [ROP_for_in_next] = { "r", "0w10w2" }, [ROP_iter_start] = { "r", "0w1" },
    [ROP_iterator_next] = { "rrrrrrii", "" }, [ROP_iter_value_done] = { "r", "0b30b4" }, [ROP_check_object] = { "i", "" },
    [ROP_iterator_call] = { "i-", "0b30b4" }, [ROP_iter_close] = { "ii", "" }, [ROP_sentinel_drop] = { "", "" }, [ROP_to_propkey2] = { "wii", "" },
    [ROP_get_arg_el] = { "w-r", "" }, [ROP_special_object] = { "w-", "" }, [ROP_set_name] = { "r-", "" }, [ROP_set_name_computed] = { "rr", "" }, [ROP_copy_props] = { "iii", "" },
};

static const StepOp *step_op(int op) { return step_ops[op].regs != NULL ? &step_ops[op] : NULL; }

int jf_rw(const JIns *s, RW *q)
{
    const int32_t *v = s->v;
    const StepOp *t;
    const char *w;
    int k;

    switch (s->op) {
    /* these have a helper that needs no frame */
    case ROP_get_private: q->r[q->nr++] = v[1]; q->r[q->nr++] = v[2]; q->w[q->nw++] = v[0]; return 1;
    case ROP_put_private: q->r[q->nr++] = v[0]; q->r[q->nr++] = v[1]; q->r[q->nr++] = v[2]; return 1;
    case ROP_check_brand: q->r[q->nr++] = v[0]; q->r[q->nr++] = v[1]; return 1;
    case ROP_define_private: q->r[q->nr++] = v[1]; q->r[q->nr++] = v[2]; q->r[q->nr++] = v[3]; q->w[q->nw++] = v[0]; return 1;
    case ROP_regexp: q->r[q->nr++] = v[1]; q->r[q->nr++] = v[2]; q->w[q->nw++] = v[0]; return 1;
    case ROP_iter_next:
        q->step = 1;
        q->r[q->nr++] = v[0];
        q->r[q->nr++] = v[0] + 1;
        q->w[q->nw++] = v[0];
        q->w[q->nw++] = v[0] + 2;
        q->w[q->nw++] = v[0] + 3;
        return 1;
    /* left to the interpreter: what follows depends on the frame's control stack or on being resumed */
    case ROP_finally_leave: case ROP_return_async: case ROP_throw_error:
        q->step = 1;
        q->fall = 0;
        if (s->op == ROP_return_async)
            q->r[q->nr++] = v[0];
        return 1;
    case ROP_yield: case ROP_yield_star: case ROP_await: case ROP_initial_yield:
        q->step = 1;
        for (k = 0; k < s->nv; k++) {
            /* only the first is read: the others get what the function is resumed with, and how */
            if (k == 0 || s->op == ROP_yield_star)
                q->r[q->nr++] = v[k];
            q->w[q->nw++] = v[k];
        }
        return 1;
    case ROP_finally_enter:
        q->step = 1;
        q->tgt = v[1];
        q->fall = 1;                    /* the finally block comes back to the next instruction */
        return 1;
    default:
        break;
    }
    t = step_op(s->op);
    if (t == NULL)
        return 0;
    q->step = s->op == ROP_rest || s->op == ROP_apply_arguments || s->op == ROP_init_ctor || s->op == ROP_get_arg_el ? 2 : 1;
    if (s->op == ROP_special_object && (v[1] == JJ_ARGUMENTS || v[1] == JJ_OWN_ARGUMENTS || v[1] == JJ_ARG_COUNT))
        q->step = 2;
    if (s->op == ROP_special_object && (v[1] == JJ_THIS_FUNC || v[1] == JJ_NULL_PROTO))
        q->step = 0;
    if (s->op == ROP_special_object && (v[1] == JJ_HOME_OBJECT || v[1] == JJ_NEW_TARGET))
        q->step = 3;
    for (k = 0; t->regs[k] != 0; k++) {
        if (t->regs[k] == 'r' || t->regs[k] == 'i')
            q->r[q->nr++] = v[k];
        if (t->regs[k] == 'r' || t->regs[k] == 'w')
            q->w[q->nw++] = v[k];
    }
    for (w = t->win; *w != 0; w += 3) {
        int x = v[w[0] - '0'] + w[2] - '0';

        if (w[1] != 'w')
            q->r[q->nr++] = x;
        if (w[1] != 'r')
            q->w[q->nw++] = x;
    }
    if (s->op == ROP_catch_enter) {
        q->handler = v[1];
        q->hreg = v[0];
    }
    return 1;
}

/* Has the instruction a form that needs no frame? */
int jf_bare(int op)
{
    switch (op) {
    /* the builder's own */
    case ROP_make_closure: case ROP_close_local: case ROP_catch_enter: case ROP_nip_catch: case ROP_finally_enter: case ROP_finally_leave:
    case ROP_sentinel_drop: case ROP_iter_start: case ROP_iter_next: case ROP_iter_close:
    /* these look at registers only (JH_LOOSE) */
    case ROP_private_symbol: case ROP_load_bigint_i32: case ROP_delete_var: case ROP_define_element: case ROP_super_get: case ROP_super_put:
    case ROP_define_method: case ROP_set_proto: case ROP_set_home_object: case ROP_get_super: case ROP_append: case ROP_for_in_start:
    case ROP_for_in_next: case ROP_check_object: case ROP_to_propkey2: case ROP_set_name: case ROP_set_name_computed: case ROP_copy_props:
    case ROP_apply: case ROP_throw_error: case ROP_add_brand:
    /* in the body of a generator without a yield, which runs like an ordinary function: nothing, and a return */
    case ROP_initial_yield: case ROP_return_async:
        return 1;
    default:
        return 0;
    }
}

int jj_step_regs(const JJLayout *lay, const uint8_t *code, uint32_t len, uint32_t pc, int *r, int *nr, int *w, int *nw)
{
    JIns s;
    RW q;
    int k;

    memset(&q, 0, sizeof(q));
    if (jj_decode(lay, code, len, pc, &s) < 0 || !jf_rw(&s, &q) || q.nr > JJ_STEP_REGS || q.nw > JJ_STEP_REGS)
        return 0;
    for (k = 0; k < q.nr; k++)
        r[k] = q.r[k];
    for (k = 0; k < q.nw; k++)
        w[k] = q.w[k];
    *nr = q.nr;
    *nw = q.nw;
    return 1;
}
#endif /* QJS_JIT */
