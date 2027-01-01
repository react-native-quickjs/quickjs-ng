/*
 * WebAssembly: from the body of a function to the code the interpreter runs. Included by quickjs-wasm-interp.inc.
 *
 * One walk over the bytes, which are valid. It keeps the operand stack as the program will have it, and an entry says where the value is going to
 * be: in the slot that belongs to its place on the stack (VS_HOME), in a local that was read (VS_LOCAL), or nowhere yet (VS_CONST). So reading a
 * local and a constant make no code; the instruction that uses them names them. Where control comes together all values are in their own slots.
 *
 * Each class of values has a register that holds the last result. The translator knows which slot that is a copy of, and names the register instead.
 * If the value is used up by that, the instruction that made it does not store it: it is changed afterwards, as it is when its result goes to a
 * local, or when a comparison becomes part of a jump.
 *
 * Code that is not reached is skipped.
 *
 * For a debugger there is a second kind of code: a STOP in front of each instruction, where every value is in its own slot and no register is known,
 * so that a value can be read and changed there. Nothing is joined across it. Without `stops` in the module the code is as if that did not exist.
 */

enum { VS_HOME, VS_LOCAL, VS_CONST };
enum { CL_R, CL_F, CL_D, CL_V, CL_COUNT };                  /* the registers */
#define NOWHERE 0xffffffffu

typedef struct JTVal {
    uint8_t kind, type;
    uint8_t low;                    /* an i32 made of 64 bits, whose upper half is still there; only what reads 32 bits may take it so */
    uint32_t home;                  /* its own slot */
    uint32_t loc, prev;             /* VS_LOCAL: the local, and the next entry below that is the same one, plus one */
    uint64_t v;                     /* VS_CONST */
} JTVal;

/* What a register has a copy of: the value of an entry, a local (by its slot). `at` is the instruction that made it, as long as it may be changed. */
typedef struct JTReg {
    uint32_t home, loc, at;
    uint16_t op, k;                 /* its opcode, if the one before that does the same without storing, else 0; the operand it stores to */
} JTReg;

typedef struct JTCtl {
    uint8_t op;                     /* the opcode; 0x05 for the second half of an `if`, 0x07 for a handler of a `try`, 0 for the function */
    uint32_t try;                   /* the number of its try, plus one */
    uint32_t np, nr;
    const JWVal *tp, *tr;
    uint32_t height, base;          /* the entries and the slots below it */
    uint32_t chain, other;          /* jumps to its end, and of an `if` the one for a condition that does not hold: halves of cells, plus one */
    uint32_t start;                 /* of a loop */
    uint32_t stub;                  /* entries of a br_table that need more than a jump */
    JTReg reg[CL_COUNT];            /* the registers at the start of the second half */
} JTCtl;

/* A condition: a comparison that is not written yet. */
typedef struct JTCond { uint32_t op, a, b; uint8_t form, cls; uint64_t v; } JTCond;

typedef struct JT {
    const JWModule *m;
    JWMark *marks;
    uint32_t nmarks, capmarks;
    const uint8_t *p, *start;
    JWCell *c;
    uint32_t n, cap, last;          /* last: the instruction before this place, if control comes from there only */
    uint32_t *lslot, *lref;         /* per local: its slot, and its highest entry on the stack plus one */
    uint8_t *ltype;                 /* the bytes of their types */
    JTVal *st;
    uint32_t sp, capst, clean;      /* clean: so many entries at the bottom are no locals */
    uint32_t top, most;             /* the next slot for an operand; the most there were */
    JTCtl *ctl;
    uint32_t nctl, capctl;
    JTReg reg[CL_COUNT];
    /* what there was before the instruction at `undo`, which can be taken back as long as it is the last one: its register, and the last one then */
    uint32_t undo, undolast;
    JTReg undoreg;
    JTCond cmp;                     /* the last comparison, */
    uint32_t cmpat;                 /* and where it is */
    JWCell sum;                     /* see jt_addr */
    JWTry *tries;                   /* and those of its clauses */
    JWClause *clauses;
    uint32_t ntries, captries, nclauses, capclauses, try;       /* try: the innermost one here, plus one */
    uint32_t hdr, far;              /* the slot with the place to return to; behind it, in a large frame, slots every instruction can name */
    uint8_t wide, again, oom, dead, loops;
    JWProbe *probe;                 /* what somebody wants to know, or NULL */
#if JS_ENABLE_DEBUGGER
    uint32_t nlocals;
#endif
} JT;

static int jt_room(JT *w, void *pp, uint32_t *cap, uint32_t need, size_t each)
{
    void *old, *p;
    uint32_t n = *cap * 2 > need ? *cap * 2 : need + 16;

    if (need <= *cap)
        return 1;
    memcpy(&old, pp, sizeof(old));
    p = jw_realloc(old, n * each);
    if (p == NULL) {
        w->oom = 1;
        return 0;
    }
    memcpy(pp, &p, sizeof(p));
    *cap = n;
    return 1;
}

static int jt_class(int type) { return type == JWT_F32 ? CL_F : type == JWT_F64 ? CL_D : type == JWT_V128 ? CL_V : CL_R; }
static uint32_t jt_width(int type) { return type == JWT_V128 ? 2 : 1; }

/* A new instruction; its operands are zero. Returns where it is. This can move the code: `w->c` is only good to use after it. */
static uint32_t jt_op(JT *w, uint32_t op, uint32_t len)
{
    JWCell *c;

    if (!jt_room(w, &w->c, &w->cap, w->n + len, sizeof(*w->c)))
        w->n = 0;                   /* there is room for a few; nobody is going to look at them */
    c = &w->c[w->n];
    memset(c, 0, len * sizeof(*c));
    c[0] = JW_OPC(op);
    w->last = w->n;
    w->n += len;
    return w->last;
}

/* What was written from `n` on is taken back, and what comes next takes its place: also for the instructions that began behind `n`. */
static void jt_back(JT *w, uint32_t n)
{
    uint32_t i;

    w->n = n;
    if (unlikely(w->probe != NULL))
        for (i = w->nmarks; i > 0 && w->marks[i - 1].cell > n; i--)
            w->marks[i - 1].cell = n;
}

/* Another way leads here, or away from here: what was written stays as it is. */
static void jt_settle(JT *w)
{
    int i;

    for (i = 0; i < CL_COUNT; i++)
        w->reg[i].at = NOWHERE;
    w->last = NOWHERE;
}
static void jt_forget(JT *w)
{
    memset(w->reg, 0xff, sizeof(w->reg));
    w->last = NOWHERE;
}

/* Slot `s` gets another value. */
static void jt_wrote(JT *w, uint32_t s)
{
    int i;

    for (i = 0; i < CL_COUNT; i++) {
        if (w->reg[i].home == s)
            w->reg[i].home = NOWHERE;
        if (w->reg[i].loc == s)
            w->reg[i].loc = NOWHERE;
    }
}

/* Slots that do not fit into an operand take a way over the slots at `far`; the instruction that brings them there comes first. */
static uint16_t jt_src(JT *w, uint32_t s, uint32_t k)
{
    JWCell *c;
    uint32_t at;

    if (likely(s < 65535))
        return (uint16_t)s;
    if (!w->wide) {
        w->again = 1;
        return 0;
    }
    at = jt_op(w, JI_FAR2, 2);
    c = &w->c[at];
    c[1].x = s;
    c[1].y = w->far + 2 * k;
    return (uint16_t)c[1].y;
}
/* The instruction at `at` writes to slot `s`, which is its operand `k`. Returns whether that can be changed later. */
static int jt_dst(JT *w, uint32_t at, uint32_t k, uint32_t s, int type)
{
    JWCell *c;

    if (likely(s < 65535)) {
        w->c[at + 1].hw[k] = (uint16_t)s;
        return 1;
    }
    if (!w->wide) {
        w->again = 1;
        return 0;
    }
    w->c[at + 1].hw[k] = (uint16_t)(w->far + 6);
    at = jt_op(w, type == JWT_V128 ? JI_FAR2 : JI_FAR1, 2);
    c = &w->c[at];
    c[1].x = w->far + 6;
    c[1].y = s;
    return 0;
}

/* ---- moving values ---- */

static void jt_copy(JT *w, uint32_t from, uint32_t to, int type)
{
    JWCell *c;
    uint32_t at;

    if (from == to)
        return;
    if (from >= 65535 || to >= 65535) {
        w->again |= !w->wide;
        at = jt_op(w, type == JWT_V128 ? JI_FAR2 : JI_FAR1, 2);
        c = &w->c[at];
        c[1].x = from;
        c[1].y = to;
    } else if (type != JWT_V128 && w->last != NOWHERE && w->c[w->last].u == JW_OPC(JI_COPY).u) {
        c = &w->c[w->last];
        c[0] = JW_OPC(JI_COPY2);
        c[1].c = (uint16_t)from;
        c[1].d = (uint16_t)to;
    } else {
        at = jt_op(w, type == JWT_V128 ? JI_COPYV : JI_COPY, 2);
        c = &w->c[at];
        c[1].a = (uint16_t)from;
        c[1].b = (uint16_t)to;
    }
    jt_wrote(w, to);
}
static void jt_const(JT *w, uint64_t v, uint32_t to)
{
    int k = v == (uint32_t)v ? 0 : v == (uint64_t)(int64_t)(int32_t)v ? 1 : 2;
    uint32_t at;

    if (k == 0 && to < 65535 && w->last != NOWHERE && w->c[w->last].u == JW_OPC(JI_CONST32).u) {
        JWCell one = w->c[w->last + 1];

        jt_back(w, w->last);
        at = jt_op(w, JI_CONST2, 3);
        w->c[at + 1].a = one.b;
        w->c[at + 1].b = (uint16_t)to;
        w->c[at + 2].x = one.k;
        w->c[at + 2].y = (uint32_t)v;
        jt_wrote(w, to);
        return;
    }
    at = jt_op(w, k == 0 ? JI_CONST32 : k == 1 ? JI_CONSTS : JI_CONST64, k == 2 ? 3 : 2);

    if (k == 2)
        w->c[at + 2].u = v;
    else
        w->c[at + 1].k = (uint32_t)v;
    jt_dst(w, at, 1, to, 0);
    jt_wrote(w, to);
}

/* The register of its class has the value. */
static int jt_inreg(const JT *w, const JTVal *e)
{
    const JTReg *g = &w->reg[jt_class(e->type)];

    return e->kind == VS_HOME ? g->home == e->home : e->kind == VS_LOCAL && g->loc == w->lslot[e->loc];
}

/* Store a value to a slot; the entry stays as it is. */
static void jt_store(JT *w, const JTVal *e, uint32_t to)
{
    static const uint16_t put[] = { JI_PUTR, JI_PUTF, JI_PUTD,
#if QJS_WASM_SIMD
        JI_PUTV
#endif
    };

    if (e->kind == VS_CONST) {
        jt_const(w, e->v, to);
    } else if (e->low) {
        uint32_t in = jt_inreg(w, e), at;
        uint16_t s = in ? 0 : jt_src(w, e->kind == VS_HOME ? e->home : w->lslot[e->loc], 0);

        at = jt_op(w, in ? JI_PUTW : JI_COPYW, 2);
        w->c[at + 1].a = s;
        jt_dst(w, at, 1, to, JWT_I32);
        jt_wrote(w, to);
    } else if (jt_inreg(w, e)) {
        jt_dst(w, jt_op(w, put[jt_class(e->type)], 2), 1, to, e->type);
        jt_wrote(w, to);
    } else {
        jt_copy(w, e->kind == VS_HOME ? e->home : w->lslot[e->loc], to, e->type);
    }
}

/* Entry `i` is no longer a local or a constant, and all of it is what its type says. Of entries that are the same local the highest one has to come first. */
static void jt_settle_entry(JT *w, uint32_t i)
{
    JTVal *e = &w->st[i];
    int in = jt_inreg(w, e) && !e->low;

    if (e->kind == VS_HOME && !e->low)
        return;
    jt_store(w, e, e->home);
    if (e->kind == VS_LOCAL)
        w->lref[e->loc] = e->prev;
    e->kind = VS_HOME;
    e->low = 0;
    if (in) {
        w->reg[jt_class(e->type)].home = e->home;
        w->reg[jt_class(e->type)].at = NOWHERE;
    }
}
/* The highest `n` entries go to their own slots. */
static void jt_settle_top(JT *w, uint32_t n)
{
    uint32_t i;

    for (i = w->sp; n != 0; n--)
        jt_settle_entry(w, --i);
}
/* No entry is a local any more: control divides, and one side could change it. */
static void jt_settle_locals(JT *w)
{
    uint32_t i;

    for (i = w->sp; i > w->clean; i--)
        if (w->st[i - 1].kind == VS_LOCAL)
            jt_settle_entry(w, i - 1);
    w->clean = w->sp;
}

