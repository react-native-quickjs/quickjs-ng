/*
 * JIT for the register VM: regexp matchers.
 *
 * The bytecode of a pattern becomes one function with the interface of the matchers built ahead of time (LreAotFn). It runs the
 * machine of libregexp-backtrack.c.inc: the capture array, a stack of resume points with the captures to undo above each, counters in
 * the capture array. Jump targets, characters, classes and limits are known. A resume point names the code to go on with by its offset in
 * a table of addresses.
 *
 * Beyond that: a class is a few compares or one load from a table; a branch looks at the next character first, and leaves no resume
 * point when that decides it; an alternation tests its first characters against all alternatives at once, and one of words only is a tree
 * of comparisons that finds every word the subject goes on with, most often none or one (rx_words); and a greedy run gives
 * nothing back when what follows cannot start with a character of the run.
 *
 * In unicode mode a character of a 16-bit subject may be two units (`pair`). It is read as one, a run counts characters instead of comparing
 * positions, and going back steps over both units.
 *
 * Left to the interpreter: opcodes not handled here.
 */
#include "quickjs-jit.h"

#if QJS_JIT
#include <string.h>
#include "libregexp-exec.h"
#include "quickjs-jit-asm.h"
#include "quickjs-jit-rx.h"

/* what a resume point is; in the low bits of its last word, the rest of which is the previous one's distance from the stack's start */
enum { FR_SPLIT, FR_LOOK, FR_NEG, FR_RUN };

/* The machine's state. The first five survive calls. */
#if defined(__x86_64__)
enum { R_S = 3, R_CAP = 12, R_CP = 13, R_SP = 14, R_BP = 15, R_END = 9, R_LIM = 8, R_DATA = 6, R_C = 0, R_T0 = 1, R_T1 = 2, R_T2 = 7 };
static const uint8_t rx_saved[] = { 3, 12, 13, 14, 15 };
#else
enum { R_S = 19, R_CAP = 20, R_CP = 21, R_SP = 22, R_BP = 24, R_END = 25, R_LIM = 26, R_DATA = 27, R_C = 9, R_T0 = 10, R_T1 = 11, R_T2 = 12 };
static const uint8_t rx_saved[] = { 19, 20, 21, 22, 24, 25, 26, 27 };
#endif
#define NSAVED ((int)sizeof(rx_saved))
static const uint8_t rx_arg[] = JJ_ARG_REGS;

/* words of the C frame */
enum { W_SP, W_BP, W_CP, W_RPC, W_A, W_B, W_OLD, W_LINK, W_ARG, W_SAVE };
typedef struct RxRegs { StackElem *sp, *bp; const uint8_t *cptr; uint64_t rpc; } RxRegs;    /* the first four, for helpers */

#define RX_NFIRST 512
#define RX_FIRSTDEPTH 100
#define RX_NALT 32
#define RX_ALTDEPTH 8
#define RX_ALTSPAN 256
#define RX_NIV 5
#define RX_MAPTOP 0x20000u       /* a map has the characters below */

/* Characters a test accepts. */
typedef struct RxSet {
    uint8_t has[256];
    uint8_t above;              /* the units from 256 on */
    uint8_t exact;
    uint8_t niv;
    uint32_t val;
    int iv[RX_NIV][2];          /* AB_IV: the intervals above 255 */
    int apc;                    /* the atom, or -1 */
    uint32_t map, top;          /* AB_MAP: its place in the data, and the first character it does not have */
    uint8_t more;               /* there are accepted characters behind the map */
} RxSet;
enum { AB_NONE, AB_ALL, AB_DOT, AB_VAL, AB_IV, AB_MAP, AB_CALL };

enum { CO_GROW, CO_POLL, CO_ATOM };
typedef struct RxCold { uint8_t kind; uint32_t label, back, fail, n; int32_t tab; } RxCold;

typedef struct RX {
    JJArena *a;
    JAsm A;
    const uint8_t *code;
    int len, ncap, uni, pair, w, u;     /* u: bytes per unit */
    uint8_t *tgt, *skip;
    int32_t *words;             /* at a choice between words: where all of them go on, else 0 */
    uint32_t looked;            /* bytes read to find those */
    uint32_t *lab;              /* by address; JN_NONE: none */
    int32_t *lidx;              /* its place in the table of addresses, or -1 */
    uint32_t nlab;
    uint32_t bytecode_at;       /* the pattern's copy in the data */
    JJ_VEC(uint8_t) data;
    JJ_VEC(uint32_t) bases;
    JJ_VEC(RxCold) cold;
    JJ_VEC(uint32_t) maps;      /* place and size of each map in the data */
    uint64_t *bits;             /* room for a map while it is made */
    uint8_t *mapbuf;
    uint32_t no_match, undo, ret, ret_mem, ret_time;
    int32_t word_tab;
    uint32_t sub_push, sub_save;        /* routines of this function, where it is to be small; or JN_NONE */
    int failed;
} RX;

static const uint8_t rx_opsize[REOP_COUNT] = {
#define DEF(id, size) size,
#include "libregexp-opcode.h"
#undef DEF
};

/* ---- called by the code ---- */

/* Does the one-character atom at p accept c? Also what compiled code calls for characters its tables leave out. */
static int rx_atom_has(const uint8_t *p, int uni, uint32_t c)
{
    int n, i;

    switch (p[0]) {
    case REOP_any: return 1;
    case REOP_dot: return !is_line_terminator(c);
    case REOP_space: return lre_is_space(c) != 0;
    case REOP_not_space: return !lre_is_space(c);
    case REOP_char: return c == get_u16(p + 1);
    case REOP_char32: return c == get_u32(p + 1);
    case REOP_char_i: return lre_canon_fast(c, uni) == get_u16(p + 1);
    case REOP_char32_i: return lre_canon_fast(c, uni) == get_u32(p + 1);
    case REOP_range_i: c = lre_canon_fast(c, uni); /* fall through */
    case REOP_range:
        n = get_u16(p + 1);
        return n != 0 && lre_range_has(p + 3, n, c);
    case REOP_range32_i: c = lre_canon_fast(c, uni); /* fall through */
    case REOP_range32:
        n = get_u16(p + 1);
        for (i = 0; i < n; i++)
            if (c >= get_u32(p + 3 + i * 8) && c <= get_u32(p + 7 + i * 8))
                return 1;
        return 0;
    default: return 0;
    }
}

static int64_t JJ_CC rx_h_grow(REExecContext *s, RxRegs *r, uint32_t n)
{
    size_t sp = (size_t)(r->sp - s->stack_buf), bp = (size_t)(r->bp - s->stack_buf);

    if (lre_stack_realloc(s, sp + n))
        return LRE_RET_MEMORY_ERROR;
    r->sp = s->stack_buf + sp;
    r->bp = s->stack_buf + bp;
    return 0;
}

static int64_t JJ_CC rx_h_poll(REExecContext *s)
{
    s->interrupt_counter = INTERRUPT_COUNTER_INIT;
    return js_jit_rx_poll(s->opaque);
}

static uint64_t JJ_CC rx_h_atom(const uint8_t *p, uint64_t uni, uint32_t c) { return (uint64_t)rx_atom_has(p, (int)uni, c); }

/* The end of a lookahead: drop the resume points inside it. What they noted for undoing stays when an older one can still fail. */
static void JJ_CC rx_h_look(REExecContext *s, RxRegs *r)
{
    static const uint8_t run_mark = 0;
    StackElem *sp = r->sp, *bp = r->bp, *top = sp, *sp1, *next;
    unsigned type;

    do {
        sp1 = sp;
        sp = bp;
        type = (unsigned)sp[-1].val & 7;
        r->rpc = (uint64_t)sp[-3].val;
        r->cptr = sp[-2].ptr;
        bp = (StackElem *)((uint8_t *)s->stack_buf + (sp[-1].val & ~(intptr_t)7));
        sp[-1].ptr = (uint8_t *)sp1;            /* where what is above ends */
        if (type == FR_RUN) {
            sp[-4].ptr = (uint8_t *)&run_mark;
            sp -= 1;
        }
        sp -= 3;
    } while (type != FR_LOOK);
    if (sp != s->stack_buf)
        for (sp1 = sp; sp1 < top;) {
            if (sp1[0].ptr == &run_mark) {
                next = (StackElem *)(void *)sp1[3].ptr;
                sp1 += 4;
            } else {
                next = (StackElem *)(void *)sp1[2].ptr;
                sp1 += 3;
            }
            while (sp1 < next)
                *sp++ = *sp1++;
        }
    r->sp = sp;
    r->bp = bp;
}

/* What a negative lookahead looked for is there: undo everything back to its start. */
static void JJ_CC rx_h_neg(REExecContext *s, RxRegs *r, uint8_t **capture)
{
    StackElem *sp = r->sp, *bp = r->bp;
    unsigned type;

    do {
        while (sp > bp) {
            capture[sp[-2].val] = sp[-1].ptr;
            sp -= 2;
        }
        type = (unsigned)sp[-1].val & 7;
        bp = (StackElem *)((uint8_t *)s->stack_buf + (sp[-1].val & ~(intptr_t)7));
        sp -= 3 + (type == FR_RUN);
    } while (type != FR_NEG);
    r->sp = sp;
    r->bp = bp;
}

/* The position after the text of the first group of the list that took part, or NULL when it is not here. */
static const uint8_t *JJ_CC rx_h_backref(REExecContext *s, uint8_t **capture, const uint8_t *cptr, const uint8_t *p)
{
    const int cbuf_type = s->cbuf_type;
    int op = p[0], n = p[1], i;
    int ci = op == REOP_back_reference_i || op == REOP_backward_back_reference_i;
    int back = op == REOP_backward_back_reference || op == REOP_backward_back_reference_i;

    for (i = 0; i < n; i++) {
        int v = p[2 + i];
        const uint8_t *qs, *qe, *q;
        uint32_t c1, c2;

        if (v >= s->capture_count)
            return NULL;
        qs = capture[2 * v];
        qe = capture[2 * v + 1];
        if (qs == NULL || qe == NULL)
            continue;
        for (q = back ? qe : qs; back ? q > qs : q < qe;) {
            if (back) {
                if (cptr == s->cbuf)
                    return NULL;
                GET_PREV_CHAR(c1, q, qs, cbuf_type);
                GET_PREV_CHAR(c2, cptr, s->cbuf, cbuf_type);
            } else {
                if (cptr >= s->cbuf_end)
                    return NULL;
                GET_CHAR(c1, q, qe, cbuf_type);
                GET_CHAR(c2, cptr, s->cbuf_end, cbuf_type);
            }
            if (ci) {
                c1 = lre_canonicalize(c1, s->is_unicode);
                c2 = lre_canonicalize(c2, s->is_unicode);
            }
            if (c1 != c2)
                return NULL;
        }
        break;
    }
    return cptr;
}

void jj_rx_helpers(const void **h)
{
    h[JH_RX_GROW] = JJ_CALLED(rx_h_grow);
    h[JH_RX_POLL] = JJ_CALLED(rx_h_poll);
    h[JH_RX_ATOM] = JJ_CALLED(rx_h_atom);
    h[JH_RX_LOOK] = JJ_CALLED(rx_h_look);
    h[JH_RX_NEG] = JJ_CALLED(rx_h_neg);
    h[JH_RX_BACKREF] = JJ_CALLED(rx_h_backref);
}

#if !QJS_JIT_AHEAD
/* ---- the pattern ---- */

static int rx_insn_len(const uint8_t *code, int pc)
{
    switch (code[pc]) {
    case REOP_range: case REOP_range_i: return 3 + 4 * (int)get_u16(code + pc + 1);
    case REOP_range32: case REOP_range32_i: return 3 + 8 * (int)get_u16(code + pc + 1);
    case REOP_back_reference: case REOP_back_reference_i: case REOP_backward_back_reference: case REOP_backward_back_reference_i:
        return 2 + code[pc + 1];
    default: return code[pc] < REOP_COUNT ? rx_opsize[code[pc]] : 1;
    }
}