/* ---- the operand stack ---- */

static JTVal *jt_push(JT *w, int kind, int type)
{
    JTVal *e;

    if (!jt_room(w, &w->st, &w->capst, w->sp + 1, sizeof(*w->st)))
        w->sp = 0;
    e = &w->st[w->sp++];
    e->kind = (uint8_t)kind;
    e->type = (uint8_t)type;
    e->low = 0;
    e->home = w->top;
    w->top += jt_width(type);
    if (w->top > w->most)
        w->most = w->top;
    return e;
}
static void jt_pushc(JT *w, int type, uint64_t v) { jt_push(w, VS_CONST, type)->v = v; }

/* For what reads 32 bits of an i32. */
static JTVal jt_pop_low(JT *w)
{
    JTVal e = w->st[--w->sp];

    w->top = e.home;
    if (e.kind == VS_LOCAL)
        w->lref[e.loc] = e.prev;
    if (w->clean > w->sp)
        w->clean = w->sp;
    return e;
}
static JTVal jt_pop(JT *w)
{
    if (w->st[w->sp - 1].low)
        jt_settle_entry(w, w->sp - 1);
    return jt_pop_low(w);
}
/* Its value is not needed again after this. */
static __attribute__((noinline)) void jt_gone(JT *w, const JTVal *e)
{
    int i;

    if (e->kind == VS_HOME)
        for (i = 0; i < CL_COUNT; i++)
            if (w->reg[i].home == e->home)
                w->reg[i].home = NOWHERE;
}

/* The slot a popped value is in; a constant gets its own. */
static __attribute__((noinline)) uint32_t jt_slot(JT *w, const JTVal *e)
{
    if (e->kind == VS_CONST)
        jt_const(w, e->v, e->home);
    return e->kind == VS_LOCAL ? w->lslot[e->loc] : e->home;
}

/* A popped value is read from the register: then nobody wants what is in its slot. */
static void jt_use(JT *w, const JTVal *e)
{
    JTReg *g = &w->reg[jt_class(e->type)];

    if (e->kind == VS_HOME && g->at != NOWHERE && g->op != 0)
        w->c[g->at] = JW_OPC(g->op - 1);
    g->at = NOWHERE;
}

/* The instruction at `at` leaves a new value in the register of its class, and in the slot that is its operand `k`. `op`: see JTReg. */
static void jt_out(JT *w, uint32_t at, uint32_t k, int type, uint32_t op)
{
    JTReg *g = &w->reg[jt_class(type)];
    JTVal *e = jt_push(w, VS_HOME, type);
    int may = jt_dst(w, at, k, e->home, type);

    jt_wrote(w, e->home);
    g->home = e->home;
    g->loc = NOWHERE;
    g->at = may ? at : NOWHERE;
    g->op = (uint16_t)op;
    g->k = (uint16_t)k;
}
/* It leaves the value in the slot, and in `r`, which is not its register if it is no integer. */
static void jt_out_slot(JT *w, uint32_t at, uint32_t k, int type)
{
    jt_out(w, at, k, type, 0);
    if (jt_class(type) != CL_R) {
        memset(&w->reg[jt_class(type)], 0xff, sizeof(JTReg));
        memset(&w->reg[CL_R], 0xff, sizeof(JTReg));
    }
}
static void jt_put(JT *w, uint32_t at, uint32_t k, uint16_t v) { w->c[at + 1].hw[k] = v; }

/* The next instruction changes the register of `type`, and nothing else but one slot. */
static void jt_mark(JT *w, int type)
{
    w->undoreg = w->reg[jt_class(type)];
    w->undoreg.at = NOWHERE;
    w->undolast = w->last;
    w->undo = w->n;
}
/* A popped value is the result of the last instruction, and that one can be taken back. */
static int jt_fresh(const JT *w, const JTVal *e)
{
    const JTReg *g = &w->reg[jt_class(e->type)];

    return e->kind == VS_HOME && w->last != NOWHERE && w->last == w->undo && g->at == w->last && g->home == e->home;
}
static void jt_undo(JT *w, const JTVal *e)
{
    jt_back(w, w->undo);
    w->reg[jt_class(e->type)] = w->undoreg;
    w->last = w->undolast;
    w->undo = w->cmpat = NOWHERE;
}
static int jt_is(const JT *w, uint32_t op) { return w->c[w->last].u == JW_OPC(op).u; }

/* ---- arithmetic ---- */

/* The letters of quickjs-wasm-iops.inc, and which of them have a number in a cell of its own. */
enum { TW, TU, TF, TD };
static int jt_long(int t) { return t == TU || t == TD; }

/* Whether two instructions are done by the same code: then the second one stands for one that is not there. */
static int jt_same(uint32_t a, uint32_t b) { return JW_OPC(a).u == JW_OPC(b).u; }

/* The two operands of the next instruction: how they are found (in the order SS, RS, SR, SI, RI), and the slots. `slots`: not in the register. */
static uint32_t jt_pair(JT *w, int t, int slots, const JTVal *a, const JTVal *b, uint16_t *sa, uint16_t *sb)
{
    int ra = !slots && jt_inreg(w, a), rb = !slots && !ra && jt_inreg(w, b), imm = b->kind == VS_CONST && t >= 0;

    *sa = *sb = 0;
    if (ra)
        jt_use(w, a);
    else
        *sa = jt_src(w, jt_slot(w, a), 0);
    if (rb)
        jt_use(w, b);
    else if (!imm)
        *sb = jt_src(w, jt_slot(w, b), 1);
    jt_gone(w, a);
    jt_gone(w, b);
    return imm ? 3 + ra : ra ? 1 : rb ? 2 : 0;
}

/* The immediate operand of an instruction. */
static void jt_imm(JT *w, uint32_t at, int t, uint64_t v)
{
    if (jt_long(t))
        w->c[at + 2].u = v;
    else
        w->c[at + 1].k = (uint32_t)v;
}

/* An operation on `b`, the result of the last instruction, and `a`. If that one was an operation with a small number there are instructions that do
   both. */
static int jt_two(JT *w, uint32_t base, const JTVal *b, const JTVal *a)
{
    static const uint16_t first[4][2] = { { JI_W_AND_SID, JI_W_ANDADD_S }, { JI_W_SHL_SID, JI_W_SHLADD_S }, { JI_W_SHRU_SID, JI_W_SHRUADD_S }, { JI_W_ROTL_SID, JI_W_ROTLADD_S } };
    uint32_t i, k = base == JI_W_ADD_SS ? 0 : base == JI_W_OR_SS ? 1 : base == JI_W_XOR_SS ? 2 : 3, op, at, in;
    JWCell c = w->c[w->last + 1];
    uint16_t s;

    for (i = 0; i < 4 && !jt_is(w, first[i][0]) && !jt_is(w, first[i][0] + 2); i++)
        ;
    if (i == 4 || k == 3 || (int32_t)c.k != (int16_t)c.k)
        return 0;
    in = jt_is(w, first[i][0] + 2);
    jt_undo(w, b);
    /* what the register has now is no longer in it for `a` if it is needed for this */
    s = jt_src(w, jt_slot(w, a), 2);
    jt_gone(w, a);
    op = first[i][1] + 4 * k + 2 * in + 1;
    jt_mark(w, JWT_I32);
    at = jt_op(w, op, 2);
    jt_put(w, at, 0, s);
    jt_put(w, at, 1, c.a);
    jt_put(w, at, 3, (uint16_t)c.k);
    jt_out(w, at, 2, JWT_I32, op);
    return 1;
}

/* The same for a number with a fraction that was loaded. */
static int jt_load_op(JT *w, uint32_t base, const JTVal *a, const JTVal *b)
{
    uint32_t d = base >= JI_D_ADD_SS, k = (base - (d ? JI_D_ADD_SS : JI_F_ADD_SS)) / 10, op, at, from = d ? JI_LDD_S : JI_LDF_S;
    JWCell c[3];
    int sum;
    uint16_t s;

    if (k > 2 || !(jt_is(w, from + 1) || jt_is(w, from + 5)))
        return 0;
    sum = jt_is(w, from + 5);
    memcpy(c, &w->c[w->last], sizeof(c));
    jt_undo(w, b);
    s = jt_src(w, jt_slot(w, a), 1);
    jt_gone(w, a);
    op = (d ? JI_LDD_ADD_S : JI_LDF_ADD_S) + 4 * k + 2 * (uint32_t)sum + 1;
    jt_mark(w, b->type);
    at = jt_op(w, op, 3);
    w->c[at + 1] = c[1];
    w->c[at + 2].x = sum ? c[2].x : 0;
    w->c[at + 2].y = s;
    jt_out(w, at, 1, b->type, op);
    return 1;
}

/* `base`: the first of the ten instructions for the operation */
static void jt_binary(JT *w, uint32_t base, int t, int type, int swaps)
{
    JTVal b = jt_pop_low(w), a = jt_pop_low(w), x;
    uint32_t form, at;
    uint16_t sa, sb;

    if (swaps && a.kind == VS_CONST) {
        x = a, a = b, b = x;
        /* each keeps its own slot */
    }
    if (t == TW && swaps && (jt_fresh(w, &b) ? jt_two(w, base, &b, &a) : jt_fresh(w, &a) && b.kind != VS_CONST && jt_two(w, base, &a, &b)))
        return;
    if (t >= TF && jt_fresh(w, &b) && jt_load_op(w, base, &a, &b))
        return;
    form = jt_pair(w, t, jt_same(base + 1, base + 3), &a, &b, &sa, &sb);
    jt_mark(w, type);
    at = jt_op(w, base + 2 * form + 1, form >= 3 && jt_long(t) ? 3 : 2);
    jt_put(w, at, 0, sa);
    if (form >= 3)
        jt_imm(w, at, t, b.v);
    else
        jt_put(w, at, 1, sb);
    jt_out(w, at, form >= 3 ? 1 : 2, type, base + 2 * form + 1);
}

/* `base`: the first of four */
static void jt_unary(JT *w, uint32_t base, int type)
{
    JTVal a = jt_pop_low(w);
    int in = jt_inreg(w, &a) && !jt_same(base + 1, base + 3);
    uint16_t s = 0;
    uint32_t at;

    if (in)
        jt_use(w, &a);
    else
        s = jt_src(w, jt_slot(w, &a), 0);
    jt_gone(w, &a);
    base += in ? 3 : 1;
    at = jt_op(w, base, 2);
    jt_put(w, at, 0, s);
    jt_out(w, at, 2, type, base);
}

static const uint16_t jt_cmpv[4] = { JI_W_EQ_SS, JI_U_EQ_SS, JI_F_EQ_SS, JI_D_EQ_SS };
static const uint16_t jt_cmpj[4] = { JI_W_EQ_JSS, JI_U_EQ_JSS, JI_F_EQ_JSS, JI_D_EQ_JSS };

/* Comparison `k` of a type, in the order WebAssembly has them. There are instructions for ==, !=, < and >= (signed and not), or <, <= and their
   opposites for numbers with a fraction; the others are these with the operands the other way round, or with the next number. */
static void jt_compare(JT *w, int t, uint32_t k)
{
    static const uint8_t mirror[10] = { 0, 1, 4, 5, 2, 3, 8, 9, 6, 7 }, ints[10] = { 0, 1, 2, 4, 2, 4, 3, 5, 3, 5 }, floats[6] = { 0, 1, 2, 2, 4, 4 };
    JTVal b = jt_pop_low(w), a = jt_pop_low(w), x;
    uint32_t form, at, op;
    int swap;
    uint16_t sa, sb;

    if (t <= TU) {
        if (a.kind == VS_CONST && b.kind != VS_CONST) {
            x = a, a = b, b = x;
            k = mirror[k];
        }
        swap = k >= 4 && k <= 7;
        if (swap && b.kind == VS_CONST) {
            uint64_t most = k & 1 ? t == TW ? 0xffffffffu : ~(uint64_t)0 : t == TW ? 0x7fffffffu : ~((uint64_t)1 << 63);

            if (b.v != most) {
                b.v = t == TW ? (uint32_t)b.v + 1 : b.v + 1;
                k = k < 6 ? k + 4 : k - 4;                  /* > n is >= n + 1, and <= n is < n + 1 */
                swap = 0;
            }
        }
        op = ints[k];
    } else {
        swap = k == 3 || k == 5;
        op = floats[k];
    }
    if (swap)
        x = a, a = b, b = x;
    form = jt_pair(w, t, 0, &a, &b, &sa, &sb);
    jt_mark(w, JWT_I32);
    at = jt_op(w, jt_cmpv[t] + 5 * op + form, form >= 3 && jt_long(t) ? 3 : 2);
    jt_put(w, at, 0, sa);
    if (form >= 3)
        jt_imm(w, at, t, b.v);
    else
        jt_put(w, at, 1, sb);
    w->cmpat = at;
    w->cmp = (JTCond){ op, sa, sb, (uint8_t)form, (uint8_t)t, form >= 3 ? b.v : 0 };
    jt_out(w, at, form >= 3 ? 1 : 2, JWT_I32, 0);
}

/* The entry on top is the result of the last instruction, which is a comparison. */
static int jt_iscmp(const JT *w) { return w->cmpat != NOWHERE && w->last == w->cmpat && jt_fresh(w, &w->st[w->sp - 1]); }

static void jt_eqz(JT *w, int t)
{
    if (t == TW && jt_iscmp(w)) {
        w->cmp.op ^= 1;
        w->c[w->cmpat] = JW_OPC(jt_cmpv[w->cmp.cls] + 5 * w->cmp.op + w->cmp.form);
        return;
    }
    jt_pushc(w, t == TW ? JWT_I32 : JWT_I64, 0);
    jt_compare(w, t, 0);
}

/* ---- jumps ---- */

/* Take the condition off the stack. If a comparison made it that one goes away again, and the register has what it had before. */
static JTCond jt_cond(JT *w)
{
    JTCond q = { 1, 0, 0, 3, TW, 0 };
    int fused = jt_iscmp(w);
    JTVal e = jt_pop_low(w);

    if (fused) {
        q = w->cmp;
        jt_undo(w, &e);
        return q;
    }
    if (jt_inreg(w, &e)) {
        jt_use(w, &e);
        q.form = 4;
    } else {
        q.a = jt_src(w, jt_slot(w, &e), 0);
    }
    jt_gone(w, &e);
    return q;
}

/* A jump if the condition is `sense`. Returns the half of a cell that says where to. */
static uint32_t jt_jump(JT *w, JTCond *q, int sense)
{
    int t = q->cls;
    uint32_t at, op = sense ? q->op : q->op ^ 1;

    if (t == TW && (q->form == 1 || q->form == 4) && w->last != NOWHERE && jt_is(w, JI_W_ADD_SID)) {
        /* the register has the sum the last instruction made */
        JWCell c = w->c[w->last + 1];

        jt_back(w, w->last);
        at = jt_op(w, JI_W_EQ_STEP + 2 * op + (q->form == 4), 3);
        jt_put(w, at, 0, c.a);
        jt_put(w, at, 1, c.b);
        w->c[at + 2].x = c.k;
        w->c[at + 2].y = q->form == 4 ? (uint32_t)q->v : q->b;
    } else {
        at = jt_op(w, jt_cmpj[t] + 5 * op + q->form, q->form >= 3 ? 3 : 2);
        jt_put(w, at, 0, (uint16_t)q->a);
        jt_put(w, at, 1, (uint16_t)q->b);
        if (q->form >= 3)
            w->c[at + 2].u = q->v;
    }
    jt_settle(w);
    return 2 * at + 3;
}

static void jt_fix(JT *w, uint32_t half, uint32_t to) { w->c[half >> 1].h2[half & 1] = to - (half >> 1); }
/* All jumps of a chain go to the next instruction. */
static void jt_bind(JT *w, uint32_t chain)
{
    while (chain != 0 && !w->oom) {
        uint32_t half = chain - 1;

        chain = w->c[half >> 1].h2[half & 1];
        jt_fix(w, half, w->n);
    }
}
static void jt_link(JT *w, uint32_t *chain, uint32_t half)
{
    w->c[half >> 1].h2[half & 1] = *chain;
    *chain = half + 1;
}
static void jt_label(JT *w, JTCtl *c, uint32_t half)
{
    if (c->op == 0x03)
        jt_fix(w, half, c->start);
    else
        jt_link(w, &c->chain, half);
}
static uint32_t jt_arity(const JTCtl *c) { return c->op == 0x03 ? c->np : c->nr; }

/* The values on top go to where label `c` wants them; or only: is there anything to do? A value never lies lower than where it goes to, so none is
   overwritten before it was moved. */
static int jt_moves(JT *w, const JTCtl *c, int check)
{
    uint32_t n = jt_arity(c), i, to = c->base;

    for (i = w->sp - n; i < w->sp; i++) {
        JTVal e = w->st[i];

        if (e.kind != VS_HOME || e.home != to || e.low) {
            if (check)
                return 1;
            jt_store(w, &e, to);
        }
        to += jt_width(e.type);
    }
    return 0;
}

/* The function returns the values on top, which stay on the stack of the translator. */
static void jt_return(JT *w)
{
    const JTCtl *f = &w->ctl[0];
    uint32_t i, at, op, n = 0;
    JTVal *e = &w->st[w->sp - f->nr];

    if (f->nr == 1 && e->type != JWT_V128) {
        int cl = jt_class(e->type);

        if (e->low) {
            jt_store(w, e, e->home);
            at = jt_op(w, JI_RETSR, 2);
            w->c[at + 1].y = e->home;
        } else if (jt_inreg(w, e)) {
            jt_use(w, e);
            at = jt_op(w, cl == CL_R ? JI_RETR : cl == CL_F ? JI_RETF : JI_RETD, 2);
        } else if (e->kind == VS_CONST && cl == CL_R) {
            at = jt_op(w, JI_RETK, 3);
            w->c[at + 2].u = e->v;
        } else {
            uint32_t s = jt_slot(w, e);

            at = jt_op(w, cl == CL_R ? JI_RETSR : cl == CL_F ? JI_RETSF : JI_RETSD, 2);
            w->c[at + 1].y = s;
        }
    } else {
        op = f->nr != 0 ? JI_RETN : JI_RET;
        for (i = 0; i < f->nr; i++) {
            if (e[i].kind != VS_HOME || e[i].low)
                jt_store(w, &e[i], e[i].home);
            n += jt_width(e[i].type);
        }
        at = jt_op(w, op, op == JI_RETN ? 3 : 2);
        if (op == JI_RETN) {
            w->c[at + 1].y = e->home;
            w->c[at + 2].u = n;
        }
    }
    w->c[at + 1].x = w->hdr;
}

/* A jump, which takes a sum just before it along. Returns the half of a cell that says where to. */
static uint32_t jt_jmp(JT *w)
{
    uint32_t at;

    if (w->last != NOWHERE && jt_is(w, JI_W_ADD_SID)) {
        JWCell c = w->c[w->last + 1];

        jt_back(w, w->last);
        at = jt_op(w, JI_ADDJMP, 3);
        jt_put(w, at, 0, c.a);
        jt_put(w, at, 1, c.b);
        w->c[at + 2].x = c.k;
    } else {
        at = jt_op(w, JI_JMP, 2);
    }
    return 2 * at + 3;
}

/* Go to a label for good. */
static void jt_goto(JT *w, JTCtl *c)
{
    if (c->op == 0) {
        jt_return(w);
        return;
    }
    jt_moves(w, c, 0);
    jt_label(w, c, jt_jmp(w));
}
static JTCtl *jt_depth(JT *w, uint32_t d) { return &w->ctl[w->nctl - 1 - d]; }

static void jt_br_if(JT *w, uint32_t d)
{
    JTCond q = jt_cond(w);
    JTCtl *c = jt_depth(w, d);
    JTReg reg[CL_COUNT];
    uint32_t over = 0;

    if (c->op != 0 && !jt_moves(w, c, 1)) {
        jt_label(w, c, jt_jump(w, &q, 1));
        return;
    }
    jt_link(w, &over, jt_jump(w, &q, 0));
    memcpy(reg, w->reg, sizeof(reg));
    jt_goto(w, c);
    memcpy(w->reg, reg, sizeof(reg));
    w->last = NOWHERE;
    jt_bind(w, over);
}

static void jt_truncate(JT *w, uint32_t n)
{
    while (w->sp > n) {
        JTVal e = jt_pop_low(w);

        jt_gone(w, &e);
    }
}

static uint32_t jt_leb(JT *w)
{
    uint32_t v = *w->p & 0x7f;
    int s;

    for (s = 7; unlikely(*w->p++ & 0x80); s += 7)
        v |= (uint32_t)(*w->p & 0x7f) << s;
    return v;
}
static uint64_t jt_sleb(JT *w)
{
    uint64_t v = 0;
    int s = 0;
    uint8_t b;

    do {
        b = *w->p++;
        v |= (uint64_t)(b & 0x7f) << s;
        s += 7;
    } while (b & 0x80);
    if (s < 64 && (b & 0x40))
        v |= ~(uint64_t)0 << s;
    return v;
}

static void jt_table(JT *w)
{
    JTVal e = jt_pop_low(w);
    uint32_t n = jt_leb(w), at, i, len = 2 + (n + 2) / 2;
    uint16_t s = 0, more = 0;
    int in;

    if (jt_fresh(w, &e) && (jt_is(w, JI_W_ADD_SID) || jt_is(w, JI_W_ADD_RID)) && (int32_t)w->c[w->last + 1].k == (int16_t)w->c[w->last + 1].k) {
        in = jt_is(w, JI_W_ADD_RID);
        s = w->c[w->last + 1].a;
        more = (uint16_t)w->c[w->last + 1].k;
        jt_undo(w, &e);
    } else if ((in = jt_inreg(w, &e))) {
        jt_use(w, &e);
    } else {
        s = jt_src(w, jt_slot(w, &e), 0);
    }

    jt_settle(w);
    if (!jt_room(w, &w->c, &w->cap, w->n + len, sizeof(*w->c)))
        return;
    at = jt_op(w, in ? JI_TABLE_R : JI_TABLE, len);
    w->c[at + 1].a = s;
    w->c[at + 1].b = more;
    w->c[at + 1].k = n;
    for (i = 0; i <= n; i++) {
        JTCtl *c = jt_depth(w, jt_leb(w));

        if (c->op == 0 || jt_moves(w, c, 1))
            jt_link(w, &c->stub, 2 * at + 4 + i);
        else
            jt_label(w, c, 2 * at + 4 + i);
    }
    for (i = 0; i < w->nctl; i++)
        if (w->ctl[i].stub != 0) {
            jt_forget(w);
            jt_bind(w, w->ctl[i].stub);
            w->ctl[i].stub = 0;
            jt_goto(w, &w->ctl[i]);
        }
    w->dead = 1;
}

/* The byte of a type, and the ones behind it. */
static int jt_heap(JT *w)
{
    int64_t i = (int64_t)jt_sleb(w);

    return i >= 0 ? w->m->types[i].kind : (int)(i & 0x7f);
}
static int jt_type(JT *w)
{
    int t = *w->p++;

    return t == 0x63 || t == 0x64 ? jt_heap(w) : t;
}

static void jt_open(JT *w, uint8_t op)
{
    static const JWVal kinds[] = { JWT_EXNREF, 0x6a, 0x6b, 0x6c, 0x6d, 0x6e, JWT_EXTERNREF, JWT_FUNCREF, 0x71, JWT_NOEXTERN, JWT_NOFUNC, JWT_NOEXN,
                                   0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, JWT_V128, JWT_F64, JWT_F32, JWT_I64, JWT_I32 };
    const uint8_t *q = w->p;
    JTCond cond = { 0 };
    JTCtl *c;
    uint32_t np = 0, nr = 0, i;
    const JWVal *tp = kinds, *tr = kinds;

    if (*q == 0x40) {
        w->p++;
    } else if ((*q & 0xc0) == 0x40) {
        tr = &kinds[jt_type(w) - JWT_EXNREF];
        nr = 1;
    } else {
        const JWType *t = &w->m->types[jt_sleb(w)];

        np = t->np;
        nr = t->nr;
        tp = t->v;
        tr = t->v + np;
    }
    if (op == 0x04)
        cond = jt_cond(w);
    jt_settle_locals(w);
    if (op == 0x03 || op == 0x04)
        jt_settle_top(w, np);
    if (!jt_room(w, &w->ctl, &w->capctl, w->nctl + 1, sizeof(*w->ctl)))
        return;
    i = 0;
    if (op == 0x04) {
        i = jt_jump(w, &cond, 0) + 1;
        w->c[(i - 1) >> 1].h2[(i - 1) & 1] = 0;
    } else if (op == 0x03) {
        jt_forget(w);
        w->loops = 1;
    }
    c = &w->ctl[w->nctl++];
    memset(c, 0, sizeof(*c));
    c->op = op;
    c->np = np;
    c->nr = nr;
    c->tp = tp;
    c->tr = tr;
    c->height = w->sp - np;
    c->base = np != 0 ? w->st[c->height].home : w->top;
    c->start = w->n;
    c->other = i;
    memcpy(c->reg, w->reg, sizeof(c->reg));
}