/* Is the split at pc a greedy loop over one character? The interpreter's own test, on the same bytes. */
static int rx_atom_len(const uint8_t *code, int pc);
static int rx_run_of(const uint8_t *code, int pc, int *atom, int *exitpc)
{
    int32_t val = (int32_t)get_u32(code + pc + 1);
    int next = pc + 5, alen;

    if (code[pc] == REOP_split_next_first) {
        alen = rx_atom_len(code, next);
        if (alen && code[next + alen] == REOP_goto && next + alen + 5 + (int32_t)get_u32(code + next + alen + 1) == pc) {
            *atom = next;
            *exitpc = next + val;
            return alen;
        }
    } else if (code[pc] == REOP_split_goto_first && val < 0) {
        alen = next + val >= 0 ? rx_atom_len(code, next + val) : 0;
        if (alen && next + val + alen == pc) {
            *atom = next + val;
            *exitpc = next;
            return alen;
        }
    }
    return 0;
}

static int rx_atom_len(const uint8_t *code, int pc)
{
    switch (code[pc]) {
    case REOP_char32: case REOP_char32_i: case REOP_range32: case REOP_range32_i: return rx_insn_len(code, pc);
    default: return lre_simple_atom_len(code + pc);
    }
}

/* A counted greedy loop over one character, at the instruction that sets its counter. Nothing inside can choose, so nobody else needs the
   counter. The address after the loop, or 0. */
static int rx_counted(const uint8_t *code, int len, int pc, uint32_t *min, uint32_t *max)
{
    int a = pc + 6, alen, l;
    uint32_t limit;

    if (code[pc] != REOP_set_i32 || a >= len)
        return 0;
    *max = get_u32(code + pc + 2);
    alen = rx_atom_len(code, a);
    l = a + alen;
    if (alen == 0 || l + 10 > len || *max < 1 || *max > (1u << 20) || code[l + 1] != code[pc + 1])
        return 0;
    if (code[l] == REOP_loop) {
        if (l + 6 + (int32_t)get_u32(code + l + 2) != a)
            return 0;
        *min = *max;
        return l + 6;
    }
    if (code[l] != REOP_loop_split_goto_first || l + 10 + (int32_t)get_u32(code + l + 6) != a)
        return 0;
    limit = get_u32(code + l + 2);
    if (limit >= *max)
        return 0;
    *min = *max - limit;
    return l + 10;
}

/* ---- alternatives that are words ---- */

typedef struct RxWord { uint32_t at, len; } RxWord;
typedef struct RxWordNode { uint32_t c; int kid, next, end, min; } RxWordNode;   /* end: the first alternative that ends here, or -1; min: characters to the nearest end */
typedef struct RxWordEnd { uint32_t label, n, *len; } RxWordEnd;
typedef struct RxWords {
    int n, e;
    JJ_VEC(RxWord) w;
    JJ_VEC(uint16_t) c;
    JJ_VEC(RxWordNode) t;
    JJ_VEC(RxWordEnd) ends;             /* where to go on, for each list of lengths that can be found together */
} RxWords;
#define RX_WORDS 2000
#define RX_WORDLEN 200

/* The alternatives from `lo` to `hi`, where all of them go on. `ws` NULL: only look. 0: they are not only words. */
static int rx_words_in(RX *x, RxWords *ws, int lo, int hi, int *n, int depth)
{
    const uint8_t *code = x->code;
    int to, k;
    RxWord w;

    while (lo + 5 <= hi && code[lo] == REOP_split_next_first) {
        to = lo + 5 + (int32_t)get_u32(code + lo + 1);
        if (to < lo + 10 || to > hi || code[to - 5] != REOP_goto || to + (int32_t)get_u32(code + to - 4) != hi || depth > 500 || !rx_words_in(x, ws, lo + 5, to - 5, n, depth + 1))
            return 0;
        lo = to;
    }
    if ((hi - lo) % 3 != 0 || hi - lo > 3 * RX_WORDLEN || ++*n > RX_WORDS || (ws == NULL && (x->looked += (uint32_t)(hi - lo) + 11) > 1u << 18))
        return 0;
    for (k = lo; k < hi; k += 3)
        if (code[k] != REOP_char || (x->uni && (get_u16(code + k + 1) & 0xf800) == 0xd800))
            return 0;
    if (ws == NULL)
        return 1;
    w.at = ws->c.n;
    w.len = (uint32_t)(hi - lo) / 3;
    for (k = lo; k < hi; k += 3) {
        uint16_t c = (uint16_t)get_u16(code + k + 1);

        if (!jj_push(x->a, &ws->c, c))
            x->failed = 1;
    }
    if (!jj_push(x->a, &ws->w, w))
        x->failed = 1;
    return 1;
}

/* The split at pc chooses between words: where all of them go on, or 0. */
static int rx_words_end(RX *x, RxWords *ws, int pc)
{
    const uint8_t *code = x->code;
    int to, hi, n = 0;

    if (code[pc] != REOP_split_next_first)
        return 0;
    to = pc + 5 + (int32_t)get_u32(code + pc + 1);
    if (to < pc + 10 || to > x->len || code[to - 5] != REOP_goto)
        return 0;
    hi = to + (int32_t)get_u32(code + to - 4);
    return hi >= to && hi < x->len && rx_words_in(x, ws, pc, hi, &n, 0) ? hi : 0;
}

static int rx_mark(RX *x, int pc)
{
    if (pc < 0 || pc >= x->len)
        return 0;
    x->tgt[pc] = 1;
    return 1;
}

/* Find every place that is jumped to or resumed at. 0: something in the pattern is not handled. */
static int rx_prepass(RX *x)
{
    const uint8_t *code = x->code;
    int pc = 0, end, k;
    uint32_t mn, mx;

    while (pc < x->len) {
        int op = code[pc], n = rx_insn_len(code, pc), a, e;

        if (pc + n > x->len || op >= REOP_COUNT)
            return 0;
        if (x->skip[pc]) {
            pc += n;
            continue;
        }
        if ((end = rx_counted(code, x->len, pc, &mn, &mx)) != 0) {
            if (!rx_mark(x, end))
                return 0;
            for (k = pc + n; k < end; k++)
                x->skip[k] = 1;
            pc = end;
            continue;
        }
        switch (op) {
        case REOP_char: case REOP_char_i: case REOP_char32: case REOP_char32_i: case REOP_dot: case REOP_any: case REOP_space:
        case REOP_not_space: case REOP_line_start: case REOP_line_start_m: case REOP_line_end: case REOP_line_end_m: case REOP_match:
        case REOP_set_i32: case REOP_set_char_pos: case REOP_check_advance: case REOP_word_boundary: case REOP_word_boundary_i:
        case REOP_not_word_boundary: case REOP_not_word_boundary_i: case REOP_range: case REOP_range_i: case REOP_range32:
        case REOP_range32_i: case REOP_prev: case REOP_back_reference: case REOP_back_reference_i: case REOP_backward_back_reference:
        case REOP_backward_back_reference_i: case REOP_lookahead_match: case REOP_negative_lookahead_match:
            break;
        case REOP_save_start: case REOP_save_end:
            if (code[pc + 1] >= x->ncap)
                return 0;
            break;
        case REOP_save_reset:
            if (code[pc + 1] > code[pc + 2] || code[pc + 2] >= x->ncap)
                return 0;
            break;
        case REOP_goto: case REOP_lookahead: case REOP_negative_lookahead:
            if (!rx_mark(x, pc + 5 + (int32_t)get_u32(code + pc + 1)))
                return 0;
            break;
        case REOP_split_goto_first: case REOP_split_next_first:
            if ((end = rx_words_end(x, NULL, pc)) != 0) {
                if (!rx_mark(x, end))
                    return 0;
                for (k = pc + n; k < end; k++)
                    x->skip[k] = 1;
                x->words[pc] = end;
                pc = end;
                continue;
            }
            if (rx_run_of(code, pc, &a, &e)) {
                if (!rx_mark(x, e))
                    return 0;
                if (op == REOP_split_next_first)
                    for (k = pc + 5; k < pc + 5 + rx_atom_len(code, pc + 5) + 5; k++)
                        x->skip[k] = 1;
                break;
            }
            if (!rx_mark(x, pc + 5 + (int32_t)get_u32(code + pc + 1)) || !rx_mark(x, pc + 5))
                return 0;
            break;
        case REOP_loop:
            if (!rx_mark(x, pc + 6 + (int32_t)get_u32(code + pc + 2)))
                return 0;
            break;
        case REOP_loop_split_goto_first: case REOP_loop_split_next_first:
        case REOP_loop_check_adv_split_goto_first: case REOP_loop_check_adv_split_next_first:
            if (!rx_mark(x, pc + 10 + (int32_t)get_u32(code + pc + 6)) || !rx_mark(x, pc + 10))
                return 0;
            break;
        default:
            return 0;
        }
        pc += n;
    }
    x->tgt[0] = 1;
    if (x->len > 12 && code[11] == REOP_save_start && code[12] == 0)
        x->tgt[11] = 1;                 /* the start behind the loop that scans the subject */
    for (pc = 0; pc < x->len; pc++)
        if (x->skip[pc] && x->tgt[pc])
            return 0;
    return 1;
}

/* The intervals of the class at p, both ends inside. */
static int rx_ranges(const uint8_t *p, uint32_t (*iv)[2], int max)
{
    int n = get_u16(p + 1), i, big = p[0] == REOP_range32 || p[0] == REOP_range32_i;

    if (n > max)
        return -1;
    for (i = 0; i < n; i++) {
        iv[i][0] = big ? get_u32(p + 3 + i * 8) : get_u16(p + 3 + i * 4);
        iv[i][1] = big ? get_u32(p + 7 + i * 8) : get_u16(p + 5 + i * 4);
        if (!big && iv[i][1] == 0xffff)
            iv[i][1] = 0xffffffffu;     /* this last bound means "and above" */
    }
    return n;
}

/* The characters a match from q on can start with, as intervals. 0 when it can be empty, folds case, or is not a plain set. */
static int rx_first_set(RX *x, int q, uint32_t (*iv)[2], int *n, int depth)
{
    const uint8_t *code = x->code;
    int a, e, k, steps;

    for (steps = 0; steps < 64 && q >= 0 && q < x->len; steps++) {
        int op = code[q];

        switch (op) {
        case REOP_save_start: case REOP_save_end: case REOP_save_reset: case REOP_set_i32:
            q += rx_insn_len(code, q);
            continue;
        case REOP_goto:
            k = q + 5 + (int32_t)get_u32(code + q + 1);
            if (k <= q)
                return 0;
            q = k;
            continue;
        case REOP_split_next_first: case REOP_split_goto_first:
            k = q + 5 + (int32_t)get_u32(code + q + 1);
            if (depth > RX_FIRSTDEPTH || k <= q || rx_run_of(code, q, &a, &e))
                return 0;
            return rx_first_set(x, q + 5, iv, n, depth + 1) && rx_first_set(x, k, iv, n, depth + 1);
        case REOP_char: case REOP_char32:
            if (*n >= RX_NFIRST)
                return 0;
            iv[*n][0] = iv[*n][1] = op == REOP_char ? get_u16(code + q + 1) : get_u32(code + q + 1);
            (*n)++;
            return 1;
        case REOP_range: case REOP_range32:
            k = rx_ranges(code + q, iv + *n, RX_NFIRST - *n);
            if (k <= 0)
                return 0;
            *n += k;
            return 1;
        default:
            return 0;
        }
    }
    return 0;
}

static int rx_disjoint(uint32_t (*a)[2], int n, uint32_t (*b)[2], int m)
{
    int i, k;

    if (n * m > 20000)
        return 0;                       /* not worth the look */
    for (i = 0; i < n; i++)
        for (k = 0; k < m; k++)
            if (a[i][0] <= b[k][1] && b[k][0] <= a[i][1])
                return 0;
    return 1;
}

/* Does the code from q on reach the match without anything that can fail? */
static int rx_infallible(RX *x, int q)
{
    int steps, k;

    for (steps = 0; steps < 64 && q >= 0 && q < x->len; steps++)
        switch (x->code[q]) {
        case REOP_match: return 1;
        case REOP_save_start: case REOP_save_end: case REOP_save_reset: q += rx_insn_len(x->code, q); break;
        case REOP_goto:
            k = q + 5 + (int32_t)get_u32(x->code + q + 1);
            if (k <= q)
                return 0;
            q = k;
            break;
        default: return 0;
        }
    return 0;
}