static void jt_values(JT *w, uint32_t n, const JWVal *t)
{
    for (; n != 0; n--)
        jt_push(w, VS_HOME, (uint8_t)*t++);
}

/* The cells from here on belong to the block on top, which catches. */
static void jt_try(JT *w)
{
    JWTry *t;

    jt_settle(w);
    if (!jt_room(w, &w->tries, &w->captries, w->ntries + 1, sizeof(*w->tries)))
        return;
    t = &w->tries[w->ntries++];
    t->from = w->n;
    t->to = t->first = 0;
    t->outer = w->try;
    w->ctl[w->nctl - 1].try = w->try = w->ntries;
}
/* And the ones from here on do not any more. Nothing is joined with the last one, which would move it out. */
static void jt_try_end(JT *w, const JTCtl *c)
{
    JWTry *t = &w->tries[c->try - 1];

    jt_settle(w);
    t->to = w->n;
    w->try = t->outer;
}
/* A clause of try `t`, behind the ones it has: it starts here. */
static void jt_clause(JT *w, uint32_t t, uint32_t tag, uint32_t vals, uint32_t exn)
{
    uint32_t *at = &w->tries[t - 1].first;
    JWClause *c;

    if (!jt_room(w, &w->clauses, &w->capclauses, w->nclauses + 1, sizeof(*w->clauses)))
        return;
    c = &w->clauses[w->nclauses++];
    c->tag = tag;
    c->to = w->n;
    c->vals = vals;
    c->exn = exn;
    c->next = 0;
    while (*at != 0)
        at = &w->clauses[*at - 1].next;
    *at = w->nclauses;
}

static const JWType *jt_tag(JT *w, uint32_t i) { return &w->m->types[w->m->tags[i]]; }

/* A try_table. Its clauses are jumps with values, which come first: the function jumps over them. */
static void jt_try_table(JT *w)
{
    uint32_t n, sp, over = 0, first, top, k;
    JTReg reg[CL_COUNT];

    jt_open(w, 0x1f);
    n = jt_leb(w);
    first = w->ntries + 1;
    if (w->oom || !jt_room(w, &w->tries, &w->captries, w->ntries + 1, sizeof(*w->tries)))
        return;
    memset(&w->tries[first - 1], 0, sizeof(*w->tries));
    if (n != 0) {
        memcpy(reg, w->reg, sizeof(reg));
        jt_link(w, &over, 2 * jt_op(w, JI_JMP, 2) + 3);
    }
    for (sp = w->sp; n != 0 && !w->oom; n--) {
        uint32_t kind = *w->p++, tag = kind < 2 ? jt_leb(w) : JW_ANY_TAG, d = jt_leb(w);

        jt_forget(w);
        top = w->top;
        if (kind < 2)
            jt_values(w, jt_tag(w, tag)->np, jt_tag(w, tag)->v);
        k = kind & 1 ? jt_push(w, VS_HOME, JWT_EXNREF)->home : JW_NO_SLOT;
        jt_clause(w, first, tag, top, k);
        if (w->oom)
            return;
        jt_goto(w, jt_depth(w, d + 1));
        jt_truncate(w, sp);
    }
    if (over != 0) {
        jt_bind(w, over);
        memcpy(w->reg, reg, sizeof(reg));
    }
    k = w->tries[first - 1].first;
    jt_try(w);
    w->tries[first - 1].first = k;
}

/* The body of a `try`, or one of its handlers, is over. */
static void jt_leave(JT *w, JTCtl *c)
{
    if (c->op == 0x06 || c->op == 0x1f)
        jt_try_end(w, c);
    if (w->dead)
        return;
    /* the exception lies below what a handler leaves */
    if (c->op == 0x07)
        jt_moves(w, c, 0);
    else
        jt_settle_top(w, c->nr);
}

/* A handler of a `try`; the exception stays on the stack below what it works with, for `rethrow`. */
static void jt_handler(JT *w, uint32_t tag)
{
    JTCtl *c = &w->ctl[w->nctl - 1];
    uint32_t exn;

    jt_leave(w, c);
    if (!w->dead)
        jt_link(w, &c->chain, jt_jmp(w));
    c->op = 0x07;
    jt_truncate(w, c->height);
    jt_forget(w);
    w->dead = 0;
    exn = jt_push(w, VS_HOME, JWT_EXNREF)->home;
    jt_clause(w, c->try, tag, w->top, exn);
    if (tag != JW_ANY_TAG)
        jt_values(w, jt_tag(w, tag)->np, jt_tag(w, tag)->v);
}

/* The end of a `try` without handlers: what it throws is for the tries around the block at depth `d`, or for that one. */
static void jt_end(JT *w);
static void jt_delegate(JT *w, uint32_t d)
{
    JTCtl *c = &w->ctl[w->nctl - 1];
    uint32_t i, outer = 0;

    for (i = w->nctl - 1 - d; i-- > 0 && outer == 0;)
        if (w->ctl[i].op == 0x06 || w->ctl[i].op == 0x1f)
            outer = w->ctl[i].try;
    jt_try_end(w, c);
    w->tries[c->try - 1].outer = outer;
    c->op = 0x02;
    jt_end(w);
}

static void jt_else(JT *w)
{
    JTCtl *c = &w->ctl[w->nctl - 1];

    if (!w->dead) {
        jt_settle_top(w, c->nr);
        jt_link(w, &c->chain, jt_jmp(w));
    }
    jt_bind(w, c->other);
    c->other = 0;
    c->op = 0x05;
    jt_truncate(w, c->height);
    jt_values(w, c->np, c->tp);
    memcpy(w->reg, c->reg, sizeof(c->reg));
    w->last = NOWHERE;
    w->dead = 0;
}

static void jt_end(JT *w)
{
    JTCtl *c = &w->ctl[--w->nctl];

    if (c->op == 0x06 || c->op == 0x1f || (c->op == 0x07 && !w->dead))
        jt_leave(w, c);
    else if ((c->chain | c->other) == 0)
        return;
    else if (!w->dead)
        jt_settle_top(w, c->nr);
    if (w->dead && (c->chain | c->other) == 0)
        return;
    jt_bind(w, c->chain);
    jt_bind(w, c->other);
    jt_truncate(w, c->height);
    jt_values(w, c->nr, c->tr);
    jt_forget(w);
    w->dead = 0;
}

/* ---- locals, calls, and what else there is ---- */

static void jt_get_local(JT *w, uint32_t i)
{
    JTVal *e = jt_push(w, VS_LOCAL, w->ltype[i]);

    e->loc = i;
    e->prev = w->lref[i];
    w->lref[i] = w->sp;
}

static void jt_set_local(JT *w, uint32_t i, int stays)
{
    JTVal e = jt_pop_low(w);
    JTReg *g = &w->reg[jt_class(e.type)];
    uint32_t s = w->lslot[i];

    if (e.kind != VS_LOCAL || e.loc != i) {
        int in;

        /* what was read before keeps the old value */
        while (w->lref[i] != 0)
            jt_settle_entry(w, w->lref[i] - 1);
        in = jt_inreg(w, &e);
        if (e.low) {
            if (in)
                jt_use(w, &e);
            jt_store(w, &e, s);
            in = 0;                 /* the register has more than the local */
        } else if (in && e.kind == VS_HOME && g->at != NOWHERE && g->at == w->last && s < 65535) {
            w->c[g->at + 1].hw[g->k] = (uint16_t)s;
            jt_wrote(w, s);
        } else {
            jt_store(w, &e, s);
        }
        jt_gone(w, &e);
        if (in) {
            g->at = NOWHERE;
            g->loc = s;
        }
    }
    if (!stays)
        return;
    if (e.kind == VS_CONST)
        jt_pushc(w, e.type, e.v);
    else
        jt_get_local(w, i);
}

/* The arguments of a call are where they have to be; returns the slot of the first one. */
static uint32_t jt_args(JT *w, uint32_t n)
{
    jt_settle_top(w, n);
    return n != 0 ? w->st[w->sp - n].home : w->top;
}

/* A call of the function at `f`, or of one with type `f` in table `tab`, or on the stack for op 5; `op` as in the module. */
static void jt_call(JT *w, uint32_t op, uint32_t f, uint32_t tab)
{
    int ind = op & 1, tail = op & 2, ref = op & 4;
    const JWModule *m = w->m;
    const JWType *t = &m->types[ind ? f : m->ftype[f]];
    uint32_t at, args, idx = 0;
    uint16_t s = 0;

    if (ind) {
        JTVal e = jt_pop_low(w);

        idx = jt_slot(w, &e);
        args = jt_args(w, t->np);
        s = jt_src(w, idx, 0);
    } else {
        args = jt_args(w, t->np);
    }
    at = jt_op(w, ref ? tail ? JI_TCALLR : JI_CALLR : ind ? tail ? JI_TCALLI : JI_CALLI : tail ? JI_TCALL : JI_CALL, tail ? 4 : 3);
    if (ind) {
        w->c[at + 1].a = s;
        w->c[at + 1].k = ref ? 0 : jw_off_tab(m, tab);
    }
    w->c[at + 2].x = args;
    w->c[at + 2].y = ind ? jw_off_sig(m, f) : f;
    if (tail) {
        w->c[at + 3].x = w->hdr;
        w->c[at + 3].y = w->top - args;
        w->dead = 1;
        return;
    }
    jt_truncate(w, w->sp - t->np);
    jt_forget(w);
    jt_values(w, t->nr, t->v + t->np);
    if (t->nr == 1 && t->v[t->np] != JWT_V128)
        w->reg[jt_class((int)jw_kind(t->v[t->np]))].home = args;
}

/* An instruction that is done by jw_other, with `n` operands; `type`: of its result, or 0. */
static void jt_function(JT *w, uint32_t ji, uint32_t op, uint32_t n, uint32_t i, uint32_t j, int type)
{
    uint32_t a = jt_args(w, n), at = jt_op(w, ji, 3);

    w->c[at + 1].x = a;
    w->c[at + 1].y = op;
    w->c[at + 2].x = i;
    w->c[at + 2].y = j;
    jt_truncate(w, w->sp - n);
    jt_forget(w);
    if (type != 0)
        jt_push(w, VS_HOME, type);
}
static void jt_other(JT *w, uint32_t op, uint32_t n, uint32_t i, uint32_t j, int type) { jt_function(w, JI_OTHER, op, n, i, j, type); }

static void jt_index(JT *w, const JWLimits *l, uint32_t depth, uint32_t trap);
static void jt_numeric(JT *w, uint32_t op);
static void jt_prefixed(JT *w)
{
    uint32_t op = jt_leb(w), i = 0, j = 0, trap = op < 12 ? JWTR_MEMORY : JWTR_TABLE_ACCESS;
    const JWLimits *l = NULL;

    if (op < 8) {
        jt_unary(w, (op & 2 ? JI_D_SAT_I32_S : JI_F_SAT_I32_S) + 4 * ((op & 1) | (op >> 1 & 2)), op >= 4 ? JWT_I64 : JWT_I32);
        return;
    }
    i = jt_leb(w);
    if (op == 8 || op == 10 || op == 12 || op == 14)
        j = jt_leb(w);
    if (op >= 14)
        l = &w->m->tables[i].lim;
    else if (op == 10 || op == 11)
        l = &w->m->mems[i];
    else if (op == 8 || op == 12)
        l = op == 8 ? &w->m->mems[j] : &w->m->tables[j].lim;
    if (op == 10 || op == 14) {
        const JWLimits *from = op == 10 ? &w->m->mems[j] : &w->m->tables[j].lim;

        jt_index(w, l->wide ? from : l, 0, trap);
        jt_index(w, from, 1, trap);
    } else if (op == 11 || op == 15 || op == 17) {
        jt_index(w, l, 0, op == 15 ? 0 : trap);
    }
    if (l != NULL && op != 15 && op != 16)
        jt_index(w, l, 2, trap);
    jt_other(w, op, op == 9 || op == 13 || op == 16 ? 0 : op == 15 ? 2 : 3, i, j, op == 15 || op == 16 ? JWT_I32 : 0);
    if ((op == 15 || op == 16) && l->wide)
        jt_numeric(w, op == 15 ? 0xac : 0xad);
}