/* After a greedy run of the atom at apc: is it useless to give characters back? */
static int rx_no_give_back(RX *x, int apc, int exitpc)
{
    uint32_t a[RX_NFIRST][2], b[RX_NFIRST][2];
    int n = 0, m = 0;

    /* what follows would start at a character of the run, which it cannot */
    return rx_infallible(x, exitpc) || (rx_first_set(x, apc, a, &n, 0) && rx_first_set(x, exitpc, b, &m, 0) && rx_disjoint(a, n, b, m));
}

/* ---- pieces of code ---- */

#define A_ (&x->A)

static uint32_t rx_data(RX *x, const void *p, uint32_t n, uint32_t align)
{
    uint32_t at, k;

    while (x->data.n % align != 0)
        if (!jj_push(x->a, &x->data, 0))
            break;
    at = x->data.n;
    for (k = 0; k < n; k++)
        if (!jj_push(x->a, &x->data, p != NULL ? ((const uint8_t *)p)[k] : 0)) {
            x->failed = 1;
            break;
        }
    return at;
}

static void rx_slot_st(RX *x, int w, int r) { ja_st(A_, JSZ_64, r, JR_SP, 8 * w); }
static void rx_slot_ld(RX *x, int w, int r) { ja_ld(A_, JSZ_64, r, JR_SP, 8 * w); }

/* The registers a call loses, from what they mirror. Changes no register that holds a result, and the flags. */
static void rx_reload(RX *x)
{
    uint32_t at;

    ja_ld(A_, JSZ_64, R_END, R_S, (int32_t)offsetof(REExecContext, cbuf_end));
    ja_ld(A_, JSZ_64, R_LIM, R_S, (int32_t)offsetof(REExecContext, stack_size));
    ja_opi(A_, JA_SHL, 1, R_LIM, R_LIM, 3);
    ja_ld(A_, JSZ_64, R_T0, R_S, (int32_t)offsetof(REExecContext, stack_buf));
    ja_op(A_, JA_ADD, 1, R_LIM, R_LIM, R_T0);
    if (x->A.link) {
        ja_ldlink(A_, R_DATA, ja_link_slot(A_, 0, JLK_DATA));
        return;
    }
    at = ja_movi_patch(A_, R_DATA);
    if (!jj_push(x->a, &x->bases, at))
        x->failed = 1;
}

static void rx_arg_state(RX *x);
static void rx_state_back(RX *x);
static uint32_t rx_cold(RX *x, int kind, uint32_t fail, uint32_t n, int32_t tab)
{
    RxCold c;

    c.kind = (uint8_t)kind;
    c.label = ja_label(A_);
    c.back = ja_label(A_);
    c.fail = fail;
    c.n = n;
    c.tab = tab;
    if (!jj_push(x->a, &x->cold, c))
        x->failed = 1;
    return c.label;
}

/* Room for n words on the machine's stack. Only the first five registers live across it. */
static void rx_room(RX *x, int n)
{
    uint32_t l = rx_cold(x, CO_GROW, 0, (uint32_t)n, -1);

    ja_op(A_, JA_SUB, 1, R_T0, R_LIM, R_SP);
    ja_cmpi(A_, 1, R_T0, 8 * n);
    ja_jcc(A_, JCC_LT, l);
    ja_bind(A_, l + 1);
}

static void rx_poll(RX *x)
{
    uint32_t l = rx_cold(x, CO_POLL, 0, 0, -1);

    ja_addm32(A_, R_S, (int32_t)offsetof(REExecContext, interrupt_counter), -1);
    ja_jcc(A_, JCC_LE, l);
    ja_bind(A_, l + 1);
}

/* A routine of this function, called with a number in R_T0: a resume point for it, or with `save` the value of that capture noted for undoing.
   The machine's stack may move meanwhile, and then the C stack must be as it is elsewhere in the function. */
static void rx_sub(RX *x, uint32_t label, int save)
{
    uint32_t slow = ja_label(A_);

    ja_bind(A_, label);
    ja_op(A_, JA_SUB, 1, R_T1, R_LIM, R_SP);
    ja_cmpi(A_, 1, R_T1, 24);
    ja_jcc(A_, JCC_LT, slow);
    ja_st(A_, JSZ_64, R_T0, R_SP, 0);
    if (save) {
        ja_ldx(A_, JSZ_64, R_T1, R_CAP, R_T0);
        ja_st(A_, JSZ_64, R_T1, R_SP, 8);
        ja_opi(A_, JA_ADD, 1, R_SP, R_SP, 16);
    } else {
        ja_st(A_, JSZ_64, R_CP, R_SP, 8);
        ja_ld(A_, JSZ_64, R_T1, R_S, (int32_t)offsetof(REExecContext, stack_buf));
        ja_op(A_, JA_SUB, 1, R_T1, R_BP, R_T1);
        ja_st(A_, JSZ_64, R_T1, R_SP, 16);
        ja_opi(A_, JA_ADD, 1, R_SP, R_SP, 24);
        ja_mov(A_, R_BP, R_SP);
    }
    ja_ret_link(A_);
    ja_bind(A_, slow);
    if (JJ_X64) {
        ja_ld(A_, JSZ_64, R_T1, JR_SP, 0);
        ja_opi(A_, JA_ADD, 1, JR_SP, JR_SP, 8);
        rx_slot_st(x, W_LINK, R_T1);
    } else {
        rx_slot_st(x, W_LINK, 30);
    }
    rx_slot_st(x, W_ARG, R_T0);
    rx_arg_state(x);
    ja_movi(A_, rx_arg[2], 3);
    ja_call_helper(A_, JH_RX_GROW);
    ja_cmpi(A_, 1, JR_RET, 0);
    ja_jcc(A_, JCC_NE, x->ret_mem);
    rx_state_back(x);
    rx_reload(x);
    rx_slot_ld(x, W_ARG, R_T0);
    if (JJ_X64) {
        rx_slot_ld(x, W_LINK, R_T1);
        ja_opi(A_, JA_SUB, 1, JR_SP, JR_SP, 8);
        ja_st(A_, JSZ_64, R_T1, JR_SP, 0);
    } else {
        rx_slot_ld(x, W_LINK, 30);
    }
    ja_jmp(A_, label);
}

static void rx_call_sub(RX *x, uint32_t *label, uint32_t arg)
{
    if (*label == JN_NONE)
        *label = ja_label(A_);
    ja_movi(A_, R_T0, arg);
    ja_call_label(A_, *label);
}

/* A resume point at `pc` with the current position. */
static void rx_push(RX *x, int pc, int type)
{
    if (x->A.link && type == FR_SPLIT) {
        rx_call_sub(x, &x->sub_push, (uint32_t)x->lidx[pc]);
        return;
    }
    rx_room(x, 3);
    ja_movi(A_, R_T0, (uint64_t)x->lidx[pc]);
    ja_st(A_, JSZ_64, R_T0, R_SP, 0);
    ja_st(A_, JSZ_64, R_CP, R_SP, 8);
    ja_ld(A_, JSZ_64, R_T1, R_S, (int32_t)offsetof(REExecContext, stack_buf));
    ja_op(A_, JA_SUB, 1, R_T1, R_BP, R_T1);
    if (type)
        ja_opi(A_, JA_OR, 1, R_T1, R_T1, type);
    ja_st(A_, JSZ_64, R_T1, R_SP, 16);
    ja_opi(A_, JA_ADD, 1, R_SP, R_SP, 24);
    ja_mov(A_, R_BP, R_SP);
}

/* A run from the position in W_A to the current one, which gives back a character each time what follows at `pc` fails. */
static void rx_push_run(RX *x, int pc)
{
    rx_room(x, 4);
    rx_slot_ld(x, W_A, R_T0);
    ja_st(A_, JSZ_64, R_T0, R_SP, 0);
    ja_movi(A_, R_T0, (uint64_t)x->lidx[pc]);
    ja_st(A_, JSZ_64, R_T0, R_SP, 8);
    ja_st(A_, JSZ_64, R_CP, R_SP, 16);
    ja_ld(A_, JSZ_64, R_T1, R_S, (int32_t)offsetof(REExecContext, stack_buf));
    ja_op(A_, JA_SUB, 1, R_T1, R_BP, R_T1);
    ja_opi(A_, JA_OR, 1, R_T1, R_T1, FR_RUN);
    ja_st(A_, JSZ_64, R_T1, R_SP, 24);
    ja_opi(A_, JA_ADD, 1, R_SP, R_SP, 32);
    ja_mov(A_, R_BP, R_SP);
}

/* Note the value of capture `idx` for undoing. */
static void rx_save_old(RX *x, uint32_t idx)
{
    if (x->A.link) {
        rx_call_sub(x, &x->sub_save, idx);
        return;
    }
    rx_room(x, 2);
    ja_movi(A_, R_T0, idx);
    ja_st(A_, JSZ_64, R_T0, R_SP, 0);
    ja_ld(A_, JSZ_64, R_T1, R_CAP, (int32_t)(8 * idx));
    ja_st(A_, JSZ_64, R_T1, R_SP, 8);
    ja_opi(A_, JA_ADD, 1, R_SP, R_SP, 16);
}

/* The same unless it was noted since the last resume point. */
static void rx_save_old_once(RX *x, uint32_t idx)
{
    uint32_t top = ja_label(A_), missing = ja_label(A_), done = ja_label(A_);

    ja_mov(A_, R_T0, R_SP);
    ja_bind(A_, top);
    ja_cmp(A_, 1, R_T0, R_BP);
    ja_jcc(A_, JCC_BE, missing);
    ja_ld(A_, JSZ_64, R_T1, R_T0, -16);
    ja_opi(A_, JA_SUB, 1, R_T0, R_T0, 16);
    ja_cmpi(A_, 1, R_T1, (int32_t)idx);
    ja_jcc(A_, JCC_EQ, done);
    ja_jmp(A_, top);
    ja_bind(A_, missing);
    rx_save_old(x, idx);
    ja_bind(A_, done);
}

/* ---- sets of characters ---- */

/* The set also accepts the characters from lo to hi, of which some are above 255. */
static void rx_set_add(RxSet *s, uint32_t lo, uint32_t hi)
{
    if (s->above != AB_NONE && s->above != AB_IV)
        return;
    if (s->niv == RX_NIV) {
        s->above = AB_CALL;
        return;
    }
    s->above = AB_IV;
    s->iv[s->niv][0] = (int)(lo < 256 ? 256 : lo);
    s->iv[s->niv++][1] = (int)(hi > 0x10ffff ? 0x10ffff : hi);
}

/* The set as a map: for every 64 characters the number of a word, whose bits are those characters. Leaves the set as it is when there are too
   many different words. */
static void rx_set_map(RX *x, RxSet *s, uint32_t (*iv)[2], int n)
{
    uint32_t top = 0, nidx, nw = 0, size, i, k, c, hi;
    uint64_t *bits, *word;
    uint8_t *m;

    for (i = 0; i < (uint32_t)n; i++) {
        if (iv[i][0] >= RX_MAPTOP) {
            s->more = 1;
            continue;
        }
        hi = iv[i][1];
        if (hi >= RX_MAPTOP) {
            s->more = 1;
            hi = RX_MAPTOP - 1;
        }
        if (hi >= top)
            top = hi + 1;
    }
    nidx = (top + 63) / 64;
    if (x->bits == NULL) {
        x->bits = jj_alloc_raw(x->a, RX_MAPTOP / 8);
        x->mapbuf = jj_alloc_raw(x->a, RX_MAPTOP / 64 + 256 * 8);
    }
    bits = x->bits;
    m = x->mapbuf;
    if (bits == NULL || m == NULL || top == 0)
        return;
    memset(bits, 0, (size_t)nidx * 8);
    memset(m, 0, (size_t)nidx + 8);
    for (i = 0; i < (uint32_t)n; i++)
        for (c = iv[i][0]; c <= iv[i][1] && c < top;)
            if ((c & 63) == 0 && c + 63 <= iv[i][1]) {
                bits[c >> 6] = ~(uint64_t)0;
                c += 64;
            } else {
                bits[c >> 6] |= (uint64_t)1 << (c & 63);
                c++;
            }
    size = (nidx + 7) & ~7u;
    word = (uint64_t *)(void *)(m + size);
    for (i = 0; i < nidx; i++) {
        for (k = nw; k > 0 && word[k - 1] != bits[i]; k--)
            ;
        if (k == 0) {
            if (nw == 256)
                return;
            word[nw++] = bits[i];
            k = nw;
        }
        m[i] = (uint8_t)(k - 1);
    }
    s->above = AB_MAP;
    s->top = nidx * 64;
    size += nw * 8;
    for (i = 0; i < x->maps.n; i += 2)
        if (x->maps.v[i + 1] == size && !memcmp(x->data.v + x->maps.v[i], m, size)) {
            s->map = x->maps.v[i];
            return;
        }
    s->map = rx_data(x, m, size, 8);
    if (!jj_push(x->a, &x->maps, s->map) || !jj_push(x->a, &x->maps, size))
        x->failed = 1;
}

static void rx_set_of(RX *x, int apc, RxSet *s)
{
    const uint8_t *p = x->code + apc;
    uint32_t c;

    uint32_t lo, hi;
    int n, i;

    memset(s, 0, sizeof(*s));
    s->apc = apc;
    s->exact = 1;
    s->above = AB_NONE;
    switch (p[0]) {
    case REOP_any:
        memset(s->has, 1, sizeof(s->has));
        s->above = AB_ALL;
        return;
    case REOP_char: case REOP_char32:
        s->val = p[0] == REOP_char ? get_u16(p + 1) : get_u32(p + 1);
        if (s->val >= 256)
            s->above = AB_VAL;
        else
            s->has[s->val] = 1;
        return;
    case REOP_range: case REOP_range32:
        /* in order, with both ends inside; 0xffff as the end of 16-bit limits stands for everything above too */
        n = get_u16(p + 1);
        for (i = 0; i < n; i++) {
            if (p[0] == REOP_range) {
                lo = get_u16(p + 3 + i * 4);
                hi = get_u16(p + 5 + i * 4);
                if (hi == 0xffff)
                    hi = 0x10ffff;
            } else {
                lo = get_u32(p + 3 + i * 8);
                hi = get_u32(p + 7 + i * 8);
            }
            if (lo < 256)
                memset(s->has + lo, 1, (hi < 255 ? hi : 255) - lo + 1);
            if (hi < 256)
                continue;
            if (lo <= 256 && hi >= (x->pair ? 0x10ffff : 0xffff))
                s->above = AB_ALL;
            else
                rx_set_add(s, lo, hi);
        }
        if (s->above == AB_CALL && x->w == 16) {
            uint32_t (*iv)[2] = jj_alloc_raw(x->a, ((size_t)n + 1) * sizeof(*iv));

            if (iv != NULL)
                rx_set_map(x, s, iv, rx_ranges(p, iv, n));
        }
        return;
    default:
        for (c = 0; c < 256; c++)
            s->has[c] = (uint8_t)rx_atom_has(p, x->uni, c);
        s->above = p[0] == REOP_dot ? AB_DOT : AB_CALL;
        return;
    }
}

/* Intervals of accepted characters below 256, or of the refused ones; at most `max`, else -1. */
static int rx_intervals(const RxSet *s, int want, int max, int (*iv)[2])
{
    int c, n = 0;

    for (c = 0; c < 256; c++) {
        if (s->has[c] != want)
            continue;
        if (n == max)
            return -1;
        iv[n][0] = c;
        while (c < 255 && s->has[c + 1] == want)
            c++;
        iv[n++][1] = c;
    }
    return n;
}

/* The place of the set's table in the data, or -1 when compares do. */
static int32_t rx_set_table(RX *x, const RxSet *s)
{
    int iv[3][2];

    if (rx_intervals(s, 1, 2, iv) >= 0 || rx_intervals(s, 0, 2, iv) >= 0)
        return -1;
    return (int32_t)rx_data(x, s->has, 256, 1);
}

static void rx_in_interval(RX *x, const int *iv, int inside, uint32_t to)
{
    if (iv[0] == iv[1]) {
        ja_cmpi(A_, 0, R_C, iv[0]);
        ja_jcc(A_, inside ? JCC_EQ : JCC_NE, to);
    } else if (iv[0] == 0) {
        ja_cmpi(A_, 0, R_C, iv[1]);
        ja_jcc(A_, inside ? JCC_BE : JCC_A, to);
    } else {
        ja_opi(A_, JA_SUB, 0, R_T0, R_C, iv[0]);
        ja_cmpi(A_, 0, R_T0, iv[1] - iv[0]);
        ja_jcc(A_, inside ? JCC_BE : JCC_A, to);
    }
}

/* Go to `fail` unless the unit in R_C is in the set. R_T2 holds the address of the table, if there is one. */
static void rx_test(RX *x, const RxSet *s, int32_t tab, uint32_t fail)
{
    uint32_t ok = ja_label(A_);
    int iv[2][2], n, i;

    if (x->w == 16) {
        if (s->above == AB_VAL) {
            ja_cmpi(A_, 0, R_C, (int32_t)s->val);
            ja_jcc(A_, JCC_NE, fail);
            ja_bind(A_, ok);
            return;
        }
        if (s->above == AB_DOT) {
            ja_opi(A_, JA_SUB, 0, R_T0, R_C, CP_LS);
            ja_cmpi(A_, 0, R_T0, CP_PS - CP_LS);
            ja_jcc(A_, JCC_BE, fail);
        }
        if (s->above == AB_IV) {
            uint32_t low = ja_label(A_);
            int none = rx_intervals(s, 1, 1, iv) == 0;

            if (!none) {
                ja_cmpi(A_, 0, R_C, 256);
                ja_jcc(A_, JCC_B, low);
            }
            for (i = 0; i < s->niv; i++)
                rx_in_interval(x, s->iv[i], i < s->niv - 1, i < s->niv - 1 ? ok : fail);
            if (none) {
                ja_bind(A_, low);
                ja_bind(A_, ok);
                return;
            }
            ja_jmp(A_, ok);
            ja_bind(A_, low);
            goto below;
        }
        if (s->above == AB_MAP) {
            uint32_t low = ja_label(A_), out = fail;

            ja_cmpi(A_, 0, R_C, 256);
            ja_jcc(A_, JCC_B, low);
            if (s->top <= (x->pair ? 0x10ffffu : 0xffffu)) {
                if (s->more && s->apc < 0)
                    out = ok;
                else if (s->more)
                    out = rx_cold(x, CO_ATOM, fail, (uint32_t)s->apc, tab);
                ja_cmpi(A_, 0, R_C, (int32_t)s->top);
                ja_jcc(A_, JCC_AE, out);
            }
            ja_opi(A_, JA_SHR, 0, R_T1, R_C, 6);
            ja_opi(A_, JA_ADD, 1, R_T0, R_DATA, (int32_t)s->map);
            ja_ldx(A_, JSZ_8, R_T1, R_T0, R_T1);
            ja_opi(A_, JA_ADD, 1, R_T0, R_DATA, (int32_t)(s->map + ((s->top / 64 + 7) & ~7u)));
            ja_ldx(A_, JSZ_64, R_T1, R_T0, R_T1);
            ja_op(A_, JA_SHR, 1, R_T1, R_T1, R_C);
            ja_tsti(A_, R_T1, 1);
            ja_jcc(A_, JCC_EQ, fail);
            if (s->more && s->apc >= 0 && out != fail)
                ja_bind(A_, out + 1);
            ja_jmp(A_, ok);
            ja_bind(A_, low);
            goto below;
        }
        ja_cmpi(A_, 0, R_C, 256);
        if (s->above == AB_CALL) {
            uint32_t l = rx_cold(x, CO_ATOM, fail, (uint32_t)s->apc, tab);

            ja_jcc(A_, JCC_AE, l);
            ok = l + 1;
        } else {
            ja_jcc(A_, JCC_AE, s->above == AB_NONE ? fail : ok);
        }
    }
below:
    if (tab >= 0) {
        ja_ldx(A_, JSZ_8, R_T0, R_T2, R_C);
        ja_cmpi(A_, 0, R_T0, 0);
        ja_jcc(A_, JCC_EQ, fail);
    } else if ((n = rx_intervals(s, 0, 2, iv)) >= 0) {
        for (i = 0; i < n; i++)
            rx_in_interval(x, iv[i], 1, fail);
    } else {
        n = rx_intervals(s, 1, 2, iv);
        for (i = 0; i < n; i++)
            rx_in_interval(x, iv[i], i < n - 1, i < n - 1 ? ok : fail);
    }
    ja_bind(A_, ok);
}

static void rx_table_addr(RX *x, int32_t tab)
{
    if (tab >= 0)
        ja_opi(A_, JA_ADD, 1, R_T2, R_DATA, tab);
}

static void rx_load_unit(RX *x, int d, int base, int32_t off) { ja_ld(A_, x->w == 8 ? JSZ_8 : JSZ_16, d, base, off); }

/* Unicode mode: the character at R_CP, which is not the end, in R_C; go over it if `adv`. */
static void rx_code_point(RX *x, int adv)
{
    uint32_t one = ja_label(A_);

    rx_load_unit(x, R_C, R_CP, 0);
    ja_opi(A_, JA_SUB, 0, R_T0, R_C, 0xd800);
    ja_cmpi(A_, 0, R_T0, 0x400);
    ja_jcc(A_, JCC_AE, one);
    ja_opi(A_, JA_ADD, 1, R_T1, R_CP, 2);
    ja_cmp(A_, 1, R_T1, R_END);
    ja_jcc(A_, JCC_AE, one);
    rx_load_unit(x, R_T1, R_CP, 2);
    ja_opi(A_, JA_SUB, 0, R_T1, R_T1, 0xdc00);
    ja_cmpi(A_, 0, R_T1, 0x400);
    ja_jcc(A_, JCC_AE, one);
    ja_opi(A_, JA_SHL, 0, R_T0, R_T0, 10);
    ja_op(A_, JA_ADD, 0, R_C, R_T0, R_T1);
    ja_opi(A_, JA_ADD, 0, R_C, R_C, 0x10000);
    if (adv)
        ja_opi(A_, JA_ADD, 1, R_CP, R_CP, 2);
    ja_bind(A_, one);
    if (adv)
        ja_opi(A_, JA_ADD, 1, R_CP, R_CP, 2);
}

/* Unicode mode: R_CP was just put back by a unit. Put it back by another when it is inside of a character that starts at or after the address
   at `off` from `base`. Changes R_T1. */
static void rx_whole(RX *x, int base, int32_t off)
{
    uint32_t whole = ja_label(A_);

    if (!x->pair)
        return;
    rx_load_unit(x, R_T1, R_CP, 0);
    ja_opi(A_, JA_SUB, 0, R_T1, R_T1, 0xdc00);
    ja_cmpi(A_, 0, R_T1, 0x400);
    ja_jcc(A_, JCC_AE, whole);
    ja_ld(A_, JSZ_64, R_T1, base, off);
    ja_cmp(A_, 1, R_CP, R_T1);
    ja_jcc(A_, JCC_BE, whole);
    rx_load_unit(x, R_T1, R_CP, -2);
    ja_opi(A_, JA_SUB, 0, R_T1, R_T1, 0xd800);
    ja_cmpi(A_, 0, R_T1, 0x400);
    ja_jcc(A_, JCC_AE, whole);
    ja_opi(A_, JA_SUB, 1, R_CP, R_CP, 2);
    ja_bind(A_, whole);
}