#if QJS_WASM_GC
/* The type an instruction asks for, as the module's. */
static JWVal jt_cast_type(JT *w, int null)
{
    int64_t i = (int64_t)jt_sleb(w);

    return (i >= 0 ? w->m->types[i].kind | (w->m->types[i].canon + 1) << JWR_SHIFT : (uint32_t)i & 0x7f) | (null ? 0 : JWR_NONNULL);
}
static void jt_gc(JT *w)
{
    uint32_t op = jt_leb(w), i = 0, j = 0, n;
    int type = 0;

    if (op == 24 || op == 25) {                 /* br_on_cast, br_on_cast_fail */
        uint32_t flags = *w->p++, d = jt_leb(w);

        jt_sleb(w);
        i = jt_cast_type(w, flags & 2);
        type = w->st[w->sp - 1].type;
        jt_function(w, JI_GCOP, 24, 1, i, op == 25, type);
        jt_push(w, VS_HOME, JWT_I32);
        jt_br_if(w, d);
        return;
    }
    if (op >= 20 && op <= 23) {
        i = jt_cast_type(w, op & 1);
        jt_function(w, JI_GCOP, op & ~1u, 1, i, 0, op < 22 ? JWT_I32 : (int)jw_kind(i));
        return;
    }
    if (op <= 19 && op != 15) {
        i = jt_leb(w);
        type = w->m->types[i].kind;
    }
    if ((op >= 2 && op <= 5) || (op >= 8 && op <= 10) || (op >= 17 && op <= 19))
        j = jt_leb(w);
    switch (op) {
    case 0: n = w->m->types[i].np; break;
    case 1: n = 0; break;
    case 2: case 3: case 4: n = 1; type = (int)jw_kind(jw_field_type(w->m->types[i].v[j])); break;
    case 8: n = j; break;
    case 11: case 12: case 13: n = 2; type = (int)jw_kind(jw_field_type(w->m->types[i].v[0])); break;
    case 5: n = 2; type = 0; break;
    case 6: case 9: case 10: n = 2; break;
    case 14: n = 3; type = 0; break;
    case 16: case 18: case 19: n = 4; type = 0; break;
    case 17: n = 5; type = 0; break;
    default: n = 1; type = op == 26 ? JWT_ANYREF : op == 27 ? JWT_EXTERNREF : op == 28 ? JWT_I31REF : op == 7 ? JWT_ARRAY : JWT_I32; break;
    }
    jt_function(w, JI_GCOP, op, n, i, j, type);
}
#endif

static void jt_global(JT *w, uint32_t i, int set)
{
    const JWGlobalT *g = &w->m->globals[i];
    uint32_t at, op = g->shared ? JI_GC_GET32 : JI_GL_GET32, v = g->type == JWT_V128;

    if (!set) {
        at = jt_op(w, op + (v ? 2 : g->type != JWT_I32 && g->type != JWT_F32), 2);
        w->c[at + 1].k = jw_off_global(w->m, i);
        jt_out_slot(w, at, 1, g->type);
    } else if (jw_is_ref(g->type)) {
        jt_other(w, JWOT_GLOBSET, 1, i, 0, 0);
    } else {
        JTVal e = jt_pop(w);
        int in = jt_class(e.type) == CL_R && jt_inreg(w, &e);
        uint16_t s = 0;

        if (op == JI_GL_GET32 && e.type == JWT_I32 && in && w->last != NOWHERE) {
            uint32_t k = w->undolast;
            JWCell c = w->c[w->last + 1];

            if (jt_fresh(w, &e) && jt_is(w, JI_W_ADD_SID)) {
                jt_undo(w, &e);
                at = jt_op(w, JI_GL_SETA, 3);
                w->c[at + 1].a = c.a;
                w->c[at + 1].k = jw_off_global(w->m, i);
                w->c[at + 2].x = c.k;
                jt_gone(w, &e);
                return;
            }
            /* the global, less a number, to a local and back */
            if (e.kind == VS_LOCAL && w->last == w->undo && k != NOWHERE && k + 2 == w->last && w->c[k].u == JW_OPC(JI_GL_GET32).u &&
                w->c[k + 1].k == jw_off_global(w->m, i) && c.b == w->lslot[e.loc] && (jt_is(w, JI_W_SUB_RID) || jt_is(w, JI_W_ADD_RID))) {
                uint32_t v = jt_is(w, JI_W_SUB_RID) ? 0 - c.k : c.k;

                jt_back(w, k);
                at = jt_op(w, JI_GL_STEP, 3);
                w->c[at + 1].b = c.b;
                w->c[at + 1].k = jw_off_global(w->m, i);
                w->c[at + 2].x = v;
                return;
            }
        }

        if (in)
            jt_use(w, &e);
        else
            s = jt_src(w, jt_slot(w, &e), 0);
        jt_gone(w, &e);
        at = jt_op(w, op + (v ? 5 : in ? 4 : 3), 2);
        w->c[at + 1].b = s;
        w->c[at + 1].k = jw_off_global(w->m, i);
    }
}

static void jt_select(JT *w)
{
    JTVal c, b, a;
    int in, cmp = !w->wide && w->st[w->sp - 2].type != JWT_V128 && jt_iscmp(w) && w->cmp.cls <= TU && w->cmp.form != 2;
    uint16_t sa, sb, sc = 0;
    uint32_t at;

    if (cmp) {
        JTCond q = jt_cond(w);

        b = jt_pop(w);
        a = jt_pop(w);
        sa = jt_src(w, jt_slot(w, &a), 0);
        sb = jt_src(w, jt_slot(w, &b), 1);
        jt_gone(w, &a);
        jt_gone(w, &b);
        at = jt_op(w, (q.cls == TW ? JI_W_EQ_CSS : JI_U_EQ_CSS) + 4 * q.op + (q.form < 3 ? q.form : q.form - 1u), 3);
        jt_put(w, at, 0, sa);
        jt_put(w, at, 1, sb);
        jt_put(w, at, 3, (uint16_t)q.a);
        w->c[at + 2].u = q.form < 3 ? q.b : q.v;
        jt_out_slot(w, at, 2, a.type);
        return;
    }
    c = jt_pop_low(w);
    b = jt_pop(w);
    a = jt_pop(w);
    in = b.type != JWT_V128 && jt_inreg(w, &c);
    sa = jt_src(w, jt_slot(w, &a), 0);
    sb = jt_src(w, jt_slot(w, &b), 1);
    if (in)
        jt_use(w, &c);
    else
        sc = jt_src(w, jt_slot(w, &c), 2);
    jt_gone(w, &a);
    jt_gone(w, &b);
    jt_gone(w, &c);
#if QJS_WASM_SIMD
    if (a.type == JWT_V128)
        at = jt_op(w, JI_VSELECT, 2);
    else
#endif
        at = jt_op(w, in ? JI_SEL_R : JI_SEL_S, 2);
    jt_put(w, at, 0, sa);
    jt_put(w, at, 1, sb);
    jt_put(w, at, 3, sc);
    if (a.type == JWT_V128)
        jt_out(w, at, 2, a.type, 0);
    else
        jt_out_slot(w, at, 2, a.type);
}

/* What stands behind an access: how it is aligned, maybe the memory, and the offset, which is returned. */
static uint32_t jt_memarg(JT *w)
{
    uint64_t v = 0;
    int s = 0;

    if (!w->m->mems[jt_leb(w) & 0x40 ? jt_leb(w) : 0].wide)
        return jt_leb(w);
    do {
        v |= (uint64_t)(*w->p & 0x7f) << s;
        s += 7;
    } while (*w->p++ & 0x80);
    return jw_clamp(v);
}
/* The memory the access at `p` names. */
static uint32_t jt_memory(JT *w, const uint8_t *p)
{
    const uint8_t *old = w->p;
    uint32_t i;

    w->p = p;
    i = jt_leb(w) & 0x40 ? jt_leb(w) : 0;
    w->p = old;
    return i;
}
static void jt_use_memory(JT *w, uint32_t i)
{
    uint32_t at = jt_op(w, JI_MEMORY, 2);

    w->c[at + 1].k = jw_off_mem(w->m, i);
}

/* The entry `depth` below the highest one is an address, an index or a size for what `l` describes. It has 32 bits from here on, or traps; with
   `trap` 0 a larger one becomes the largest number, which nothing can grow by. */
static void jt_index(JT *w, const JWLimits *l, uint32_t depth, uint32_t trap)
{
    uint32_t i = w->sp - 1 - depth, at;
    JTVal *e = &w->st[i];
    JTReg *g = &w->reg[CL_R];
    uint16_t s;

    if (!l->wide)
        return;
    if (e->kind != VS_CONST || e->v >> 32 != 0) {
        if (trap == 0 || e->kind == VS_CONST)
            jt_settle_entry(w, i);
        if (g->home == e->home) {               /* the slot is read here, so it has to be written */
            g->at = NOWHERE;
            if (trap == 0)
                g->home = NOWHERE;
        }
        s = jt_src(w, e->kind == VS_LOCAL ? w->lslot[e->loc] : e->home, 0);
        at = jt_op(w, JI_INDEX, 2);
        w->c[at + 1].a = s;
        w->c[at + 1].k = trap;
    }
    e->type = JWT_I32;
}

/* The address of an access is popped: its slot, and whether it is in the register (1), or the sum in the next cell (2: with a number, 3: with
   another slot), which goes there with jt_sum. */
static uint16_t jt_addr(JT *w, const JTVal *a, int *in, int sums)
{
    uint16_t s = 0;

    if (sums != 0 && jt_fresh(w, a)) {
        const JWCell *c = &w->c[w->last];
        int form = jt_is(w, JI_W_ADD_SID) ? 2 : sums == 3 && (jt_is(w, JI_W_ADD_SSD) || jt_is(w, JI_W_SHLADD_SD)) ? 3 : 0;

        if (form != 0) {
            *in = form;
            s = c[1].a;
            if (form == 2) {
                w->sum.u = c[1].k;
            } else {
                w->sum.u = c[1].b;
                w->sum.b = jt_is(w, JI_W_SHLADD_SD) ? c[1].d & 31 : 0;
            }
            jt_undo(w, a);
            return s;
        }
    }
    *in = jt_inreg(w, a);
    if (*in)
        jt_use(w, a);
    else
        s = jt_src(w, jt_slot(w, a), 0);
    jt_gone(w, a);
    return s;
}

static void jt_load(JT *w, uint32_t base, int type)
{
    JTVal a;
    uint32_t off, at;
    uint16_t s;
    int in;

    off = jt_memarg(w);
    a = jt_pop_low(w);
    if (jt_fresh(w, &a) && (jt_is(w, JI_W_SHL_SID) || jt_is(w, JI_W_SHL_RID))) {
        static const uint16_t moved[][2] = { { JI_LD32_S, JI_LDY32_S }, { JI_LD64_S, JI_LDY64_S }, { JI_LDF_S, JI_LDYF_S }, { JI_LDD_S, JI_LDYD_S }, { JI_LD16U_S, JI_LDY16U_S } };
        JWCell c = w->c[w->last + 1];
        uint32_t i;

        for (i = 0; i < countof(moved); i++)
            if (moved[i][0] == base) {
                base = moved[i][1] + 2 * (uint32_t)jt_is(w, JI_W_SHL_RID) + 1;
                jt_undo(w, &a);
                jt_mark(w, type);
                at = jt_op(w, base, 3);
                w->c[at + 1].a = c.a;
                w->c[at + 1].k = off;
                w->c[at + 2].x = c.k & 31;
                jt_out(w, at, 1, type, base);
                return;
            }
    }
    s = jt_addr(w, &a, &in, jt_same(base + 1, base + 6) ? 2 : 3);
    base += 2 * (uint32_t)in + 1;
    jt_mark(w, type);
    at = jt_op(w, base, in >= 2 ? 3 : 2);
    if (in >= 2)
        w->c[at + 2] = w->sum;
    w->c[at + 1].a = s;
    w->c[at + 1].k = off;
    jt_out(w, at, 1, type, base);
}

static void jt_store_op(JT *w, uint32_t base)
{
    uint32_t off, at, op;
    uint16_t s, sv = 0;
    JTVal a, v;
    int in, cl, vin;

    off = jt_memarg(w);
    v = jt_pop_low(w);
    if (base == JI_ST32_SS && jt_fresh(w, &v) && (jt_is(w, JI_W_ADD_SID) || jt_is(w, JI_W_ADD_RID))) {
        JWCell c = w->c[w->last + 1];

        op = jt_is(w, JI_W_ADD_RID) ? JI_ST32_RA : JI_ST32_SA;
        jt_undo(w, &v);
        a = jt_pop_low(w);
        s = jt_src(w, jt_slot(w, &a), 1);
        jt_gone(w, &a);
        at = jt_op(w, op, 3);
        w->c[at + 1].a = s;
        w->c[at + 1].b = c.a;
        w->c[at + 1].k = off;
        w->c[at + 2].x = c.k;
        return;
    }
    a = jt_pop_low(w);
    cl = jt_class(v.type);
    s = jt_addr(w, &a, &in, 2);
    vin = jt_inreg(w, &v) && !(cl == CL_R && in == 1);
    op = base + (in == 2 ? 5 : (uint32_t)in);
    if (vin) {
        jt_use(w, &v);
        op = cl == CL_F ? JI_STF_SR + (uint32_t)in : cl == CL_D ? JI_STD_SR + (uint32_t)in : base + (in == 2 ? 6 : 2);
    } else if (v.kind == VS_CONST && (base == JI_ST8_SS || base == JI_ST16_SS ||
                                      (base == JI_ST32_SS ? (int64_t)(int32_t)v.v : (int64_t)v.v) == (int16_t)v.v)) {
        sv = (uint16_t)v.v;
        op = base + (in == 2 ? 7 : 3 + (uint32_t)in);
    } else {
        sv = jt_src(w, jt_slot(w, &v), 1);
    }
    jt_gone(w, &v);
    at = jt_op(w, op, in == 2 ? 3 : 2);
    if (in == 2)
        w->c[at + 2] = w->sum;
    w->c[at + 1].a = s;
    w->c[at + 1].b = sv;
    w->c[at + 1].k = off;
}

/* The numeric instructions, 0x45 to 0xc4. */
static void jt_numeric(JT *w, uint32_t op)
{
    static const uint16_t u32[] = { JI_W_CLZ_S, JI_W_CTZ_S, JI_W_POP_S }, u64[] = { JI_U_CLZ_S, JI_U_CTZ_S, JI_U_POP_S };
    static const struct { uint16_t op; uint8_t type; } conv[] = {
        { 0, JWT_I32 }, { JI_F_TO_I32_S, JWT_I32 }, { JI_F_TO_U32_S, JWT_I32 }, { JI_D_TO_I32_S, JWT_I32 }, { JI_D_TO_U32_S, JWT_I32 },
        { JI_U_SX32_S, JWT_I64 }, { 0, JWT_I64 }, { JI_F_TO_I64_S, JWT_I64 }, { JI_F_TO_U64_S, JWT_I64 }, { JI_D_TO_I64_S, JWT_I64 }, { JI_D_TO_U64_S, JWT_I64 },
        { JI_F_OF_I32_S, JWT_F32 }, { JI_F_OF_U32_S, JWT_F32 }, { JI_F_OF_I64_S, JWT_F32 }, { JI_F_OF_U64_S, JWT_F32 }, { JI_DEMOTE_S, JWT_F32 },
        { JI_D_OF_I32_S, JWT_F64 }, { JI_D_OF_U32_S, JWT_F64 }, { JI_D_OF_I64_S, JWT_F64 }, { JI_D_OF_U64_S, JWT_F64 }, { JI_PROMOTE_S, JWT_F64 },
        { 0, JWT_I32 }, { 0, JWT_I64 }, { 0, JWT_F32 }, { 0, JWT_F64 },
        { JI_W_SX8_S, JWT_I32 }, { JI_W_SX16_S, JWT_I32 }, { JI_U_SX8_S, JWT_I64 }, { JI_U_SX16_S, JWT_I64 }, { JI_U_SX32_S, JWT_I64 },
    };

    if (op == 0x45 || op == 0x50) {
        jt_eqz(w, op == 0x45 ? TW : TU);
    } else if (op < 0x50) {
        jt_compare(w, TW, op - 0x46);
    } else if (op < 0x5b) {
        jt_compare(w, TU, op - 0x51);
    } else if (op < 0x67) {
        jt_compare(w, op < 0x61 ? TF : TD, (op - 0x5b) % 6);
    } else if (op < 0x8b) {
        int wide = op >= 0x79, k = (int)(op - (wide ? 0x79 : 0x67)) - 3;

        if (k < 0)
            jt_unary(w, wide ? u64[k + 3] : u32[k + 3], wide ? JWT_I64 : JWT_I32);
        else
            jt_binary(w, (wide ? JI_U_ADD_SS : JI_W_ADD_SS) + 10 * (uint32_t)k, wide ? TU : TW, wide ? JWT_I64 : JWT_I32,
                      k == 0 || k == 2 || (k >= 7 && k <= 9));
    } else if (op < 0xa7) {
        int wide = op >= 0x99, k = (int)(op - (wide ? 0x99 : 0x8b));

        if (k < 7) {
            jt_unary(w, (wide ? JI_D_ABS_S : JI_F_ABS_S) + 4 * (uint32_t)k, wide ? JWT_F64 : JWT_F32);
        } else if (k < 13) {
            jt_binary(w, (wide ? JI_D_ADD_SS : JI_F_ADD_SS) + 10 * (uint32_t)(k - 7), wide ? TD : TF, wide ? JWT_F64 : JWT_F32, k == 7 || k == 9);
        } else {
            JTVal b = jt_pop(w), a = jt_pop(w);
            uint16_t sa = jt_src(w, jt_slot(w, &a), 0), sb = jt_src(w, jt_slot(w, &b), 1);
            uint32_t at = jt_op(w, wide ? JI_D_COPYSIGN : JI_F_COPYSIGN, 2);

            jt_gone(w, &a);
            jt_gone(w, &b);
            jt_put(w, at, 0, sa);
            jt_put(w, at, 1, sb);
            jt_out(w, at, 2, a.type, 0);
        }
    } else {
        JTVal *e = &w->st[w->sp - 1];

        if (conv[op - 0xa7].op != 0) {
            jt_unary(w, conv[op - 0xa7].op, conv[op - 0xa7].type);
        } else {
            if (e->low)
                jt_settle_entry(w, w->sp - 1);
            e->type = conv[op - 0xa7].type;                 /* the same bits, */
            if (op == 0xa7 || op == 0xbc) {                 /* or half of them */
                e->low = e->kind != VS_CONST;
                e->v = (uint32_t)e->v;
            }
        }
    }
}

#if QJS_WASM_SIMD
/* The first instruction for each operation that has a number only. */
static const uint16_t jt_vops[256] = {
#define X(n) [n] = JI_VH##n##_SS,
    JW_VHOT(X)
#undef X
#define X(n) [n] = JI_VB##n,
    JW_VCOLD(X)
    JW_VNARROW(X)
#undef X
#define X(n) [n] = JI_VU##n,
    JW_VUN(X)
#undef X
#define X(n) [n] = JI_VS##n##_S,
    JW_VSHIFT(X)
#undef X
#define X(n) [n] = JI_VI##n,
    JW_VTEST(X)
#undef X
};

/* What is behind the prefix 0xfd. */
static void jt_simd(JT *w)
{
    /* the plain operations the relaxed ones are; 0: more than one */
    static const uint8_t plain[] = { 14, 248, 249, 252, 253, 0, 0, 0, 0, 82, 82, 82, 82, 232, 233, 244, 245, 130, 0, 0 };
    uint32_t op = jt_leb(w), at, i, base;
    uint16_t sa, sb = 0, sc = 0;
    JTVal a, b, c;
    int in;

    if (op <= 10 || op == 92 || op == 93) {
        if (op == 0) {
            jt_load(w, JI_VLD0_S, JWT_V128);
            return;
        }
        i = jt_memarg(w);
        a = jt_pop_low(w);
        base = JI_VLD1_S + 4 * (op <= 10 ? op - 1 : op - 92 + 10);
        in = jt_fresh(w, &a) && jt_is(w, JI_W_ADD_SID);
        if (in) {
            sa = w->c[w->last + 1].a;
            w->sum.u = w->c[w->last + 1].k;
            jt_undo(w, &a);
        } else {
            sa = jt_src(w, jt_slot(w, &a), 0);
            jt_gone(w, &a);
        }
        base += 2 * (uint32_t)in + 1;
        at = jt_op(w, base, 2 + (uint32_t)in);
        if (in)
            w->c[at + 2] = w->sum;
        w->c[at + 1].a = sa;
        w->c[at + 1].k = i;
        jt_out(w, at, 1, JWT_V128, base);
        return;
    }
    if (op == 11) {
        i = jt_memarg(w);
        b = jt_pop(w);
        a = jt_pop(w);
        sa = jt_addr(w, &a, &in, 0);
        base = JI_VST_SS + (uint32_t)in;
        if (jt_inreg(w, &b)) {
            jt_use(w, &b);
            base += 2;
        } else {
            sb = jt_src(w, jt_slot(w, &b), 1);
        }
        jt_gone(w, &b);
        at = jt_op(w, base, 2);
        jt_put(w, at, 0, sa);
        jt_put(w, at, 1, sb);
        w->c[at + 1].k = i;
        return;
    }
    if (op == JWO_V128_CONST || op == 13) {
        if (op == 13) {
            b = jt_pop(w);
            a = jt_pop(w);
            sa = jt_src(w, jt_slot(w, &a), 0);
            sb = jt_src(w, jt_slot(w, &b), 1);
            jt_gone(w, &a);
            jt_gone(w, &b);
            at = jt_op(w, JI_VSHUFFLE, 4);
            jt_put(w, at, 0, sa);
            jt_put(w, at, 1, sb);
        } else {
            at = jt_op(w, JI_VCONST, 4);
        }
        memcpy(&w->c[at + 2], w->p, 16);
        w->p += 16;
        jt_out(w, at, op == 13 ? 2 : 1, JWT_V128, 0);
        return;
    }
    if (op >= 15 && op <= 20) {
        a = jt_pop(w);
        in = jt_inreg(w, &a);
        sa = 0;
        if (in)
            jt_use(w, &a);
        else
            sa = jt_src(w, jt_slot(w, &a), 0);
        jt_gone(w, &a);
        at = jt_op(w, JI_VSPLAT8_S + 2 * (op - 15) + (uint32_t)in, 2);
        jt_put(w, at, 0, sa);
        jt_out(w, at, 2, JWT_V128, 0);
        return;
    }
    if (op >= 21 && op <= 34) {
        static const struct { uint16_t op; uint8_t type; } lane[] = {
            { JI_VGET8S, JWT_I32 }, { JI_VGET8U, JWT_I32 }, { JI_VPUT8, 0 }, { JI_VGET16S, JWT_I32 }, { JI_VGET16U, JWT_I32 }, { JI_VPUT16, 0 },
            { JI_VGET32, JWT_I32 }, { JI_VPUT32, 0 }, { JI_VGET64, JWT_I64 }, { JI_VPUT64, 0 }, { JI_VGETF, JWT_F32 }, { JI_VPUT32, 0 },
            { JI_VGETD, JWT_F64 }, { JI_VPUT64, 0 },
        };
        int type = lane[op - 21].type;

        i = *w->p++;
        if (type == 0) {
            b = jt_pop(w);
            sb = jt_src(w, jt_slot(w, &b), 1);
            jt_gone(w, &b);
        }
        a = jt_pop(w);
        sa = jt_src(w, jt_slot(w, &a), 0);
        jt_gone(w, &a);
        at = jt_op(w, lane[op - 21].op, 2);
        jt_put(w, at, 0, sa);
        jt_put(w, at, 1, type == 0 ? sb : (uint16_t)i);
        jt_put(w, at, 3, (uint16_t)i);
        jt_out(w, at, 2, type != 0 ? type : JWT_V128, 0);
        return;
    }
    if (op >= 84 && op <= 91) {
        uint32_t off, lane, to;

        off = jt_memarg(w);
        lane = *w->p++;
        b = jt_pop(w);
        a = jt_pop(w);
        sa = jt_src(w, jt_slot(w, &a), 0);
        sb = jt_src(w, jt_slot(w, &b), 1);
        jt_gone(w, &a);
        jt_gone(w, &b);
        at = jt_op(w, JI_VLL1 + 2 * ((op - 84) & 3) + (op >= 88), 3);
        jt_put(w, at, 0, sa);
        jt_put(w, at, 1, sb);
        w->c[at + 1].k = off;
        w->c[at + 2].x = lane;
        if (op < 88) {
            to = jt_push(w, VS_HOME, JWT_V128)->home;
            w->c[at + 2].y = to;
            jt_wrote(w, to);
            memset(&w->reg[CL_V], 0xff, sizeof(JTReg));
            w->reg[CL_V].home = to;
        }
        return;
    }
    if (op >= JV_SWIZZLE && plain[op - JV_SWIZZLE] != 0)
        op = plain[op - JV_SWIZZLE];
    if (jw_vsig[op] == 't') {
        c = jt_pop(w);
        b = jt_pop(w);
        a = jt_pop(w);
        sa = jt_src(w, jt_slot(w, &a), 0);
        sb = jt_src(w, jt_slot(w, &b), 1);
        sc = jt_src(w, jt_slot(w, &c), 2);
        jt_gone(w, &a);
        jt_gone(w, &b);
        jt_gone(w, &c);
        at = jt_op(w, op == 82 ? JI_VBITSEL : op == JV_LAST ? JI_VDOTADD : JI_VMADD4 + (op - 0x105), 2);
        jt_put(w, at, 0, sa);
        jt_put(w, at, 1, sb);
        jt_put(w, at, 2, sc);
        jt_out(w, at, 3, JWT_V128, 0);
        return;
    }
    if (jw_vsig[op] == 'b') {
        b = jt_pop(w);
        a = jt_pop(w);
        base = op < 256 ? jt_vops[op] : JI_VDOT;
        i = 0;
        if (base < JI_VB14) {
            /* either may be in the register */
            i = jt_pair(w, -1, 0, &a, &b, &sa, &sb);
            at = jt_op(w, base + 2 * i + 1, 2);
            jt_put(w, at, 0, sa);
            jt_put(w, at, 1, sb);
            jt_out(w, at, 2, JWT_V128, base + 2 * i + 1);
            return;
        }
        in = base >= JI_VB101 && base <= JI_VB134 && jt_inreg(w, &a);
        sa = 0;
        if (in)
            jt_use(w, &a);
        else
            sa = jt_src(w, jt_slot(w, &a), 0);
        base += (uint32_t)in;
        sb = jt_src(w, jt_slot(w, &b), 1);
        jt_gone(w, &a);
        jt_gone(w, &b);
        at = jt_op(w, base, 2);
        jt_put(w, at, 0, sa);
        jt_put(w, at, 1, sb);
        jt_out(w, at, 2, JWT_V128, 0);
        return;
    }
    base = jt_vops[op];
    if (jw_vsig[op] == 's')
        b = jt_pop(w);
    a = jt_pop(w);
    in = jw_vsig[op] == 's' && b.kind == VS_CONST && jt_inreg(w, &a);
    sa = 0;
    if (in)
        jt_use(w, &a);
    else
        sa = jt_src(w, jt_slot(w, &a), 0);
    base += (uint32_t)in;
    if (jw_vsig[op] == 's') {
        if (b.kind == VS_CONST) {
            sb = b.v & 127;             /* only the bits below the size of a lane count */
            base++;
        } else {
            sb = jt_src(w, jt_slot(w, &b), 1);
        }
        jt_gone(w, &b);
    }
    jt_gone(w, &a);
    at = jt_op(w, base, 2);
    jt_put(w, at, 0, sa);
    jt_put(w, at, 1, sb);
    jt_out(w, at, 2, jw_vsig[op] == 'i' ? JWT_I32 : JWT_V128, 0);
}
#endif