/* Unicode mode: as many characters as match, at most `max` unless that is 0. Then W_B is their number, and W_A the position after `min`. */
static void rx_loop_pairs(RX *x, int apc, uint32_t min, uint32_t max)
{
    uint32_t top = ja_label(A_), done = ja_label(A_), back = ja_label(A_);
    int any = x->code[apc] == REOP_any;
    int32_t tab = -1;
    RxSet s;

    if (!any) {
        rx_set_of(x, apc, &s);
        tab = rx_set_table(x, &s);
        rx_table_addr(x, tab);
    }
    if (max) {
        ja_movi(A_, R_T0, 0);
        rx_slot_st(x, W_B, R_T0);
    }
    ja_bind(A_, top);
    if (max) {
        rx_slot_ld(x, W_B, R_T0);
        ja_cmpi(A_, 0, R_T0, (int32_t)max);
        ja_jcc(A_, JCC_AE, done);
    }
    ja_cmp(A_, 1, R_CP, R_END);
    ja_jcc(A_, JCC_AE, done);
    rx_slot_st(x, W_OLD, R_CP);
    rx_code_point(x, 1);
    if (!any)
        rx_test(x, &s, tab, back);
    if (max) {
        rx_slot_ld(x, W_B, R_T0);
        ja_opi(A_, JA_ADD, 1, R_T0, R_T0, 1);
        rx_slot_st(x, W_B, R_T0);
        ja_cmpi(A_, 0, R_T0, (int32_t)min);
        ja_jcc(A_, JCC_NE, top);
        rx_slot_st(x, W_A, R_CP);
    }
    ja_jmp(A_, top);
    ja_bind(A_, back);
    rx_slot_ld(x, W_OLD, R_CP);
    ja_bind(A_, done);
}

/* One character. */
static void rx_char(RX *x, int apc)
{
    RxSet s;

    ja_cmp(A_, 1, R_CP, R_END);
    ja_jcc(A_, JCC_AE, x->no_match);
    if (x->pair) {
        /* a failure takes the position from the stack */
        if (x->code[apc] == REOP_any) {
            rx_code_point(x, 1);
        } else {
            int32_t tab;

            rx_set_of(x, apc, &s);
            tab = rx_set_table(x, &s);
            rx_table_addr(x, tab);
            rx_code_point(x, 1);
            rx_test(x, &s, tab, x->no_match);
        }
        return;
    }
    if (x->code[apc] != REOP_any) {
        int32_t tab;

        rx_set_of(x, apc, &s);
        tab = rx_set_table(x, &s);
        rx_table_addr(x, tab);
        rx_load_unit(x, R_C, R_CP, 0);
        rx_test(x, &s, tab, x->no_match);
    }
    ja_opi(A_, JA_ADD, 1, R_CP, R_CP, x->u);
}

/* As many characters as match, up to the subject's end or the position in W_B. */
static void rx_loop_chars(RX *x, int apc, int limited)
{
    uint32_t top = ja_label(A_), done = ja_label(A_);
    RxSet s;
    int32_t tab;

    if (x->code[apc] == REOP_any) {
        if (limited)
            rx_slot_ld(x, W_B, R_CP);
        else
            ja_mov(A_, R_CP, R_END);
        return;
    }
    if (x->pair) {
        rx_loop_pairs(x, apc, 0, 0);
        return;
    }
    rx_set_of(x, apc, &s);
    tab = rx_set_table(x, &s);
    rx_table_addr(x, tab);
    ja_bind(A_, top);
    if (limited) {
        rx_slot_ld(x, W_B, R_T1);
        ja_cmp(A_, 1, R_CP, R_T1);
    } else {
        ja_cmp(A_, 1, R_CP, R_END);
    }
    ja_jcc(A_, JCC_AE, done);
    rx_load_unit(x, R_C, R_CP, 0);
    rx_test(x, &s, tab, done);
    ja_opi(A_, JA_ADD, 1, R_CP, R_CP, x->u);
    ja_jmp(A_, top);
    ja_bind(A_, done);
}

static void rx_run(RX *x, int apc, int exitpc)
{
    if (rx_no_give_back(x, apc, exitpc)) {
        rx_loop_chars(x, apc, 0);
    } else {
        uint32_t none = ja_label(A_);

        rx_slot_st(x, W_A, R_CP);
        rx_loop_chars(x, apc, 0);
        rx_slot_ld(x, W_A, R_T0);
        ja_cmp(A_, 1, R_CP, R_T0);
        ja_jcc(A_, JCC_BE, none);
        rx_push_run(x, exitpc);
        ja_bind(A_, none);
    }
    rx_poll(x);
    ja_jmp(A_, x->lab[exitpc]);
}

static void rx_count(RX *x, int apc, uint32_t min, uint32_t max, int exitpc)
{
    uint32_t fits = ja_label(A_), none = ja_label(A_);

    if (x->pair) {
        rx_loop_pairs(x, apc, min, max);
        rx_slot_ld(x, W_B, R_T0);
        ja_cmpi(A_, 0, R_T0, (int32_t)min);
        ja_jcc(A_, JCC_B, x->no_match);
        if (min < max && !rx_no_give_back(x, apc, exitpc)) {
            rx_slot_ld(x, W_A, R_T0);
            ja_cmp(A_, 1, R_CP, R_T0);
            ja_jcc(A_, JCC_EQ, none);
            rx_push_run(x, exitpc);
        }
        ja_bind(A_, none);
        if (max > 64)
            rx_poll(x);
        return;
    }
    /* the first position a character is given back at, and the last one that may be reached */
    ja_opi(A_, JA_ADD, 1, R_T0, R_CP, (int32_t)min * x->u);
    rx_slot_st(x, W_A, R_T0);
    ja_opi(A_, JA_ADD, 1, R_T0, R_CP, (int32_t)max * x->u);
    ja_cmp(A_, 1, R_T0, R_END);
    ja_jcc(A_, JCC_BE, fits);
    ja_mov(A_, R_T0, R_END);
    ja_bind(A_, fits);
    rx_slot_st(x, W_B, R_T0);
    rx_loop_chars(x, apc, 1);
    rx_slot_ld(x, W_A, R_T0);
    ja_cmp(A_, 1, R_CP, R_T0);
    ja_jcc(A_, JCC_B, x->no_match);
    if (min < max && !rx_no_give_back(x, apc, exitpc)) {
        ja_jcc(A_, JCC_EQ, none);
        rx_push_run(x, exitpc);
    }
    ja_bind(A_, none);
    if (max > 64)
        rx_poll(x);
}

/* ---- looking ahead ---- */

/* Before a choice: go to `other` when the next character cannot start the branch at `next`. 1: a character that passes cannot start the
   other branch, so no resume point is needed. */
static int rx_first_test(RX *x, int pc, int next, int other)
{
    uint32_t iv[RX_NFIRST][2], ov[RX_NFIRST][2], c;
    RxSet s;
    int32_t tab;
    int n = 0, m = 0, i;

    /* both further on, so that every jump back still polls */
    if (other <= pc || next <= pc || !rx_first_set(x, next, iv, &n, 0) || n == 0)
        return 0;
    memset(&s, 0, sizeof(s));
    s.above = AB_NONE;
    s.exact = 1;
    for (i = 0; i < n; i++) {
        for (c = iv[i][0]; c < 256 && c <= iv[i][1]; c++)
            s.has[c] = 1;
        if (iv[i][1] >= 256)
            rx_set_add(&s, iv[i][0], iv[i][1]);
    }
    if (s.above == AB_CALL && x->w == 16) {
        s.apc = -1;
        rx_set_map(x, &s, iv, n);
        s.exact = s.above == AB_MAP && (!s.more || !x->pair);
        if (s.above == AB_CALL)
            s.above = AB_ALL;           /* let them all pass; the branch itself looks closer */
    }
    tab = rx_set_table(x, &s);
    ja_cmp(A_, 1, R_CP, R_END);
    ja_jcc(A_, JCC_AE, x->lab[other]);
    rx_table_addr(x, tab);
    if (x->pair)
        rx_code_point(x, 0);
    else
        rx_load_unit(x, R_C, R_CP, 0);
    rx_test(x, &s, tab, x->lab[other]);
    return s.exact && rx_first_set(x, other, ov, &m, 0) && rx_disjoint(iv, n, ov, m);
}

typedef struct RxAlts {
    int n, depth, minlen;
    uint32_t lo, span;
    int known[RX_NALT];                 /* leading characters that are known */
    int start[RX_NALT][RX_ALTDEPTH];    /* the atom at each */
} RxAlts;

static void rx_alt_walk(RX *x, RxAlts *t, int k, int q)
{
    const uint8_t *code = x->code;
    int steps, to, end, op;
    uint32_t mn, mx, i;

    t->known[k] = 0;
    for (steps = 0; steps < 64 && q >= 0 && q < x->len && t->known[k] < RX_ALTDEPTH; steps++) {
        op = code[q];
        if ((end = rx_counted(code, x->len, q, &mn, &mx)) != 0) {
            op = code[q + 6];
            if (op != REOP_char && op != REOP_char32 && op != REOP_range && op != REOP_range32)
                return;
            for (i = 0; i < mn && t->known[k] < RX_ALTDEPTH; i++)
                t->start[k][t->known[k]++] = q + 6;
            if (mn != mx)
                return;
            q = end;
            continue;
        }
        switch (op) {
        case REOP_save_start: case REOP_save_end: case REOP_save_reset: q += rx_insn_len(code, q); break;
        case REOP_goto:
            to = q + 5 + (int32_t)get_u32(code + q + 1);
            if (to <= q)
                return;
            q = to;
            break;
        case REOP_char: case REOP_char32: case REOP_range: case REOP_range32:
            t->start[k][t->known[k]++] = q;
            q += rx_insn_len(code, q);
            break;
        default: return;
        }
    }
}

static int rx_alt_collect(RX *x, RxAlts *t, int q, int depth)
{
    const uint8_t *code = x->code;
    int a, e, to, from = q;

    while (q < x->len && (code[q] == REOP_save_start || code[q] == REOP_save_reset))
        q += rx_insn_len(code, q);
    if (q < x->len && (code[q] == REOP_split_goto_first || code[q] == REOP_split_next_first) && !rx_run_of(code, q, &a, &e)) {
        to = q + 5 + (int32_t)get_u32(code + q + 1);
        if (to > q && depth < 40)
            return rx_alt_collect(x, t, q + 5, depth + 1) && rx_alt_collect(x, t, to, depth + 1);
    }
    if (t->n >= RX_NALT)
        return 0;
    rx_alt_walk(x, t, t->n, from);
    return t->known[t->n++] > 0;        /* one that can start with anything leaves nothing to test */
}

/* At the start of an attempt: each alternative has a bit, a table per position says which ones accept a character there, and an attempt
   whose masks have no bit in common goes to `other`. 0: of no use here, and nothing was written. */
static int rx_alt_test(RX *x, int q, int other)
{
    RxAlts *t = jj_alloc(x->a, sizeof(*t));
    uint32_t iv[RX_NFIRST][2], hi = 0, all, c, m, tab, end;
    int i, k, d, n, u = x->u;           /* u: bytes of a character */

    if (t == NULL || !rx_alt_collect(x, t, q, 0) || t->n < 2)
        return 0;
    t->lo = 0xffffffffu;
    t->minlen = RX_ALTDEPTH;
    for (k = 0; k < t->n; k++) {
        if (t->known[k] < t->minlen)
            t->minlen = t->known[k];
        if (t->known[k] > t->depth)
            t->depth = t->known[k];
        for (d = 0; d < t->known[k]; d++) {
            n = 0;
            if (!rx_first_set(x, t->start[k][d], iv, &n, 0) || n == 0)
                return 0;
            for (i = 0; i < n; i++) {
                if (iv[i][0] < t->lo)
                    t->lo = iv[i][0];
                if (iv[i][1] > hi)
                    hi = iv[i][1];
            }
        }
    }
    if (t->depth < 2 || hi - t->lo >= RX_ALTSPAN)
        return 0;
    t->span = hi - t->lo + 1;
    if (x->pair && t->lo >= 0x10000)
        u = 4;
    else if (x->pair && hi >= 0xd800)
        return 0;                       /* characters of both sizes, or halves */
    all = t->n == 32 ? 0xffffffffu : (1u << t->n) - 1;
    tab = rx_data(x, NULL, (uint32_t)t->depth * (t->span + 1) * 4, 4);
    if (x->failed)
        return 0;
    for (d = 0; d < t->depth; d++)
        for (c = 0; c <= t->span; c++) {
            m = 0;
            for (k = 0; k < t->n; k++) {
                if (d >= t->known[k]) {
                    m |= 1u << k;
                    continue;
                }
                n = 0;
                if (c == t->span || !rx_first_set(x, t->start[k][d], iv, &n, 0))
                    continue;
                for (i = 0; i < n; i++)
                    if (t->lo + c >= iv[i][0] && t->lo + c <= iv[i][1])
                        m |= 1u << k;
            }
            memcpy(x->data.v + tab + ((uint32_t)d * (t->span + 1) + c) * 4, &m, 4);
        }
    end = ja_label(A_);
    ja_op(A_, JA_SUB, 1, R_T0, R_END, R_CP);
    ja_cmpi(A_, 1, R_T0, t->minlen * u);
    ja_jcc(A_, JCC_LT, x->lab[other]);
    for (d = 0; d < t->depth; d++) {
        uint32_t in = ja_label(A_);

        if (d >= t->minlen) {
            /* the subject may end here: only alternatives that are over stay possible */
            uint32_t more = ja_label(A_);

            for (m = 0, k = 0; k < t->n; k++)
                if (d >= t->known[k])
                    m |= 1u << k;
            ja_opi(A_, JA_ADD, 1, R_T0, R_CP, d * u + u - x->u);
            ja_cmp(A_, 1, R_T0, R_END);
            ja_jcc(A_, JCC_B, more);
            ja_opi(A_, JA_AND, 0, R_T2, R_T2, (int32_t)m);
            ja_jmp(A_, end);
            ja_bind(A_, more);
        }
        rx_load_unit(x, R_C, R_CP, d * u);
        if (u == 4) {
            uint32_t out = ja_label(A_);

            ja_opi(A_, JA_SUB, 0, R_C, R_C, 0xd800);
            ja_cmpi(A_, 0, R_C, 0x400);
            ja_jcc(A_, JCC_AE, out);
            rx_load_unit(x, R_T1, R_CP, d * u + 2);
            ja_opi(A_, JA_SUB, 0, R_T1, R_T1, 0xdc00);
            ja_cmpi(A_, 0, R_T1, 0x400);
            ja_jcc(A_, JCC_AE, out);
            ja_opi(A_, JA_SHL, 0, R_C, R_C, 10);
            ja_op(A_, JA_ADD, 0, R_C, R_C, R_T1);
            ja_opi(A_, JA_SUB, 0, R_C, R_C, (int32_t)(t->lo - 0x10000));
            ja_cmpi(A_, 0, R_C, (int32_t)t->span);
            ja_jcc(A_, JCC_B, in);
            ja_bind(A_, out);
        } else {
            ja_opi(A_, JA_SUB, 0, R_C, R_C, (int32_t)t->lo);
            ja_cmpi(A_, 0, R_C, (int32_t)t->span);
            ja_jcc(A_, JCC_B, in);
        }
        ja_movi(A_, R_C, t->span);
        ja_bind(A_, in);
        ja_opi(A_, JA_ADD, 1, R_T1, R_DATA, (int32_t)(tab + (uint32_t)d * (t->span + 1) * 4));
        ja_ldx(A_, JSZ_32, R_T0, R_T1, R_C);
        if (d == 0) {
            ja_mov32(A_, R_T2, R_T0);
            ja_cmpi(A_, 0, R_T2, 0);
            ja_jcc(A_, JCC_EQ, x->lab[other]);
        } else {
            ja_op(A_, JA_AND, 0, R_T2, R_T2, R_T0);
        }
    }
    ja_bind(A_, end);
    ja_opi(A_, JA_AND, 0, R_T2, R_T2, (int32_t)all);
    ja_cmpi(A_, 0, R_T2, 0);
    ja_jcc(A_, JCC_EQ, x->lab[other]);
    return 1;
}

/* ---- the function ---- */

/* The bytecode's copy in the data, `off` bytes in, as an argument. */
static void rx_arg_code(RX *x, int arg, int off) { ja_opi(A_, JA_ADD, 1, rx_arg[arg], R_DATA, (int32_t)x->bytecode_at + off); }

static void rx_arg_state(RX *x)
{
    rx_slot_st(x, W_SP, R_SP);
    rx_slot_st(x, W_BP, R_BP);
    ja_opi(A_, JA_ADD, 1, rx_arg[1], JR_SP, 0);
    ja_mov(A_, rx_arg[0], R_S);
}

static void rx_state_back(RX *x)
{
    rx_slot_ld(x, W_SP, R_SP);
    rx_slot_ld(x, W_BP, R_BP);
}

/* 1 or 0 in R_T0: is the unit in R_C part of a word? */
static void rx_is_word(RX *x, int ci)
{
    uint32_t low = ja_label(A_), done = ja_label(A_);

    if (x->w == 16) {
        ja_cmpi(A_, 0, R_C, 256);
        ja_jcc(A_, JCC_B, low);
        ja_movi(A_, R_T0, 0);
        if (ci) {
            uint32_t yes = ja_label(A_);

            ja_cmpi(A_, 0, R_C, 0x017f);
            ja_jcc(A_, JCC_EQ, yes);
            ja_cmpi(A_, 0, R_C, 0x212a);
            ja_jcc(A_, JCC_NE, done);
            ja_bind(A_, yes);
            ja_movi(A_, R_T0, 1);
        }
        ja_jmp(A_, done);
        ja_bind(A_, low);
    }
    ja_opi(A_, JA_ADD, 1, R_T1, R_DATA, x->word_tab);
    ja_ldx(A_, JSZ_8, R_T0, R_T1, R_C);
    ja_bind(A_, done);
}

static void rx_word_boundary(RX *x, int op)
{
    int ci = op == REOP_word_boundary_i || op == REOP_not_word_boundary_i;
    int want = op == REOP_word_boundary || op == REOP_word_boundary_i;
    uint32_t start = ja_label(A_), end = ja_label(A_);

    if (x->word_tab < 0) {
        uint8_t t[256];
        int c;

        for (c = 0; c < 256; c++)
            t[c] = lre_is_word_byte((uint8_t)c) != 0;
        x->word_tab = (int32_t)rx_data(x, t, 256, 1);
    }
    ja_movi(A_, R_T0, 0);
    ja_ld(A_, JSZ_64, R_T1, R_S, (int32_t)offsetof(REExecContext, cbuf));
    ja_cmp(A_, 1, R_CP, R_T1);
    ja_jcc(A_, JCC_EQ, start);
    rx_load_unit(x, R_C, R_CP, -x->u);
    rx_is_word(x, ci);
    ja_bind(A_, start);
    ja_mov32(A_, R_T2, R_T0);
    ja_movi(A_, R_T0, 0);
    ja_cmp(A_, 1, R_CP, R_END);
    ja_jcc(A_, JCC_AE, end);
    rx_load_unit(x, R_C, R_CP, 0);
    rx_is_word(x, ci);
    ja_bind(A_, end);
    ja_cmp(A_, 0, R_T0, R_T2);
    ja_jcc(A_, want ? JCC_EQ : JCC_NE, x->no_match);
}

static void rx_line(RX *x, int op)
{
    uint32_t ok = ja_label(A_);
    int start = op == REOP_line_start || op == REOP_line_start_m;

    if (start)
        ja_ld(A_, JSZ_64, R_T1, R_S, (int32_t)offsetof(REExecContext, cbuf));
    ja_cmp(A_, 1, R_CP, start ? R_T1 : R_END);
    if (op == REOP_line_start || op == REOP_line_end) {
        ja_jcc(A_, JCC_NE, x->no_match);
    } else {
        ja_jcc(A_, JCC_EQ, ok);
        rx_load_unit(x, R_C, R_CP, start ? -x->u : 0);
        ja_cmpi(A_, 0, R_C, '\n');
        ja_jcc(A_, JCC_EQ, ok);
        ja_cmpi(A_, 0, R_C, '\r');
        if (x->w == 16) {
            ja_jcc(A_, JCC_EQ, ok);
            ja_opi(A_, JA_SUB, 0, R_T0, R_C, CP_LS);
            ja_cmpi(A_, 0, R_T0, CP_PS - CP_LS);
            ja_jcc(A_, JCC_A, x->no_match);
        } else {
            ja_jcc(A_, JCC_NE, x->no_match);
        }
    }
    ja_bind(A_, ok);
}

/* Count down the counter `idx`; its new value is in R_C, and the flags compare it with `limit`. */
static int rx_word_node(RX *x, RxWords *ws, uint32_t c)
{
    RxWordNode n;

    n.c = c;
    n.kid = n.next = n.end = -1;
    n.min = RX_WORDLEN + 1;
    if (!jj_push(x->a, &ws->t, n))
        x->failed = 1;
    return (int)ws->t.n - 1;
}

/* The tree of the words; brothers are in the order of their characters. */
static void rx_word_tree(RX *x, RxWords *ws)
{
    uint32_t i, k;

    rx_word_node(x, ws, 0);
    for (i = 0; i < ws->w.n && !x->failed; i++) {
        const uint16_t *c = ws->c.v != NULL ? ws->c.v + ws->w.v[i].at : NULL;     /* NULL: all words are empty */
        int at = 0, len = (int)ws->w.v[i].len;

        for (k = 0; k < (uint32_t)len && (x->w == 16 || c[k] < 256); k++)
            ;
        if (k < (uint32_t)len)
            continue;                       /* the subject has no such character */
        for (k = 0; ; k++) {
            int q, last = -1;

            if (ws->t.v[at].min > len - (int)k)
                ws->t.v[at].min = len - (int)k;
            if (k == (uint32_t)len)
                break;
            for (q = ws->t.v[at].kid; q >= 0 && ws->t.v[q].c < c[k]; q = ws->t.v[q].next)
                last = q;
            if (q < 0 || ws->t.v[q].c != c[k]) {
                int nn = rx_word_node(x, ws, c[k]);

                if (x->failed)
                    return;
                ws->t.v[nn].next = q;
                if (last < 0)
                    ws->t.v[at].kid = nn;
                else
                    ws->t.v[last].next = nn;
                q = nn;
            }
            at = q;
        }
        if (ws->t.v[at].end < 0)
            ws->t.v[at].end = (int)i;       /* the same word again would fail as this one did */
    }
}

/* Where to go on when the subject has `n` of the words, those in `end`: with the first of them, and with the others in their order when that fails. */
static uint32_t rx_word_end(RX *x, RxWords *ws, const int *end, int n)
{
    RxWordEnd *w, v;
    int *o, i, k;

    if (n == 0)
        return x->no_match;
    o = jj_alloc(x->a, (uint32_t)n * sizeof(*o));
    v.len = jj_alloc(x->a, (uint32_t)n * sizeof(*v.len));
    if (o == NULL || v.len == NULL) {
        x->failed = 1;
        return x->no_match;
    }
    for (i = 0; i < n; i++) {
        for (k = i; k > 0 && o[k - 1] > end[i]; k--)
            o[k] = o[k - 1];
        o[k] = end[i];
    }
    for (i = 0; i < n; i++)
        v.len[i] = ws->w.v[o[i]].len;
    for (w = ws->ends.v, i = 0; i < (int)ws->ends.n; w++, i++)
        if (w->n == (uint32_t)n && memcmp(w->len, v.len, (uint32_t)n * sizeof(*v.len)) == 0)
            return w->label;
    v.n = (uint32_t)n;
    v.label = ja_label(A_);
    if (!jj_push(x->a, &ws->ends, v))
        x->failed = 1;
    return v.label;
}

static void rx_word_fork(RX *x, RxWords *ws, int q, int nkid, int depth, int avail, int *end, int n, uint32_t none);

/* At a node `depth` characters in; the subject has `avail` characters at least, and the words in `end` were found on the way. R_T2 is what is left
   of the subject, in bytes. */