static void jt_block(JT *w)
{
    if ((*w->p & 0xc0) == 0x40)
        jt_type(w);
    else
        jt_sleb(w);
}

/* br_on_null and br_on_non_null: a jump that has the reference only when there is one. */
static void jt_br_null(JT *w, int with)
{
    uint32_t d = jt_leb(w), at, home;
    uint16_t s;
    int type;

    jt_settle_top(w, 1);
    jt_forget(w);
    type = w->st[w->sp - 1].type;
    home = w->st[w->sp - 1].home;
    s = jt_src(w, home, 0);
    at = jt_op(w, JI_ISNULL_S + 1, 2);
    jt_put(w, at, 0, s);
    jt_out(w, at, 2, JWT_I32, JI_ISNULL_S + 1);
    if (with) {
        jt_numeric(w, 0x45);
        jt_br_if(w, d);
        jt_truncate(w, w->sp - 1);
        return;
    }
    /* the jump has the entries below it */
    w->st[w->sp - 2] = w->st[w->sp - 1];
    w->sp--;
    w->clean = w->clean > w->sp ? w->sp : w->clean;
    jt_br_if(w, d);
    w->top = home;
    jt_push(w, VS_HOME, type);
}

/* Go to the `else` or `end` of the block this is in: nothing gets here. */
static void jt_skip(JT *w)
{
    uint32_t depth = 0, op, n;

    for (;;) {
        op = *w->p;
        if (depth == 0 && (op == 0x05 || op == 0x0b || op == 0x07 || op == 0x18 || op == 0x19))
            return;
        w->p++;
        switch (op) {
        case 0x02: case 0x03: case 0x04: case 0x06: depth++; jt_block(w); break;
        case 0x0b: depth--; break;
        case 0x18: depth--; jt_leb(w); break;
        case 0x1f:
            depth++;
            jt_block(w);
            for (n = jt_leb(w); n != 0; n--) {
                if (*w->p++ < 2)
                    jt_leb(w);
                jt_leb(w);
            }
            break;
        case 0x07: case 0x08: case 0x09: case 0x0c: case 0x0d: case 0x10: case 0x12: case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0xd2: case 0x14: case 0x15: case 0xd5: case 0xd6: jt_leb(w); break;
        case 0x0e:
            for (n = jt_leb(w) + 1; n != 0; n--)
                jt_leb(w);
            break;
        case 0x11: case 0x13: jt_leb(w); jt_leb(w); break;
        case 0x1c: jt_leb(w); jt_type(w); break;
        case 0x3f: case 0x40: jt_leb(w); break;
        case 0x41: case 0x42: case 0xd0: jt_sleb(w); break;
        case 0x43: w->p += 4; break;
        case 0x44: w->p += 8; break;
        case 0xfc:
            op = jt_leb(w);
            if (op >= 8)
                jt_leb(w);
            if (op == 8 || op == 10 || op == 12 || op == 14)
                jt_leb(w);
            break;
#if QJS_WASM_GC
        case 0xfb:
            op = jt_leb(w);
            if (op == 24 || op == 25) {
                w->p++;
                jt_leb(w);
                jt_sleb(w);
            }
            if (op >= 20 && op <= 25)
                jt_sleb(w);
            else if (op <= 19 && op != 15)
                jt_leb(w);
            if ((op >= 2 && op <= 5) || (op >= 8 && op <= 10) || (op >= 17 && op <= 19))
                jt_leb(w);
            break;
#endif
        case 0xfd:
            op = jt_leb(w);
            if (op <= 11 || (op >= 84 && op <= 93)) {
                jt_memarg(w);
                w->p += op >= 84 && op <= 91;
            } else if (op == 12 || op == 13) {
                w->p += 16;
            } else if (op >= 21 && op <= 34) {
                w->p++;
            }
            break;
        case 0xfe:
            if (jt_leb(w) == JWA_FENCE)
                w->p++;
            else
                jt_memarg(w);
            break;
        default:
            if (op >= 0x28 && op <= 0x3e)
                jt_memarg(w);
            break;
        }
    }
}

#if JS_ENABLE_DEBUGGER
/* The program can stop here, unless the instruction only opens or divides a block. */
static void jt_stop(JT *w)
{
    uint32_t i, at;

    switch (*w->p) {
    case 0x02: case 0x05: case 0x06: case 0x07: case 0x18: case 0x19: case 0x1f: return;
    }
    for (i = w->sp; i > 0; i--)
        jt_settle_entry(w, i - 1);
    w->clean = w->sp;
    if (!jt_room(w, &w->marks, &w->capmarks, w->nmarks + 1, sizeof(*w->marks)))
        return;
    if (w->probe != NULL && !w->probe->found && w->probe->at == (uint32_t)(w->p - w->m->bytes)) {
        JWProbe *k = w->probe;

        k->v = jw_malloc((w->nlocals + w->sp + 1) * sizeof(*k->v));
        if (k->v != NULL) {
            k->found = 1;
            k->nlocals = w->nlocals;
            k->nstack = w->sp;
            for (i = 0; i < w->nlocals; i++)
                k->v[i] = (JWProbeVal){ w->lslot[i], w->ltype[i] };
            for (i = 0; i < w->sp; i++)
                k->v[w->nlocals + i] = (JWProbeVal){ w->st[i].home, w->st[i].type };
        }
    }
    at = jt_op(w, JI_STOP, 2);
    w->marks[w->nmarks++] = (JWMark){ at, (uint32_t)(w->p - w->m->bytes) };
    w->c[at + 1].x = (uint32_t)(w->p - w->m->bytes);
    w->c[at + 1].y = w->top;
    jt_forget(w);
    w->undo = w->cmpat = NOWHERE;
}
#endif

/* Only the place is noted, for a backtrace: the code is the same as without this. */
static __attribute__((noinline)) void jt_note(JT *w)
{
    if (jt_room(w, &w->marks, &w->capmarks, w->nmarks + 1, sizeof(*w->marks)))
        w->marks[w->nmarks++] = (JWMark){ w->n, (uint32_t)(w->p - w->m->bytes) };
}

/* What is behind the prefix 0xfe. */
static void jt_atomic(JT *w)
{
    uint32_t op = jt_leb(w), mem, off, n;
    int wait = op == JWA_WAIT32 || op == JWA_WAIT64, store = op >= JWA_STORE && op < JWA_ADD;

    if (op == JWA_FENCE) {
        w->p++;
        jt_other(w, JWOT_ATOMIC, 0, op, 0, 0);
        return;
    }
    n = wait || op >= JWA_CMPXCHG ? 3 : op >= JWA_LOAD && op < JWA_STORE ? 1 : 2;
    mem = jt_memory(w, w->p);
    off = jt_memarg(w);
    jt_index(w, &w->m->mems[mem], n - 1, JWTR_MEMORY);
    jt_other(w, wait ? JWOT_WAIT : JWOT_ATOMIC, n, op | mem << 8, off, store ? 0 : op >= JWA_LOAD && jw_atomic_wide(op) ? JWT_I64 : JWT_I32);
}