static void rx_word_walk(RX *x, RxWords *ws, int at, int depth, int avail, int *end, int n)
{
    int u = x->u;

    while (!x->failed && !x->A.failed) {
        const RxWordNode *t = &ws->t.v[at];
        int kid = t->kid, q, k, need = RX_WORDLEN + 1, nkid = 0;
        uint32_t none;

        if (t->end >= 0)
            end[n++] = t->end;
        none = rx_word_end(x, ws, end, n);
        for (q = kid; q >= 0; q = ws->t.v[q].next, nkid++)
            if (ws->t.v[q].min + 1 < need)
                need = ws->t.v[q].min + 1;
        if (nkid == 0) {
            ja_jmp(A_, none);
            return;
        }
        if (depth + need > avail) {
            avail = depth + need;
            ja_cmpi(A_, 1, R_T2, avail * u);
            ja_jcc(A_, JCC_LT, none);
        }
        if (nkid == 1) {
            /* no choice up to the next end or fork: many characters at once */
            uint64_t v = 0;
            int most = 8 / u, size;

            for (k = 0, q = kid; ; q = ws->t.v[q].kid) {
                v |= (uint64_t)ws->t.v[q].c << 8 * u * k;
                at = q;
                k++;
                if (k == most || ws->t.v[q].end >= 0 || ws->t.v[q].kid < 0 || ws->t.v[ws->t.v[q].kid].next >= 0)
                    break;
            }
            for (q = 0; q < k; q += size, v = size * u == 8 ? 0 : v >> 8 * u * size) {
                for (size = most; size > k - q; size /= 2)
                    ;
                ja_ld(A_, size * u == 8 ? JSZ_64 : size * u == 4 ? JSZ_32 : size * u == 2 ? JSZ_16 : JSZ_8, R_C, R_CP, (depth + q) * u);
                if (size * u == 8) {
                    ja_movi(A_, R_T0, v);
                    ja_cmp(A_, 1, R_C, R_T0);
                } else {
                    ja_cmpi(A_, 0, R_C, (int32_t)(uint32_t)(size * u == 4 ? v : v & ((1u << 8 * u * size) - 1)));
                }
                ja_jcc(A_, JCC_NE, none);
            }
            depth += k;
            continue;
        }
        rx_load_unit(x, R_C, R_CP, depth * u);
        rx_word_fork(x, ws, kid, nkid, depth, avail, end, n, none);
        return;
    }
}

/* The next character is in R_C: which of these `nkid` nodes is it, from `q` on? */
static void rx_word_fork(RX *x, RxWords *ws, int q, int nkid, int depth, int avail, int *end, int n, uint32_t none)
{
    uint32_t lab[3];
    int k, m = q;

    if (nkid > 3) {
        uint32_t upper = ja_label(A_);

        for (k = 0; k < nkid / 2; k++)
            m = ws->t.v[m].next;
        ja_cmpi(A_, 0, R_C, (int32_t)ws->t.v[m].c);
        ja_jcc(A_, JCC_AE, upper);
        rx_word_fork(x, ws, q, nkid / 2, depth, avail, end, n, none);
        ja_bind(A_, upper);
        rx_word_fork(x, ws, m, nkid - nkid / 2, depth, avail, end, n, none);
        return;
    }
    for (k = 0; k < nkid; k++, m = ws->t.v[m].next) {
        ja_cmpi(A_, 0, R_C, (int32_t)ws->t.v[m].c);
        if (k + 1 < nkid)
            ja_jcc(A_, JCC_EQ, lab[k] = ja_label(A_));
        else
            ja_jcc(A_, JCC_NE, none);
    }
    for (k = nkid - 1, m = q; k >= 0; k--) {
        int i;

        for (i = 0, m = q; i < k; i++)
            m = ws->t.v[m].next;
        if (k + 1 < nkid)
            ja_bind(A_, lab[k]);
        rx_word_walk(x, ws, m, depth + 1, avail, end, n);
    }
}

/* A choice between words at `pc`. The words the subject goes on with are beginnings of one another. */
static void rx_words(RX *x, int pc)
{
    RxWords *ws = jj_alloc(x->a, sizeof(*ws));
    int *end = jj_alloc_raw(x->a, (RX_WORDLEN + 2) * sizeof(int)), e;
    uint32_t i, k;

    if (ws == NULL || end == NULL || (e = rx_words_end(x, ws, pc)) == 0) {
        x->failed = 1;
        return;
    }
    rx_word_tree(x, ws);
    if (x->failed)
        return;
    if (ws->t.v[0].min > RX_WORDLEN) {
        ja_jmp(A_, x->no_match);
        return;
    }
    ja_op(A_, JA_SUB, 1, R_T2, R_END, R_CP);
    rx_word_walk(x, ws, 0, 0, 0, end, 0);
    for (i = 0; i < ws->ends.n && !x->failed; i++) {
        const RxWordEnd *w = &ws->ends.v[i];
        int32_t at = 0;

        ja_bind(A_, w->label);
        for (k = w->n; k-- > 0;) {
            int32_t d = (int32_t)w->len[k] * x->u - at;

            if (d != 0)
                ja_opi(A_, d > 0 ? JA_ADD : JA_SUB, 1, R_CP, R_CP, d > 0 ? d : -d);
            at += d;
            if (k != 0)
                rx_push(x, e, FR_SPLIT);
        }
        if (i + 1 < ws->ends.n)
            ja_jmp(A_, x->lab[e]);
    }
}

static void rx_count_down(RX *x, uint32_t idx, uint32_t limit)
{
    rx_save_old_once(x, idx);
    ja_ld(A_, JSZ_64, R_C, R_CAP, (int32_t)(8 * idx));
    ja_opi(A_, JA_SUB, 0, R_C, R_C, 1);
    ja_st(A_, JSZ_64, R_C, R_CAP, (int32_t)(8 * idx));
    ja_cmpi(A_, 0, R_C, (int32_t)limit);
}

static void rx_jump(RX *x, int pc, int t)
{
    if (t <= pc)
        rx_poll(x);
    ja_jmp(A_, x->lab[t]);
}

static int rx_insn(RX *x, int pc)
{
    const uint8_t *code = x->code;
    int op = code[pc], a, e, t;
    uint32_t idx, v;

    switch (op) {
    case REOP_match:
        ja_movi(A_, JR_RET, 1);
        ja_jmp(A_, x->ret);
        break;
    case REOP_char: case REOP_char_i: case REOP_char32: case REOP_char32_i: case REOP_dot: case REOP_any: case REOP_space:
    case REOP_not_space: case REOP_range: case REOP_range_i: case REOP_range32: case REOP_range32_i:
        rx_char(x, pc);
        break;
    case REOP_prev:
        ja_ld(A_, JSZ_64, R_T1, R_S, (int32_t)offsetof(REExecContext, cbuf));
        ja_cmp(A_, 1, R_CP, R_T1);
        ja_jcc(A_, JCC_EQ, x->no_match);
        ja_opi(A_, JA_SUB, 1, R_CP, R_CP, x->u);
        rx_whole(x, R_S, (int32_t)offsetof(REExecContext, cbuf));
        break;
    case REOP_lookahead: case REOP_negative_lookahead:
        rx_push(x, pc + 5 + (int32_t)get_u32(code + pc + 1), op == REOP_lookahead ? FR_LOOK : FR_NEG);
        break;
    case REOP_lookahead_match:
        rx_arg_state(x);
        ja_call_helper(A_, JH_RX_LOOK);
        rx_state_back(x);
        rx_slot_ld(x, W_CP, R_CP);
        rx_reload(x);
        rx_slot_ld(x, W_RPC, R_T0);
        ja_ldx(A_, JSZ_64, R_T0, R_DATA, R_T0);
        ja_jmp_reg(A_, R_T0);
        break;
    case REOP_negative_lookahead_match:
        rx_arg_state(x);
        ja_mov(A_, rx_arg[2], R_CAP);
        ja_call_helper(A_, JH_RX_NEG);
        rx_state_back(x);
        rx_reload(x);
        ja_jmp(A_, x->no_match);
        break;
    case REOP_back_reference: case REOP_back_reference_i: case REOP_backward_back_reference: case REOP_backward_back_reference_i:
        rx_arg_code(x, 3, pc);          /* before the register it is computed from is an argument */
        ja_mov(A_, rx_arg[0], R_S);
        ja_mov(A_, rx_arg[1], R_CAP);
        ja_mov(A_, rx_arg[2], R_CP);
        ja_call_helper(A_, JH_RX_BACKREF);
        ja_mov(A_, R_CP, JR_RET);
        rx_reload(x);
        ja_cmpi(A_, 1, R_CP, 0);
        /* the position the failure goes on at comes from the stack */
        ja_jcc(A_, JCC_EQ, x->no_match);
        break;
    case REOP_line_start: case REOP_line_start_m: case REOP_line_end: case REOP_line_end_m:
        rx_line(x, op);
        break;
    case REOP_goto:
        rx_jump(x, pc, pc + 5 + (int32_t)get_u32(code + pc + 1));
        break;
    case REOP_split_goto_first: case REOP_split_next_first:
        if (x->words[pc] != 0) {
            rx_words(x, pc);
            break;
        }
        if (rx_run_of(code, pc, &a, &e)) {
            rx_run(x, a, e);
            break;
        }
        t = pc + 5 + (int32_t)get_u32(code + pc + 1);
        if (op == REOP_split_next_first) {
            if (!rx_first_test(x, pc, pc + 5, t))
                rx_push(x, t, FR_SPLIT);
        } else {
            /* the first instruction is the choice between an attempt here and going on to the next character */
            if (pc == 0 && t == 11 && rx_alt_test(x, t, pc + 5))
                rx_push(x, pc + 5, FR_SPLIT);
            else if (!rx_first_test(x, pc, t, pc + 5))
                rx_push(x, pc + 5, FR_SPLIT);
            ja_jmp(A_, x->lab[t]);
        }
        break;
    case REOP_save_start: case REOP_save_end:
        idx = 2u * code[pc + 1] + (op == REOP_save_end);
        rx_save_old(x, idx);
        ja_st(A_, JSZ_64, R_CP, R_CAP, (int32_t)(8 * idx));
        break;
    case REOP_save_reset:
        for (v = 2u * code[pc + 1]; v <= 2u * code[pc + 2] + 1; v++) {
            rx_save_old(x, v);
            ja_movi(A_, R_T0, 0);
            ja_st(A_, JSZ_64, R_T0, R_CAP, (int32_t)(8 * v));
        }
        break;
    case REOP_set_i32:
        idx = 2u * (uint32_t)x->ncap + code[pc + 1];
        rx_save_old_once(x, idx);
        ja_movi(A_, R_T0, get_u32(code + pc + 2));
        ja_st(A_, JSZ_64, R_T0, R_CAP, (int32_t)(8 * idx));
        break;
    case REOP_set_char_pos:
        idx = 2u * (uint32_t)x->ncap + code[pc + 1];
        rx_save_old_once(x, idx);
        ja_st(A_, JSZ_64, R_CP, R_CAP, (int32_t)(8 * idx));
        break;
    case REOP_check_advance:
        idx = 2u * (uint32_t)x->ncap + code[pc + 1];
        ja_ld(A_, JSZ_64, R_T0, R_CAP, (int32_t)(8 * idx));
        ja_cmp(A_, 1, R_T0, R_CP);
        ja_jcc(A_, JCC_EQ, x->no_match);
        break;
    case REOP_loop: {
        uint32_t over = ja_label(A_);

        rx_count_down(x, 2u * (uint32_t)x->ncap + code[pc + 1], 0);
        ja_jcc(A_, JCC_EQ, over);
        rx_jump(x, pc, pc + 6 + (int32_t)get_u32(code + pc + 2));
        ja_bind(A_, over);
        break;
    }
    case REOP_loop_split_goto_first: case REOP_loop_split_next_first:
    case REOP_loop_check_adv_split_goto_first: case REOP_loop_check_adv_split_next_first: {
        int next = pc + 10;
        int adv = op == REOP_loop_check_adv_split_goto_first || op == REOP_loop_check_adv_split_next_first;
        int nextfirst = op == REOP_loop_split_next_first || op == REOP_loop_check_adv_split_next_first;
        uint32_t limit = get_u32(code + pc + 2), free_part = ja_label(A_);

        t = next + (int32_t)get_u32(code + pc + 6);
        idx = 2u * (uint32_t)x->ncap + code[pc + 1];
        rx_count_down(x, idx, limit);
        ja_jcc(A_, JCC_BE, free_part);          /* else the smallest count is not reached yet */
        rx_jump(x, pc, t);
        ja_bind(A_, free_part);
        if (adv) {
            uint32_t ok = ja_label(A_);

            ja_jcc(A_, JCC_EQ, ok);
            ja_ld(A_, JSZ_64, R_T0, R_CAP, (int32_t)(8 * (idx + 1)));
            ja_cmp(A_, 1, R_T0, R_CP);
            ja_jcc(A_, JCC_EQ, x->no_match);
            ja_bind(A_, ok);
        }
        ja_cmpi(A_, 0, R_C, 0);
        ja_jcc(A_, JCC_EQ, x->lab[next]);
        if (nextfirst) {
            rx_push(x, t, FR_SPLIT);
        } else {
            rx_push(x, next, FR_SPLIT);
            ja_jmp(A_, x->lab[t]);
        }
        break;
    }
    case REOP_word_boundary: case REOP_word_boundary_i: case REOP_not_word_boundary: case REOP_not_word_boundary_i:
        rx_word_boundary(x, op);
        break;
    default:
        return 0;
    }
    return 1;
}

/* Failure: undo, and go on at the last resume point. */
static void rx_backtrack(RX *x)
{
    uint32_t test = ja_label(A_), one = ja_label(A_), not_run = ja_label(A_), run_over = ja_label(A_), go = ja_label(A_), fail = ja_label(A_);

    ja_bind(A_, x->no_match);
    rx_poll(x);
    ja_bind(A_, x->undo);
    ja_ld(A_, JSZ_64, R_T2, R_S, (int32_t)offsetof(REExecContext, stack_buf));
    ja_cmp(A_, 1, R_BP, R_T2);
    ja_jcc(A_, JCC_EQ, fail);
    ja_jmp(A_, test);
    ja_bind(A_, one);
    ja_ld(A_, JSZ_64, R_T0, R_SP, -16);
    ja_ld(A_, JSZ_64, R_T1, R_SP, -8);
    ja_stx(A_, JSZ_64, R_T1, R_CAP, R_T0);
    ja_opi(A_, JA_SUB, 1, R_SP, R_SP, 16);
    ja_bind(A_, test);
    ja_cmp(A_, 1, R_SP, R_BP);
    ja_jcc(A_, JCC_A, one);

    ja_ld(A_, JSZ_64, R_T0, R_SP, -8);
    ja_ld(A_, JSZ_64, R_CP, R_SP, -16);
    ja_ld(A_, JSZ_64, R_C, R_SP, -24);
    ja_opi(A_, JA_AND, 0, R_T1, R_T0, 7);
    ja_cmpi(A_, 0, R_T1, FR_RUN);
    ja_jcc(A_, JCC_NE, not_run);
    /* one character less; the resume point stays until the run's start is reached */
    ja_opi(A_, JA_SUB, 1, R_CP, R_CP, x->u);
    rx_whole(x, R_SP, -32);
    ja_ld(A_, JSZ_64, R_T1, R_SP, -32);
    ja_cmp(A_, 1, R_CP, R_T1);
    ja_jcc(A_, JCC_BE, run_over);
    ja_st(A_, JSZ_64, R_CP, R_SP, -16);
    ja_bind(A_, go);
    ja_ldx(A_, JSZ_64, R_T0, R_DATA, R_C);
    ja_jmp_reg(A_, R_T0);
    ja_bind(A_, run_over);
    ja_opi(A_, JA_SUB, 1, R_T0, R_T0, FR_RUN);
    ja_op(A_, JA_ADD, 1, R_BP, R_T2, R_T0);
    ja_opi(A_, JA_SUB, 1, R_SP, R_SP, 32);
    ja_jmp(A_, go);
    ja_bind(A_, not_run);
    ja_op(A_, JA_SUB, 1, R_T0, R_T0, R_T1);
    ja_op(A_, JA_ADD, 1, R_BP, R_T2, R_T0);
    ja_opi(A_, JA_SUB, 1, R_SP, R_SP, 24);
    ja_cmpi(A_, 0, R_T1, FR_LOOK);
    ja_jcc(A_, JCC_EQ, x->undo);                /* what was looked for is not there */
    ja_jmp(A_, go);
    ja_bind(A_, fail);
    ja_movi(A_, JR_RET, 0);
    ja_jmp(A_, x->ret);
}

static void rx_colds(RX *x)
{
    uint32_t i;

    for (i = 0; i < x->cold.n && !x->failed; i++) {
        RxCold c = x->cold.v[i];

        ja_bind(A_, c.label);
        switch (c.kind) {
        case CO_GROW:
            rx_arg_state(x);
            ja_movi(A_, rx_arg[2], c.n);
            ja_call_helper(A_, JH_RX_GROW);
            ja_cmpi(A_, 1, JR_RET, 0);
            ja_jcc(A_, JCC_NE, x->ret_mem);
            rx_state_back(x);
            break;
        case CO_POLL:
            ja_mov(A_, rx_arg[0], R_S);
            ja_call_helper(A_, JH_RX_POLL);
            ja_cmpi(A_, 0, JR_RET, 0);
            ja_jcc(A_, JCC_NE, x->ret_time);
            break;
        case CO_ATOM:
            ja_mov32(A_, rx_arg[2], R_C);
            rx_arg_code(x, 0, (int)c.n);
            ja_movi(A_, rx_arg[1], (uint64_t)x->uni);
            ja_call_helper(A_, JH_RX_ATOM);
            ja_mov32(A_, R_C, JR_RET);
            rx_reload(x);
            rx_table_addr(x, c.tab);
            ja_cmpi(A_, 0, R_C, 0);
            ja_jcc(A_, JCC_EQ, c.fail);
            ja_jmp(A_, c.back);
            continue;
        }
        rx_reload(x);
        ja_jmp(A_, c.back);
    }
}

static int rx_func(RX *x, JJRxOut *out)
{
    uint32_t i, entry11 = ja_label(A_), bad = ja_label(A_), frame = (uint32_t)(8 * (W_SAVE + NSAVED) + 15) & ~15u;
    int pc, k;

    x->no_match = ja_label(A_);
    x->undo = ja_label(A_);
    x->ret = ja_label(A_);
    x->ret_mem = ja_label(A_);
    x->ret_time = ja_label(A_);
    ja_prologue(A_, frame);
    for (k = 0; k < NSAVED; k++)
        rx_slot_st(x, W_SAVE + k, rx_saved[k]);
    ja_mov(A_, R_S, rx_arg[0]);
    ja_mov(A_, R_CAP, rx_arg[1]);
    ja_mov(A_, R_CP, rx_arg[2]);
    ja_mov32(A_, R_C, rx_arg[3]);
    ja_ld(A_, JSZ_64, R_SP, R_S, (int32_t)offsetof(REExecContext, stack_buf));
    ja_mov(A_, R_BP, R_SP);
    rx_reload(x);
    ja_cmpi(A_, 0, R_C, 0);
    ja_jcc(A_, JCC_NE, entry11);

    for (pc = 0; pc < x->len && !x->A.failed && !x->failed;) {
        uint32_t mn, mx;
        int n = rx_insn_len(x->code, pc), end;

        if (x->skip[pc]) {
            pc += n;
            continue;
        }
        if (x->lab[pc] != JN_NONE)
            ja_bind(A_, x->lab[pc]);
        if ((end = rx_counted(x->code, x->len, pc, &mn, &mx)) != 0) {
            rx_count(x, pc + n, mn, mx, end);
            pc = end;
            continue;
        }
        if (!rx_insn(x, pc))
            return 0;
        pc += n;
    }
    ja_bind(A_, entry11);
    if (x->len > 12 && x->tgt[11] && x->code[11] == REOP_save_start && x->code[12] == 0) {
        ja_cmpi(A_, 0, R_C, 11);
        ja_jcc(A_, JCC_EQ, x->lab[11]);
    }
    ja_bind(A_, bad);
    ja_movi(A_, JR_RET, (uint64_t)(int64_t)LRE_RET_AOT_NOENTRY);
    ja_jmp(A_, x->ret);
    rx_backtrack(x);
    if (x->sub_push != JN_NONE)
        rx_sub(x, x->sub_push, 0);
    if (x->sub_save != JN_NONE)
        rx_sub(x, x->sub_save, 1);
    rx_colds(x);
    ja_bind(A_, x->ret_mem);
    ja_movi(A_, JR_RET, (uint64_t)(int64_t)LRE_RET_MEMORY_ERROR);
    ja_jmp(A_, x->ret);
    ja_bind(A_, x->ret_time);
    ja_movi(A_, JR_RET, (uint64_t)(int64_t)LRE_RET_TIMEOUT);
    ja_bind(A_, x->ret);
    for (k = 0; k < NSAVED; k++)
        rx_slot_ld(x, W_SAVE + k, rx_saved[k]);
    ja_epilogue(A_);
    if (x->failed || x->A.failed || x->a->oom || !ja_fixup(A_))
        return 0;
    out->labels = jj_alloc_raw(x->a, (x->nlab + 1) * sizeof(uint32_t));
    if (out->labels == NULL)
        return 0;
    for (i = 0; i < (uint32_t)x->len; i++)
        if (x->lidx[i] >= 0)
            out->labels[x->lidx[i]] = x->A.pos.v[x->lab[i]];
    out->nlabels = x->nlab;
    out->code = x->A.buf;
    out->len = x->A.len;
    out->data = x->data.v;
    out->data_len = x->data.n;
    out->relocs = x->A.rel.v;
    out->nrelocs = x->A.rel.n;
    for (i = 0; i < x->bases.n; i++)
        x->bases.v[i] = ja_moved(A_, x->bases.v[i]);
    out->bases = x->bases.v;
    out->nbases = x->bases.n;
    out->links = x->A.links.v;
    out->nlinks = x->A.links.n;
    out->lrelocs = x->A.lrel.v;
    out->nlrelocs = x->A.lrel.n;
    out->bytecode_at = x->bytecode_at;
    out->bytecode_len = (uint32_t)x->len;
    return 1;
}

int jj_rx_compile(JJArena *a, const uint8_t *bc, size_t len, int width, int link, JJRxOut *out)
{
    RX *x = jj_alloc(a, sizeof(*x));
    int flags, pc;

    memset(out, 0, sizeof(*out));
    if (x == NULL || len < RE_HEADER_LEN)
        return 0;
    flags = lre_get_flags(bc);
    x->a = x->A.a = a;
    x->A.link = x->A.far = link;
    x->len = (int)get_u32(bc + RE_HEADER_BYTECODE_LEN);
    if ((size_t)x->len > len - RE_HEADER_LEN || x->len < 1 || x->len > 16384)
        return 0;
    x->code = bc + RE_HEADER_LEN;
    x->ncap = bc[RE_HEADER_CAPTURE_COUNT];
    x->uni = (flags & (LRE_FLAG_UNICODE | LRE_FLAG_UNICODE_SETS)) != 0;
    x->pair = x->uni && width == 16;
    x->w = width;
    x->u = width / 8;
    x->word_tab = -1;
    x->sub_push = x->sub_save = JN_NONE;
    x->tgt = jj_alloc(a, (size_t)x->len + 16);
    x->skip = jj_alloc(a, (size_t)x->len + 16);
    x->words = jj_alloc(a, ((size_t)x->len + 1) * sizeof(int32_t));
    x->lab = jj_alloc_raw(a, ((size_t)x->len + 1) * sizeof(uint32_t));
    x->lidx = jj_alloc_raw(a, ((size_t)x->len + 1) * sizeof(int32_t));
    x->A.cap = 16384 + (uint32_t)x->len * 192;
    x->A.buf = jj_alloc_raw(a, x->A.cap);
    if (a->oom || !rx_prepass(x))
        return 0;
    for (pc = 0; pc < x->len; pc++) {
        x->lab[pc] = x->tgt[pc] ? ja_label(A_) : JN_NONE;
        x->lidx[pc] = x->tgt[pc] ? (int32_t)x->nlab++ : -1;
    }
    rx_data(x, NULL, x->nlab * 8, 8);
    x->bytecode_at = rx_data(x, x->code, (uint32_t)x->len, 1);
    return !x->failed && rx_func(x, out);
}
#endif /* !QJS_JIT_AHEAD */
#endif /* QJS_JIT */