static void jt_body(JT *w)
{
    static const struct { uint16_t op; uint8_t type; } load[] = {
        { JI_LD32_S, JWT_I32 }, { JI_LD64_S, JWT_I64 }, { JI_LDF_S, JWT_F32 }, { JI_LDD_S, JWT_F64 }, { JI_LD8S_S, JWT_I32 }, { JI_LD8U_S, JWT_I32 },
        { JI_LD16S_S, JWT_I32 }, { JI_LD16U_S, JWT_I32 }, { JI_LD8L_S, JWT_I64 }, { JI_LD8U_S, JWT_I64 }, { JI_LD16L_S, JWT_I64 },
        { JI_LD16U_S, JWT_I64 }, { JI_LD32L_S, JWT_I64 }, { JI_LD32_S, JWT_I64 },
    };
    static const uint16_t store[] = { JI_ST32_SS, JI_ST64_SS, JI_ST32_SS, JI_ST64_SS, JI_ST8_SS, JI_ST16_SS, JI_ST8_SS, JI_ST16_SS, JI_ST32_SS };
    uint32_t op, i, at;
    uint64_t v;

    while (!w->oom && !w->again) {
        if (w->dead)
            jt_skip(w);
#if JS_ENABLE_DEBUGGER
        if (unlikely(w->m->stops) && !w->dead)
            jt_stop(w);
        else
#endif
        if (unlikely(w->probe != NULL) && w->probe->notes && !w->dead)
            jt_note(w);
        op = *w->p++;
        if (op >= 0x45 && op <= 0xc4) {
            jt_numeric(w, op);
            continue;
        }
        if (op >= 0x28 && op <= 0x3e) {
            i = jt_memory(w, w->p);
            jt_index(w, &w->m->mems[i], op >= 0x36, JWTR_MEMORY);
            if (i != 0)
                jt_use_memory(w, i);
            if (op <= 0x35)
                jt_load(w, load[op - 0x28].op, load[op - 0x28].type);
            else
                jt_store_op(w, store[op - 0x36]);
            if (i != 0)
                jt_use_memory(w, 0);
            continue;
        }
        switch (op) {
        case 0x00: jt_op(w, JI_UNREACH, 1); w->dead = 1; break;
        case 0x01: break;
        case 0x02: case 0x03: case 0x04: jt_open(w, (uint8_t)op); break;
        case 0x05: jt_else(w); break;
        case 0x06: jt_open(w, 0x06); jt_try(w); break;
        case 0x07: jt_handler(w, jt_leb(w)); break;
        case 0x19: jt_handler(w, JW_ANY_TAG); break;
        case 0x18: jt_delegate(w, jt_leb(w)); break;
        case 0x1f: jt_try_table(w); break;
        case 0x08:
            i = jt_leb(w);
            v = jt_args(w, jt_tag(w, i)->np);
            at = jt_op(w, JI_THROW, 2);
            w->c[at + 1].x = (uint32_t)v;
            w->c[at + 1].y = i;
            w->dead = 1;
            break;
        case 0x09: case 0x0a:
            i = op == 0x0a ? jt_args(w, 1) : 0;
            if (op == 0x09) {
                const JTCtl *c = jt_depth(w, jt_leb(w));

                i = w->st[c->height].home;
            }
            at = jt_op(w, JI_THROWREF, 2);
            w->c[at + 1].x = i;
            w->dead = 1;
            break;
        case 0x0b:
            if (w->nctl == 1) {
                if (!w->dead)
                    jt_return(w);
                return;
            }
            jt_end(w);
            break;
        case 0x0c: jt_goto(w, jt_depth(w, jt_leb(w))); w->dead = 1; break;
        case 0x0d: jt_br_if(w, jt_leb(w)); break;
        case 0x0e: jt_table(w); break;
        case 0x0f: jt_return(w); w->dead = 1; break;
        case 0x10: case 0x12: jt_call(w, op & 2, jt_leb(w), 0); break;
        case 0x11: case 0x13:
            i = jt_leb(w);
            at = jt_leb(w);
            jt_index(w, &w->m->tables[at].lim, 0, JWTR_TABLE);
            jt_call(w, 1 | (op & 2), i, at);
            break;
        case 0x1a: {
            JTVal e = jt_pop_low(w);

            jt_gone(w, &e);
            break;
        }
        case 0x1c: jt_leb(w); jt_type(w);
            /* fall through */
        case 0x1b: jt_select(w); break;
        case 0x20: jt_get_local(w, jt_leb(w)); break;
        case 0x21: case 0x22: jt_set_local(w, jt_leb(w), op == 0x22); break;
        case 0x23: case 0x24: jt_global(w, jt_leb(w), op == 0x24); break;
        case 0x25: i = jt_leb(w); jt_index(w, &w->m->tables[i].lim, 0, JWTR_TABLE); jt_other(w, JWOT_TABGET, 1, i, 0, w->m->tables[i].type); break;
        case 0x26: i = jt_leb(w); jt_index(w, &w->m->tables[i].lim, 1, JWTR_TABLE); jt_other(w, JWOT_TABSET, 2, i, 0, 0); break;
        case 0x3f:
            i = jt_leb(w);
            if (w->m->mems[i].threads)      /* the size is read again behind it: another thread may have changed it */
                jt_other(w, JWOT_ATOMIC, 0, JWA_FENCE, 0, 0);
            if (i != 0)
                jt_use_memory(w, i);
            at = jt_op(w, JI_MEMSIZE, 2);
            jt_out(w, at, 1, JWT_I32, 0);
            if (i != 0)
                jt_use_memory(w, 0);
            if (w->m->mems[i].wide)
                jt_numeric(w, 0xad);
            break;
        case 0x40:
            i = jt_leb(w);
            jt_index(w, &w->m->mems[i], 0, 0);
            jt_other(w, JWOT_MEMGROW, 1, i, 0, JWT_I32);
            if (w->m->mems[i].wide)
                jt_numeric(w, 0xac);
            break;
        case 0x41: jt_pushc(w, JWT_I32, (uint32_t)jt_sleb(w)); break;
        case 0x42: jt_pushc(w, JWT_I64, jt_sleb(w)); break;
        case 0x43: case 0x44:
            v = 0;
            memcpy(&v, w->p, op == 0x43 ? 4 : 8);
            w->p += op == 0x43 ? 4 : 8;
            jt_pushc(w, op == 0x43 ? JWT_F32 : JWT_F64, v);
            break;
        case 0xd0: i = (uint32_t)jt_heap(w); jt_pushc(w, (int)i, jw_top(i) == JWT_EXTERNREF ? (uint64_t)JS_NULL : 0); break;
        case 0xd4: jt_other(w, JWOT_NONNULL, 1, 0, 0, w->st[w->sp - 1].type); break;
        case 0xd5: case 0xd6: jt_br_null(w, op == 0xd6); break;
        case 0x14: case 0x15: jt_call(w, op == 0x15 ? 7 : 5, jt_leb(w), 0); break;
        case 0xd1: jt_unary(w, JI_ISNULL_S, JWT_I32); break;
        case 0xd2: jt_other(w, JWOT_REFFUNC, 0, jt_leb(w), 0, JWT_FUNCREF); break;
        case 0xfc: jt_prefixed(w); break;
        case 0xfe: jt_atomic(w); break;
#if QJS_WASM_GC
        case 0xfb: jt_gc(w); break;
        case 0xd3: jt_numeric(w, 0x51); break;
#endif
#if QJS_WASM_SIMD
        case 0xfd: {
            const uint8_t *p = w->p;

            at = jt_leb(w);
            i = 0;
            if (at <= 11 || (at >= 84 && at <= 93)) {
                i = jt_memory(w, w->p);
                jt_index(w, &w->m->mems[i], at == 11 || (at >= 84 && at <= 91), JWTR_MEMORY);
            }
            w->p = p;
            if (i != 0)
                jt_use_memory(w, i);
            jt_simd(w);
            if (i != 0)
                jt_use_memory(w, 0);
            break;
        }
#endif
        default: __builtin_unreachable();           /* the validator lets nothing else through */
        }
    }
}

#if JW_TEST_ENV
/* A line for the code of a function, which is the same in every build that makes the same code: an instruction counts as its number. */
static void jw_test_code(const JWModule *m, uint32_t i, const JWCell *c, uint32_t n)
{
    static JWCell ops[JI_COUNT];
    uint64_t h = 14695981039346656037u;
    uint32_t k, op;

    if (js_env("QJS_WASM_CODE") == NULL)
        return;
    if (ops[0].u == 0)
        for (op = 0; op < JI_COUNT; op++)
            ops[op] = JW_OPC(op);
    for (k = 0; k < n; k++) {
        for (op = 0; op < JI_COUNT && ops[op].u != c[k].u; op++)
            ;
        h = (h ^ (op < JI_COUNT ? ((uint64_t)1 << 63 | op) : c[k].u)) * 1099511628211u;
    }
    fprintf(stderr, "%u bytes, function %u: %u cells %016" PRIx64 "\n", m->len, i, n, h);
}
#endif

/* Function `i` of a module without the imported ones: a block from malloc, or NULL. `probe`: what is asked beside it, or NULL. */
static JWIFn *jw_translate(const JWModule *m, uint32_t i, JWProbe *probe)
{
    const JWBody *b = &m->body[i];
    const JWType *t = &m->types[m->ftype[m->nimpf + i]];
    uint32_t groups, g, k, n, s, at;
    const uint8_t *locals;
    JWIFn *f = NULL;
    JTCtl *c;
    JT ws, *w = &ws, kept = { 0 };     /* kept: the large arrays of the first time, for the second */
    int wide;

    jw_memory_as(m);
    for (wide = 0; wide < 2; wide++) {
        memset(w, 0, sizeof(*w));
        w->m = m;
        w->wide = (uint8_t)wide;
        w->c = kept.c, w->cap = kept.cap;
        w->st = kept.st, w->capst = kept.capst;
        w->ctl = kept.ctl, w->capctl = kept.capctl;
        w->p = m->bytes + b->off;
        w->cmpat = w->undo = NOWHERE;
        jt_forget(w);
        locals = w->p;
        n = t->np;
        for (groups = jt_leb(w); groups != 0; groups--) {
            n += jt_leb(w);
            jt_type(w);
        }
        w->lslot = jw_malloc((n + 1) * (2 * sizeof(uint32_t) + 1));
        if (w->lslot == NULL || !jt_room(w, &w->c, &w->cap, 64 + b->len, sizeof(*w->c)) || !jt_room(w, &w->st, &w->capst, 32, sizeof(*w->st)) ||
            !jt_room(w, &w->ctl, &w->capctl, 8, sizeof(*w->ctl)))
            goto done;
        w->lref = w->lslot + n;
        w->ltype = (uint8_t *)(w->lref + n);
        w->probe = probe;
#if JS_ENABLE_DEBUGGER
        w->nlocals = n;
        if (probe != NULL && probe->found) {    /* the frame is that of the wide code */
            jw_free(probe->v);
            probe->v = NULL;
            probe->found = 0;
        }
#endif
        memset(w->lref, 0, n * sizeof(uint32_t));
        for (k = s = 0; k < t->np; k++) {
            w->lslot[k] = s;
            w->ltype[k] = (uint8_t)t->v[k];
            s += jt_width(t->v[k]);
        }
        w->hdr = s++;
        w->far = s;
        s += wide ? 8 : 0;
        at = jt_op(w, JI_ENTER, 3);
        w->c[at + 1].x = s;
        w->c[at + 2].y = w->hdr;
        w->p = locals;
        for (groups = jt_leb(w); groups != 0; groups--) {
            int type;

            g = jt_leb(w);
            type = jt_type(w);
            if (jw_top((JWVal)type) == JWT_EXTERNREF && g != 0) {
                uint32_t z = jt_op(w, JI_NULLS, 2);

                w->c[z + 1].x = s;
                w->c[z + 1].y = g;
            }
            for (; g != 0; g--, k++) {
                w->lslot[k] = s;
                w->ltype[k] = (uint8_t)type;
                s += jt_width(type);
            }
        }
        w->c[at + 1].y = s - w->c[at + 1].x;
        if (w->c[at + 1].y == 0)
            w->c[at] = JW_OPC(JI_ENTER0);
        w->top = w->most = s;
        c = &w->ctl[w->nctl++];
        memset(c, 0, sizeof(*c));
        c->nr = t->nr;
        c->base = s;
        w->last = NOWHERE;
        if (!w->oom)
            jt_body(w);
        /* room for three slots too many that are cleared, and for the way to another instance */
        w->c[at + 2].x = w->most + 8;
        if (!w->oom && !w->again) {
            size_t code = sizeof(*f) + w->n * sizeof(*w->c), tries = w->ntries * sizeof(*w->tries);

            jw_free(w->st);             /* they can be larger than the code */
            jw_free(w->ctl);
            w->st = NULL;
            w->ctl = NULL;
            f = jw_malloc(code + tries + w->nclauses * sizeof(*w->clauses));
#if JW_TEST_ENV
            if (probe == NULL)
                jw_test_code(m, i, w->c, w->n);
#endif
            if (f != NULL) {
                f->marks = w->marks;
                f->nmarks = w->nmarks;
                w->marks = NULL;
            }
            if (f != NULL) {
                f->next = NULL;
                f->len = w->n;
                f->frame = w->most + 8;
                f->loops = w->loops;
                f->hdr = w->hdr;
                f->ntries = w->ntries;
                f->tries = (const JWTry *)(const void *)((uint8_t *)f + code);
                f->clauses = (const JWClause *)(const void *)((uint8_t *)f + code + tries);
                memcpy(f->code, w->c, w->n * sizeof(*w->c));
                if (w->ntries != 0) {
                    memcpy((uint8_t *)f + code, w->tries, tries);
                    if (w->nclauses != 0)
                        memcpy((uint8_t *)f + code + tries, w->clauses, w->nclauses * sizeof(*w->clauses));
                }
            }
        }
done:
        jw_free(w->lslot);
        jw_free(w->tries);
        jw_free(w->clauses);
        jw_free(w->marks);
        kept = *w;
        if (!w->again)
            break;
    }
    jw_free(kept.c);
    jw_free(kept.st);
    jw_free(kept.ctl);
    return f;
}
